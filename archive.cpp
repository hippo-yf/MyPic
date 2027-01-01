#include "viewer.h"
#include <bit>
#include <shlwapi.h>
#include <initguid.h>
#include "deps/7zip/CPP/7zip/Archive/IArchive.h"

namespace {
using namespace NArchive::NExtract;
constexpr size_t maxMember = 256ull << 20;
constexpr size_t maxPackedTar = 512ull << 20;
constexpr size_t maxNames = 16ull << 20;
constexpr UINT maxItems = 200000;
constexpr UINT batchRadius = 8;
constexpr size_t maxBatchBytes = 16ull << 20;
// Handler IDs exported by the bundled 7z.dll.
enum Format : BYTE { Zip = 1, BZip2 = 2, Rar = 3, SevenZip = 7, Xz = 0x0c, Zstd = 0x0e,
                     Rar5 = 0xcc, Tar = 0xee, GZip = 0xef };

void requireOK(HRESULT hr) {
    if (hr != S_OK)
        throw FAILED(hr) ? hr : E_FAIL;
}

using CreateObjectFn = HRESULT(WINAPI *)(const GUID *, const GUID *, void **);
CreateObjectFn factory() {
    // Only load the bundled module. Never search the archive directory or PATH.
    static auto create = [] {
        wchar_t exe[32768];
        auto n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
        if (!n || n >= std::size(exe))
            throw E_FAIL;
        auto dll = Path(exe).replace_filename(L"7z.dll");
        auto module = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module)
            throw HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
        auto proc = GetProcAddress(module, "CreateObject");
        if (!proc) {
            FreeLibrary(module);
            throw E_FAIL;
        }
        return std::bit_cast<CreateObjectFn>(proc);
    }();
    return create;
}

template<class Derived, class Interface, const GUID &iid, const GUID &base>
class Callback : public Interface {
    std::atomic<ULONG> refs{1};
  public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **out) noexcept override {
        *out = nullptr;
        if (id != IID_IUnknown && id != iid && id != base)
            return E_NOINTERFACE;
        *out = static_cast<Interface *>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override {
        auto n = --refs;
        if (!n)
            delete static_cast<Derived *>(this);
        return n;
    }
};

