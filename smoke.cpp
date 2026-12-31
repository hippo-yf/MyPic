#define MYPIC_TEST
#include "main.cpp"
#include <fstream>
#include <iostream>
#include <map>
#include <psapi.h>
static bool associationsTest() {
    std::map<wstring, wstring> values;
    auto write = [&](const wstring &key, LPCWSTR name, const wstring &value) {
        values[key + L"|" + name] = value;
        return ERROR_SUCCESS;
    };
    for (wstring path : {L"C:\\old\\MyPic.exe", L"D:\\图片 目录\\MyPic.exe"}) {
        if (registerViewer(path, write) || values.size() != 7 + 2 * std::size(associationExtensions))
            return false;
        if (values[L"Software\\Classes\\MyPic.Image\\shell\\open\\command|"] != L"\"" + path + L"\" \"%1\"" ||
            values[L"Software\\RegisteredApplications|MyPic"] != L"Software\\MyPic\\Capabilities")
            return false;
        for (wstring ext : associationExtensions)
            if (values[L"Software\\MyPic\\Capabilities\\FileAssociations|" + ext] != L"MyPic.Image" ||
                !values.contains(L"Software\\Classes\\" + ext + L"\\OpenWithProgids|MyPic.Image"))
                return false;
    }
    auto read = [&](const wstring &key, wstring &value) {
        auto it = values.find(key + L"|");
        if (it == values.end())
            return ERROR_FILE_NOT_FOUND;
        value = it->second;
        return ERROR_SUCCESS;
    };
    const wstring classes = L"Software\\Classes\\",
                  backup = L"Software\\MyPic\\Capabilities\\PreviousAssociations|";
    values[classes + L".jpg|"] = L"jpg";
    values[classes + L".gif|"] = L"";
    values[classes + L".psd|"] = L"Photoshop.Image";
    values[classes + L".ai|"] = L"Illustrator.Artwork";
    values[classes + L".svg|"] = L"Existing.Svg";
    wstring failed;
    for (int round = 0; round < 2; ++round) {
        if (resetBaseAssociations(read, write, failed) || !failed.empty())
            return false;
        if (values[classes + L".psd|"] != L"Photoshop.Image" || values[classes + L".ai|"] != L"Illustrator.Artwork" ||
            values[classes + L".svg|"] != L"Existing.Svg")
            return false;
        for (wstring ext : {L".psd", L".ai", L".svg"})
            if (!supported(L"sample" + ext) || values.contains(backup + ext) ||
                values.contains(L"Software\\MyPic\\Capabilities\\FileAssociations|" + ext) ||
                values.contains(classes + ext + L"\\OpenWithProgids|MyPic.Image"))
                return false;
        for (wstring ext : associationExtensions)
            if (values[classes + ext + L"|"] != L"MyPic.Image" ||
                values[backup + ext] != (ext == L".jpg"   ? L"=jpg"
                                         : ext == L".gif" ? L"="
                                                          : L"-"))
                return false;
    }
    values[classes + L".jpg|"] = L"other";
    values[classes + L".png|"] = L"png";
    auto denied = [&](const wstring &key, LPCWSTR name, const wstring &value) {
        return wstring(name) == L".jpg" ? ERROR_ACCESS_DENIED : write(key, name, value);
    };
    if (resetBaseAssociations(read, denied, failed) != ERROR_ACCESS_DENIED || failed != L" .jpg" ||
        values[classes + L".jpg|"] != L"other" || values[classes + L".png|"] != L"MyPic.Image" ||
        values[backup + L".png"] != L"=png")
        return false;
    auto namedRead = [&](const wstring &key, LPCWSTR name, wstring &value) {
        auto it = values.find(key + L"|" + name);
        if (it == values.end())
            return ERROR_FILE_NOT_FOUND;
        value = it->second;
        return ERROR_SUCCESS;
    };
    auto erase = [&](const wstring &key, LPCWSTR name) {
        return values.erase(key + L"|" + name) ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
    };
    auto previous = registeredFormats(namedRead);
    AssociationSelection selected{};
    for (size_t i = 0; i < formatExtensions.size(); ++i) {
        wstring ext = formatExtensions[i];
        selected[i] = ext == L".png" || ext == L".nef" || ext == L".svg" || ext == L".cbz";
    }
    failed.clear();
    if (applyFormats(L"test", previous, selected, namedRead, write, erase, failed) ||
        !failed.empty() || registeredFormats(namedRead) != selected || values[classes + L".jpg|"] != L"other" ||
        values[classes + L".gif|"] != L"" || !values.contains(classes + L".gif|") ||
        values.contains(classes + L".tiff|") || values.contains(backup + L".jpg") ||
        values[classes + L".svg|"] != L"MyPic.Image" || values[classes + L".cbz|"] != L"MyPic.Image" ||
        values[classes + L".psd|"] != L"Photoshop.Image" || values[classes + L".ai|"] != L"Illustrator.Artwork")
        return false;
    if (applyFormats(L"test", selected, {}, namedRead, write, erase, failed) ||
        registeredFormats(namedRead) != AssociationSelection{} || values[classes + L".svg|"] != L"Existing.Svg" ||
        values[classes + L".png|"] != L"png" || values.contains(classes + L".cbz|") ||
        values.contains(classes + L".nef\\OpenWithProgids|MyPic.Image"))
        return false;
    selected.fill(false);
    selected[0] = true;
    if (applyFormats(L"test", {}, selected, namedRead, denied, erase, failed) != ERROR_ACCESS_DENIED ||
        values[classes + L".jpg|"] != L"other")
        return false;
    failed.clear();
    if (applyFormats(L"test", {}, selected, namedRead, write, erase, failed) || !failed.empty() ||
        values[backup + L".jpg"] != L"=other")
        return false;
    values[backup + L".jpg"] = L"bad";
    if (applyFormats(L"test", selected, {}, namedRead, write, erase, failed) != ERROR_INVALID_DATA ||
        values[classes + L".jpg|"] != L"MyPic.Image" || registeredFormats(namedRead) != selected)
        return false;
    return registerViewer(L"test", [](auto &&...) { return ERROR_ACCESS_DENIED; }) == ERROR_ACCESS_DENIED;
}
static bool edgeTest(App &app, RECT r) {
    auto screen = GetDC(app.win);
    auto dc = CreateCompatibleDC(screen);
    auto bitmap = CreateCompatibleBitmap(screen, r.right, r.bottom);
    ReleaseDC(app.win, screen);
    auto old = SelectObject(dc, bitmap);
    auto saved = app.colors;
    bool ok = true;
    auto verse = welcomeVerse();
    auto font = CreateFontW(-24, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"KaiTi");
    auto oldFont = SelectObject(dc, font);
    for (auto line : welcomeVerses) {
        SIZE extent{};
        ok &= GetTextExtentPoint32W(dc, line, lstrlenW(line), &extent) && extent.cx > 0 && extent.cx <= 400 &&
              extent.cy <= 35;
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    for (auto theme : themes) {
        app.colors = theme;
        PatBlt(dc, 0, 0, r.right, r.bottom, WHITENESS);
        app.welcome(dc);
        ok &= welcomeVerse() == verse;
        auto bg = nativeColor(app.colors.canvas);
        for (int x = 0; x < r.right; ++x)
            ok &= GetPixel(dc, x, r.bottom - 1) == bg;
        for (int y = 0; y < r.bottom; ++y)
            ok &= GetPixel(dc, r.right - 1, y) == bg;
    }
    app.colors = saved;
    auto savedDpi = app.dpi;
    for (float d : {1.f, 1.25f, 1.5f, 2.f}) {
        app.dpi = d;
        app.welcome(dc);
        ok &= app.welcomeMark.bitmap && app.welcomeMark.width == int(144 * d);
        auto cached = app.welcomeMark.bitmap;
        for (int i = 0; i < 2; ++i) {
            auto b = app.welcomeButton(i);
            auto fill = nativeColor(app.colors.panel);
            auto bg = nativeColor(app.colors.canvas);
            int mixed = 0;
            for (int y = 0; y < int(13 * d); ++y)
                for (int x = 0; x < int(13 * d); ++x) {
                    auto c = GetPixel(dc, b.left + x, b.top + y);
                    if (c != bg && c != fill)
                        ++mixed;
                }
            ok &= mixed >= 8 && app.hit(float(b.left + 20), float(b.top + 20)) == i;
            int state = SaveDC(dc);
            IntersectClipRect(dc, b.left, b.top, b.right, b.bottom);
            app.hover = i;
            app.welcome(dc);
            ok &= app.welcomeMark.bitmap == cached &&
                  GetPixel(dc, (b.left + b.right) / 2, b.top + 4) == nativeColor(app.colors.hover);
            app.hover = -1;
            app.welcome(dc);
            ok &= GetPixel(dc, (b.left + b.right) / 2, b.top + 4) == fill;
            RestoreDC(dc, state);
        }
    }
    app.dpi = savedDpi;
    app.welcome(dc);
    if (ok)
        std::cout << "Welcome mark, antialiased corners and button hover at 100-200% PASS" << std::endl;
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return ok;
}
static bool popupEdges(HWND owner) {
    for (UINT dpi : {96, 120, 144, 168, 192}) {
        auto fail = [dpi](int line) {
            std::cerr << "Popup edge failure at " << dpi << " DPI, line " << line << std::endl;
            return false;
        };
        ActionsMenu m(themes[0], dpi);
        UiSurface target;
        int w = m.px(236), h = m.px(29);
        if (!target.create(w, m.px(40)))
            return fail(__LINE__);
        auto pixel = [&](int x, int y) { return target.pixels[y * w + x] & 0xffffffu; };
        for (bool hot : {false, true}) {
            ActionsMenu::Row row{&m, L"Theme", L"", L"", m.c.accent, false, false};
            m.draw(target.dc, {0, 0, w, h}, row, hot);
            GdiFlush();
            int cx = (m.px(6) + m.px(36)) / 2, radius = m.px(7);
            UINT bg = hot ? m.c.hover : m.c.panel;
            int blended = 0;
            for (int y = -radius; y < radius; ++y)
                for (int x = -radius; x < radius; ++x) {
                    UINT p = pixel(cx + x, h / 2 + y);
                    if (p != pixel(cx - y - 1, h / 2 + x))
                        return fail(__LINE__);
                    blended += p != bg && p != row.swatch;
                }
            if (!blended || pixel(cx, h / 2) != row.swatch || pixel(cx - radius, h / 2 - radius) != bg)
                return fail(__LINE__);
            row.submenu = true;
            row.swatch = 0;
            m.draw(target.dc, {0, 0, w, h}, row, hot);
            GdiFlush();
            int height = 0;
            for (int y = m.px(1); y < h - m.px(1); ++y)
                height += pixel(w - m.px(17), y) != bg;
            if (height != 2 * m.px(6))
                return fail(__LINE__);
        }
        RecycleDialog dialog(owner, m.c, L"test.png");
        dialog.dpi = dpi;
        for (int id : {IDCANCEL, IDOK}) {
            for (bool focused : {false, true}) {
                DRAWITEMSTRUCT d{};
                d.hDC = target.dc;
                d.hwndItem = owner;
                d.CtlID = id;
                d.itemState = focused ? ODS_FOCUS : 0;
                d.rcItem = {0, 0, m.px(id == IDCANCEL ? 98 : 126), m.px(38)};
                dialog.drawButton(d);
                GdiFlush();
                int pad = m.px(2);
                for (int x : {pad, int(d.rcItem.right) - 1 - pad})
                    for (int y : {pad, int(d.rcItem.bottom) - 1 - pad})
                        if (pixel(x, y) != m.c.panel)
                            return fail(__LINE__);
                if (focused && pixel(m.px(14), pad - 1) != (id == IDCANCEL ? m.c.accent : 0xff95a0))
                    return fail(__LINE__);
                UINT face = pixel(m.px(14), 0);
                bool blended = false;
                for (int x = 0; x < m.px(14); ++x) {
                    UINT p = pixel(x, 0);
                    if (p != pixel(d.rcItem.right - 1 - x, 0))
                        return fail(__LINE__);
                    blended |= p != m.c.panel && p != face;
                }
                if (!blended)
                    return fail(__LINE__);
            }
        }
    }
    std::cout << "Submenu arrows, circular swatches and button edges at 100-200% PASS\n";
    return true;
}
static bool menuTest(const App &app, ActionsMenu &menu, HDC dc = nullptr) {
    std::array<bool, ThemeLast + 1> seen{};
    auto walk = [&](auto &self, HMENU parent) -> bool {
        int count = GetMenuItemCount(parent), y = 0;
        bool separator = true;
        for (int i = 0; i < count; ++i) {
            MENUITEMINFO mi{sizeof(mi)};
            mi.fMask = MIIM_DATA | MIIM_SUBMENU | MIIM_FTYPE | MIIM_ID | MIIM_STATE;
            if (!GetMenuItemInfo(parent, i, TRUE, &mi) || !mi.dwItemData || !(mi.fType & MFT_OWNERDRAW))
                return false;
            auto &row = *reinterpret_cast<ActionsMenu::Row *>(mi.dwItemData);
            if (row.submenu != bool(mi.hSubMenu) || row.selected != bool(mi.fState & MFS_CHECKED))
                return false;
            if (row.name.empty() && separator)
                return false;
            separator = row.name.empty();
            MEASUREITEMSTRUCT measure{};
            measure.itemData = mi.dwItemData;
            ActionsMenu::measure(measure);
            if (measure.itemWidth != UINT(menu.px(236)) || measure.itemHeight != UINT(menu.px(separator ? 7 : 29)))
                return false;
            if (dc) {
                menu.draw(dc, {0, y, LONG(measure.itemWidth), y + LONG(measure.itemHeight)}, row, i == 1);
                y += measure.itemHeight;
            }
            if (mi.hSubMenu) {
                if (!self(self, mi.hSubMenu))
                    return false;
            } else if (!separator) {
                UINT id = mi.wID;
                if (!id || id >= seen.size() || seen[id])
                    return false;
                seen[id] = true;
                bool preference = (id >= SetDefaults && id <= RawHighQuality) || (id >= InfoAll && id <= DepthAll) ||
                                  (id >= SlideLoop && id <= SlideEffectLast) || id >= ThemeFirst;
                if (preference || (id == OpenSettings && parent != menu.root))
                    return false;
            }
        }
        return !separator;
    };
    if (!walk(walk, menu.root) || !seen[OpenSettings])
        return false;
    bool browsing = !app.files.empty();
    return seen[Open] && seen[OpenFolder] && seen[Full] && seen[PinWindow] && seen[About] &&
           seen[BorderFollow] == !app.full && seen[Refresh] == browsing && seen[Next] == browsing &&
           seen[Fit] == browsing && seen[Right] == browsing && seen[Copy] == browsing &&
           seen[SlideBeginning] == browsing && seen[SlideCurrent] == (browsing && !app.slides.active) &&
           seen[SlidePause] == app.slides.active && seen[SlideStop] == app.slides.active &&
           seen[Pause] == (browsing && app.pic && app.pic->frames.size() > 1);
}
static bool settingsTest(App &app) {
    using D = SettingsDialog;
    auto fail = [](int line) {
        std::cout << "Settings check failed at line " << line << std::endl;
        return false;
    };
    auto ini = app.preferences.parent_path() / (L"settings-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
    app.preferences = ini;
    app.readControls();
    if (!app.zoomWithCtrl || app.windowFollowsZoom || app.wheelStep != 25 || app.scanDepth() || app.subfolderDepth != 1)
        return fail(__LINE__);
    WritePrivateProfileStringW(L"Slideshow", L"Seconds", L"15", ini.c_str());
    app.slides.read(ini);
    if (app.slides.intervalMs != 15000)
        return fail(__LINE__);
    app.preload = true;
    app.slides.loop = false;
    app.action(OpenSettings);
    if (!app.settings || !app.settings->win)
        return fail(__LINE__);
    auto &panel = *app.settings;
    auto dlg = panel.win;
    app.action(OpenSettings);
    if (panel.win != dlg || !IsWindowVisible(dlg) || !IsWindowEnabled(app.win) || GetWindow(dlg, GW_OWNER) != app.win)
        return fail(__LINE__);
    for (auto [first, last] : {std::pair{SetDefaults, RawHighQuality}, {InfoAll, DepthAll},
                              {SlideLoop, SlideEffectLast}, {ThemeFirst, ThemeLast}})
        for (int i = first; i <= last; ++i)
            if (!GetDlgItem(dlg, D::control(Action(i))))
                return fail(__LINE__);
    RECT original{};
    GetWindowRect(dlg, &original);
    for (UINT dpi : {96u, 120u, 144u, 192u, GetDpiForWindow(dlg)}) {
        SendMessage(dlg, WM_DPICHANGED, MAKELONG(dpi, dpi), reinterpret_cast<LPARAM>(&original));
        RECT client{};
        GetClientRect(dlg, &client);
        for (const auto &b : panel.buttons) {
            RECT r{};
            GetWindowRect(b.window, &r);
            MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT *>(&r), 2);
            if (IsRectEmpty(&r) || r.left < 0 || r.top < 0 || r.right > client.right || r.bottom > client.bottom) {
                std::cerr << "scale " << dpi << " control " << GetDlgCtrlID(b.window) << " at " << r.left
                          << "," << r.top << "-" << r.right << "," << r.bottom << " inside "
                          << client.right << "x" << client.bottom << " actual DPI " << GetDpiForWindow(dlg) << "\n";
                return fail(__LINE__);
            }
        }
    }
    auto click = [&](int id) {
        auto child = GetDlgItem(panel.win, id);
        if (!child || !IsWindowVisible(child))
            return false;
        SendMessage(child, BM_CLICK, 0, 0);
        return true;
    };
    auto choose = [&](Action action) { return click(D::control(action)) && app.selected(action); };
    for (int i = 0; i < D::PageCount; ++i) {
        if (!click(D::tabId + i) || panel.page != i)
            return fail(__LINE__);
        for (auto &b : panel.buttons)
            if (bool(IsWindowVisible(b.window)) != (b.page < 0 || b.page == i))
                return fail(__LINE__);
        RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }
    // Do not invoke the Windows file association command in a UI test.
    auto apply = GetDlgItem(dlg, D::control(SetDefaults));
    if (!IsWindowVisible(apply) || IsWindowEnabled(apply))
        return fail(__LINE__);
    for (int i = 0; i < int(formatExtensions.size()); ++i) {
        auto expected = panel.original;
        expected[i] = !expected[i];
        if (!click(D::formatId + i) || panel.formats != expected || !IsWindowEnabled(apply) ||
            !click(D::formatId + i) || panel.formats != panel.original || IsWindowEnabled(apply))
            return fail(__LINE__);
    }
    for (size_t g = 0; g < std::size(D::groups); ++g) {
        int select = D::groupId + 2 * int(g);
        auto expected = panel.original;
        for (bool all : {true, false}) {
            std::fill(expected.begin() + D::groups[g].first, expected.begin() + D::groupEnd(g), all);
            if (!click(select + !all) || panel.formats != expected ||
                bool(IsWindowEnabled(apply)) != (expected != panel.original))
                return fail(__LINE__);
        }
        for (size_t i = D::groups[g].first; i < D::groupEnd(g); ++i)
            if (panel.original[i] && !click(D::formatId + int(i)))
                return fail(__LINE__);
        if (panel.formats != panel.original || IsWindowEnabled(apply))
            return fail(__LINE__);
    }
    if (!click(D::tabId))
        return fail(__LINE__);
    for (int i = ThemeFirst; i <= ThemeLast; ++i) {
        if (!choose(Action(i)) || panel.ui->c.panel != themes[i - ThemeFirst].panel)
            return fail(__LINE__);
        UpdateWindow(dlg);
    }
    if (!choose(InfoBasic) || !choose(InfoOff) || !choose(InfoAll))
        return fail(__LINE__);
    auto key = [&](UINT vk) {
        MSG msg{GetDlgItem(panel.win, D::tabId + panel.page), WM_KEYDOWN, vk};
        return panel.translate(msg);
    };
    if (!key(VK_RIGHT) || panel.page != D::Browsing || !choose(RawHighQuality) ||
        !click(D::control(TogglePreload)) || app.preload)
        return fail(__LINE__);
    auto edit = GetDlgItem(dlg, D::DepthEdit);
    if (IsWindowEnabled(edit) || !choose(ToggleSubfolders) || app.scanDepth() != 1 || !IsWindowEnabled(edit) ||
        !click(D::DepthPlus) || app.scanDepth() != 2 || !click(D::DepthMinus) || app.scanDepth() != 1)
        return fail(__LINE__);
    MSG enter{edit, WM_KEYDOWN, VK_RETURN};
    SetWindowText(edit, L"143");
    if (!panel.translate(enter) || app.scanDepth() != 143)
        return fail(__LINE__);
    SetWindowText(edit, L"0");
    if (!panel.translate(enter) || app.scanDepth() != 143 || !choose(DepthAll) || app.scanDepth() != UINT_MAX ||
        IsWindowEnabled(edit) || !choose(DepthLimited) || app.scanDepth() != 143)
        return fail(__LINE__);
    if (!key(VK_RIGHT) || panel.page != D::Zoom || !choose(ZoomWheel) || !choose(ZoomWindowFollow))
        return fail(__LINE__);
    auto setBar = [&](int id, UINT pos) {
        auto bar = GetDlgItem(dlg, id);
        SendMessage(bar, TBM_SETPOS, TRUE, pos);
        SendMessage(dlg, WM_HSCROLL, TB_THUMBTRACK, LPARAM(bar));
        SendMessage(dlg, WM_HSCROLL, TB_ENDTRACK, LPARAM(bar));
    };
    auto dragBar = [&](int id) {
        auto bar = GetDlgItem(dlg, id);
        RECT area{}, thumb{};
        GetClientRect(bar, &area);
        RedrawWindow(bar, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
        SendMessage(bar, TBM_GETTHUMBRECT, 0, LPARAM(&thumb));
        SendMessage(bar, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((thumb.left + thumb.right) / 2, thumb.top + 4));
        // Read the live rail after partial thumb updates. A full WM_PRINTCLIENT
        // snapshot alone cannot detect stale pixels between the two positions.
        bool ok = true;
        for (int pct : {80, 15, 65, 30, 100}) {
            SendMessage(bar, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(area.right * pct / 100, area.bottom / 2));
            UpdateWindow(bar);
            HDC dc = GetDC(bar);
            for (int p : {8, 25, 40, 50, 75, 90}) {
                auto expected = nativeColor(p < pct ? app.colors.accent : app.colors.muted);
                if (GetPixel(dc, area.right * p / 100, area.bottom / 2) != expected)
                    ok = false;
            }
            ReleaseDC(bar, dc);
        }
        SendMessage(bar, WM_LBUTTONUP, 0, MAKELPARAM(area.right, area.bottom / 2));
        return ok;
    };
    auto wheel = GetDlgItem(dlg, D::WheelSlider);
    if (!dragBar(D::WheelSlider) || app.wheelStep != 100)
        return fail(__LINE__);
    setBar(D::WheelSlider, 0);
    if (app.wheelStep)
        return fail(__LINE__);
    setBar(D::WheelSlider, 36);
    SendMessage(wheel, WM_KEYDOWN, VK_RIGHT, 0);
    SendMessage(wheel, WM_KEYUP, VK_RIGHT, 0);
    if (app.wheelStep != 37)
        return fail(__LINE__);
    if (!click(D::tabId + D::Playback) || !choose(SlideEffectLast) || !choose(SlideLoop))
        return fail(__LINE__);
    if (!dragBar(D::IntervalSlider) || app.slides.intervalMs != Slideshow::maxMs)
        return fail(__LINE__);
    setBar(D::IntervalSlider, 47);
    Slideshow saved;
    saved.read(ini);
    app.zoomWithCtrl = true;
    app.windowFollowsZoom = app.includeSubfolders = false;
    app.readControls();
    if (App::readRawMode(ini) != RawMode::HighQuality || saved.intervalMs != 4700 ||
        !saved.loop || saved.effect != app.slides.effect ||
        GetPrivateProfileIntW(L"View", L"Preload", 1, ini.c_str()) ||
        app.wheelStep != 37 || app.zoomWithCtrl || !app.windowFollowsZoom || app.scanDepth() != 143 ||
        GetPrivateProfileIntW(L"View", L"Theme", 0, ini.c_str()) != std::size(themes) - 1)
        return fail(__LINE__);
    if (!click(IDOK) || panel.win || IsWindow(dlg))
        return fail(__LINE__);
    app.action(OpenSettings);
    if (!panel.win || !key(VK_LEFT) || panel.page != D::Zoom || !app.selected(RawHighQuality))
        return fail(__LINE__);
    if (!key(VK_ESCAPE) || panel.win)
        return fail(__LINE__);
    app.action(OpenSettings);
    SendMessage(panel.win, WM_CLOSE, 0, 0);
    if (panel.win || !IsWindowEnabled(app.win))
        return fail(__LINE__);
    app.action(OpenSettings);
    DestroyWindow(app.win);
    app.preferences.clear();
    fs::remove(ini);
    std::cout << "Settings, group selection, themes, slider pixels, depth, keyboard and persistence PASS\n";
    return !panel.win;
}
static bool popupTest(App &app, const Path &path) {
    if (!popupEdges(app.win))
        return false;
    const auto originalTheme = app.themeIndex;
    auto owner = app.win;
    BITMAPINFO bi{};
    auto &h = bi.bmiHeader;
    h.biSize = sizeof(h);
    h.biWidth = 1300;
    h.biHeight = 1000;
    h.biPlanes = 1;
    h.biBitCount = 32;
    auto dc = CreateCompatibleDC(nullptr);
    void *bits = nullptr;
    auto bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap)
        return false;
    auto old = SelectObject(dc, bitmap);
    for (UINT n = 0; n < std::size(themes); ++n) {
        app.setTheme(n);
        ActionsMenu m(app.colors, 96);
        app.populateMenu(m);
        if (!menuTest(app, m, dc))
            return false;
        for (LPCWSTR failure : {LPCWSTR{}, RecycleDialog::cannotRecycle, RecycleDialog::fileChanged}) {
            RecycleDialog prompt(owner, app.colors, path, failure);
            auto dlg = CreateDialogParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_RECYCLE), owner,
                                         RecycleDialog::proc, reinterpret_cast<LPARAM>(&prompt));
            if (!dlg)
                return false;
            if (LOWORD(SendMessage(dlg, DM_GETDEFID, 0, 0)) != IDCANCEL)
                return false;
            if ((GetWindowLongPtr(GetDlgItem(dlg, IDCANCEL), GWL_STYLE) & BS_TYPEMASK) != BS_OWNERDRAW)
                return false;
            if (GetWindowTextLength(GetDlgItem(dlg, IDC_PHOTO_PATH)) != int(path.native().size()))
                return false;
            SetViewportOrgEx(dc, 284, failure ? 480 : 0, nullptr);
            GetClientRect(dlg, &prompt.client);
            prompt.paint(dc);
            for (int id : {IDCANCEL, IDOK, IDC_PHOTO_PATH}) {
                if (failure && id == IDOK)
                    continue;
                HWND child = GetDlgItem(dlg, id);
                RECT r{};
                GetWindowRect(child, &r);
                MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT *>(&r), 2);
                if (id == IDC_PHOTO_PATH) {
                    int saved = SaveDC(dc);
                    OffsetViewportOrgEx(dc, r.left, r.top, nullptr);
                    SendMessage(child, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
                    RestoreDC(dc, saved);
                } else {
                    DRAWITEMSTRUCT draw{};
                    draw.hDC = dc;
                    draw.CtlID = id;
                    draw.hwndItem = child;
                    draw.rcItem = r;
                    if (id == IDCANCEL)
                        draw.itemState = ODS_FOCUS;
                    prompt.drawButton(draw);
                }
            }
            SetViewportOrgEx(dc, 0, 0, nullptr);
            DestroyWindow(dlg);
        }
        if (n == 0 && app.preferences.parent_path().filename().wstring().starts_with(L"theme-check-")) {
            GdiFlush();
            BITMAPFILEHEADER bf{};
            bf.bfType = 0x4d42;
            bf.bfOffBits = sizeof(bf) + sizeof(h);
            bf.bfSize = bf.bfOffBits + h.biWidth * h.biHeight * 4;
            std::ofstream out(app.preferences.parent_path() / L"popup.dib", std::ios::binary);
            out.write(reinterpret_cast<char *>(&bf), sizeof(bf));
            out.write(reinterpret_cast<char *>(&h), sizeof(h));
            out.write(static_cast<char *>(bits), bf.bfSize - bf.bfOffBits);
        }
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    app.setTheme(originalTheme);
    std::cout << "Popup layout, default cancel and " << std::size(themes) << " palettes PASS" << std::endl;
    return true;
}
static void memory(const char *phase) {
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof(m));
    std::cout << phase << " private KiB " << m.PrivateUsage / 1024 << " working KiB "
              << m.WorkingSetSize / 1024 << std::endl;
}
static ULONGLONG cpuUs() {
    FILETIME created{}, exited{}, kernel{}, user{};
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    auto ticks = [](FILETIME t) { return (ULONGLONG(t.dwHighDateTime) << 32) + t.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 10;
}
static bool zoomCheck(App &app, const ImageFile &file) {
    app.resetView();
    app.pic = decode(file, {}, {}, {640, 480}, false, nullptr, app.rawMode);
    app.adapt();
    auto &pic = *app.pic;
    auto anchor = app.view().TransformPoint(Point2F(.36f * pic.sourceWidth(), .63f * pic.sourceHeight()));
    auto inverse = app.view();
    if (!inverse.Invert())
        return false;
    auto source = inverse.TransformPoint(anchor);
    for (float scale : {1.f, 2.5f, .5f, 1.f}) {
        app.zoom(scale, anchor.x, anchor.y);
        auto projected = app.view().TransformPoint(source);
        if (std::abs(projected.x - anchor.x) > .01f || std::abs(projected.y - anchor.y) > .01f)
            return false;
    }
    if (pic.scalable() && pic.previewScale() >= 1) {
        // An SVG icon can already exceed its nominal dimensions at fit.
        // Zoom again and check the visible crop in the original coordinates.
        app.zoom(pic.previewScale() * 3, anchor.x, anchor.y);
        auto crop = app.visible();
        if (!crop.w || crop.cols() <= crop.w || crop.rows() <= crop.h)
            return false;
        auto tile = decode(file, {}, crop, {}, false, &pic);
        if (tile->area != crop || !tile->scalable() || tile->previewScale() <= pic.previewScale() ||
            tile->size() > previewBudget)
            return false;
        double error = 0;
        unsigned count = 0;
        for (UINT y = 0; y < pic.height; ++y) {
            double sy = (y + .5) * pic.sourceHeight() / pic.height - crop.y;
            if (sy < 0 || sy >= crop.h)
                continue;
            for (UINT x = 0; x < pic.width; ++x) {
                double sx = (x + .5) * pic.sourceWidth() / pic.width - crop.x;
                if (sx < 0 || sx >= crop.w)
                    continue;
                auto tx = UINT(sx * tile->width / crop.w), ty = UINT(sy * tile->height / crop.h);
                for (UINT c = 0; c < 4; ++c) {
                    error += std::abs(tile->frames[0].pixels[(ty * tile->width + tx) * 4 + c] -
                                      pic.frames[0].pixels[(y * pic.width + x) * 4 + c]);
                    ++count;
                }
            }
        }
        std::cout << " vector crop " << crop.w << "x" << crop.h << " rendered " << tile->width << "x" << tile->height;
        return count && error / count < 5;
    }
    if (!pic.area.w || pic.previewScale() == 1) {
        std::cout << " no detail tile, frames " << pic.frames.size();
        return !app.visible().w;
    }
    auto box = app.visible();
    if (!box.w || box.step != 1)
        return false;
    auto tile = decode(file, {}, box, {}, false, &pic, app.rawMode);
    if (tile->area != box || tile->orientation != pic.orientation ||
        tile->rawSource != pic.rawSource || tile->jpegOffset != pic.jpegOffset || tile->designSource != pic.designSource)
        return false;
    if (pic.rawSource == Image::RawSource::EmbeddedPreview)
        std::cout << " embedded JPEG at " << pic.jpegOffset;
    // Average source pixels covering each preview pixel inside the visible crop.
    double error = 0;
    unsigned count = 0;
    auto edge = [](UINT i, UINT size, UINT scaled) {
        return UINT((uint64_t(i) * size + scaled / 2) / scaled);
    };
    for (UINT y = 0; y < pic.height; ++y) {
        auto t = edge(y, pic.sourceHeight(), pic.height), b = edge(y + 1, pic.sourceHeight(), pic.height);
        if (t < box.y || b > box.y + box.h)
            continue;
        for (UINT x = 0; x < pic.width; ++x) {
            auto l = edge(x, pic.sourceWidth(), pic.width), r = edge(x + 1, pic.sourceWidth(), pic.width);
            if (l < box.x || r > box.x + box.w)
                continue;
            for (UINT c = 0; c < 4; ++c) {
                double sum = 0;
                for (UINT j = t; j < b; ++j)
                    for (UINT i = l; i < r; ++i)
                        sum += tile->frames[0].pixels[((j - box.y) * box.w + i - box.x) * 4 + c];
                error += std::abs(sum / ((r - l) * (b - t)) - pic.frames[0].pixels[(y * pic.width + x) * 4 + c]);
                ++count;
            }
        }
    }
    if (!count)
        return false;
    std::cout << " mean error " << error / count;
    // Allow filtering differences between preview and full-resolution decoding.
    return error / count < 5;
}

// Render through the normal paint path into an offscreen bitmap, so that
// desktop colors, other windows and the monitor profile cannot affect the test.
static bool transparencyTest() {
    constexpr UINT side = 320;
    App app;
    app.full = true;
    app.fit = false;
    app.W = app.H = side;
    app.g.width = app.g.height = side;
    app.pic = decode(L"artwork/viewer.png", {});
    if (!app.pic->hasTransparency || decode(L"artwork/screenshot.png", {})->hasTransparency)
        return false;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> target;
    ComPtr<ID2D1Factory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    check(wic->CreateBitmap(side, side, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &target));
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    auto props = RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    check(factory->CreateWicBitmapRenderTarget(target.Get(), props, &app.g.dc));
    Bytes output(side * side * 4);
    auto draw = [&] {
        app.paint();
        check(target->CopyPixels(nullptr, side * 4, UINT(output.size()), output.data()));
    };
    // Check transparent, partly covered and opaque pixels, plus the outer margin.
    for (int turn : {0, 1}) {
        app.turns = turn;
        app.mx = turn ? -1.f : 1.f;
        app.dpi = turn ? 1.5f : 1.f;
        UINT cell = turn ? 15 : 10;
        draw();
        auto inverse = app.view();
        if (!inverse.Invert())
            return false;
        unsigned partial = 0;
        for (UINT y = 0; y < side; ++y)
            for (UINT x = 0; x < side; ++x) {
                auto p = inverse.TransformPoint(Point2F(x + .5f, y + .5f));
                auto dst = &output[(y * side + x) * 4];
                if (p.x < 0 || p.y < 0 || p.x >= app.pic->width || p.y >= app.pic->height) {
                    if (dst[0] || dst[1] || dst[2])
                        return false;
                    continue;
                }
                auto src = &app.pic->frames[0].pixels[(UINT(p.y) * app.pic->width + UINT(p.x)) * 4];
                int bg = (UINT(p.x) / cell + UINT(p.y) / cell) % 2 ? 230 : 255;
                partial += src[3] > 0 && src[3] < 255;
                for (int c = 0; c < 3; ++c)
                    if (std::abs(dst[c] - src[c] - (bg * (255 - src[3]) + 127) / 255) > 1)
                        return false;
            }
        if (!partial)
            return false;
    }
    // At 2x zoom the icon starts at (0, 0). A tile starting at x=13 must
    // retain the same ten-pixel pattern along the transparent top edge.
    app.turns = 0;
    app.mx = app.dpi = 1;
    app.z = 2;
    app.dx = app.dy = 96;
    app.loading = true; // Keep the manually supplied detail tile.
    app.wanted = {13, 2, 147, 158, 1};
    app.tile = decode(L"artwork/viewer.png", {}, app.wanted);
    draw();
    for (UINT x = 28; x < 318; ++x)
        if (output[(8 * side + x) * 4] != (x / 10 % 2 ? 230 : 255))
            return false;
    std::cout << "Transparency, alpha blending, image bounds, DPI, rotation and zoom tile PASS" << std::endl;
    return true;
}

// Exercise Direct2D's real layer and clipping behavior without depending on a
// visible desktop. The incoming slide is blue and the outgoing one is red.
static bool slidePixels() {
    Graphics g;
    constexpr UINT w = 160, h = 100;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> surface;
    ComPtr<ID2D1Factory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    check(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &surface));
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    auto format = PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    check(factory->CreateWicBitmapRenderTarget(surface.Get(),
          RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, format, 96, 96), &g.dc));
    check(g.dc->CreateSolidColorBrush(ColorF(0), &g.brush));
    auto solid = [&](UINT color) {
        Graphics::ImageView view{{}, Matrix3x2F::Identity(), RectF(0, 0, w, h), 1, 0, w, h};
        std::vector<UINT> pixels(w * h, color);
        check(g.dc->CreateBitmap(SizeU(w, h), pixels.data(), w * 4, BitmapProperties(format), &view.image));
        return view;
    };
    g.outgoing = solid(0xffff0000);
    auto next = solid(0xff0000ff);
    Bytes pixels(w * h * 4);
    for (auto effect : {SlideEffect::Fade, SlideEffect::Left, SlideEffect::Up, SlideEffect::Reveal}) {
        for (float t : {0.f, .5f, 1.f}) {
            g.dc->BeginDraw();
            g.drawTransition(next, effect, t, 0);
            check(g.dc->EndDraw());
            check(surface->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()));
            for (UINT y : {15, 70}) {
                for (UINT x : {10, 60, 105, 145}) {
                    int blue = t == 0 ? 0 : t == 1 ? 255 : effect == SlideEffect::Fade ? 128 :
                               255 * (effect == SlideEffect::Left ? x >= w / 2 :
                                      effect == SlideEffect::Up ? y >= h / 2 : x >= w / 4 && x < 3 * w / 4);
                    auto pixel = pixels.data() + (y * w + x) * 4;
                    if (std::abs(pixel[0] - blue) > 2 || std::abs(pixel[2] + blue - 255) > 2) {
                        std::cerr << "Effect " << int(effect) << " t=" << t << " at " << x << "," << y
                                  << " blue=" << int(pixel[0]) << ", red=" << int(pixel[2]) << std::endl;
                        return false;
                    }
                }
            }
        }
    }
    std::cout << "Fade, horizontal/vertical slide and reveal pixels PASS" << std::endl;
    return true;
}

