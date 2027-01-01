#include "design.h"
#include <cmath>
#include <cstring>
#include <fstream>
#include <lunasvg.h>
#include <stdexcept>
#include <string_view>
#include <turbojpeg.h>
#include <webp/demux.h>
#include <wincodec.h>

// Keep normal loads independent of transient memory pressure. Only a large
// foreground allocation needs to ask Windows how much headroom is left.
static constexpr size_t normalBudget = 512ull << 20;
static bool fitsImageMemory(uint64_t bytes) {
    if (bytes <= previewBudget)
        return true;
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (!GlobalMemoryStatusEx(&memory))
        return bytes <= normalBudget;
    return bytes <= std::min({memory.ullAvailPhys, memory.ullAvailPageFile, memory.ullAvailVirtual}) / 2;
}
static size_t stillInputLimit(bool prefetch) {
    // WIC's InitializeFromMemory takes a DWORD. Read-only mappings do not
    // need an allocation the size of the source file.
    return prefetch ? normalBudget : UINT_MAX;
}
std::optional<FileStamp> fileStamp(const Path &path) {
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    BY_HANDLE_FILE_INFORMATION info{};
    BOOL valid = GetFileInformationByHandle(file, &info);
    CloseHandle(file);
    if (!valid || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return {};
    auto join = [](DWORD hi, DWORD lo) { return (uint64_t(hi) << 32) | lo; };
    return FileStamp{info.dwVolumeSerialNumber, join(info.nFileIndexHigh, info.nFileIndexLow),
                     join(info.nFileSizeHigh, info.nFileSizeLow),
                     join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime)};
}
static size_t pixelBytes(UINT w, UINT h) {
    // WIC pixel buffers and bitmap locks have 32-bit byte counts.
    if (!w || !h || w > 65535 || h > 65535 || uint64_t(w) * h > UINT_MAX / 4)
        throw E_OUTOFMEMORY;
    return size_t(w) * h * 4;
}
size_t checkedSize(UINT w, UINT h) {
    auto size = pixelBytes(w, h);
    if (!fitsImageMemory(size))
        throw E_OUTOFMEMORY;
    return size;
}
static size_t animationSize(UINT w, UINT h) {
    auto size = pixelBytes(w, h);
    if (size > normalBudget)
        throw E_OUTOFMEMORY;
    return size;
}
// Use the system file cache directly for local compressed data. Removable
// media and network paths keep buffered reads so read errors remain recoverable.
class InputFile {
    Bytes buffer;
    const BYTE *view = nullptr;
    const Bytes *memory = nullptr;
    size_t length = 0;

    void mapLocal(const Path &path, size_t maxBytes) {
        auto root = path.root_path().wstring();
        if (!root.empty() && GetDriveTypeW(root.c_str()) == DRIVE_FIXED) {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER size{};
                if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= LONGLONG(maxBytes)) {
                    length = size_t(size.QuadPart);
                    HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
                    if (mapping) {
                        view = static_cast<const BYTE *>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, length));
                        CloseHandle(mapping);
                    }
                }
                CloseHandle(file);
            }
        }
    }

  public:
    enum class Access { Read, MapOnly };
    InputFile(const Path &path, const Bytes *source, size_t maxBytes = normalBudget, Access access = Access::Read)
        : memory(source) {
        if (memory) {
            length = memory->size();
            if (length > maxBytes)
                throw E_OUTOFMEMORY;
            return;
        }
        mapLocal(path, maxBytes);
        if (view || access == Access::MapOnly)
            return;
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        auto n = in.tellg();
        if (n > std::streamoff(maxBytes))
            throw E_OUTOFMEMORY;
        if (n <= 0)
            throw E_FAIL;
        length = static_cast<size_t>(n);
        if (length > normalBudget) {
            if (!fitsImageMemory(length))
                throw E_OUTOFMEMORY;
            // Buffered reads (e.g. network shares) must not allocate a huge
            // animated WebP before the decoder sees its animation flag.
            if (same(path.extension(), L".webp")) {
                BYTE header[30];
                in.seekg(0);
                if (!in.read(reinterpret_cast<char *>(header), sizeof(header)))
                    throw E_FAIL;
                WebPBitstreamFeatures features{};
                if (WebPGetFeatures(header, sizeof(header), &features) == VP8_STATUS_OK && features.has_animation)
                    throw E_OUTOFMEMORY;
            }
        }
        buffer.resize(length);
        in.seekg(0);
        if (!in.read(reinterpret_cast<char *>(buffer.data()), n))
            throw E_FAIL;
    }
    InputFile(const InputFile &) = delete;
    InputFile &operator=(const InputFile &) = delete;
    ~InputFile() {
        if (view)
            UnmapViewOfFile(view);
    }
    const BYTE *data() const {
        if (memory)
            return memory->data();
        return buffer.empty() ? view : buffer.data();
    }
    size_t size() const { return length; }
};
static UINT meta(IWICMetadataQueryReader *reader, LPCWSTR key, UINT fallback = 0) {
    PROPVARIANT v{};
    if (reader && SUCCEEDED(reader->GetMetadataByName(key, &v))) {
        if (v.vt == VT_UI1)
            fallback = v.bVal;
        if (v.vt == VT_UI2)
            fallback = v.uiVal;
        if (v.vt == VT_UI4)
            fallback = v.ulVal;
        if (v.vt == VT_BOOL)
            fallback = v.boolVal != VARIANT_FALSE;
    }
    PropVariantClear(&v);
    return fallback;
}
Region selectArea(UINT w, UINT h, Region region, SIZE bounds) {
    if (!w || !h || w > INT_MAX || h > INT_MAX)
        throw E_FAIL;
    if (region.w) {
        if (region.x >= w || region.y >= h || region.w > w - region.x || region.h > h - region.y)
            throw E_ABORT;
        return region;
    }
    return previewRegion(w, h, bounds);
}
Region previewRegion(UINT w, UINT h, SIZE bounds, bool scalable, UINT displayLimit) {
    Region area{0, 0, w, h, 1};
    // Bounds are physical pixels, already adjusted for EXIF and viewer chrome.
    if (bounds.cx > 0 && bounds.cy > 0) {
        double fit = std::min({double(bounds.cx) / w, double(bounds.cy) / h,
                               double(displayLimit ? displayLimit : 8192u) / std::max(w, h)});
        if (!displayLimit)
            fit = std::min(fit, std::sqrt(double(previewBudget / 4) / w / h));
        if (!scalable)
            fit = std::min(1., fit);
        UINT width = std::max(1L, std::lround(w * fit));
        UINT height = std::max(1L, std::lround(h * fit));
        if (!displayLimit && uint64_t(width) * height > previewBudget / 4) {
            if (width > height)
                width = UINT(previewBudget / 4 / height);
            else
                height = UINT(previewBudget / 4 / width);
        }
        while (area.step < 8 && area.cols() / 2 >= width && area.rows() / 2 >= height)
            area.step *= 2;
        if (area.cols() != width || area.rows() != height) {
            area.previewW = width;
            area.previewH = height;
        }
        return area;
    }
    while (std::max(area.cols(), area.rows()) > 2560 || uint64_t(area.cols()) * area.rows() > 3200000)
        area.step *= 2;
    return area;
}
// Inspect decoded premultiplied BGRA once, off the UI thread. An alpha
// channel alone does not imply transparency (e.g. opaque RGBA screenshots).
static bool hasTransparency(const Bytes &pixels) {
    for (size_t i = 3; i < pixels.size(); i += 4)
        if (pixels[i] != 255)
            return true;
    return false;
}

