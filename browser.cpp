#include "viewer.h"
#include <exdisp.h>
#include <shlobj.h>
#include <shlwapi.h>

bool supported(const Path &p) {
    auto ext = p.extension();
    for (auto e : imageExtensions)
        if (same(ext, e))
            return true;
    return false;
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
            if (supported(p) || same(p, file))
                result.push_back(std::move(p));
        }
        if (!result.empty())
            return result;
    }
    return {};
}

List browse(const Path &file, std::stop_token stop) {
    try {
        auto list = explorer(file, stop);
        if (!list.empty())
            return list;
    } catch (HRESULT) {
    }
    auto files = folderImages(file.parent_path(), stop);
    if (!supported(file))
        files.push_back(file);
    return files;
}

List folderImages(const Path &folder, std::stop_token stop) {
    List files;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end && !stop.stop_requested();
         it.increment(ec)) {
        std::error_code err;
        if (supported(it->path()) && it->is_regular_file(err))
            files.push_back(it->path());
    }
    if (ec && files.empty())
        throw fs::filesystem_error("Cannot enumerate directory", folder, ec);
    if (stop.stop_requested())
        return {};
    std::sort(files.begin(), files.end(),
              [](auto &a, auto &b) { return StrCmpLogicalW(a.path.c_str(), b.path.c_str()) < 0; });
    return files;
}
