// Copyright (C) 2026 Hippo-yf
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <commctrl.h>

// An owned, modeless window. The viewer remains the single source of truth
// for the selected values, including changes made with the RAW badge.
struct SettingsDialog {
    enum Page { Appearance, Browsing, Zoom, Playback, System, PageCount };
    static constexpr LPCWSTR pages[] = {L"外观", L"浏览", L"缩放", L"放映", L"打开方式"};
    static constexpr LPCWSTR symbols[] = {L"\uE790", L"\uE8B9", L"\uE71E", L"\uE786", L"\uE8E5"};
    static constexpr int width = 480, height = 348, tabId = 1200, optionId = 2000, formatId = 3000;
    enum { DepthEdit = 1300, DepthMinus, DepthPlus, WheelSlider, IntervalSlider };
    struct Group {
        LPCWSTR title;
        size_t first;
        int top;
    };
    static constexpr Group groups[] = {
        {L"常用图片", 0, 44},
        {L"相机 RAW", associationExtensions.size() - std::size(rawExtensions), 116},
        {L"设计与矢量", associationExtensions.size(), 188},
        {L"压缩包", imageExtensions.size(), 239}
    };
    static constexpr int groupId = 1400;
    static bool isGroupButton(int id) {
        return id >= groupId && id < groupId + 2 * int(std::size(groups));
    }
    static constexpr size_t groupEnd(size_t g) {
        return g + 1 < std::size(groups) ? groups[g + 1].first : formatExtensions.size();
    }
    static constexpr int control(Action a) { return optionId + int(a); }
    struct Button {
        HWND window;
        int page;
        RECT bounds;
    };
    App &app;
    HWND win{}, hot{};
    int page = Appearance;
    std::unique_ptr<PopupStyle> ui;
    std::vector<Button> buttons;
    AssociationSelection original{}, formats{};