static WICColor gifBackground(IWICImagingFactory *factory, IWICBitmapDecoder *decoder,
                              IWICMetadataQueryReader *header) {
    auto index = meta(header, L"/logscrdesc/BackgroundColorIndex", 256);
    if (index >= 256 || !meta(header, L"/logscrdesc/GlobalColorTableFlag"))
        return 0;
    ComPtr<IWICPalette> palette;
    WICColor colors[256];
    UINT count = 0;
    if (FAILED(factory->CreatePalette(&palette)) || FAILED(decoder->CopyPalette(palette.Get())) ||
        FAILED(palette->GetColors(256, colors, &count)) || index >= count)
        return 0;
    return colors[index] | 0xff000000;
}

static void clearPixels(BYTE *dest, size_t count, WICColor color) {
    if (!color) {
        memset(dest, 0, count * 4);
        return;
    }
    for (size_t i = 0; i < count; ++i)
        memcpy(dest + i * 4, &color, 4);
}

// A GIF can consist of a tiny image offset inside a huge logical screen.
// Intersect with the requested view before scaling, both for animation covers
// and for full-resolution crops of single-frame GIFs.
template<class Decode>
static void firstFrame(Image &img, Region area, UINT x, UINT y, UINT w, UINT h, Decode decodeFrame,
                       WICColor background = 0) {
    auto edge = [](UINT pos, UINT size, UINT scaled) {
        return UINT((uint64_t(pos) * scaled + size / 2) / size);
    };
    UINT x0 = std::clamp(x, area.x, area.x + area.w), x1 = std::clamp(x + w, area.x, area.x + area.w);
    UINT y0 = std::clamp(y, area.y, area.y + area.h), y1 = std::clamp(y + h, area.y, area.y + area.h);
    UINT left = edge(x0 - area.x, area.w, area.cols()), right = edge(x1 - area.x, area.w, area.cols());
    UINT top = edge(y0 - area.y, area.h, area.rows()), bottom = edge(y1 - area.y, area.h, area.rows());
    auto &canvas = img.frames.emplace_back().pixels;
    canvas.resize(checkedSize(area.cols(), area.rows()));
    if (background && (left || top || right != area.cols() || bottom != area.rows()))
        clearPixels(canvas.data(), canvas.size() / 4, background);
    if (left < right && top < bottom) {
        Region frame{x0 - x, y0 - y, x1 - x0, y1 - y0};
        if (frame.w != right - left || frame.h != bottom - top) {
            frame.previewW = right - left;
            frame.previewH = bottom - top;
        }
        if (frame.cols() == area.cols() && frame.rows() == area.rows()) {
            decodeFrame(frame, canvas);
        } else {
            Bytes pixels(checkedSize(frame.cols(), frame.rows()));
            decodeFrame(frame, pixels);
            for (UINT row = 0; row < frame.rows(); ++row)
                memcpy(canvas.data() + ((top + row) * area.cols() + left) * 4,
                       pixels.data() + row * frame.cols() * 4, frame.cols() * 4);
        }
    }
    img.area = area;
    img.width = area.cols();
    img.height = area.rows();
    img.hasTransparency = hasTransparency(canvas);
}

static void webpPixels(const BYTE *data, size_t size, Region r, Bytes &pixels) {
    WebPDecoderConfig cfg{};
    if (!WebPInitDecoderConfig(&cfg))
        throw E_FAIL;
    auto &opt = cfg.options;
    opt.use_threads = 1;
    opt.use_cropping = 1;
    opt.crop_left = r.x;
    opt.crop_top = r.y;
    opt.crop_width = r.w;
    opt.crop_height = r.h;
    opt.use_scaling = r.cols() != r.w || r.rows() != r.h;
    opt.scaled_width = r.cols();
    opt.scaled_height = r.rows();
    cfg.output.colorspace = MODE_bgrA;
    cfg.output.is_external_memory = 1;
    cfg.output.u.RGBA = {pixels.data(), int(r.cols() * 4), pixels.size()};
    auto status = WebPDecode(data, size, &cfg);
    WebPFreeDecBuffer(&cfg.output);
    if (status != VP8_STATUS_OK)
        throw E_FAIL;
}

using WebPDecoder = std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)>;

static WebPDecoder animationDecoder(const WebPData &data) {
    WebPAnimDecoderOptions options{};
    if (!WebPAnimDecoderOptionsInit(&options))
        throw E_FAIL;
    options.color_mode = MODE_bgrA;
    options.use_threads = 1;
    WebPDecoder decoder(WebPAnimDecoderNew(&data, &options), WebPAnimDecoderDelete);
    if (!decoder)
        throw E_FAIL;
    return decoder;
}

static bool streamAnimation(UINT count, size_t frameSize) {
    constexpr size_t eagerBudget = 128ull << 20;
    // Allow for frame zero, the current frame, one lookahead and up to
    // two extra canvases for compositing and restoring previous pixels.
    constexpr size_t workingFrames = 5;
    if (count <= normalBudget / frameSize && (count <= workingFrames || count <= eagerBudget / frameSize))
        return false;
    if (frameSize > normalBudget / workingFrames)
        throw E_OUTOFMEMORY;
    return true;
}

struct WebPStream final : AnimationStream {
    // The encoded fragments point into the original mapping or archive member.
    std::shared_ptr<Bytes> member;
    std::unique_ptr<InputFile> input;
    Region canvas;
    std::vector<WebPData> fragments;
    WebPDecoder decoder{nullptr, WebPAnimDecoderDelete};
    UINT next = 0;
    Bytes decodeFrame(UINT index, std::stop_token cancel, Bytes buffer) override;
};

