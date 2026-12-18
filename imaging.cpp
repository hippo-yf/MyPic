#include "viewer.h"
#include <cmath>
#include <fstream>
#include <turbojpeg.h>
#include <webp/demux.h>
#include <wincodec.h>

static constexpr size_t budget = 512ull << 20;
static size_t checkedSize(UINT w, UINT h) {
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
    InputFile(const Path &path, const Bytes *source) : memory(source) {
        if (memory) {
            length = memory->size();
            return;
        }
        auto root = path.root_path().wstring();
        if (!root.empty() && GetDriveTypeW(root.c_str()) == DRIVE_FIXED) {
            HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER size{};
                if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= LONGLONG(budget)) {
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
    }
    PropVariantClear(&v);
    return fallback;
}
static Region selectArea(UINT w, UINT h, Region region, SIZE bounds) {
    if (!w || !h || w > INT_MAX || h > INT_MAX)
        throw E_FAIL;
    if (region.w) {
        if (region.x >= w || region.y >= h || region.w > w - region.x || region.h > h - region.y)
            throw E_ABORT;
        return region;
    }
    return previewRegion(w, h, bounds);
}
Region previewRegion(UINT w, UINT h, SIZE bounds) {
    Region area{0, 0, w, h, 1};
    // Bounds are physical pixels, already adjusted for EXIF and viewer chrome.
    if (bounds.cx > 0 && bounds.cy > 0) {
        double fit = std::min({1., double(bounds.cx) / w, double(bounds.cy) / h,
                               8192. / std::max(w, h), std::sqrt(double(previewBudget / 4) / w / h)});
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
static void wicPixels(IWICImagingFactory *, IWICBitmapSource *, Region, Bytes &);
// Large animations share the same preview budget as still images. Keep a
// fitted first frame until the user actually navigates to the animation.
static void animationCover(Image &img, SIZE bounds) {
    auto area = previewRegion(img.width, img.height, bounds);
    auto &pixels = img.frames.front().pixels;
    if (area.cols() != img.width || area.rows() != img.height) {
        Bytes scaled(checkedSize(area.cols(), area.rows()));
        ComPtr<IWICImagingFactory> factory;
        check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)));
        ComPtr<IWICBitmap> bitmap;
        check(factory->CreateBitmapFromMemory(img.width, img.height, GUID_WICPixelFormat32bppPBGRA,
                                              img.width * 4, UINT(pixels.size()), pixels.data(), &bitmap));
        wicPixels(factory.Get(), bitmap.Get(), area, scaled);
        pixels.swap(scaled);
    }
    img.area = area;
    img.width = area.cols();
    img.height = area.rows();
    img.animationPreview = true;
}
static Picture webp(const Path &path, const Bytes *source, std::stop_token cancel, Region region, SIZE bounds, bool prefetch) {
    InputFile bytes(path, source);
    WebPDecoderConfig cfg{};
    if (!WebPInitDecoderConfig(&cfg) ||
        WebPGetFeatures(bytes.data(), bytes.size(), &cfg.input) != VP8_STATUS_OK)
        throw E_FAIL;
    if (!cfg.input.has_animation) {
        auto img = std::make_shared<Image>();
        auto r = selectArea(cfg.input.width, cfg.input.height, region, bounds);
        img->area = r;
        img->width = r.cols();
        img->height = r.rows();
        Bytes pixels(checkedSize(img->width, img->height));
        auto &opt = cfg.options;
        opt.use_threads = 1;
        opt.use_cropping = region.w != 0;
        opt.crop_left = r.x;
        opt.crop_top = r.y;
        opt.crop_width = r.w;
        opt.crop_height = r.h;
        opt.use_scaling = r.step > 1 || r.previewW;
        opt.scaled_width = img->width;
        opt.scaled_height = img->height;
        cfg.output.colorspace = MODE_bgrA;
        cfg.output.is_external_memory = 1;
        cfg.output.u.RGBA = {pixels.data(), int(img->width * 4), pixels.size()};
        auto status = WebPDecode(bytes.data(), bytes.size(), &cfg);
        WebPFreeDecBuffer(&cfg.output);
        if (status != VP8_STATUS_OK)
            throw E_FAIL;
        img->frames.push_back({std::move(pixels)});
        return img;
    }
    WebPData data{bytes.data(), bytes.size()};
    WebPAnimDecoderOptions options{};
    WebPAnimDecoderOptionsInit(&options);
    options.color_mode = MODE_bgrA;
    options.use_threads = 1;
    std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(
        WebPAnimDecoderNew(&data, &options), WebPAnimDecoderDelete);
    WebPAnimInfo info{};
    if (!decoder || !WebPAnimDecoderGetInfo(decoder.get(), &info))
        throw E_FAIL;
    auto img = std::make_shared<Image>();
    size_t size = checkedSize(img->width = info.canvas_width, img->height = info.canvas_height);
    if (!info.frame_count || info.frame_count > 10000 || info.frame_count > budget / size)
        throw E_OUTOFMEMORY;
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
        if (prefetch && info.frame_count > previewBudget / size) {
            animationCover(*img, bounds);
            break;
        }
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

// A RAW file can contain a small thumbnail, a camera-rendered JPEG and
// lossless JPEG sensor data. Only consider ordinary 8-bit display images.
static Picture embeddedJpeg(const Path &path, const Bytes *source, std::stop_token cancel, Region region, SIZE bounds,
                            UINT orientation) {
    InputFile file(path, source);
    size_t best = 0;
    uint64_t largest = 0;
    unsigned probes = 0;
    for (size_t i = 0; i + 3 < file.size() && probes < 64; ++i) {
        if (!(i & 0xffff) && cancel.stop_requested())
            throw E_ABORT;
        auto p = file.data() + i;
        if (p[0] != 0xff || p[1] != 0xd8 || p[2] != 0xff)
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
    orientation = meta(tags.Get(), L"/app1/ifd/{ushort=274}", orientation);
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
    if (gif) {
        ComPtr<IWICMetadataQueryReader> header;
        check(decoder->GetMetadataQueryReader(&header));
        img->width = meta(header.Get(), L"/logscrdesc/Width");
        img->height = meta(header.Get(), L"/logscrdesc/Height");
        check(decoder->GetFrameCount(&count));
        auto size = checkedSize(img->width, img->height);
        if (!count || count > 10000 || count > budget / size)
            throw E_OUTOFMEMORY;
        canvas.resize(size);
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
        if (!gif) {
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
            img->frames.push_back({std::move(pixels)});
            break;
        }
        UINT x = meta(tags.Get(), L"/imgdesc/Left"), y = meta(tags.Get(), L"/imgdesc/Top");
        UINT disposal = meta(tags.Get(), L"/grctlext/Disposal");
        UINT delay = meta(tags.Get(), L"/grctlext/Delay", 10) * 10;
        if (x > img->width || w > img->width - x || y > img->height || h > img->height - y)
            throw E_FAIL;
        Bytes previous;
        if (disposal == 3)
            previous = canvas;
        for (UINT row = 0; row < h; row++) {
            BYTE *dest = canvas.data() + ((row + y) * img->width + x) * 4;
            BYTE *line = pixels.data() + row * w * 4;
            for (UINT k = 0; k < w * 4; k += 4)
                if (line[k + 3])
                    memcpy(dest + k, line + k, 4);
        }
        img->frames.push_back({canvas, delay < 20 ? 100 : delay});
        if (prefetch && count > previewBudget / canvas.size()) {
            animationCover(*img, bounds);
            break;
        }
        if (disposal == 3)
            canvas.swap(previous);
        if (disposal == 2)
            for (UINT row = 0; row < h; row++)
                memset(canvas.data() + ((row + y) * img->width + x) * 4, 0, w * 4);
    }
    return img;
}

Picture decode(const ImageFile &file, std::stop_token cancel, Region region, SIZE bounds, bool prefetch) {
    const Path &path = file.path;
    auto source = file.archive ? archiveData(file, cancel, prefetch) : nullptr;
    bool raw = cameraRaw(path);
    UINT orientation = 1;
    Picture img;
    try {
        img = decodeImage(path, source.get(), cancel, region, bounds, prefetch, raw, orientation);
        if (raw)
            img->rawSource = Image::RawSource::Decoded;
    } catch (HRESULT hr) {
        if (!raw || hr == E_ABORT || hr == E_OUTOFMEMORY || cancel.stop_requested())
            throw;
        img = embeddedJpeg(path, source.get(), cancel, region, bounds, orientation);
        img->rawSource = Image::RawSource::EmbeddedPreview;
    }
    if (!region.w) {
        auto ext = path.extension().wstring();
        if (!ext.empty())
            ext.erase(0, 1);
        CharUpperBuffW(ext.data(), DWORD(ext.size()));
        std::error_code ec;
        auto bytes = source ? source->size() : fs::file_size(path, ec);
        if (!ec)
            ext += L"  " +
                   (bytes >= 1048576 ? number(bytes / 1048576.) + L" MiB" : number(bytes / 1024.) + L" KiB");
        img->metadata.insert(img->metadata.begin(), ext);
    }
    return img;
}
