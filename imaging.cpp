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

static constexpr size_t budget = 512ull << 20;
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
size_t checkedSize(UINT w, UINT h) {
    if (!w || !h || w > 65535 || h > 65535 || size_t(w) * h > budget / 4)
        throw E_OUTOFMEMORY;
    return size_t(w) * h * 4;
}
// Use the system file cache directly for local compressed data. Removable
// media and network paths keep buffered reads so read errors remain recoverable.
class InputFile {
    Bytes buffer;
    const BYTE *view = nullptr;
    const Bytes *memory = nullptr;
    size_t length = 0;

  public:
    InputFile(const Path &path, const Bytes *source, size_t maxBytes = budget) : memory(source) {
        if (memory) {
            length = memory->size();
            if (length > maxBytes)
                throw E_OUTOFMEMORY;
            return;
        }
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
        if (view)
            return;
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        auto n = in.tellg();
        if (n > std::streamoff(maxBytes))
            throw E_OUTOFMEMORY;
        if (n <= 0 || n > std::streamoff(budget))
            throw E_FAIL;
        length = static_cast<size_t>(n);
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
    const BYTE *data() const { return memory ? memory->data() : view ? view : buffer.data(); }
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
Region previewRegion(UINT w, UINT h, SIZE bounds, bool scalable) {
    Region area{0, 0, w, h, 1};
    // Bounds are physical pixels, already adjusted for EXIF and viewer chrome.
    if (bounds.cx > 0 && bounds.cy > 0) {
        double fit = std::min({double(bounds.cx) / w, double(bounds.cy) / h, 8192. / std::max(w, h),
                               std::sqrt(double(previewBudget / 4) / w / h)});
        if (!scalable)
            fit = std::min(1., fit);
        UINT width = std::max(1L, std::lround(w * fit));
        UINT height = std::max(1L, std::lround(h * fit));
        if (uint64_t(width) * height > previewBudget / 4) {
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

// The first frame can cover a subrectangle of a transparent animation canvas.
// Scale that rectangle before compositing, without allocating a full-size canvas.
template<class Decode>
static void animationCover(Image &img, SIZE bounds, UINT x, UINT y, UINT w, UINT h, Decode decodeFrame,
                           WICColor background = 0) {
    auto area = previewRegion(img.width, img.height, bounds);
    auto edge = [](UINT pos, UINT size, UINT scaled) {
        return UINT((uint64_t(pos) * scaled + size / 2) / size);
    };
    UINT left = edge(x, img.width, area.cols()), right = edge(x + w, img.width, area.cols());
    UINT top = edge(y, img.height, area.rows()), bottom = edge(y + h, img.height, area.rows());
    auto &canvas = img.frames.emplace_back().pixels;
    canvas.resize(checkedSize(area.cols(), area.rows()));
    if (background && (left || top || right != area.cols() || bottom != area.rows()))
        clearPixels(canvas.data(), canvas.size() / 4, background);
    if (left < right && top < bottom) {
        Region frame{0, 0, w, h, 1, right - left, bottom - top};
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
    img.animationPreview = true;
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

static Picture webp(const Path &path, const Bytes *source, std::stop_token cancel, Region region,
                    SIZE bounds, bool prefetch) {
    InputFile bytes(path, source);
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
    WebPData data{bytes.data(), bytes.size()};
    // Check dimensions and total decoded size before WebPAnimDecoderNew allocates
    // its pair of compositing canvases.
    size_t size = checkedSize(img->width = info.width, img->height = info.height);
    std::unique_ptr<WebPDemuxer, decltype(&WebPDemuxDelete)> demux(WebPDemux(&data), WebPDemuxDelete);
    if (!demux)
        throw E_FAIL;
    auto count = WebPDemuxGetI(demux.get(), WEBP_FF_FRAME_COUNT);
    if (!count || count > 10000 || count > budget / size)
        throw E_OUTOFMEMORY;
    if (prefetch && count > previewBudget / size) {
        WebPIterator it{};
        if (!WebPDemuxGetFrame(demux.get(), 1, &it))
            throw E_FAIL;
        std::unique_ptr<WebPIterator, decltype(&WebPDemuxReleaseIterator)> release(&it, WebPDemuxReleaseIterator);
        if (it.x_offset < 0 || it.y_offset < 0 || it.width <= 0 || it.height <= 0 ||
            it.width > info.width - it.x_offset || it.height > info.height - it.y_offset)
            throw E_FAIL;
        animationCover(*img, bounds, it.x_offset, it.y_offset, it.width, it.height, [&](Region r, Bytes &pixels) {
            webpPixels(it.fragment.bytes, it.fragment.size, r, pixels);
        });
        return img;
    }
    demux.reset();
    img->frames.reserve(count);
    WebPAnimDecoderOptions options{};
    WebPAnimDecoderOptionsInit(&options);
    options.color_mode = MODE_bgrA;
    options.use_threads = 1;
    std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(
        WebPAnimDecoderNew(&data, &options), WebPAnimDecoderDelete);
    if (!decoder)
        throw E_FAIL;
    int last = 0;
    while (WebPAnimDecoderHasMoreFrames(decoder.get())) {
        if (cancel.stop_requested())
            throw E_ABORT;
        BYTE *p = nullptr;
        int time = 0;
        if (img->size() + size > budget || img->frames.size() >= 10000)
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

static bool jpegPixels(const Path &path, const Bytes *source, UINT w, UINT h, Region area, Bytes &pixels, std::stop_token cancel) {
    InputFile bytes(path, source);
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

static void wicPixels(IWICImagingFactory *factory, IWICBitmapSource *frame, Region area, Bytes &pixels) {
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
    if (area.step > 1 || area.previewW) {
        ComPtr<IWICBitmapScaler> scaler;
        check(factory->CreateBitmapScaler(&scaler));
        check(scaler->Initialize(source.Get(), area.cols(), area.rows(), WICBitmapInterpolationModeFant));
        source = scaler;
    }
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
                            SIZE bounds, UINT orientation, const Image *reference = nullptr) {
    InputFile file(path, source);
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

static Picture decodeImage(const Path &path, Bytes *source, std::stop_token cancel, Region region, SIZE bounds,
                           bool prefetch, bool raw, UINT &rawOrientation) {
    if (same(path.extension(), L".webp"))
        return webp(path, source, cancel, region, bounds, prefetch);
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
    ComPtr<IWICBitmapDecoder> decoder;
    if (source) {
        ComPtr<IWICStream> stream;
        check(factory->CreateStream(&stream));
        check(stream->InitializeFromMemory(source->data(), DWORD(source->size())));
        check(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder));
    } else {
        check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                 WICDecodeMetadataCacheOnDemand, &decoder));
    }
    GUID format{};
    check(decoder->GetContainerFormat(&format));
    bool gif = format == GUID_ContainerFormatGif;
    auto img = std::make_shared<Image>();
    UINT count = 1;
    Bytes canvas;
    WICColor background = 0;
    bool cover = false;
    if (gif) {
        ComPtr<IWICMetadataQueryReader> header;
        check(decoder->GetMetadataQueryReader(&header));
        img->width = meta(header.Get(), L"/logscrdesc/Width");
        img->height = meta(header.Get(), L"/logscrdesc/Height");
        background = gifBackground(factory.Get(), decoder.Get(), header.Get());
        check(decoder->GetFrameCount(&count));
        auto size = checkedSize(img->width, img->height);
        if (!count || count > 10000 || count > budget / size)
            throw E_OUTOFMEMORY;
        cover = prefetch && count > previewBudget / size;
        if (!cover) {
            canvas.resize(size);
            img->frames.reserve(count);
        }
    }
    for (UINT i = 0; i < count; i++) {
        if (cancel.stop_requested())
            throw E_ABORT;
        ComPtr<IWICBitmapFrameDecode> frame;
        check(decoder->GetFrame(i, &frame));
        ComPtr<IWICMetadataQueryReader> tags;
        frame->GetMetadataQueryReader(&tags);
        UINT orientation =
            meta(tags.Get(), L"/app1/ifd/{ushort=274}", meta(tags.Get(), L"/ifd/{ushort=274}", 1));
        if (!gif && orientation >= 2 && orientation <= 8)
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
        Region area{0, 0, w, h, 1};
        UINT x = 0, y = 0;
        WICColor clearColor = 0;
        if (gif) {
            x = meta(tags.Get(), L"/imgdesc/Left");
            y = meta(tags.Get(), L"/imgdesc/Top");
            if (!w || !h || x > img->width || w > img->width - x || y > img->height || h > img->height - y)
                throw E_FAIL;
            // A frame with a transparent index clears to transparent. Otherwise
            // restoring the background must reveal the GIF's global palette color.
            if (!meta(tags.Get(), L"/grctlext/TransparencyFlag"))
                clearColor = background;
            if (cover) {
                animationCover(*img, bounds, x, y, w, h, [&](Region r, Bytes &pixels) {
                    wicPixels(factory.Get(), frame.Get(), r, pixels);
                }, clearColor);
                return img;
            }
        } else {
            if (img->orientation >= 5)
                std::swap(bounds.cx, bounds.cy);
            area = selectArea(w, h, region, bounds);
            if (!region.w) {
                photoInfo(*img, tags.Get(), format == GUID_ContainerFormatJpeg);
            }
            img->area = area;
        }
        auto bytes = checkedSize(area.cols(), area.rows());
        Bytes pixels(bytes);
        // A camera preview may have a different crop or lens correction even at
        // the same aspect ratio. Scale and crop the same frame at every zoom level.
        if (area.previewW || format != GUID_ContainerFormatJpeg || !jpegPixels(path, source, w, h, area, pixels, cancel)) {
            if (cancel.stop_requested())
                throw E_ABORT;
            wicPixels(factory.Get(), frame.Get(), area, pixels);
        }
        if (!gif) {
            img->width = area.cols();
            img->height = area.rows();
            img->hasTransparency = format != GUID_ContainerFormatJpeg && hasTransparency(pixels);
            img->frames.push_back({std::move(pixels)});
            break;
        }
        UINT disposal = meta(tags.Get(), L"/grctlext/Disposal");
        UINT delay = meta(tags.Get(), L"/grctlext/Delay", 10) * 10;
        // Restore-previous only needs the unchanged canvas and the output frame.
        bool restore = disposal == 3 && i + 1 < count;
        if (!i && clearColor && (restore || w != img->width || h != img->height))
            clearPixels(canvas.data(), canvas.size() / 4, clearColor);
        if (restore)
            img->frames.push_back({canvas});
        auto &destCanvas = restore ? img->frames.back().pixels : canvas;
        for (UINT row = 0; row < h; row++) {
            BYTE *dest = destCanvas.data() + ((row + y) * img->width + x) * 4;
            BYTE *line = pixels.data() + row * w * 4;
            for (UINT k = 0; k < w * 4; k += 4)
                if (line[k + 3])
                    memcpy(dest + k, line + k, 4);
        }
        if (!restore)
            img->frames.push_back({i + 1 == count ? std::move(canvas) : canvas});
        img->frames.back().delay = delay < 20 ? 100 : delay;
        if (!img->hasTransparency)
            img->hasTransparency = hasTransparency(img->frames.back().pixels);
        if (disposal == 2 && i + 1 < count)
            for (UINT row = 0; row < h; row++)
                clearPixels(canvas.data() + ((row + y) * img->width + x) * 4, w, clearColor);
    }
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
               const Image *reference, RawMode mode) {
    const Path &path = file.path;
    auto source = file.archive ? archiveData(file, cancel, prefetch) : nullptr;
    // A detail tile must use exactly the same crop as its base image. Pin the
    // chosen JPEG and its offset, or keep using the full RAW decoder.
    if (reference && reference->rawSource == Image::RawSource::EmbeddedPreview)
        return embeddedJpeg(path, source.get(), cancel, region, bounds, reference->orientation, reference);
    bool raw = cameraRaw(path);
    UINT orientation = 0;
    Picture img;
    bool previewFirst = raw && !reference && mode == RawMode::Preview;
    bool psd = same(path.extension(), L".psd");
    if (same(path.extension(), L".svg")) {
        img = svgPreview(InputFile(path, source.get(), 32u << 20), cancel, region, bounds);
    } else if (psd || same(path.extension(), L".ai")) {
        InputFile data(path, source.get(), 2ull << 30);
        img = designPreview(psd, {data.data(), data.size()}, file.archive ? nullptr : &path, cancel,
                            region, bounds, reference);
    } else if (previewFirst) {
        try {
            img = embeddedJpeg(path, source.get(), cancel, region, bounds, orientation);
        } catch (HRESULT hr) {
            if (hr == E_ABORT || hr == E_OUTOFMEMORY || cancel.stop_requested())
                throw;
            // A RAW without a readable embedded JPEG can still be opened by WIC.
        }
    }
    if (!img) {
        try {
            img = decodeImage(path, source.get(), cancel, region, bounds, prefetch, raw, orientation);
            if (raw)
                img->rawSource = Image::RawSource::Decoded;
        } catch (HRESULT hr) {
            if (!raw || previewFirst || reference || hr == E_ABORT || hr == E_OUTOFMEMORY || cancel.stop_requested())
                throw;
            img = embeddedJpeg(path, source.get(), cancel, region, bounds, orientation);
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
        auto bytes = source ? source->size() : fs::file_size(path, ec);
        if (!ec)
            ext += L"  " +
                   (bytes >= 1048576 ? number(bytes / 1048576.) + L" MiB" : number(bytes / 1024.) + L" KiB");
        img->metadata.insert(img->metadata.begin(), ext);
    }
    return img;
}