// Decode the first frame on the load worker, then use the detail worker
// exclusively. Neither a file read nor a replay runs on the window thread.
Bytes WebPStream::decodeFrame(UINT index, std::stop_token cancel, Bytes buffer) {
    if (cancel.stop_requested())
        throw E_ABORT;
    auto area = canvas;
    auto size = animationSize(area.w, area.h);
    buffer.resize(size);
    if (!decoder) {
        const auto &fragment = fragments.at(index);
        webpPixels(fragment.bytes, fragment.size, area, buffer);
        return buffer;
    }
    // Partial or blended frames depend on earlier disposal operations.
    // Let libwebp compose them, retaining its two canvases across requests.
    if (index < next) {
        WebPAnimDecoderReset(decoder.get());
        next = 0;
    }
    BYTE *pixels = nullptr;
    while (next <= index) {
        if (cancel.stop_requested())
            throw E_ABORT;
        int time = 0;
        if (!WebPAnimDecoderGetNext(decoder.get(), &pixels, &time))
            throw E_FAIL;
        ++next;
    }
    memcpy(buffer.data(), pixels, size);
    return buffer;
}

static void streamWebP(Image &img, std::unique_ptr<InputFile> input, const std::shared_ptr<Bytes> &member,
                       WebPDemuxer *demux, UINT count, std::stop_token cancel) {
    auto source = std::make_shared<WebPStream>();
    auto &stream = *source;
    stream.member = member;
    stream.input = std::move(input);
    stream.canvas = {0, 0, img.width, img.height};
    img.frames.resize(count);
    stream.fragments.reserve(count);
    WebPIterator it{};
    if (!WebPDemuxGetFrame(demux, 1, &it))
        throw E_FAIL;
    std::unique_ptr<WebPIterator, decltype(&WebPDemuxReleaseIterator)> release(&it, WebPDemuxReleaseIterator);
    bool independent = true;
    for (UINT i = 0; i < count; ++i) {
        if (cancel.stop_requested())
            throw E_ABORT;
        if ((i && !WebPDemuxNextFrame(&it)) || !it.complete)
            throw E_FAIL;
        img.frames[i].delay = UINT(std::max(10, it.duration));
        bool full = !it.x_offset && !it.y_offset && it.width == int(img.width) && it.height == int(img.height);
        if (!full || (it.has_alpha && it.blend_method != WEBP_MUX_NO_BLEND))
            independent = false;
        if (independent)
            stream.fragments.push_back(it.fragment);
        img.hasTransparency |= it.has_alpha || !full;
    }
    if (!independent) {
        stream.fragments.clear();
        stream.decoder = animationDecoder({stream.input->data(), stream.input->size()});
    }
    img.frames[0].pixels = stream.decodeFrame(0, cancel, {});
    img.stream = std::move(source);
}

static Picture webp(const Path &path, const std::shared_ptr<Bytes> &source, std::stop_token cancel, Region region,
                    SIZE bounds, bool prefetch) {
    auto input = std::make_unique<InputFile>(path, source.get(), stillInputLimit(prefetch));
    auto &bytes = *input;
    WebPBitstreamFeatures info{};
    if (WebPGetFeatures(bytes.data(), bytes.size(), &info) != VP8_STATUS_OK)
        throw E_FAIL;
    if (cancel.stop_requested())
        throw E_ABORT;
    auto img = std::make_shared<Image>();
    if (!info.has_animation) {
        img->area = selectArea(info.width, info.height, region, bounds);
        img->width = img->area.cols();
        img->height = img->area.rows();
        Bytes pixels(checkedSize(img->width, img->height));
        webpPixels(bytes.data(), bytes.size(), img->area, pixels);
        img->hasTransparency = info.has_alpha && hasTransparency(pixels);
        img->frames.push_back({std::move(pixels)});
        return img;
    }
    if (bytes.size() > normalBudget)
        throw E_OUTOFMEMORY;
    WebPData data{bytes.data(), bytes.size()};
    // Validate the canvas before allocating even a single full frame.
    size_t size = animationSize(img->width = info.width, img->height = info.height);
    std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demux(WebPDemux(&data), WebPDemuxDelete);
    if (!demux)
        throw E_FAIL;
    auto count = WebPDemuxGetI(demux.get(), WEBP_FF_FRAME_COUNT);
    if (!count || count > 10000)
        throw E_OUTOFMEMORY;
    if (prefetch && count > previewBudget / size) {
        WebPIterator it{};
        if (!WebPDemuxGetFrame(demux.get(), 1, &it))
            throw E_FAIL;
        std::unique_ptr<WebPIterator, decltype(&WebPDemuxReleaseIterator)> release(&it, WebPDemuxReleaseIterator);
        if (it.x_offset < 0 || it.y_offset < 0 || it.width <= 0 || it.height <= 0 ||
            it.width > info.width - it.x_offset || it.height > info.height - it.y_offset)
            throw E_FAIL;
        img->animationPreview = true;
        auto area = previewRegion(img->width, img->height, bounds);
        firstFrame(*img, area, it.x_offset, it.y_offset, it.width, it.height, [&](Region r, Bytes &pixels) {
            webpPixels(it.fragment.bytes, it.fragment.size, r, pixels);
        });
        return img;
    }
    // Large movies keep a bounded working set instead of allocating every
    // expanded frame. Leave room for the compositor and the next decode.
    if (streamAnimation(count, size)) {
        streamWebP(*img, std::move(input), source, demux.get(), count, cancel);
        return img;
    }
    demux.reset();
    img->frames.reserve(count);
    auto decoder = animationDecoder(data);
    int last = 0;
    while (WebPAnimDecoderHasMoreFrames(decoder.get())) {
        if (cancel.stop_requested())
            throw E_ABORT;
        BYTE *p = nullptr;
        int time = 0;
        if (img->size() + size > normalBudget || img->frames.size() >= 10000)
            throw E_OUTOFMEMORY;
        if (!WebPAnimDecoderGetNext(decoder.get(), &p, &time))
            throw E_FAIL;
        img->frames.push_back({Bytes(p, p + size), UINT(std::max(10, time - last))});
        if (!img->hasTransparency)
            img->hasTransparency = hasTransparency(img->frames.back().pixels);
        last = time;
    }
    if (img->frames.empty())
        throw E_FAIL;
    return img;
}

