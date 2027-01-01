#include "browser.h"
#include <exdisp.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <string_view>

bool supported(const Path &p) {
    // The extension list is ASCII. Fold the suffix once per directory entry,
    // including for unsupported files in large mixed folders.
    static constexpr auto formats = [] {
        std::array<std::wstring_view, imageExtensions.size()> names{};
        std::copy(imageExtensions.begin(), imageExtensions.end(), names.begin());
        std::sort(names.begin(), names.end());
        return names;
    }();
    auto ext = p.extension().wstring();
    if (ext.empty())
        return false;
    for (auto &ch : ext)
        if (ch >= L'A' && ch <= L'Z')
            ch += L'a' - L'A';
    return std::binary_search(formats.begin(), formats.end(), std::wstring_view(ext));
}

// Use the selected item to distinguish Explorer tabs and windows.
static List explorer(const Path &file, std::stop_token stop) {
    ComPtr<IShellWindows> windows;
    check(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&windows)));
    long count = 0;
    check(windows->get_Count(&count));
    for (long n = 0; n < count && !stop.stop_requested(); ++n) {
        VARIANT key{};
        key.vt = VT_I4;
        key.lVal = n;
        ComPtr<IDispatch> item;
        ComPtr<IServiceProvider> service;
        ComPtr<IShellBrowser> browser;
        ComPtr<IShellView> shell;
        ComPtr<IFolderView2> view;
        if (windows->Item(key, &item) != S_OK || !item || FAILED(item.As(&service)) ||
            FAILED(service->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
            FAILED(browser->QueryActiveShellView(&shell)) || FAILED(shell.As(&view)))
            continue;
        auto pathAt = [&](int i) -> Path {
            ComPtr<IShellItem> entry;
            PWSTR raw = nullptr;
            if (FAILED(view->GetItem(i, IID_PPV_ARGS(&entry))) || !entry ||
                FAILED(entry->GetDisplayName(SIGDN_FILESYSPATH, &raw)))
                return {};
            Path p(raw);
            CoTaskMemFree(raw);
            return p;
        };
        int focus = -1;
        if (FAILED(view->GetFocusedItem(&focus)) || focus < 0 || !same(pathAt(focus), file))
            continue;
        ComPtr<IShellItemArray> ordered;
        DWORD total = 0;
        if (FAILED(view->Items(SVGIO_ALLVIEW | SVGIO_FLAG_VIEWORDER, IID_PPV_ARGS(&ordered))) || !ordered ||
            FAILED(ordered->GetCount(&total)))
            continue;
        List result;
        for (DWORD i = 0; i < total && !stop.stop_requested(); ++i) {
            ComPtr<IShellItem> entry;
            PWSTR raw = nullptr;
            if (FAILED(ordered->GetItemAt(i, &entry)) || !entry ||
                FAILED(entry->GetDisplayName(SIGDN_FILESYSPATH, &raw)))
                continue;
            Path p(raw);
            CoTaskMemFree(raw);
            SFGAOF attrs{};
            if (same(p, file) || (supported(p) && SUCCEEDED(entry->GetAttributes(SFGAO_FOLDER, &attrs)) &&
                                  !(attrs & SFGAO_FOLDER)))
                result.push_back(std::move(p));
        }
        if (!result.empty())
            return result;
    }
    return {};
}

List browse(const Path &file, std::stop_token stop, UINT depth, bool archives) {
    if (!depth) {
        try {
            auto list = explorer(file, stop);
            if (!list.empty())
                return list;
        } catch (HRESULT) {
        }
    }
    auto files = folderImages(file.parent_path(), stop, depth, archives);
    if (!supported(file))
        files.push_back(file);
    return files;
}

