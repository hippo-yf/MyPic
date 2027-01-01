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
    // These rows are informational only. They have no controls, IDs, or
    // entries in the Windows file-association selection.
    static constexpr LPCWSTR otherArchives[] = {
        L"ZIP / TAR.ZIP   ·   7Z / TAR.7Z   ·   RAR / TAR.RAR   ·   TAR",
        L"GZ / TGZ / TAR.GZ   ·   XZ / TXZ / TAR.XZ",
        L"BZ2 / TBZ / TBZ2 / TAR.BZ2   ·   ZST / TZST / TAR.ZST"
    };
    static constexpr int archiveTop = 232, archiveLine = 17;
    struct Group {
        LPCWSTR title;
        size_t first;
        int columns;
    };
    static constexpr Group groups[] = {
        {L"常用图片", 0, 8},
        {L"相机 RAW", associationExtensions.size() - std::size(rawExtensions), 6},
        {L"设计与矢量", associationExtensions.size(), 3},
        {L"漫画压缩包", imageExtensions.size(), 3}
    };
    static constexpr int groupTop(size_t g) { return 44 + int(g) * 48; }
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
    AssociationSelection original{}, formats{}, defaults{};
    UiSurface controlBuffer;
    UINT savedWheel{}, savedInterval{};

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
        savedWheel = app.wheelStep;
        savedInterval = app.slides.intervalMs / Slideshow::stepMs;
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
            add(Appearance, control(ThemeFirst) + i, themes[i].name, 18 + col * 228, 64 + counts[col]++ * 24, 216, 22);
        }
        constexpr LPCWSTR info[] = {L"完整", L"精简", L"隐藏"};
        row(Appearance, InfoAll, 140, 235, 322, info);
        constexpr LPCWSTR escape[] = {L"恢复有边框窗口", L"直接关闭窗口"};
        row(Appearance, EscRestoreBorder, 140, 269, 322, escape);

        add(Browsing, control(TogglePreload), L"预加载下一张", 10, 48, 460, 46);
        constexpr LPCWSTR raw[] = {L"预览", L"高清"};
        row(Browsing, RawPreview, 236, 106, 226, raw);
        add(Browsing, control(ToggleSubfolders), L"遍历子文件夹", 10, 161, 460, 46);
        add(Browsing, control(ToggleArchives), L"同时遍历压缩包", 10, 259, 460, 46);
        constexpr LPCWSTR depth[] = {L"指定深度", L"不限深度"};
        row(Browsing, DepthLimited, 18, 222, 226, depth);
        add(Browsing, DepthMinus, L"−", 280, 222, 28, 28);
        auto edit = add(Browsing, DepthEdit, std::to_wstring(app.subfolderDepth), 312, 226, 84, 20,
                        L"EDIT", ES_CENTER | ES_NUMBER | ES_AUTOHSCROLL);
        SendMessage(edit, EM_SETLIMITTEXT, 10, 0);
        add(Browsing, DepthPlus, L"+", 400, 222, 28, 28);

        constexpr LPCWSTR wheel[] = {L"滚轮", L"Ctrl + 滚轮"};
        row(Zoom, ZoomWheel, 18, 81, 444, wheel);
        slider(Zoom, WheelSlider, L"缩放步长", 155, 0, 100, app.wheelStep);
        constexpr LPCWSTR window[] = {L"窗口固定", L"跟随缩放"};
        row(Zoom, ZoomWindowFixed, 18, 251, 444, window);

        row(Playback, SlideEffectFirst, 18, 81, 444, slideEffects);
        slider(Playback, IntervalSlider, L"切换间隔", 155, Slideshow::minMs / Slideshow::stepMs,
               Slideshow::maxMs / Slideshow::stepMs, app.slides.intervalMs / Slideshow::stepMs);
        add(Playback, control(SlideLoop), L"循环放映", 10, 231, 460, 46);

        original = formats = registeredFormats(readAssociation);
        for (size_t g = 0; g < std::size(groups); ++g) {
            int id = groupId + 2 * int(g), top = groupTop(g);
            add(System, id, L"全选", 9, top + 21, 38, 20);
            add(System, id + 1, L"全不选", 51, top + 21, 54, 20);
            int columns = groups[g].columns;
            bool oneRow = groupEnd(g) - groups[g].first <= size_t(columns);
            for (size_t i = groups[g].first; i < groupEnd(g); ++i) {
                int index = int(i - groups[g].first), col = index % columns;
                int left = 346 * col / columns, right = 346 * (col + 1) / columns;
                wstring label(formatExtensions[i] + 1);
                CharUpperBuffW(label.data(), DWORD(label.size()));
                add(System, formatId + int(i), label, 122 + left, top + (oneRow ? 9 : index / columns * 23),
                    right - left - 3, oneRow ? 25 : 21);
            }
        }
        add(System, control(SetDefaults), L"应用", 311, 312, 72, 28);
        add(-1, IDOK, L"完成", 390, 312, 72, 28);
    }
    bool canApplyFormats() const {
        return original != formats || std::find(formats.begin(), formats.end(), true) != formats.end();
    }
    size_t selectedInGroup(size_t g) const {
        return std::count(formats.begin() + groups[g].first, formats.begin() + groupEnd(g), true);
    }
    void setFormats(size_t first, size_t end, bool selected) {
        bool changed = false;
        for (size_t i = first; i < end; ++i) {
            if (formats[i] == selected)
                continue;
            formats[i] = selected;
            InvalidateRect(GetDlgItem(win, formatId + int(i)), nullptr, FALSE);
            changed = true;
        }
        if (!changed)
            return;
        EnableWindow(GetDlgItem(win, control(SetDefaults)), canApplyFormats());
        InvalidateRect(win, nullptr, FALSE);
    }
    wstring formatHint() const {
        if (formats != original)
            return L"点击「应用」保存所选格式和右键菜单。";
        unsigned pending = 0;
        for (size_t i = 0; i < formats.size(); ++i)
            if (formats[i] && !defaults[i])
                ++pending;
        if (pending)
            return std::to_wstring(pending) + L" 项待确认。右键文件 → 打开方式 → 选择其他应用 → MyPic → 始终";
        if (defaults != formats)
            return L"未选格式仍有圆点时，可右键文件 → 打开方式 → 选择其他应用 → 始终";
        if (canApplyFormats())
            return L"双击所选格式的文件或右键选「打开」，都会使用 MyPic。";
        return L"勾选格式后点击「应用」，即可右键选「用 MyPic 打开」。";
    }
    void enableControls() const {
        for (auto a : {DepthLimited, DepthAll, ToggleArchives})
            EnableWindow(GetDlgItem(win, control(a)), app.includeSubfolders);
        bool limited = app.includeSubfolders && !app.allDepths;
        EnableWindow(GetDlgItem(win, DepthEdit), limited);
        EnableWindow(GetDlgItem(win, DepthMinus), limited && app.subfolderDepth > 1);
        EnableWindow(GetDlgItem(win, DepthPlus), limited && app.subfolderDepth < INT_MAX);
        EnableWindow(GetDlgItem(win, control(SetDefaults)), canApplyFormats());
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
        bool wheel = GetDlgCtrlID(bar) == WheelSlider;
        auto &saved = wheel ? savedWheel : savedInterval;
        bool changed = pos != (wheel ? app.wheelStep : app.slides.intervalMs / Slideshow::stepMs);
        // THUMBPOSITION and ENDTRACK normally report the same final value.
        bool commit = save && saved != pos;
        if (!changed && !commit)
            return;
        if (wheel)
            app.setWheelStep(pos, commit);
        else
            app.setSlideInterval(pos * Slideshow::stepMs, commit);
        if (commit)
            saved = pos;
        if (changed) {
            auto label = ui->rect(300, 124, 465, 155);
            InvalidateRect(win, &label, FALSE);
        }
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
        showPage(page);
    }
    void selectPage(int index) {
        if (index == page)
            return;
        // Commit an active edit before its page disappears on Ctrl+Tab.
        SetFocus(GetDlgItem(win, tabId + index));
        showPage(index);
    }
    void showPage(int index) {
        if (index == System)
            defaults = defaultFormats(viewerExecutable());
        enableControls();
        page = index;
        // During WM_INITDIALOG the parent is still hidden. Inspect each
        // child's own visibility bit so the tabs and footer stay in place.
        auto change = [&](const Button &b) -> UINT {
            bool show = b.page < 0 || b.page == page;
            if (show == bool(GetWindowLongPtrW(b.window, GWL_STYLE) & WS_VISIBLE))
                return 0;
            return SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW |
                   (show ? SWP_SHOWWINDOW : SWP_HIDEWINDOW);
        };
        HDWP batch = BeginDeferWindowPos(int(buttons.size()));
        for (const auto &b : buttons) {
            if (!batch)
                break;
            if (UINT flags = change(b))
                batch = DeferWindowPos(batch, b.window, nullptr, 0, 0, 0, 0, flags);
        }
        if (!batch || !EndDeferWindowPos(batch)) {
            for (const auto &b : buttons)
                if (UINT flags = change(b))
                    SetWindowPos(b.window, nullptr, 0, 0, 0, 0, flags);
        }
        if (hot && !IsWindowVisible(hot))
            hot = nullptr;
        if (IsWindowVisible(win) && !presentPage())
            RedrawWindow(win, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
    bool presentPage() {
        // Keep the previous page intact until the background and all the new
        // controls are ready. Native controls still handle input and focus.
        RECT client{};
        GetClientRect(win, &client);
        UiSurface frame;
        if (!frame.create(client.right, client.bottom))
            return false;
        paint(frame.dc);
        for (const auto &b : buttons) {
            if (b.page >= 0 && b.page != page)
                continue;
            const auto &r = b.bounds;
            int saved = SaveDC(frame.dc);
            if (!saved)
                return false;
            SetViewportOrgEx(frame.dc, ui->px(r.left), ui->px(r.top), nullptr);
            RECT bounds{};
            GetClientRect(b.window, &bounds);
            IntersectClipRect(frame.dc, 0, 0, bounds.right, bounds.bottom);
            SendMessage(b.window, WM_PRINTCLIENT, WPARAM(frame.dc), PRF_CLIENT | PRF_ERASEBKGND);
            RestoreDC(frame.dc, saved);
        }
        // Bypass WS_CLIPCHILDREN only for this complete client-area blit.
        HDC dc = GetDCEx(win, nullptr, DCX_CACHE | DCX_CLIPSIBLINGS);
        if (!dc)
            return false;
        bool ok = BitBlt(dc, 0, 0, frame.width, frame.height, frame.dc, 0, 0, SRCCOPY);
        ReleaseDC(win, dc);
        if (ok)
            RedrawWindow(win, nullptr, nullptr, RDW_VALIDATE | RDW_NOERASE | RDW_ALLCHILDREN);
        return ok;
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
                s.text(dc, s.rect(x, 42, x + 216, 63), i ? L"浅色主题" : L"深色主题", s.captionFont, c.secondary);
            }
            heading(237, L"信息栏");
            heading(271, L"无边框时按 Esc");
            break;
        case Browsing:
            heading(108, L"RAW 加载方式");
            s.box(dc, s.rect(18, 149, 462, 150), c.hover);
            s.box(dc, s.rect(312, 222, 396, 250), c.canvas, 5);
            s.text(dc, s.rect(437, 222, 462, 250), L"层", s.body, c.secondary);
            break;
        case Zoom:
        case Playback: {
            bool zoom = page == Zoom;
            auto ms = app.slides.intervalMs;
            heading(51, zoom ? L"缩放操作" : L"过渡动画",
                    !zoom ? L"" : app.zoomWithCtrl ? L"滚轮切换图片" : L"Ctrl + 滚轮切换图片");
            heading(128, zoom ? L"缩放步长" : L"切换间隔",
                    zoom ? std::to_wstring(app.wheelStep) + L"%" :
                           std::to_wstring(ms / 1000) + L"." + std::to_wstring(ms % 1000 / 100) + L" 秒", true);
            s.text(dc, s.rect(18, 184, 114, 206), zoom ? L"0%" : L"1 秒", s.captionFont, c.secondary);
            s.text(dc, s.rect(359, 184, 462, 206), zoom ? L"100%" : L"60 秒", s.captionFont, c.secondary, DT_RIGHT);
            s.text(dc, s.rect(85, 184, 395, 206), zoom ? L"0% 关闭滚轮缩放，加减键和按钮仍用 25%" : L"图片加载完成后开始计时",
                   s.captionFont, c.secondary, DT_CENTER);
            if (zoom)
                heading(221, L"缩放时的窗口", L"最大化和全屏时保持窗口大小");
            break;
        }
        case System:
            for (size_t g = 0; g < std::size(groups); ++g) {
                auto &group = groups[g];
                int top = groupTop(g);
                auto label = wstring(group.title) + L"  " + std::to_wstring(selectedInGroup(g)) +
                             L"/" + std::to_wstring(groupEnd(g) - group.first);
                s.text(dc, s.rect(16, top, 121, top + 20), label, s.captionFont, c.text);
            }
            s.box(dc, s.rect(16, archiveTop - 2, 465, archiveTop - 1), c.hover);
            s.text(dc, s.rect(16, 235, 121, 255), L"其他压缩包", s.captionFont, c.text);
            s.text(dc, s.rect(16, 256, 121, 276), L"支持浏览，不关联", s.captionFont, c.secondary);
            for (int i = 0; i < int(std::size(otherArchives)); ++i) {
                int y = archiveTop + i * archiveLine;
                s.text(dc, s.rect(122, y, 465, y + archiveLine), otherArchives[i], s.captionFont, c.secondary);
            }
            s.text(dc, s.rect(16, 283, 465, 303), formatHint(), s.captionFont, c.secondary);
            s.text(dc, s.rect(16, 306, 307, 325),
                   L"已选 " + std::to_wstring(std::count(formats.begin(), formats.end(), true)) +
                   L" 种格式  ·  ● 已默认用 MyPic 打开", s.captionFont, c.secondary);
            s.text(dc, s.rect(16, 325, 307, 344), L"其他压缩包可按 Ctrl+O 打开，也可拖入窗口。",
                   s.captionFont, c.secondary);
            return;
        }
        s.text(dc, s.rect(18, 312, 307, 340), L"更改立即生效并自动保存", s.captionFont, c.secondary);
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
    HDC controlDC(RECT bounds) {
        auto &b = controlBuffer;
        if (bounds.right > b.width || bounds.bottom > b.height)
            b.create(std::max(b.width, int(bounds.right)), std::max(b.height, int(bounds.bottom)));
        return b.dc;
    }
    void drawBar(HWND bar, HDC target) {
        auto &s = *ui;
        auto &c = s.c;
        RECT bounds{}, thumb{};
        GetClientRect(bar, &bounds);
        SendMessage(bar, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&thumb));
        auto dc = controlDC(bounds);
        if (!dc)
            return;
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
    void drawButton(const DRAWITEMSTRUCT &d) {
        auto &s = *ui;
        const auto &c = s.c;
        const int id = int(d.CtlID);
        if (id == WheelSlider || id == IntervalSlider)
            return drawBar(d.hwndItem, d.hDC);
        const bool enabled = IsWindowEnabled(d.hwndItem);
        const bool hover = enabled && (hot == d.hwndItem || (d.itemState & ODS_SELECTED));
        const bool focus = (d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT);
        RECT bounds = d.rcItem;
        auto dc = controlDC(bounds);
        if (!dc)
            return;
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
        } else if (id == control(TogglePreload) || id == control(SlideLoop) ||
                   id == control(ToggleSubfolders) || id == control(ToggleArchives)) {
            bool on = app.selected(Action(id - optionId));
            if (hover || focus)
                s.box(dc, bounds, c.hover, 6, c.panel, focus ? c.accent : UINT_MAX);
            auto hint = id == control(TogglePreload) ? L"保留上一张预览，加快来回切换。" :
                        id == control(SlideLoop) ? L"放到最后一张时，从第一张继续。" :
                        id == control(ToggleArchives) ? L"压缩包算一层，包内每级子目录再算一层。" :
                        L"深度 1 包含当前目录及其直接子目录。";
            s.text(dc, s.rect(8, 1, 405, 24), label, s.body, c.text);
            s.text(dc, s.rect(8, 23, 405, 44), hint, s.captionFont, c.secondary);
            UINT track = on && IsWindowEnabled(d.hwndItem) ? c.accent : c.secondary;
            s.box(dc, s.rect(416, 13, 452, 33), track, 10, hover || focus ? c.hover : c.panel);
            int x = on ? 435 : 419;
            s.box(dc, s.rect(x, 16, x + 14, 30), on ? c.onAccent : c.panel, 7, track);
        } else if (id >= control(ThemeFirst) && id <= control(ThemeLast)) {
            auto &theme = themes[id - control(ThemeFirst)];
            bool selected = app.selected(Action(id - optionId));
            UINT fill = hover ? c.hover : c.canvas;
            s.box(dc, bounds, fill, 5, c.panel, selected || focus ? c.accent : UINT_MAX);
            s.box(dc, s.rect(9, 5, 21, 17), theme.accent, 6, fill);
            s.text(dc, s.rect(30, 0, 188, 22), label, s.captionFont, c.text);
            if (selected)
                s.text(dc, s.rect(188, 0, 210, 22), L"\uE73E", s.icon, c.accent, DT_CENTER);
        } else if (isGroupButton(id)) {
            if (hover || focus)
                s.box(dc, bounds, c.hover, 4, c.panel, focus ? c.accent : UINT_MAX);
            s.text(dc, bounds, label, s.captionFont, c.accent, DT_CENTER);
        } else if (id == DepthEdit) {
            FillRect(dc, &bounds, s.inset);
            s.text(dc, bounds, label, s.body, enabled ? c.text : c.muted, DT_CENTER);
        } else {
            int index = id - formatId;
            bool format = index >= 0 && index < int(formats.size());
            bool selected = format ? formats[index] :
                            id == IDOK || id == control(SetDefaults) || (id >= optionId && app.selected(Action(id - optionId)));
            UINT fill = !enabled ? (selected ? c.hover : c.canvas) : selected ? c.accent : hover ? c.hover : c.canvas;
            UINT ring = focus ? (selected ? c.text : c.accent) : hover && selected ? c.highlight : UINT_MAX;
            s.box(dc, bounds, fill, 5, c.panel, ring);
            s.text(dc, bounds, label, format ? s.captionFont : s.body,
                   !enabled ? c.muted : selected ? c.onAccent : c.text, DT_CENTER);
            if (format && defaults[index]) {
                int right = bounds.right - s.px(2);
                s.box(dc, {right - s.px(4), s.px(2), right, s.px(6)}, selected ? c.onAccent : c.accent, 2, fill);
            }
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
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE && self->page == System) {
                // Explorer's "Open with" can change the effective handler.
                // Preserve uncommitted selections when the user returns.
                self->defaults = defaultFormats(viewerExecutable());
                self->refresh();
            }
            break;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(dlg, &ps);
            UiSurface frame;
            auto r = ps.rcPaint;
            if (!IsRectEmpty(&r) && frame.create(r.right - r.left, r.bottom - r.top)) {
                SetViewportOrgEx(frame.dc, -r.left, -r.top, nullptr);
                self->paint(frame.dc);
                SetViewportOrgEx(frame.dc, 0, 0, nullptr);
                BitBlt(dc, r.left, r.top, frame.width, frame.height, frame.dc, 0, 0, SRCCOPY);
            }
            EndPaint(dlg, &ps);
            return TRUE;
        }
        case WM_DRAWITEM:
            self->drawButton(*reinterpret_cast<DRAWITEMSTRUCT *>(lp));
            return TRUE;
        case WM_CTLCOLORBTN:
            // Every owner-drawn button already paints its whole background.
            return reinterpret_cast<INT_PTR>(GetStockObject(NULL_BRUSH));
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
                self->setFormats(groups[g].first, groupEnd(g), (id - groupId) % 2 == 0);
            } else if (id >= formatId && id < formatId + int(formatExtensions.size())) {
                size_t i = id - formatId;
                self->setFormats(i, i + 1, !self->formats[i]);
            } else if (id >= optionId) {
                auto action = Action(id - optionId);
                if (action == SetDefaults) {
                    if (self->canApplyFormats()) {
                        configureDefaults(dlg, self->original, self->formats, self->defaults);
                        self->original = registeredFormats(readAssociation);
                    }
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
            self->controlBuffer.clear();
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
