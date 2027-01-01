#include "main.cpp"
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <psapi.h>
#include <webp/demux.h>
static bool associationsTest() {
    std::map<wstring, wstring> values;
    auto write = [&](const wstring &key, LPCWSTR name, const wstring &value) {
        values[key + L"|" + name] = value;
        return ERROR_SUCCESS;
    };
    for (wstring path : {L"C:\\old\\MyPic.exe", L"D:\\图片 目录\\MyPic.exe"}) {
        if (registerViewer(path, write) || values.size() != 8 + 5 * std::size(associationExtensions))
            return false;
        auto command = L"\"" + path + L"\" \"%1\"";
        if (values[L"Software\\Classes\\MyPic.Image\\shell|"] != L"open" ||
            values[L"Software\\Classes\\MyPic.Image\\shell\\open\\command|"] != command ||
            values[L"Software\\RegisteredApplications|MyPic"] != L"Software\\MyPic\\Capabilities")
            return false;
        for (wstring ext : associationExtensions) {
            auto verb = L"Software\\Classes\\SystemFileAssociations\\" + ext + L"\\shell\\MyPic.Open";
            if (values[L"Software\\MyPic\\Capabilities\\FileAssociations|" + ext] != L"MyPic.Image" ||
                values[verb + L"|"] != L"用 MyPic 打开" || values[verb + L"\\command|"] != command ||
                values[verb + L"|Icon"] != L"\"" + path + L"\",0" ||
                !values.contains(L"Software\\Classes\\" + ext + L"\\OpenWithProgids|MyPic.Image"))
                return false;
        }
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
        if (!name) {
            if (!key.ends_with(L"\\shell\\MyPic.Open"))
                return ERROR_ACCESS_DENIED;
            auto count = std::erase_if(values, [&](const auto &value) {
                return value.first.starts_with(key + L"|") || value.first.starts_with(key + L"\\");
            });
            return count ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
        }
        return values.erase(key + L"|" + name) ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
    };
    // Opening an archive and changing its Windows association are separate.
    // Keep an existing archive manager and previously registered ZIP untouched.
    const auto filter = App::openFilter();
    const wstring patterns = L";" + wstring(filter + wcslen(filter) + 1) + L";";
    const wstring capabilities = wstring(associationKey) + L"|";
    values[classes + L".zip|"] = L"ArchiveManager.ZIP";
    values[capabilities + L".zip"] = L"MyPic.Image";
    for (wstring ext : archiveExtensions) {
        bool comic = ext == L".cbz" || ext == L".cb7" || ext == L".cbr";
        bool selectable = std::find(formatExtensions.begin(), formatExtensions.end(), ext) != formatExtensions.end();
        if (selectable != comic || !isArchive(L"sample" + ext) || patterns.find(L";*" + ext + L";") == wstring::npos)
            return false;
    }
    auto previous = registeredFormats(namedRead);
    AssociationSelection selected{};
    for (size_t i = 0; i < formatExtensions.size(); ++i) {
        wstring ext = formatExtensions[i];
        selected[i] = ext == L".png" || ext == L".nef" || ext == L".svg" || ext == L".cbz" ||
                      ext == L".cb7" || ext == L".cbr";
    }
    auto otherVerb = classes + L"SystemFileAssociations\\.png\\shell\\Other.Open\\command|";
    values[otherVerb] = L"Other";
    failed.clear();
    if (applyFormats(L"test", previous, selected, namedRead, write, erase, failed) ||
        !failed.empty() || registeredFormats(namedRead) != selected || values[classes + L".jpg|"] != L"other" ||
        values[classes + L".gif|"] != L"" || !values.contains(classes + L".gif|") ||
        values.contains(classes + L".tiff|") || values.contains(backup + L".jpg") ||
        values[classes + L".svg|"] != L"MyPic.Image" || values[classes + L".cbz|"] != L"MyPic.Image" ||
        values[classes + L".cb7|"] != L"MyPic.Image" || values[classes + L".cbr|"] != L"MyPic.Image" ||
        values[classes + L".zip|"] != L"ArchiveManager.ZIP" || values[capabilities + L".zip"] != L"MyPic.Image" ||
        values[classes + L".psd|"] != L"Photoshop.Image" || values[classes + L".ai|"] != L"Illustrator.Artwork")
        return false;
    // A portable install can move and older versions lack the context verb.
    erase(viewerVerbKey(L".png"), nullptr);
    if (applyFormats(L"D:\\My Pic\\MyPic.exe", selected, selected, namedRead, write, erase, failed) ||
        values[backup + L".png"] != L"=png" || values[otherVerb] != L"Other")
        return false;
    for (size_t i = 0; i < formatExtensions.size(); ++i) {
        auto verb = viewerVerbKey(formatExtensions[i]);
        if (values.contains(verb + L"|") != selected[i] ||
            values.contains(verb + L"|Icon") != selected[i] ||
            values.contains(verb + L"\\command|") != selected[i] ||
            (selected[i] && values[verb + L"\\command|"] != L"\"D:\\My Pic\\MyPic.exe\" \"%1\""))
            return false;
    }
    if (applyFormats(L"test", selected, {}, namedRead, write, erase, failed) ||
        registeredFormats(namedRead) != AssociationSelection{} || values[classes + L".svg|"] != L"Existing.Svg" ||
        values[classes + L".png|"] != L"png" || values.contains(classes + L".cbz|") ||
        values.contains(classes + L".nef\\OpenWithProgids|MyPic.Image") || values[otherVerb] != L"Other")
        return false;
    for (const auto &[key, value] : values)
        if (key.find(L"\\shell\\MyPic.Open") != wstring::npos || key.find(L"UserChoice") != wstring::npos)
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
    if (registerViewer(L"test", [](auto &&...) { return ERROR_ACCESS_DENIED; }) != ERROR_ACCESS_DENIED)
        return false;
    std::cout << "Image and comic associations, read-only archive support, reapply and restore PASS" << std::endl;
    return true;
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
                bool preference = (id >= SetDefaults && id <= RawHighQuality) || (id >= InfoAll && id <= EscCloseWindow) ||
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
           seen[Pause] == (browsing && app.animated()) && seen[PreviousFrame] == seen[Pause] &&
           seen[NextFrame] == seen[Pause] && seen[RateFirst] == seen[Pause] && seen[RateLast] == seen[Pause];
}
// Sample the real offscreen client at paint boundaries, including the period
// between background erasure and owner draw. A final WM_PRINT misses flashes.
struct SettingsTabProbe {
    SettingsDialog &panel;
    UiSurface first, second;
    UiSurface *last = &first, *next = &second;
    bool watching = false, ok = true;
    int changes = 0;
    explicit SettingsTabProbe(SettingsDialog &p) : panel(p) {
        RECT r{};
        GetClientRect(p.win, &r);
        ok = first.create(r.right, r.bottom) && second.create(r.right, r.bottom) &&
             SetWindowSubclass(p.win, observe, 1, DWORD_PTR(this));
        for (auto &b : p.buttons)
            ok = ok && SetWindowSubclass(b.window, observe, 1, DWORD_PTR(this));
    }
    ~SettingsTabProbe() {
        RemoveWindowSubclass(panel.win, observe, 1);
        for (auto &b : panel.buttons)
            RemoveWindowSubclass(b.window, observe, 1);
    }
    bool capture(UiSurface &frame) const {
        HDC dc = GetDCEx(panel.win, nullptr, DCX_CACHE);
        if (!dc)
            return false;
        bool copied = BitBlt(frame.dc, 0, 0, frame.width, frame.height, dc, 0, 0, SRCCOPY);
        ReleaseDC(panel.win, dc);
        GdiFlush();
        return copied;
    }
    void sample() {
        if (!ok || !capture(*next)) {
            ok = false;
            return;
        }
        // Hover and focus can legitimately change in the tab strip.
        for (int i = panel.ui->px(40) * last->width; i < last->width * last->height; ++i)
            if ((last->pixels[i] ^ next->pixels[i]) & 0xffffff) {
                ++changes;
                break;
            }
        std::swap(last, next);
    }
    static LRESULT CALLBACK observe(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
        auto &probe = *reinterpret_cast<SettingsTabProbe *>(data);
        bool paint = probe.watching && (msg == WM_ERASEBKGND || msg == WM_PAINT || msg == WM_DRAWITEM);
        if (paint)
            probe.sample();
        auto result = DefSubclassProc(w, msg, wp, lp);
        if (paint)
            probe.sample();
        return result;
    }
};