List folderImages(const Path &folder, std::stop_token stop, UINT depth, bool archives) {
    List files;
    std::shared_ptr<PackedTarCache> cache;
    // Emit each folder's images before visiting its children in natural order.
    // An explicit stack keeps open directory handles independent of depth.
    struct Child {
        Path path;
        UINT remaining;
        bool archive;
    };
    std::vector<Child> pending{{folder, depth, false}};
    while (!pending.empty() && !stop.stop_requested()) {
        auto [dir, remaining, archive] = std::move(pending.back());
        pending.pop_back();
        if (archive) {
            try {
                if (!cache)
                    cache = std::make_shared<PackedTarCache>();
                auto members = archiveImages(dir, stop, remaining, cache);
                files.insert(files.end(), std::make_move_iterator(members.begin()), std::make_move_iterator(members.end()));
            } catch (HRESULT) {
                // An unreadable archive must not hide the rest of the folder.
                if (stop.stop_requested())
                    return {};
            }
            continue;
        }
        auto first = files.size(), child = pending.size();
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end && !stop.stop_requested();
             it.increment(ec)) {
            std::error_code err;
            const auto &path = it->path();
            if (remaining && it->is_directory(err)) {
                // Never follow junctions or directory symlinks into cycles.
                if (!(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
                    pending.push_back({path, remaining - 1, false});
            } else if (remaining && archives && isArchive(path) && it->is_regular_file(err)) {
                if (!(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
                    pending.push_back({path, remaining - 1, true});
            } else if (supported(path) && it->is_regular_file(err)) {
                files.push_back(path);
            }
        }
        if (ec && dir == folder && files.empty() && pending.empty())
            throw fs::filesystem_error("Cannot enumerate directory", dir, ec);
        if (stop.stop_requested())
            return {};
        // These two ranges contain siblings only. Skip their common path in
        // each natural comparison without allocating filename() temporaries.
        auto less = [&, prefix = dir.native().size()](const Path &a, const Path &b) {
            if (stop.stop_requested())
                throw E_ABORT;
            int order = StrCmpLogicalW(a.c_str() + prefix, b.c_str() + prefix);
            return order ? order < 0 : a < b;
        };
        std::sort(files.begin() + first, files.end(),
                  [&](const auto &a, const auto &b) { return less(a.path, b.path); });
        std::sort(pending.begin() + child, pending.end(),
                  [&](const auto &a, const auto &b) { return less(b.path, a.path); });
    }
    return files;
}

void ImageScanner::start(HWND window, Path path, Kind kind, UINT depth, bool archives) {
    cancel();
    std::lock_guard lock(mutex);
    if (!worker.joinable())
        worker = std::jthread([this](auto end) { run(end); });
    stop = std::stop_source{};
    pending = {window, std::move(path), kind, depth, archives};
    ready.notify_one();
}

void ImageScanner::cancel() {
    std::lock_guard lock(mutex);
    stop.request_stop();
    ++generation;
    pending = {};
    found = {};
}

ImageScanner::~ImageScanner() {
    cancel();
    // worker is the first member destroyed. Its jthread stops and joins before
    // any of the state used by run() goes away.
}

bool ImageScanner::take(UINT id, List &files) {
    std::lock_guard lock(mutex);
    if (id != generation)
        return false;
    files = std::move(found);
    return true;
}

void ImageScanner::run(std::stop_token end) {
    Apartment com;
    for (;;) {
        std::unique_lock lock(mutex);
        if (!ready.wait(lock, end, [&] { return pending.window != nullptr; }))
            return;
        auto job = std::move(pending);
        pending = {};
        auto token = stop.get_token();
        lock.unlock();
        List result;
        HRESULT error = S_OK;
        try {
            switch (job.kind) {
            case Kind::File: result = browse(job.path, token, job.depth, job.archives); break;
            case Kind::Folder: result = folderImages(job.path, token, job.depth, job.archives); break;
            case Kind::Archive: result = archiveImages(job.path, token); break;
            }
        } catch (HRESULT hr) {
            error = hr;
        } catch (...) {
            error = E_FAIL;
        }
        lock.lock();
        if (!token.stop_requested()) {
            found = std::move(result);
            PostMessage(job.window, listed, generation, error);
        }
    }
}
