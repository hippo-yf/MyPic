#include "design.h"
#include <cmath>
#include <cstring>
#include <future>
#include <string_view>
#include <shcore.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>

namespace {
using Data = std::span<const BYTE>;
using Source = Image::DesignSource;
constexpr size_t thumbnailLimit = 16 << 20;

void checkCancel(std::stop_token cancel) {
    if (cancel.stop_requested())
        throw E_ABORT;
}

struct Reader {
    Data bytes;
    Data take(size_t n) {
        if (n > bytes.size())
            throw E_FAIL;
        auto part = bytes.first(n);
        bytes = bytes.subspan(n);
        return part;
    }
    UINT u16() {
        auto p = take(2);
        return (UINT(p[0]) << 8) | p[1];
    }
    UINT u32() {
        auto p = take(4);
        return (UINT(p[0]) << 24) | (UINT(p[1]) << 16) | (UINT(p[2]) << 8) | p[3];
    }
    Data section() { return take(u32()); }
};

ComPtr<IStream> memoryStream(Data bytes) {
    ComPtr<IStream> stream;
    stream.Attach(SHCreateMemStream(bytes.data(), UINT(bytes.size())));
    if (!stream)
        throw E_OUTOFMEMORY;
    return stream;
}

Picture thumbnail(Data bytes, Region region, SIZE bounds, bool bgr = false) {
    if (bytes.size() < 4 || bytes.size() > thumbnailLimit ||
        !((bytes[0] == 0xff && bytes[1] == 0xd8 && bytes[2] == 0xff) ||
          !memcmp(bytes.data(), "II*\0", 4) || !memcmp(bytes.data(), "MM\0*", 4)))
        throw E_FAIL;
    auto img = decodeStill(memoryStream(bytes).Get(), region, bounds);
    if (bgr) {
        auto &pixels = img->frames.front().pixels;
        for (size_t i = 0; i < pixels.size(); i += 4)
            std::swap(pixels[i], pixels[i + 2]);
    }
    img->designSource = Source::Thumbnail;
    return img;
}

// PSD PackBits packets cannot extend into the next channel row.
void unpack(Data packed, Bytes &row) {
    Reader src{packed};
    size_t pos = 0;
    while (!src.bytes.empty()) {
        UINT n = src.take(1)[0];
        if (n == 128)
            continue;
        size_t count = n < 128 ? n + 1 : 257 - n;
        if (count > row.size() - pos)
            throw E_FAIL;
        if (n < 128)
            memcpy(row.data() + pos, src.take(count).data(), count);
        else
            memset(row.data() + pos, src.take(1)[0], count);
        pos += count;
    }
    if (pos != row.size())
        throw E_FAIL;
}

// Extra channels may be selections or spot colors. Use only the merged
// transparency declared by a negative layer count or a dedicated layer tag.
bool mergedAlpha(Reader layers) {
    if (layers.bytes.size() < 4)
        return false;
    auto info = layers.section();
    if (info.size() >= 2 && (info[0] & 0x80))
        return true;
    if (layers.bytes.size() < 4)
        return false;
    layers.section(); // global layer mask
    while (layers.bytes.size() >= 12) {
        if (layers.u32() != 0x3842494d)
            break;
        UINT tag = layers.u32();
        if (tag == 0x4d74726e || tag == 0x4d743136) // Mtrn or Mt16
            return true;
        auto block = layers.section();
        if (tag == 0x4c723136 && block.size() >= 2 && (block[0] & 0x80)) // Lr16
            return true;
        layers.take(block.size() & 1);
    }
    return false;
}

struct Psd {
    UINT channels, height, width, depth, mode;
    bool merged = true, bgr = false;
    Data thumb;

