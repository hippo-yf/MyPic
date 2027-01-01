#pragma once
#include "viewer.h"
#include <shlobj.h>
#include <shlwapi.h>

// General-purpose archives stay with the user's archive manager.
inline constexpr auto formatExtensions = [] {
    std::array<LPCWSTR, imageExtensions.size() + std::size(comicArchiveExtensions)> all{};
    std::copy(std::begin(comicArchiveExtensions), std::end(comicArchiveExtensions),
              std::copy(imageExtensions.begin(), imageExtensions.end(), all.begin()));
    return all;
}();
using AssociationSelection = std::array<bool, formatExtensions.size()>;
inline constexpr LPCWSTR associationKey = L"Software\\MyPic\\Capabilities\\FileAssociations";
inline constexpr LPCWSTR backupKey = L"Software\\MyPic\\Capabilities\\PreviousAssociations";

// An extension-specific secondary verb remains available even if the user
// chooses a different default app. Never add this to a shared image ProgID.
inline wstring viewerVerbKey(LPCWSTR ext) {
    return wstring(L"Software\\Classes\\SystemFileAssociations\\") + ext + L"\\shell\\MyPic.Open";
}

// Keep these per-user keys compatible with integration.ps1 -Remove.
template <class Writer, class Range = decltype(associationExtensions)>
LSTATUS registerViewer(const wstring &exe, Writer write, const Range &extensions = associationExtensions) {
    const wstring classes = L"Software\\Classes\\", prog = L"MyPic.Image";
    const wstring caps = L"Software\\MyPic\\Capabilities";
    const wstring quoted = L"\"" + exe + L"\"", icon = quoted + L",0";
    const wstring command = quoted + L" \"%1\"";
    LSTATUS result = ERROR_SUCCESS;
    auto put = [&](const wstring &key, LPCWSTR name, const wstring &value) {
        if (result == ERROR_SUCCESS)
            result = write(key, name, value);
    };
    put(classes + prog, L"", L"MyPic Image");
    put(classes + prog + L"\\DefaultIcon", L"", icon);
    put(classes + prog + L"\\shell", L"", L"open");
    put(classes + prog + L"\\shell\\open\\command", L"", command);
    put(caps, L"ApplicationName", L"MyPic");
    put(caps, L"ApplicationIcon", icon);
    put(caps, L"ApplicationDescription", L"Local image viewer");
    put(L"Software\\RegisteredApplications", L"MyPic", caps);
    for (auto ext : extensions) {
        put(classes + ext + L"\\OpenWithProgids", prog.c_str(), L"");
        put(associationKey, ext, prog);
        auto verb = viewerVerbKey(ext);
        put(verb + L"\\command", L"", command);
        put(verb, L"Icon", icon);
        put(verb, L"", L"用 MyPic 打开");
    }
    return result;
}

template <class Reader, class Writer, class Range = decltype(associationExtensions)>
LSTATUS resetBaseAssociations(Reader read, Writer write, wstring &failed,
                              const Range &extensions = associationExtensions) {
    LSTATUS firstError = ERROR_SUCCESS;
    for (wstring ext : extensions) {
        auto key = L"Software\\Classes\\" + ext;
        wstring previous;
        LSTATUS status = read(key, previous);
        if (status == ERROR_SUCCESS && _wcsicmp(previous.c_str(), L"MyPic.Image") == 0)
            continue; // Keep the previous backup across repeated resets and moves.
        if (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
            // Distinguish a missing default value from an explicitly empty REG_SZ.
            status = write(backupKey, ext.c_str(),
                           status == ERROR_SUCCESS ? L"=" + previous : L"-");
            if (status == ERROR_SUCCESS)
                status = write(key, L"", L"MyPic.Image");
        }
        if (status != ERROR_SUCCESS) {
            if (firstError == ERROR_SUCCESS)
                firstError = status;
            failed += L" " + ext;
        }
    }
    return firstError;
}

inline bool absentValue(LSTATUS status) {
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}
inline LSTATUS readAssociation(const wstring &key, LPCWSTR name, wstring &value) {
    wchar_t data[1024]{};
    DWORD size = sizeof(data);
    auto status = RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, data, &size);
    if (status == ERROR_SUCCESS)
        value = data;
    return status;
}
template <class Reader> AssociationSelection registeredFormats(Reader read) {
    AssociationSelection selected{};
    for (size_t i = 0; i < selected.size(); ++i) {
        wstring value;
        selected[i] = !read(associationKey, formatExtensions[i], value) &&
                      !_wcsicmp(value.c_str(), L"MyPic.Image");
    }
    return selected;
}

