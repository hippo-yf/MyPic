#pragma once
#include "popups.h"
#include <array>
#include <future>
#include <optional>
#include <shellapi.h>
#include <thread>
#include <winhttp.h>

inline constexpr wchar_t currentVersion[] = L"" MYPIC_VERSION;
inline constexpr wchar_t releasePage[] = L"https://github.com/hippo-yf/MyPic/releases/latest";
inline constexpr wchar_t giteeReleasePage[] = L"https://gitee.com/hippo-yf/MyPic/releases";

using ReleaseVersion = std::array<unsigned, 3>;
inline std::optional<ReleaseVersion> parseRelease(std::wstring_view tag) {
    if (tag.starts_with(L'v') || tag.starts_with(L'V'))
        tag.remove_prefix(1);
    ReleaseVersion parts{};
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i && !tag.empty() && tag.front() == L'.')
            tag.remove_prefix(1);
        else if (i)
            return {};
        if (tag.empty() || tag.front() < L'0' || tag.front() > L'9')
            return {};
        while (!tag.empty() && tag.front() >= L'0' && tag.front() <= L'9') {
            parts[i] = parts[i] * 10 + tag.front() - L'0';
            if (parts[i] > 65535)
                return {};
            tag.remove_prefix(1);
        }
    }
    if (!tag.empty())
        return {};
    return parts;
}

