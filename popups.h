#pragma once
#include "popup_ids.h"
#include "themes.h"
#include "viewer.h"
#include "welcome.h"
#include <deque>
#include <dwmapi.h>

// Popups use the same logical pixel grid as the viewer toolbar.
struct PopupStyle {
    Palette c;
    UINT dpi;
    HFONT body, captionFont, title, icon, largeIcon;
    HBRUSH surface, inset;
    int px(int n) const { return MulDiv(n, dpi, 96); }
    HFONT font(int size, int weight = FW_NORMAL, LPCWSTR name = L"Microsoft YaHei UI") const {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, name);
    }
    PopupStyle(Palette palette, UINT scale)
        : c(palette), dpi(scale), body(font(14)), captionFont(font(12)), title(font(18, FW_SEMIBOLD)),
          icon(font(16, FW_NORMAL, L"Segoe Fluent Icons")),
          largeIcon(font(22, FW_NORMAL, L"Segoe Fluent Icons")),
          surface(CreateSolidBrush(nativeColor(c.panel))), inset(CreateSolidBrush(nativeColor(c.canvas))) {}
    PopupStyle(const PopupStyle &) = delete;
    ~PopupStyle() {
        for (auto f : {body, captionFont, title, icon, largeIcon})
            DeleteObject(f);
        DeleteObject(surface);
        DeleteObject(inset);
    }
    void box(HDC dc, RECT r, UINT color, int radius = 0, UINT background = UINT_MAX,
             UINT focus = UINT_MAX) const {
        int w = r.right - r.left, h = r.bottom - r.top;
        if (radius && w > 0 && h > 0) {
            UiSurface shape;
            if (shape.create(w, h)) {
                shape.rounded(px(radius), color, background == UINT_MAX ? c.panel : background,
                              focus == UINT_MAX ? 0 : px(2), focus);
                BitBlt(dc, r.left, r.top, w, h, shape.dc, 0, 0, SRCCOPY);
                return;
            }
        }
        auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
        auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, nativeColor(color));
        RoundRect(dc, r.left, r.top, r.right + 1, r.bottom + 1, px(radius * 2), px(radius * 2));
        SelectObject(dc, brush);
        SelectObject(dc, pen);
    }
    void text(HDC dc, RECT r, const wstring &value, HFONT face, UINT color, UINT align = DT_LEFT) const {
        auto old = SelectObject(dc, face);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, nativeColor(color));
        DrawTextW(dc, value.c_str(), int(value.size()), &r,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | align);
        SelectObject(dc, old);
    }
    RECT rect(int l, int t, int r, int b) const { return {px(l), px(t), px(r), px(b)}; }
    void place(HWND dlg, int id, RECT r) {
        auto child = GetDlgItem(dlg, id);
        SetWindowPos(child, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessage(child, WM_SETFONT, reinterpret_cast<WPARAM>(id == IDC_PHOTO_PATH ? captionFont : body),
                    FALSE);
    }
    void centerDialog(HWND dlg, int width = 448, int height = 252) {
        auto owner = GetWindow(dlg, GW_OWNER);
        auto area = rect(0, 0, width, height);
        AdjustWindowRectExForDpi(&area, DWORD(GetWindowLongPtr(dlg, GWL_STYLE)), FALSE,
                                 DWORD(GetWindowLongPtr(dlg, GWL_EXSTYLE)), dpi);
        RECT ref{};
        GetWindowRect(owner, &ref);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfo(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi);
        auto work = mi.rcWork;
        int w = area.right - area.left, h = area.bottom - area.top;
        auto x = std::clamp((ref.left + ref.right - w) / 2, work.left, std::max(work.left, work.right - w));
        auto y = std::clamp((ref.top + ref.bottom - h) / 2, work.top, std::max(work.top, work.bottom - h));
        SetWindowPos(dlg, nullptr, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
        styleFrame(dlg);
    }
    void styleFrame(HWND dlg) const {
        BOOL dark = c.dark;
        DWM_WINDOW_CORNER_PREFERENCE corner = DWMWCP_ROUND;
        COLORREF border = nativeColor(c.hover);
        DwmSetWindowAttribute(dlg, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(dlg, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        DwmSetWindowAttribute(dlg, DWMWA_BORDER_COLOR, &border, sizeof(border));
    }
};

struct RecycleDialog : PopupStyle {
    static constexpr LPCWSTR cannotRecycle = L"请检查文件状态和回收站设置。";
    static constexpr LPCWSTR fileChanged = L"无法确认原文件，请按 F5 刷新后重试。";
    Path file;
    LPCWSTR failure;
    HWND hot{};
    RecycleDialog(HWND owner, Palette palette, const Path &path, LPCWSTR error = nullptr)
        : PopupStyle(palette, GetDpiForWindow(owner)), file(path), failure(error) {}
    void init(HWND dlg) {
        centerDialog(dlg);
        SetWindowTextW(dlg, failure ? L"MyPic · 删除失败" : L"MyPic · 删除图片");
        SetDlgItemTextW(dlg, IDCANCEL, failure ? L"知道了" : L"取消");
        SetDlgItemTextW(dlg, IDOK, L"移到回收站");
        SetDlgItemTextW(dlg, IDC_PHOTO_PATH, file.c_str());
        place(dlg, IDC_PHOTO_PATH, rect(36, 132, 412, 172));
        place(dlg, IDCANCEL, failure ? rect(322, 194, 424, 232) : rect(188, 194, 286, 232));
        place(dlg, IDOK, rect(298, 194, 424, 232));
        if (failure)
            ShowWindow(GetDlgItem(dlg, IDOK), SW_HIDE);
        SendMessage(dlg, DM_SETDEFID, IDCANCEL, 0);
        SetFocus(GetDlgItem(dlg, IDCANCEL));
    }
    void paint(HDC dc) {
        FillRect(dc, &client, surface);
        UINT red = c.dark ? 0xff929c : 0xb3243f;
        box(dc, rect(24, 24, 68, 68), c.dark ? 0x532e3c : 0xffdce1, 14);
        text(dc, rect(24, 24, 68, 68), failure ? L"\uE7BA" : L"\uE74D", largeIcon, red, DT_CENTER);
        text(dc, rect(82, 17, 430, 46), failure ? L"未能移到回收站" : L"将这张图片移到回收站？", title,
             c.text);
        text(dc, rect(82, 46, 430, 72),
             failure ? failure : L"删除后可从 Windows 回收站还原。", captionFont,
             c.secondary);
        box(dc, rect(24, 88, 424, 180), c.canvas, 12);
        text(dc, rect(36, 96, 412, 127), file.filename().wstring(), body, c.text);
    }
    RECT client{};
    void drawButton(const DRAWITEMSTRUCT &d) {
        bool danger = d.CtlID == IDOK;
        bool over = hot == d.hwndItem;
        RECT r = d.rcItem;
        UINT fill = danger ? (over ? 0xb42139 : 0xc82f46) : (over ? c.hover : c.canvas);
        if (d.itemState & ODS_SELECTED)
            fill = danger ? 0x991e33 : c.hover;
        bool focused = (d.itemState & ODS_FOCUS) != 0;
        UINT ring = danger ? 0xff95a0 : c.accent;
        box(d.hDC, r, fill, 12, c.panel, focused ? ring : UINT_MAX);
        text(d.hDC, r,
             danger    ? L"移到回收站"
             : failure ? L"知道了"
                       : L"取消",
             body, danger ? 0xffffff : c.text, DT_CENTER);
    }
    static INT_PTR CALLBACK proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<RecycleDialog *>(GetWindowLongPtr(dlg, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<RecycleDialog *>(lp);
            SetWindowLongPtr(dlg, DWLP_USER, lp);
            self->init(dlg);
            return FALSE;
        }
        if (!self)
            return FALSE;
        switch (msg) {
        case WM_CTLCOLORDLG:
            return reinterpret_cast<INT_PTR>(self->surface);
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT: {
            auto dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, nativeColor(self->c.secondary));
            SetBkColor(dc, nativeColor(self->c.canvas));
            return reinterpret_cast<INT_PTR>(self->inset);
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            auto dc = BeginPaint(dlg, &ps);
            GetClientRect(dlg, &self->client);
            self->paint(dc);
            EndPaint(dlg, &ps);
            return TRUE;
        }
        case WM_DRAWITEM:
            self->drawButton(*reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_SETCURSOR: {
            auto child = reinterpret_cast<HWND>(wp);
            if (child != self->hot) {
                self->hot = child;
                InvalidateRect(GetDlgItem(dlg, IDCANCEL), nullptr, FALSE);
                InvalidateRect(GetDlgItem(dlg, IDOK), nullptr, FALSE);
            }
            break;
        }
        case WM_CLOSE:
            EndDialog(dlg, IDCANCEL);
            return TRUE;
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL) {
                EndDialog(dlg, IDCANCEL);
                return TRUE;
            }
            if (LOWORD(wp) == IDOK && HIWORD(wp) == BN_CLICKED) {
                bool confirmed = !self->failure && GetFocus() == GetDlgItem(dlg, IDOK);
                EndDialog(dlg, confirmed ? IDOK : IDCANCEL);
                return TRUE;
            }
        }
        return FALSE;
    }
    bool show(HWND owner) {
        return DialogBoxParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_RECYCLE), owner, proc,
                              reinterpret_cast<LPARAM>(this)) == IDOK;
    }
};