class Input final : public Callback<Input, IInStream, IID_IInStream, IID_ISequentialInStream> {
    HANDLE file = INVALID_HANDLE_VALUE;
    BYTE *buffer{};
    size_t length{}, committed{};
    Int64 cursor{};
  public:
    std::stop_token stop;
    // The TAR handler needs to seek. Reserve address space for a wrapped
    // TAR but commit only the bytes actually produced by the outer codec.
    Input() {
        buffer = static_cast<BYTE *>(VirtualAlloc(nullptr, maxPackedTar, MEM_RESERVE, PAGE_READWRITE));
        if (!buffer)
            throw E_OUTOFMEMORY;
    }
    explicit Input(const Path &path) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            throw HRESULT_FROM_WIN32(GetLastError());
    }
    ~Input() {
        if (buffer)
            VirtualFree(buffer, 0, MEM_RELEASE);
        else
            CloseHandle(file);
    }
    HRESULT append(const void *data, size_t size) noexcept {
        if (size > maxPackedTar - length)
            return HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        if (length + size > committed) {
            constexpr size_t block = 64 << 10;
            size_t end = (length + size + block - 1) & ~(block - 1);
            if (!VirtualAlloc(buffer + committed, end - committed, MEM_COMMIT, PAGE_READWRITE))
                return E_OUTOFMEMORY;
            committed = end;
        }
        if (size)
            memcpy(buffer + length, data, size);
        length += size;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Read(void *data, UInt32 size, UInt32 *done) noexcept override {
        DWORD n = 0;
        if (done)
            *done = 0;
        if (stop.stop_requested())
            return E_ABORT;
        if (buffer) {
            if (size && size_t(cursor) < length) {
                n = DWORD(std::min<size_t>(size, length - size_t(cursor)));
                memcpy(data, buffer + cursor, n);
                cursor += n;
            }
        } else if (!ReadFile(file, data, size, &n, nullptr))
            return HRESULT_FROM_WIN32(GetLastError());
#ifdef MYPIC_TEST
        archiveReadBytes += n;
#endif
        if (done)
            *done = n;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Seek(Int64 offset, UInt32 origin, UInt64 *pos) noexcept override {
        if (stop.stop_requested())
            return E_ABORT;
        if (buffer) {
            Int64 base = origin == STREAM_SEEK_END ? Int64(length) : origin == STREAM_SEEK_CUR ? cursor : 0;
            if (origin > STREAM_SEEK_END || offset < -base || offset > INT64_MAX - base)
                return STG_E_INVALIDFUNCTION;
            cursor = base + offset;
            if (pos)
                *pos = cursor;
            return S_OK;
        }
        LARGE_INTEGER delta{}, result{};
        delta.QuadPart = offset;
        if (!SetFilePointerEx(file, delta, &result, origin))
            return HRESULT_FROM_WIN32(GetLastError());
        if (pos)
            *pos = result.QuadPart;
        return S_OK;
    }
};

class Output final : public Callback<Output, ISequentialOutStream, IID_ISequentialOutStream, IID_ISequentialOutStream> {
  public:
    ComPtr<Input> tar;
    std::shared_ptr<Bytes> bytes;
    bool streaming = false;
    size_t written = 0;
    std::stop_token stop;
    HRESULT STDMETHODCALLTYPE Write(const void *data, UInt32 size, UInt32 *done) noexcept override {
        if (done)
            *done = 0;
        if (stop.stop_requested())
            return E_ABORT;
        if (tar) {
            HRESULT hr = tar->append(data, size);
            if (FAILED(hr))
                return hr;
        } else if (streaming && size) {
            if (size > maxMember - written)
                return E_OUTOFMEMORY;
            try {
                auto p = static_cast<const BYTE *>(data);
                bytes->insert(bytes->end(), p, p + size);
            } catch (...) {
                return E_OUTOFMEMORY;
            }
        } else if (size > bytes->size() - written)
            return E_FAIL;
        else if (size)
            memcpy(bytes->data() + written, data, size);
        written += size;
        if (done)
            *done = size;
        return S_OK;
    }
};

struct Neighbour {
    UInt32 index;
    ComPtr<Output> output;
    bool ok = false;
};

class Extract final : public Callback<Extract, IArchiveExtractCallback, IID_IArchiveExtractCallback, IID_IProgress> {
  public:
    ComPtr<Output> output;
    UInt32 target{};
    bool current = false, ok = false;
    std::vector<Neighbour> *neighbours = nullptr;
    Neighbour *active = nullptr;
    HRESULT STDMETHODCALLTYPE SetTotal(UInt64) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64 *) noexcept override {
        return output->stop.stop_requested() ? E_ABORT : S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStream(UInt32 index, ISequentialOutStream **stream, Int32 mode) noexcept override {
#ifdef MYPIC_TEST
        ++archiveVisited;
#endif
        *stream = nullptr;
        current = index == target && mode == NAskMode::kExtract;
        active = nullptr;
        if (output->stop.stop_requested())
            return E_ABORT;
        // Skipped entries in a solid stream must not get an output buffer.
        if (current)
            *stream = output.Get();
        else if (neighbours && mode == NAskMode::kExtract) {
            for (auto &item : *neighbours)
                if (item.index == index) {
                    active = &item;
                    *stream = item.output.Get();
                    break;
                }
        }
        if (*stream)
            (*stream)->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PrepareOperation(Int32) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) noexcept override {
        if (current)
            ok = result == NOperationResult::kOK;
        if (active)
            active->ok = result == NOperationResult::kOK;
        return result == NOperationResult::kOK ? S_OK : E_FAIL;
    }
};

struct Property : PROPVARIANT {
    Property(IInArchive *reader, UInt32 index, PROPID key) {
        PropVariantInit(this);
        requireOK(reader->GetProperty(index, key, this));
    }
    ~Property() { PropVariantClear(this); }
    bool yes() const { return vt == VT_BOOL && boolVal != VARIANT_FALSE; }
    std::optional<UInt64> number() const {
        if (vt == VT_UI4)
            return ulVal;
        if (vt == VT_UI8)
            return uhVal.QuadPart;
        return {};
    }
};
}