static bool settingsTabFrames(SettingsDialog &panel) {
    using D = SettingsDialog;
    HWND dlg = panel.win;
    SettingsTabProbe probe(panel);
    RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    for (auto [page, key] : {std::pair{D::Browsing, 0}, {D::Zoom, VK_RIGHT}, {D::Playback, 0},
                             {D::System, 0}, {D::Appearance, VK_RIGHT}, {D::System, VK_LEFT}, {D::System, 0}}) {
        HWND tab = GetDlgItem(dlg, D::tabId + page);
        int expected = page != panel.page;
        if (!probe.ok || !probe.capture(*probe.last))
            return false;
        probe.changes = 0;
        probe.watching = true;
        if (key) {
            MSG msg{GetFocus(), WM_KEYDOWN, WPARAM(key)};
            if (!panel.translate(msg))
                return false;
        } else {
            SendMessage(dlg, WM_SETCURSOR, WPARAM(tab), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
            RedrawWindow(dlg, nullptr, nullptr, RDW_ALLCHILDREN | RDW_UPDATENOW);
            LPARAM point = MAKELPARAM(panel.ui->px(35), panel.ui->px(16));
            SendMessage(tab, WM_LBUTTONDOWN, MK_LBUTTON, point);
            probe.sample();
            SendMessage(tab, WM_LBUTTONUP, 0, point);
            if (panel.hot != tab)
                return false;
        }
        probe.sample();
        // Drain only work queued by the switch before forcing a reference repaint.
        RedrawWindow(dlg, nullptr, nullptr, RDW_ALLCHILDREN | RDW_UPDATENOW);
        probe.sample();
        probe.watching = false;
        if (!probe.ok || panel.page != page || GetFocus() != tab)
            return false;
        if (probe.changes != expected) {
            std::cerr << "Settings tab " << page << " at " << panel.ui->dpi << " DPI: "
                      << probe.changes << " content changes, expected " << expected << "\n";
            return false;
        }
        for (auto &b : panel.buttons)
            if (bool(IsWindowVisible(b.window)) != (b.page < 0 || b.page == page))
                return false;
        auto &first = *probe.last, &repainted = *probe.next;
        RedrawWindow(dlg, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        if (!probe.capture(repainted))
            return false;
        int different = 0;
        for (int p = 0; p < first.width * first.height; ++p)
            different += ((first.pixels[p] ^ repainted.pixels[p]) & 0xffffff) != 0;
        if (different) {
            std::cerr << "Settings tab " << page << " at " << panel.ui->dpi << " DPI: "
                      << different << " pixels changed on repaint\n";
            return false;
        }
        // The active tab underline must be part of the captured frame.
        auto &s = *panel.ui;
        if (GetPixel(first.dc, s.px(8 + page * 88 + 44), s.px(38)) != nativeColor(s.c.accent))
            return false;
    }
    return true;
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
    for (auto [first, last] : {std::pair{SetDefaults, RawHighQuality}, {InfoAll, EscCloseWindow},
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
        UiSurface measure;
        if (!measure.create(1, 1))
            return fail(__LINE__);
        SelectObject(measure.dc, panel.ui->captionFont);
        for (auto label : D::otherArchives) {
            SIZE extent{};
            if (!GetTextExtentPoint32W(measure.dc, label, int(wcslen(label)), &extent) ||
                extent.cx > panel.ui->px(465 - 122) || extent.cy > panel.ui->px(D::archiveLine)) {
                std::cerr << "Archive text at " << dpi << " DPI needs " << extent.cx << "x" << extent.cy << std::endl;
                return fail(__LINE__);
            }
        }
        std::vector<RECT> systemControls;
        for (const auto &b : panel.buttons) {
            RECT r{};
            GetWindowRect(b.window, &r);
            MapWindowPoints(nullptr, dlg, reinterpret_cast<POINT *>(&r), 2);
            if (b.page == D::System && GetDlgCtrlID(b.window) != D::control(SetDefaults)) {
                RECT overlap{};
                for (const auto &other : systemControls)
                    if (IntersectRect(&overlap, &r, &other))
                        return fail(__LINE__);
                systemControls.push_back(r);
                wchar_t text[64]{};
                int length = GetWindowTextW(b.window, text, int(std::size(text)));
                SIZE extent{};
                if (!length || !GetTextExtentPoint32W(measure.dc, text, length, &extent) ||
                    r.bottom > panel.ui->px(D::archiveTop - 2) || extent.cx > r.right - r.left || extent.cy > r.bottom - r.top) {
                    std::cerr << "Format control " << GetDlgCtrlID(b.window) << " at " << dpi << " DPI needs "
                              << extent.cx << "x" << extent.cy << ", available " << r.right - r.left << "x"
                              << r.bottom - r.top << "\n";
                    return fail(__LINE__);
                }
            }
            if (IsRectEmpty(&r) || r.left < 0 || r.top < 0 || r.right > client.right || r.bottom > client.bottom) {
                std::cerr << "scale " << dpi << " control " << GetDlgCtrlID(b.window) << " at " << r.left
                          << "," << r.top << "-" << r.right << "," << r.bottom << " inside "
                          << client.right << "x" << client.bottom << " actual DPI " << GetDpiForWindow(dlg) << "\n";
                return fail(__LINE__);
            }
        }
        if (!settingsTabFrames(panel))
            return fail(__LINE__);
    }
    auto click = [&](int id) {
        auto child = GetDlgItem(panel.win, id);
        if (!child || !IsWindowVisible(child))
            return false;
        SendMessage(child, BM_CLICK, 0, 0);
        return true;
    };
    auto choose = [&](Action action) { return click(D::control(action)) && app.selected(action); };
    // Do not invoke the Windows file association command in a UI test.
    auto apply = GetDlgItem(dlg, D::control(SetDefaults));
    panel.original = panel.formats = panel.defaults = {};
    panel.refresh();
    if (!IsWindowVisible(apply) || IsWindowEnabled(apply))
        return fail(__LINE__);
    panel.original[0] = panel.formats[0] = true;
    panel.refresh();
    if (!IsWindowEnabled(apply) || !panel.formatHint().starts_with(L"1 项待确认") ||
        panel.formatHint().find(L"选择其他应用 → MyPic → 始终") == wstring::npos)
        return fail(__LINE__);
    panel.defaults[0] = true;
    if (panel.formatHint().find(L"双击") == wstring::npos || !click(D::formatId) ||
        !IsWindowEnabled(apply) || !panel.formatHint().starts_with(L"点击「应用」"))
        return fail(__LINE__);
    panel.original = {};
    if (panel.formatHint().find(L"未选格式") == wstring::npos)
        return fail(__LINE__);
    panel.defaults = {};
    panel.refresh();
    for (int i = 0; i < int(formatExtensions.size()); ++i) {
        auto expected = panel.original;
        expected[i] = true;
        if (!click(D::formatId + i) || panel.formats != expected || !IsWindowEnabled(apply) ||
            !click(D::formatId + i) || panel.formats != panel.original || IsWindowEnabled(apply))
            return fail(__LINE__);
    }
    // Only comics have buttons. Other archive names are painted as text.
    auto buttonId = [&](const wstring &label) {
        for (int i = 0; i < int(formatExtensions.size()); ++i) {
            wchar_t text[64]{};
            GetDlgItemTextW(dlg, D::formatId + i, text, int(std::size(text)));
            if (label == text)
                return D::formatId + i;
        }
        return 0;
    };
    int cbz = buttonId(L"CBZ");
    if (std::size(D::groups) != 4 || wstring(D::groups[3].title) != L"漫画压缩包" ||
        D::groupEnd(3) - D::groups[3].first != 3 || !cbz || !buttonId(L"CB7") || !buttonId(L"CBR") ||
        buttonId(L"ZIP") || buttonId(L"GZ / TGZ / TAR.GZ") || GetDlgItem(dlg, D::formatId + int(formatExtensions.size())))
        return fail(__LINE__);
    for (auto ext : archiveExtensions) {
        wstring name(ext + 1);
        CharUpperBuffW(name.data(), DWORD(name.size()));
        if (buttonId(name))
            continue;
        if (std::none_of(std::begin(D::otherArchives), std::end(D::otherArchives),
                         [&](LPCWSTR line) { return wstring(line).find(name) != wstring::npos; }))
            return fail(__LINE__);
    }
    panel.defaults[cbz - D::formatId] = true;
    panel.refresh();
    auto button = GetDlgItem(dlg, cbz);
    UpdateWindow(button);
    RECT bounds{};
    GetClientRect(button, &bounds);
    HDC dc = GetDC(button);
    auto color = GetPixel(dc, bounds.right - 2 * panel.ui->px(2), panel.ui->px(4));
    ReleaseDC(button, dc);
    if (color != nativeColor(panel.ui->c.accent) || !click(cbz) || panel.selectedInGroup(3) != 1 ||
        !click(cbz) || panel.formats != panel.original)
        return fail(__LINE__);
    panel.defaults = {};
    panel.refresh();
    for (size_t g = 0; g < std::size(D::groups); ++g) {
        int select = D::groupId + 2 * int(g);
        auto expected = panel.original;
        size_t end = g + 1 < std::size(D::groups) ? D::groups[g + 1].first : formatExtensions.size();
        for (bool all : {true, false}) {
            std::fill(expected.begin() + D::groups[g].first, expected.begin() + end, all);
            if (!click(select + !all) || panel.formats != expected ||
                panel.selectedInGroup(g) != (all ? D::groupEnd(g) - D::groups[g].first : 0) ||
                bool(IsWindowEnabled(apply)) != (expected != panel.original))
                return fail(__LINE__);
        }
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
    if (!app.selected(EscRestoreBorder) || app.selected(EscCloseWindow) || !choose(EscCloseWindow) ||
        app.selected(EscRestoreBorder) || !choose(EscRestoreBorder) ||
        GetPrivateProfileIntW(L"View", L"CloseOnBorderlessEsc", 1, ini.c_str()) != 0 || !choose(EscCloseWindow))
        return fail(__LINE__);
    auto key = [&](UINT vk) {
        MSG msg{GetDlgItem(panel.win, D::tabId + panel.page), WM_KEYDOWN, vk};
        return panel.translate(msg);
    };
    if (!key(VK_RIGHT) || panel.page != D::Browsing || !choose(RawHighQuality) ||
        !click(D::control(TogglePreload)) || app.preload)
        return fail(__LINE__);
    auto edit = GetDlgItem(dlg, D::DepthEdit);
    if (IsWindowEnabled(GetDlgItem(dlg, D::control(ToggleArchives))) || app.includeArchives ||
        IsWindowEnabled(edit) || !choose(ToggleSubfolders) || !choose(ToggleArchives) || app.scanDepth() != 1 || !IsWindowEnabled(edit) ||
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
    // Repeat after the theme change with the numeric edit enabled.
    if (!click(D::tabId) || !settingsTabFrames(panel) || !click(D::tabId + D::Browsing))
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
    app.closeOnBorderlessEsc = app.windowFollowsZoom = app.includeSubfolders = app.includeArchives = false;
    app.readControls();
    if (App::readRawMode(ini) != RawMode::HighQuality || saved.intervalMs != 4700 ||
        !saved.loop || saved.effect != app.slides.effect || !app.selected(EscCloseWindow) ||
        GetPrivateProfileIntW(L"View", L"Preload", 1, ini.c_str()) ||
        app.wheelStep != 37 || app.zoomWithCtrl || !app.windowFollowsZoom || !app.includeArchives || app.scanDepth() != 143 ||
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
    std::cout << "Settings, tab frames, group selection, themes, slider pixels, depth, keyboard and persistence PASS\n";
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
// Measure fixed work on the isolated desktop. No sleeps or user files, and
// no polling timers in the per-frame timings. These are submission costs.
static bool benchmark(App &app, const Path &root) {
    using Clock = std::chrono::steady_clock;
    app.preferences.clear();
    app.preload = false;
    auto measure = [&](const char *name, auto run) {
        IO_COUNTERS before{}, after{};
        auto process = GetCurrentProcess();
        GetProcessIoCounters(process, &before);
        auto cpu = cpuUs();
        auto start = Clock::now();
        run();
        auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        cpu = cpuUs() - cpu;
        GetProcessIoCounters(process, &after);
        PROCESS_MEMORY_COUNTERS_EX m{};
        GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof(m));
        std::cout << name << " wall_ms=" << elapsed << " cpu_ms=" << cpu / 1000.
                  << " reads=" << after.ReadOperationCount - before.ReadOperationCount
                  << " read_KiB=" << (after.ReadTransferCount - before.ReadTransferCount) / 1024
                  << " writes=" << after.WriteOperationCount - before.WriteOperationCount
                  << " private_KiB=" << m.PrivateUsage / 1024 << " peak_WS_KiB=" << m.PeakWorkingSetSize / 1024
                  << std::endl;
    };
    auto scan = root / "scan";
    auto count = folderImages(scan, {}, UINT_MAX).size();
    if (!count)
        return false;
    measure("scan", [&] {
        for (int i = 0; i < 12; ++i)
            if (folderImages(scan, {}, UINT_MAX).size() != count)
                throw E_FAIL;
    });
    ImageFile photo(root / "photo.jpg");
    auto preview = [&] { return decode(photo, {}, {}, {1180, 800}); };
    auto pic = preview();
    measure("jpeg", [&] {
        for (int i = 0; i < 12; ++i)
            pic = preview();
    });
    app.files = {photo};
    app.pic = std::move(pic);
    app.adapt();
    ShowWindow(app.win, SW_SHOWNOACTIVATE);
    UpdateWindow(app.win);
    app.setBorderMode(BorderFollow);
    UpdateWindow(app.win);
    app.windowFollowsZoom = true;
    app.wheelStep = 25;
    if (!app.g.bitmap)
        return false;
    measure("caption", [&] {
        for (int i = 0; i < 240; ++i) {
            app.updateCaption({LONG(app.W) - 12, i % 2 ? -1 : 5});
            UpdateWindow(app.win);
        }
    });
    std::vector<double> samples;
    measure("zoom", [&] {
        for (int i = 0; i < 20; ++i) {
            app.zoomBy(i % 2 ? -1.f : 1.f);
            while (app.zoomMotion) {
                auto start = Clock::now();
                app.stepZoom();
                samples.push_back(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
            }
        }
    });
    if (samples.size() != 20 * App::transitionFrames)
        return false;
    std::sort(samples.begin(), samples.end());
    std::cout << "frames=" << samples.size() << " p50_ms=" << samples[samples.size() / 2]
              << " p95_ms=" << samples[samples.size() * 95 / 100] << std::endl;
    measure("gif", [&] {
        for (int i = 0; i < 6; ++i) {
            auto animation = decode(ImageFile(root / "animation.gif"), {});
            if (animation->frames.size() < 2)
                throw E_FAIL;
        }
    });
    return true;
}
static bool largeStillCheck(App &app, const ImageFile &file) {
    constexpr SIZE view{7680, 4800};
    app.pic = decode(file, {}, {}, view, true);
    auto &img = *app.pic;
    if (img.animationPreview || img.frames.size() != 1 || img.sourceWidth() != 16000 ||
        img.sourceHeight() != 10000 || img.size() > previewBudget || img.area != img.fittedRegion(view))
        return false;
    auto fitted = img.fittedRegion(view, false, 8192);
    auto rotated = img.fittedRegion({view.cy, view.cx}, true, 8192);
    if (fitted != rotated || fitted.cols() != UINT(view.cx) || fitted.rows() != UINT(view.cy))
        return false;
    auto sample = [&](Region area, UINT w, UINT h) {
        auto detail = decode(file, {}, area, {}, false, &img);
        if (detail->area != area || detail->width != w || detail->height != h ||
            detail->frames[0].pixels.size() != size_t(w) * h * 4)
            return false;
        auto color = [&](UINT x, UINT y) {
            auto px = uint64_t(x - area.x) * w / area.w, py = uint64_t(y - area.y) * h / area.h;
            UINT pixel;
            std::memcpy(&pixel, detail->frames[0].pixels.data() + 4 * (py * w + px), 4);
            return pixel;
        };
        std::cout << w << "x" << h << " static view, bytes " << detail->size() << std::endl;
        return color(6200, 6400) == 0xffd77f3e && color(7400, 5800) == 0xff0f1a2c;
    };
    if (!sample(fitted, view.cx, view.cy))
        return false;
    // A 1:1 crop on a large display should not be forced down to half size.
    app.W = 5120;
    app.H = 3600;
    app.fit = false;
    app.z = 1;
    app.dx = app.dy = 0;
    auto tile = app.visible();
    if (tile.step != 1 || tile.w < 5120 || tile.h < 3500 || tile.w >= img.sourceWidth() ||
        tile.x > 6200 || tile.y > 5800 || tile.x + tile.w <= 7400 || tile.y + tile.h <= 6400 ||
        !sample(tile, tile.w, tile.h))
        return false;
    // Explicit full-size request above the old 512 MiB allocation ceiling.
    return sample({0, 0, 16000, 10000}, 16000, 10000);
}

static bool zoomCheck(App &app, const ImageFile &file) {
    // Check free zoom from Fit for every file. Do not inherit the previous
    // image's edge-clamped reading mode, which is exercised by --reading.
    app.pic.reset();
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

static ComPtr<IWICBitmap> memoryCanvas(App &app) {
    ComPtr<IWICImagingFactory> wic;
    ComPtr<ID2D1Factory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    auto props = RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    app.g = Graphics{};
    app.g.width = UINT(app.W);
    app.g.height = UINT(app.H);
    app.g.gpuRequested = app.preferGpu();
    ComPtr<IWICBitmap> target;
    check(wic->CreateBitmap(app.g.width, app.g.height, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &target));
    check(factory->CreateWicBitmapRenderTarget(target.Get(), props, &app.g.dc));
    return target;
}

// Independent reference for (1 - cos(t/6 * pi)) / 2 at t = 0, 1, ..., 6.
static constexpr std::array<double, 7> zoomProgress{
    0, .0669872981, .25, .5, .75, .9330127019, 1};
static_assert(zoomProgress.size() == App::transitionFrames + 1);

// Reuse the previous frame, then compare against a redraw over a contrasting clear.
static bool zoomTrailPixels() {
    App app;
    app.borderMode = BorderFixed;
    app.windowFollowsZoom = true;
    app.fit = false;
    app.pic = std::make_shared<Image>();
    constexpr UINT w = 320, h = 200;
    app.pic->width = w;
    app.pic->height = h;
    app.W = float(w);
    app.H = float(h);
    Bytes pattern(w * h * 4);
    for (UINT y = 0; y < h; ++y)
        for (UINT x = 0; x < w; ++x)
            if ((x / 13 + y / 11) % 2)
                std::fill_n(pattern.data() + (y * w + x) * 4, 4, 255);
    app.pic->frames.push_back({std::move(pattern)});
    auto target = memoryCanvas(app);
    Bytes actual(w * h * 4), clean(actual.size());
    app.zoomMotion.emplace();
    for (unsigned i = 0; i <= 2 * App::transitionFrames; ++i) {
        app.z = float(i <= App::transitionFrames ? .6 + .48 * zoomProgress[i]
                                                  : 1.08 - .48 * zoomProgress[i - App::transitionFrames]);
        app.paint();
        check(target->CopyPixels(nullptr, w * 4, UINT(actual.size()), actual.data()));
        if (actual == clean)
            return false;
        app.g.dc->BeginDraw();
        app.g.dc->Clear(ColorF(0xff00ff));
        check(app.g.dc->EndDraw());
        app.paint();
        check(target->CopyPixels(nullptr, w * 4, UINT(clean.size()), clean.data()));
        if (actual != clean) {
            std::cerr << "Residual pixels at zoom frame " << i << std::endl;
            return false;
        }
    }
    std::cout << "Offscreen zoom in/out pixel comparison PASS" << std::endl;
    return true;
}

// Render an opaque panorama into odd-sized windows and inspect every edge pixel.
static bool followEdgePixels() {
    App app;
    app.borderMode = BorderFollow;
    app.windowFollowsZoom = true;
    app.pic = std::make_shared<Image>();
    app.pic->width = 997;
    app.pic->height = 317;
    app.pic->frames.push_back({Bytes(997 * 317 * 4, 255)});
    ComPtr<IWICImagingFactory> wic;
    ComPtr<ID2D1Factory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)));
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
    auto props = RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    for (int turn : {0, 1, 2, 3}) {
        app.turns = turn;
        for (UINT length : {174u, 177u, 257u, 511u, 753u}) {
            float scale = length / 997.f;
            UINT shorter = UINT(std::lround(317 * scale));
            UINT w = turn % 2 ? shorter : length, h = turn % 2 ? length : shorter;
            app.W = float(w);
            app.H = float(h);
            app.g = Graphics{};
            app.g.width = w;
            app.g.height = h;
            ComPtr<IWICBitmap> target;
            check(wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &target));
            check(factory->CreateWicBitmapRenderTarget(target.Get(), props, &app.g.dc));
            Bytes pixels(w * h * 4);
            for (bool fit : {true, false}) {
                app.fit = fit;
                app.relativeZoom = !fit;
                app.z = scale;
                app.adapt();
                if (!fit) {
                    app.dx = turn % 2 ? -.49f : .49f;
                    app.dy = turn < 2 ? -.49f : .49f;
                }
                app.paint();
                check(target->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()));
                for (UINT y = 0; y < h; ++y)
                    for (UINT x = 0; x < w; ++x)
                        if ((!x || !y || x == w - 1 || y == h - 1) && pixels[(y * w + x) * 4] != 255) {
                            std::cerr << "Border value " << int(pixels[(y * w + x) * 4]) << " at " << x << "," << y << " in " << w << "x" << h << std::endl;
                            return false;
                        }
            }
        }
    }
    std::cout << "Borderless edge pixels: fit, zoom and four rotations PASS" << std::endl;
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
        for (unsigned i = 0; i <= App::transitionFrames; ++i) {
            float t = float(i) / App::transitionFrames;
            float progress = t * t * (3 - 2 * t);
            UINT inset = UINT(std::floor(w * (1 - progress) / 2));
            g.dc->BeginDraw();
            g.drawTransition(next, effect, t, 0);
            check(g.dc->EndDraw());
            check(surface->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()));
            for (UINT y : {15, 70}) {
                for (UINT x : {10, 60, 105, 145}) {
                    int blue = effect == SlideEffect::Fade ? int(std::round(255 * progress)) :
                               255 * (effect == SlideEffect::Left ? x >= std::round(w * (1 - progress)) :
                                      effect == SlideEffect::Up ? y >= std::round(h * (1 - progress)) :
                                      x >= inset && x < w - inset);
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

// Check the exact offscreen surface handed to UpdateLayeredWindow, before
// Direct2D releases it. Repainting from the final transform misses stale frames.
static bool zoomLayerMatches(HWND window, LPARAM size) {
    auto &app = *reinterpret_cast<App *>(GetWindowLongPtr(window, GWLP_USERDATA));
    auto layer = app.zoomOverlay;
    constexpr auto flags = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
    if (!layer || !app.zoomMotion || !IsWindowVisible(layer) || GetWindow(layer, GW_OWNER) != window ||
        (GetWindowLongPtr(layer, GWL_EXSTYLE) & flags) != flags ||
        (!app.borderless() && (GetWindowLongPtr(window, GWL_STYLE) & WS_CAPTION) != WS_CAPTION))
        return false;
    RECT r{}, client{};
    POINT origin{};
    if (!GetWindowRect(layer, &r) || !ClientToScreen(window, &origin) || !GetClientRect(window, &client) ||
        !EqualRect(&r, &app.zoomMotion->canvas) || client.right != LOWORD(size) || client.bottom != HIWORD(size))
        return false;
    OffsetRect(&client, origin.x, origin.y);
    auto desktop = App::desktopBounds();
    return IntersectRect(&client, &client, &desktop) && client.left >= r.left && client.top >= r.top &&
           client.right == r.right && client.bottom == r.bottom && r.left >= desktop.left && r.top >= desktop.top;
}
static bool zoomAlignment(App &app) {
    HWND win = app.win;
    app.preferences.clear();
    app.files = {L"alignment.png"};
    app.pic = std::make_shared<Image>();
    constexpr int w = 995, h = 613;
    app.pic->width = w;
    app.pic->height = h;
    Bytes pixels(w * h * 4, 255);
    std::vector<D2D1_POINT_2F> marks;
    for (int y : {64, h / 2, h - 65})
        for (int x : {96, w / 2, w - 97}) {
            marks.push_back(Point2F(x + .5f, y + .5f));
            for (int j = -9; j <= 9; ++j)
                for (int i = -9; i <= 9; ++i) {
                    float a = std::max(0.f, 1 - (i * i + j * j) / 81.f);
                    std::fill_n(pixels.data() + 4 * ((y + j) * w + x + i), 3, BYTE(255 * (1 - a * a)));
                }
        }
    app.pic->frames.push_back({std::move(pixels)});
    app.action(ZoomWindowFollow);
    app.action(ZoomWheel);
    app.setWheelStep(25);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &monitor);
    auto work = monitor.rcWork;
    LONG sw = work.right - work.left, sh = work.bottom - work.top;
    auto rect = [&] {
        RECT r{};
        GetWindowRect(win, &r);
        return r;
    };
    auto screenView = [&] {
        POINT p{};
        ClientToScreen(win, &p);
        return app.view() * Matrix3x2F::Translation(float(p.x), float(p.y));
    };
    ShowWindow(win, SW_SHOWNOACTIVATE);
    struct Probe {
        unsigned frames = 0, layers = 0, stale = 0;
        RECT canvas{}, visible{};
        Bytes image;
    } probe;
    auto inspect = +[](HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) -> LRESULT {
        auto &state = *reinterpret_cast<Probe *>(data);
        auto &viewer = *reinterpret_cast<App *>(GetWindowLongPtr(window, GWLP_USERDATA));
        if (msg == zoomLayerSubmitted) {
            ++state.frames;
            ++state.layers;
            UiSurface copy;
            POINT origin{};
            RECT r{};
            if (!zoomLayerMatches(window, lp) || !ClientToScreen(window, &origin) ||
                !GetWindowRect(viewer.zoomOverlay, &r) || !copy.create(r.right - r.left, r.bottom - r.top) ||
                !BitBlt(copy.dc, 0, 0, copy.width, copy.height, HDC(wp), 0, 0, SRCCOPY) || !GdiFlush()) {
                ++state.stale;
            } else {
                if (viewer.zoomMotion->frame == 1)
                    state.canvas = r;
                if (state.canvas.left != r.left || state.canvas.top != r.top)
                    ++state.stale;
                state.visible = viewer.visibleClient();
                int x = origin.x + state.visible.left - r.left, y = origin.y + state.visible.top - r.top;
                int w = state.visible.right - state.visible.left, h = state.visible.bottom - state.visible.top;
                state.image.resize(size_t(w) * h * 4);
                for (int v = 0; v < copy.height; ++v) {
                    auto row = copy.pixels + size_t(v) * copy.width;
                    bool inside = v >= y && v < y + h;
                    if (inside)
                        std::memcpy(state.image.data() + size_t(v - y) * w * 4, row + x, size_t(w) * 4);
                    for (int u = 0; u < copy.width; ++u)
                        if ((row[u] >> 24) != (inside && u >= x && u < x + w ? 255u : 0u))
                            ++state.stale;
                }
            }
            return 0;
        }
        if (msg != WM_SIZE || !viewer.pendingZoom || viewer.zoomLayered)
            return DefSubclassProc(window, msg, wp, lp);
        ++state.frames;
        auto result = DefSubclassProc(window, msg, wp, lp);
        if (viewer.fullPaint || viewer.g.width != LOWORD(lp) || viewer.g.height != HIWORD(lp))
            ++state.stale;
        return result;
    };
    if (!SetWindowSubclass(win, inspect, 10, DWORD_PTR(&probe)))
        return false;
    struct RemoveProbe {
        HWND window;
        SUBCLASSPROC proc;
        ~RemoveProbe() { RemoveWindowSubclass(window, proc, 10); }
    } guard{win, inspect};
    auto whiteEdges = [&] {
        auto area = probe.visible;
        int cols = area.right - area.left, rows = area.bottom - area.top;
        const auto &image = probe.image;
        if (!cols || !rows || image.size() != size_t(cols) * rows * 4)
            return false;
        for (int x = 0; x < cols; ++x)
            if ((!area.top && image[4 * x] != 255) ||
                (area.bottom == app.H && image[4 * ((rows - 1) * cols + x)] != 255))
                return false;
        for (int y = 0; y < rows; ++y)
            if ((!area.left && image[4 * y * cols] != 255) ||
                (area.right == app.W && image[4 * ((y + 1) * cols - 1)] != 255))
                return false;
        return true;
    };
    auto run = [&](Action mode, int turn, LONG width, LONG height) {
        app.action(mode);
        app.turns = turn;
        SetWindowPos(win, nullptr, work.left + (sw - width) / 2, work.top + (sh - height) / 2,
                     width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        app.action(Fit);
        UpdateWindow(win);
        probe = {};
        auto start = rect();
        POINT anchor{LONG(app.W * .31f), LONG(app.bottom() * .68f)};
        ClientToScreen(win, &anchor);
        POINT initialOrigin{};
        ClientToScreen(win, &initialOrigin);
        float initialWidth = app.W, initialHeight = app.bottom();
        auto first = screenView();
        float initial = app.z, error = 0;
        double rasterError = 0;
        for (int delta : {120, -120}) {
            HWND cover = nullptr;
            SendMessage(win, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(delta)), MAKELPARAM(anchor.x, anchor.y));
            for (unsigned i = 0; i < App::transitionFrames; ++i) {
                if (!app.zoomMotion)
                    return false;
                probe.image.clear();
                app.stepZoom();
                if (!i)
                    cover = app.zoomOverlay;
                bool inMotion = i + 1 < App::transitionFrames;
                if (app.zoomLayered != inMotion || bool(app.zoomOverlay) != inMotion ||
                    (inMotion && app.zoomOverlay != cover) || (!inMotion && cover && IsWindow(cover)) ||
                    (GetWindowLongPtr(win, GWL_EXSTYLE) & WS_EX_LAYERED))
                    return false;
                auto m = screenView();
                float scale = app.z / initial;
                double expected = delta > 0 ? 1 + .25 * zoomProgress[i + 1] : 1.25 - .25 * zoomProgress[i + 1];
                if (std::abs(scale - expected) > .00001)
                    return false;
                const auto &image = probe.image;
                int cols = int(app.W), rows = int(app.H);
                POINT origin{};
                if (!ClientToScreen(win, &origin) || image.size() != size_t(cols) * rows * 4)
                    return false;
                auto expectedX = anchor.x + (initialOrigin.x + initialWidth / 2 - anchor.x) * scale;
                auto expectedY = anchor.y + (initialOrigin.y + initialHeight / 2 - anchor.y) * scale;
                if (std::abs(origin.x + app.W / 2 - expectedX) > .501f ||
                    std::abs(origin.y + app.bottom() / 2 - expectedY) > .501f)
                    return false;
                if (mode == BorderFollow && !whiteEdges())
                    return false;
                for (auto p : marks) {
                    auto a = first.TransformPoint(p), b = m.TransformPoint(p);
                    double x = anchor.x + (a.x - anchor.x) * scale, y = anchor.y + (a.y - anchor.y) * scale;
                    error = std::max({error, float(std::abs(b.x - x)), float(std::abs(b.y - y))});
                    int cx = int(x - origin.x), cy = int(y - origin.y), radius = int(11 * app.z) + 2;
                    double mass = 0, sx = 0, sy = 0;
                    for (int v = cy - radius; v <= cy + radius; ++v)
                        for (int u = cx - radius; u <= cx + radius; ++u) {
                            if (v < 0 || v >= rows || u < 0 || u >= cols)
                                return false;
                            double weight = 255 - image[4 * (v * cols + u)];
                            mass += weight;
                            sx += weight * (u + .5);
                            sy += weight * (v + .5);
                        }
                    if (!mass)
                        return false;
                    rasterError = std::max({rasterError, std::abs(sx / mass + origin.x - x),
                                            std::abs(sy / mass + origin.y - y)});
                }
            }
        }
        auto end = rect();
        auto name = mode == BorderOff ? "Framed" : mode == BorderFixed ? "Borderless" : "Borderless fit";
        std::cout << name << " " << width << "x" << height << " max grid error (px) " << error;
        std::cout << ", max marker error (px) " << rasterError;
        std::cout << ", layered " << probe.layers << "/" << probe.frames << ", stale " << probe.stale << std::endl;
        return EqualRect(&start, &end) && error < .025f && rasterError < .08 && !probe.stale &&
               app.g.width == UINT(app.W) && app.g.height == UINT(app.H) &&
               probe.frames == 2 * App::transitionFrames && probe.layers == probe.frames;
    };
    LONG width = std::min(sw * 3 / 5, 1093L) | 1, height = sh / 2 | 1;
    for (auto mode : {BorderOff, BorderFixed})
        if (!run(mode, 0, width, height))
            return false;
    LONG landscape = std::min(width, LONG(sh * .72 * w / h));
    LONG portrait = std::min(sh * 3 / 5, 913L);
    // 796 / 995 * 1.25 is exactly 1:1, with a fractional origin.
    if ((sw >= 1000 && sh >= 620 && !run(BorderFollow, 0, 796, 490)) ||
        !run(BorderFollow, 0, landscape, std::lround(double(landscape) * h / w)) ||
        !run(BorderFollow, 1, std::lround(double(portrait) * h / w), portrait))
        return false;

    // Each mode must release the live layer before ordinary painting resumes.
    for (auto mode : {BorderOff, BorderFixed, BorderFollow}) {
        app.action(mode);
        for (int interrupt = 0; interrupt < 3; ++interrupt) {
            // Give every interruption its own starting rectangle. Repeated
            // partial zoom-ins would otherwise reach the monitor limit.
            LONG cw = mode == BorderFollow ? std::lround(double(portrait) * h / w) : width;
            LONG ch = mode == BorderFollow ? portrait : height;
            SetWindowPos(win, nullptr, work.left + (sw - cw) / 2, work.top + (sh - ch) / 2,
                         cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
            app.action(Fit);
            UpdateWindow(win);
            app.zoomBy(1);
            app.stepZoom();
            app.stepZoom();
            auto cover = app.zoomOverlay;
            if (!app.zoomLayered || !cover) {
                std::cout << "Missing live layer " << mode << " / " << interrupt << std::endl;
                return false;
            }
            if (interrupt == 0) {
                SendMessage(win, WM_ENTERSIZEMOVE, 0, 0);
                SendMessage(win, WM_EXITSIZEMOVE, 0, 0);
            } else if (interrupt == 1) {
                app.action(Full);
                if (!app.full || app.zoomLayered || app.zoomOverlay)
                    return false;
                app.action(Full);
            } else {
                app.action(mode == BorderOff ? BorderFixed : BorderOff);
            }
            UpdateWindow(win);
            if (app.zoomMotion || app.fullPaint || app.zoomLayered || app.zoomOverlay ||
                (cover && IsWindow(cover)) || (GetWindowLongPtr(win, GWL_EXSTYLE) & WS_EX_LAYERED) ||
                app.g.width != UINT(app.W) || app.g.height != UINT(app.H)) {
                std::cout << "Incomplete layer release " << mode << " / " << interrupt << std::endl;
                return false;
            }
        }
    }
    app.action(BorderFollow);
    std::cout << "Layer release on move, fullscreen and mode change PASS" << std::endl;

    // Fit a portrait into a minimum-width window with a rounded-up height.
    // The fractional difference must not trigger an image-only shrink.
    auto minimum = app.minWindowSize();
    SendMessage(win, WM_ENTERSIZEMOVE, 0, 0);
    SetWindowPos(win, nullptr, work.left, work.top, minimum.x, LONG(std::ceil(double(minimum.x) * w / h)),
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    SendMessage(win, WM_EXITSIZEMOVE, 0, 0);
    app.action(Fit);
    UpdateWindow(win);
    auto fitted = app.z;
    app.action(Minus);
    if (app.W != minimum.x || app.zoomMotion || app.z != fitted || !app.fit)
        return false;

    // Reach the largest fitted viewport, then zoom locally about a
    // different pointer without submitting any more window resizes.
    app.turns = 0;
    LONG large = LONG(.93 * std::min(double(sw), double(sh) * w / h));
    LONG tall = std::lround(double(large) * h / w);
    SetWindowPos(win, nullptr, work.left + (sw - large) / 2, work.top + (sh - tall) / 2, large, tall,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    app.action(Fit);
    UpdateWindow(win);
    probe = {};
    POINT center{work.left + sw / 2, work.top + sh / 2};
    float start = app.z, ceiling = std::min(float(sw) / w, float(sh) / h);
    app.zoomBy(2, center);
    for (unsigned i = 0; i < App::transitionFrames; ++i) {
        probe.image.clear();
        app.stepZoom();
        auto area = probe.visible;
        int cols = area.right - area.left, rows = area.bottom - area.top;
        int x = int(app.W / 2) - area.left, y = int(app.H / 2) - area.top;
        // A readable but blank GPU surface must not count as a submitted image.
        if (std::abs(app.z - (start + (ceiling - start) * zoomProgress[i + 1])) > .00001 ||
            !app.atRoundedImageSize() || !whiteEdges() || x < 0 || x + cols / 10 >= cols || y < 0 || y >= rows ||
            probe.image[4 * (y * cols + x)] > 96 || probe.image[4 * (y * cols + x + cols / 10)] < 240)
            return false;
    }
    std::cout << "Maximum fitted client " << app.W << "x" << app.H << ", target "
              << app.g.width << "x" << app.g.height << ", layered " << probe.layers
              << "/" << probe.frames << ", stale " << probe.stale << std::endl;
    if (probe.frames != App::transitionFrames || probe.stale || probe.layers != probe.frames ||
        app.zoomLayered || (GetWindowLongPtr(win, GWL_EXSTYLE) & WS_EX_LAYERED) ||
        (app.W != sw && app.H != sh) || !app.g.bitmap || app.g.width != app.W || app.g.height != app.H)
        return false;
    auto atMax = rect();
    POINT local{atMax.left + LONG(app.W * .27f), atMax.top + LONG(app.H * .63f)};
    auto inverse = screenView();
    if (!inverse.Invert())
        return false;
    auto selected = inverse.TransformPoint(Point2F(float(local.x), float(local.y)));
    auto device = app.g.dc.Get();
    auto began = App::TransitionClock::now();
    for (int count : {1, 1, -1, -1}) {
        app.zoomBy(float(count), count > 0 ? local : POINT{atMax.right - 1, atMax.top + 1});
        for (unsigned i = 0; i < App::transitionFrames; ++i) {
            float prev = app.z;
            app.stepZoom();
            auto current = rect();
            auto point = screenView().TransformPoint(selected);
            if (!EqualRect(&current, &atMax) || (app.z - prev) * count <= 0 || app.g.dc.Get() != device ||
                app.zoomOverlay || !app.coversViewport(app.z, app.W, app.H, app.dx, app.dy) ||
                (count > 0 && (std::abs(point.x - local.x) > .025f || std::abs(point.y - local.y) > .025f)))
                return false;
        }
    }
    auto elapsed = std::chrono::duration<double, std::milli>(App::TransitionClock::now() - began).count();
    std::cout << "Local zoom, 24 frames, " << elapsed / 24 << " ms/frame, no window resize PASS" << std::endl;
    if (probe.layers != App::transitionFrames || std::abs(app.z - ceiling) > .00001 || !app.atRoundedImageSize())
        return false;
    app.zoomBy(-1, local);
    while (app.zoomMotion)
        app.stepZoom();
    if (probe.layers != 2 * App::transitionFrames || probe.stale || app.W >= atMax.right - atMax.left ||
        std::abs(app.z / ceiling - .8f) > .00001f || !app.atRoundedImageSize() || !whiteEdges())
        return false;

    // Move the pointer between opposite corners while the first detent is
    // still in flight. Each subsequent frame must hold the newly selected point.
    LONG cw = std::min(701L, std::min(sw, sh) / 2), ch = std::lround(double(cw) * h / w);
    SetWindowPos(win, nullptr, work.left + (sw - cw) / 2, work.top + (sh - ch) / 2, cw, ch,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    app.action(Fit);
    UpdateWindow(win);
    probe = {};
    auto cornerZoom = [&](bool nearStart, int steps, unsigned frames) {
        auto r = rect();
        POINT p = nearStart ? POINT{r.left + 1, r.top + 1} : POINT{r.right - 1, r.bottom - 1};
        auto inverse = screenView();
        if (!inverse.Invert())
            return false;
        auto source = inverse.TransformPoint(Point2F(float(p.x), float(p.y)));
        app.zoomBy(float(steps), p);
        for (unsigned i = 0; i < frames; ++i) {
            probe.image.clear();
            app.stepZoom();
            auto point = screenView().TransformPoint(source);
            if (!whiteEdges() || std::abs(point.x - p.x) > .025f || std::abs(point.y - p.y) > .025f)
                return false;
        }
        return !probe.stale;
    };
    if (!cornerZoom(true, -1, 2) || !cornerZoom(false, -1, App::transitionFrames) ||
        !cornerZoom(false, 2, App::transitionFrames) || app.zoomMotion || app.zoomOverlay)
        return false;
    std::cout << "Pointer change during animation and four-edge coverage PASS" << std::endl;

    // At a work-area edge, keep the window and image together as they move.
    SetWindowPos(win, nullptr, work.left, work.top, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
    app.action(Fit);
    UpdateWindow(win);
    float atEdge = app.z;
    POINT topLeft{work.left + 1, work.top + 1};
    probe = {};
    app.zoomBy(1, POINT{work.left + cw - 1, work.top + ch - 1});
    for (unsigned i = 0; i < App::transitionFrames; ++i) {
        probe.image.clear();
        app.stepZoom();
        if (!whiteEdges() || !app.atRoundedImageSize() || rect().left != work.left || rect().top != work.top)
            return false;
    }
    if (std::abs(app.z / atEdge - 1.25f) > .00001f)
        return false;
    app.zoomBy(-1, topLeft);
    for (unsigned i = 0; i < App::transitionFrames; ++i) {
        float previous = app.z;
        probe.image.clear();
        app.stepZoom();
        if (app.z >= previous || !app.atRoundedImageSize() || !whiteEdges())
            return false;
    }
    if (probe.stale || std::abs(app.z - atEdge) > .00001f)
        return false;
    app.action(ZoomWindowFixed);
    app.action(Fit);
    app.zoomBy(-1, topLeft);
    if (app.zoomMotion || !app.fit)
        return false;
    app.action(ZoomWindowFollow);
    std::cout << "Work-area edges, opposite-corner reversal and fixed-size coverage PASS" << std::endl;

    // A 1:1 icon cannot fill even the minimum window. Reject it in
    // picture-follow mode, but keep 1:1 available in fixed-aspect mode.
    app.resetView();
    app.pic = std::make_shared<Image>();
    app.pic->width = 32;
    app.pic->height = 16;
    app.pic->frames.push_back({Bytes(32 * 16 * 4, 255)});
    SetWindowPos(win, nullptr, work.left, work.top, 2 * minimum.y, minimum.y,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
    app.action(Fit);
    UpdateWindow(win);
    app.action(Actual);
    if (!app.fit || app.z != minimum.y / 16.f)
        return false;
    app.action(BorderFixed);
    app.action(Actual);
    UpdateWindow(win);
    app.action(Minus);
    if (app.z != 1 || app.zoomMotion || app.H != minimum.y)
        return false;
    app.action(ZoomWindowFixed);
    app.action(Minus);
    for (unsigned i = 0; i < App::transitionFrames; ++i)
        app.stepZoom();
    std::cout << "Minimum window, 1:1 icon and fixed-window zoom " << app.z << std::endl;
    return !app.zoomMotion && std::abs(app.z - .8f) < .0001f && app.H == minimum.y;
}

// A 201x134 borderless window used to become 234x134 at 175% DPI when
// Windows reapplied the invisible title bar's minimum width during a drag.
static bool smallWindowDrag(App &app) {
    HWND win = app.win;
    app.preferences.clear();
    app.files = {L"small-window.png"};
    app.pic = std::make_shared<Image>();
    app.pic->width = 1200;
    app.pic->height = 800;
    app.pic->frames.push_back({Bytes(1200 * 800 * 4, 255)});
    app.action(BorderFollow);
    app.action(ZoomWheel);
    app.setWheelStep(43);
    ShowWindow(win, SW_SHOWNOACTIVATE);
    auto covered = [&](LONG w, LONG h) {
        RECT client{};
        if (!GetClientRect(win, &client) || client.right != w || client.bottom != h || app.W != w || app.H != h) {
            std::cerr << "Requested " << w << "x" << h << ", got " << app.W << "x" << app.H << std::endl;
            return false;
        }
        UpdateWindow(win);
        auto original = std::move(app.g);
        auto target = memoryCanvas(app);
        app.paint();
        Bytes pixels(size_t(w) * h * 4);
        check(target->CopyPixels(nullptr, w * 4, UINT(pixels.size()), pixels.data()));
        app.g = std::move(original);
        if (std::all_of(pixels.begin(), pixels.end(), [](BYTE c) { return c == 255; }))
            return true;
        std::cerr << "Exposed pixels at " << w << "x" << h << " offset " << app.dx << "," << app.dy << std::endl;
        return false;
    };
    // Submit the same size as a normal interactive move. SWP_NOSENDCHANGING
    // would bypass the native constraints and hide the regression.
    constexpr UINT flags = SWP_NOACTIVATE | SWP_NOZORDER;
    auto drag = [&](WPARAM edge, LONG w, LONG h) {
        RECT r{200, 150, 200 + w, 150 + h};
        SendMessage(win, edge ? WM_SIZING : WM_MOVING, edge, LPARAM(&r));
        return SetWindowPos(win, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, flags);
    };
    for (int turn : {0, 1}) {
        app.turns = turn;
        app.action(ZoomWindowFollow);
        SetWindowPos(win, nullptr, 150, 100, turn ? 192 : 288, turn ? 288 : 192, flags);
        app.action(Fit);
        UpdateWindow(win);
        // The off-center wheel detent also leaves a fractional image offset.
        SendMessage(win, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(-WHEEL_DELTA)),
                    MAKELPARAM(150 + (turn ? 44 : 40), 100 + (turn ? 40 : 44)));
        while (app.zoomMotion)
            app.stepZoom();
        LONG w = turn ? 134 : 201, h = turn ? 201 : 134;
        if (!covered(w, h))
            return false;
        auto z = app.z, dx = app.dx, dy = app.dy;
        SendMessage(win, WM_ENTERSIZEMOVE, 0, 0);
        if (!drag(0, w, h))
            return false;
        SendMessage(win, WM_EXITSIZEMOVE, 0, 0);
        if (!covered(w, h) || app.z != z || app.dx != dx || app.dy != dy)
            return false;
        app.action(Full);
        app.action(Full);
        if (!covered(w, h))
            return false;
        for (WPARAM edge = WMSZ_LEFT; edge <= WMSZ_BOTTOMRIGHT; ++edge) {
            SendMessage(win, WM_ENTERSIZEMOVE, 0, 0);
            for (LONG length : {600L, 201L}) {
                LONG width = turn ? length * 2 / 3 : length, height = turn ? length : length * 2 / 3;
                if (!drag(edge, width, height) || !covered(width, height))
                    return false;
            }
            SendMessage(win, WM_EXITSIZEMOVE, 0, 0);
        }
        app.action(ZoomWindowFixed);
        SendMessage(win, WM_ENTERSIZEMOVE, 0, 0);
        if (!drag(WMSZ_BOTTOMRIGHT, 2 * w, 2 * h) || !covered(w, h))
            return false;
        SendMessage(win, WM_EXITSIZEMOVE, 0, 0);
    }
    std::cout << "Small window move, fullscreen restore, eight resize handles and coverage at "
              << GetDpiForWindow(win) << " DPI PASS" << std::endl;
    return true;
}

static bool wheelBursts(App &app) {
    HWND win = app.win;
    app.preferences.clear();
    app.files = {L"wheel.png"};
    app.pic = std::make_shared<Image>();
    app.pic->width = 1200;
    app.pic->height = 800;
    app.pic->frames.push_back({Bytes(1200 * 800 * 4, 255)});
    app.action(BorderFollow);
    app.action(ZoomWindowFollow);
    app.action(ZoomWheel);
    app.setWheelStep(43);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &monitor);
    auto work = monitor.rcWork;
    LONG cx = (work.left + work.right) / 2, cy = (work.top + work.bottom) / 2;
    auto reset = [&](int w, int h) {
        app.action(Fit);
        SetWindowPos(win, nullptr, cx - w / 2, cy - h / 2, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
    };
    auto wheel = [&](int delta, int offset = 0) {
        SendMessage(win, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(delta)), MAKELPARAM(cx + 45 + offset, cy - 67));
    };
    auto finish = [&] {
        while (app.zoomMotion)
            app.stepZoom();
    };
    auto responsive = [&](int sign) {
        float prev = app.z;
        wheel(sign * WHEEL_DELTA);
        finish();
        return (app.z - prev) * sign > 0 && app.coversViewport(app.z, app.W, app.H, app.dx, app.dy);
    };
    // The full picture fits at the work-area limit, including in a framed
    // client with an unscaled toolbar. Further input affects only the image.
    for (auto mode : {BorderOff, BorderFixed, BorderFollow}) {
        app.action(mode);
        reset(mode == BorderFollow ? 600 : 900, mode == BorderFollow ? 400 : 650);
        auto covered = [&] { return app.coversViewport(app.z, app.W, app.bottom(), app.dx, app.dy); };
        wheel(8 * WHEEL_DELTA);
        for (unsigned i = 0; i < App::transitionFrames; ++i) {
            float prev = app.z;
            app.stepZoom();
            if (app.z <= prev || (mode == BorderFollow && !app.atRoundedImageSize()))
                return false;
        }
        float peak = app.z;
        RECT edge{};
        GetWindowRect(win, &edge);
        if (!app.atRoundedImageSize() || app.full || edge.left < work.left || edge.right > work.right ||
            edge.top < work.top || edge.bottom > work.bottom ||
            (edge.right - edge.left != work.right - work.left && edge.bottom - edge.top != work.bottom - work.top))
            return false;
        wheel(WHEEL_DELTA);
        finish();
        if (std::abs(app.z / peak - 1.43f) > .00001f || !covered())
            return false;
        wheel(-WHEEL_DELTA, -160);
        for (unsigned i = 0; i < App::transitionFrames; ++i) {
            float prev = app.z;
            app.stepZoom();
            RECT current{};
            GetWindowRect(win, &current);
            if (app.z >= prev || !EqualRect(&edge, &current) || !covered())
                return false;
        }
        if (app.zoomMotion || !app.atRoundedImageSize() || std::abs(app.z - peak) > .00001)
            return false;
        wheel(-WHEEL_DELTA, -160);
        finish();
        if (!app.atRoundedImageSize() || std::abs(app.z / peak - 1 / 1.43) > .00001)
            return false;
        std::cout << "Fitted window " << edge.right - edge.left << "x" << edge.bottom - edge.top
                  << ", mode " << int(mode) << ", local zoom and reverse PASS" << std::endl;
        // A shortcut pressed partway through a large wheel burst must
        // not continue growing toward the previous destination.
        wheel(16 * WHEEL_DELTA);
        app.stepZoom();
        app.stepZoom();
        float visible = app.z;
        app.action(Minus);
        app.stepZoom();
        if (app.z >= visible || !app.atRoundedImageSize())
            return false;
        finish();
        if (app.z >= visible || std::abs(app.z / peak - 1 / 1.43) > .00001 || !app.atRoundedImageSize())
            return false;
    }

    // New input before frame six must cross the fit boundary without
    // dropping a detent or carrying queued magnification into a reversal.
    for (int turn : {0, 1}) {
        app.turns = turn;
        reset(turn ? 400 : 600, turn ? 600 : 400);
        wheel(8 * WHEEL_DELTA);
        app.stepZoom();
        app.stepZoom();
        wheel(WHEEL_DELTA, 80);
        for (unsigned i = 2; i < App::transitionFrames; ++i)
            app.stepZoom();
        float cap = app.z, w = app.W, h = app.H;
        if (!app.atRoundedImageSize() || !app.zoomMotion || !app.zoomMotion->local ||
            (w != work.right - work.left && h != work.bottom - work.top))
            return false;
        finish();
        if (app.W != w || app.H != h || std::abs(app.z / cap - 1.43f) > .00001f)
            return false;
        wheel(-WHEEL_DELTA, -120);
        app.stepZoom();
        wheel(-WHEEL_DELTA, 40);
        for (unsigned i = 1; i < App::transitionFrames; ++i)
            app.stepZoom();
        if (!app.atRoundedImageSize() || !app.zoomMotion || app.zoomMotion->local ||
            app.W != w || app.H != h || std::abs(app.z - cap) > .00001f)
            return false;
        finish();
        if (!app.atRoundedImageSize() || app.W >= w || app.H >= h || std::abs(app.z / cap - 1 / 1.43) > .00001)
            return false;
        wheel(8 * WHEEL_DELTA);
        app.stepZoom();
        wheel(WHEEL_DELTA);
        float visible = app.z;
        wheel(-WHEEL_DELTA);
        finish();
        if (!app.atRoundedImageSize() || std::abs(app.z / visible - 1 / 1.43) > .00001)
            return false;
    }
    app.turns = 0;
    std::cout << "Rapid input across the fit boundary, landscape and portrait PASS" << std::endl;

    // Reverse with two notches still in flight. Check the submitted
    // window frames, including the very first frame in the new direction.
    ShowWindow(win, SW_SHOWNOACTIVATE);
    for (int sign : {1, -1}) {
        reset(690, 460);
        UpdateWindow(win);
        for (int i = 0; i < 2; ++i) {
            wheel(sign * WHEEL_DELTA);
            app.stepZoom();
        }
        float visible = app.z;
        wheel(-sign * WHEEL_DELTA);
        for (unsigned i = 1; i <= App::transitionFrames; ++i) {
            auto prev = app.z;
            app.stepZoom();
            double expected = 1 + ((sign > 0 ? 1 / 1.43 : 1.43) - 1) * zoomProgress[i];
            if ((prev - app.z) * sign <= 0 || std::abs(app.z / visible - expected) > .00001 ||
                app.fullPaint || !app.coversViewport(app.z, app.W, app.H, app.dx, app.dy))
                return false;
        }
        if (app.zoomMotion || app.zoomOverlay)
            return false;
    }
    std::cout << "Visible scale takeover in both directions, six cosine frames PASS" << std::endl;

    // Exercise four step sizes, different interleavings and moving anchors
    // without paying the drawing cost for every simulated frame.
    ShowWindow(win, SW_HIDE);
    int inputs = 0;
    for (int step : {10, 25, 43, 50}) {
        app.setWheelStep(step);
        for (int k = 0; k < 8; ++k) {
            reset(600 + k * 3, 400 + k * 2);
            for (int i = 0; i < 32; ++i) {
                int sign = (i % 4 < 2 ? 1 : -1) * (k % 2 ? 1 : -1);
                wheel(sign * WHEEL_DELTA, i % 3);
                ++inputs;
                for (int frame = 0; frame <= k % 5; ++frame) {
                    auto prev = app.z;
                    app.stepZoom();
                    if ((app.z - prev) * sign <= 0 || !app.coversViewport(app.z, app.W, app.H, app.dx, app.dy)) {
                        std::cerr << "Wheel input " << inputs << " frame " << frame << " scale "
                                  << prev << " -> " << app.z << std::endl;
                        return false;
                    }
                }
            }
        }
    }
    std::cout << inputs << " interleaved wheel inputs, direction and coverage PASS" << std::endl;

    app.setWheelStep(43);
    // A 415x277 viewport shrinks to 291x193. Fitting by the shorter
    // dimension alone leaves a 289.5px image and blocks both directions.
    for (int sign : {1, -1}) {
        reset(415, 277);
        POINT p{128, 146};
        ClientToScreen(win, &p);
        app.zoomBy(-1, p);
        finish();
        app.action(Fit);
        if (app.W != 291 || app.H != 193 || !responsive(sign))
            return false;
    }
    // Hit the left edge before reaching the maximum window size.
    reset(600, 400);
    SetWindowPos(win, nullptr, work.left, cy - 200, 0, 0, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
    app.zoomBy(1, POINT{work.left + 300, cy});
    finish();
    RECT outside{};
    GetWindowRect(win, &outside);
    if (outside.left != work.left || app.W != 858 || !app.atRoundedImageSize())
        return false;
    app.zoomBy(-1, POINT{work.left + 300, cy});
    finish();
    GetWindowRect(win, &outside);
    if (outside.left < work.left || outside.top != cy - 200)
        return false;
    SetWindowPos(win, nullptr, cx - 300, cy - 200, 0, 0, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
    if (app.W != 600 || !responsive(1) || app.W <= 600 || !responsive(-1))
        return false;
    std::cout << "Odd-sized refit and work-area edge PASS" << std::endl;

    ShowWindow(win, SW_SHOWNOACTIVATE);
    for (bool full : {true, false}) {
        for (auto [fitted, steps] : {std::pair{false, -6}, {true, -6}, {false, 6}, {true, 6}}) {
            reset(600, 400);
            if (!fitted && !responsive(1))
                return false;
            float saved = app.z;
            if (full)
                app.action(Full);
            else
                ShowWindow(win, SW_MAXIMIZE);
            wheel(steps * WHEEL_DELTA);
            finish();
            if (full)
                app.action(Full);
            else
                ShowWindow(win, SW_RESTORE);
            float restored = app.z;
            bool smaller = responsive(-1), larger = responsive(1);
            if (std::abs(restored - saved) > .00001f || !smaller || !larger) {
                std::cerr << (full ? "Fullscreen" : "Maximized") << " fitted " << fitted << " steps " << steps << " scale "
                          << saved << " -> " << restored << " zoom responses " << smaller << "," << larger
                          << " viewport " << app.W << "x" << app.H << std::endl;
                return false;
            }
        }
    }
    std::cout << "Wheel recovery after zooming in fullscreen and maximized windows PASS" << std::endl;
    return true;
}

// Match zlib.adler32 over the reference BGRA frames without keeping a
// second uncompressed animation on disk. Reduce before the sums overflow.
static UINT frameChecksum(const Bytes &pixels) {
    UINT a = 1, b = 0;
    for (size_t start = 0; start < pixels.size(); start += 4096) {
        auto end = std::min(start + 4096, pixels.size());
        for (size_t i = start; i < end; ++i) {
            a += pixels[i];
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    return (b << 16) | a;
}

int wmain(int argc, wchar_t **argv) {
    // Keep every test HWND, including dialogs and native window-state tests,
    // on a private, non-interactive desktop for the lifetime of this process.
    // Never activate that desktop or fall back to the user's desktop.
    auto desktopName = L"MyPicTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    auto desktop = CreateDesktopW(desktopName.c_str(), nullptr, nullptr, 0,
                                  DESKTOP_CREATEWINDOW | DESKTOP_CREATEMENU | DESKTOP_READOBJECTS |
                                  DESKTOP_WRITEOBJECTS, nullptr);
    if (!desktop || !SetThreadDesktop(desktop)) {
        std::cerr << "Cannot isolate test desktop: " << GetLastError() << std::endl;
        return 286;
    }
    if (argc == 3 && wstring(argv[1]) == L"--design-check") {
        Apartment com;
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
    if (argc == 3 && wstring(argv[1]) == L"--gif-check") {
        Apartment com;
        auto animation = decode(argv[2], {});
        std::ifstream expected(Path(argv[2]).replace_extension(L".bgra"), std::ios::binary);
        for (auto &frame : animation->frames) {
            Bytes pixels(frame.pixels.size());
            if (!expected.read(reinterpret_cast<char *>(pixels.data()), pixels.size()) || frame.pixels != pixels)
                return 301;
        }
        return expected.peek() == EOF ? 0 : 302;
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
    if (argc == 3 && wstring(argv[1]) == L"--archive-fallback") {
        // A folder scan opens the reader on demand. Only the third member
        // has a bad checksum, so a single read of the second must succeed.
        Apartment com;
        auto pages = archiveImages(argv[2], {}, 0);
        if (pages.size() != 3)
            return 329;
        auto batch = retainArchiveBatch(pages[1], 1);
        auto bytes = archiveData(pages[1], {}, true);
        if (!batch || !bytes || archiveExtractCalls != 2 || archiveBatchBytes(pages[1]) != bytes->size())
            return 330;
        std::stop_source cancelled;
        cancelled.request_stop();
        try {
            archiveData(pages[1], cancelled.get_token(), false);
            return 331;
        } catch (HRESULT hr) {
            if (hr != E_ABORT)
                return 332;
        }
        if (archiveData(pages[1], {}, false) != bytes || archiveExtractCalls != 2)
            return 333;
        try {
            archiveData(pages[2], {}, false);
            return 334;
        } catch (HRESULT) {}
        return 0;
    }
    bool largeStill = argc == 3 && wstring(argv[1]) == L"--large-still";
    bool zoomTest = largeStill || (argc == 3 && (wstring(argv[1]) == L"--zoom-check" ||
                                                 wstring(argv[1]) == L"--zoom-check-hd"));
    bool playbackTest = argc == 3 && wstring(argv[1]) == L"--playback";
    bool gifStreamTest = argc == 3 && wstring(argv[1]) == L"--gif-stream";
    bool streamTest = gifStreamTest || (argc == 3 && wstring(argv[1]) == L"--webp-stream");
    bool rawWheel = argc == 3 && wstring(argv[1]) == L"--raw-wheel";
    bool rawModeTest = argc == 3 && wstring(argv[1]) == L"--raw-mode";
    bool preloadTest = argc == 3 && (wstring(argv[1]) == L"--preload-check" || wstring(argv[1]) == L"--preload-check-hd");
    bool archiveLimit = argc == 3 && wstring(argv[1]) == L"--archive-limit";
    bool archiveError = archiveLimit || (argc == 3 && wstring(argv[1]) == L"--archive-error");
    bool archiveWalk = argc == 3 && wstring(argv[1]) == L"--archive-walk";
    bool archiveTest = archiveError || archiveWalk || (argc == 3 && wstring(argv[1]) == L"--archive-check");
    bool mixedTest = argc == 3 && wstring(argv[1]) == L"--mixed-folders";
    bool perf = argc == 3 && wstring(argv[1]) == L"--benchmark";
    if (!perf && !mixedTest && !preloadTest && !rawWheel && !rawModeTest && !zoomTest && !playbackTest &&
        !streamTest && !archiveTest && argc != 2 &&
        !(argc == 3 && fs::is_regular_file(argv[1]) && fs::is_regular_file(argv[2])))
        return 1;
    if (wstring(argv[1]) == L"--focus-test" || wstring(argv[1]) == L"--window-state" ||
        wstring(argv[1]) == L"--settings" || wstring(argv[1]) == L"--zoom-alignment" ||
        wstring(argv[1]) == L"--small-drag" || wstring(argv[1]) == L"--wheel-bursts" ||
        wstring(argv[1]) == L"--reading" || playbackTest || streamTest)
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
    if (perf) {
        bool ok = benchmark(app, fs::absolute(argv[2]));
        DestroyWindow(hwnd);
        return ok ? 0 : 300;
    }
    if (wstring(argv[1]) == L"--wheel-bursts") {
        bool ok = wheelBursts(app);
        DestroyWindow(hwnd);
        return ok ? 0 : 313;
    }
    if (wstring(argv[1]) == L"--small-drag") {
        bool ok = smallWindowDrag(app);
        DestroyWindow(hwnd);
        return ok ? 0 : 312;
    }
    if (wstring(argv[1]) == L"--zoom-alignment") {
        bool ok = zoomAlignment(app);
        DestroyWindow(hwnd);
        return ok ? 0 : 299;
    }
    if (wstring(argv[1]) == L"--settings")
        return settingsTest(app) ? 0 : 214;
    if (preloadTest || zoomTest)
        app.rawMode = wstring(argv[1]).ends_with(L"-hd") ? RawMode::HighQuality : RawMode::Preview;
    if (largeStill) {
        bool ok = false;
        try {
            ok = largeStillCheck(app, argv[2]);
        } catch (HRESULT hr) {
            std::cerr << "Large still HRESULT " << std::hex << hr << std::endl;
        }
        DestroyWindow(hwnd);
        return ok ? 0 : 317;
    }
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
        if (!zoomTrailPixels() || !followEdgePixels())
            return 284;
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
        for (auto mode : {BorderFixed, BorderFollow}) {
            App viewer;
            HWND w = create(viewer);
            viewer.readControls();
            viewer.action(EscRestoreBorder);
            viewer.action(mode);
            SendMessage(w, WM_KEYDOWN, VK_ESCAPE, 0);
            if (!IsWindow(w) || viewer.borderless() || !(GetWindowLongPtr(w, GWL_STYLE) & WS_CAPTION))
                return 305;
            SendMessage(w, WM_KEYDOWN, 'B', 0);
            if (viewer.borderMode != mode)
                return 306;
            viewer.action(EscCloseWindow);
            viewer.fullscreen();
            SendMessage(w, WM_KEYDOWN, VK_ESCAPE, 0);
            SendMessage(w, WM_KEYDOWN, VK_ESCAPE, 1LL << 30);
            if (!IsWindow(w) || viewer.full || viewer.borderMode != mode)
                return 307;
            SendMessage(w, WM_KEYDOWN, VK_ESCAPE, 0);
            if (IsWindow(w))
                return 308;
            App reopened;
            auto restored = create(reopened);
            reopened.readControls();
            reopened.restoreWindowState(SW_SHOWNORMAL);
            if (reopened.borderMode != mode || !reopened.selected(EscCloseWindow))
                return 309;
            SendMessage(restored, WM_KEYDOWN, 'B', 0);
            if (!IsWindow(restored) || reopened.borderless())
                return 310;
            SendMessage(restored, WM_KEYDOWN, VK_ESCAPE, 0);
            if (IsWindow(restored))
                return 311;
        }
        std::cout << "Borderless Esc restore/close, fullscreen priority, repeat and saved mode PASS" << std::endl;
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
            RECT outer{}, inner{};
            GetWindowRect(hwnd, &outer);
            GetClientRect(hwnd, &inner);
            auto original = std::move(app.g);
            auto target = memoryCanvas(app);
            app.paint();
            WICRect sample{inner.right / 2, 6, 1, 1};
            BYTE pixel[4]{};
            check(target->CopyPixels(&sample, 4, 4, pixel));
            app.g = std::move(original);
            BOOL rendered = FALSE;
            DwmGetWindowAttribute(hwnd, DWMWA_NCRENDERING_ENABLED, &rendered, sizeof(rendered));
            return !rendered && inner.bottom == outer.bottom - outer.top &&
                   pixel[0] == 255 && pixel[1] == 255 && pixel[2] == 255;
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
            if (!dlg || !IsWindowEnabled(GetDlgItem(dlg, IDOK)) || about.checking || about.status != L"版本更新")
                return 92;
            RECT previous{};
            for (int id : {IDC_RELEASES, IDC_GITEE_RELEASES, IDOK, IDCANCEL}) {
                auto button = GetDlgItem(dlg, id);
                RECT bounds{};
                wchar_t label[32]{};
                if (!button || !GetWindowRect(button, &bounds) || !GetWindowText(button, label, 32) ||
                    (id != IDC_RELEASES && bounds.left <= previous.right) ||
                    (id == IDC_RELEASES && wstring(label) != L"GitHub 发布页") ||
                    (id == IDC_GITEE_RELEASES && wstring(label) != L"Gitee 发布页"))
                    return 92;
                previous = bounds;
            }
            // A worker from a previous dialog may finish after reopening.
            // Even a ready reply must stay idle until the user clicks Check.
            reply.set_value(tag);
            SendMessage(dlg, WM_TIMER, 1, 0);
            if (!job.valid() || about.status != L"版本更新")
                return 92;
            SendDlgItemMessage(dlg, IDOK, BM_CLICK, 0, 0);
            if (!about.checking || IsWindowEnabled(GetDlgItem(dlg, IDOK)) || about.status != L"正在检查更新…")
                return 92;
            SendMessage(dlg, WM_TIMER, 1, 0);
            if (about.checking || job.valid() || !IsWindowEnabled(GetDlgItem(dlg, IDOK)) ||
                about.newer != (*tag == L'v') ||
                about.status != (!*tag ? L"无法检查更新" : about.newer ? L"发现新版本" : L"已是最新版本"))
                return 93;
            DestroyWindow(dlg);
        }
        std::cout << "About dialog, GitHub/Gitee buttons and manual update states PASS" << std::endl;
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
            if (app.transitionActive())
                app.waitTransitionFrame();
            else
                Sleep(5);
        }
        return true;
    };
    if (streamTest) {
        app.preferences.clear();
        app.preload = false;
        app.files = {ImageFile(argv[2])};
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        auto fail = [&](int line) {
            std::cerr << "Stream failure at " << line << ", frame " << app.frame << std::endl;
            return 316;
        };
        app.request();
        if (!wait([&] { return !app.loading; }) || !app.animated() || !app.pic->stream)
            return fail(__LINE__);
        const auto &img = *app.pic;
        UINT count = UINT(img.frames.size());
        size_t frameSize = size_t(img.width) * img.height * 4, maxResident = 0;
        auto at = [&](UINT i) { return wait([&] { return !app.playback.waiting && app.frame == i; }); };
        app.seekFrame(0);
        std::cout << img.width << "x" << img.height << ", " << count << " frames, expanded bytes "
                  << img.size() << std::endl;
        // Compare with sequential Pillow (GIF) or libwebp output, including
        // blends and disposals, without retaining a second full animation.
        int time = 0;
        std::vector<UINT> samples;
        std::map<uintptr_t, UINT> buffers;
        size_t warmCommit = 0;
        {
            std::ifstream reference;
            Bytes bytes;
            std::unique_ptr<WebPAnimDecoder, decltype(&WebPAnimDecoderDelete)> decoder(nullptr, WebPAnimDecoderDelete);
            if (gifStreamTest) {
                reference.open(Path(argv[2]).replace_extension(L".ref"));
                if (!reference)
                    return fail(__LINE__);
            } else {
                std::ifstream input(Path(argv[2]), std::ios::binary | std::ios::ate);
                auto n = input.tellg();
                if (n <= 0 || n > std::streamoff(512ull << 20))
                    return fail(__LINE__);
                bytes.resize(static_cast<size_t>(n));
                input.seekg(0);
                if (!input.read(reinterpret_cast<char *>(bytes.data()), n))
                    return fail(__LINE__);
                WebPData data{bytes.data(), bytes.size()};
                WebPAnimDecoderOptions options{};
                if (!WebPAnimDecoderOptionsInit(&options))
                    return fail(__LINE__);
                options.color_mode = MODE_bgrA;
                decoder.reset(WebPAnimDecoderNew(&data, &options));
                if (!decoder)
                    return fail(__LINE__);
            }
            for (UINT i = 0; i < count; ++i) {
                if (i)
                    app.action(NextFrame);
                if (!at(i) || !app.paused || img.frames[i].pixels.size() != frameSize)
                    return fail(__LINE__);
                const auto &current = img.frames[i];
                samples.push_back(frameChecksum(current.pixels));
                if (gifStreamTest) {
                    UINT delay, checksum;
                    if (!(reference >> delay >> checksum) || current.delay != delay || samples.back() != checksum)
                        return fail(__LINE__);
                    time += delay;
                    // Catch memory retained inside WIC as well as the viewer's
                    // own cache. Sample private commit after the cache is warm.
                    if (i == count / 3 || i + 1 == count) {
                        PROCESS_MEMORY_COUNTERS mem{};
                        if (!GetProcessMemoryInfo(GetCurrentProcess(), &mem, sizeof(mem)))
                            return fail(__LINE__);
                        if (i == count / 3)
                            warmCommit = mem.PeakPagefileUsage;
                        else
                            std::cout << "GIF peak commit growth in bytes "
                                      << mem.PeakPagefileUsage - warmCommit << std::endl;
                    }
                } else {
                    BYTE *pixels = nullptr;
                    int previous = time;
                    if (!WebPAnimDecoderGetNext(decoder.get(), &pixels, &time) ||
                        current.delay != UINT(std::max(10, time - previous)) ||
                        std::memcmp(pixels, current.pixels.data(), frameSize) != 0)
                        return fail(__LINE__);
                }
                size_t resident = 0;
                for (const auto &f : img.frames)
                    resident += f.pixels.capacity();
                ++buffers[uintptr_t(img.frames[i].pixels.data())];
                maxResident = std::max(maxResident, resident);
                if (resident > frameSize * 9)
                    return fail(__LINE__);
            }
            if ((decoder && WebPAnimDecoderHasMoreFrames(decoder.get())) ||
                (gifStreamTest && (reference >> std::ws).peek() != EOF))
                return fail(__LINE__);
        }
        std::cout << "All " << count << " frames match, " << time << " ms, max retained frame bytes "
                  << maxResident << ", " << buffers.size() << " pixel buffers used" << std::endl;
        if (buffers.size() > 9)
            return fail(__LINE__);
        auto bar = app.playbackBar();
        auto point = [&](float part) {
            return MAKELPARAM(std::lround((bar.start() + (bar.end() - bar.start()) * part) * app.dpi),
                              std::lround((bar.seek.top + 10) * app.dpi));
        };
        SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, point(.25f));
        for (int i = 1; i <= 40; ++i)
            SendMessage(hwnd, WM_MOUSEMOVE, MK_LBUTTON, point((i % 11) / 10.f));
        SendMessage(hwnd, WM_LBUTTONUP, 0, point(1.01f));
        if (!at(count - 1) || !app.paused || app.playback.seeking)
            return fail(__LINE__);
        for (UINT i : {0u, count / 3, count - 1, 1u, count / 2, 0u}) {
            app.seekFrame(count - 2);
            app.seekFrame(i);
            if (!at(i))
                return fail(__LINE__);
            if (frameChecksum(img.frames[i].pixels) != samples[i])
                return fail(__LINE__);
        }
        app.action(PreviousFrame);
        if (!at(count - 1))
            return fail(__LINE__);
        app.action(NextFrame);
        if (!at(0))
            return fail(__LINE__);
        // Wait through a complete normal-speed loop for short test clips.
        if (time > 0 && time <= 20000) {
            UpdateWindow(hwnd);
            auto start = GetTickCount64();
            app.action(Pause);
            // Observe every dispatch instead of sampling after each batch of
            // messages. Record frame changes and actual offscreen paints separately.
            UINT seen = 0, painted = 0, last = 0, lastPaint = 0;
            do {
                if (app.paused || GetTickCount64() - start > 30000)
                    return fail(__LINE__);
                MSG msg{};
                if (!PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
                    continue;
                }
                DispatchMessage(&msg);
                if (app.frame != last) {
                    ++seen;
                    if (app.frame != (last + 1) % count)
                        std::cout << "Skipped " << last << " -> " << app.frame << " at "
                                  << GetTickCount64() - start << " ms" << std::endl;
                    last = app.frame;
                }
                if (msg.hwnd == hwnd && msg.message == WM_PAINT && lastPaint != app.frame && app.g.bitmap) {
                    ++painted;
                    if (app.frame < lastPaint)
                        break;
                    lastPaint = app.frame;
                }
            } while (true);
            app.action(Pause);
            std::cout << "Normal loop " << GetTickCount64() - start << " ms, " << seen
                      << " frame changes, " << painted << " offscreen paints" << std::endl;
        }
        app.action(RateLast);
        app.action(Pause);
        UINT current = app.frame;
        if (!wait([&] { return app.frame != current; }))
            return fail(__LINE__);
        app.seekFrame(count - 1);
        app.files.emplace_back(L"artwork/viewer.png");
        app.action(Next);
        if (!wait([&] { return !app.loading; }) || !app.pic || app.pic->stream || app.animated() ||
            app.frame || app.playback.waiting || app.playback.decoding)
            return fail(__LINE__);
        PROCESS_MEMORY_COUNTERS counters{};
        GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
        std::cout << "Seek, loop, 4x and navigation PASS, test peak working set "
                  << counters.PeakWorkingSetSize / 1024 << " KiB" << std::endl;
        DestroyWindow(hwnd);
        return 0;
    }
    if (playbackTest) {
        // animation_check.py supplies two five-frame animations and a still.
        app.preferences.clear();
        app.includeSubfolders = false;
        app.action(BorderOff);
        SetWindowPos(hwnd, nullptr, 0, 0, LONG(600 * app.dpi), LONG(440 * app.dpi),
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        app.open(argv[2]);
        auto fail = [&](int line) {
            std::cerr << "Playback failure at " << line << ", image " << app.index << ", frame "
                      << app.frame << ", paused " << app.paused << ", speed " << app.playback.rate << std::endl;
            return 315;
        };
        auto ready = [&](size_t i) {
            return wait([&] { return !app.loading && app.pic && app.displayedIndex == i && app.files.size() == 3; });
        };
        auto key = [&](WPARAM k) { SendMessage(hwnd, WM_KEYDOWN, k, 0); };
        auto mouse = [&](UINT message, float x, float y) {
            SendMessage(hwnd, message, message == WM_LBUTTONDOWN ? MK_LBUTTON : 0,
                        MAKELPARAM(std::lround(x * app.dpi), std::lround(y * app.dpi)));
        };
        auto click = [&](D2D1_RECT_F r, bool twice = false) {
            float x = (r.left + r.right) / 2, y = (r.top + r.bottom) / 2;
            mouse(WM_MOUSEMOVE, x, y);
            mouse(twice ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN, x, y);
            mouse(WM_LBUTTONUP, x, y);
        };
        for (int width : {68, 130, 176, 256, 355, 448, 700}) {
            PlaybackBar compact(float(width), 200, true);
            if (compact.hit((compact.toggle.left + compact.toggle.right) / 2, 170) != PlaybackBar::Toggle ||
                compact.panel.left < 6 || compact.panel.right > width - 6 ||
                (compact.seek.right && (compact.end() <= compact.start() ||
                    compact.frameAt(compact.start(), 10000) != 0 || compact.frameAt(compact.end(), 10000) != 9999)))
                return fail(__LINE__);
        }
        for (size_t index : {0u, 1u}) {
            if (!ready(index) || app.pic->frames.size() != 5 || !app.showPlayback() || app.paused ||
                !wait([&] { return app.frame > 0; }))
                return fail(__LINE__);
            auto bar = app.playbackBar();
            if (!bar.counter.right || app.bottom() / app.dpi > bar.panel.top ||
                bar.panel.bottom > app.infoTop() / app.dpi)
                return fail(__LINE__);
            ActionsMenu menu(app.colors, GetDpiForWindow(hwnd));
            app.populateMenu(menu);
            if (!menuTest(app, menu))
                return fail(__LINE__);
            click(bar.toggle);
            UINT frozen = app.frame;
            SendMessage(hwnd, WM_TIMER, 1, 0);
            if (!app.paused || app.frame != frozen)
                return fail(__LINE__);
            float y = (bar.seek.top + bar.seek.bottom) / 2;
            mouse(WM_LBUTTONDOWN, bar.start(), y);
            if (!app.playback.seeking || app.frame || app.drag || GetCapture() != hwnd)
                return fail(__LINE__);
            mouse(WM_MOUSEMOVE, bar.end() + 70, y - 80);
            if (app.frame != 4)
                return fail(__LINE__);
            mouse(WM_LBUTTONUP, bar.end(), y);
            if (app.playback.seeking || GetCapture() == hwnd || !app.paused)
                return fail(__LINE__);
            click(bar.forward);
            if (app.frame != 0 || !app.paused)
                return fail(__LINE__);
            key(VK_OEM_COMMA);
            if (app.frame != 4)
                return fail(__LINE__);
            click(bar.back, true);
            if (app.frame != 3 || app.full)
                return fail(__LINE__);

            // Read back the actual bitmap after stepping and the two halves of the progress bar.
            auto target = memoryCanvas(app);
            app.g.initUi();
            auto pixel = [&](float x, float y) {
                WICRect r{int(x), int(y), 1, 1};
                UINT color = 0;
                check(target->CopyPixels(&r, 4, 4, reinterpret_cast<BYTE *>(&color)));
                return color & 0xffffffu;
            };
            app.paint();
            key(VK_OEM_PERIOD);
            key(VK_OEM_PERIOD);
            app.paint();
            if (app.frame || pixel(app.W / 2, app.bottom() / 2) != 0xdc3020)
                return fail(__LINE__);
            click(bar.seek);
            app.paint();
            auto track = [&](float fraction) {
                return pixel((bar.start() + fraction * (bar.end() - bar.start())) * app.dpi, y * app.dpi);
            };
            if (app.frame != 2 || pixel(app.W / 2, app.bottom() / 2) != 0x2244cc ||
                track(.25f) != app.colors.accent || track(.75f) != app.colors.muted)
                return fail(__LINE__);
            app.g = Graphics{};
            for (int i = 0; i < int(std::size(Playback::rates)); ++i) {
                app.action(Action(RateFirst + i));
                if (!app.paused || app.frame != 2 || app.playback.rate != i)
                    return fail(__LINE__);
            }
            using namespace std::chrono;
            key(VK_OEM_5);
            key(VK_OEM_4);
            if (app.playback.duration(120) != milliseconds(160))
                return fail(__LINE__);
            key(VK_OEM_6);
            if (app.playback.duration(120) != milliseconds(120))
                return fail(__LINE__);
            Playback clock;
            clock.rate = int(std::size(Playback::rates)) - 1;
            auto now = Playback::Clock::now();
            clock.due = now;
            if (clock.advance(*app.pic, 0, now + milliseconds(49)) != 2 ||
                clock.due != now + milliseconds(80))
                return fail(__LINE__);
            key(VK_SPACE);
            if (app.paused || !wait([&] { return app.frame != 2; }))
                return fail(__LINE__);
            app.action(RateFirst);
            click(bar.forward);
            if (!app.paused || app.playback.rate != 0)
                return fail(__LINE__);
            app.action(InfoOff);
            if (app.playbackBar().panel.bottom > app.button(0).top)
                return fail(__LINE__);
            app.action(InfoAll);
            for (auto mode : {BorderFixed, BorderFollow, Full}) {
                app.action(mode);
                bar = app.playbackBar();
                if (!app.imageOnly() || app.showPlayback())
                    return fail(__LINE__);
                click(bar.forward);
                if (!app.showPlayback() || app.drag || !app.paused)
                    return fail(__LINE__);
                mouse(WM_LBUTTONDOWN, bar.end(), bar.seek.top + 10);
                if (app.frame != 4 || !app.playback.seeking)
                    return fail(__LINE__);
                ReleaseCapture();
                mouse(WM_MOUSEMOVE, 100, 100);
                if (app.playback.seeking || app.showPlayback())
                    return fail(__LINE__);
            }
            app.action(Full);
            app.action(BorderOff);
            bar = app.playbackBar();
            mouse(WM_LBUTTONDOWN, bar.start(), bar.seek.top + 10);
            app.action(Next);
            if (app.playback.seeking || GetCapture() == hwnd || !ready(index + 1) ||
                app.paused || app.playback.rate != 0)
                return fail(__LINE__);
            if (app.animated())
                key(VK_OEM_5);
        }
        key(VK_SPACE);
        key(VK_OEM_PERIOD);
        if (app.animated() || app.showPlayback() || app.bottom() != app.infoTop() || app.paused || app.frame)
            return fail(__LINE__);
        DestroyWindow(hwnd);
        std::cout << "GIF/WebP playback, step, seek, rate, actual frame pixels and overlay modes PASS" << std::endl;
        return 0;
    }
    if (wstring(argv[1]) == L"--reading") {
        using Mode = App::ReadingMode;
        auto folder = app.preferences.parent_path() / (L"reading-" + std::to_wstring(GetCurrentProcessId()));
        if (!fs::create_directory(folder))
            return 314;
        constexpr SIZE sizes[] = {{240, 1920}, {1920, 240}, {300, 600}, {600, 300}, {300, 601}, {601, 300}};
        auto file = [&](int i) { return folder / (std::to_wstring(i) + L".svg"); };
        for (int i = 0; i < int(std::size(sizes)); ++i) {
            std::ofstream svg(file(i));
            svg << "<svg xmlns='http://www.w3.org/2000/svg' width='" << sizes[i].cx << "' height='" << sizes[i].cy
                << "'><rect width='100%' height='100%' fill='white'/><rect width='40' height='40' fill='red'/></svg>";
        }
        app.preferences.clear();
        app.includeSubfolders = false;
        app.windowFollowsZoom = true;
        app.zoomWithCtrl = true;
        app.setWheelStep(25, false);
        app.preload = true;
        app.action(BorderOff);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        auto fail = [&](int line) {
            std::cerr << "Reading failure at " << line << ", image " << app.index << ", view "
                      << app.W << "x" << app.bottom() << ", z=" << app.z << ", offsets "
                      << app.dx << "," << app.dy << std::endl;
            return false;
        };
        auto loadedAt = [&](size_t pos, Mode mode) {
            return wait([&] { return !app.loading && app.pic && app.displayedIndex == pos &&
                                     app.index == pos && app.files.size() == std::size(sizes); }) &&
                   app.reading.mode == mode && app.fit == (mode == Mode::Normal);
        };
        auto key = [&](int vk) { SendMessage(hwnd, WM_KEYDOWN, vk, 0); };
        auto wheel = [&](int flags, int delta) {
            POINT p{LONG(app.W / 3), LONG(app.bottom() / 3)};
            ClientToScreen(hwnd, &p);
            SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(flags, WORD(delta)), MAKELPARAM(p.x, p.y));
        };
        auto top = [&] { return std::abs(app.iw() * app.z - app.W) < .01f &&
                                std::abs(app.bottom() / 2 + app.dy - app.ih() * app.z / 2) < .01f; };
        auto left = [&] { return std::abs(app.ih() * app.z - app.bottom()) < .01f &&
                                 std::abs(app.W / 2 + app.dx - app.iw() * app.z / 2) < .01f; };
        auto exercise = [&] {
            app.open(folder);
            if (!loadedAt(0, Mode::Tall) || !top() || !wait([&] { return app.tile && app.g.detail; }))
                return fail(__LINE__);
            if (app.tile->area.y != 0 || app.tile->area.h >= app.pic->sourceHeight())
                return fail(__LINE__);
            key(VK_DOWN);
            float progress = app.reading.y;
            if (progress <= 0 || progress >= 1)
                return fail(__LINE__);
            SetWindowPos(hwnd, nullptr, 0, 0, 930, 710, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
            key(VK_F11);
            if (!app.full || std::abs(app.iw() * app.z - app.W) > .01f ||
                std::abs(app.dy / (app.ih() * app.z - app.bottom()) - (.5f - progress)) > .00001f)
                return fail(__LINE__);
            key(VK_ESCAPE);
            key(VK_END); // File navigation remains available.
            if (!loadedAt(5, Mode::Wide) || !left())
                return fail(__LINE__);
            key(VK_HOME);
            if (!loadedAt(0, Mode::Tall) || !top())
                return fail(__LINE__);
            for (int i = 0; i < 150; ++i)
                key(VK_DOWN);
            wheel(MK_SHIFT, -120);
            if (app.index != 0 || app.reading.y != 1 || !wait([&] { return app.tile && app.g.detail &&
                app.tile->area.y + app.tile->area.h == app.pic->sourceHeight(); }))
                return fail(__LINE__);
            key('0');
            if (app.reading || !app.fit || std::abs(app.ih() * app.z - app.bottom()) > .01f)
                return fail(__LINE__);
            key('W');
            if (!top() || app.reading.mode != Mode::Tall)
                return fail(__LINE__);
            key('R');
            if (app.reading.mode != Mode::Wide || !left())
                return fail(__LINE__);
            key('L');
            if (app.reading.mode != Mode::Tall || !top())
                return fail(__LINE__);
            app.pic->orientation = 6;
            bool rotated = app.readingMode() == Mode::Wide;
            app.pic->orientation = 1;
            if (!rotated)
                return fail(__LINE__);
            std::cout << "Tall reading, edge detail, resize, fullscreen, rotation and reset PASS" << std::endl;
            wheel(0, -120);
            if (!loadedAt(1, Mode::Wide) || !left())
                return fail(__LINE__);
            for (auto mode : {BorderOff, BorderFixed, BorderFollow}) {
                app.action(mode);
                key('H');
                if (!left())
                    return fail(__LINE__);
                auto width = app.W, height = app.H, scale = app.z, x = app.dx;
                SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(320, 160));
                SendMessage(hwnd, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(200, 160));
                SendMessage(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(200, 160));
                if (std::abs(app.dx - x + 120) > .01f || app.dy != 0)
                    return fail(__LINE__);
                for (int i = 0; i < 150; ++i)
                    key(VK_RIGHT);
                wheel(MK_SHIFT, -120);
                if (app.reading.x != 1 || app.index != 1 || app.loading)
                    return fail(__LINE__);
                key(VK_LEFT);
                if (app.reading.x >= 1 || app.index != 1)
                    return fail(__LINE__);
                wheel(MK_CONTROL, 120);
                if (!wait([&] { return !app.zoomMotion; }) || std::abs(app.z / scale - 1.25f) > .00001f ||
                    !app.reading || app.W != width || app.H != height)
                    return fail(__LINE__);
            }
            key('0');
            key('H');
            if (!left() || app.iw() * app.z <= app.W)
                return fail(__LINE__);
            app.zoomWithCtrl = false;
            auto before = app.z;
            wheel(0, 120);
            if (!wait([&] { return !app.zoomMotion; }) || app.z <= before || app.index != 1)
                return fail(__LINE__);
            wheel(MK_CONTROL, -120);
            if (!loadedAt(2, Mode::Normal))
                return fail(__LINE__);
            key(VK_RIGHT);
            if (!loadedAt(3, Mode::Normal))
                return fail(__LINE__);
            key(VK_NEXT);
            if (!loadedAt(4, Mode::Tall) || !top())
                return fail(__LINE__);
            key(VK_NEXT);
            if (!loadedAt(5, Mode::Wide) || !left())
                return fail(__LINE__);
            std::cout << "Wide reading, dragging, both wheel mappings and strict 1:2 / 2:1 thresholds PASS" << std::endl;
            return true;
        };
        bool ok = exercise();
        DestroyWindow(hwnd);
        for (int i = 0; i < int(std::size(sizes)); ++i)
            fs::remove(file(i));
        fs::remove(folder);
        return ok ? 0 : 314;
    }
    if (mixedTest) {
        Path root = fs::absolute(argv[2]);
        if (auto tar = root / "book.tar.gz"; fs::is_regular_file(tar)) {
            auto cache = std::make_shared<PackedTarCache>();
            auto members = archiveImages(tar, {}, 2, cache);
            if (members.size() != 3 || cache->load() || !archiveData(members[0], {}, false))
                return 287;
            auto opened = cache->load();
            if (!opened || !archiveData(members[1], {}, true) || cache->load() != opened)
                return 288;
            std::stop_source cancelled;
            cancelled.request_stop();
            try {
                archiveImages(tar, cancelled.get_token());
                return 289;
            } catch (HRESULT hr) {
                if (hr != E_ABORT)
                    return 290;
            }
        }
        app.preferences.clear();
        app.includeSubfolders = true;
        app.includeArchives = app.allDepths = false;
        app.subfolderDepth = 1;
        auto at = [&](size_t count, size_t pos) {
            return wait([&] { return !app.loading && !app.rescanning && app.pic &&
                                     app.files.size() == count && app.index == pos; });
        };
        app.open(root);
        if (!at(1, 0))
            return 240;
        app.action(ToggleArchives);
        if (!at(2, 0) || app.files[1].path != L"cover.png")
            return 241;
        app.action(Next);
        if (!at(2, 1) || !app.currentArchive())
            return 242;
        app.setSubfolderDepth(2);
        if (!at(4, 1) || app.files[2].path != Path(L"album/2.png") ||
            app.files[3].diskPath() != root / "sub/book.cbz")
            return 243;
        app.action(Next);
        if (!at(4, 2))
            return 244;
        app.action(Refresh);
        if (!at(4, 2) || app.browseRoot != root || app.browsingArchive)
            return 245;
        wchar_t caption[1024]{};
        GetWindowText(hwnd, caption, int(std::size(caption)));
        if (wstring(caption).find(L"album\\2.png") == wstring::npos)
            return 246;
        auto dc = GetDC(hwnd);
        Path deep = L"C:\\" + wstring(150, L'A') + L"\\album\\2.png";
        auto shortPath = App::captionPath(dc, deep, 180);
        ReleaseDC(hwnd, dc);
        if (!shortPath.ends_with(L"album\\2.png") || shortPath.find(L'…') == wstring::npos)
            return 247;
        app.action(DepthAll);
        if (!at(7, 2) || app.files[3].path != Path(L"album/deep/3.png"))
            return 248;
        for (size_t pos = 3; pos <= 5; ++pos) {
            app.action(Next);
            if (!at(7, pos))
                return 250;
        }
        app.action(Refresh);
        if (!at(7, 5) || app.files[5].diskPath() != root / "sub/book.cbz")
            return 251;
        app.action(ToggleArchives);
        if (!at(1, 0) || app.currentArchive())
            return 249;
        DestroyWindow(hwnd);
        std::cout << "Mixed archives, depth, navigation, refresh and caption PASS\n";
        return 0;
    }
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
            fs::copy_file(L"artwork/screenshot.png", p);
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
        auto equalFit = app.previewBounds();
        if (double(equalFit.cx) / app.pic->displayWidth() <= double(equalFit.cy) / app.pic->displayHeight())
            ++equalFit.cy;
        else
            ++equalFit.cx;
        if (!app.loader.hasPreview(app.files[2], equalFit) || app.loader.hasPreview(app.files[2], {32, 32}))
            return 303;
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
        app.action(Fit);
        auto clickPoint = MAKELPARAM(int(app.W / 2), int(app.bottom() / 2));
        SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, clickPoint);
        SendMessage(hwnd, WM_MOUSEMOVE, MK_LBUTTON, clickPoint);
        SendMessage(hwnd, WM_LBUTTONUP, 0, clickPoint);
        if (!app.fit || app.drag)
            return 304;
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
        using FrameClock = std::chrono::steady_clock;
        struct ZoomProbe {
            FrameClock::time_point last;
            std::vector<double> intervals;
            int sizes = 0;
            bool move = false;
            int paints = 0, stale = 0;
            bool inspect = false;
        } probe;
        auto observe = +[](HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) -> LRESULT {
            auto &state = *reinterpret_cast<ZoomProbe *>(data);
            auto &viewer = *reinterpret_cast<App *>(GetWindowLongPtr(window, GWLP_USERDATA));
            if (msg == zoomLayerSubmitted || (msg == WM_SIZE && !viewer.zoomLayered)) {
                ++state.sizes;
                if (state.inspect) {
                    auto result = msg == zoomLayerSubmitted ? 0 : DefSubclassProc(window, msg, wp, lp);
                    auto now = FrameClock::now();
                    state.intervals.push_back(std::chrono::duration<double, std::milli>(now - state.last).count());
                    state.last = now;
                    if (msg == WM_SIZE)
                        UpdateWindow(window);
                    bool current = msg == zoomLayerSubmitted ? zoomLayerMatches(window, lp) :
                                   viewer.g.width == LOWORD(lp) && viewer.g.height == HIWORD(lp);
                    if (!current || viewer.fullPaint)
                        ++state.stale;
                    return result;
                }
            }
            if (msg == WM_PAINT)
                ++state.paints;
            if (msg == WM_NCLBUTTONDOWN && wp == HTCAPTION) {
                state.move = true;
                return 0; // Intercept the native modal move loop during the test.
            }
            return DefSubclassProc(window, msg, wp, lp);
        };
        if (!SetWindowSubclass(hwnd, observe, 1, DWORD_PTR(&probe)))
            return 252;
        auto settled = [&] { return wait([&] { return !app.zoomMotion && !app.fullPaint; }); };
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
            UpdateWindow(hwnd);
            auto started = FrameClock::now();
            probe.paints = probe.sizes = probe.stale = 0;
            probe.intervals.clear();
            probe.last = FrameClock::now();
            probe.inspect = true;
            wheel(-120);
            if (!settled() || probe.sizes != App::transitionFrames)
                return 253;
            probe.inspect = false;
            std::cout << "Resize completion intervals (ms):";
            for (double ms : probe.intervals)
                std::cout << ' ' << std::round(ms * 10) / 10;
            std::cout << std::endl;
            std::cout << "Old-size targets during resize: " << probe.stale << std::endl;
            if (probe.stale)
                return 285;
            std::cout << "Zoom resize frames: " << probe.sizes << ", paints: " << probe.paints
                      << ", elapsed ms: " << std::chrono::duration<double, std::milli>(probe.last - started).count()
                      << std::endl;
            auto smaller = bounds();
            if (smaller.right - smaller.left >= start.right - start.left ||
                smaller.bottom - smaller.top >= start.bottom - start.top ||
                std::abs(app.z / originalZoom - .8f) > .0001f || app.index != 1)
                return 228;
            auto resizeCorner = [&](RECT proposed) {
                SendMessage(hwnd, WM_ENTERSIZEMOVE, 0, 0);
                SendMessage(hwnd, WM_SIZING, WMSZ_BOTTOMRIGHT, LPARAM(&proposed));
                SetWindowPos(hwnd, nullptr, proposed.left, proposed.top, proposed.right - proposed.left,
                             proposed.bottom - proposed.top, SWP_NOACTIVATE | SWP_NOZORDER);
                SendMessage(hwnd, WM_EXITSIZEMOVE, 0, 0);
            };
            auto relativeScale = [&] { return app.z / app.fitScale(); };
            auto beforeDrag = relativeScale();
            // A burst past the minimum must still use all six cosine samples.
            float beforeMinimum = app.z;
            wheel(-120 * 14);
            if (!app.zoomMotion)
                return 280;
            float floor = app.zoomMotion->target;
            for (unsigned i = 1; i <= App::transitionFrames; ++i) {
                if (!app.zoomMotion)
                    return 280;
                if (i == 3)
                    wheel(-10); // Already aiming at the minimum. Do not restart.
                app.stepZoom();
                if (std::abs(app.z - (beforeMinimum + (floor - beforeMinimum) * zoomProgress[i])) > .00001)
                    return 280;
            }
            auto minimum = app.minWindowSize();
            auto atMin = bounds();
            auto w = atMin.right - atMin.left, h = atMin.bottom - atMin.top;
            if (app.zoomMotion || app.z != floor || floor >= beforeMinimum ||
                (w != minimum.x && h != minimum.y) || relativeScale() < .95f)
                return 280;
            probe.sizes = 0;
            wheel(-120);
            wheel(-10);
            SendMessage(hwnd, WM_KEYDOWN, VK_SUBTRACT, 0);
            app.action(Minus);
            auto blocked = bounds();
            if (app.zoomMotion || probe.sizes || app.z != floor || !EqualRect(&blocked, &atMin))
                return 280;
            std::cout << "Minimum " << w << "x" << h << " at " << floor << ", extra zoom-out blocked" << std::endl;
            auto beforeFull = app.z;
            auto fillsViewport = [&] {
                UpdateWindow(hwnd);
                auto image = app.displayedView();
                auto a = image.transform.TransformPoint(Point2F(0, 0));
                auto b = image.transform.TransformPoint(Point2F(float(app.pic->sourceWidth()), float(app.pic->sourceHeight())));
                float w = std::abs(b.x - a.x), h = std::abs(b.y - a.y);
                return image.image && std::abs(a.x + b.x - app.W) < 1 &&
                       std::abs(a.y + b.y - app.bottom()) < 1 && w <= app.W + 1 && h <= app.bottom() + 1 &&
                       (std::abs(w - app.W) < 1 || std::abs(h - app.bottom()) < 1);
            };
            if (mode == BorderOff) {
                for (int i = 0; i < buttonCount; ++i) {
                    if (buttons[i].action != Full)
                        continue;
                    auto r = app.button(i);
                    auto point = MAKELPARAM(int((r.left + r.right) * app.dpi / 2),
                                            int((r.top + r.bottom) * app.dpi / 2));
                    SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, point);
                    SendMessage(hwnd, WM_LBUTTONUP, 0, point);
                }
            } else
                SendMessage(hwnd, WM_KEYDOWN, VK_F11, 0);
            std::cout << "Fullscreen fraction of fit: " << relativeScale() << std::endl;
            if (!app.full || !fillsViewport() || app.z <= beforeFull)
                return 278;
            std::cout << "Fullscreen scale " << beforeFull << " -> " << app.z;
            SendMessage(hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
            std::cout << " -> " << app.z << std::endl;
            if (app.full || std::abs(app.z - beforeFull) > .0001f)
                return 279;
            ShowWindow(hwnd, SW_MAXIMIZE);
            if (!fillsViewport())
                return 281;
            ShowWindow(hwnd, SW_RESTORE);
            if (std::abs(app.z - beforeFull) > .0001f)
                return 282;
            wheel(120);
            if (!settled() || std::abs(app.z / beforeFull - 1.25f) > .0001f)
                return 283;
            app.zoom(beforeMinimum, app.W / 2, app.bottom() / 2);
            if (!settled())
                return 283;
            auto larger = smaller;
            larger.right += 100;
            larger.bottom += 60;
            resizeCorner(larger);
            std::cout << "Relative scale after wheel and corner drag: " << beforeDrag << " -> "
                      << relativeScale() << std::endl;
            if (std::abs(relativeScale() - beforeDrag) > .0001f || app.zoomMotion)
                return 275;
            resizeCorner(smaller);
            if (std::abs(relativeScale() - beforeDrag) > .0001f)
                return 276;
            probe.move = false;
            SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(int(app.W / 2), int(app.bottom() / 2)));
            if (probe.move != (mode != BorderOff) || app.drag != (mode == BorderOff))
                return 254;
            SendMessage(hwnd, WM_LBUTTONUP, 0, 0);
            probe.sizes = 0;
            wheel(120);
            if (!settled() || probe.sizes != App::transitionFrames) {
                std::cout << "Incomplete zoom: " << probe.sizes << " frames, " << app.W << "x" << app.H
                          << " image " << app.z * app.iw() << "x" << app.z * app.ih() << " offset "
                          << app.dx << "," << app.dy << std::endl;
                return 255;
            }
            auto restored = bounds();
            std::cout << "Round trip " << start.right-start.left << "x" << start.bottom-start.top
                      << " -> " << smaller.right-smaller.left << "x" << smaller.bottom-smaller.top
                      << " -> " << restored.right-restored.left << "x" << restored.bottom-restored.top
                      << " (base " << app.zoomBaseWidth << "," << app.zoomBaseHeight << ", z " << app.z << ")" << std::endl;
            if (std::abs((restored.right - restored.left) - (start.right - start.left)) > 1 ||
                std::abs((restored.bottom - restored.top) - (start.bottom - start.top)) > 1)
                return 229;
            probe.sizes = 0;
            for (int i = 0; i < 12; ++i)
                wheel(-10);
            if (probe.sizes || !settled() || probe.sizes != App::transitionFrames || std::abs(app.z / originalZoom - .8f) > .0001f ||
                !app.g.bitmap || app.g.width != UINT(app.W) || app.g.height != UINT(app.H))
                return 237;
            wheel(120);
            if (!settled())
                return 256;
            auto afterBurst = bounds();
            if (std::abs(afterBurst.left - restored.left) > 1 || std::abs(afterBurst.top - restored.top) > 1)
                return 257;
            if (mode == BorderOff) {
                auto clickZoom = [&](Action command) {
                    for (int i = 0; i < buttonCount; ++i) {
                        if (buttons[i].action != command)
                            continue;
                        auto r = app.button(i);
                        auto point = MAKELPARAM(int((r.left + r.right) * app.dpi / 2),
                                                int((r.top + r.bottom) * app.dpi / 2));
                        SendMessage(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, point);
                        SendMessage(hwnd, WM_LBUTTONUP, 0, point);
                    }
                };
                app.setWheelStep(50);
                probe.sizes = 0;
                clickZoom(Minus);
                if (!settled())
                    return 258;
                auto buttonScale = app.z / originalZoom;
                auto buttonFrames = probe.sizes;
                SendMessage(hwnd, WM_KEYDOWN, VK_ADD, 0);
                if (!settled())
                    return 259;
                auto keyScale = app.z / originalZoom;
                wheel(-120);
                app.stepZoom();
                clickZoom(Plus);
                if (!settled())
                    return 260;
                auto mixedScale = app.z / originalZoom;
                std::cout << "50% step: button scale " << buttonScale << ", frames " << buttonFrames
                          << ", key return " << keyScale << ", wheel + button return " << mixedScale << std::endl;
                if (std::abs(buttonScale - 1.f / 1.5f) > .0001f || buttonFrames != App::transitionFrames ||
                    std::abs(keyScale - 1) > .0001f || std::abs(mixedScale - 1) > .0001f)
                    return 261;
                app.action(Fit);
                wheel(-120);
                wheel(120);
                if (app.zoomMotion || !app.fit)
                    return 262;
                app.setWheelStep(0);
                wheel(-120);
                if (app.zoomMotion || !app.fit)
                    return 263;
                clickZoom(Minus);
                if (!settled() || std::abs(app.z / originalZoom - .8f) > .0001f)
                    return 264;
                app.action(Plus);
                if (!settled())
                    return 265;
                app.setWheelStep(25);
                afterBurst = bounds();
            }
            app.action(ZoomWindowFixed);
            auto checkFixed = [&](bool useWheel, int direction) {
                auto original = bounds();
                auto initial = app.z;
                auto anchor = useWheel ? Point2F(std::floor(.31f * app.W), std::floor(.68f * app.bottom()))
                                       : Point2F(app.W / 2, app.bottom() / 2);
                auto inverse = app.view();
                if (!inverse.Invert())
                    return false;
                auto source = inverse.TransformPoint(anchor);
                if (useWheel) {
                    POINT p{LONG(anchor.x), LONG(anchor.y)};
                    ClientToScreen(hwnd, &p);
                    SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(direction * WHEEL_DELTA)), MAKELPARAM(p.x, p.y));
                } else
                    app.action(direction > 0 ? Plus : Minus);
                if (!app.zoomMotion || app.z != initial)
                    return false;
                for (unsigned i = 1; i <= App::transitionFrames; ++i) {
                    if (!app.zoomMotion)
                        return false;
                    app.stepZoom();
                    auto r = bounds();
                    auto point = app.view().TransformPoint(source);
                    double expected = 1 + (direction > 0 ? .25 : -.20) * zoomProgress[i];
                    if (!EqualRect(&original, &r) || app.fullPaint || std::abs(app.z / initial - expected) > .00001 ||
                        std::abs(point.x - anchor.x) > .01f || std::abs(point.y - anchor.y) > .01f)
                        return false;
                }
                return !app.zoomMotion;
            };
            if (!checkFixed(true, 1) || !checkFixed(true, -1) || !checkFixed(false, 1))
                return 293;
            std::cout << "Fixed window: 6 frames, wheel and center anchors, cosine scale PASS" << std::endl;
            auto fixed = bounds();
            if (!EqualRect(&afterBurst, &fixed))
                return 230;
            auto fixedScale = app.z;
            resizeCorner(smaller);
            if (app.z != fixedScale)
                return 277;
            resizeCorner(afterBurst);
            app.action(ZoomWindowFollow);
        }
        // Exercise off-center wheel input, both size limits and a mode change
        // in the middle of a wheel animation, independently of monitor size.
        app.action(Fit);
        auto origin = bounds();
        float startScale = app.z;
        POINT anchor{LONG(app.W * .3f), LONG(app.bottom() * .7f)};
        auto inverse = app.view();
        if (!inverse.Invert())
            return 266;
        auto source = inverse.TransformPoint(Point2F(float(anchor.x), float(anchor.y)));
        POINT clientOrigin{};
        ClientToScreen(hwnd, &anchor);
        auto roll = [&](int delta) {
            SendMessage(hwnd, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(delta)), MAKELPARAM(anchor.x, anchor.y));
        };
        // A second detent adds its own cosine curve to the first one's remaining
        // frames. The first detent goes to 80%, the second from 80% to 64%.
        roll(-120);
        constexpr unsigned halfway = App::transitionFrames / 2;
        for (unsigned i = 0; i < halfway; ++i)
            app.stepZoom();
        roll(-120);
        for (unsigned i = 1; i <= App::transitionFrames; ++i) {
            double first = zoomProgress[std::min(halfway + i, App::transitionFrames)];
            double expected = 1 - .20 * first - .16 * zoomProgress[i];
            float previous = app.z;
            app.stepZoom();
            if (app.z >= previous || std::abs(app.z / startScale - expected) > .00001)
                return 287;
        }
        if (app.zoomMotion || !settled())
            return 287;
        std::cout << "Overlapping wheel cosine curves PASS" << std::endl;
        roll(240);
        if (!settled())
            return 288;
        // Interleave high-resolution wheel packets with actual frame updates.
        for (int direction : {-1, 1}) {
            for (int packet = 0; packet < 12; ++packet) {
                auto before = app.z;
                roll(10 * direction);
                app.stepZoom();
                if ((app.z - before) * direction < 0 || app.fullPaint)
                    return 289;
            }
            if (!settled() || std::abs(app.z / startScale - (direction < 0 ? .8f : 1.f)) > .0001f)
                return 290;
        }
        std::cout << "Interleaved fractional wheel steps PASS" << std::endl;
        for (int delta : {-120, 120}) {
            roll(delta);
            float drift = 0, initial = app.z;
            std::cout << "Wheel " << delta << " cumulative ratios:";
            for (unsigned i = 0; i < App::transitionFrames; ++i) {
                if (!app.zoomMotion)
                    return 267;
                double t = double(i + 1) / App::transitionFrames;
                double due = std::chrono::duration<double, std::milli>(app.transitionDeadline() - app.transitionStarted).count();
                if (std::abs(due - 100 * t) > .001)
                    return 292;
                app.stepZoom();
                float ratio = app.z / initial;
                std::cout << ' ' << ratio;
                if (std::abs(ratio - (1 + (delta > 0 ? .25 : -.20) * zoomProgress[i + 1])) > .00001)
                    return 291;
                auto point = app.view().TransformPoint(source);
                clientOrigin = {};
                ClientToScreen(hwnd, &clientOrigin);
                drift = std::max({drift, std::abs(point.x + clientOrigin.x - anchor.x),
                                  std::abs(point.y + clientOrigin.y - anchor.y)});
            }
            std::cout << std::endl << "Wheel " << delta << " max pointer drift (px): " << drift << std::endl;
            if (!settled() || drift > .025f)
                return 268;
        }
        auto returned = bounds();
        if (std::abs(returned.left - origin.left) > 1 || std::abs(returned.top - origin.top) > 1)
            return 270;
        for (int sign : {1, -1}) {
            roll(sign * 120 * 16);
            if (!settled())
                return 271;
            auto limit = bounds();
            float atLimit = app.z;
            roll(sign * 120);
            if (bool(app.zoomMotion) != (sign > 0) || !settled())
                return 294;
            auto unchanged = bounds();
            std::cout << "Limit " << sign << ": " << limit.right - limit.left << "x" << limit.bottom - limit.top
                      << ", scale " << atLimit << " -> " << app.z << ", motion " << bool(app.zoomMotion) << std::endl;
            if (app.zoomMotion || !EqualRect(&limit, &unchanged) ||
                std::abs(app.z / atLimit - (sign > 0 ? 1.25f : 1.f)) > .00001f ||
                std::abs(app.dx) > std::max(0.f, (app.iw() * app.z - app.W) / 2) + 1 ||
                std::abs(app.dy) > std::max(0.f, (app.ih() * app.z - app.bottom()) / 2) + 1)
                return 272;
            if (sign > 0) {
                roll(-120);
                if (!settled() || std::abs(app.z - atLimit) > .00001f || !app.atRoundedImageSize())
                    return 272;
                roll(-120);
                for (unsigned i = 0; i < App::transitionFrames; ++i) {
                    float prev = app.z, w = app.W, h = app.H;
                    app.stepZoom();
                    if (app.z >= prev || app.W >= w || app.H >= h || !app.atRoundedImageSize())
                        return 272;
                }
                if (!settled() || std::abs(app.z / atLimit - .8f) > .00001f)
                    return 272;
            } else {
                auto w = app.W, h = app.H;
                app.action(Right);
                if (std::abs(app.W - h) > 1 || std::abs(app.H - w) > 1)
                    return 274;
                app.action(Left);
            }
            app.zoom(startScale, app.W / 2, app.bottom() / 2);
            SetWindowPos(hwnd, nullptr, origin.left, origin.top, origin.right - origin.left,
                         origin.bottom - origin.top, SWP_NOZORDER | SWP_NOACTIVATE);
            app.action(Fit);
        }
        roll(-120);
        app.stepZoom();
        app.action(ZoomWindowFixed);
        auto interrupted = bounds();
        app.stepZoom();
        auto stopped = bounds();
        if (app.zoomMotion || app.zoomLayered || (GetWindowLongPtr(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) ||
            !EqualRect(&interrupted, &stopped))
            return 273;
        app.action(ZoomWindowFollow);
        std::cout << "Mixed input, zero step, pointer zoom, size limits and cancellation PASS" << std::endl;
        RemoveWindowSubclass(hwnd, observe, 1);
        app.action(Full);
        auto full = bounds();
        app.action(Minus);
        if (!app.zoomMotion || !settled())
            return 295;
        auto sameFull = bounds();
        if (!app.full || !EqualRect(&full, &sameFull))
            return 231;
        app.action(Full);
        app.action(BorderOff);
        ShowWindow(hwnd, SW_SHOWMAXIMIZED);
        auto maximized = bounds();
        app.action(Plus);
        if (!app.zoomMotion || !settled())
            return 296;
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
        app.action(EscCloseWindow);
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
            if (!IsWindow(hwnd) || app.slides.active || app.full != (mode == Full) || app.borderMode != border || app.g.outgoing.image)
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
        if (app.transitionTick != 6)
            return 298;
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
            if (archiveLimit)
                ok = ok && app.message.find(L"512 MiB") != wstring::npos;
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
        if (archiveWalk) {
            app.preferences.clear();
            auto checkPage = [&](int page, int direction) {
                if (!wait([&] { return !app.loading; }) || !app.pic || int(app.index) != page ||
                    app.pic->frames.front().pixels[2] != page)
                    return false;
                return wait([&] { return app.loader.hasPreview(app.files[app.wrapped(direction)], app.previewBounds()); });
            };
            if (app.files.size() != 40 || !checkPage(0, 1))
                return 318;
            auto report = [&](const char *phase) {
                std::cout << phase << " calls=" << archiveExtractCalls << " visited=" << archiveVisited
                          << " bytes=" << archiveReadBytes << " cache=" << archiveBatchBytes(app.files[app.index])
                          << std::endl;
            };
            for (int page = 1; page <= 31; ++page) {
                app.action(Next);
                if (!checkPage(page, 1))
                    return 319;
            }
            report("forward");
            for (int page = 30; page >= 16; --page) {
                app.action(Prev);
                if (!checkPage(page, -1))
                    return 320;
            }
            report("reverse");
            for (int page = 17; page <= 31; ++page) {
                app.action(Next);
                if (!checkPage(page, 1))
                    return 321;
            }
            report("revisit");
            auto old = app.files[app.index];
            bool cached = archiveBatchBytes(old) != 0;
            app.action(TogglePreload);
            if (app.preload || archiveBatchBytes(old) || app.loader.prefetchedBytes())
                return 322;
            auto before = archiveExtractCalls.load();
            app.action(Next);
            if (!wait([&] { return !app.loading; }) || !app.pic || app.index != 32 ||
                app.pic->frames.front().pixels[2] != 32 || archiveExtractCalls != before + 1 || archiveBatchBytes(old))
                return 323;
            app.action(TogglePreload);
            if (!checkPage(32, 1) || bool(archiveBatchBytes(old)) != cached)
                return 324;
            SendMessage(hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
            if (archiveBatchBytes(old) || app.loader.prefetchedBytes())
                return 325;
            SendMessage(hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
            if (!checkPage(32, 1))
                return 326;
            app.action(Refresh);
            if (!checkPage(32, 1) || app.files[32].archive == old.archive || archiveBatchBytes(old))
                return 327;
            SendMessage(hwnd, WM_KEYDOWN, VK_END, 0);
            if (!checkPage(39, -1))
                return 328;
            DestroyWindow(hwnd);
            return 0;
        }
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
            auto tickStart = GetTickCount64();
            auto lastTick = app.lastWheelStep;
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
                app.displayedIndex != shown || app.loader.decodeStarts != starts) {
                std::cerr << "Wheel tick " << i << " gap " << (lastTick ? tickStart - lastTick : 0)
                          << " ms, elapsed " << GetTickCount64() - tickStart << " ms, loading " << app.loading
                          << ", bitmap changed " << (app.g.bitmap.Get() != oldBitmap.Get()) << ", shown "
                          << shown << " -> " << app.displayedIndex << ", decodes " << app.loader.decodeStarts - starts
                          << std::endl;
                return 84;
            }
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
            if (!wait([&] { return !app.zoomMotion; }) || app.index != 0 || std::abs(app.z / original - (1.f + step / 100.f)) > 0.00001f || (!step && !app.fit))
                return 46;
            wheel(-120, MK_CONTROL);
            if (!wait([&] { return !app.zoomMotion; }) || app.index != 0 || std::abs(app.z / original - 1.f) > 0.00001f)
                return 57;
        }
        app.action(ZoomWheel);
        wheel(120);
        if (!wait([&] { return !app.zoomMotion; }) || app.index || std::abs(app.z / original - 2.f) > .00001f)
            return 89;
        wheel(-120);
        if (!wait([&] { return !app.zoomMotion; }))
            return 297;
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