int wmain(int argc, wchar_t **argv) {
    if (argc == 3 && wstring(argv[1]) == L"--design-check") {
        Apartment com;
        if (!associationsTest())
            return 80;
        auto files = isArchive(argv[2]) ? archiveImages(argv[2], {}) : folderImages(argv[2], {});
        if (files.empty())
            return 190;
        for (auto &file : files) {
            try {
                auto img = decode(file, {}, {}, {320, 240}, true);
                if (img->designSource == Image::DesignSource::None || img->metadata.empty() ||
                    img->width > 320 || img->height > 240 || img->frames.size() != 1)
                    return 191;
                if (img->scalable() && img->area != img->fittedRegion({320, 240}))
                    return 194;
                if (img->designSource == Image::DesignSource::FirstPage &&
                    img->sourceWidth() >= 4096 && img->sourceHeight() >= 2304) {
                    Region crop{(img->sourceWidth() - 4096) / 2, (img->sourceHeight() - 2304) / 2, 4096, 2304};
                    auto tile = decode(file, {}, crop, {}, false, img.get());
                    if (tile->area != crop || tile->width != crop.w || tile->height != crop.h)
                        return 193;
                }
                std::cout << file.path.filename().string() << " "
                          << (img->scalable() ? "svg" :
                              img->designSource == Image::DesignSource::FirstPage ? "page" :
                              img->designSource == Image::DesignSource::Composite ? "merged" : "thumb")
                          << " " << img->sourceWidth() << " " << img->sourceHeight();
                for (UINT x : {img->width / 4, img->width * 3 / 4}) {
                    auto p = img->frames[0].pixels.data() + (img->width * (img->height / 2) + x) * 4;
                    for (int channel : {2, 1, 0, 3})
                        std::cout << " " << int(p[channel]);
                }
                std::cout << std::endl;
            } catch (HRESULT hr) {
                std::cerr << file.path.filename().string() << " HRESULT " << std::hex << hr << std::endl;
                return 192;
            }
        }
        return 0;
    }
    if (argc == 2 && wstring(argv[1]) == L"--transparency") {
        Apartment com;
        return transparencyTest() ? 0 : 176;
    }
    if (argc == 3 && wstring(argv[1]) == L"--cover-check") {
        Apartment com;
        auto start = std::chrono::steady_clock::now();
        auto cover = decode(argv[2], {}, {}, {640, 480}, true);
        auto elapsed = std::chrono::steady_clock::now() - start;
        PROCESS_MEMORY_COUNTERS counters{};
        GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
        std::cout << "Cover " << cover->width << "x" << cover->height << " in "
                  << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                  << " ms, peak working set " << counters.PeakWorkingSetSize / 1024 << " KiB" << std::endl;
        if (!cover->animationPreview || cover->frames.size() != 1 || cover->size() > 640 * 480 * 4)
            return 161;
        auto full = decode(argv[2], {});
        if (full->frames.size() < 2 || full->width != cover->sourceWidth() || full->height != cover->sourceHeight())
            return 162;
        // Compare the fitted cover against corresponding first-frame samples.
        double diff = 0;
        bool transparent = false;
        for (UINT y = 0; y < cover->height; ++y)
            for (UINT x = 0; x < cover->width; ++x) {
                auto sx = UINT((x + .5) * full->width / cover->width);
                auto sy = UINT((y + .5) * full->height / cover->height);
                transparent |= cover->frames.front().pixels[(y * cover->width + x) * 4 + 3] != 255;
                for (UINT c = 0; c < 4; ++c)
                    diff += std::abs(cover->frames.front().pixels[(y * cover->width + x) * 4 + c] -
                                     full->frames.front().pixels[(sy * full->width + sx) * 4 + c]);
            }
        if (cover->hasTransparency != transparent || (transparent && !full->hasTransparency))
            return 177;
        return diff / cover->size() < 3 ? 0 : 163;
    }
    bool zoomTest = argc == 3 && (wstring(argv[1]) == L"--zoom-check" || wstring(argv[1]) == L"--zoom-check-hd");
    bool rawWheel = argc == 3 && wstring(argv[1]) == L"--raw-wheel";
    bool rawModeTest = argc == 3 && wstring(argv[1]) == L"--raw-mode";
    bool preloadTest = argc == 3 && (wstring(argv[1]) == L"--preload-check" || wstring(argv[1]) == L"--preload-check-hd");
    bool archiveError = argc == 3 && wstring(argv[1]) == L"--archive-error";
    bool archiveTest = archiveError || (argc == 3 && wstring(argv[1]) == L"--archive-check");
    if (!preloadTest && !rawWheel && !rawModeTest && !zoomTest && !archiveTest && argc != 2 &&
        !(argc == 3 && fs::is_regular_file(argv[1]) && fs::is_regular_file(argv[2])))
        return 1;
    if (wstring(argv[1]) == L"--focus-test" || wstring(argv[1]) == L"--window-state" ||
        wstring(argv[1]) == L"--settings")
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Apartment com;
    App app;
    WNDCLASSEX wc{sizeof(WNDCLASSEX)};
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = L"ViewerTest";
    wc.hIcon =
        static_cast<HICON>(LoadImage(wc.hInstance, MAKEINTRESOURCE(101), IMAGE_ICON, 32, 32, LR_SHARED));
    wc.hIconSm =
        static_cast<HICON>(LoadImage(wc.hInstance, MAKEINTRESOURCE(101), IMAGE_ICON, 16, 16, LR_SHARED));
    RegisterClassEx(&wc);
    auto hwnd = CreateWindow(wc.lpszClassName, L"test", WS_OVERLAPPEDWINDOW, 0, 0, 900, 650, nullptr, nullptr,
                             wc.hInstance, &app);
    if (!hwnd)
        return 2;
    RECT client{};
    GetClientRect(hwnd, &client);
    SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
    if (wstring(argv[1]) == L"--settings")
        return settingsTest(app) ? 0 : 214;
    if (preloadTest || zoomTest)
        app.rawMode = wstring(argv[1]).ends_with(L"-hd") ? RawMode::HighQuality : RawMode::Preview;
    if (zoomTest) {
        auto files = isArchive(argv[2]) ? archiveImages(argv[2], {}) : folderImages(argv[2], {});
        bool ok = !files.empty();
        for (const auto &file : files) {
            std::cout << file.path.extension().string();
            bool pass = false;
            try {
                pass = zoomCheck(app, file);
            } catch (HRESULT hr) {
                std::cout << " HRESULT " << std::hex << hr << std::dec;
            }
            std::cout << (pass ? " PASS" : " FAIL") << std::endl;
            ok &= pass;
        }
        DestroyWindow(hwnd);
        return ok ? 0 : 127;
    }
    if (wstring(argv[1]) == L"--window-state") {
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
        auto work = monitor.rcWork;
        LONG testW = (work.right - work.left) * 2 / 3, testH = (work.bottom - work.top) * 2 / 3;
        SetWindowPos(hwnd, nullptr, (work.left + work.right - testW) / 2, (work.top + work.bottom - testH) / 2,
                     testW, testH, SWP_NOZORDER | SWP_NOACTIVATE);
        RECT initial{}, finalRect{};
        GetWindowRect(hwnd, &initial);
        for (int i = 0; i < 8; ++i) {
            app.resizeCentered(testW - 1, testH - 1);
            app.resizeCentered(testW, testH);
        }
        GetWindowRect(hwnd, &finalRect);
        std::cout << "Center drift " << finalRect.left - initial.left << "," << finalRect.top - initial.top
                  << std::endl;
        if (!EqualRect(&initial, &finalRect))
            return 164;
        for (float dpi : {1.f, 1.25f, 1.5f, 2.f}) {
            App layout;
            layout.dpi = dpi;
            layout.full = true;
            for (int w : {48, 400, 1000, 3840}) {
                layout.W = w * dpi;
                layout.H = w * dpi;
                auto close = layout.captionButton(2);
                LONG width = w == 48 ? LONG(layout.W) / 3 : std::lround((w == 400 ? 32 : w == 1000 ? 40 : 52) * dpi);
                if (close.top != 0 || close.right != layout.W || close.right - close.left != width ||
                    close.bottom != std::lround((w <= 400 ? 24 : w == 1000 ? 30 : 39) * dpi) ||
                    layout.captionButton(0).left < 0 || layout.captionHit({close.right - 1, 0}) != 2)
                    return 144;
            }
        }
        std::cout << "Flush caption controls and size limits at 100-200% DPI PASS" << std::endl;
        wchar_t dir[MAX_PATH]{}, ini[MAX_PATH]{};
        if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"pic", 0, ini))
            return 130;
        struct TempIni {
            LPCWSTR path;
            ~TempIni() { DeleteFileW(path); }
        } temp{ini};
        DestroyWindow(hwnd);
        auto create = [&](App &viewer) {
            auto w = CreateWindow(wc.lpszClassName, L"test", WS_OVERLAPPEDWINDOW, 20, 20, 800, 520,
                                  nullptr, nullptr, wc.hInstance, &viewer);
            viewer.preferences = ini;
            return w;
        };
        auto clickCaption = [](App &viewer, int button) {
            HWND w = viewer.win;
            auto r = viewer.captionButton(button);
            LPARAM point = MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2);
            SendMessage(w, WM_MOUSEMOVE, 0, point);
            UpdateWindow(w);
            if (!viewer.captionVisible || viewer.captionHot != button)
                return false;
            SendMessage(w, WM_LBUTTONDOWN, MK_LBUTTON, point);
            SendMessage(w, WM_LBUTTONUP, 0, point);
            return true;
        };
        for (auto mode : {BorderOff, BorderFixed, BorderFollow}) {
            for (bool fullscreen : {false, true}) {
                App first, second;
                HWND original = create(first);
                first.files = {L"previous.png"};
                first.pic = std::make_shared<Image>();
                first.pic->width = 90;
                first.pic->height = 65;
                first.pic->frames.push_back({Bytes(90 * 65 * 4, 255)});
                first.action(mode);
                SetWindowPos(original, nullptr, 91, 74, 758, 477, SWP_NOZORDER | SWP_NOACTIVATE);
                ShowWindow(original, SW_SHOWNORMAL);
                RECT before{}, after{};
                GetWindowRect(original, &before);
                if (fullscreen)
                    first.fullscreen();
                if (first.imageOnly()) {
                    if (!clickCaption(first, 2) || IsWindow(original))
                        return 135;
                } else {
                    SendMessage(original, WM_CLOSE, 0, 0);
                }
                HWND restored = create(second);
                int show = second.restoreWindowState(SW_SHOWNORMAL);
                ShowWindow(restored, show);
                if (second.full != fullscreen || second.borderMode != mode || second.pic || !second.files.empty())
                    return 131;
                if (fullscreen) {
                    MONITORINFO info{sizeof(info)};
                    GetMonitorInfo(MonitorFromWindow(restored, MONITOR_DEFAULTTONEAREST), &info);
                    GetWindowRect(restored, &after);
                    if (!EqualRect(&after, &info.rcMonitor))
                        return 132;
                    if (!clickCaption(second, 0) || !IsIconic(restored))
                        return 140;
                    ShowWindow(restored, SW_RESTORE);
                    GetWindowRect(restored, &after);
                    if (!second.full || !EqualRect(&after, &info.rcMonitor))
                        return 141;
                    if (!clickCaption(second, 1))
                        return 136;
                }
                GetWindowRect(restored, &after);
                if (second.full || !IsWindowVisible(restored) || !EqualRect(&before, &after))
                    return 133;
                if (second.borderless()) {
                    auto corner = MAKELPARAM(after.right - 1, after.top);
                    auto resize = MAKELPARAM(after.right - 1, after.top + second.captionButton(2).bottom + 1);
                    if (SendMessage(restored, WM_NCHITTEST, 0, corner) != HTCLIENT ||
                        SendMessage(restored, WM_NCHITTEST, 0, resize) != HTTOPRIGHT)
                        return 145;
                    SendMessage(restored, WM_MOUSEMOVE, 0, MAKELPARAM(int(second.W) - 1, 0));
                    if (!second.captionVisible || second.captionHot != 2)
                        return 142;
                    SendMessage(restored, WM_MOUSEMOVE, 0, MAKELPARAM(second.captionButton(2).left + 8, 16));
                    SendMessage(restored, WM_MOUSELEAVE, 0, 0);
                    if (second.captionVisible)
                        return 143;
                    if (!clickCaption(second, 1) || !IsZoomed(restored) ||
                        !clickCaption(second, 1) || IsZoomed(restored))
                        return 137;
                    if (!clickCaption(second, 0) || !IsIconic(restored))
                        return 138;
                    ShowWindow(restored, SW_RESTORE);
                    auto close = second.captionButton(2);
                    LPARAM point = MAKELPARAM(close.left + 10, close.top + 10);
                    SendMessage(restored, WM_MOUSEMOVE, 0, point);
                    SendMessage(restored, WM_LBUTTONDOWN, MK_LBUTTON, point);
                    SendMessage(restored, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(120, 120));
                    SendMessage(restored, WM_LBUTTONUP, 0, MAKELPARAM(120, 120));
                    if (!IsWindow(restored) || second.captionVisible || !clickCaption(second, 2) || IsWindow(restored))
                        return 139;
                } else {
                    DestroyWindow(restored);
                }
            }
        }
        for (bool maximize : {false, true}) {
            App original, restored;
            HWND first = create(original);
            ShowWindow(first, maximize ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
            ShowWindow(first, SW_MINIMIZE);
            SendMessage(first, WM_CLOSE, 0, 0);
            HWND second = create(restored);
            ShowWindow(second, restored.restoreWindowState(SW_SHOWNORMAL));
            if (IsIconic(second) || bool(IsZoomed(second)) != maximize)
                return 134;
            DestroyWindow(second);
        }
        std::cout << "Hover controls, placement, border modes, fullscreen, minimized and empty startup PASS" << std::endl;
        return 0;
    }
    if (wstring(argv[1]) == L"--focus-test") {
        HWND other = CreateWindow(L"STATIC", L"Focus test", WS_OVERLAPPEDWINDOW, 940, 50, 180, 120,
                                  nullptr, nullptr, wc.hInstance, nullptr);
        if (!other)
            return 126;
        app.files = {L"focus.png"};
        app.pic = std::make_shared<Image>();
        app.pic->width = 90;
        app.pic->height = 65;
        app.pic->area = {0, 0, 90, 65};
        app.pic->frames.push_back({Bytes(90 * 65 * 4, 255)});
        ShowWindow(hwnd, SW_SHOW);
        ShowWindow(other, SW_SHOWNOACTIVATE);
        auto checkTop = [&] {
            DwmFlush();
            RECT outer{}, inner{};
            GetWindowRect(hwnd, &outer);
            GetClientRect(hwnd, &inner);
            HDC dc = GetWindowDC(hwnd);
            auto pixel = GetPixel(dc, inner.right / 2, 6);
            ReleaseDC(hwnd, dc);
            BOOL rendered = FALSE;
            DwmGetWindowAttribute(hwnd, DWMWA_NCRENDERING_ENABLED, &rendered, sizeof(rendered));
            return !rendered && inner.bottom == outer.bottom - outer.top && pixel == RGB(255, 255, 255);
        };
        for (auto mode : {BorderFixed, BorderFollow}) {
            app.action(mode);
            for (bool top : {true, false}) {
                SetActiveWindow(hwnd);
                app.action(PinWindow);
                UpdateWindow(hwnd);
                if (app.pinned() != top || GetActiveWindow() != hwnd || !checkTop())
                    return 127;
                SetActiveWindow(other);
                if (GetActiveWindow() != other || !checkTop())
                    return 128;
            }
        }
        app.action(BorderOff);
        GetClientRect(hwnd, &client);
        RECT restored{};
        GetWindowRect(hwnd, &restored);
        if (!(GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CAPTION) || client.bottom >= restored.bottom - restored.top)
            return 129;
        DestroyWindow(other);
        DestroyWindow(hwnd);
        std::cout << "Borderless focus changes PASS" << std::endl;
        return 0;
    }
    if (wstring(argv[1]) == L"--check-update") {
        auto tag = latestRelease();
        std::wcout << L"Current: " << currentVersion << L", GitHub: " << tag << std::endl;
        DestroyWindow(hwnd);
        return parseRelease(tag) ? 0 : 90;
    }
    if (wstring(argv[1]) == L"--empty") {
        if (!cameraRaw(L"photo.Cr2") || !cameraRaw(L"photo.NEF") || cameraRaw(L"photo.raw.jpg"))
            return 121;
        if (!parseRelease(currentVersion) || parseRelease(L"1.2") || parseRelease(L"1.2.3-beta") ||
            parseRelease(L"v1.10.0") <= parseRelease(L"1.9.9"))
            return 91;
        for (auto tag : {currentVersion, L"v999.0.0", L""}) {
            std::promise<wstring> reply;
            auto job = reply.get_future();
            AboutDialog about(hwnd, app.colors, job);
            auto dlg = CreateDialogParam(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_ABOUT), hwnd,
                                         AboutDialog::proc, reinterpret_cast<LPARAM>(&about));
            if (!dlg || IsWindowEnabled(GetDlgItem(dlg, IDOK)))
                return 92;
            reply.set_value(tag);
            SendMessage(dlg, WM_TIMER, 1, 0);
            if (!IsWindowEnabled(GetDlgItem(dlg, IDOK)) || about.newer != (*tag == L'v') ||
                about.status != (!*tag ? L"无法检查更新" : about.newer ? L"发现新版本" : L"已是最新版本"))
                return 93;
            DestroyWindow(dlg);
        }
        std::cout << "About dialog and release states PASS" << std::endl;
        if (!associationsTest())
            return 80;
        if (!edgeTest(app, client))
            return 81;
        ActionsMenu menu(app.colors, 96);
        app.populateMenu(menu);
        if (!menuTest(app, menu))
            return 82;
        for (UINT dpi : {96, 120, 144, 192}) {
            if (dpi != 96)
                app.setWindowIcons(dpi);
            for (int kind : {ICON_BIG, ICON_SMALL, ICON_SMALL2}) {
                auto icon = reinterpret_cast<HICON>(SendMessage(hwnd, WM_GETICON, kind, dpi));
                ICONINFO info{};
                if (!icon || !GetIconInfo(icon, &info)) {
                    std::cerr << "Missing icon " << kind << " at " << dpi << " DPI" << std::endl;
                    return 55;
                }
                BITMAP bitmap{};
                GetObject(info.hbmColor, sizeof(bitmap), &bitmap);
                DeleteObject(info.hbmColor);
                DeleteObject(info.hbmMask);
                if (bitmap.bmWidth != GetSystemMetricsForDpi(kind == ICON_BIG ? SM_CXICON : SM_CXSMICON,
                                                             dpi == 96 ? GetDpiForWindow(hwnd) : dpi))
                    return 56;
            }
            std::cout << "WM_GETICON big, small, small2 PASS at " << dpi << " DPI" << std::endl;
        }
        for (int size : {16, 20, 24, 32, 40, 48, 64, 80, 96, 128, 256}) {
            auto h =
                static_cast<HICON>(LoadImage(wc.hInstance, MAKEINTRESOURCE(101), IMAGE_ICON, size, size, 0));
            if (!h)
                return 24;
            DestroyIcon(h);
        }
        std::cout << "Embedded icons PASS" << std::endl;
        if (app.preferences.parent_path().filename().wstring().starts_with(L"theme-check-")) {
            if (app.themeIndex != 0 || app.wheelStep != 25)
                return 27;
            app.setWheelStep(70);
            app.action(Action(ThemeFirst + 3));
            if (GetPrivateProfileIntW(L"View", L"Theme", 0, app.preferences.c_str()) != 3)
                return 28;
            std::cout << "Default and saved theme PASS" << std::endl;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        SendMessage(hwnd, WM_PAINT, 0, 0);
        memory("empty");
        if (app.g.dc || app.hit(app.W / 2 - 85 * app.dpi, app.H / 2 + 85 * app.dpi) != 0 ||
            app.hit(app.W / 2 + 85 * app.dpi, app.H / 2 + 85 * app.dpi) != 1)
            return 17;
        app.loading = true;
        app.loadingSince = GetTickCount64();
        SendMessage(hwnd, WM_TIMER, 3, 0);
        if (!app.message.empty())
            return 18;
        app.loadingSince -= 500;
        SendMessage(hwnd, WM_TIMER, 3, 0);
        if (app.message != L"正在加载…")
            return 19;
        std::cout << "Idle and 500 ms delay PASS" << std::endl;
        DestroyWindow(hwnd);
        return 0;
    }
    auto wait = [&](auto done) {
        auto deadline = GetTickCount64() + 10000;
        while (!done()) {
            MSG m;
            while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE))
                DispatchMessage(&m);
            if (GetTickCount64() > deadline)
                return false;
            Sleep(5);
        }
        return true;
    };
    if (wstring(argv[1]) == L"--folders") {
        auto folder = app.preferences.parent_path() / (L"folders-" + std::to_wstring(GetCurrentProcessId()));
        if (!fs::create_directory(folder))
            return 215;
        app.preferences.clear();
        app.includeSubfolders = app.allDepths = false;
        app.subfolderDepth = 1;
        app.preload = true;
        const std::vector<Path> files{folder / "2.png", folder / "10.png", folder / "2/a.png",
                                      folder / "2/inner/b.png", folder / "2/inner/nested/c.png",
                                      folder / "10/d.png"};
        for (auto &p : files) {
            fs::create_directories(p.parent_path());
            fs::copy_file(L"test/smoke/10.png", p);
        }
        std::stop_source canceled;
        canceled.request_stop();
        if (!folderImages(folder, canceled.get_token(), UINT_MAX).empty())
            return 216;
        auto check = [&](size_t count, size_t pos, size_t which) {
            return wait([&] { return !app.loading && app.pic && app.files.size() == count &&
                                     app.index == pos && app.displayedIndex == pos && app.files[pos].path == files[which]; });
        };
        app.open(folder);
        if (!check(2, 0, 0))
            return 217;
        auto pic = app.pic;
        app.action(ToggleSubfolders);
        if (!check(4, 0, 0) || app.pic != pic || app.files[2].path != files[2] || app.files[3].path != files[5])
            return 218;
        app.action(Next);
        if (!check(4, 1, 1) || !wait([&] { return app.loader.hasPreview(app.files[2], app.previewBounds()); }))
            return 219;
        auto hits = app.loader.cacheHits.load();
        app.action(Next);
        if (!check(4, 2, 2) || app.loader.cacheHits == hits)
            return 220;
        app.action(Refresh);
        if (!check(4, 2, 2) || app.browseRoot != folder)
            return 221;
        app.setSubfolderDepth(2);
        if (!check(5, 2, 2) || app.files[3].path != files[3])
            return 222;
        app.action(DepthAll);
        if (!check(6, 2, 2))
            return 223;
        for (size_t i = 0; i < files.size(); ++i)
            if (app.files[i].path != files[i])
                return 224;
        app.action(SlideCurrent);
        app.slides.due = GetTickCount64();
        app.advanceSlide();
        if (!check(6, 3, 3) || !app.slides.active)
            return 225;
        app.action(SlideStop);
        for (int i = 0; i < 12; ++i)
            app.action(ToggleSubfolders);
        app.action(ToggleSubfolders);
        if (!check(2, 0, 0))
            return 226;
        app.action(ToggleSubfolders);
        app.open(files[1]);
        if (!check(6, 1, 1))
            return 227;
        std::cout << "Natural order, depth, live scan, refresh, cancellation, prefetch and slideshow PASS\n";
        auto bounds = [&] {
            RECT r{};
            GetWindowRect(hwnd, &r);
            return r;
        };
        app.action(ZoomWindowFollow);
        app.action(ZoomWheel);
        app.setWheelStep(25);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        UpdateWindow(hwnd);
        for (auto mode : {BorderOff, BorderFixed, BorderFollow}) {
            app.action(mode);
            app.action(Fit);
            auto start = bounds();
            auto center = POINT{LONG(app.W / 2), LONG(app.bottom() / 2)};
            ClientToScreen(hwnd, &center);
            auto wheel = [&](int delta) {
                SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(delta)), MAKELPARAM(center.x, center.y));
            };
            auto originalZoom = app.z;
            wheel(-120);
            auto smaller = bounds();
            if (smaller.right - smaller.left >= start.right - start.left ||
                smaller.bottom - smaller.top >= start.bottom - start.top ||
                std::abs(app.z / originalZoom - .8f) > .0001f || app.index != 1)
                return 228;
            wheel(120);
            auto restored = bounds();
            if (std::abs((restored.right - restored.left) - (start.right - start.left)) > 1 ||
                std::abs((restored.bottom - restored.top) - (start.bottom - start.top)) > 1)
                return 229;
            for (int i = 0; i < 12; ++i) {
                wheel(i % 2 ? 120 : -120);
                if (app.fullPaint || !app.g.bitmap || app.g.width != UINT(app.W) || app.g.height != UINT(app.H))
                    return 237;
            }
            app.action(ZoomWindowFixed);
            app.action(Plus);
            auto fixed = bounds();
            if (!EqualRect(&restored, &fixed))
                return 230;
            app.action(ZoomWindowFollow);
        }
        app.action(Full);
        auto full = bounds();
        app.action(Minus);
        auto sameFull = bounds();
        if (!app.full || !EqualRect(&full, &sameFull))
            return 231;
        app.action(Full);
        app.action(BorderOff);
        ShowWindow(hwnd, SW_SHOWMAXIMIZED);
        auto maximized = bounds();
        app.action(Plus);
        auto sameMax = bounds();
        if (!IsZoomed(hwnd) || !EqualRect(&maximized, &sameMax))
            return 232;
        ShowWindow(hwnd, SW_HIDE);
        SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WORD(-WHEEL_DELTA)), 0);
        if (!check(6, 2, 2))
            return 233;
        fs::create_directory(folder / "empty");
        fs::create_directory(folder / "empty/child");
        auto only = folder / "empty/child/photo.png";
        fs::copy_file(files[0], only);
        app.open(folder / "empty");
        if (!wait([&] { return !app.loading && app.pic && app.files.size() == 1; }))
            return 234;
        app.action(ToggleSubfolders);
        if (!wait([&] { return !app.loading && !app.pic && app.files.empty() && !app.message.empty(); }))
            return 235;
        app.action(ToggleSubfolders);
        if (!wait([&] { return !app.loading && app.pic && app.files.size() == 1 && app.files[0].path == only; }))
            return 236;
        DestroyWindow(hwnd);
        fs::remove(only);
        fs::remove(only.parent_path());
        fs::remove(folder / "empty");
        for (auto &p : files)
            fs::remove(p);
        for (auto p : {"2/inner/nested", "2/inner", "2", "10"})
            fs::remove(folder / p);
        fs::remove(folder);
        std::cout << "Window follow/fixed, synchronous zoom painting, borderless, fullscreen, maximized and wheel swap PASS\n";
        return 0;
    }
    if (wstring(argv[1]) == L"--slideshow") {
        if (!slidePixels())
            return 190;
        app.preferences = app.preferences.parent_path() /
                          (L"slideshow-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
        if (fs::exists(app.preferences))
            return 191;
        app.slides.read(app.preferences);
        if (app.slides.intervalMs != 3000 || app.slides.loop || app.slides.effect != SlideEffect::Fade)
            return 192;
        app.preload = true;
        app.files = {L"artwork/viewer.png", L"artwork/screenshot.png", L"test/preload/01.jpg"};
        app.index = 1;
        app.request();
        auto ready = [&](size_t i) {
            return wait([&] { return !app.loading && app.pic && app.displayedIndex == i; });
        };
        auto press = [&](UINT key) { SendMessage(hwnd, WM_KEYDOWN, key, 0); };
        auto advance = [&] {
            if (app.slides.due)
                app.slides.due = GetTickCount64();
            SendMessage(hwnd, WM_TIMER, Slideshow::advanceTimer, 0);
        };
        if (!ready(1) || !wait([&] { return app.loader.hasPreview(app.files[2], app.previewBounds()); }))
            return 193;
        app.paint();
        auto hits = app.loader.cacheHits.load();
        app.setSlideInterval(1000);
        press(VK_F6);
        if (!app.slides.active || app.slides.paused || !app.slides.due || app.index != 1 || app.imageOnly())
            return 194;
        SendMessage(hwnd, WM_TIMER, Slideshow::advanceTimer, 0);
        if (app.index != 1 || !ready(2) || app.loader.cacheHits == hits || !app.g.outgoing.image)
            return 195;
        app.paint();
        if (!wait([&] { return !app.g.outgoing.image; }) || !wait([&] { return !app.slides.active; }) ||
            app.index != 2 || app.loading || app.slides.due)
            return 196;
        app.setSlideInterval(60000);
        app.action(SlideLoop);
        app.action(Action(SlideEffectFirst + int(SlideEffect::Left)));
        Slideshow saved;
        saved.read(app.preferences);
        if (saved.active || !saved.loop || saved.intervalMs != 60000 || saved.effect != SlideEffect::Left)
            return 197;
        ActionsMenu options(app.colors, 96);
        app.populateMenu(options);
        if (!menuTest(app, options))
            return 198;
        for (Action a : {SlideLoop, Action(SlideEffectFirst + int(SlideEffect::Left))}) {
            if (!app.selected(a))
                return 198;
        }
        app.action(SlideBeginning);
        if (!ready(0) || !app.slides.active)
            return 199;
        press(VK_SPACE);
        advance();
        if (!app.slides.paused || app.index || app.slides.due || app.paused)
            return 200;
        ActionsMenu pausedMenu(app.colors, 96);
        app.populateMenu(pausedMenu);
        if (!menuTest(app, pausedMenu))
            return 198;
        press(VK_RIGHT);
        if (!ready(1) || app.slides.due)
            return 201;
        press(VK_SPACE);
        advance();
        if (!app.loading || !app.slides.advancing || app.slides.due)
            return 202;
        press(VK_ESCAPE);
        if (app.slides.active || app.loading || app.index != 1 || !IsWindow(hwnd))
            return 203;
        for (Action mode : {BorderFixed, BorderFollow, Full}) {
            app.action(mode);
            auto border = app.borderMode;
            press(VK_END);
            if (!ready(2))
                return 204;
            app.paint();
            press(VK_F6);
            advance();
            if (!ready(0) || !app.slides.active || app.full != (mode == Full) || app.borderMode != border)
                return 205;
            ActionsMenu playing(app.colors, 96);
            app.populateMenu(playing);
            if (!menuTest(app, playing))
                return 198;
            app.paint();
            press(VK_ESCAPE);
            if (app.slides.active || app.full != (mode == Full) || app.borderMode != border || app.g.outgoing.image)
                return 206;
        }
        app.action(Full);
        app.action(BorderOff);
        app.action(TogglePreload);
        app.action(SlideEffectFirst);
        app.action(SlideCurrent);
        advance();
        EnableWindow(hwnd, FALSE);
        if (app.index != 0 || app.loading || app.slides.due)
            return 216;
        EnableWindow(hwnd, TRUE);
        if (!app.slides.due)
            return 217;
        advance();
        SendMessage(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
        advance();
        if (app.index != 0 || app.loading || app.slides.due || !app.slides.active)
            return 207;
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
        advance();
        if (!ready(1) || app.g.outgoing.image || !app.slides.due)
            return 208;
        // The larger client triggers DXGI on supported systems. Paint both
        // during and after a crossfade, including any software fallback.
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(2240, 1344));
        app.paint();
        app.action(Action(SlideEffectFirst + int(SlideEffect::Fade)));
        advance();
        if (!ready(2) || !app.g.outgoing.image)
            return 218;
        app.paint();
        if (!wait([&] { return !app.g.outgoing.image; }))
            return 219;
        app.paint();
        std::cout << "Large-window fade PASS, GPU path " << bool(app.g.accelerated) << std::endl;
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
        app.open(L"test/smoke/11.gif");
        if (!wait([&] { return app.files.size() >= 2 && !app.loading && app.pic && app.pic->frames.size() > 1; })
            || app.slides.active || app.slides.due)
            return 209;
        press(VK_F6);
        press(VK_SPACE);
        if (!app.slides.paused || app.paused || !wait([&] { return app.frame > 0; }))
            return 210;
        press(VK_F6);
        press(VK_SPACE);
        if (app.slides.active || !app.paused)
            return 211;
        app.action(SlideBeginning);
        if (!ready(0))
            return 212;
        app.action(SlideStop);
        app.open(L"test/smoke/12-broken.jpg");
        if (!wait([&] { return !app.loading && !app.pic && app.files.size() > 1; }))
            return 213;
        app.action(SlideCurrent);
        size_t next = app.wrapped(1);
        advance();
        if (!ready(next) || !app.slides.active || !app.slides.due)
            return 214;
        app.action(SlideStop);
        app.files = {app.files[app.index]};
        app.index = app.displayedIndex = 0;
        app.action(SlideCurrent);
        if (app.slides.active || app.slides.due)
            return 215;
        DestroyWindow(hwnd);
        fs::remove(app.preferences);
        std::cout << "Slideshow controls, interval, preload, end, loop, modes, cancellation and GIF PASS" << std::endl;
        return 0;
    }
    if (wstring(argv[1]) == L"--changes") {
        // All replacements happen in a new, private fixture directory.
        auto dir = app.preferences.parent_path() / (L"changes-" + std::to_wstring(GetCurrentProcessId()));
        if (!fs::create_directory(dir))
            return 167;
        auto a = dir / "a.png", b = dir / "b.png";
        fs::copy_file(L"artwork/screenshot.png", a);
        fs::copy_file(a, b);
        static auto replaceFile = [](const Path &path) {
            auto time = fs::last_write_time(path);
            Path backup = path.wstring() + L".old";
            fs::rename(path, backup);
            fs::copy_file(backup, path);
            fs::last_write_time(path, time);
        };
        app.preload = true;
        for (int i = 0; i < 60; ++i)
            app.open(i % 2 ? dir : Path{L"artwork"});
        if (!wait([&] { return !app.loading && app.pic && app.files.size() == 2 &&
                               app.loader.hasPreview(app.files[1], app.previewBounds()); }) ||
            app.files[0].path != a || app.files[1].path != b)
            return 168;
        replaceFile(b);
        auto hits = app.loader.cacheHits.load();
        app.action(Next);
        if (!wait([&] { return !app.loading; }) || !app.pic || app.pic->stamp != fileStamp(b) ||
            app.loader.cacheHits != hits)
            return 169;
        app.action(Prev);
        if (!wait([&] { return !app.loading; }) || !app.pic || app.loader.cacheHits != hits + 1)
            return 170;
        replaceFile(a);
        app.action(Actual);
        app.paint();
        if (!wait([&] { return !app.detailNotice.empty(); }) || app.tile)
            return 171;
        static bool refused = false;
        app.reportDeleteFailure = [](HWND) { refused = true; };
        app.confirmDelete = [](HWND, const Path &) { return true; };
        app.action(Recycle);
        if (!refused || !fs::exists(a))
            return 172;
        app.action(Refresh);
        if (!wait([&] { return !app.loading && app.files.size() == 2; }) || !app.pic ||
            app.pic->stamp != fileStamp(a) || !app.detailNotice.empty())
            return 173;
        // Replace a second time while the modal confirmation is open.
        fs::remove(a.wstring() + L".old");
        refused = false;
        app.confirmDelete = [](HWND, const Path &path) {
            replaceFile(path);
            return true;
        };
        app.action(Recycle);
        if (!refused || !fs::exists(a) || app.pic->stamp == fileStamp(a))
            return 175;
        DestroyWindow(hwnd);
        for (auto &path : {a, b}) {
            fs::remove(path);
            fs::remove(path.wstring() + L".old");
        }
        fs::remove(dir);
        std::cout << "Rapid opens, replacement, cache invalidation, zoom, deletion guard and refresh PASS" << std::endl;
        return 0;
    }
    if (preloadTest) {
        app.preload = true;
        app.open(argv[2]);
        if (!wait([&] { return !app.loading; }) || !app.pic || app.files.size() < 2)
            return 150;
        auto starts = app.loader.decodeStarts.load();
        for (size_t i = 0; i < app.files.size(); ++i) {
            auto previous = app.index;
            bool largeAnimation = app.pic->frames.size() > 1 && app.pic->size() > previewBudget;
            auto target = app.wrapped(1);
            std::cout << app.files[target].path.extension().string() << std::flush;
            if (!wait([&] { return app.loader.hasPreview(app.files[target], app.previewBounds(), app.rawMode); }) ||
                app.loader.prefetchedBytes() > 2 * previewBudget)
                return 151;
            auto hits = app.loader.cacheHits.load();
            app.action(Next);
            if (!wait([&] { return !app.loading; }) || !app.pic || app.displayedIndex != target ||
                app.loader.cacheHits != hits + 1 || app.loader.decodeStarts != starts ||
                app.pic->size() > previewBudget)
                return 152;
            if (i && largeAnimation && !app.loader.hasPreview(app.files[previous], app.previewBounds()))
                return 174;
            app.paint();
            if (app.pic->animationPreview) {
                std::cout << " cover" << std::flush;
                if (!wait([&] { return app.pic && !app.pic->animationPreview; }) || !app.message.empty())
                    return 153;
                app.paint();
            }
            if (app.pic->frames.size() > 1 && !wait([&] { return app.frame > 0; }))
                return 154;
            if (app.pic->hasTransparency) {
                if (!app.g.checker)
                    return 178;
                std::cout << " alpha";
            }
            if (cameraRaw(app.files[target].path))
                std::cout << (app.pic->rawSource == Image::RawSource::Decoded ? " RAW" : " preview");
            std::cout << " frames " << app.pic->frames.size() << " PASS" << std::endl;
        }
        DestroyWindow(hwnd);
        return 0;
    }
    if (rawModeTest) {
        using Source = Image::RawSource;
        app.preferences = app.preferences.parent_path() /
                          (L"raw-mode-" + std::to_wstring(GetCurrentProcessId()) + L".ini");
        if (fs::exists(app.preferences) || App::readRawMode(app.preferences) != RawMode::Preview)
            return 179;
        app.rawMode = App::readRawMode(app.preferences);
        app.preload = true;
        app.browsingArchive = isArchive(argv[2]);
        auto files = app.browsingArchive ? archiveImages(argv[2], {}) : folderImages(argv[2], {});
        std::erase_if(files, [](const ImageFile &f) { return !cameraRaw(f.path); });
        if (files.size() < 2)
            return 180;
        app.files = {files[0], files[1]};
        auto ready = [&](RawMode mode) {
            auto source = mode == RawMode::Preview ? Source::EmbeddedPreview : Source::Decoded;
            if (!wait([&] {
                return !app.loading && app.pic && app.displayedIndex == app.index &&
                       (!app.preload || app.loader.hasPreview(app.files[app.wrapped(1)], app.previewBounds(), mode));
            }) || app.rawMode != mode || app.pic->rawSource != source || App::readRawMode(app.preferences) != mode)
                return false;
            app.paint();
            bool preview = mode == RawMode::Preview;
            return app.selected(RawPreview) == preview && app.selected(RawHighQuality) != preview &&
                   app.infoLayout.badge == (preview ? L"预览" : L"RAW");
        };
        auto clickBadge = [&] {
            auto r = app.infoLayout.badgeRect(app.bottom() / app.dpi);
            LPARAM pt = MAKELPARAM(int((r.left + r.right) * app.dpi / 2), int((r.top + r.bottom) * app.dpi / 2));
            SendMessage(hwnd, WM_MOUSEMOVE, 0, pt);
            auto old = app.pic;
            if (app.hover != App::rawBadgeHit)
                return false;
            app.paint();
            SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, pt);
            SendMessage(hwnd, WM_LBUTTONUP, 0, pt);
            return app.loading && app.pic == old && !app.drag;
        };
        auto nextCached = [&](RawMode mode) {
            auto hits = app.loader.cacheHits.load();
            auto starts = app.loader.decodeStarts.load();
            app.action(Next);
            return ready(mode) && app.loader.cacheHits == hits + 1 && app.loader.decodeStarts == starts;
        };
        app.request();
        if (!ready(RawMode::Preview))
            return 181;
        app.action(Actual);
        app.action(Right);
        app.dx = 32;
        app.dy = -12;
        float viewWidth = app.iw() * app.z;
        if (!clickBadge() || !ready(RawMode::HighQuality) || app.fit || app.turns != 1 ||
            std::abs(app.iw() * app.z - viewWidth) > .1f || std::abs(app.dx - 32) > .1f)
            return 182;
        if (!nextCached(RawMode::HighQuality))
            return 183;
        app.action(InfoBasic);
        app.dpi = 1.5f;
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(260, 490));
        app.paint();
        if (app.infoLayout.second.empty() || !clickBadge() || !ready(RawMode::Preview) ||
            !nextCached(RawMode::Preview))
            return 184;
        app.action(RawHighQuality);
        app.action(RawPreview);
        app.action(RawHighQuality);
        if (!ready(RawMode::HighQuality) || !nextCached(RawMode::HighQuality))
            return 185;
        app.action(TogglePreload);
        app.action(RawPreview);
        if (!ready(RawMode::Preview) || app.loader.prefetchedBytes())
            return 186;
        if (!app.browsingArchive) {
            // Switching from a normal image should only replace its prefetched RAW.
            app.open(L"artwork/viewer.png");
            if (!wait([&] { return !app.loading && app.pic; }))
                return 187;
            app.scanner.cancel();
            app.files = {app.files[app.index], files[0]};
            app.index = app.displayedIndex = 0;
            auto still = app.pic;
            app.action(TogglePreload);
            if (!wait([&] { return app.loader.hasPreview(files[0], app.previewBounds(), RawMode::Preview); }))
                return 188;
            app.action(RawHighQuality);
            if (app.loading || app.pic != still ||
                !wait([&] { return app.loader.hasPreview(files[0], app.previewBounds(), RawMode::HighQuality); }) ||
                !nextCached(RawMode::HighQuality))
                return 189;
        }
        DestroyWindow(hwnd);
        fs::remove(app.preferences);
        std::cout << "RAW defaults, persistence, badge, zoom, settings, rapid switches and preload PASS" << std::endl;
        return 0;
    }
    if (rawWheel) {
        app.files = folderImages(argv[2], {});
        std::erase_if(app.files, [](const ImageFile &f) { return !cameraRaw(f.path); });
        if (app.files.size() < 4)
            return 143;
        app.preload = true;
        app.request();
        if (!wait([&] { return !app.loading && app.pic && app.loader.prefetchedBytes(); }))
            return 144;
        auto step = [&](int direction) {
            auto target = app.wrapped(direction);
            auto hits = app.loader.cacheHits.load();
            auto starts = app.loader.decodeStarts.load();
            auto start = std::chrono::steady_clock::now();
            SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, -direction * WHEEL_DELTA), 0);
            bool delayed = app.wheelDirection != 0;
            if (!wait([&] { return !app.loading; }) || !app.pic || app.displayedIndex != target)
                return false;
            app.paint();
            auto elapsed = std::chrono::steady_clock::now() - start;
            std::cout << app.files[target].path.extension().string() << " "
                      << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                      << " ms, debounce " << delayed << ", hits " << app.loader.cacheHits
                      << ", foreground decodes " << app.loader.decodeStarts << std::endl;
            return !delayed && app.loader.cacheHits == hits + 1 && app.loader.decodeStarts == starts &&
                   app.loader.prefetchedBytes() <= 2 * previewBudget;
        };
        auto warm = app.loader.prefetchStarts.load();
        if (!step(1) || !wait([&] { return app.loader.prefetchStarts > warm; }))
            return 145;
        Sleep(120);
        warm = app.loader.prefetchStarts.load();
        if (!step(1) || !wait([&] { return app.loader.prefetchStarts > warm; }))
            return 146;
        Sleep(80);
        warm = app.loader.prefetchStarts.load();
        if (!step(-1) || !wait([&] { return app.loader.prefetchStarts > warm; }))
            return 147;
        Sleep(150);
        if (!step(-1))
            return 148;
        DestroyWindow(hwnd);
        return 0;
    }
    if (archiveTest) {
        app.preload = true;
        app.open(argv[2]);
        if (!wait([&] { return !app.loading; }) || !app.browsingArchive)
            return 128;
        if (archiveError) {
            bool ok = !app.pic && !app.message.empty();
            if (ok && app.files.size() > 1) {
                auto error = app.message;
                auto ready = [&] { return app.loader.hasPreview(app.files[1], app.previewBounds()); };
                if (!wait(ready) || app.message != error || app.index != 0 || app.pic)
                    return 155;
                SendMessage(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
                if (app.loader.prefetchedBytes())
                    return 156;
                SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
                if (!wait(ready) || app.message != error)
                    return 157;
                auto hits = app.loader.cacheHits.load();
                app.action(Next);
                ok = wait([&] { return !app.loading; }) && app.pic && app.index == 1 &&
                     app.message.empty() && app.loader.cacheHits == hits + 1;
            }
            DestroyWindow(hwnd);
            return ok ? 0 : 136;
        }
        if (!app.pic || app.files.empty())
            return 137;
        ActionsMenu archiveMenu(app.colors, 96);
        app.populateMenu(archiveMenu);
        if (!menuTest(app, archiveMenu))
            return 198;
        static bool prompted;
        app.confirmDelete = [](HWND, const Path &) { prompted = true; return false; };
        app.action(Recycle);
        if (prompted)
            return 129;
        auto first = app.pic;
        for (size_t i = 0; i < app.files.size(); ++i) {
            if (app.index != i || !app.pic || !app.files[i].archive)
                return 130;
            app.paint();
            auto name = app.files[i].path.u8string();
            std::cout << reinterpret_cast<const char *>(name.c_str()) << " " << app.pic->sourceWidth()
                      << "x" << app.pic->sourceHeight() << " frames " << app.pic->frames.size() << std::endl;
            if (!i && app.files.size() > 1) {
                if (!wait([&] { return app.loader.prefetchedBytes() > 0; }))
                    return 131;
                auto starts = app.loader.decodeStarts.load();
                auto hits = app.loader.cacheHits.load();
                SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
                if (app.wheelDirection || app.loader.cacheHits != hits + 1 ||
                    !wait([&] { return !app.loading; }) || app.index != 1 || app.loader.decodeStarts != starts)
                    return 132;
                SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
                if (app.wheelDirection || app.loader.cacheHits != hits + 2 ||
                    !wait([&] { return !app.loading; }) || app.pic != first || app.loader.decodeStarts != starts)
                    return 133;
                app.preferences.clear();
                app.action(TogglePreload);
                if (app.loader.prefetchedBytes())
                    return 138;
                app.action(TogglePreload);
                // Scroll immediately, while the new preview may still be extracting.
                SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
                if (app.wheelDirection || !wait([&] { return !app.loading; }) || app.index != 1 || !app.pic)
                    return 139;
                app.action(Prev);
                if (!wait([&] { return !app.loading; }) || app.pic != first)
                    return 140;
            }
            app.action(Next);
            if (!wait([&] { return !app.loading; }))
                return 134;
        }
        if (app.index || !app.pic)
            return 135;
        if (app.files.size() > 1) {
            app.paint();
            app.action(SlideCurrent);
            app.slides.due = GetTickCount64();
            SendMessage(hwnd, WM_TIMER, Slideshow::advanceTimer, 0);
            if (!wait([&] { return !app.loading; }) || !app.pic || !app.slides.active || app.index != 1)
                return 165;
            auto member = app.files[app.index];
            app.action(Refresh);
            if (app.slides.active || !wait([&] { return !app.loading; }) || !app.pic || app.index != 1 ||
                app.files[1].path != member.path || app.files[1].entry != member.entry ||
                app.files[1].archive == member.archive)
                return 166;
        }
        DestroyWindow(hwnd);
        std::cout << "Archive browsing, cache hits, preload toggle, slideshow and refresh PASS" << std::endl;
        return 0;
    }
    if (wstring(argv[1]) == L"--raw-error") {
        auto folder = fs::temp_directory_path() / (L"MyPic-raw-" + std::to_wstring(GetCurrentProcessId()));
        if (!fs::create_directory(folder))
            return 123;
        auto file = folder / L"broken.NEF";
        std::ofstream(file, std::ios::binary) << "bad raw \xff\xd8\xff";
        app.open(folder);
        bool ok = wait([&] { return !app.loading && app.message.find(L"RAW") != wstring::npos; }) &&
                  !app.pic && app.files.size() == 1;
        DestroyWindow(hwnd);
        fs::remove(file);
        fs::remove(folder);
        if (!ok)
            return 124;
        std::cout << "RAW folder discovery and invalid file message PASS" << std::endl;
        return 0;
    }
    if (fs::is_regular_file(argv[1])) {
        auto start = GetTickCount64();
        app.open(argv[1]);
        while (!app.pic && GetTickCount64() - start < 5000) {
            MSG msg;
            while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
                DispatchMessage(&msg);
            Sleep(1);
        }
        if (!app.pic) {
            std::cerr << "No image after 5 seconds" << std::endl;
            std::quick_exit(10);
        }
        auto decoded = GetTickCount64();
        memory("decoded");
        app.paint();
        auto painted = GetTickCount64();
        memory("photo");
        if (cameraRaw(argv[1])) {
            auto preview = decode(argv[1], {}, {}, {480, 320}, true, nullptr, app.rawMode);
            if (preview->rawSource != app.pic->rawSource || preview->area != app.pic->fittedRegion({480, 320}) ||
                preview->size() > 480 * 320 * 4)
                return 122;
            std::cout << "RAW viewport prefetch PASS" << std::endl;
            // Compare a fitted view with the same pixels requested as a zoomed tile.
            auto w = preview->sourceWidth(), h = preview->sourceHeight();
            if (w >= 1024 && h >= 1024 && !(w % 4 || h % 4) &&
                std::max(w, h) <= 32768 && uint64_t(w) * h / 4 <= previewBudget) {
                SIZE bounds{LONG(preview->displayWidth() / 4), LONG(preview->displayHeight() / 4)};
                auto fit = decode(argv[1], {}, {}, bounds, false, nullptr, app.rawMode);
                if (fit->width != w / 4 || fit->height != h / 4)
                    return 125;
                Region box{w / 16 * 4, h / 16 * 4, 512, 512, 4};
                auto tile = decode(argv[1], {}, box, {}, false, fit.get(), app.rawMode);
                unsigned diff = 0;
                for (UINT y = 4; y < 124; ++y)
                    for (UINT x = 4; x < 124; ++x) {
                        auto a = ((box.y / 4 + y) * fit->width + box.x / 4 + x) * 4;
                        auto b = (y * tile->width + x) * 4;
                        for (int c = 0; c < 3; ++c)
                            diff += std::abs(fit->frames[0].pixels[a + c] - tile->frames[0].pixels[b + c]);
                    }
                // Allow rounding differences between the two WIC scalers.
                double meanError = diff / (120. * 120 * 3);
                std::cout << "RAW view difference " << meanError << std::endl;
                if (meanError > 2)
                    return 126;
            }
        }
        if (!popupTest(app, fs::absolute(argv[1])))
            return 75;
        if (app.preferences.parent_path().filename().wstring().starts_with(L"theme-check-") &&
            (app.themeIndex != 3 || app.wheelStep != 70))
            return 29;
        app.preferences.clear();
        app.setTheme(999);
        if (app.themeIndex != 0)
            return 25;
        for (UINT i = 0; i < std::size(themes); ++i) {
            app.action(Action(ThemeFirst + i));
            app.paint();
            if (app.themeIndex != i || app.colors.canvas != themes[i].canvas)
                return 26;
        }
        app.setTheme(0);
        std::cout << "Theme rendering PASS" << std::endl;
        if (app.loading || !app.message.empty())
            return 20;
        app.action(InfoAll);
        app.paint();
        float initial = app.bottom();
        auto expectedBadge = app.pic->rawSource == Image::RawSource::Decoded ? L"RAW"
                             : app.pic->rawSource == Image::RawSource::EmbeddedPreview ? L"预览"
                                                                                    : L"";
        if (app.infoLayout.badge != expectedBadge || cameraRaw(argv[1]) != !app.infoLayout.badge.empty())
            return 141;
        auto metadata = app.pic->metadata;
        app.pic->metadata = {L"ARW  24.45 MiB", L"ILCE-7M3", L"32 mm", L"f/4", L"1/50 s", L"ISO 400",
                             L"2018-03-13 16:38:13", wstring(200, L'W')};
        app.measureInfo(432);
        if (!app.infoLayout.compactText || app.infoLayout.firstWidth() > 408 ||
            app.infoLayout.secondWidth != 408 || !app.infoLayout.second.ends_with(wstring(200, L'W')))
            return 142;
        app.pic->metadata = std::move(metadata);
        app.infoLayout = {};
        app.action(InfoOff);
        app.paint();
        if (app.hasInfo() || app.bottom() <= initial)
            return 21;
        app.action(InfoBasic);
        app.paint();
        if (!app.hasInfo() || app.bottom() != initial || app.infoLayout.badge != expectedBadge ||
            !app.infoLayout.extra.empty() || !app.infoLayout.second.empty())
            return 22;
        app.action(InfoAll);
        std::cout << "Metadata modes, two-line overflow and badge PASS" << std::endl;
        std::cout << app.iw() << "x" << app.ih() << " EXIF " << app.pic->orientation << " load "
                  << decoded - start << " ms, first paint " << painted - decoded << " ms" << std::endl;
        std::cout << "preview " << app.pic->width << "x" << app.pic->height << " bytes " << app.pic->size()
                  << std::endl;
        for (auto &item : app.pic->metadata)
            std::wcout << item << L" | ";
        std::cout << std::endl;
        if (app.pic->area.step > 1) {
            auto detail = [&] {
                app.paint();
                auto end = GetTickCount64() + 4000;
                while (GetTickCount64() < end) {
                    MSG msg;
                    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
                        DispatchMessage(&msg);
                    if (app.tile && app.tile->area == app.wanted) {
                        app.paint();
                        auto r = app.tile->area;
                        std::cout << "tile " << r.x << "," << r.y << " " << r.w << "x" << r.h << " step "
                                  << r.step << " bytes " << app.tile->size() << std::endl;
                        return app.g.detail != nullptr &&
                               (app.tile->frames.empty() || (app.g.compact && app.tile.use_count() > 1));
                    }
                    Sleep(5);
                }
                return false;
            };
            app.action(Actual);
            if (!detail())
                return 12;
            memory("actual");
            SendMessage(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
            if (app.g.dc || app.tile || app.g.bitmap || app.g.detail)
                return 31;
            memory("minimized");
            SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
            if (!detail())
                return 30;
            // Compare interior pixels against a full decode only in this test.
            if (uint64_t(app.pic->sourceWidth()) * app.pic->sourceHeight() <= 25000000) {
                auto reference = decode(argv[1], {}, Region{0, 0, app.pic->sourceWidth(), app.pic->sourceHeight(), 1},
                                        {}, false, nullptr, app.rawMode);
                auto r = app.tile->area;
                auto crop = decode(argv[1], {}, r, {}, false, app.pic.get(), app.rawMode);
                for (UINT y = 16; y + 16 < r.h; y += 97)
                    for (UINT x = 16; x + 16 < r.w; x += 101)
                        if (memcmp(&reference->frames[0].pixels[((r.y + y) * reference->width + r.x + x) * 4],
                                   &crop->frames[0].pixels[(y * r.w + x) * 4], 4))
                            return 16;
            }
            app.dx = 300;
            app.dy = -210;
            app.action(Right);
            app.action(Mirror);
            if (!detail())
                return 13;
            app.zoom(.4f, app.W / 2, app.bottom() / 2);
            // The fitted preview may already cover 40% zoom on smaller photos.
            app.paint();
            if (app.z <= app.pic->previewScale() + 1.f / std::max(app.pic->sourceWidth(), app.pic->sourceHeight())
                    ? (app.wanted.w || app.tile || app.g.detail)
                    : !detail())
                return 14;
            app.action(Left);
            app.action(Fit);
            app.paint();
            if (app.tile || app.g.detail || app.wanted.w)
                return 15;
        }
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(432, 280));
        for (auto mode : {InfoAll, InfoBasic, InfoOff}) {
            app.action(mode);
            app.paint();
            for (int i = 0; i < buttonCount; ++i) {
                auto r = app.button(i);
                if (r.left < 0 || r.right > app.W / app.dpi ||
                    app.hit((r.left + r.right) * app.dpi / 2, (r.top + r.bottom) * app.dpi / 2) != i)
                    return 23;
            }
        }
        int pin = -1, borderButton = -1;
        for (int i = 0; i < buttonCount; ++i)
            if (buttons[i].action == PinWindow)
                pin = i;
            else if (buttons[i].action == ToggleBorderless)
                borderButton = i;
        if (pin < 0 || borderButton < 0 || app.pinned())
            return 94;
        auto clickButton = [&](int i) {
            auto r = app.button(i);
            SendMessage(hwnd, WM_LBUTTONDOWN, 0,
                        MAKELPARAM(int((r.left + r.right) * app.dpi / 2), int((r.top + r.bottom) * app.dpi / 2)));
        };
        for (bool expected : {true, false}) {
            clickButton(pin);
            app.paint();
            ActionsMenu menu(app.colors, 96);
            app.populateMenu(menu);
            auto state = GetMenuState(menu.root, PinWindow, MF_BYCOMMAND);
            if (app.pinned() != expected || state == UINT(-1) || bool(state & MF_CHECKED) != expected)
                return 95;
        }
        std::cout << "Compact layout and window pin PASS" << std::endl;
        auto matchesImage = [&] {
            return app.borderMode == BorderFollow &&
                   std::abs(app.W * app.ih() - app.H * app.iw()) <= std::max(app.iw(), app.ih());
        };
        clickButton(borderButton);
        if (!matchesImage())
            return 159;
        SendMessage(hwnd, WM_KEYDOWN, 'B', 0);
        SendMessage(hwnd, WM_KEYDOWN, 'B', 0);
        if (!matchesImage())
            return 160;
        app.action(BorderOff);
        std::cout << "Default borderless mode follows image via button and B PASS" << std::endl;
        app.action(BorderFixed);
        app.action(BorderOff);
        RECT before{}, after{}, canvas{};
        GetWindowRect(hwnd, &before);
        clickButton(borderButton);
        SendMessage(hwnd, WM_KEYDOWN, 'B', 1LL << 30);
        GetWindowRect(hwnd, &after);
        GetClientRect(hwnd, &canvas);
        if (app.borderMode != BorderFixed || !EqualRect(&before, &after) || app.bottom() != app.H ||
            canvas.right != after.right - after.left || canvas.bottom != after.bottom - after.top ||
            (GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CAPTION) || app.hit(app.W / 2, app.H - 30 * app.dpi) >= 0)
            return 96;
        app.paint();
        if (SendMessage(hwnd, WM_NCHITTEST, 0, MAKELPARAM(after.left + 1, after.top + 1)) != HTTOPLEFT)
            return 97;
        auto resizeFixed = [&](WPARAM edge, RECT target) {
            RECT proposed = target;
            SendMessage(hwnd, WM_SIZING, edge, LPARAM(&proposed));
            if (!EqualRect(&target, &proposed))
                return false;
            SetWindowPos(hwnd, nullptr, proposed.left, proposed.top, proposed.right - proposed.left,
                         proposed.bottom - proposed.top, SWP_NOZORDER | SWP_NOACTIVATE);
            SendMessage(hwnd, WM_EXITSIZEMOVE, 0, 0);
            RECT actual{};
            GetWindowRect(hwnd, &actual);
            return EqualRect(&actual, &target) != FALSE;
        };
        before.right -= 90;
        if (!resizeFixed(WMSZ_RIGHT, before))
            return 101;
        before.bottom -= 35;
        if (!resizeFixed(WMSZ_BOTTOM, before))
            return 110;
        before.right += 42;
        before.bottom -= 25;
        if (!resizeFixed(WMSZ_BOTTOMRIGHT, before))
            return 111;
        app.action(Right);
        GetWindowRect(hwnd, &after);
        if (!EqualRect(&before, &after))
            return 112;
        app.action(Left);
        std::cout << "Free resize and fixed window after rotation PASS" << std::endl;
        SendMessage(hwnd, WM_KEYDOWN, VK_F11, 0);
        if (!app.full)
            return 99;
        SendMessage(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
        GetWindowRect(hwnd, &after);
        if (app.full || !app.borderless() || !EqualRect(&before, &after) ||
            (GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CAPTION))
            return 100;
        SendMessage(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
        GetWindowRect(hwnd, &after);
        if (!IsWindow(hwnd) || app.borderless() || !EqualRect(&before, &after) || app.bottom() >= app.H ||
            !(GetWindowLongPtr(hwnd, GWL_STYLE) & WS_CAPTION))
            return 98;
        app.action(BorderFollow);
        if (!matchesImage())
            return 102;
        GetWindowRect(hwnd, &after);
        GetClientRect(hwnd, &canvas);
        for (auto edge : {WMSZ_TOPLEFT, WMSZ_TOPRIGHT, WMSZ_BOTTOMLEFT, WMSZ_BOTTOMRIGHT}) {
            bool left = edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT;
            bool top = edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT;
            LONG width = canvas.right, height = canvas.bottom;
            for (int step = 1; step <= 60; ++step) {
                RECT target = after;
                (left ? target.left : target.right) += left ? -step : step;
                (top ? target.top : target.bottom) += top ? -step / 4 : step / 4;
                RECT sized = target;
                SendMessage(hwnd, WM_SIZING, edge, LPARAM(&sized));
                if ((left ? sized.right != after.right : sized.left != after.left) ||
                    (top ? sized.bottom != after.bottom : sized.top != after.top) ||
                    sized.right - sized.left < width || sized.bottom - sized.top < height ||
                    std::abs((sized.right - sized.left) - (sized.bottom - sized.top) * app.imageRatio()) >
                        .51 * (1 + app.imageRatio()))
                    return 108;
                width = sized.right - sized.left;
                height = sized.bottom - sized.top;
                SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(width, height));
                SendMessage(hwnd, WM_SIZING, edge, LPARAM(&target));
                if (!EqualRect(&sized, &target))
                    return 109;
            }
            SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(canvas.right, canvas.bottom));
        }
        std::cout << "Stable sizing at all four corners PASS" << std::endl;
        app.action(Right);
        if (!matchesImage())
            return 103;
        app.action(Left);
        app.action(BorderOff);
        SendMessage(hwnd, WM_KEYDOWN, 'B', 0);
        if (!matchesImage())
            return 104;
        if (argc == 3) {
            app.open(argv[2]);
            if (!wait([&] { return !app.loading; }) || !app.pic || !matchesImage())
                return 105;
            app.action(BorderFixed);
            GetWindowRect(hwnd, &before);
            before.right += 37;
            if (!resizeFixed(WMSZ_RIGHT, before))
                return 113;
            app.open(argv[1]);
            if (!wait([&] { return !app.loading; }) || !app.pic)
                return 106;
            GetWindowRect(hwnd, &after);
            if (!EqualRect(&before, &after))
                return 107;
            std::cout << "Follow and fixed modes across images PASS" << std::endl;
        }
        app.action(BorderOff);
        std::cout << "Borderless modes, resizing, rotation and restore PASS" << std::endl;
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(2560, 1440));
        app.paint();
        if (!app.g.accelerated || !app.g.bitmap)
            return 32;
        auto device = app.g.dc;
        for (int width : {1590, 1630, 1590}) {
            SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(width, 1600));
            app.paint();
            if (app.g.dc.Get() != device.Get())
                return 174;
        }
        device.Reset();
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(900, 650));
        app.paint();
        if (!app.g.compact || !app.g.bitmap)
            return 33;
        std::cout << "Renderer switch PASS" << std::endl;
        DestroyWindow(hwnd);
        return app.g.bitmap ? 0 : 11;
    }
    if (wstring(argv[1]) == L"--recycle-test") {
        // Create an exclusive, disposable directory and three tiny GIFs.
        Path dir = app.preferences.parent_path() / L"recycle-fixtures";
        if (!fs::create_directory(dir))
            return 61;
        constexpr unsigned char gif[] = {'G', 'I', 'F', '8', '9', 'a', 1,   0,  1, 0, 128, 0,
                                         0,   0,   0,   0,   255, 255, 255, 44, 0, 0, 0,   0,
                                         1,   0,   1,   0,   0,   2,   2,   68, 1, 0, 59};
        for (auto name : {L"1.gif", L"2.gif", L"3.gif"})
            std::ofstream(dir / name, std::ios::binary)
                .write(reinterpret_cast<const char *>(gif), sizeof(gif));
        app.open(dir);
        if (!wait([&] { return app.pic && app.files.size() == 3; }))
            return 62;
        static int prompts = 0;
        app.reportDeleteFailure = [](HWND) {
            std::cerr << "Recycle failed" << std::endl;
            std::quick_exit(73);
        };
        app.confirmDelete = [](HWND, const Path &) {
            ++prompts;
            return false;
        };
        SendMessage(hwnd, WM_KEYDOWN, VK_DELETE, 1LL << 30);
        if (prompts)
            return 63;
        SendMessage(hwnd, WM_KEYDOWN, VK_DELETE, 0);
        if (prompts != 1 || !fs::exists(dir / L"1.gif"))
            return 64;
        int bin = -1;
        for (int i = 0; i < buttonCount; ++i) {
            if (buttons[i].action == Recycle)
                bin = i;
            if (buttons[i].action == Prev || buttons[i].action == Next || buttons[i].action == Open)
                return 65;
        }
        if (bin < 0)
            return 66;
        auto rect = app.button(bin);
        auto click = [&] {
            SendMessage(hwnd, WM_LBUTTONDOWN, 0,
                        MAKELPARAM(int((rect.left + rect.right) * app.dpi / 2),
                                   int((rect.top + rect.bottom) * app.dpi / 2)));
        };
        click();
        if (prompts != 2 || app.files.size() != 3 || !fs::exists(dir / L"1.gif"))
            return 67;
        static Path expected;
        app.confirmDelete = [](HWND, const Path &path) {
            ++prompts;
            return path == expected;
        };
        expected = dir / L"1.gif";
        app.paint();
        auto previous = app.pic;
        auto bitmap = app.g.bitmap;
        click();
        app.paint();
        if (!app.loading || !bitmap || app.pic != previous || app.g.bitmap.Get() != bitmap.Get())
            return 87;
        // Navigate back to the same slot before the decode message is processed.
        app.action(Next);
        app.action(Prev);
        if (!wait([&] { return !app.loading && app.pic && app.pic != previous && app.files.size() == 2; }) ||
            fs::exists(expected) ||
            app.files[app.index].path != dir / L"2.gif")
            return 68;
        app.action(Next);
        if (!wait([&] { return !app.loading && bool(app.pic); }))
            return 69;
        expected = dir / L"3.gif";
        app.paint();
        previous = app.pic;
        bitmap = app.g.bitmap;
        SendMessage(hwnd, WM_KEYDOWN, VK_DELETE, 0);
        app.paint();
        if (!app.loading || !bitmap || app.pic != previous || app.g.bitmap.Get() != bitmap.Get())
            return 88;
        if (!wait([&] { return !app.loading && app.pic && app.pic != previous && app.files.size() == 1; }) ||
            fs::exists(expected) || app.index != 0)
            return 70;
        expected = dir / L"2.gif";
        click();
        if (!app.files.empty() || app.pic || app.loading || fs::exists(expected) || prompts != 5)
            return 71;
        SendMessage(hwnd, WM_KEYDOWN, VK_DELETE, 0);
        if (prompts != 5)
            return 72;
        std::cout << "Delete button/key, cancel, recycle, retained frames and navigation PASS" << std::endl;
        DestroyWindow(hwnd);
        return 0;
    }
    if (fs::exists(Path(argv[1]) / L"01.jpg")) {
        auto settle = [&](int ms) {
            auto until = GetTickCount64() + ms;
            return wait([&] { return GetTickCount64() >= until; });
        };
        SetWindowPos(hwnd, nullptr, 0, 0, 1500, 1000, SWP_NOZORDER | SWP_NOMOVE);
        GetClientRect(hwnd, &client);
        SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
        app.open(Path(argv[1]) / L"01.jpg");
        if (!wait([&] { return app.pic && app.files.size() >= 6; }))
            return 40;
        app.preferences.clear();
        auto preloadChecked = [&] { return app.selected(TogglePreload); };
        auto bounds = app.previewBounds();
        auto fits = [&] {
            return app.pic && app.pic->size() <= previewBudget &&
                   (app.pic->orientation >= 5 ? app.pic->height <= UINT(bounds.cx) && app.pic->width <= UINT(bounds.cy)
                                              : app.pic->width <= UINT(bounds.cx) && app.pic->height <= UINT(bounds.cy));
        };
        if (!app.preload || !preloadChecked() || !fits() ||
            !wait([&] { return app.loader.prefetchedBytes() != 0; }))
            return 114;
        auto firstView = app.pic;
        auto hits = app.loader.cacheHits.load();
        settle(1100);
        app.action(Next);
        if (!wait([&] { return !app.loading; }) || !fits() || app.loader.cacheHits != hits + 1)
            return 115;
        app.action(Prev);
        if (!wait([&] { return !app.loading; }) || app.pic != firstView || app.loader.cacheHits != hits + 2)
            return 116;
        firstView.reset();
        app.action(TogglePreload);
        if (app.preload || preloadChecked() || app.loader.prefetchedBytes())
            return 117;
        app.action(Next);
        if (!wait([&] { return !app.loading; }) || !fits() || app.loader.prefetchedBytes() ||
            app.loader.cacheHits != hits + 2)
            return 118;
        app.action(Prev);
        if (!wait([&] { return !app.loading; }) || !fits())
            return 119;
        app.action(TogglePreload);
        if (!preloadChecked() || !wait([&] { return app.loader.prefetchedBytes() != 0; }))
            return 120;
        std::cout << "Initial preload, forward/back reuse and toggle PASS " << app.pic->width << "x"
                  << app.pic->height << " for " << bounds.cx << "x" << bounds.cy << std::endl;
        SetWindowPos(hwnd, nullptr, 0, 0, 800, 600, SWP_NOZORDER | SWP_NOMOVE);
        bounds = app.previewBounds();
        app.paint();
        if (!wait([&] { return app.pic->area == app.pic->fittedRegion(bounds); }) || !fits())
            return 121;
        settle(250);
        if (!wait([&] { return app.loader.prefetchedBytes() != 0; }))
            return 122;
        hits = app.loader.cacheHits.load();
        app.action(Next);
        if (!wait([&] { return !app.loading; }) || !fits() || app.loader.cacheHits != hits + 1)
            return 123;
        app.action(Prev);
        if (!wait([&] { return !app.loading; }) || !fits() || app.loader.cacheHits != hits + 2)
            return 124;
        SendMessage(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
        if (app.loader.prefetchedBytes())
            return 125;
        SetWindowPos(hwnd, nullptr, 0, 0, 1500, 1000, SWP_NOZORDER | SWP_NOMOVE);
        std::cout << "Resize, cached navigation and minimize PASS" << std::endl;
        app.paint();
        memory("first");
        std::cout << "shared bitmap " << app.g.sharedStill << std::endl;
        auto cpu = cpuUs();
        for (int i = 0; i < 200; ++i) {
            auto r = app.button(i % buttonCount);
            SendMessage(hwnd, WM_MOUSEMOVE, 0,
                        MAKELPARAM(int((r.left + 5) * app.dpi), int((r.top + 5) * app.dpi)));
            auto dirty = app.controlsRect();
            app.paint(&dirty);
        }
        std::cout << "hover CPU us " << cpuUs() - cpu << std::endl;
        cpu = cpuUs();
        for (int pass = 0; pass < 4; ++pass) {
            for (size_t i = 1; i < app.files.size(); ++i) {
                app.action(pass % 2 ? Prev : Next);
                if (!wait([&] { return !app.loading && bool(app.pic); }))
                    return 41;
                app.paint();
                settle(130);
            }
            memory("pass");
        }
        std::cout << "browse CPU us " << cpuUs() - cpu << std::endl;
        settle(3300);
        memory("idle");
        app.action(Next);
        if (!wait([&] { return !app.loading && bool(app.pic); }))
            return 42;
        app.action(Next);
        if (!wait([&] { return !app.loading && bool(app.pic); }))
            return 43;
        app.paint();
        settle(500);
        memory("middle active");
        std::cout << "prefetch bytes " << app.loader.prefetchedBytes() << std::endl;
        if (app.loader.prefetchedBytes() > 2 * previewBudget)
            return 44;
        settle(2500);
        memory("middle idle");
        if (app.loader.prefetchedBytes() > 2 * previewBudget)
            return 45;
        std::cout << "Bounded idle cache PASS" << std::endl;
        cpu = cpuUs();
        auto initial = app.index;
        auto shown = app.displayedIndex;
        auto oldImage = app.pic;
        auto oldBitmap = app.g.bitmap;
        auto starts = app.loader.decodeStarts.load();
        constexpr int ticks = 31;
        for (int i = 0; i < ticks; ++i) {
            SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(-WHEEL_DELTA)), 0);
            settle(20);
            // The first detent may show the ready preview immediately. Coalesce
            // the rest of the burst without starting intermediate decodes.
            if (!i && !app.loading && app.pic && app.index == (initial + 1) % app.files.size() &&
                app.displayedIndex == app.index && app.loader.decodeStarts == starts) {
                app.paint();
                shown = app.displayedIndex;
                oldImage = app.pic;
                oldBitmap = app.g.bitmap;
                continue;
            }
            if (!app.loading || app.pic != oldImage || app.g.bitmap.Get() != oldBitmap.Get() ||
                app.displayedIndex != shown || app.loader.decodeStarts != starts)
                return 84;
        }
        if (!wait([&] { return !app.loading; }) || !app.pic ||
            app.index != (initial + ticks) % app.files.size() || app.displayedIndex != app.index)
            return 83;
        app.paint();
        settle(350);
        std::cout << "31 wheel ticks, decode starts " << app.loader.decodeStarts - starts << std::endl;
        if (app.loader.decodeStarts > starts + 1)
            return 85;
        std::cout << "rapid CPU us " << cpuUs() - cpu << std::endl;
        DestroyWindow(hwnd);
        return 0;
    }
    auto dropPath = [&](const Path &input) {
        auto path = fs::absolute(input).wstring();
        auto handle = GlobalAlloc(GHND, sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t));
        auto drop = static_cast<DROPFILES *>(GlobalLock(handle));
        if (!drop)
            throw E_OUTOFMEMORY;
        drop->pFiles = sizeof(DROPFILES);
        drop->fWide = TRUE;
        memcpy(drop + 1, path.c_str(), path.size() * sizeof(wchar_t));
        GlobalUnlock(handle);
        SendMessage(hwnd, WM_DROPFILES, reinterpret_cast<WPARAM>(handle), 0);
    };
    Path folder(argv[1]);
    dropPath(folder);
    if (!wait([&] { return !app.loading; }) || !app.pic || app.files.size() != 5 || app.index != 0 ||
        app.files.front().path.filename() != L"1.jpg" || app.files[1].path.filename() != L"2.webp")
        return 58;
    app.paint();
    dropPath(folder / L"10.png");
    if (!wait([&] { return app.pic && app.files.size() == 5; }) || app.index != 2)
        return 59;
    app.open(app.preferences.parent_path());
    if (!wait([&] { return !app.loading; }) || app.pic || !app.files.empty() || app.message.empty())
        return 60;
    app.open(folder);
    app.open(folder / L"1.jpg");
    std::cout << "File/folder drops and empty directory PASS" << std::endl;
    auto animation = decode(Path(argv[1]) / L"11.gif", {}, {}, {640, 480}, true);
    if (animation->frames.size() != 2 || animation->size() > previewBudget)
        return 34;
    if (!wait([&] { return app.pic && app.files.size() == 5; }))
        return 3;
    try {
        auto wheel = [&](int delta, WORD modifiers = 0) {
            POINT p{client.right / 2, client.bottom / 2};
            ClientToScreen(hwnd, &p);
            SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(modifiers, WORD(delta)), MAKELPARAM(p.x, p.y));
        };
        float original = app.z;
        app.preferences.clear();
        app.action(ZoomCtrlWheel);
        app.action(ZoomWindowFixed);
        for (UINT step : {0u, 1u, 25u, 37u, 100u}) {
            app.setWheelStep(step);
            wheel(120, MK_CONTROL);
            if (app.index != 0 || std::abs(app.z / original - (1.f + step / 100.f)) > 0.00001f || (!step && !app.fit))
                return 46;
            wheel(-120, MK_CONTROL);
            if (app.index != 0 || std::abs(app.z / original - 1.f) > 0.00001f)
                return 57;
        }
        app.action(ZoomWheel);
        wheel(120);
        if (app.index || std::abs(app.z / original - 2.f) > .00001f)
            return 89;
        wheel(-120);
        app.action(ZoomCtrlWheel);
        std::cout << "0-100% wheel steps and both zoom bindings PASS" << std::endl;
        wheel(-60);
        if (app.index != 0)
            return 47;
        app.paint();
        auto previous = app.pic;
        auto previousBitmap = app.g.bitmap;
        wheel(-60);
        app.paint();
        if (!previous || !previousBitmap || app.pic != previous ||
            app.g.bitmap.Get() != previousBitmap.Get() || app.displayedIndex != 0 || !app.loading)
            return 86;
        if (!wait([&] { return !app.loading; }) || app.index != 1 || app.boundaryUntil)
            return 48;
        wheel(120);
        if (!wait([&] { return !app.loading; }) || app.index != 0 || !app.boundaryUntil)
            return 49;
        app.paint();
        wheel(120);
        if (!wait([&] { return !app.loading; }) || app.index != 4 || !app.boundaryUntil)
            return 50;
        app.paint();
        wheel(-120);
        if (!wait([&] { return !app.loading; }) || app.index != 0 || !app.boundaryUntil)
            return 51;
        if (!wait([&] { return !app.boundaryUntil; }))
            return 52;
        SendMessage(hwnd, WM_KEYDOWN, VK_LEFT, 0);
        if (app.index != 4)
            return 53;
        app.action(Next);
        if (!wait([&] { return !app.loading; }) || app.index != 0)
            return 54;
        std::cout << "Wheel zoom, loop and timed boundary notices PASS" << std::endl;
        app.paint();
        previous = app.pic;
        previousBitmap = app.g.bitmap;
        auto starts = app.loader.decodeStarts.load();
        wheel(-120);
        wheel(120);
        if (!wait([&] { return !app.loading; }) || app.pic != previous ||
            app.g.bitmap.Get() != previousBitmap.Get() || app.loader.decodeStarts != starts)
            return 87;
        for (auto name : {L"1.jpg", L"2.webp", L"10.png", L"11.gif"}) {
            if (!wait([&] { return !app.loading && bool(app.pic); }) ||
                app.files[app.index].path.filename() != name)
                return 4;
            std::wcout << name << L" " << app.pic->width << L"x" << app.pic->height << L" frames "
                       << app.pic->frames.size() << std::endl;
            app.paint();
            if (!app.g.bitmap)
                return 5;
            app.action(Right);
            app.action(Mirror);
            app.action(Plus);
            app.paint();
            if (app.index == 3 && (app.pic->frames.size() != 2 || !wait([&] { return app.frame == 1; })))
                return 6;
            app.action(Next);
        }
        if (!wait([&] { return app.message.find(L"无法") != wstring::npos; }))
            return 7;
        auto error = app.message;
        if (!wait([&] { return app.loader.hasPreview(app.files.front(), app.previewBounds()); }) ||
            !app.loader.hasPreview(app.files[3], app.previewBounds()) || app.pic || app.message != error)
            return 158;
        auto hits = app.loader.cacheHits.load();
        wheel(-120);
        if (app.message != error || !wait([&] { return !app.loading; }) || !app.pic || app.index != 0 ||
            !app.message.empty() || app.loader.cacheHits != hits + 1)
            return 88;
        std::cout << "Failed image retains previous and preloads next PASS" << std::endl;
        for (int i = 0; i < 30; i++) {
            app.action(Prev);
            app.action(Next);
        }
        SendMessage(hwnd, WM_KEYDOWN, VK_HOME, 0);
        if (!wait([&] { return !app.loading && bool(app.pic); }) || app.index != 0)
            return 8;
        app.paint();
        std::cout << "PASS" << std::endl;
    } catch (HRESULT hr) {
        std::cout << "Render failed " << std::hex << hr << std::endl;
        return 9;
    }
    DestroyWindow(hwnd);
    return 0;
}