    void resources(Reader r, std::stop_token cancel) {
        while (!r.bytes.empty()) {
            checkCancel(cancel);
            if (r.u32() != 0x3842494d) // 8BIM
                throw E_FAIL;
            auto id = r.u16();
            UINT name = r.take(1)[0];
            r.take(name + 1 - (name & 1));
            auto body = r.section();
            if ((id == 1036 || (id == 1033 && thumb.empty())) && body.size() > 28 &&
                Reader{body}.u32() == 1) {
                thumb = body.subspan(28);
                bgr = id == 1033; // Photoshop 4 stored thumbnail channels in BGR order.
            } else if (id == 1057 && body.size() >= 5) {
                merged = body[4] != 0; // Version Info: hasRealMergedData
            }
            r.take(body.size() & 1);
        }
    }

    Picture composite(Reader src, Region region, SIZE bounds, std::stop_token cancel) const {
        const UINT colors = mode == 1 ? 1 : mode == 3 ? 3 : mode == 4 ? 4 : 0;
        if (!merged || !colors || channels < colors || (depth != 8 && depth != 16))
            throw E_FAIL;
        Reader layers{src.section()};
        bool alpha = channels > colors && mergedAlpha(layers);
        UINT compression = src.u16();
        if (compression > 1)
            throw E_FAIL;
        const UINT stride = depth / 8;
        const UINT rowSize = width * stride;
        Reader lengths{compression ? src.take(size_t(channels) * height * 2) : Data{}};
        if (!compression && src.bytes.size() < size_t(colors + alpha) * height * rowSize)
            throw E_FAIL;

        auto img = std::make_shared<Image>();
        img->designSource = Source::Composite;
        auto area = img->area = selectArea(width, height, region, bounds);
        UINT w = img->width = area.cols(), h = img->height = area.rows();
        auto &pixels = img->frames.emplace_back().pixels;
        pixels.resize(checkedSize(w, h), 255);

        // Stream the planar composite into the requested view. Keep one row
        // and one accumulator, even for a very large layered document.
        auto edge = [](UINT i, UINT size, UINT scaled) { return (i * size + scaled / 2) / scaled; };
        if (w > area.w || h > area.h)
            throw E_FAIL;
        std::vector<UINT> xs(w + 1);
        for (UINT i = 0; i <= w; ++i)
            xs[i] = area.x + edge(i, area.w, w);
        Bytes row(rowSize);
        std::vector<uint64_t> sums(w);
        for (UINT c = 0; c < colors + alpha; ++c) {
            UINT out = 0, top = area.y, bottom = area.y + edge(1, area.h, h);
            for (UINT y = 0; y < height; ++y) {
                checkCancel(cancel);
                auto data = src.take(compression ? lengths.u16() : rowSize);
                if (y < top || out == h)
                    continue;
                if (compression) {
                    unpack(data, row);
                    data = row;
                }
                for (UINT x = 0; x < w; ++x) {
                    UINT sum = 0;
                    for (UINT i = xs[x] * stride; i < xs[x + 1] * stride; i += stride)
                        sum += data[i]; // high byte of the big-endian 16-bit sample
                    sums[x] += sum;
                }
                if (y + 1 != bottom)
                    continue;
                BYTE *dest = pixels.data() + size_t(out) * w * 4;
                for (UINT x = 0; x < w; ++x, dest += 4) {
                    UINT count = (xs[x + 1] - xs[x]) * (bottom - top);
                    BYTE value = BYTE((sums[x] + count / 2) / count);
                    sums[x] = 0;
                    if (c == colors) {
                        dest[3] = value;
                        img->hasTransparency |= value != 255;
                        // Photoshop mattes merged RGB against white. Removing
                        // the white contribution gives premultiplied BGRA.
                        for (int k = 0; k < 3; ++k)
                            dest[k] = BYTE(std::max(0, dest[k] + value - 255));
                    } else if (mode == 1) {
                        dest[0] = dest[1] = dest[2] = value;
                    } else if (c == 3) {
                        // Photoshop stores inverted CMYK samples.
                        for (int k = 0; k < 3; ++k)
                            dest[k] = BYTE((dest[k] * value + 127) / 255);
                    } else {
                        dest[2 - c] = value;
                    }
                }
                ++out;
                top = bottom;
                bottom = area.y + edge(out + 1, area.h, h);
            }
        }
        return img;
    }
};

Picture photoshop(Data bytes, Region region, SIZE bounds, Source source, std::stop_token cancel) {
    Reader src{bytes};
    if (src.u32() != 0x38425053 || src.u16() != 1) // 8BPS
        throw E_FAIL;
    src.take(6);
    Psd psd{src.u16(), src.u32(), src.u32(), src.u16(), src.u16()};
    if (!psd.width || !psd.height || psd.width > 30000 || psd.height > 30000 ||
        !psd.channels || psd.channels > 56)
        throw E_FAIL;
    src.section(); // color mode data
    psd.resources({src.section()}, cancel);
    if (source != Source::Thumbnail) {
        try {
            return psd.composite(src, region, bounds, cancel);
        } catch (HRESULT hr) {
            if (source != Source::None || hr != E_FAIL || psd.thumb.empty())
                throw;
        }
    }
    checkCancel(cancel);
    return thumbnail(psd.thumb, region, bounds, psd.bgr);
}

namespace pdf = winrt::Windows::Data::Pdf;
namespace streams = winrt::Windows::Storage::Streams;

template <typename Async> auto waitFor(const Async &operation, std::stop_token cancel) {
    std::stop_callback stop(cancel, [&]() noexcept {
        try {
            operation.Cancel();
        } catch (...) {
            // The operation may already have completed.
        }
    });
    return operation.get();
}

Picture pdfPage(Data bytes, const Path *diskFile, Region region, SIZE bounds, std::stop_token cancel) {
    // The viewer's COM apartments are STA. WinRT blocking waits must run
    // in an MTA, including when the caller is the prefetch worker.
    return std::async(std::launch::async, [&]() -> Picture {
        try {
            winrt::init_apartment();
            struct Uninit {
                ~Uninit() { winrt::uninit_apartment(); }
            } uninit;
            checkCancel(cancel);
            ComPtr<IStream> input;
            if (diskFile)
                check(SHCreateStreamOnFileEx(diskFile->c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, 0, FALSE,
                                             nullptr, &input));
            else
                input = memoryStream(bytes);
            streams::IRandomAccessStream stream{nullptr};
            check(CreateRandomAccessStreamOverStream(input.Get(), BSOS_DEFAULT, winrt::guid_of<decltype(stream)>(),
                                                     winrt::put_abi(stream)));
            auto doc = waitFor(pdf::PdfDocument::LoadFromStreamAsync(stream), cancel);
            if (!doc.PageCount())
                throw E_FAIL;
            auto page = doc.GetPage(0);
            auto size = page.Size();
            if (!std::isfinite(size.Width) || !std::isfinite(size.Height) || size.Width <= 0 || size.Height <= 0)
                throw E_FAIL;
            // Define a stable zoom coordinate system for vector art. Render
            // only the window or the visible crop, never the entire zoomed page.
            double scale = std::min(3., 16384. / std::max(size.Width, size.Height));
            UINT w = UINT(std::max(1L, std::lround(size.Width * scale)));
            UINT h = UINT(std::max(1L, std::lround(size.Height * scale)));
            Region area = selectArea(w, h, region, bounds);
            checkedSize(area.cols(), area.rows());
            pdf::PdfPageRenderOptions options;
            if (area.w != w || area.h != h) {
                options.SourceRect({size.Width * area.x / w, size.Height * area.y / h,
                                    size.Width * area.w / w, size.Height * area.h / h});
            }
            options.DestinationWidth(area.cols());
            options.DestinationHeight(area.rows());
            streams::InMemoryRandomAccessStream output;
            waitFor(page.RenderToStreamAsync(output, options), cancel);
            checkCancel(cancel);
            output.Seek(0);
            ComPtr<IStream> rendered;
            check(CreateStreamOverRandomAccessStream(winrt::get_unknown(output), IID_PPV_ARGS(&rendered)));
            // Rendering already applied the size limit. A zoom tile can be
            // larger than the whole-image preview budget on a high-DPI display.
            auto img = decodeStill(rendered.Get(), {}, {LONG(area.cols()), LONG(area.rows())}, true);
            img->area = area;
            img->designSource = Source::FirstPage;
            return img;
        } catch (const winrt::hresult_error &e) {
            checkCancel(cancel);
            throw HRESULT(e.code().value);
        }
    }).get();
}

// Prefer a declared preview over any JPEG that might just be a placed object.
// Illustrator's XMP can use either namespace prefix and XML-escaped line breaks.
Picture xmpThumbnail(std::string_view text, Region region, SIZE bounds, std::stop_token cancel) {
    for (std::string_view name : {"xmpGImg:image", "xapGImg:image"}) {
        auto tag = "<" + std::string(name) + ">";
        size_t start = text.npos;
        constexpr size_t chunk = 1 << 20;
        for (size_t i = 0; i < text.size(); i += chunk) {
            checkCancel(cancel);
            auto pos = text.substr(i, chunk + tag.size() - 1).find(tag);
            if (pos != text.npos) {
                start = i + pos;
                break;
            }
        }
        if (start == text.npos)
            continue;
        auto value = text.substr(start + tag.size(), thumbnailLimit);
        auto end = value.find("</" + std::string(name) + ">");
        if (end == value.npos)
            continue;
        value = value.substr(0, end);
        std::string encoded;
        encoded.reserve(value.size());
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '&') {
                auto entity = value.substr(i, 5);
                if (entity != "&#xA;" && entity != "&#xD;" && entity != "&#10;" && entity != "&#13;")
                    throw E_FAIL;
                i += 4;
            } else {
                encoded += value[i];
            }
        }
        if (encoded.empty())
            continue;
        DWORD length = DWORD(encoded.size());
        Bytes decoded(length);
        if (CryptStringToBinaryA(encoded.data(), DWORD(encoded.size()), CRYPT_STRING_BASE64,
                                 decoded.data(), &length, nullptr, nullptr))
            return thumbnail(Data(decoded).first(length), region, bounds);
    }
    throw E_FAIL;
}