    explicit SettingsDialog(App &owner) : app(owner) {}
    void show() {
        if (!win) {
            if (!CreateDialogParamW(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_SETTINGS), app.win, proc,
                                    reinterpret_cast<LPARAM>(this))) {
                MessageBoxW(app.win, L"无法打开设置窗口。", L"MyPic", MB_ICONERROR);
                return;
            }
        }
        ShowWindow(win, SW_SHOWNORMAL);
        SetForegroundWindow(win);
        SetFocus(GetDlgItem(win, tabId + page));
    }
    void build() {
        INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES};
        InitCommonControlsEx(&controls);
        auto add = [&](int p, int id, const wstring &name, int x, int y, int w, int h,
                       LPCWSTR type = L"BUTTON", DWORD style = BS_OWNERDRAW) {
            HWND child = CreateWindowExW(0, type, name.c_str(), WS_CHILD | WS_TABSTOP | style,
                                         0, 0, 0, 0, win, reinterpret_cast<HMENU>(INT_PTR(id)),
                                         GetModuleHandle(nullptr), nullptr);
            buttons.push_back({child, p, {x, y, x + w, y + h}});
            return child;
        };
        for (int i = 0; i < PageCount; ++i)
            add(-1, tabId + i, pages[i], 8 + i * 88, 3, i == System ? 112 : 88, 37);
        auto row = [&](Page p, Action first, int x, int y, int w, auto &names) {
            int count = int(std::size(names));
            for (int i = 0; i < count; ++i) {
                int left = (w + 5) * i / count, next = (w + 5) * (i + 1) / count;
                add(p, control(first) + i, names[i], x + left, y, next - left - 5, 28);
            }
        };
        auto slider = [&](Page p, int id, LPCWSTR label, int y, UINT min, UINT max, UINT pos) {
            HWND bar = add(p, id, label, 18, y, 444, 30, TRACKBAR_CLASSW, TBS_HORZ | TBS_NOTICKS | TBS_FIXEDLENGTH);
            SetWindowSubclass(bar, barProc, 1, reinterpret_cast<DWORD_PTR>(this));
            SendMessage(bar, TBM_SETRANGE, FALSE, MAKELONG(min, max));
            SendMessage(bar, TBM_SETPAGESIZE, 0, 10);
            SendMessage(bar, TBM_SETPOS, FALSE, pos);
        };
        int counts[2]{};
        for (int i = 0; i < int(std::size(themes)); ++i) {
            int col = themes[i].dark ? 0 : 1;
            add(Appearance, control(ThemeFirst) + i, themes[i].name, 18 + col * 228, 66 + counts[col]++ * 27, 216, 24);
        }
        constexpr LPCWSTR info[] = {L"完整", L"精简", L"隐藏"};
        row(Appearance, InfoAll, 127, 264, 335, info);

        add(Browsing, control(TogglePreload), L"预加载下一张", 10, 48, 460, 46);
        constexpr LPCWSTR raw[] = {L"预览", L"高清"};
        row(Browsing, RawPreview, 236, 106, 226, raw);
        add(Browsing, control(ToggleSubfolders), L"遍历子文件夹", 10, 161, 460, 46);
        constexpr LPCWSTR depth[] = {L"指定深度", L"不限深度"};
        row(Browsing, DepthLimited, 18, 222, 226, depth);
        add(Browsing, DepthMinus, L"−", 280, 222, 28, 28);
        auto edit = add(Browsing, DepthEdit, std::to_wstring(app.subfolderDepth), 312, 226, 84, 20,
                        L"EDIT", ES_CENTER | ES_NUMBER | ES_AUTOHSCROLL);
        SendMessage(edit, EM_SETLIMITTEXT, 10, 0);
        add(Browsing, DepthPlus, L"+", 400, 222, 28, 28);

        constexpr LPCWSTR wheel[] = {L"滚轮", L"Ctrl + 滚轮"};
        row(Zoom, ZoomWheel, 18, 81, 444, wheel);
        slider(Zoom, WheelSlider, L"滚轮缩放步长", 155, 0, 100, app.wheelStep);
        constexpr LPCWSTR window[] = {L"窗口固定", L"跟随缩放"};
        row(Zoom, ZoomWindowFixed, 18, 251, 444, window);

        row(Playback, SlideEffectFirst, 18, 81, 444, slideEffects);
        slider(Playback, IntervalSlider, L"切换间隔", 155, Slideshow::minMs / Slideshow::stepMs,
               Slideshow::maxMs / Slideshow::stepMs, app.slides.intervalMs / Slideshow::stepMs);
        add(Playback, control(SlideLoop), L"循环放映", 10, 231, 460, 46);

        original = formats = registeredFormats(readAssociation);
        for (size_t g = 0; g < std::size(groups); ++g) {
            int id = groupId + 2 * int(g);
            add(System, id, L"全选", 365, groups[g].top, 40, 20);
            add(System, id + 1, L"全不选", 408, groups[g].top, 54, 20);
            for (size_t i = groups[g].first; i < groupEnd(g); ++i) {
                int j = int(i - groups[g].first);
                wstring label(formatExtensions[i] + 1);
                CharUpperBuffW(label.data(), DWORD(label.size()));
                add(System, formatId + int(i), label, 18 + j % 8 * 56, groups[g].top + 21 + j / 8 * 25, 52, 22);
            }
        }
        add(System, control(SetDefaults), L"应用", 311, 312, 72, 28);
        add(-1, IDOK, L"完成", 390, 312, 72, 28);
    }
    void enableControls() const {
        for (auto a : {DepthLimited, DepthAll})
            EnableWindow(GetDlgItem(win, control(a)), app.includeSubfolders);
        bool limited = app.includeSubfolders && !app.allDepths;
        EnableWindow(GetDlgItem(win, DepthEdit), limited);
        EnableWindow(GetDlgItem(win, DepthMinus), limited && app.subfolderDepth > 1);
        EnableWindow(GetDlgItem(win, DepthPlus), limited && app.subfolderDepth < INT_MAX);
        EnableWindow(GetDlgItem(win, control(SetDefaults)), original != formats);
    }
    void commitDepth(int change = 0) {
        BOOL valid{};
        UINT value = GetDlgItemInt(win, DepthEdit, &valid, FALSE);
        if (!valid || !value || value > INT_MAX)
            value = app.subfolderDepth;
        app.setSubfolderDepth(std::clamp(UINT(int64_t(value) + change), 1u, UINT(INT_MAX)));
        SetDlgItemInt(win, DepthEdit, app.subfolderDepth, FALSE);
        enableControls();
    }
    void slide(HWND bar, bool save) {
        UINT pos = UINT(SendMessage(bar, TBM_GETPOS, 0, 0));
        if (GetDlgCtrlID(bar) == WheelSlider)
            app.setWheelStep(pos, save);
        else
            app.setSlideInterval(pos * Slideshow::stepMs, save);
        auto label = ui->rect(300, 124, 465, 155);
        InvalidateRect(win, &label, FALSE);
    }
    void layout(UINT scale, const RECT *suggested = nullptr) {
        auto old = std::move(ui);
        ui = std::make_unique<PopupStyle>(app.colors, scale);
        if (!old) {
            ui->centerDialog(win, width, height);
        } else {
            if (suggested) {
                auto r = ui->rect(0, 0, width, height);
                // USER32 owns the title bar and border. Measure them with the
                // window's current DPI independently of the content layout.
                AdjustWindowRectExForDpi(&r, DWORD(GetWindowLongPtr(win, GWL_STYLE)), FALSE,
                                         DWORD(GetWindowLongPtr(win, GWL_EXSTYLE)), GetDpiForWindow(win));
                SetWindowPos(win, nullptr, suggested->left, suggested->top, r.right - r.left, r.bottom - r.top,
                             SWP_NOACTIVATE | SWP_NOZORDER);
            }
            ui->styleFrame(win);
        }
        COLORREF bg = nativeColor(app.colors.panel), fg = nativeColor(app.colors.text);
        DwmSetWindowAttribute(win, DWMWA_CAPTION_COLOR, &bg, sizeof(bg));
        DwmSetWindowAttribute(win, DWMWA_TEXT_COLOR, &fg, sizeof(fg));
        for (auto &b : buttons) {
            auto r = b.bounds;
            ui->place(win, GetDlgCtrlID(b.window), ui->rect(r.left, r.top, r.right, r.bottom));
        }
        for (int id : {WheelSlider, IntervalSlider})
            SendDlgItemMessage(win, id, TBM_SETTHUMBLENGTH, ui->px(23), 0);
        selectPage(page);
    }
    void selectPage(int index) {
        page = index;
        hot = nullptr;
        enableControls();
        for (auto &b : buttons)
            ShowWindow(b.window, b.page < 0 || b.page == page ? SW_SHOWNA : SW_HIDE);
        RedrawWindow(win, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    void refresh() {
        if (!win || !ui)
            return;
        enableControls();
        if (ui->c.name != app.colors.name)
            layout(ui->dpi);
        else
            RedrawWindow(win, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    void paint(HDC dc) const {
        auto &s = *ui;
        auto &c = s.c;
        auto all = s.rect(0, 0, width, height);
        FillRect(dc, &all, s.surface);
        for (int y : {40, 303})
            s.box(dc, s.rect(0, y, width, y + 1), c.hover);
        auto heading = [&](int y, LPCWSTR title, const wstring &hint = L"", bool value = false) {
            s.text(dc, s.rect(18, y, 206, y + 24), title, s.body, c.text);
            s.text(dc, s.rect(139, y, 462, y + 24), hint, value ? s.body : s.captionFont,
                   value ? c.accent : c.secondary, DT_RIGHT);
        };
        switch (page) {
        case Appearance:
            for (int i : {0, 1}) {
                int x = 18 + 228 * i;
                s.text(dc, s.rect(x, 42, x + 216, 65), i ? L"浅色主题" : L"深色主题", s.captionFont, c.secondary);
            }
            heading(266, L"信息栏");
            break;
        case Browsing:
            heading(108, L"RAW 加载方式");
            s.box(dc, s.rect(18, 149, 462, 150), c.hover);
            s.box(dc, s.rect(312, 222, 396, 250), c.canvas, 5);
            s.text(dc, s.rect(437, 222, 462, 250), L"层", s.body, c.secondary);
            s.text(dc, s.rect(18, 259, 462, 288), L"1 层仅包含当前目录和它的直接子文件夹。", s.captionFont, c.secondary);
            break;
        case Zoom:
        case Playback: {
            bool zoom = page == Zoom;
            auto ms = app.slides.intervalMs;
            heading(51, zoom ? L"缩放操作" : L"过渡动画",
                    !zoom ? L"" : app.zoomWithCtrl ? L"滚轮切换图片" : L"Ctrl + 滚轮切换图片");
            heading(128, zoom ? L"每格缩放步长" : L"切换间隔",
                    zoom ? std::to_wstring(app.wheelStep) + L"%" :
                           std::to_wstring(ms / 1000) + L"." + std::to_wstring(ms % 1000 / 100) + L" 秒", true);
            s.text(dc, s.rect(18, 184, 114, 206), zoom ? L"0%" : L"1 秒", s.captionFont, c.secondary);
            s.text(dc, s.rect(359, 184, 462, 206), zoom ? L"100%" : L"60 秒", s.captionFont, c.secondary, DT_RIGHT);
            s.text(dc, s.rect(85, 184, 395, 206), zoom ? L"0% 关闭滚轮缩放" : L"图片加载完成后开始计时",
                   s.captionFont, c.secondary, DT_CENTER);
            if (zoom)
                heading(221, L"缩放时的窗口", L"最大化和全屏时保持窗口大小");
            break;
        }
        case System:
            for (size_t g = 0; g < std::size(groups); ++g) {
                auto &group = groups[g];
                auto count = std::count(formats.begin() + group.first, formats.begin() + groupEnd(g), true);
                auto label = wstring(group.title) + L"   " + std::to_wstring(count) + L" / " +
                             std::to_wstring(groupEnd(g) - group.first);
                s.text(dc, s.rect(18, group.top, 340, group.top + 20), label, s.captionFont, c.secondary);
            }
            break;
        }
        auto hint = page == System ? L"已选 " + std::to_wstring(std::count(formats.begin(), formats.end(), true)) +
                                    L" 项，应用后在 Windows 中确认" : L"更改立即生效并自动保存";
        s.text(dc, s.rect(18, 312, 307, 340), hint, s.captionFont, c.secondary);
    }
    static LRESULT CALLBACK barProc(HWND bar, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        auto self = reinterpret_cast<SettingsDialog *>(data);
        if (msg == WM_NCDESTROY)
            RemoveWindowSubclass(bar, barProc, id);
        if (self->ui) {
            if (msg == WM_ERASEBKGND)
                return TRUE;
            if (msg == WM_PRINTCLIENT) {
                self->drawBar(bar, HDC(wp));
                return 0;
            }
            if (msg == WM_PAINT) {
                // The native control invalidates just the old and new thumb.
                // Expand the clip before painting our larger thumb and filled rail.
                InvalidateRect(bar, nullptr, FALSE);
                PAINTSTRUCT ps{};
                auto dc = BeginPaint(bar, &ps);
                self->drawBar(bar, dc);
                EndPaint(bar, &ps);
                return 0;
            }
        }
        return DefSubclassProc(bar, msg, wp, lp);
    }
    void drawBar(HWND bar, HDC target) const {
        auto &s = *ui;
        auto &c = s.c;
        RECT bounds{}, thumb{};
        GetClientRect(bar, &bounds);
        SendMessage(bar, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        UiSurface buffer;
        if (!buffer.create(bounds.right, bounds.bottom))
            return;
        HDC dc = buffer.dc;
        FillRect(dc, &bounds, s.surface);
        int r = s.px(8), t = s.px(2);
        int inset = std::max(r, int(thumb.right - thumb.left) / 2);
        if (bounds.right <= 2 * inset)
            return;
        int x = std::clamp(int(thumb.left + thumb.right) / 2, inset, int(bounds.right) - inset), y = bounds.bottom / 2;
        s.box(dc, {inset, y - t, bounds.right - inset, y + t}, c.muted, 2);
        if (x > inset)
            s.box(dc, {inset, y - t, x, y + t}, c.accent, 2);
        s.box(dc, {x - r, y - r, x + r, y + r}, c.accent, 8, c.panel, c.canvas);
        if (GetFocus() == bar && !(SendMessage(bar, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            DrawFocusRect(dc, &bounds);
        BitBlt(target, 0, 0, bounds.right, bounds.bottom, dc, 0, 0, SRCCOPY);
    }
    void drawButton(const DRAWITEMSTRUCT &d) const {
        auto &s = *ui;
        const auto &c = s.c;
        const int id = int(d.CtlID);
        if (id == WheelSlider || id == IntervalSlider)
            return drawBar(d.hwndItem, d.hDC);
        const bool enabled = IsWindowEnabled(d.hwndItem);
        const bool hover = enabled && (hot == d.hwndItem || (d.itemState & ODS_SELECTED));
        const bool focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
        RECT bounds = d.rcItem;
        UiSurface buffer;
        if (!buffer.create(bounds.right, bounds.bottom))
            return;
        HDC dc = buffer.dc;
        FillRect(dc, &bounds, s.surface);
        wchar_t label[96]{};
        GetWindowTextW(d.hwndItem, label, int(std::size(label)));
        if (id >= tabId && id < tabId + PageCount) {
            const int i = id - tabId;
            const bool active = i == page;
            int w = i == System ? 112 : 88;
            UINT color = active ? c.accent : hover ? c.text : c.secondary;
            if (hover || focus)
                s.box(dc, s.rect(2, 1, w - 2, 32), c.hover, 5, c.panel, focus ? c.accent : UINT_MAX);
            s.text(dc, s.rect(13, 0, 35, 33), symbols[i], s.icon, color, DT_CENTER);
            s.text(dc, s.rect(40, 0, w - 5, 33), pages[i], s.body, color);
            if (active)
                s.box(dc, s.rect(16, 34, w - 16, 37), c.accent, 1);
        } else if (id == control(TogglePreload) || id == control(SlideLoop) || id == control(ToggleSubfolders)) {
            bool on = app.selected(Action(id - optionId));
            if (hover || focus)
                s.box(dc, bounds, c.hover, 6, c.panel, focus ? c.accent : UINT_MAX);
            auto hint = id == control(TogglePreload) ? L"保留上一张预览，加快来回切换。" :
                        id == control(SlideLoop) ? L"放到最后一张时，从第一张继续。" :
                        L"翻图、预加载和放映使用相同的目录范围。";
            s.text(dc, s.rect(8, 1, 405, 24), label, s.body, c.text);
            s.text(dc, s.rect(8, 23, 405, 44), hint, s.captionFont, c.secondary);
            UINT track = on ? c.accent : c.secondary;
            s.box(dc, s.rect(416, 13, 452, 33), track, 10, hover || focus ? c.hover : c.panel);
            int x = on ? 435 : 419;
            s.box(dc, s.rect(x, 16, x + 14, 30), on ? c.onAccent : c.panel, 7, track);
        } else if (id >= control(ThemeFirst) && id <= control(ThemeLast)) {
            auto &theme = themes[id - control(ThemeFirst)];
            bool selected = app.selected(Action(id - optionId));
            UINT fill = hover ? c.hover : c.canvas;
            s.box(dc, bounds, fill, 5, c.panel, selected || focus ? c.accent : UINT_MAX);
            s.box(dc, s.rect(9, 6, 21, 18), theme.accent, 6, fill);
            s.text(dc, s.rect(30, 0, 188, 24), label, s.captionFont, c.text);
            if (selected)
                s.text(dc, s.rect(188, 0, 210, 24), L"\uE73E", s.icon, c.accent, DT_CENTER);
        } else if (isGroupButton(id)) {
            if (hover || focus)
                s.box(dc, bounds, c.hover, 4, c.panel, focus ? c.accent : UINT_MAX);
            s.text(dc, bounds, label, s.captionFont, c.accent, DT_CENTER);
        } else if (id == DepthEdit) {
            FillRect(dc, &bounds, s.inset);
            s.text(dc, bounds, label, s.body, enabled ? c.text : c.muted, DT_CENTER);
        } else {
            bool format = id >= formatId && id < formatId + int(formats.size());
            bool selected = format ? formats[id - formatId] :
                            id == IDOK || id == control(SetDefaults) || (id >= optionId && app.selected(Action(id - optionId)));
            UINT fill = !enabled ? (selected ? c.hover : c.canvas) : selected ? c.accent : hover ? c.hover : c.canvas;
            UINT ring = focus ? (selected ? c.text : c.accent) : hover && selected ? c.highlight : UINT_MAX;
            s.box(dc, bounds, fill, 5, c.panel, ring);
            s.text(dc, bounds, label, format ? s.captionFont : s.body,
                   !enabled ? c.muted : selected ? c.onAccent : c.text, DT_CENTER);
        }
        BitBlt(d.hDC, 0, 0, bounds.right, bounds.bottom, dc, 0, 0, SRCCOPY);
    }
    bool translate(MSG &msg) {
        if (!win || (msg.hwnd != win && !IsChild(win, msg.hwnd)))
            return false;
        if (msg.message == WM_KEYDOWN) {
            int id = GetDlgCtrlID(msg.hwnd);
            bool tab = id >= tabId && id < tabId + PageCount;
            bool cycle = msg.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0;
            if (cycle || (tab && (msg.wParam == VK_LEFT || msg.wParam == VK_RIGHT))) {
                bool back = cycle ? GetKeyState(VK_SHIFT) < 0 : msg.wParam == VK_LEFT;
                selectPage((page + (back ? PageCount - 1 : 1)) % PageCount);
                SetFocus(GetDlgItem(win, tabId + page));
                return true;
            }
            if (msg.wParam == VK_RETURN && msg.hwnd != win) {
                if (id == DepthEdit)
                    commitDepth();
                else if (id != WheelSlider && id != IntervalSlider)
                    SendMessage(msg.hwnd, BM_CLICK, 0, 0);
                return true;
            }
        }
        return IsDialogMessageW(win, &msg) != FALSE;
    }
    static INT_PTR CALLBACK proc(HWND dlg, UINT msg, WPARAM wp, LPARAM lp) {
        auto self = reinterpret_cast<SettingsDialog *>(GetWindowLongPtrW(dlg, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<SettingsDialog *>(lp);
            SetWindowLongPtrW(dlg, DWLP_USER, lp);
            self->win = dlg;
            SetDialogDpiChangeBehavior(dlg, DDC_DISABLE_ALL, DDC_DISABLE_ALL);
            SetWindowTextW(dlg, L"MyPic · 设置");
            self->build();
            self->layout(GetDpiForWindow(dlg));
            return TRUE;
        }
        if (!self || !self->ui)
            return FALSE;
        switch (msg) {
        case WM_ERASEBKGND:
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(dlg, &ps);
            UiSurface frame;
            if (frame.create(self->ui->px(width), self->ui->px(height))) {
                self->paint(frame.dc);
                BitBlt(dc, 0, 0, frame.width, frame.height, frame.dc, 0, 0, SRCCOPY);
            }
            EndPaint(dlg, &ps);
            return TRUE;
        }
        case WM_DRAWITEM:
            self->drawButton(*reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
            if (GetDlgCtrlID(reinterpret_cast<HWND>(lp)) == DepthEdit) {
                auto &c = self->ui->c;
                SetTextColor(HDC(wp), nativeColor(msg == WM_CTLCOLOREDIT ? c.text : c.muted));
                SetBkColor(HDC(wp), nativeColor(c.canvas));
                return reinterpret_cast<INT_PTR>(self->ui->inset);
            }
            break;
        case WM_HSCROLL:
            if (lp) {
                self->slide(reinterpret_cast<HWND>(lp), LOWORD(wp) != TB_THUMBTRACK);
                return TRUE;
            }
            break;
        case WM_SETCURSOR: {
            HWND child = reinterpret_cast<HWND>(wp);
            if (child == dlg)
                child = nullptr;
            if (self->hot != child) {
                if (self->hot)
                    InvalidateRect(self->hot, nullptr, FALSE);
                if (child)
                    InvalidateRect(child, nullptr, FALSE);
                self->hot = child;
            }
            break;
        }
        case WM_DPICHANGED:
            self->layout(HIWORD(wp), reinterpret_cast<RECT *>(lp));
            return TRUE;
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == IDOK || id == IDCANCEL) {
                if (id == IDOK && GetFocus() == GetDlgItem(dlg, DepthEdit))
                    self->commitDepth();
                DestroyWindow(dlg);
                return TRUE;
            }
            if (id == DepthEdit && HIWORD(wp) == EN_KILLFOCUS) {
                self->commitDepth();
                return TRUE;
            }
            if (HIWORD(wp) != BN_CLICKED || !lp || GetDlgItem(dlg, id) != reinterpret_cast<HWND>(lp))
                return FALSE;
            if (id >= tabId && id < tabId + PageCount) {
                self->selectPage(id - tabId);
            } else if (id == DepthMinus || id == DepthPlus) {
                self->commitDepth(id == DepthPlus ? 1 : -1);
            } else if (isGroupButton(id)) {
                size_t g = (id - groupId) / 2;
                std::fill(self->formats.begin() + groups[g].first, self->formats.begin() + groupEnd(g),
                          (id - groupId) % 2 == 0);
                self->refresh();
            } else if (id >= formatId && id < formatId + int(self->formats.size())) {
                auto &selected = self->formats[id - formatId];
                selected = !selected;
                self->refresh();
            } else if (id >= optionId) {
                auto action = Action(id - optionId);
                if (action == SetDefaults) {
                    if (self->original != self->formats && configureDefaults(dlg, self->original, self->formats))
                        self->original = registeredFormats(readAssociation);
                } else
                    self->app.action(action);
                self->refresh();
            }
            return TRUE;
        }
        case WM_CLOSE:
            DestroyWindow(dlg);
            return TRUE;
        case WM_NCDESTROY:
            SetWindowLongPtrW(dlg, DWLP_USER, 0);
            self->win = self->hot = nullptr;
            self->buttons.clear();
            self->ui.reset();
            break;
        }
        return FALSE;
    }
};

void App::showSettings() {
    if (!settings)
        settings = std::make_unique<SettingsDialog>(*this);
    settings->show();
}

void App::refreshSettings() {
    if (settings)
        settings->refresh();
}