// Keep the original JPEG/PNG/etc. file bytes, not expanded bitmaps. All
// access is under Archive::cacheMutex. Newest entries are at the back.
struct ArchiveBatch {
    struct Item {
        UInt32 index;
        std::shared_ptr<Bytes> data;
    };
    std::vector<Item> items;
    size_t bytes = 0;
    int direction = 1;
    static constexpr size_t capacity = 64;
    ArchiveBatch() { items.reserve(capacity); }
    auto find(UInt32 index) {
        return std::find_if(items.begin(), items.end(), [index](const Item &item) { return item.index == index; });
    }
    std::shared_ptr<Bytes> get(UInt32 index) {
        auto it = find(index);
        if (it == items.end())
            return {};
        std::rotate(it, it + 1, items.end());
        return items.back().data;
    }
    void trim(size_t limit, size_t slots = capacity) {
        while (items.size() > slots || bytes > limit) {
            bytes -= items.front().data->size();
            items.erase(items.begin());
        }
    }
    void put(UInt32 index, const std::shared_ptr<Bytes> &data, size_t limit) {
        if (data->size() > limit || find(index) != items.end())
            return;
        trim(limit - data->size(), capacity - 1);
        items.push_back({index, data});
        bytes += data->size();
    }
};

struct Archive {
    Path path, singleImage;
    bool tar = false;
    std::optional<FileStamp> stamp;
    std::shared_ptr<PackedTarCache> cache;
    std::weak_ptr<Archive> unpacked;
    ComPtr<Input> input;
    ComPtr<IInArchive> reader;
    std::mutex readerMutex, cacheMutex;
    UINT cachedIndex{};
    std::shared_ptr<Bytes> cached;
    std::vector<UInt32> solidPages;
    std::weak_ptr<ArchiveBatch> batch;
    ~Archive() {
        if (reader)
            reader->Close();
    }
};

std::shared_ptr<ArchiveBatch> retainArchiveBatch(const ImageFile &file, int direction) {
    if (!file.archive || file.archive->solidPages.empty())
        return {};
    auto &a = *file.archive;
    std::lock_guard guard(a.cacheMutex);
    auto batch = a.batch.lock();
    if (!batch) {
        try {
            batch = std::make_shared<ArchiveBatch>();
            a.batch = batch;
        } catch (const std::bad_alloc &) {
            return {};
        }
    }
    batch->direction = direction < 0 ? -1 : 1;
    return batch;
}

#ifdef MYPIC_TEST
size_t archiveBatchBytes(const ImageFile &file) {
    std::lock_guard guard(file.archive->cacheMutex);
    auto batch = file.archive->batch.lock();
    return batch ? batch->bytes : 0;
}
#endif

const Path &ImageFile::diskPath() const { return archive ? archive->path : path; }

bool isArchive(const Path &file) {
    auto ext = file.extension();
    for (auto e : archiveExtensions)
        if (!_wcsicmp(ext.c_str(), e))
            return true;
    return false;
}

static UInt32 itemCount(IInArchive *reader) {
    UInt32 count = 0;
    requireOK(reader->GetNumberOfItems(&count));
    if (count > maxItems)
        throw E_OUTOFMEMORY;
    return count;
}

static Path memberPath(const Archive &a, UInt32 index) {
    if (!a.singleImage.empty())
        return a.singleImage;
    Property name(a.reader.Get(), index, kpidPath);
    if (name.vt != VT_BSTR || !name.bstrVal || SysStringLen(name.bstrVal) > 32767)
        return {};
    Path path(name.bstrVal);
    if (path.native().size() != SysStringLen(name.bstrVal))
        return {};
    // Many TAR writers store ./cover.jpg. The leading dot isn't a folder.
    if (a.tar) {
        path = path.lexically_normal();
        if (path.has_root_path() || (!path.empty() && *path.begin() == L".."))
            return {};
    }
    return path;
}