static wstring number(double n) {
    wchar_t v[40];
    swprintf_s(v, L"%.4g", n);
    return v;
}
static void photoInfo(Image &img, IWICMetadataQueryReader *tags, bool jpeg) {
    if (!tags)
        return;
    wstring base = jpeg ? L"/app1/ifd/" : L"/ifd/";
    auto query = [&](int id) {
        return base + (id >= 30000 ? L"exif/" : L"") + L"{ushort=" + std::to_wstring(id) + L"}";
    };
    auto text = [&](int id) {
        PROPVARIANT v{};
        wstring result;
        if (SUCCEEDED(tags->GetMetadataByName(query(id).c_str(), &v))) {
            if (v.vt == VT_LPSTR && v.pszVal) {
                wchar_t buffer[128]{};
                int len = int(strnlen_s(v.pszVal, 120));
                if (MultiByteToWideChar(CP_ACP, 0, v.pszVal, len, buffer, 127))
                    result = buffer;
            } else if (v.vt == VT_LPWSTR && v.pwszVal)
                result = wstring(v.pwszVal).substr(0, 120);
        }
        PropVariantClear(&v);
        result.erase(result.find_last_not_of(L" \t\r\n") + 1);
        return result;
    };
    auto rational = [&](int id) {
        PROPVARIANT v{};
        double value = 0;
        if (SUCCEEDED(tags->GetMetadataByName(query(id).c_str(), &v)) && v.vt == VT_UI8 && v.uhVal.HighPart)
            value = double(v.uhVal.LowPart) / v.uhVal.HighPart;
        PropVariantClear(&v);
        return value;
    };
    auto &out = img.metadata;
    auto camera = text(272);
    if (!camera.empty())
        out.push_back(camera);
    if (auto n = rational(37386))
        out.push_back(number(n) + L" mm");
    if (auto n = rational(33437))
        out.push_back(L"f/" + number(n));
    if (auto n = rational(33434))
        out.push_back(n <= 0.5 ? L"1/" + number(1 / n) + L" s" : number(n) + L" s");
    if (auto n = meta(tags, query(34855).c_str()))
        out.push_back(L"ISO " + std::to_wstring(n));
    auto date = text(36867);
    if (date.size() >= 10) {
        date[4] = date[7] = L'-';
        out.push_back(date);
    }
    auto lens = text(42036);
    if (!lens.empty())
        out.push_back(lens);
}

static bool jpegPixels(const InputFile &bytes, UINT w, UINT h, Region area, Bytes &pixels, std::stop_token cancel) {
    if (cancel.stop_requested())
        throw E_ABORT;
    std::unique_ptr<void, decltype(&tj3Destroy)> tj(tj3Init(TJINIT_DECOMPRESS), tj3Destroy);
    if (!tj || tj3DecompressHeader(tj.get(), bytes.data(), bytes.size()) ||
        tj3Get(tj.get(), TJPARAM_JPEGWIDTH) != int(w) || tj3Get(tj.get(), TJPARAM_JPEGHEIGHT) != int(h) ||
        tj3Get(tj.get(), TJPARAM_LOSSLESS) || area.step > 8 ||
        tj3SetScalingFactor(tj.get(), {1, int(area.step)}))
        return false;
    if ((area.w != w || area.h != h) &&
        tj3SetCroppingRegion(
            tj.get(), {int(area.x / area.step), int(area.y / area.step), int(area.cols()), int(area.rows())}))
        return false;
    return !tj3Decompress8(tj.get(), bytes.data(), bytes.size(), pixels.data(), 0, TJPF_BGRA);
}

static void wicPixels(IWICImagingFactory *factory, IWICBitmapSource *frame, Region area, Bytes &pixels,
                      bool jpeg = false) {
    ComPtr<IWICBitmapSource> source = frame;
    UINT w, h;
    check(frame->GetSize(&w, &h));
    if (area.w != w || area.h != h) {
        ComPtr<IWICBitmapClipper> clip;
        check(factory->CreateBitmapClipper(&clip));
        WICRect box{INT(area.x), INT(area.y), INT(area.w), INT(area.h)};
        check(clip->Initialize(frame, &box));
        source = clip;
    }
    auto scale = [&](UINT width, UINT height, WICBitmapInterpolationMode filter) {
        ComPtr<IWICBitmapScaler> scaler;
        check(factory->CreateBitmapScaler(&scaler));
        check(scaler->Initialize(source.Get(), width, height, filter));
        source = scaler;
    };
    auto filter = WICBitmapInterpolationModeFant;
    if (jpeg && area.previewW && area.step >= 4 && area.w == w && area.h == h) {
        WICPixelFormatGUID format{};
        if (SUCCEEDED(frame->GetPixelFormat(&format)) && format == GUID_WICPixelFormat32bppCMYK) {
            // Avoid the cost of converting a larger intermediate CMYK image.
            filter = WICBitmapInterpolationModeCubic;
        } else {
            // WIC may shrink JPEGs to 1/4 or 1/8 before the final filter.
            // Keep one more level of detail for non-integral reductions,
            // chaining scalers without materializing an intermediate bitmap.
            UINT step = area.step / 2;
            scale((w + step - 1) / step, (h + step - 1) / step, filter);
        }
    }
    if (area.step > 1 || area.previewW)
        scale(area.cols(), area.rows(), filter);
    ComPtr<IWICFormatConverter> conv;
    check(factory->CreateFormatConverter(&conv));
    check(conv->Initialize(source.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                           WICBitmapPaletteTypeCustom));
    check(conv->CopyPixels(nullptr, area.cols() * 4, UINT(pixels.size()), pixels.data()));
}

Picture decodeStill(IStream *stream, Region region, SIZE bounds, bool exactSize) {
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0, &frame));
    UINT w, h;
    check(frame->GetSize(&w, &h));
    auto img = std::make_shared<Image>();
    if (exactSize) {
        // Windows.Data.Pdf may rasterize at the system's display scale.
        // Resample the entire rendered crop to the requested physical pixels.
        img->area = {0, 0, w, h, 1};
        if (w != UINT(bounds.cx) || h != UINT(bounds.cy)) {
            img->area.previewW = UINT(bounds.cx);
            img->area.previewH = UINT(bounds.cy);
        }
    } else {
        img->area = selectArea(w, h, region, bounds);
    }
    img->width = img->area.cols();
    img->height = img->area.rows();
    auto &pixels = img->frames.emplace_back().pixels;
    pixels.resize(checkedSize(img->width, img->height));
    wicPixels(factory.Get(), frame.Get(), img->area, pixels);
    img->hasTransparency = hasTransparency(pixels);
    return img;
}