inline wstring viewerExecutable() {
    wchar_t path[32768];
    auto len = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    return len && len < ARRAYSIZE(path) ? wstring(path, len) : wstring{};
}

// Registration only makes MyPic a candidate. Ask the shell which executable
// actually handles Open, including a choice made through "Open with".
inline AssociationSelection defaultFormats(const wstring &exe) {
    AssociationSelection defaults{};
    if (exe.empty())
        return defaults;
    wchar_t path[32768];
    for (size_t i = 0; i < defaults.size(); ++i) {
        DWORD length = ARRAYSIZE(path);
        defaults[i] = AssocQueryStringW(ASSOCF_NONE, ASSOCSTR_EXECUTABLE, formatExtensions[i],
                                        L"open", path, &length) == S_OK && !_wcsicmp(path, exe.c_str());
    }
    return defaults;
}

// Remove only our own entries. A program chosen since registration must survive.
template <class Reader, class Writer, class Eraser>
LSTATUS removeFormat(LPCWSTR ext, Reader read, Writer write, Eraser erase) {
    const wstring key = wstring(L"Software\\Classes\\") + ext;
    auto clear = [&](const wstring &path, LPCWSTR name) {
        auto status = erase(path, name);
        return absentValue(status) ? ERROR_SUCCESS : status;
    };
    wstring current;
    auto status = read(key, L"", current);
    if (status && !absentValue(status))
        return status;
    if (!status && !_wcsicmp(current.c_str(), L"MyPic.Image")) {
        wstring saved;
        status = read(backupKey, ext, saved);
        if (status && !absentValue(status))
            return status;
        if (!status && saved != L"-" && !saved.starts_with(L'='))
            return ERROR_INVALID_DATA;
        status = saved.starts_with(L'=') ? write(key, L"", saved.substr(1)) : clear(key, L"");
        if (status)
            return status;
    }
    if ((status = clear(viewerVerbKey(ext), nullptr)) ||
        (status = clear(key + L"\\OpenWithProgids", L"MyPic.Image")) || (status = clear(backupKey, ext)))
        return status;
    return clear(associationKey, ext);
}

template <class Reader, class Writer, class Eraser>
LSTATUS applyFormats(const wstring &exe, const AssociationSelection &before, const AssociationSelection &after,
                     Reader read, Writer write, Eraser erase, wstring &failed) {
    // Reapply also repairs registrations from older versions or a moved
    // portable folder, even if the set of checked formats did not change.
    std::vector<LPCWSTR> selected;
    for (size_t i = 0; i < after.size(); ++i)
        if (after[i])
            selected.push_back(formatExtensions[i]);
    LSTATUS result = ERROR_SUCCESS;
    if (!selected.empty()) {
        result = registerViewer(exe, write, selected);
        if (result)
            return result;
        auto base = [&](const wstring &key, wstring &value) { return read(key, L"", value); };
        result = resetBaseAssociations(base, write, failed, selected);
    }
    for (size_t i = 0; i < after.size(); ++i) {
        if (after[i] || !before[i])
            continue;
        auto status = removeFormat(formatExtensions[i], read, write, erase);
        if (status) {
            failed += wstring(L" ") + formatExtensions[i];
            if (!result)
                result = status;
        }
    }
    return result;
}

inline void configureDefaults(HWND owner, const AssociationSelection &before, const AssociationSelection &after,
                              AssociationSelection &defaults) {
    auto exe = viewerExecutable();
    if (exe.empty()) {
        MessageBoxW(owner, L"无法获取当前 MyPic 的路径。", L"MyPic", MB_ICONERROR);
        return;
    }
    auto write = [](const wstring &key, LPCWSTR name, const wstring &value) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                               DWORD((value.size() + 1) * sizeof(wchar_t)));
    };
    auto erase = [](const wstring &key, LPCWSTR name) {
        // Only our private MyPic.Open verb uses a null name. The empty
        // string elsewhere denotes just the unnamed value of an extension.
        if (!name)
            return RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
        return RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), name);
    };
    wstring failed;
    auto status = applyFormats(exe, before, after, readAssociation, write, erase, failed);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    defaults = defaultFormats(exe);
    if (status != ERROR_SUCCESS) {
        auto message = L"未能更新部分打开方式" + failed + L"\n系统错误码 " + std::to_wstring(status);
        MessageBoxW(owner, message.c_str(), L"MyPic", MB_ICONWARNING);
    }
}