Picture illustrator(Data bytes, const Path *diskFile, Region region, SIZE bounds, Source source,
                    std::stop_token cancel) {
    std::string_view text(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    if (source != Source::Thumbnail && text.starts_with("%PDF-")) {
        try {
            return pdfPage(bytes, diskFile, region, bounds, cancel);
        } catch (HRESULT hr) {
            if (source != Source::None || hr == E_ABORT || hr == E_OUTOFMEMORY)
                throw;
        }
    }
    checkCancel(cancel);
    if (source == Source::FirstPage)
        throw E_FAIL;
    // Older Illustrator files may carry a DOS EPS header with a TIFF preview.
    // Do not execute PostScript or read external references.
    if (text.starts_with("\xc5\xd0\xd3\xc6") && bytes.size() >= 30) {
        UINT offset, length;
        memcpy(&offset, bytes.data() + 20, 4);
        memcpy(&length, bytes.data() + 24, 4);
        if (offset >= 30 && offset <= bytes.size() && length && length <= bytes.size() - offset)
            return thumbnail(bytes.subspan(offset, length), region, bounds);
    }
    return xmpThumbnail(text, region, bounds, cancel);
}
} // namespace

Picture designPreview(bool psd, std::span<const BYTE> bytes, const Path *diskFile, std::stop_token cancel,
                      Region region, SIZE bounds, const Image *reference) {
    checkCancel(cancel);
    if (bytes.empty())
        throw E_FAIL;
    Source source = reference ? reference->designSource : Source::None;
    auto img = psd ? photoshop(bytes, region, bounds, source, cancel)
                   : illustrator(bytes, diskFile, region, bounds, source, cancel);
    checkCancel(cancel);
    return img;
}