// A RAW file can contain a small thumbnail, a camera-rendered JPEG and
// lossless JPEG sensor data. Only consider ordinary 8-bit display images.
static size_t findEmbeddedJpeg(const InputFile &file, std::stop_token cancel) {
    size_t best = 0;
    uint64_t largest = 0;
    unsigned probes = 0;
    for (size_t next = 0; next + 3 < file.size() && probes < 64;) {
        if (cancel.stop_requested())
            throw E_ABORT;
        size_t chunk = std::min<size_t>(65536, file.size() - next - 3);
        auto p = static_cast<const BYTE *>(std::memchr(file.data() + next, 0xff, chunk));
        if (!p) {
            next += chunk;
            continue;
        }
        size_t i = p - file.data();
        next = i + 1;
        if (p[1] != 0xd8 || p[2] != 0xff)
            continue;
        ++probes;
        std::unique_ptr<void, decltype(&tj3Destroy)> tj(tj3Init(TJINIT_DECOMPRESS), tj3Destroy);
        if (!tj || tj3DecompressHeader(tj.get(), p, std::min<size_t>(file.size() - i, 2 << 20)) ||
            tj3Get(tj.get(), TJPARAM_PRECISION) != 8 || tj3Get(tj.get(), TJPARAM_LOSSLESS))
            continue;
        int w = tj3Get(tj.get(), TJPARAM_JPEGWIDTH), h = tj3Get(tj.get(), TJPARAM_JPEGHEIGHT);
        if (w > 0 && h > 0 && uint64_t(w) * h > largest) {
            best = i;
            largest = uint64_t(w) * h;
        }
    }
    if (!largest)
        throw WINCODEC_ERR_COMPONENTNOTFOUND;
    return best;
}

// Many cameras store orientation only in the outer TIFF directory. Reading
// that single inline SHORT avoids starting the RAW decoder for a JPEG preview.
static UINT rawOrientation(const InputFile &file) {
    auto bytes = file.data();
    if (file.size() < 8 || bytes[0] != bytes[1] || (bytes[0] != 'I' && bytes[0] != 'M'))
        return 1;
    bool little = bytes[0] == 'I';
    auto word = [&](size_t i) -> UINT {
        return little ? bytes[i] + (bytes[i + 1] << 8) : (bytes[i] << 8) + bytes[i + 1];
    };
    auto dword = [&](size_t i) {
        return little ? word(i) | (word(i + 2) << 16) : (word(i) << 16) | word(i + 2);
    };
    size_t dir = dword(4);
    if (dir < 8 || dir > file.size() - 2)
        return 1;
    size_t count = std::min<size_t>(word(dir), (file.size() - dir - 2) / 12);
    for (size_t n = 0; n < count; ++n) {
        size_t pos = dir + 2 + 12 * n;
        if (word(pos) == 274 && word(pos + 2) == 3 && dword(pos + 4) == 1)
            return word(pos + 8);
    }
    return 1;
}

static Picture embeddedJpeg(const Path &path, const Bytes *source, std::stop_token cancel, Region region,
                            SIZE bounds, UINT orientation, bool prefetch, const Image *reference = nullptr) {
    InputFile file(path, source, stillInputLimit(prefetch));
    size_t best = reference ? reference->jpegOffset : findEmbeddedJpeg(file, cancel);
    if (best >= file.size() || file.size() - best < 3 || file.data()[best] != 0xff || file.data()[best + 1] != 0xd8)
        throw E_FAIL;
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICStream> stream;
    check(factory->CreateStream(&stream));
    // The decoder only reads this stream. Keep the mapping alive until CopyPixels completes.
    check(stream->InitializeFromMemory(const_cast<BYTE *>(file.data() + best), DWORD(file.size() - best)));
    ComPtr<IWICBitmapDecoder> decoder;
    check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0, &frame));
    ComPtr<IWICMetadataQueryReader> tags;
    frame->GetMetadataQueryReader(&tags);
    auto img = std::make_shared<Image>();
    img->rawSource = Image::RawSource::EmbeddedPreview;
    img->jpegOffset = best;
    if (!reference) {
        orientation = meta(tags.Get(), L"/app1/ifd/{ushort=274}", orientation);
        if (!orientation)
            orientation = rawOrientation(file);
    }
    if (orientation >= 2 && orientation <= 8)
        img->orientation = orientation;
    if (img->orientation >= 5)
        std::swap(bounds.cx, bounds.cy);
    UINT w, h;
    check(frame->GetSize(&w, &h));
    img->area = selectArea(w, h, region, bounds);
    img->width = img->area.cols();
    img->height = img->area.rows();
    Bytes pixels(checkedSize(img->width, img->height));
    if (cancel.stop_requested())
        throw E_ABORT;
    wicPixels(factory.Get(), frame.Get(), img->area, pixels);
    img->frames.push_back({std::move(pixels)});
    if (!region.w)
        photoInfo(*img, tags.Get(), true);
    return img;
}

struct GifPart {
    Region area;
    UINT disposal = 0, delay = 0, restart = 0;
    WICColor clearColor = 0;
    bool transparent = false, full = false;

    bool replacesCanvas() const { return full && !transparent; }
    bool resetsBase() const { return replacesCanvas() && disposal != 3; }

    void clear(Bytes &canvas, UINT width) const {
        for (UINT row = 0; row < area.h; ++row)
            clearPixels(canvas.data() + ((area.y + row) * width + area.x) * 4, area.w, clearColor);
    }

    void draw(IWICImagingFactory *factory, IWICBitmapFrameDecode *frame, UINT width,
              Bytes &canvas, Bytes &patch, bool first) const {
        Region region{0, 0, area.w, area.h};
        if (replacesCanvas() || (first && full)) {
            wicPixels(factory, frame, region, canvas);
            return;
        }
        patch.resize(animationSize(area.w, area.h));
        wicPixels(factory, frame, region, patch);
        for (UINT row = 0; row < area.h; ++row) {
            BYTE *dest = canvas.data() + ((area.y + row) * width + area.x) * 4;
            const BYTE *line = patch.data() + row * area.w * 4;
            if (!transparent) {
                memcpy(dest, line, area.w * 4);
                continue;
            }
            for (UINT k = 0; k < area.w * 4; k += 4)
                if (line[k + 3])
                    memcpy(dest + k, line + k, 4);
        }
    }
};