static ComPtr<Output> extractMember(Archive &a, UInt32 index, std::stop_token stop, bool unpackTar,
                                    std::vector<Neighbour> *neighbours = nullptr) {
    if (stop.stop_requested())
        throw E_ABORT;
    a.input->stop = stop;
    if (Property(a.reader.Get(), index, kpidEncrypted).yes())
        throw E_ACCESSDENIED;
    Property size(a.reader.Get(), index, kpidSize);
    ComPtr<Extract> job;
    job.Attach(new Extract);
    job->target = index;
    job->neighbours = neighbours;
    job->output.Attach(new Output);
    auto &out = *job->output.Get();
    out.stop = stop;
    if (unpackTar) {
        if (size.vt == VT_UI8 && size.uhVal.QuadPart > maxPackedTar)
            throw HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE);
        out.tar.Attach(new Input);
        out.tar->stop = stop;
    } else if (!a.singleImage.empty()) {
        // Single-stream formats can omit the uncompressed size.
        out.streaming = true;
        out.bytes = std::make_shared<Bytes>();
    } else {
        if (size.vt != VT_UI8 || !size.uhVal.QuadPart)
            throw E_FAIL;
        if (size.uhVal.QuadPart > maxMember)
            throw E_OUTOFMEMORY;
        out.bytes = std::make_shared<Bytes>(size_t(size.uhVal.QuadPart));
    }
    // IInArchive::Extract requires ascending physical indices, even when the
    // natural page order differs or the user is reading backwards.
    std::array<UInt32, 2 * batchRadius + 1> indices{index};
    UInt32 count = 1;
    if (neighbours) {
        if (neighbours->size() >= indices.size())
            throw E_FAIL;
        for (const auto &item : *neighbours)
            indices[count++] = item.index;
        std::sort(indices.begin(), indices.begin() + count);
    }
#ifdef MYPIC_TEST
    ++archiveExtractCalls;
#endif
    requireOK(a.reader->Extract(indices.data(), count, 0, job.Get()));
    if (!job->ok || !out.written || (out.bytes && out.written != out.bytes->size()))
        throw E_FAIL;
    return job->output;
}

// Only unwrap one explicitly named .tar.zip / .tar.7z / .tar.rar layer.
// Extra directory entries or metadata beside the TAR are harmless.
static std::optional<UInt32> tarMember(const Archive &a, std::stop_token stop) {
    std::optional<UInt32> found;
    auto count = itemCount(a.reader.Get());
    for (UInt32 i = 0; i < count; ++i) {
        if (stop.stop_requested())
            throw E_ABORT;
        auto member = memberPath(a, i);
        if (!same(member.extension(), L".tar") || Property(a.reader.Get(), i, kpidIsDir).yes())
            continue;
        if (found)
            throw E_FAIL;
        found = i;
    }
    return found;
}