inline wstring latestRelease() {
    using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    Handle session(WinHttpOpen(L"MyPic/" MYPIC_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                               nullptr, nullptr, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 4000, 4000, 4000, 6000))
        return {};
    Handle host(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0),
                WinHttpCloseHandle);
    if (!host)
        return {};
    Handle req(WinHttpOpenRequest(host.get(), L"HEAD", L"/hippo-yf/MyPic/releases/latest", nullptr,
                                  nullptr, nullptr, WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    // GitHub redirects /latest to the release tag. No page or binary download.
    DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES;
    DWORD status = 0, size = sizeof(status);
    if (!req || !WinHttpSetOption(req.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
        !WinHttpSendRequest(req.get(), nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(req.get(), nullptr) ||
        !WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr,
                             &status, &size, nullptr) || status != 302)
        return {};
    wchar_t url[512]{};
    size = sizeof(url);
    if (!WinHttpQueryHeaders(req.get(), WINHTTP_QUERY_LOCATION, nullptr, url, &size, nullptr))
        return {};
    constexpr std::wstring_view prefix = L"https://github.com/hippo-yf/MyPic/releases/tag/";
    std::wstring_view location(url);
    if (!location.starts_with(prefix))
        return {};
    return wstring(location.substr(prefix.size()));
}

struct AboutDialog : PopupStyle {
    std::future<wstring> &pending;
    wstring status = L"版本更新", detail = L"点击「检查更新」查询 GitHub 上的最新正式版。";
    HWND hot{};
    bool checking = false, newer = false;
    AboutDialog(HWND owner, Palette palette, std::future<wstring> &job)
        : PopupStyle(palette, GetDpiForWindow(owner)), pending(job) {}
    void result(const wstring &tag) {
        auto local = parseRelease(currentVersion), remote = parseRelease(tag);
        newer = local && remote && *remote > *local;
        if (!local || !remote) {
            status = L"无法检查更新";
            detail = L"请检查网络后重试，或前往 GitHub、Gitee 查看发布版本。";
        } else {
            status = newer ? L"发现新版本" : *local == *remote ? L"已是最新版本" : L"当前版本高于公开版本";
            detail = L"GitHub 最新正式版  " + tag;
        }
    }
    void checkNow(HWND dlg) {
        newer = false;
        status = L"正在检查更新…";
        detail = L"正在连接 GitHub";
        EnableWindow(GetDlgItem(dlg, IDOK), FALSE);
        SetDlgItemText(dlg, IDC_RELEASES, L"GitHub 发布页");
        InvalidateRect(dlg, nullptr, FALSE);
        // The worker owns no window or dialog state. Reopening can reuse a pending request.
        try {
            if (!pending.valid()) {
                std::packaged_task<wstring()> task(latestRelease);
                auto job = task.get_future();
                std::thread(std::move(task)).detach();
                pending = std::move(job);
            }
            if (SetTimer(dlg, 1, 100, nullptr)) {
                checking = true;
                return;
            }
        } catch (const std::exception &) {}
        result({});
        EnableWindow(GetDlgItem(dlg, IDOK), TRUE);
    }
    void paint(HWND dlg, HDC dc) {
        RECT client{};
        GetClientRect(dlg, &client);
        FillRect(dc, &client, surface);
        auto iconHandle = static_cast<HICON>(LoadImage(GetModuleHandle(nullptr), MAKEINTRESOURCE(101),
                                                       IMAGE_ICON, px(54), px(54), LR_SHARED));
        DrawIconEx(dc, px(24), px(19), iconHandle, px(54), px(54), 0, nullptr, DI_NORMAL);
        text(dc, rect(94, 16, 240, 47), L"MyPic", title, c.text);
        text(dc, rect(240, 16, 424, 47), L"作者  Hippo-yf", body, c.secondary, DT_RIGHT);
        text(dc, rect(94, 46, 424, 74), wstring(L"当前版本  ") + currentVersion + L"   ·   Windows x64",
             body, c.secondary);
        box(dc, rect(24, 88, 424, 176), c.canvas, 12);
        text(dc, rect(42, 99, 411, 133), status, title, newer ? c.accent : c.text);
        text(dc, rect(42, 133, 411, 164), detail, captionFont, c.secondary);
    }
    static INT_PTR CALLBACK proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<AboutDialog *>(GetWindowLongPtr(dlg, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<AboutDialog *>(lp);
            SetWindowLongPtr(dlg, DWLP_USER, lp);
            self->centerDialog(dlg);
            SetWindowText(dlg, L"MyPic · 关于和更新");
            self->place(dlg, IDC_RELEASES, self->rect(24, 194, 136, 232));
            self->place(dlg, IDC_GITEE_RELEASES, self->rect(146, 194, 248, 232));
            self->place(dlg, IDOK, self->rect(262, 194, 352, 232));
            self->place(dlg, IDCANCEL, self->rect(362, 194, 424, 232));
            SetDlgItemText(dlg, IDC_RELEASES, L"GitHub 发布页");
            SetDlgItemText(dlg, IDC_GITEE_RELEASES, L"Gitee 发布页");
            SetDlgItemText(dlg, IDOK, L"检查更新");
            SetDlgItemText(dlg, IDCANCEL, L"关闭");
            SendMessage(dlg, DM_SETDEFID, IDCANCEL, 0);
            SetFocus(GetDlgItem(dlg, IDCANCEL));
            return FALSE;
        }
        if (!self)
            return FALSE;
        switch (msg) {
        case WM_TIMER:
            if (wp != 1 || !self->checking || !self->pending.valid() ||
                self->pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                break;
            KillTimer(dlg, 1);
            self->checking = false;
            try {
                self->result(self->pending.get());
            } catch (const std::exception &) {
                self->result({});
            }
            EnableWindow(GetDlgItem(dlg, IDOK), TRUE);
            SetDlgItemText(dlg, IDC_RELEASES, self->newer ? L"GitHub 下载" : L"GitHub 发布页");
            InvalidateRect(dlg, nullptr, FALSE);
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(dlg, &ps);
            self->paint(dlg, dc);
            EndPaint(dlg, &ps);
            return TRUE;
        }
        case WM_SETCURSOR: {
            auto child = reinterpret_cast<HWND>(wp);
            if (self->hot != child) {
                self->hot = child;
                for (int id : {IDC_RELEASES, IDC_GITEE_RELEASES, IDOK, IDCANCEL})
                    InvalidateRect(GetDlgItem(dlg, id), nullptr, FALSE);
            }
            break;
        }
        case WM_DRAWITEM: {
            auto &d = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
            auto &c = self->c;
            bool over = self->hot == d.hwndItem || (d.itemState & ODS_SELECTED);
            self->box(d.hDC, d.rcItem, over ? c.hover : c.canvas, 12, c.panel,
                      d.itemState & ODS_FOCUS ? c.accent : UINT_MAX);
            wchar_t label[64]{};
            GetWindowText(d.hwndItem, label, 64);
            bool link = d.CtlID == IDC_RELEASES || d.CtlID == IDC_GITEE_RELEASES;
            self->text(d.hDC, d.rcItem, label, self->body,
                       d.itemState & ODS_DISABLED ? c.muted : link ? c.accent : c.text,
                       DT_CENTER);
            return TRUE;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDOK && HIWORD(wp) == BN_CLICKED) {
                if (IsWindowEnabled(GetDlgItem(dlg, IDOK)))
                    self->checkNow(dlg);
                return TRUE;
            }
            if (LOWORD(wp) == IDC_RELEASES || LOWORD(wp) == IDC_GITEE_RELEASES) {
                auto url = LOWORD(wp) == IDC_GITEE_RELEASES ? giteeReleasePage : releasePage;
                ShellExecute(dlg, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
                return TRUE;
            }
            if (LOWORD(wp) != IDCANCEL)
                break;
            [[fallthrough]];
        case WM_CLOSE:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        }
        return FALSE;
    }
    void show(HWND owner) {
        DialogBoxParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_ABOUT), owner, proc,
                       reinterpret_cast<LPARAM>(this));
    }
};
