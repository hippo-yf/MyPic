#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include <windows.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
using std::wstring;
namespace fs = std::filesystem;
using Path = fs::path;
using Bytes = std::vector<BYTE>;
inline constexpr LPCWSTR rawExtensions[] = {L".cr2", L".cr3", L".nef", L".nrw", L".arw", L".dng",
                                            L".raf", L".rw2", L".orf", L".pef", L".srw", L".raw"};
inline constexpr auto associationExtensions = [] {
    constexpr LPCWSTR common[] = {L".jpg", L".jpeg", L".jpe", L".jfif", L".png", L".bmp", L".gif", L".tiff",
                                  L".tif", L".ico", L".webp", L".heif", L".heic", L".avif", L".wdp", L".jxr"};
    std::array<LPCWSTR, std::size(common) + std::size(rawExtensions)> all{};
    std::copy(std::begin(rawExtensions), std::end(rawExtensions),
              std::copy(std::begin(common), std::end(common), all.begin()));
    return all;
}();
// Project files can be viewed without registering them as Windows image defaults.
inline constexpr auto imageExtensions = [] {
    constexpr LPCWSTR previewOnly[] = {L".psd", L".ai", L".svg"};
    std::array<LPCWSTR, associationExtensions.size() + std::size(previewOnly)> all{};
    std::copy(std::begin(previewOnly), std::end(previewOnly),
              std::copy(associationExtensions.begin(), associationExtensions.end(), all.begin()));
    return all;
}();
inline bool cameraRaw(const Path &path) {
    auto ext = path.extension();
    for (auto candidate : rawExtensions)
        if (!_wcsicmp(candidate, ext.c_str()))
            return true;
    return false;
}
inline void check(HRESULT hr) {
    if (FAILED(hr))
        throw hr;
}
struct Apartment {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};
struct Frame {
    Bytes pixels;
    UINT delay = 100;
};
struct Region {
    UINT x = 0, y = 0, w = 0, h = 0, step = 1;
    // Whole-image previews and vector tiles may have any display size.
    // Raster tiles use a power-of-two step to preserve pixel alignment.
    UINT previewW = 0, previewH = 0;
    bool operator==(const Region &) const = default;
    UINT cols() const { return previewW ? previewW : (w + step - 1) / step; }
    UINT rows() const { return previewH ? previewH : (h + step - 1) / step; }
};
inline constexpr size_t previewBudget = 32ull << 20;
// A display limit requests the active raster view. Cached neighbours always
// use the smaller preview budget, even on a very large monitor.
Region previewRegion(UINT width, UINT height, SIZE bounds, bool scalable = false, UINT displayLimit = 0);
// A path can be replaced while it is displayed, even with its timestamp preserved.
struct FileStamp {
    DWORD volume;
    uint64_t id, size, written;
    bool operator==(const FileStamp &) const = default;
};
std::optional<FileStamp> fileStamp(const Path &);
// Global preference. Image::RawSource records the source actually available.
enum class RawMode { Preview, HighQuality };
// The load worker decodes frame zero. Subsequent calls are serialized on
// the detail worker and can reuse a buffer evicted from the playback cache.
struct AnimationStream {
    virtual ~AnimationStream() = default;
    virtual Bytes decodeFrame(UINT index, std::stop_token cancel, Bytes buffer) = 0;
};
struct Image {
    enum class RawSource { None, Decoded, EmbeddedPreview };
    enum class DesignSource { None, Composite, FirstPage, Thumbnail, Svg };
    RawSource rawSource = RawSource::None;
    DesignSource designSource = DesignSource::None;
    size_t jpegOffset = 0;
    std::optional<FileStamp> stamp;
    bool animationPreview = false;
    // Streamed images keep timing for every frame, but only a bounded set
    // has pixels. size() still reports the cost of retaining the whole movie.
    std::shared_ptr<AnimationStream> stream;
    bool hasTransparency = false;
    // Pixels stay in file order. Only the display axes change for EXIF 5..8.
    UINT orientation = 1;
    UINT width = 0, height = 0;
    Region area;
    std::vector<wstring> metadata;
    bool scalable() const { return designSource == DesignSource::Svg; }
    UINT sourceWidth() const { return area.w ? area.w : width; }
    UINT sourceHeight() const { return area.h ? area.h : height; }
    UINT displayWidth() const { return orientation >= 5 ? sourceHeight() : sourceWidth(); }
    UINT displayHeight() const { return orientation >= 5 ? sourceWidth() : sourceHeight(); }
    float previewScale() const {
        return sourceWidth() >= sourceHeight() ? float(width) / sourceWidth() : float(height) / sourceHeight();
    }
    Region fittedRegion(SIZE bounds, bool rotated = false, UINT displayLimit = 0) const {
        if ((orientation >= 5) != rotated)
            std::swap(bounds.cx, bounds.cy);
        return previewRegion(sourceWidth(), sourceHeight(), bounds, scalable(), displayLimit);
    }
    std::vector<Frame> frames;
    size_t size() const { return size_t(width) * height * 4 * frames.size(); }
};
using Picture = std::shared_ptr<Image>;
struct Archive;
// A mixed folder list can retain at most one unpacked TAR between reads.
using PackedTarCache = std::atomic<std::shared_ptr<Archive>>;
struct ImageFile {
    Path path; // Member name for archives. Never use it as a filesystem path.
    std::shared_ptr<Archive> archive;
    UINT entry = 0;
    ImageFile() = default;
    ImageFile(Path p, std::shared_ptr<Archive> a = {}, UINT i = 0)
        : path(std::move(p)), archive(std::move(a)), entry(i) {}
    ImageFile(LPCWSTR p) : path(p) {}
    const Path &diskPath() const;
};
using List = std::vector<ImageFile>;
inline constexpr LPCWSTR comicArchiveExtensions[] = {L".cbz", L".cb7", L".cbr"};
inline constexpr auto archiveExtensions = [] {
    constexpr LPCWSTR other[] = {L".zip", L".7z", L".rar", L".tar", L".tgz", L".gz", L".xz",
                                  L".bz2", L".zst", L".txz", L".tbz", L".tbz2", L".tzst"};
    std::array<LPCWSTR, std::size(other) + std::size(comicArchiveExtensions)> all{};
    std::copy(std::begin(other), std::end(other),
              std::copy(std::begin(comicArchiveExtensions), std::end(comicArchiveExtensions), all.begin()));
    return all;
}();
bool isArchive(const Path &);
bool supported(const Path &);
List archiveImages(const Path &, std::stop_token, std::optional<UINT> depth = {},
                   std::shared_ptr<PackedTarCache> cache = {});