static GifPart gifPart(IWICBitmapFrameDecode *frame, const Image &img, WICColor background) {
    ComPtr<IWICMetadataQueryReader> tags;
    frame->GetMetadataQueryReader(&tags);
    GifPart part;
    auto &r = part.area;
    check(frame->GetSize(&r.w, &r.h));
    r.x = meta(tags.Get(), L"/imgdesc/Left");
    r.y = meta(tags.Get(), L"/imgdesc/Top");
    if (!r.w || !r.h || r.x > img.width || r.w > img.width - r.x ||
        r.y > img.height || r.h > img.height - r.y)
        throw E_FAIL;
    part.full = r.w == img.width && r.h == img.height;
    part.transparent = meta(tags.Get(), L"/grctlext/TransparencyFlag") != 0;
    part.clearColor = part.transparent ? 0 : background;
    part.disposal = meta(tags.Get(), L"/grctlext/Disposal");
    UINT delay = meta(tags.Get(), L"/grctlext/Delay", 10) * 10;
    part.delay = delay < 20 ? 100 : delay;
    return part;
}

struct GifStream final : AnimationStream {
    // Keep the compressed data backing the indexed blocks alive.
    std::shared_ptr<Bytes> member;
    std::unique_ptr<InputFile> input;
    struct Part : GifPart {
        std::span<const BYTE> control, image;
    };
    std::vector<Part> parts;
    UINT width = 0, height = 0, next = 0;
    size_t headerSize = 0;
    Bytes canvas, patch, encoded;

    // WIC keeps each decoded indexed bitmap until its decoder is released.
    // Locate the compressed blocks once, then give WIC just one image at a
    // time, with its original palette, transparency and interlacing flags.
    void indexBlocks(const InputFile &file, std::stop_token cancel) {
        std::span<const BYTE> data(file.data(), file.size());
        auto take = [&](size_t count) {
            if (count > data.size())
                throw E_FAIL;
            auto bytes = data.first(count);
            data = data.subspan(count);
            return bytes;
        };
        auto palette = [&](BYTE flags) {
            if (flags & 0x80)
                take(6u << (flags & 7));
        };
        auto subBlocks = [&] {
            while (BYTE count = take(1)[0]) {
                if (cancel.stop_requested())
                    throw E_ABORT;
                take(count);
            }
        };
        palette(take(13)[10]); // GIF header, logical screen and global palette
        headerSize = file.size() - data.size();
        encoded.assign(file.data(), file.data() + headerSize);
        for (auto &part : parts) {
            for (;;) {
                if (cancel.stop_requested())
                    throw E_ABORT;
                auto block = data;
                BYTE marker = take(1)[0];
                if (!marker)
                    continue;
                if (marker == 0x21) {
                    BYTE label = take(1)[0];
                    subBlocks();
                    if (label == 0xf9)
                        part.control = block.first(block.size() - data.size());
                    continue;
                }
                if (marker != 0x2c)
                    throw E_FAIL;
                palette(take(9)[8]); // image descriptor and optional local palette
                take(1); // LZW minimum code size
                subBlocks();
                part.image = block.first(block.size() - data.size());
                break;
            }
        }
    }

    void draw(UINT index, Bytes &pixels) {
        const auto &part = parts[index];
        encoded.resize(headerSize);
        encoded.reserve(headerSize + part.control.size() + part.image.size() + 1);
        if (!part.control.empty())
            encoded.insert(encoded.end(), part.control.begin(), part.control.end());
        encoded.insert(encoded.end(), part.image.begin(), part.image.end());
        encoded.push_back(0x3b);
        // All COM objects are created and released on the decoding thread.
        ComPtr<IWICImagingFactory> factory;
        check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        ComPtr<IWICStream> stream;
        check(factory->CreateStream(&stream));
        check(stream->InitializeFromMemory(encoded.data(), DWORD(encoded.size())));
        ComPtr<IWICBitmapDecoder> decoder;
        check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(0, &frame));
        part.draw(factory.Get(), frame.Get(), width, pixels, patch, index == 0);
    }

    Bytes decodeFrame(UINT index, std::stop_token cancel, Bytes buffer) override {
        if (cancel.stop_requested())
            throw E_ABORT;
        auto size = animationSize(width, height);
        const auto &target = parts.at(index);
        buffer.resize(size);
        // Full opaque frames have no input dependencies. Avoid even the
        // compositing canvas if the next frame does not need this one.
        if (target.replacesCanvas() &&
            (target.disposal == 3 || index + 1 == parts.size() || parts[index + 1].restart == index + 1)) {
            draw(index, buffer);
            return buffer;
        }

        // canvas holds the state just before 'next'. On a backwards seek,
        // rebuild from a full replacement or a complete background clear.
        UINT start = next > index || next < target.restart ? target.restart : next;
        next = 0; // Do not use a partially drawn canvas after a decode failure.
        canvas.resize(size);
        if (start == target.restart && !parts[start].resetsBase())
            clearPixels(canvas.data(), size / 4, start ? parts[start - 1].clearColor : parts[0].clearColor);
        for (UINT i = start; i <= index; ++i) {
            if (cancel.stop_requested()) {
                next = i;
                throw E_ABORT;
            }
            const auto &part = parts[i];
            if (part.disposal == 3) {
                // Restore-previous never changes the next frame's base.
                if (i == index) {
                    memcpy(buffer.data(), canvas.data(), size);
                    draw(i, buffer);
                }
            } else {
                // A patch cleared to the background leaves no visible pixels
                // in subsequent frames, so skip decoding it during replay.
                if (i == index || part.disposal != 2)
                    draw(i, canvas);
                if (i == index)
                    memcpy(buffer.data(), canvas.data(), size);
                if (part.disposal == 2)
                    part.clear(canvas, width);
            }
        }
        next = index + 1;
        return buffer;
    }
};

