#include "viewer.h"
#include <bit>
#include <shlwapi.h>
#include <initguid.h>
#include "deps/7zip/CPP/7zip/Archive/IArchive.h"

namespace {
using namespace NArchive::NExtract;
constexpr size_t maxMember = 256ull << 20;
constexpr size_t maxNames = 16ull << 20;
constexpr UINT maxItems = 200000;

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
    HANDLE file;
  public:
    std::stop_token stop;
    explicit Input(const Path &path) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            throw HRESULT_FROM_WIN32(GetLastError());
    }
    ~Input() { CloseHandle(file); }
    HRESULT STDMETHODCALLTYPE Read(void *data, UInt32 size, UInt32 *done) noexcept override {
        DWORD n = 0;
        if (done)
            *done = 0;
        if (stop.stop_requested())
            return E_ABORT;
        if (!ReadFile(file, data, size, &n, nullptr))
            return HRESULT_FROM_WIN32(GetLastError());
        if (done)
            *done = n;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Seek(Int64 offset, UInt32 origin, UInt64 *pos) noexcept override {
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
    std::shared_ptr<Bytes> bytes;
    size_t written = 0;
    std::stop_token stop;
    HRESULT STDMETHODCALLTYPE Write(const void *data, UInt32 size, UInt32 *done) noexcept override {
        if (done)
            *done = 0;
        if (stop.stop_requested())
            return E_ABORT;
        if (size > bytes->size() - written)
            return E_FAIL;
        if (size)
            memcpy(bytes->data() + written, data, size);
        written += size;
        if (done)
            *done = size;
        return S_OK;
    }
};

class Extract final : public Callback<Extract, IArchiveExtractCallback, IID_IArchiveExtractCallback, IID_IProgress> {
  public:
    ComPtr<Output> output;
    UInt32 target{};
    bool current = false, ok = false;
    HRESULT STDMETHODCALLTYPE SetTotal(UInt64) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCompleted(const UInt64 *) noexcept override {
        return output->stop.stop_requested() ? E_ABORT : S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStream(UInt32 index, ISequentialOutStream **stream, Int32 mode) noexcept override {
        *stream = nullptr;
        current = index == target && mode == NAskMode::kExtract;
        if (output->stop.stop_requested())
            return E_ABORT;
        // Solid archives may traverse earlier members. Discard their output.
        if (current) {
            *stream = output.Get();
            (*stream)->AddRef();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PrepareOperation(Int32) noexcept override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOperationResult(Int32 result) noexcept override {
        if (current)
            ok = result == NOperationResult::kOK;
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
};
}

struct Archive {
    Path path;
    ComPtr<Input> input;
    ComPtr<IInArchive> reader;
    std::mutex readerMutex, cacheMutex;
    UINT cachedIndex{};
    std::shared_ptr<Bytes> cached;
    ~Archive() {
        if (reader)
            reader->Close();
    }
};

const Path &ImageFile::diskPath() const { return archive ? archive->path : path; }

bool isArchive(const Path &file) {
    auto ext = file.extension();
    for (auto e : archiveExtensions)
        if (same(ext, e))
            return true;
    return false;
}

List archiveImages(const Path &path, std::stop_token stop) {
    auto a = std::make_shared<Archive>();
    a->path = path;
    a->input.Attach(new Input(path));
    a->input->stop = stop;
    auto ext = path.extension();
    bool rar = same(ext, L".rar") || same(ext, L".cbr");
    bool sevenZip = same(ext, L".7z") || same(ext, L".cb7");
    BYTE format = rar ? 0xcc : sevenZip ? 7 : 1;
    auto open = [&](BYTE id) {
        GUID cls = {0x23170f69, 0x40c1, 0x278a, {0x10, 0, 0, 1, 0x10, id, 0, 0}};
        requireOK(a->input->Seek(0, STREAM_SEEK_SET, nullptr));
        requireOK(factory()(&cls, &IID_IInArchive, reinterpret_cast<void **>(a->reader.ReleaseAndGetAddressOf())));
        UInt64 start = 0;
        return a->reader->Open(a->input.Get(), &start, nullptr);
    };
    auto hr = open(format);
    if (rar && hr == S_FALSE) // RAR 5 and older RAR versions use separate handlers.
        hr = open(3);
    requireOK(hr);
    UInt32 count = 0;
    requireOK(a->reader->GetNumberOfItems(&count));
    if (count > maxItems)
        throw E_OUTOFMEMORY;
    List result;
    size_t remaining = maxNames;
    for (UInt32 i = 0; i < count; ++i) {
        if (stop.stop_requested())
            throw E_ABORT;
        Property name(a->reader.Get(), i, kpidPath);
        if (name.vt != VT_BSTR || !name.bstrVal || SysStringLen(name.bstrVal) > 32767)
            continue;
        Path member(name.bstrVal);
        if (member.native().size() != SysStringLen(name.bstrVal))
            continue;
        if (!supported(member) || Property(a->reader.Get(), i, kpidIsDir).yes())
            continue;
        if (member.native().size() > remaining)
            throw E_OUTOFMEMORY;
        remaining -= member.native().size();
        result.emplace_back(std::move(member), a, i);
    }
    std::stable_sort(result.begin(), result.end(), [&](const ImageFile &x, const ImageFile &y) {
        if (stop.stop_requested())
            throw E_ABORT;
        return StrCmpLogicalW(x.path.c_str(), y.path.c_str()) < 0;
    });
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

std::shared_ptr<Bytes> archiveData(const ImageFile &file, std::stop_token stop, bool prefetch) {
    auto &a = *file.archive;
    // Zooming the current file can use its bytes even while the SDK is
    // traversing a solid block on behalf of a speculative read.
    auto cached = [&]() -> std::shared_ptr<Bytes> {
        std::lock_guard guard(a.cacheMutex);
        return a.cachedIndex == file.entry ? a.cached : nullptr;
    };
    if (stop.stop_requested())
        throw E_ABORT;
    if (auto bytes = cached())
        return bytes;
    std::lock_guard guard(a.readerMutex);
    if (stop.stop_requested())
        throw E_ABORT;
    if (auto bytes = cached())
        return bytes;
    if (!prefetch)
        trimArchiveData(file, false);
    if (Property(a.reader.Get(), file.entry, kpidEncrypted).yes())
        throw E_ACCESSDENIED;
    Property size(a.reader.Get(), file.entry, kpidSize);
    if (size.vt != VT_UI8 || !size.uhVal.QuadPart)
        throw E_FAIL;
    if (size.uhVal.QuadPart > maxMember)
        throw E_OUTOFMEMORY;
    ComPtr<Extract> job;
    job.Attach(new Extract);
    job->target = file.entry;
    job->output.Attach(new Output);
    job->output->bytes = std::make_shared<Bytes>(size_t(size.uhVal.QuadPart));
    a.input->stop = job->output->stop = stop;
    requireOK(a.reader->Extract(&job->target, 1, 0, job.Get()));
    auto bytes = job->output->bytes;
    if (!job->ok || job->output->written != bytes->size())
        throw E_FAIL;
    if (!prefetch) {
        std::lock_guard cacheGuard(a.cacheMutex);
        if (stop.stop_requested())
            throw E_ABORT;
        a.cachedIndex = file.entry;
        a.cached = bytes;
    }
    return bytes;
}
