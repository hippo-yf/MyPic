#pragma once
#include "viewer.h"
#include <shellapi.h>
#include <shlobj.h>

// Keep these per-user keys compatible with integration.ps1 -Remove.
template <class Writer> LSTATUS registerViewer(const wstring &exe, Writer write) {
    const wstring classes = L"Software\\Classes\\", prog = L"MyPic.Image";
    const wstring caps = L"Software\\MyPic\\Capabilities";
    const wstring quoted = L"\"" + exe + L"\"", icon = quoted + L",0";
    LSTATUS result = ERROR_SUCCESS;
    auto put = [&](const wstring &key, LPCWSTR name, const wstring &value) {
        if (result == ERROR_SUCCESS)
            result = write(key, name, value);
    };
    put(classes + prog, L"", L"MyPic Image");
    put(classes + prog + L"\\DefaultIcon", L"", icon);
    put(classes + prog + L"\\shell\\open\\command", L"", quoted + L" \"%1\"");
    put(caps, L"ApplicationName", L"MyPic");
    put(caps, L"ApplicationIcon", icon);
    put(caps, L"ApplicationDescription", L"Local image viewer");
    for (auto ext : imageExtensions) {
        put(caps + L"\\FileAssociations", ext, prog);
        put(classes + ext + L"\\OpenWithProgids", prog.c_str(), L"");
    }
    put(L"Software\\RegisteredApplications", L"MyPic", caps);
    return result;
}

template <class Reader, class Writer>
LSTATUS resetBaseAssociations(Reader read, Writer write, wstring &failed) {
    LSTATUS firstError = ERROR_SUCCESS;
    for (wstring ext : imageExtensions) {
        auto key = L"Software\\Classes\\" + ext;
        wstring previous;
        LSTATUS status = read(key, previous);
        if (status == ERROR_SUCCESS && _wcsicmp(previous.c_str(), L"MyPic.Image") == 0)
            continue; // Keep the previous backup across repeated resets and moves.
        if (status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
            // Distinguish a missing default value from an explicitly empty REG_SZ.
            status = write(L"Software\\MyPic\\Capabilities\\PreviousAssociations", ext.c_str(),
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

inline void configureDefaults(HWND owner) {
    wchar_t exe[32768];
    auto len = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (!len || len >= ARRAYSIZE(exe)) {
        MessageBoxW(owner, L"无法获取当前 MyPic 的路径。", L"MyPic", MB_ICONERROR);
        return;
    }
    auto write = [](const wstring &key, LPCWSTR name, const wstring &value) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                               DWORD((value.size() + 1) * sizeof(wchar_t)));
    };
    auto status = registerViewer(exe, write);
    if (status != ERROR_SUCCESS) {
        auto message = L"注册图片打开方式失败，系统错误码 " + std::to_wstring(status);
        MessageBoxW(owner, message.c_str(), L"MyPic", MB_ICONERROR);
        return;
    }
    auto read = [](const wstring &key, wstring &value) {
        wchar_t data[1024]{};
        DWORD size = sizeof(data);
        auto result =
            RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, data, &size);
        if (result == ERROR_SUCCESS)
            value = data;
        return result;
    };
    wstring failed;
    status = resetBaseAssociations(read, write, failed);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (status != ERROR_SUCCESS) {
        auto message = L"以下格式的基础关联未更新：" + failed + L"\n系统错误码 " + std::to_wstring(status);
        MessageBoxW(owner, message.c_str(), L"MyPic", MB_ICONWARNING);
    }
    auto launch = [&](LPCWSTR uri) {
        return reinterpret_cast<INT_PTR>(
                   ShellExecuteW(owner, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    };
    if (!launch(L"ms-settings:defaultapps?registeredAppUser=MyPic") && !launch(L"ms-settings:defaultapps"))
        MessageBoxW(owner,
                    L"已注册 MyPic。请在 Windows 设置 → 应用 → 默认应用中搜索 MyPic，选择要关联的图片格式。",
                    L"MyPic", MB_ICONINFORMATION);
}