static Picture gifImage(IWICImagingFactory *factory, IWICBitmapDecoder *decoder,
                        const Path &path, std::unique_ptr<InputFile> &input, const std::shared_ptr<Bytes> &member,
                        std::stop_token cancel, Region region, SIZE bounds, bool prefetch) {
    ComPtr<IWICMetadataQueryReader> header;
    check(decoder->GetMetadataQueryReader(&header));
    auto img = std::make_shared<Image>();
    img->width = meta(header.Get(), L"/logscrdesc/Width");
    img->height = meta(header.Get(), L"/logscrdesc/Height");
    auto background = gifBackground(factory, decoder, header.Get());
    UINT count = 0;
    check(decoder->GetFrameCount(&count));
    if (!count || count > 10000)
        throw E_OUTOFMEMORY;
    // Single-frame GIFs use a fitted preview and zoom tiles like other stills.
    // Their entire logical screen need never fit in a pixel buffer.
    auto size = count == 1 ? 0 : animationSize(img->width, img->height);
    bool cover = count == 1 || (prefetch && uint64_t(size) * count > previewBudget);
    std::shared_ptr<GifStream> stream;
    if (!cover && streamAnimation(count, size)) {
        stream = std::make_shared<GifStream>();
        stream->width = img->width;
        stream->height = img->height;
        stream->parts.reserve(count);
    }
    if (!cover)
        img->frames.reserve(count);
    const Bytes *base = nullptr;
    GifPart pendingClear;
    Bytes patch;
    UINT restart = 0;
    for (UINT i = 0; i < count; ++i) {
        if (cancel.stop_requested())
            throw E_ABORT;
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(i, &frame));
        auto part = gifPart(frame.Get(), *img, background);
        if (cover) {
            const auto &r = part.area;
            img->animationPreview = count > 1;
            auto area = selectArea(img->width, img->height, count == 1 ? region : Region{}, bounds);
            firstFrame(*img, area, r.x, r.y, r.w, r.h, [&](Region crop, Bytes &pixels) {
                wicPixels(factory, frame.Get(), crop, pixels);
            }, part.clearColor);
            return img;
        }
        auto &out = img->frames.emplace_back();
        out.delay = part.delay;
        if (stream) {
            if (part.resetsBase())
                restart = i;
            part.restart = restart;
            if (part.full && part.disposal == 2)
                restart = i + 1;
            stream->parts.push_back({part});
            img->hasTransparency |= part.transparent || (!part.full && !background);
            continue;
        }

        // For small GIFs the already retained frames supply the base canvas.
        // Delay clearing until composition, avoiding a copy on full replacement.
        if (!i && part.clearColor) {
            pendingClear.area = {0, 0, img->width, img->height};
            pendingClear.clearColor = part.clearColor;
        }
        if (base && !part.replacesCanvas())
            out.pixels = *base;
        else
            out.pixels.resize(size);
        if (!part.replacesCanvas() && (i || !part.full))
            pendingClear.clear(out.pixels, img->width);
        part.draw(factory, frame.Get(), img->width, out.pixels, patch, i == 0);
        if (!part.replacesCanvas() && !img->hasTransparency)
            img->hasTransparency = hasTransparency(out.pixels);
        if (part.disposal != 3) {
            base = &out.pixels;
            pendingClear = part.disposal == 2 ? part : GifPart{};
        }
    }
    if (stream) {
        if (!input || !input->data())
            input = std::make_unique<InputFile>(path, member.get());
        stream->indexBlocks(*input, cancel);
        img->frames[0].pixels = stream->decodeFrame(0, cancel, {});
        stream->member = member;
        stream->input = std::move(input);
        img->stream = std::move(stream);
    }
    return img;
}

static Picture decodeImage(const Path &path, const std::shared_ptr<Bytes> &member, std::stop_token cancel,
                           Region region, SIZE bounds, bool prefetch, bool raw, UINT &rawOrientation) {
    auto *source = member.get();
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    // Let WIC and the JPEG tile decoder read the same local file mapping.
    // Network files, removable drives and specialized codecs keep the filename
    // path. The read-only mapping must outlive the stream and decoder.
    std::unique_ptr<InputFile> input;
    auto ext = path.extension();
    // GIFs may need the compressed data throughout playback. Prefer a
    // share-delete mapping on local drives, including for larger GIFs.
    if (source || same(ext, L".jpg") || same(ext, L".jpeg") || same(ext, L".jpe") || same(ext, L".jfif") ||
        same(ext, L".png") || same(ext, L".bmp") || same(ext, L".gif"))
        input = std::make_unique<InputFile>(path, source, source || same(ext, L".gif") ? normalBudget : previewBudget,
                                            InputFile::Access::MapOnly);
    ComPtr<IWICBitmapDecoder> decoder;
    if (input && input->data()) {
        ComPtr<IWICStream> stream;
        check(factory->CreateStream(&stream));
        check(stream->InitializeFromMemory(const_cast<BYTE *>(input->data()), DWORD(input->size())));
        auto hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
        if (source)
            check(hr);
    }
    if (!decoder) {
        check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                 WICDecodeMetadataCacheOnDemand, &decoder));
    }
    GUID format{};
    check(decoder->GetContainerFormat(&format));
    if (format == GUID_ContainerFormatGif)
        return gifImage(factory.Get(), decoder.Get(), path, input, member, cancel, region, bounds, prefetch);
    if (cancel.stop_requested())
        throw E_ABORT;
    auto img = std::make_shared<Image>();
    ComPtr<IWICBitmapFrameDecode> frame;
    check(decoder->GetFrame(0, &frame));
    ComPtr<IWICMetadataQueryReader> tags;
    frame->GetMetadataQueryReader(&tags);
    UINT orientation = meta(tags.Get(), L"/app1/ifd/{ushort=274}", meta(tags.Get(), L"/ifd/{ushort=274}", 1));
    if (orientation >= 2 && orientation <= 8)
        img->orientation = orientation;
    if (raw) {
        rawOrientation = img->orientation;
        // Generic TIFF may expose a thumbnail or a monochrome sensor plane as frame 0.
        ComPtr<IWICBitmapDecoderInfo> info;
        CLSID cls{};
        if (SUCCEEDED(decoder->GetDecoderInfo(&info)) && SUCCEEDED(info->GetCLSID(&cls)) &&
            cls == CLSID_WICTiffDecoder)
            throw WINCODEC_ERR_COMPONENTNOTFOUND;
    }
    UINT w, h;
    check(frame->GetSize(&w, &h));
    if (img->orientation >= 5)
        std::swap(bounds.cx, bounds.cy);
    auto area = img->area = selectArea(w, h, region, bounds);
    if (!region.w)
        photoInfo(*img, tags.Get(), format == GUID_ContainerFormatJpeg);
    Bytes pixels(checkedSize(area.cols(), area.rows()));
    // A camera preview may have a different crop or lens correction even at
    // the same aspect ratio. Scale and crop the same frame at every zoom level.
    bool jpeg = format == GUID_ContainerFormatJpeg;
    bool useTurbo = jpeg && !area.previewW;
    if (useTurbo && (!input || !input->data())) {
        // The WIC decoder already has a filename stream. It can still read
        // the requested crop if a whole-file input buffer would not fit.
        try {
            input = std::make_unique<InputFile>(path, source, stillInputLimit(prefetch));
        } catch (HRESULT hr) {
            if (hr != E_OUTOFMEMORY)
                throw;
            useTurbo = false;
        } catch (const std::bad_alloc &) {
            useTurbo = false;
        }
    }
    if (!useTurbo || !jpegPixels(*input, w, h, area, pixels, cancel)) {
        if (cancel.stop_requested())
            throw E_ABORT;
        wicPixels(factory.Get(), frame.Get(), area, pixels, jpeg);
    }
    img->width = area.cols();
    img->height = area.rows();
    img->hasTransparency = !jpeg && hasTransparency(pixels);
    img->frames.push_back({std::move(pixels)});
    return img;
}