static std::shared_ptr<Archive> openArchive(const Path &path, std::stop_token stop) {
    auto a = std::make_shared<Archive>();
    a->path = path;
    a->input.Attach(new Input(path));
    a->input->stop = stop;
    auto ext = path.extension();
    Format format = Zip;
    if (same(ext, L".rar") || same(ext, L".cbr")) format = Rar5;
    else if (same(ext, L".7z") || same(ext, L".cb7")) format = SevenZip;
    else if (same(ext, L".tar")) format = Tar;
    else if (same(ext, L".gz") || same(ext, L".tgz")) format = GZip;
    else if (same(ext, L".xz") || same(ext, L".txz")) format = Xz;
    else if (same(ext, L".bz2") || same(ext, L".tbz") || same(ext, L".tbz2")) format = BZip2;
    else if (same(ext, L".zst") || same(ext, L".tzst")) format = Zstd;
    auto open = [&](BYTE id) {
        GUID cls = {0x23170f69, 0x40c1, 0x278a, {0x10, 0, 0, 1, 0x10, id, 0, 0}};
        requireOK(a->input->Seek(0, STREAM_SEEK_SET, nullptr));
        requireOK(factory()(&cls, &IID_IInArchive, reinterpret_cast<void **>(a->reader.ReleaseAndGetAddressOf())));
        UInt64 start = 0;
        return a->reader->Open(a->input.Get(), &start, nullptr);
    };
    auto hr = open(format);
    if (format == Rar5 && hr == S_FALSE) // RAR 5 and older RAR versions use separate handlers.
        hr = open(Rar);
    requireOK(hr);
    a->tar = format == Tar;
    std::optional<UInt32> inner;
    auto stem = path.stem();
    if (format == GZip || format == Xz || format == BZip2 || format == Zstd) {
        if (itemCount(a->reader.Get()) != 1)
            throw E_FAIL;
        // .tgz, .txz, .tbz[2] and .tzst always designate TAR. Ordinary
        // compressed streams can also hold one image, e.g. photo.png.xz.
        bool stream = same(ext, L".gz") || same(ext, L".xz") || same(ext, L".bz2") || same(ext, L".zst");
        if (stream && !same(stem.extension(), L".tar")) {
            auto name = supported(stem) ? stem : memberPath(*a, 0).filename();
            if (supported(name)) {
                a->singleImage = std::move(name);
                return a;
            }
            // Avoid inflating unrelated logs and backups during folder scans.
            if (stem.has_extension() && !same(name.extension(), L".tar"))
                return a;
        }
        inner = 0;
    } else if (!a->tar && same(stem.extension(), L".tar")) {
        inner = tarMember(*a, stop);
    }
    if (inner) {
        auto contents = extractMember(*a, *inner, stop, true);
        a->reader->Close();
        a->reader.Reset();
        a->input = std::move(contents->tar);
        requireOK(open(Tar));
        a->tar = true;
    }
    return a;
}

List archiveImages(const Path &path, std::stop_token stop, std::optional<UINT> depth,
                   std::shared_ptr<PackedTarCache> cache) {
    auto stamp = depth ? fileStamp(path) : std::nullopt;
    if (depth && !stamp)
        throw E_FAIL;
    auto a = openArchive(path, stop);
    // Folder scans may encounter thousands of archives. Keep only the index
    // and a file identity, not a live 7-Zip reader for every archive.
    auto source = a;
    if (depth) {
        source = std::make_shared<Archive>();
        source->path = path;
        source->stamp = stamp;
        if (a->tar && !same(path.extension(), L".tar"))
            source->cache = std::move(cache);
    }
    auto count = itemCount(a->reader.Get());
    List result;
    size_t remaining = maxNames;
    for (UInt32 i = 0; i < count; ++i) {
        if (stop.stop_requested())
            throw E_ABORT;
        Path member = memberPath(*a, i);
        if (!supported(member) || Property(a->reader.Get(), i, kpidIsDir).yes())
            continue;
        // TAR links describe another path, not an image payload. Never
        // resolve their targets against the user's filesystem.
        if (a->tar && (Property(a->reader.Get(), i, kpidSymLink).vt == VT_BSTR ||
                       Property(a->reader.Get(), i, kpidHardLink).vt == VT_BSTR))
            continue;
        if (depth) {
            member.make_preferred();
            auto parent = member.parent_path();
            if (member.has_root_path() || std::distance(parent.begin(), parent.end()) > *depth)
                continue;
        }
        if (member.native().size() > remaining)
            throw E_OUTOFMEMORY;
        remaining -= member.native().size();
        result.emplace_back(std::move(member), source, i);
    }
    std::stable_sort(result.begin(), result.end(), [&](const ImageFile &x, const ImageFile &y) {
        if (stop.stop_requested())
            throw E_ABORT;
        if (depth) {
            // Compare each level separately, with files before subdirectories.
            auto i = x.path.begin(), j = y.path.begin();
            for (;;) {
                bool leaf = std::next(i) == x.path.end(), otherLeaf = std::next(j) == y.path.end();
                if (leaf != otherLeaf)
                    return leaf;
                int order = StrCmpLogicalW(i->c_str(), j->c_str());
                if (order || leaf)
                    return order < 0;
                ++i;
                ++j;
            }
        }
        return StrCmpLogicalW(x.path.c_str(), y.path.c_str()) < 0;
    });
    // Only solid handlers benefit from a combined extraction. Other formats
    // and handlers without solid metadata keep their single-member path.
    auto ext = path.extension();
    if (result.size() > 1 && !a->tar &&
        (same(ext, L".7z") || same(ext, L".cb7") || same(ext, L".rar") || same(ext, L".cbr"))) {
        PROPVARIANT solid{};
        bool enabled = a->reader->GetArchiveProperty(kpidSolid, &solid) == S_OK &&
                       solid.vt == VT_BOOL && solid.boolVal != VARIANT_FALSE;
        PropVariantClear(&solid);
        if (enabled) {
            source->solidPages.reserve(result.size());
            for (const auto &file : result)
                source->solidPages.push_back(file.entry);
        }
    }
    return result;
}