std::shared_ptr<Bytes> archiveData(const ImageFile &, std::stop_token, bool prefetch);
void trimArchiveData(const ImageFile &, bool keepCurrent);
struct ArchiveBatch;
std::shared_ptr<ArchiveBatch> retainArchiveBatch(const ImageFile &, int direction);
#ifdef MYPIC_TEST
inline std::atomic_uint archiveExtractCalls{}, archiveVisited{};
inline std::atomic_uint64_t archiveReadBytes{};
size_t archiveBatchBytes(const ImageFile &);
#endif
Picture decode(const ImageFile &, std::stop_token, Region = {}, SIZE = {}, bool prefetch = false,
               const Image *reference = nullptr, RawMode mode = RawMode::Preview, const FileStamp *stamp = nullptr);
List browse(const Path &, std::stop_token, UINT depth = 0, bool archives = false);
List folderImages(const Path &, std::stop_token, UINT depth = 0, bool archives = false);
constexpr UINT loaded = WM_APP + 1, listed = WM_APP + 2, detailed = WM_APP + 3, frameReady = WM_APP + 4;
inline bool same(const Path &a, const Path &b) { return !_wcsicmp(a.c_str(), b.c_str()); }
inline bool sameFile(const ImageFile &a, const ImageFile &b) {
    return a.archive == b.archive && a.entry == b.entry && same(a.path, b.path);
}