static Picture svgPreview(const InputFile &input, std::stop_token cancel, Region region, SIZE bounds) {
    if (cancel.stop_requested())
        throw E_ABORT;
    if (!input.size())
        throw E_FAIL;
    std::string_view xml(reinterpret_cast<const char *>(input.data()), input.size());
    std::string utf8;
    if (xml.starts_with("\xef\xbb\xbf"))
        xml.remove_prefix(3);
    else if (xml.starts_with("\xff\xfe") || xml.starts_with("\xfe\xff")) {
        if (xml.size() % 2)
            throw E_FAIL;
        wstring wide((xml.size() - 2) / 2, 0);
        memcpy(wide.data(), xml.data() + 2, xml.size() - 2);
        if (xml.starts_with("\xfe\xff"))
            for (auto &c : wide)
                c = _byteswap_ushort(c);
        auto convert = [&](char *out, int size) {
            int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), int(wide.size()), out, size,
                                        nullptr, nullptr);
            if (!n)
                throw E_FAIL;
            return n;
        };
        utf8.resize(convert(nullptr, 0));
        convert(utf8.data(), int(utf8.size()));
        xml = utf8;
    }
    std::unique_ptr<lunasvg::Document> doc;
    try {
        doc = lunasvg::Document::loadFromData(xml.data(), xml.size());
    } catch (const std::length_error &) {
        throw E_OUTOFMEMORY;
    }
    if (!doc)
        throw E_FAIL;
    float width = doc->width(), height = doc->height();
    if (!(width > 0 && width <= 1000000 && height > 0 && height <= 1000000))
        throw E_FAIL;
    UINT w = UINT(std::max(1L, std::lround(width))), h = UINT(std::max(1L, std::lround(height)));
    auto img = std::make_shared<Image>();
    img->designSource = Image::DesignSource::Svg;
    auto area = img->area = region.w ? selectArea(w, h, region, bounds) : previewRegion(w, h, bounds, true);
    img->width = area.cols();
    img->height = area.rows();
    auto &pixels = img->frames.emplace_back().pixels;
    pixels.resize(checkedSize(img->width, img->height));
    if (cancel.stop_requested())
        throw E_ABORT;
    // LunaSVG's native premultiplied ARGB32 is BGRA in memory on Windows.
    // Render directly into the display buffer, preserving the full viewport
    // for viewBox, gradients and percentages even when drawing a crop.
    lunasvg::Bitmap bitmap(pixels.data(), int(img->width), int(img->height), int(img->width * 4));
    float sx = float(img->width) / area.w, sy = float(img->height) / area.h;
    doc->render(bitmap, lunasvg::Matrix(sx * w / width, 0, 0, sy * h / height, -sx * area.x, -sy * area.y));
    if (cancel.stop_requested())
        throw E_ABORT;
    img->hasTransparency = hasTransparency(pixels);
    return img;
}

Picture decode(const ImageFile &file, std::stop_token cancel, Region region, SIZE bounds, bool prefetch,
               const Image *reference, RawMode mode, const FileStamp *stamp) {
    const Path &path = file.path;
    auto source = file.archive ? archiveData(file, cancel, prefetch) : nullptr;
    // A detail tile must use exactly the same crop as its base image. Pin the
    // chosen JPEG and its offset, or keep using the full RAW decoder.
    if (reference && reference->rawSource == Image::RawSource::EmbeddedPreview)
        return embeddedJpeg(path, source.get(), cancel, region, bounds, reference->orientation, prefetch, reference);
    bool raw = cameraRaw(path);
    UINT orientation = 0;
    Picture img;
    bool previewFirst = raw && !reference && mode == RawMode::Preview;
    bool psd = same(path.extension(), L".psd");
    if (same(path.extension(), L".webp")) {
        img = webp(path, source, cancel, region, bounds, prefetch);
    } else if (same(path.extension(), L".svg")) {
        img = svgPreview(InputFile(path, source.get(), 32u << 20), cancel, region, bounds);
    } else if (psd || same(path.extension(), L".ai")) {
        InputFile data(path, source.get(), 2ull << 30);
        img = designPreview(psd, {data.data(), data.size()}, file.archive ? nullptr : &path, cancel,
                            region, bounds, reference);
    } else if (previewFirst) {
        try {
            img = embeddedJpeg(path, source.get(), cancel, region, bounds, orientation, prefetch);
        } catch (HRESULT hr) {
            if (hr == E_ABORT || hr == E_OUTOFMEMORY || cancel.stop_requested())
                throw;
            // A RAW without a readable embedded JPEG can still be opened by WIC.
        }
    }
    if (!img) {
        try {
            img = decodeImage(path, source, cancel, region, bounds, prefetch, raw, orientation);
            if (raw)
                img->rawSource = Image::RawSource::Decoded;
        } catch (HRESULT hr) {
            if (!raw || previewFirst || reference || hr == E_ABORT || hr == E_OUTOFMEMORY || cancel.stop_requested())
                throw;
            img = embeddedJpeg(path, source.get(), cancel, region, bounds, orientation, prefetch);
        }
    }
    if (!region.w) {
        auto ext = path.extension().wstring();
        if (!ext.empty())
            ext.erase(0, 1);
        CharUpperBuffW(ext.data(), DWORD(ext.size()));
        if (img->designSource == Image::DesignSource::Composite)
            ext += L" 合并预览";
        else if (img->designSource == Image::DesignSource::FirstPage)
            ext += L" 第 1 页预览";
        else if (img->designSource == Image::DesignSource::Thumbnail)
            ext += L" 内嵌缩略图";
        std::error_code ec;
        // The loader already queried the file identity and verifies it after
        // decoding. Avoid another metadata request, especially over SMB.
        auto bytes = source ? source->size() : stamp ? stamp->size : fs::file_size(path, ec);
        if (!ec)
            ext += L"  " +
                   (bytes >= 1048576 ? number(bytes / 1048576.) + L" MiB" : number(bytes / 1024.) + L" KiB");
        img->metadata.insert(img->metadata.begin(), ext);
    }
    return img;
}