void trimArchiveData(const ImageFile &file, bool keepCurrent) {
    if (!file.archive)
        return;
    auto &a = *file.archive;
    std::lock_guard guard(a.cacheMutex);
    if (!keepCurrent || a.cachedIndex != file.entry)
        a.cached.reset();
}

static size_t batchBudget() {
    MEMORYSTATUSEX memory{sizeof(memory)};
    if (!GlobalMemoryStatusEx(&memory))
        return 0;
    auto available = std::min(memory.ullAvailPhys, memory.ullAvailPageFile);
    return size_t(std::min<UInt64>(128ull << 20, available / 64));
}

// Select only nearby, visible images from the same physical solid block.
// Count intervening data too, so a small page beyond a huge unrelated file
// cannot turn an inexpensive prefetch into a long speculative read.
static std::vector<Neighbour> nearbyPages(Archive &a, Archive &reader, ArchiveBatch &batch, UInt32 target,
                                         int direction, size_t budget, std::stop_token stop) {
    auto &pages = a.solidPages;
    auto page = std::find(pages.begin(), pages.end(), target);
    if (page == pages.end() || !budget)
        return {};
    reader.input->stop = stop;
    auto arc = reader.reader.Get();
    auto count = itemCount(arc);
    auto block = Property(arc, target, kpidBlock).number();
    size_t left = std::min(maxBatchBytes, budget / 2), extraRead = left;
    UInt32 low = target, high = target;
    for (int step : {1, -1}) {
        auto &index = step > 0 ? high : low;
        for (UINT n = 0; n < 2 * batchRadius; ++n) {
            if (stop.stop_requested())
                throw E_ABORT;
            if (step > 0 ? index + 1 >= count : index == 0)
                break;
            auto next = step > 0 ? index + 1 : index - 1;
            // RAR can signal a continuation of the preceding member instead
            // of exposing the 7z block number. Never guess across a boundary.
            if (block ? Property(arc, next, kpidBlock).number() != block
                      : !Property(arc, std::max(index, next), kpidSolid).yes())
                break;
            if (Property(arc, next, kpidEncrypted).yes())
                break;
            // Earlier members must already be traversed to reach the target.
            if (step > 0) {
                auto size = Property(arc, next, kpidSize).number();
                if (!size || *size > extraRead)
                    break;
                extraRead -= size_t(*size);
            }
            index = next;
        }
    }
    // Give the current reading direction first choice of the byte budget.
    std::vector<Neighbour> result;
    for (int step : {direction, -direction}) {
        auto it = page;
        for (UINT n = 0; n < batchRadius; ++n) {
            if (step > 0 ? it + 1 == pages.end() : it == pages.begin())
                break;
            it += step;
            auto index = *it;
            if (index < low || index > high)
                continue;
            if (stop.stop_requested())
                throw E_ABORT;
            {
                std::lock_guard guard(a.cacheMutex);
                if ((a.cached && a.cachedIndex == index) || batch.find(index) != batch.items.end())
                    continue;
            }
            auto size = Property(arc, index, kpidSize).number();
            if (!size || !*size || *size > left)
                continue;
            left -= size_t(*size);
            auto &item = result.emplace_back();
            item.index = index;
            item.output.Attach(new Output);
            item.output->stop = stop;
            item.output->bytes = std::make_shared<Bytes>(size_t(*size));
        }
    }
    return result;
}

std::shared_ptr<Bytes> archiveData(const ImageFile &file, std::stop_token stop, bool prefetch) {
    auto &a = *file.archive;
    size_t budget = prefetch && !a.solidPages.empty() ? batchBudget() : 0;
    // Zooming the current file can use its bytes even while the SDK is
    // traversing a solid block on behalf of a speculative read.
    auto cached = [&]() -> std::shared_ptr<Bytes> {
        std::lock_guard guard(a.cacheMutex);
        if (a.cached && a.cachedIndex == file.entry)
            return a.cached;
        auto batch = a.batch.lock();
        if (prefetch && batch)
            batch->trim(budget);
        auto bytes = batch ? batch->get(file.entry) : nullptr;
        if (bytes && !prefetch) {
            a.cachedIndex = file.entry;
            a.cached = bytes;
        }
        return bytes;
    };
    if (stop.stop_requested())
        throw E_ABORT;
    if (a.stamp && !a.solidPages.empty() && fileStamp(a.path) != a.stamp)
        throw HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
    if (auto bytes = cached())
        return bytes;
    std::lock_guard guard(a.readerMutex);
    if (stop.stop_requested())
        throw E_ABORT;
    if (auto bytes = cached())
        return bytes;
    if (!prefetch)
        trimArchiveData(file, false);
    auto reader = a.reader ? file.archive : a.unpacked.lock();
    if (!reader) {
        // Only the most recently used compressed TAR has a strong reference
        // in the folder cache. Do not keep every archive expanded after a scan.
        if (a.cache)
            a.cache->store(nullptr);
        reader = openArchive(a.path, stop);
    }
    if (a.stamp && (fileStamp(a.path) != a.stamp || memberPath(*reader, file.entry) != file.path))
        throw HRESULT_FROM_WIN32(ERROR_FILE_INVALID);
    if (a.cache) {
        a.unpacked = reader;
        a.cache->store(reader);
    }
    std::shared_ptr<ArchiveBatch> batch;
    int direction = 1;
    if (prefetch && !a.solidPages.empty()) {
        std::lock_guard cacheGuard(a.cacheMutex);
        batch = a.batch.lock();
        if (batch)
            direction = batch->direction;
    }
    std::shared_ptr<Bytes> bytes;
    std::vector<Neighbour> neighbours;
    if (batch) {
        try {
            neighbours = nearbyPages(a, *reader, *batch, file.entry, direction, budget, stop);
            if (!neighbours.empty())
                bytes = extractMember(*reader, file.entry, stop, false, &neighbours)->bytes;
        } catch (HRESULT hr) {
            if (hr == E_ABORT || stop.stop_requested())
                throw E_ABORT;
            // A damaged neighbour must not make the requested page unreadable.
        } catch (const std::bad_alloc &) {
            // Retry just the requested image after releasing extra buffers.
        }
    }
    if (!bytes) {
        neighbours.clear();
        bytes = extractMember(*reader, file.entry, stop, false)->bytes;
    }
    if (batch || !prefetch) {
        std::lock_guard cacheGuard(a.cacheMutex);
        if (stop.stop_requested())
            throw E_ABORT;
        if (batch) {
            for (auto &item : neighbours)
                if (item.ok && item.output->written == item.output->bytes->size())
                    batch->put(item.index, item.output->bytes, budget);
            batch->put(file.entry, bytes, budget);
        } else {
            a.cachedIndex = file.entry;
            a.cached = bytes;
        }
    }
    return bytes;
}
