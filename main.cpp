// Copyright (C) 2026 Hippo-yf
// SPDX-License-Identifier: GPL-3.0-only

#include "actions_menu.h"
#include "about.h"
#include "associations.h"
#include "browser.h"
#include "graphics.h"
#include "loader.h"
#include "recycle.h"
#include "themes.h"
#include "verses.h"
#include "welcome.h"
#include <cmath>
#include <commdlg.h>
#include <dwmapi.h>
#include <future>
#include <shellapi.h>
#include <shlobj.h>
#include <utility>
#include <windowsx.h>

enum Action {
    Open = 1,
    Prev,
    Next,
    Minus,
    Fit,
    Actual,
    Plus,
    Left,
    Right,
    Full,
    ToggleBorderless,
    BorderOff,
    BorderFixed,
    BorderFollow,
    PinWindow,
    More,
    Mirror,
    Vertical,
    Locate,
    Copy,
    Pause,
    Refresh,
    FitWidth,
    FitHeight,
    Properties,
    OpenFolder,
    Recycle,
    SetDefaults,
    TogglePreload,
    RawPreview,
    RawHighQuality,
    About,
    InfoAll,
    InfoBasic,
    InfoOff,
    ZoomWheel,
    ZoomCtrlWheel,
    ZoomWindowFixed,
    ZoomWindowFollow,
    ToggleSubfolders,
    DepthLimited,
    DepthAll,
    SlideCurrent,
    SlideBeginning,
    SlidePause,
    SlideStop,
    SlideLoop,
    SlideEffectFirst,
    SlideEffectLast = SlideEffectFirst + int(std::size(slideEffects)) - 1,
    OpenSettings,
    ThemeFirst = 100,
    ThemeLast = ThemeFirst + int(std::size(themes)) - 1
};
static_assert(OpenSettings < ThemeFirst);
struct Button {
    Action action;
    LPCWSTR icon;
    LPCWSTR name;
};
constexpr Button buttons[] = {{Minus, L"", L"缩小  −"},
                              {Fit, L"", L"适应窗口  0"},
                              {Actual, L"", L"原始尺寸  1"},
                              {Plus, L"", L"放大  +"},
                              {Left, L"\uE7AD", L"向左旋转  L"},
                              {Right, L"\uE7AD", L"向右旋转  R"},
                              {Full, L"", L"全屏  F11"},
                              {ToggleBorderless, L"", L"无边框模式  B"},
                              {PinWindow, L"\uE718", L"窗口置顶"},
                              {More, L"", L"更多操作"},
                              {Recycle, L"\uE74D", L"移到回收站  Delete"}};
constexpr int buttonCount = int(std::size(buttons));
struct SettingsDialog;
struct App {
    HWND win{};
    std::unique_ptr<SettingsDialog> settings;
    // Class icons alone are not returned by all WM_GETICON queries.
    HICON bigIcon{}, smallIcon{};
    void setWindowIcons(UINT resolution) {
        auto install = [&](HICON &owned, int kind, int metric) {
            const int side = GetSystemMetricsForDpi(metric, resolution);
            auto icon = static_cast<HICON>(
                LoadImage(GetModuleHandle(nullptr), MAKEINTRESOURCE(101), IMAGE_ICON, side, side, 0));
            if (!icon)
                return;
            auto previous = owned;
            owned = icon;
            SendMessage(win, WM_SETICON, kind, reinterpret_cast<LPARAM>(icon));
            if (previous)
                DestroyIcon(previous);
        };
        install(bigIcon, ICON_BIG, SM_CXICON);
        install(smallIcon, ICON_SMALL, SM_CXSMICON);
    }
    Graphics g;
    Loader loader;
    bool preload = true;
    RawMode rawMode = RawMode::Preview;
    bool reloadingRaw = false;
    List files;
    bool browsingArchive = false;
    size_t index = 0;
    // A deleted image or an old RAW rendition may still be painted, but
    // cannot stand in for the requested image or enter the back cache.
    static constexpr size_t detachedFrame = SIZE_MAX;
    static constexpr int rawBadgeHit = -2;
    size_t displayedIndex = 0;
    Picture pic;
    UINT frame = 0;
    bool paused = false, full = false, drag = false, fit = true;
    Slideshow slides;
    Action borderMode = BorderOff, lastBorderMode = BorderFollow;
    LONG followLength = 0;
    SIZE beforeFollow{};
    bool borderless() const { return borderMode != BorderOff; }
    bool imageOnly() const { return full || borderless(); }
    float W = 0, H = 0, dpi = 1, z = 1, dx = 0, dy = 0, mx = 1, my = 1;
    int turns = 0, hover = -1;
    int captionHot = -1, captionPressed = -1;
    bool captionVisible = false;
    POINT last{};
    WINDOWPLACEMENT saved{sizeof(WINDOWPLACEMENT)};
    wstring message;
    ULONGLONG loadingSince = 0;
    bool loading = false;
    int wheelRemainder = 0;
    UINT wheelStep = 25;
    bool zoomWithCtrl = true, windowFollowsZoom = false;
    bool resizingForZoom = false;
    static constexpr UINT_PTR zoomSettleTimer = 9;
    bool deferRendererSwitch = false;
    double zoomBaseWidth = 0, zoomBaseHeight = 0;
    bool includeSubfolders = false, allDepths = false;
    UINT subfolderDepth = 1;
    Path browseRoot;
    bool rescanning = false;
    static constexpr UINT wheelQuietMs = 65;
    int wheelDirection = 0, browseDirection = 1;
    ULONGLONG lastWheelStep = 0;
    ULONGLONG wheelDue = 0;
    bool wheelBurst = false;
    bool showBoundary = false;
    ULONGLONG boundaryUntil = 0;
    wstring detailNotice;
    bool slideNotice = false;
    Path preferences;
    UINT themeIndex = 0;
    Palette colors = themes[0];
    void setTheme(UINT choice) {
        themeIndex = choice < std::size(themes) ? choice : 0;
        colors = themes[themeIndex];
        BOOL dark = colors.dark;
        COLORREF bg = nativeColor(colors.canvas), fg = nativeColor(colors.text);
        DwmSetWindowAttribute(win, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(win, DWMWA_CAPTION_COLOR, &bg, sizeof(bg));
        DwmSetWindowAttribute(win, DWMWA_TEXT_COLOR, &fg, sizeof(fg));
        redraw();
    }
    Action infoMode = InfoAll;
    bool hasInfo() const { return !imageOnly() && !files.empty() && infoMode != InfoOff; }
    ImageScanner scanner;
    Path refreshMember;
    size_t refreshOccurrence = 0;
    ~App() {
        if (bigIcon)
            DestroyIcon(bigIcon);
        if (smallIcon)
            DestroyIcon(smallIcon);
    }
    bool fullPaint = true;
    void redraw() {
        fullPaint = true;
        InvalidateRect(win, nullptr, FALSE);
    }
    RECT controlsRect() const { return {0, std::max(0L, LONG(bottom() - 46 * dpi)), LONG(W), LONG(H)}; }
    UiSurface welcomeMark;
    RECT captionButton(int i) const {
        float size = std::clamp(20 * dpi + std::min(W / 50, H / 32), 32 * dpi, 52 * dpi);
        LONG width = std::min(std::lround(size), std::max(1L, LONG(W) / 3));
        LONG right = LONG(W) - (2 - i) * width;
        return {right - width, 0, right, std::min(LONG(H), std::lround(size * .75f))};
    }
    int captionHit(POINT p) const {
        if (imageOnly())
            for (int i = 0; i < 3; ++i) {
                auto r = captionButton(i);
                if (PtInRect(&r, p))
                    return i;
            }
        return -1;
    }
    void updateCaption(POINT p) {
        int hot = drag ? -1 : captionHit(p);
        bool visible = hot >= 0;
        if (visible != captionVisible || hot != captionHot) {
            captionVisible = visible;
            captionHot = hot;
            redraw();
        }
    }
    template <class Draw> void drawCaption(Draw draw) const {
        if (!captionVisible || !imageOnly())
            return;
        LPCWSTR symbols[] = {L"\uE921", full || IsZoomed(win) ? L"\uE923" : L"\uE922", L"\uE8BB"};
        for (int i = 0; i < 3; ++i) {
            bool hot = captionHot == i;
            bool close = hot && i == 2;
            auto r = captionButton(i);
            float iconSize = std::min(r.bottom * .45f, (r.right - r.left) * .72f);
            draw(r, symbols[i], iconSize, close ? 0xc42b1c : hot ? colors.hover : colors.panel,
                 close ? 0xffffff : colors.text);
        }
    }
    RECT welcomeButton(int i) const {
        auto px = [&](int n) { return int(std::round(n * dpi)); };
        int cx = int(W / 2), cy = int(H / 2);
        int top = message.empty() ? 72 : 80;
        return {cx + px(i ? -1 : -139), cy + px(top), cx + px(i ? 139 : -13), cy + px(top + 38)};
    }
    void redrawHover(int previous) {
        if (files.empty()) {
            for (int i : {previous, hover})
                if (i == 0 || i == 1) {
                    auto r = welcomeButton(i);
                    InvalidateRect(win, &r, FALSE);
                }
            return;
        }
        if (!pic || !g.compact || imageOnly())
            return redraw();
        auto rect = controlsRect();
        InvalidateRect(win, &rect, FALSE);
    }
    Loader detailLoader;
    Picture tile;
    Region wanted;
    float bottom() const { return H - (imageOnly() || files.empty() ? 0 : (hasInfo() ? 94 : 62) * dpi); }
    Matrix3x2F view() const {
        return Matrix3x2F::Translation(-float(pic->sourceWidth()) / 2, -float(pic->sourceHeight()) / 2) *
               exifTransform(pic->orientation) * Matrix3x2F::Rotation(90.f * turns) *
               Matrix3x2F::Scale(z * mx, z * my) * Matrix3x2F::Translation(W / 2 + dx, bottom() / 2 + dy);
    }
    Region visible() const {
        if (!pic || !pic->area.w || bottom() <= 0 || !(z > 0) || !std::isfinite(z))
            return {};
        if (pic->animationPreview)
            return {0, 0, pic->sourceWidth(), pic->sourceHeight(), 1};
        if (fit) {
            auto fitted = pic->fittedRegion(previewBounds(), turns % 2 != 0);
            return fitted == pic->area ? Region{} : fitted;
        }
        if ((!pic->scalable() && pic->previewScale() >= 1) ||
            z <= pic->previewScale() + 1.f / std::max(pic->sourceWidth(), pic->sourceHeight()))
            return {};
        auto inverse = view();
        if (!inverse.Invert())
            return {};
        // Quarter turns and reflections preserve axis-aligned rectangles.
        auto a = inverse.TransformPoint(Point2F(0, 0)), b = inverse.TransformPoint(Point2F(W, bottom()));
        auto bound = [](float v, UINT limit) { return UINT(std::clamp(double(v), 0., double(limit))); };
        UINT left = bound(std::min(a.x, b.x), pic->sourceWidth());
        UINT top = bound(std::min(a.y, b.y), pic->sourceHeight());
        UINT right = bound(std::ceil(std::max(a.x, b.x)), pic->sourceWidth());
        UINT low = bound(std::ceil(std::max(a.y, b.y)), pic->sourceHeight());
        if (left >= right || top >= low)
            return {};
        if (pic->scalable()) {
            // SVG coordinates are logical units. A 16-unit icon can need
            // thousands of output pixels, so size the margin in screen pixels.
            UINT margin = UINT(std::ceil(64.f / z));
            UINT x = left - std::min(left, margin), y = top - std::min(top, margin);
            UINT w = std::min(right + margin, pic->sourceWidth()) - x;
            UINT h = std::min(low + margin, pic->sourceHeight()) - y;
            auto crop = previewRegion(w, h, {std::lround(w * z), std::lround(h * z)}, true);
            crop.x = x;
            crop.y = y;
            if (tile) {
                auto r = tile->area;
                if (std::abs(tile->previewScale() - z) * std::max(r.w, r.h) <= 1 &&
                    r.x <= left && r.y <= top && r.x + r.w >= right && r.y + r.h >= low)
                    return r;
            }
            return crop;
        }
        UINT step = 1;
        while (step < (1u << 24) && z * step <= .5f)
            step *= 2;
        // Align to JPEG MCU boundaries and keep a margin for small pans.
        auto expand = [&](UINT start, UINT end, UINT limit) {
            UINT block = 64 * step;
            UINT from = start / block * block;
            if (from >= block)
                from -= block;
            UINT to = std::min(limit, ((end + block - 1) / block + 1) * block);
            return std::pair{from, to - from};
        };
        auto [x, w] = expand(left, right, pic->sourceWidth());
        auto [y, h] = expand(top, low, pic->sourceHeight());
        Region result{x, y, w, h, step};
        while (uint64_t(result.cols()) * result.rows() > 16000000 ||
               std::max(result.cols(), result.rows()) > 8192)
            result.step *= 2;
        if (1.f / result.step <= pic->previewScale())
            return {};
        if (tile) {
            auto r = tile->area;
            if (r.step == result.step && r.x <= left && r.y <= top && r.x + r.w >= right && r.y + r.h >= low)
                return r;
        }
        return result;
    }
    void schedule(Region next) {
        if (next == wanted)
            return;
        detailLoader.clear();
        KillTimer(win, 2);
        wanted = next;
        if (tile && tile->area != next) {
            tile.reset();
            g.detail.Reset();
        }
        if (next.w && !tile)
            SetTimer(win, 2, 75, nullptr);
    }
    void welcome(HDC dc) {
        // Do not create a graphics device or a full-size backing bitmap at idle.
        int state = SaveDC(dc);
        int cx = int(W / 2), cy = int(H / 2);
        auto px = [&](int n) { return int(std::round(n * dpi)); };
        auto box = [&](int l, int t, int r, int b) {
            return RECT{cx + px(l), cy + px(t), cx + px(r), cy + px(b)};
        };
        SetDCBrushColor(dc, nativeColor(colors.canvas));
        RECT bounds{};
        GetClientRect(win, &bounds);
        auto text = [&](HDC target, LPCWSTR s, RECT r, int size, int weight, COLORREF color,
                        LPCWSTR face = L"Microsoft YaHei UI") {
            HFONT font =
                CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
            auto old = SelectObject(target, font);
            SetBkMode(target, TRANSPARENT);
            SetTextColor(target, color);
            DrawTextW(target, s, -1, &r, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
            SelectObject(target, old);
            DeleteObject(font);
        };
        auto background = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        drawCaption([&](RECT r, LPCWSTR symbol, float iconSize, UINT bg, UINT fg) {
            SetDCBrushColor(dc, nativeColor(bg));
            FillRect(dc, &r, background);
            text(dc, symbol, r, int(std::round(iconSize / dpi)), FW_NORMAL, nativeColor(fg), L"Segoe Fluent Icons");
            ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
        });
        SetDCBrushColor(dc, nativeColor(colors.canvas));
        if (!files.empty()) {
            FillRect(dc, &bounds, background);
            if (!message.empty())
                text(dc, message.c_str(), box(-180, -20, 180, 20), 14, 400, nativeColor(colors.secondary));
            RestoreDC(dc, state);
            return;
        }
        for (int i = 0; i < 2; ++i) {
            RECT r = welcomeButton(i);
            if (!RectVisible(dc, &r))
                continue;
            int w = r.right - r.left, h = r.bottom - r.top;
            bool hot = hover == i;
            UINT fill = hot ? colors.hover : colors.panel;
            auto label = i ? L"打开文件夹" : L"打开图片";
            auto ink = nativeColor(hot ? colors.text : colors.secondary);
            UiSurface button;
            if (button.create(w, h)) {
                button.rounded(h / 2, fill, colors.canvas);
                const int inset = px(22);
                text(button.dc, i ? L"\uE8B7" : L"\uEB9F", {inset, 0, inset + px(18), h}, 16, FW_NORMAL,
                     nativeColor(hot ? colors.accent : colors.secondary), L"Segoe Fluent Icons");
                text(button.dc, label, {inset + px(26), 0, w - inset, h}, 14, FW_NORMAL, ink);
                BitBlt(dc, r.left, r.top, w, h, button.dc, 0, 0, SRCCOPY);
            } else {
                SetDCBrushColor(dc, nativeColor(fill));
                FillRect(dc, &r, background);
                SetDCBrushColor(dc, nativeColor(colors.canvas));
                text(dc, label, r, 14, FW_SEMIBOLD, ink);
            }
            ExcludeClipRect(dc, r.left, r.top, r.right, r.bottom);
        }
        RECT remaining{};
        if (GetClipBox(dc, &remaining) != NULLREGION) {
            FillRect(dc, &bounds, background);
            int side = std::clamp(cy - px(8), px(72), px(144));
            int left = cx - side / 2, top = cy + px(4) - side;
            RECT mark{left, top, left + side, top + side};
            if (RectVisible(dc, &mark)) {
                if (welcomeMark.loadMark(side))
                    AlphaBlend(dc, left, top, side, side, welcomeMark.dc, 0, 0, side, side,
                               {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA});
                else
                    DrawIconEx(dc, left, top, bigIcon, side, side, 0, nullptr, DI_NORMAL);
            }
            text(dc, welcomeVerse(), box(-200, 13, 200, 48), 24, FW_NORMAL, nativeColor(colors.text),
                 L"KaiTi");
            if (!message.empty())
                text(dc, message.c_str(), box(-200, 49, 200, 74), 13, 400, nativeColor(colors.secondary));
        }
        RestoreDC(dc, state);
    }
    struct InfoLayout {
        static constexpr float badgeSpace = 46, gap = 20;
        float available = -1, basicWidth = 0, extraWidth = 0, secondWidth = 0;
        Action mode = InfoOff;
        bool compactText = false;
        wstring badge, basic, extra, second;
        float firstWidth() const {
            return (badge.empty() ? 0 : badgeSpace) + basicWidth + (extra.empty() ? 0 : gap + extraWidth);
        }
        D2D1_RECT_F badgeRect(float bottom) const {
            float x = (available - firstWidth()) / 2, y = bottom + (second.empty() ? 18 : 10);
            return RectF(x, y - 9, x + 38, y + 9);
        }
    } infoLayout;
    void measureInfo(float w) {
        auto &row = infoLayout;
        row = {};
        row.available = w;
        row.mode = infoMode;
        if (pic->rawSource == Image::RawSource::Decoded)
            row.badge = L"RAW";
        else if (pic->rawSource == Image::RawSource::EmbeddedPreview)
            row.badge = L"预览";
        row.basic = pic->metadata.empty() ? L"" : pic->metadata.front();
        wstring dimensions = std::to_wstring(pic->displayWidth()) + L" × " + std::to_wstring(pic->displayHeight());
        row.basic += L"     " + dimensions;
        const float limit = std::max(0.f, w - 24);
        auto measure = [&](const wstring &text) {
            if (text.empty())
                return 0.f;
            ComPtr<IDWriteTextLayout> layout;
            auto font = row.compactText ? g.infoSmall.Get() : g.body.Get();
            check(g.fonts->CreateTextLayout(text.data(), UINT(text.size()), font, 1000000, 24, &layout));
            DWRITE_TEXT_METRICS metrics{};
            check(layout->GetMetrics(&metrics));
            return std::ceil(metrics.width) + 2;
        };
        auto fields = [&](size_t start, size_t end) {
            wstring result;
            for (size_t i = start; i < end; ++i) {
                if (!result.empty())
                    result += L"   ·   ";
                result += pic->metadata[i];
            }
            return result;
        };
        auto count = infoMode == InfoAll ? pic->metadata.size() : size_t(0);
        row.extra = fields(1, count);
        row.basicWidth = measure(row.basic);
        row.extraWidth = measure(row.extra);
        if (row.firstWidth() <= limit)
            return;

        // Keep the badge and primary fields together. Wrap at field boundaries
        // and let DirectWrite trim only the right edge of the last line.
        row.compactText = true;
        row.basicWidth = measure(row.basic);
        row.extraWidth = measure(row.extra);
        if (row.firstWidth() <= limit)
            return;
        row.second = std::move(row.extra);
        row.extra.clear();
        row.extraWidth = 0;
        if (row.firstWidth() > limit) {
            row.basic = pic->metadata.empty() ? L"" : pic->metadata.front();
            row.basicWidth = std::min(measure(row.basic), std::max(0.f, limit - (row.badge.empty() ? 0 : row.badgeSpace)));
            row.second = dimensions + (row.second.empty() ? L"" : L"   ·   " + row.second);
        } else if (measure(row.second) > limit) {
            float remaining = limit - row.firstWidth() - row.gap;
            for (size_t i = 2; i < count; ++i) {
                auto prefix = fields(1, i);
                auto width = measure(prefix);
                if (width > remaining)
                    break;
                row.extra = std::move(prefix);
                row.extraWidth = width;
                row.second = fields(i, count);
                if (measure(row.second) <= limit)
                    break;
            }
        }
        row.secondWidth = std::min(measure(row.second), limit);
    }
    void info(float w, float b) {
        if (infoLayout.available != w || infoLayout.mode != infoMode)
            measureInfo(w);
        const auto &row = infoLayout;
        float x = (w - row.firstWidth()) / 2;
        float y = b + (row.second.empty() ? 18 : 10);
        auto font = row.compactText ? g.infoSmall.Get() : g.body.Get();
        if (!row.badge.empty()) {
            auto r = row.badgeRect(b);
            auto box = RectF(r.left + .5f, r.top + 1.5f, r.right - .5f, r.bottom - 1.5f);
            bool hot = hover == rawBadgeHit;
            if (hot)
                g.rect(box, colors.accent, 4);
            g.brush->SetColor(ColorF(colors.accent));
            g.dc->DrawRoundedRectangle(RoundedRect(box, 4, 4), g.brush.Get(), 1);
            g.label(row.badge, r, hot ? colors.onAccent : colors.accent, g.badge.Get());
            x += row.badgeSpace;
        }
        g.label(row.basic, RectF(x, y - 10, x + row.basicWidth, y + 10), colors.accent, font);
        if (!row.extra.empty()) {
            x += row.basicWidth;
            g.rect(RectF(x + 9, y - 6, x + 10, y + 6), colors.hover);
            x += row.gap;
            g.label(row.extra, RectF(x, y - 10, x + row.extraWidth, y + 10), colors.secondary, font);
        }
        if (!row.second.empty()) {
            float left = (w - row.secondWidth) / 2;
            g.label(row.second, RectF(left, b + 19, left + row.secondWidth, b + 39), colors.secondary,
                    g.infoSmall.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }
    float iw() const { return float(turns % 2 ? pic->displayHeight() : pic->displayWidth()); }
    float ih() const { return float(turns % 2 ? pic->displayWidth() : pic->displayHeight()); }
    static Matrix3x2F exifTransform(UINT orientation) {
        // Coordinates are centered on the bitmap before applying this transform.
        switch (orientation) {
        case 2:
            return Matrix3x2F::Scale(-1, 1);
        case 3:
            return Matrix3x2F::Scale(-1, -1);
        case 4:
            return Matrix3x2F::Scale(1, -1);
        case 5:
            return Matrix3x2F(0, 1, 1, 0, 0, 0);
        case 6:
            return Matrix3x2F(0, 1, -1, 0, 0, 0);
        case 7:
            return Matrix3x2F(0, -1, -1, 0, 0, 0);
        case 8:
            return Matrix3x2F(0, -1, 1, 0, 0, 0);
        default:
            return Matrix3x2F::Identity();
        }
    }
    void adapt() {
        if (pic && fit && W > 0 && bottom() > 0) {
            z = std::min(W / iw(), bottom() / ih());
            dx = dy = 0;
        }
    }
    POINT minWindowSize() const {
        return borderless() ? POINT{LONG(48 * dpi), LONG(48 * dpi)} : POINT{LONG(448 * dpi), LONG(320 * dpi)};
    }
    void resizeForZoom(float nz, float &x, float &y) {
        RECT r{};
        MONITORINFO info{sizeof(info)};
        if (!GetWindowRect(win, &r) || !GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &info))
            return;
        auto work = info.rcWork;
        const double contentW = W, contentH = bottom();
        const double frameW = r.right - r.left - contentW, frameH = r.bottom - r.top - contentH;
        // Keep the initial viewport even after hitting a size limit so reversing
        // a wheel gesture returns to the same size without accumulating rounding.
        if (zoomBaseWidth == 0) {
            zoomBaseWidth = contentW / z;
            zoomBaseHeight = contentH / z;
        }
        auto minimum = minWindowSize();
        auto minScale = std::max((minimum.x - frameW) / zoomBaseWidth, (minimum.y - frameH) / zoomBaseHeight);
        auto maxScale = std::min((work.right - work.left - frameW) / zoomBaseWidth,
                                 (work.bottom - work.top - frameH) / zoomBaseHeight);
        if (maxScale <= 0)
            return;
        auto scale = std::clamp(double(nz), std::min(minScale, maxScale), maxScale);
        auto width = std::lround(zoomBaseWidth * scale + frameW);
        auto height = std::lround(zoomBaseHeight * scale + frameH);
        if (width == r.right - r.left && height == r.bottom - r.top)
            return;
        auto left = r.left + std::lround(x * (1 - (width - frameW) / contentW));
        auto top = r.top + std::lround(y * (1 - (height - frameH) / contentH));
        POINT before{}, after{};
        ClientToScreen(win, &before);
        resizingForZoom = true;
        // No rectangle from the old zoom is valid at the new scale.
        SetWindowPos(win, nullptr, std::clamp(left, work.left, work.right - width),
                     std::clamp(top, work.top, work.bottom - height), width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
        resizingForZoom = false;
        ClientToScreen(win, &after);
        x += before.x - after.x;
        y += before.y - after.y;
        if (borderMode == BorderFollow)
            followLength = LONG(std::max(W, H));
    }
    void zoom(float value, float x, float y) {
        if (!pic || !(z > 0) || !std::isfinite(value))
            return;
        float limit = pic->scalable() ? std::max(128.f, 8192.f / std::max(iw(), ih())) : 128.f;
        float nz = std::clamp(value, 0.001f, limit);
        const float oldW = W, oldH = H;
        float offsetX = (x - W / 2 - dx) * nz / z, offsetY = (y - bottom() / 2 - dy) * nz / z;
        fit = false;
        bool follow = windowFollowsZoom && !full && !IsZoomed(win) && !IsIconic(win) && W > 0 && bottom() > 0;
        if (follow && nz != z)
            resizeForZoom(nz, x, y);
        dx = follow && iw() * nz <= W + 1 ? 0 : x - W / 2 - offsetX;
        dy = follow && ih() * nz <= bottom() + 1 ? 0 : y - bottom() / 2 - offsetY;
        z = nz;
        redraw();
        // WM_SIZE is synchronous, WM_PAINT normally waits for the input queue
        // to empty. Present the completed transform before the next resize.
        if ((W != oldW || H != oldH) && IsWindowVisible(win))
            UpdateWindow(win);
    }
    void title() {
        wstring name;
        if (!files.empty()) {
            const auto &file = files[index];
            name = file.archive ? file.diskPath().filename().wstring() + L"  /  " + file.path.wstring()
                                : file.path.filename().wstring();
            name += L"   ·   " + std::to_wstring(index + 1) + L" / " + std::to_wstring(files.size()) + L"     —     ";
        }
        if (slides.active)
            name += slides.paused ? L"放映已暂停 · " : L"放映中 · ";
        SetWindowText(win, (name + L"MyPic").c_str());
    }
    void slideHint(LPCWSTR text, LPCWSTR compact = nullptr) {
        slideNotice = true;
        detailNotice = compact && W < 250 * dpi ? compact : text;
        boundaryUntil = GetTickCount64() + 1400;
        SetTimer(win, 4, 1400, nullptr);
        redraw();
    }
    void endTransition() {
        if (g.outgoing.image) {
            g.outgoing = {};
            KillTimer(win, Slideshow::animationTimer);
            redraw();
        }
    }
    void disarmSlides() {
        if (slides.due)
            KillTimer(win, Slideshow::advanceTimer);
        slides.due = 0;
    }
    void armSlides() {
        disarmSlides();
        if (!slides.active || slides.paused || loading || files.size() < 2 || trackingMenu ||
            !W || !H || IsIconic(win) || !IsWindowEnabled(win))
            return;
        UINT ms = slides.intervalMs;
        slides.due = GetTickCount64() + ms;
        SetTimer(win, Slideshow::advanceTimer, ms, nullptr);
    }
    void stopSlides(bool announce = true) {
        if (!slides.active)
            return;
        slides.active = slides.paused = false;
        disarmSlides();
        endTransition();
        if (announce) {
            cancelAdvance();
            title();
            slideHint(L"放映结束");
        }
        slides.advancing = false;
    }
    void cancelAdvance() {
        // Esc or pause during a slow decode must keep the visible picture.
        if (slides.advancing && loading && displayedIndex < files.size()) {
            index = displayedIndex;
            request(1);
        }
    }
    void slideAction(Action a) {
        if (a == SlideStop)
            return stopSlides();
        if (a == SlidePause) {
            if (!slides.active)
                return;
            slides.paused = !slides.paused;
            if (slides.paused) {
                cancelAdvance();
                endTransition();
            }
            armSlides();
            title();
            return slides.paused ? slideHint(L"已暂停  ·  空格继续", L"已暂停") : slideHint(L"继续放映");
        }
        if (a == SlideCurrent || a == SlideBeginning) {
            if (files.size() < 2) {
                if (!files.empty())
                    slideHint(L"至少需要两张图片才能放映", L"图片不足");
                return;
            }
            endTransition();
            slides.active = true;
            slides.paused = false;
            browseDirection = 1;
            if (a == SlideBeginning && index != 0) {
                index = 0;
                request(1);
            } else {
                armSlides();
                preloadNext();
            }
            title();
            return slideHint(L"开始放映  ·  空格暂停  ·  Esc 结束", L"开始放映");
        }
        if (a == SlideLoop)
            slides.loop = !slides.loop;
        else if (a >= SlideEffectFirst && a <= SlideEffectLast) {
            endTransition();
            slides.effect = SlideEffect(a - SlideEffectFirst);
        }
        slides.save(preferences);
    }
    void advanceSlide() {
        if (!slides.due)
            return;
        auto now = GetTickCount64();
        if (now < slides.due) {
            SetTimer(win, Slideshow::advanceTimer, UINT(slides.due - now), nullptr);
            return;
        }
        disarmSlides();
        if (!slides.active || slides.paused || loading || IsIconic(win))
            return;
        if (trackingMenu || !IsWindowEnabled(win) || GetCapture() == win)
            return armSlides();
        if (files.size() < 2 || (!slides.loop && index + 1 == files.size()))
            return stopSlides();
        navigate(1);
        slides.advancing = true;
    }
    size_t wrapped(int delta) const {
        const auto count = static_cast<long long>(files.size());
        return size_t((static_cast<long long>(index) + delta % count + count) % count);
    }
    void navigate(int steps, bool wheel = false) {
        if (!steps || files.size() < 2)
            return;
        auto next = wrapped(steps);
        if (next == index)
            return;
        index = next;
        request(steps > 0 ? 1 : -1, wheel, std::abs(steps) > 1);
    }
    void resetView(bool preserveTransform = false) {
        zoomBaseWidth = 0;
        schedule({});
        infoLayout = {};
        g.bitmap.Reset();
        frame = 0;
        paused = false;
        if (preserveTransform)
            return;
        fit = true;
        turns = 0;
        mx = my = 1;
    }
    void request(int direction = 0, bool wheel = false, bool multi = false) {
        disarmSlides();
        endTransition();
        slides.advancing = false;
        reloadingRaw = false;
        auto now = GetTickCount64();
        bool rapid = wheel && direction == browseDirection && lastWheelStep && now - lastWheelStep < wheelQuietMs;
        lastWheelStep = wheel ? now : 0;
        browseDirection = direction < 0 ? -1 : 1;
        bool burst = direction && (loading || multi);
        bool holding = !files.empty() && (direction || displayedIndex == detachedFrame) &&
                       (pic || !message.empty());
        KillTimer(win, 5);
        wheelDirection = 0;
        KillTimer(win, 4);
        boundaryUntil = 0;
        detailNotice.clear();
        slideNotice = false;
        showBoundary = !slides.active && direction && files.size() > 1 && (index == 0 || index + 1 == files.size());
        hover = -1;
        KillTimer(win, 1);
        KillTimer(win, 2);
        detailLoader.clear();
        if (!holding) {
            pic.reset();
            resetView();
        }
        bool hadNotice = pic && !message.empty();
        if (!holding || pic)
            message.clear();
        loading = true;
        loadingSince = GetTickCount64();
        KillTimer(win, 3);
        if (files.empty()) {
            SetTimer(win, 3, 500, nullptr);
            loader.clear();
            loader.trim();
            g = Graphics{};
            title();
            redraw();
            return;
        }
        // Retain the displayed bitmap, zoom, title and metadata until the
        // matching decode completes. No intermediate blank paint.
        if (!holding && !wheel) {
            title();
            redraw();
        } else if (hadNotice) {
            redraw();
        }
        if (direction && !rapid && preload && index != displayedIndex &&
            loader.usePreview(win, files[index], previewBounds(), rawMode)) {
            SetTimer(win, 3, 500, nullptr);
            return;
        }
        if (wheel) {
            loader.clear();
            wheelDirection = direction;
            wheelBurst = burst;
            wheelDue = loadingSince + wheelQuietMs;
            if (SetTimer(win, 5, wheelQuietMs, nullptr))
                return;
            wheelDirection = 0;
        }
        loadTarget(direction, burst, wheel);
    }
    SIZE previewBounds() const {
        if (borderMode == BorderFollow && !full && !IsZoomed(win)) {
            MONITORINFO info{sizeof(info)};
            if (GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &info)) {
                auto work = info.rcWork;
                return {std::min(followLength, work.right - work.left),
                        std::min(followLength, work.bottom - work.top)};
            }
        }
        RECT client{};
        GetClientRect(win, &client);
        return {client.right, std::max(1L, client.bottom - LONG(H - bottom()))};
    }
    void preloadNext() {
        KillTimer(win, 6);
        // A failed decode still has a position in the list and a valid neighbour.
        if (preload && !loading && files.size() > 1 && !IsIconic(win) && W && H) {
            // Keep the last view and prepare the next one in the browsing direction.
            loader.prefetch(files[wrapped(slides.active ? 1 : browseDirection)], previewBounds(), rawMode);
        }
    }
    void loadTarget(int direction, bool burst, bool wheel) {
        if (direction && pic && index == displayedIndex) {
            loader.clear();
            loading = false;
            if (!tile)
                schedule({});
            timer();
            armSlides();
            preloadNext();
            redraw();
            return;
        }
        loadingSince = GetTickCount64();
        SetTimer(win, 3, 500, nullptr);
        welcomeMark.clear();
        loader.request(win, files[index], rawMode, {}, previewBounds(), burst && !wheel);
    }
    UINT scanDepth() const { return !includeSubfolders ? 0 : allDepths ? UINT_MAX : subfolderDepth; }
    void rescanFolder() {
        if (browsingArchive || browseRoot.empty())
            return;
        rescanning = true;
        scanner.start(win, browseRoot, ImageScanner::Kind::Folder, scanDepth());
    }
    void open(Path path, size_t restoreMember = detachedFrame) {
        stopSlides(false);
        refreshMember.clear();
        if (restoreMember < files.size() && files[restoreMember].archive) {
            // Entry indices can change when a ZIP is rewritten. Preserve the
            // occurrence of a duplicate path in the stable directory order.
            refreshMember = files[restoreMember].path;
            refreshOccurrence = std::count_if(files.begin(), files.begin() + restoreMember,
                [&](const ImageFile &file) { return file.path == refreshMember; });
        }
        loader.clear(true);
        detailLoader.clear(true);
        loader.trim();
        wheelRemainder = 0;
        displayedIndex = 0;
        std::error_code ec;
        auto absolute = fs::absolute(path, ec);
        if (!ec)
            path = absolute.lexically_normal();
        bool folder = fs::is_directory(path, ec);
        browsingArchive = !folder && isArchive(path);
        rescanning = false;
        bool keepRoot = restoreMember != detachedFrame && scanDepth() && !browseRoot.empty() && !browsingArchive;
        if (!keepRoot)
            browseRoot = browsingArchive ? Path{} : folder ? path : path.parent_path();
        if (folder || browsingArchive)
            files.clear();
        else
            files = {path};
        index = 0;
        request();
        using Kind = ImageScanner::Kind;
        if (keepRoot)
            scanner.start(win, browseRoot, Kind::Folder, scanDepth());
        else
            scanner.start(win, std::move(path), browsingArchive ? Kind::Archive : folder ? Kind::Folder : Kind::File,
                          scanDepth());
    }
    void chooseFolder() {
        ComPtr<IFileOpenDialog> dialog;
        FILEOPENDIALOGOPTIONS options{};
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&dialog))) ||
            FAILED(dialog->GetOptions(&options)) ||
            FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                      FOS_NOCHANGEDIR))) {
            MessageBox(win, L"无法打开文件夹选择器", L"MyPic", MB_ICONERROR);
            return;
        }
        dialog->SetTitle(L"打开图片文件夹");
        ComPtr<IShellItem> item;
        PWSTR raw = nullptr;
        if (SUCCEEDED(dialog->Show(win)) && SUCCEEDED(dialog->GetResult(&item)) &&
            SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw))) {
            Path path(raw);
            CoTaskMemFree(raw);
            open(path);
        }
    }
    void choose() {
        wchar_t path[32768]{};
        OPENFILENAME dlg{sizeof(dlg)};
        dlg.hwndOwner = win;
        dlg.lpstrFile = path;
        dlg.nMaxFile = 32768;
        static const auto filter = [] {
            wstring s = L"图片和压缩包";
            s.push_back(0);
            for (auto ext : formatExtensions) {
                s += L"*";
                s += ext;
                s += L";";
            }
            s.back() = 0;
            s += L"所有文件";
            s.push_back(0);
            s += L"*.*";
            s.push_back(0);
            return s;
        }();
        dlg.lpstrFilter = filter.c_str();
        dlg.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
        if (GetOpenFileName(&dlg))
            open(path);
    }
    double imageRatio() const { return double(iw()) / ih(); }
    void resizeCentered(double desiredWidth, double desiredHeight) {
        RECT r{};
        MONITORINFO info{sizeof(info)};
        if (!GetWindowRect(win, &r) || !GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &info))
            return;
        auto work = info.rcWork;
        double scale = std::min({1., (work.right - work.left) / desiredWidth,
                                 (work.bottom - work.top) / desiredHeight});
        LONG width = std::max(1L, std::lround(desiredWidth * scale));
        LONG height = std::max(1L, std::lround(desiredHeight * scale));
        // Round old and new half-sizes independently so odd/even transitions
        // are reversible, including on monitors with negative coordinates.
        LONG x = std::clamp(r.left + (r.right - r.left) / 2 - width / 2, work.left, work.right - width);
        LONG y = std::clamp(r.top + (r.bottom - r.top) / 2 - height / 2, work.top, work.bottom - height);
        SetWindowPos(win, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    void followPicture() {
        if (borderMode != BorderFollow || !pic || full || IsIconic(win) || IsZoomed(win))
            return;
        double ratio = imageRatio();
        resizeCentered(followLength * std::min(1., ratio), followLength / std::max(1., ratio));
    }
    void constrainSizing(RECT &r, WPARAM edge) const {
        double ratio = imageRatio();
        LONG w = r.right - r.left, h = r.bottom - r.top;
        bool vertical = edge == WMSZ_TOP || edge == WMSZ_BOTTOM;
        bool horizontal = edge == WMSZ_LEFT || edge == WMSZ_RIGHT;
        // Project the proposed corner onto the aspect-ratio diagonal. Using the
        // previous frame to choose an axis makes successive sizing events oscillate.
        double height = vertical ? double(h) : horizontal ? w / ratio : (w * ratio + h) / (ratio * ratio + 1);
        double maxHeight = std::min(double(GetSystemMetrics(SM_CYMAXTRACK)),
                                    GetSystemMetrics(SM_CXMAXTRACK) / ratio);
        double minHeight = std::max(48. * dpi, 48. * dpi / ratio);
        height = std::clamp(height, std::min(minHeight, maxHeight), maxHeight);
        w = std::max(1L, std::lround(height * ratio));
        h = std::max(1L, std::lround(height));
        if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT)
            r.left = r.right - w;
        else
            r.right = r.left + w;
        if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT)
            r.top = r.bottom - h;
        else
            r.bottom = r.top + h;
    }
    void setBorderMode(Action mode) {
        if (full || mode == borderMode)
            return;
        if (mode == BorderFollow && IsZoomed(win))
            ShowWindow(win, SW_RESTORE);
        RECT r{};
        GetWindowRect(win, &r);
        LONG width = r.right - r.left, height = r.bottom - r.top;
        bool restoreSize = borderMode == BorderFollow && mode == BorderOff;
        borderMode = mode;
        if (borderless()) {
            lastBorderMode = mode;
            if (mode == BorderFollow) {
                beforeFollow = {width, height};
                followLength = std::max(width, height);
                fit = true;
            }
        }
        hover = -1;
        auto style = GetWindowLongPtr(win, GWL_STYLE);
        SetWindowLongPtr(win, GWL_STYLE, borderless() ? style & ~WS_CAPTION : style | WS_CAPTION);
        // WS_THICKFRAME is needed for resizing, but DWM can otherwise repaint
        // the top of the image as an inactive frame when focus changes.
        auto policy = borderless() ? DWMNCRP_DISABLED : DWMNCRP_USEWINDOWSTYLE;
        DwmSetWindowAttribute(win, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
        COLORREF border = borderless() ? DWMWA_COLOR_NONE : DWMWA_COLOR_DEFAULT;
        DwmSetWindowAttribute(win, DWMWA_BORDER_COLOR, &border, sizeof(border));
        auto corner = borderless() ? DWMWCP_DONOTROUND : DWMWCP_DEFAULT;
        DwmSetWindowAttribute(win, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        SetWindowPos(win, nullptr, 0, 0, 0, 0,
                     SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        if (!borderless() && !IsZoomed(win)) {
            if (restoreSize)
                resizeCentered(beforeFollow.cx, beforeFollow.cy);
            else if (width < 448 * dpi || height < 320 * dpi)
                resizeCentered(std::max(width, LONG(448 * dpi)), std::max(height, LONG(320 * dpi)));
        }
        followPicture();
        adapt();
        redraw();
    }
    // Keep Windows workspace coordinates paired with SetWindowPlacement.
    // Fullscreen has its own flag so Esc can restore the underlying window.
    struct WindowState {
        RECT normal;
        SIZE beforeFollow;
        LONG followLength;
        UINT border, fullscreen, maximized;
    };
    void saveWindowState() const {
        if (preferences.empty())
            return;
        WINDOWPLACEMENT placement = saved;
        if (!full && !GetWindowPlacement(win, &placement))
            return;
        bool maximized = placement.showCmd == SW_SHOWMAXIMIZED ||
                         (placement.showCmd == SW_SHOWMINIMIZED && (placement.flags & WPF_RESTORETOMAXIMIZED));
        WindowState state{placement.rcNormalPosition, beforeFollow, followLength,
                          UINT(borderMode - BorderOff), full, maximized};
        WritePrivateProfileStructW(L"Window", L"State", &state, sizeof(state), preferences.c_str());
    }
    int restoreWindowState(int show) {
        WindowState state{};
        if (preferences.empty() ||
            !GetPrivateProfileStructW(L"Window", L"State", &state, sizeof(state), preferences.c_str()) ||
            IsRectEmpty(&state.normal) || state.border > UINT(BorderFollow - BorderOff) ||
            state.fullscreen > 1 || state.maximized > 1)
            return show;
        WINDOWPLACEMENT placement{sizeof(placement)};
        placement.showCmd = SW_HIDE;
        placement.rcNormalPosition = state.normal;
        setBorderMode(Action(BorderOff + state.border));
        SetWindowPlacement(win, &placement);
        if (borderMode == BorderFollow) {
            beforeFollow = state.beforeFollow;
            followLength = state.followLength;
        }
        if (state.fullscreen) {
            fullscreen();
            saved.showCmd = state.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        } else if (state.maximized && (show == SW_SHOWNORMAL || show == SW_SHOWDEFAULT || show == SW_SHOW)) {
            return SW_SHOWMAXIMIZED;
        }
        return show;
    }
    void fullscreen() {
        hover = -1;
        auto visible = GetWindowLongPtr(win, GWL_STYLE) & WS_VISIBLE;
        full = !full;
        if (full) {
            GetWindowPlacement(win, &saved);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &info);
            auto r = info.rcMonitor;
            SetWindowLongPtr(win, GWL_STYLE, WS_POPUP | visible);
            SetWindowPos(win, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        } else {
            auto style = borderless() ? WS_OVERLAPPEDWINDOW & ~WS_CAPTION : WS_OVERLAPPEDWINDOW;
            SetWindowLongPtr(win, GWL_STYLE, style | visible);
            if (!visible)
                saved.showCmd = SW_HIDE;
            SetWindowPlacement(win, &saved);
            SetWindowPos(win, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
            followPicture();
        }
        adapt();
        redraw();
    }
    void addSlideshowMenu(ActionsMenu &m) const {
        auto show = m.branch(L"幻灯片放映", L"\uE786",
                             slides.active ? (slides.paused ? L"已暂停" : L"放映中") : L"F6");
        if (slides.active) {
            m.add(show, SlidePause, slides.paused ? L"继续放映" : L"暂停放映",
                  slides.paused ? L"\uE768" : L"\uE769", L"空格");
            m.add(show, SlideStop, L"结束放映", L"\uE71A", L"Esc");
        } else {
            m.add(show, SlideCurrent, L"从当前图片开始", L"\uE768", L"F6");
        }
        m.add(show, SlideBeginning, L"从头开始", L"\uE892", L"Shift+F6");
    }
    void showSettings();
    void refreshSettings();
    bool selected(Action a) const {
        if (a >= ThemeFirst && a <= ThemeLast)
            return themeIndex == UINT(a - ThemeFirst);
        if (a >= InfoAll && a <= InfoOff)
            return infoMode == a;
        if (a == ZoomWheel || a == ZoomCtrlWheel)
            return zoomWithCtrl == (a == ZoomCtrlWheel);
        if (a == ZoomWindowFixed || a == ZoomWindowFollow)
            return windowFollowsZoom == (a == ZoomWindowFollow);
        if (a == DepthLimited || a == DepthAll)
            return allDepths == (a == DepthAll);
        if (a == ToggleSubfolders)
            return includeSubfolders;
        if (a >= SlideEffectFirst && a <= SlideEffectLast)
            return UINT(slides.effect) == UINT(a - SlideEffectFirst);
        return (a == RawPreview && rawMode == RawMode::Preview) ||
               (a == RawHighQuality && rawMode == RawMode::HighQuality) ||
               (a == TogglePreload && preload) || (a == SlideLoop && slides.loop);
    }
    void populateMenu(ActionsMenu &m) const {
        auto root = m.root;
        m.add(root, Open, L"打开图片…", L"\uEB9F", L"Ctrl+O");
        m.add(root, OpenFolder, L"打开文件夹…", L"\uE8E5", L"Ctrl+Shift+O");
        if (!files.empty()) {
            m.add(root, Refresh, L"重新加载", L"\uE72C", L"F5");

            m.separator();
            m.add(root, Prev, L"上一张", L"\uE76B", L"←");
            m.add(root, Next, L"下一张", L"\uE76C", L"→");
            addSlideshowMenu(m);
            if (pic && pic->frames.size() > 1)
                m.add(root, Pause, paused ? L"播放动图" : L"暂停动图", paused ? L"\uE768" : L"\uE769",
                      slides.active ? L"" : L"空格");

            m.separator();
            auto scale = m.branch(L"缩放方式", L"\uE71E");
            m.add(scale, Fit, L"适应窗口", L"\uE9A6", L"0");
            m.add(scale, Actual, L"原始尺寸", L"", L"1");
            m.add(scale, FitWidth, L"适应宽度", L"", L"W");
            m.add(scale, FitHeight, L"适应高度", L"", L"H");
            auto rotate = m.branch(L"旋转和翻转", L"\uE7AD");
            m.add(rotate, Left, L"向左旋转", L"", L"L");
            m.add(rotate, Right, L"向右旋转", L"", L"R");
            m.add(rotate, Mirror, L"水平翻转", L"", L"X");
            m.add(rotate, Vertical, L"垂直翻转", L"", L"Y");
        }

        m.separator();
        m.add(root, Full, full ? L"退出全屏" : L"全屏", full ? L"\uE73F" : L"\uE740", L"F11");
        if (!full) {
            constexpr LPCWSTR names[] = {L"关闭", L"固定窗口比例", L"窗口跟随图片"};
            auto frameMenu = m.branch(L"无边框模式", L"\uE91B", names[borderMode - BorderOff]);
            for (auto mode : {BorderOff, BorderFixed, BorderFollow})
                m.add(frameMenu, mode, names[mode - BorderOff], L"", L"", mode == borderMode);
        }
        m.add(root, PinWindow, L"窗口置顶", L"\uE718", L"", pinned());

        if (!files.empty()) {
            m.separator();
            m.add(root, Copy, browsingArchive ? L"复制压缩包路径" : L"复制文件路径", L"\uE8C8", L"Ctrl+C");
            m.add(root, Locate, L"在资源管理器中显示", L"\uE838", L"Ctrl+E");
            m.add(root, Properties, browsingArchive ? L"压缩包属性" : L"文件属性", L"\uE946", L"Alt+Enter");
        }

        m.separator();
        m.add(root, OpenSettings, L"设置…", L"\uE713");
        m.add(root, About, L"关于和更新", L"\uE946", currentVersion);
    }
    bool pinned() const { return (GetWindowLongPtr(win, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }
    bool trackingMenu = false;
    std::future<wstring> updateCheck;
    void menu() {
        if (trackingMenu)
            return;
        cancelAdvance();
        ActionsMenu m(colors, GetDpiForWindow(win));
        populateMenu(m);
        POINT p;
        GetCursorPos(&p);
        int anchorIndex = hover;
        bool fromToolbar = anchorIndex >= 0 && !files.empty() && buttons[anchorIndex].action == More;
        hover = -1;
        redraw();
        UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
        if (fromToolbar) {
            auto anchor = button(anchorIndex);
            p = {LONG((anchor.left + anchor.right) * dpi / 2), LONG((anchor.top - 8) * dpi)};
            ClientToScreen(win, &p);
            flags |= TPM_BOTTOMALIGN | TPM_CENTERALIGN;
        }
        trackingMenu = true;
        disarmSlides();
        int result = TrackPopupMenuEx(m.root, flags, p.x, p.y, win, nullptr);
        trackingMenu = false;
        armSlides();
        if (result)
            action(Action(result));
    }
    void timer() {
        KillTimer(win, 1);
        if (W && H && pic && pic->frames.size() > 1 && !paused)
            SetTimer(win, 1, pic->frames[frame].delay, nullptr);
    }
    bool deleting = false;
    bool (*confirmDelete)(HWND, const Path &) = nullptr;
    void (*reportDeleteFailure)(HWND) = nullptr;
    void deleteCurrent() {
        if (!pic || loading || deleting || files.empty() || browsingArchive)
            return;
        stopSlides();
        const auto path = files[index].path;
        deleting = true;
        auto stamp = pic->stamp;
        bool confirmed =
            confirmDelete ? confirmDelete(win, path) : RecycleDialog(win, colors, path).show(win);
        if (!confirmed) {
            deleting = false;
            return;
        }
        bool unchanged = stamp && pic && pic->stamp == stamp && !loading && !browsingArchive &&
                         index < files.size() && same(files[index].path, path) && fileStamp(path) == stamp;
        if (!unchanged || !recycleFile(win, path, *stamp)) {
            if (reportDeleteFailure)
                reportDeleteFailure(win);
            else
                RecycleDialog(win, colors, path, unchanged ? RecycleDialog::cannotRecycle
                                                          : RecycleDialog::fileChanged).show(win);
            deleting = false;
            return;
        }
        deleting = false;
        scanner.cancel();
        loader.trim();
        files.erase(files.begin() + index);
        // Keep the old frame until its replacement is ready. It no longer
        // belongs to any list entry, even if the next file has the same index.
        displayedIndex = detachedFrame;
        if (index && index == files.size())
            --index;
        wheelRemainder = 0;
        request();
        if (files.empty()) {
            KillTimer(win, 3);
            loading = false;
        }
    }
    static RawMode readRawMode(const Path &ini) {
        return GetPrivateProfileIntW(L"View", L"RawHighQuality", 0, ini.c_str()) == 1
                   ? RawMode::HighQuality : RawMode::Preview;
    }
    void setRawMode(RawMode mode) {
        if (mode == rawMode)
            return;
        rawMode = mode;
        refreshSettings();
        if (!preferences.empty())
            WritePrivateProfileStringW(L"View", L"RawHighQuality", mode == RawMode::HighQuality ? L"1" : L"0",
                                       preferences.c_str());
        if (files.empty())
            return;
        bool rawTarget = cameraRaw(files[index].path);
        bool sameView = pic && (displayedIndex == index || reloadingRaw);
        if (pic && (rawTarget || pic->rawSource != Image::RawSource::None))
            displayedIndex = detachedFrame;
        if (rawTarget) {
            int direction = browseDirection;
            request();
            reloadingRaw = sameView;
            browseDirection = direction;
            redraw();
        } else {
            // A non-RAW can have a RAW neighbour already decoding.
            preloadNext();
        }
    }
    void saveView(LPCWSTR key, UINT value) const {
        if (!preferences.empty())
            WritePrivateProfileStringW(L"View", key, std::to_wstring(value).c_str(), preferences.c_str());
    }
    void readControls() {
        auto get = [&](LPCWSTR key, UINT fallback) {
            return GetPrivateProfileIntW(L"View", key, fallback, preferences.c_str());
        };
        auto step = get(L"WheelZoomPercent", 25);
        wheelStep = step <= 100 ? step : 25;
        zoomWithCtrl = get(L"ZoomWithCtrl", 1) != 0;
        windowFollowsZoom = get(L"WindowFollowsZoom", 0) == 1;
        includeSubfolders = get(L"IncludeSubfolders", 0) == 1;
        allDepths = get(L"AllDepths", 0) == 1;
        UINT depth = get(L"SubfolderDepth", 1);
        subfolderDepth = depth && depth <= INT_MAX ? depth : 1;
    }
    void setSubfolderDepth(UINT depth) {
        if (!depth || depth > INT_MAX || subfolderDepth == depth)
            return;
        subfolderDepth = depth;
        saveView(L"SubfolderDepth", depth);
        if (includeSubfolders && !allDepths)
            rescanFolder();
    }
    void setWheelStep(UINT percent, bool save = true) {
        wheelStep = std::min(percent, 100u);
        if (save)
            saveView(L"WheelZoomPercent", wheelStep);
    }
    void setSlideInterval(UINT ms, bool save = true) {
        ms = std::clamp(ms, Slideshow::minMs, Slideshow::maxMs);
        ms = (ms + Slideshow::stepMs / 2) / Slideshow::stepMs * Slideshow::stepMs;
        if (slides.intervalMs != ms) {
            slides.intervalMs = ms;
            armSlides();
        }
        if (save)
            slides.save(preferences);
    }
    void action(Action a) {
        if (a >= SlideCurrent && a <= SlideEffectLast)
            return slideAction(a);
        if (a == RawPreview || a == RawHighQuality)
            return setRawMode(a == RawPreview ? RawMode::Preview : RawMode::HighQuality);
        if (a == TogglePreload) {
            preload = !preload;
            if (!preferences.empty())
                WritePrivateProfileStringW(L"View", L"Preload", preload ? L"1" : L"0", preferences.c_str());
            if (preload) {
                lastWheelStep = 0;
                browseDirection = 1;
                preloadNext();
            } else
                loader.trim();
            return;
        }
        if (a == About)
            return AboutDialog(win, colors, updateCheck).show(win);
        if (a == OpenSettings)
            return showSettings();
        if (a == Recycle)
            return deleteCurrent();
        if (a == ZoomWheel || a == ZoomCtrlWheel) {
            wheelRemainder = 0;
            zoomWithCtrl = a == ZoomCtrlWheel;
            return saveView(L"ZoomWithCtrl", zoomWithCtrl);
        }
        if (a == ZoomWindowFixed || a == ZoomWindowFollow) {
            windowFollowsZoom = a == ZoomWindowFollow;
            zoomBaseWidth = 0;
            return saveView(L"WindowFollowsZoom", windowFollowsZoom);
        }
        if (a >= ToggleSubfolders && a <= DepthAll) {
            auto before = scanDepth();
            if (a == ToggleSubfolders) {
                includeSubfolders = !includeSubfolders;
                saveView(L"IncludeSubfolders", includeSubfolders);
            } else {
                allDepths = a == DepthAll;
                saveView(L"AllDepths", allDepths);
            }
            if (before != scanDepth())
                rescanFolder();
            return;
        }
        if (a >= ThemeFirst && a <= ThemeLast) {
            setTheme(a - ThemeFirst);
            if (!preferences.empty())
                WritePrivateProfileStringW(L"View", L"Theme", std::to_wstring(themeIndex).c_str(),
                                           preferences.c_str());
            return;
        }
        if (a >= InfoAll && a <= InfoOff) {
            infoMode = a;
            zoomBaseWidth = 0;
            if (!preferences.empty())
                WritePrivateProfileStringW(L"View", L"Metadata", std::to_wstring(a - InfoAll).c_str(),
                                           preferences.c_str());
            preloadNext();
            adapt();
            redraw();
            return;
        }
        if (a == Open)
            return choose();
        if (a == OpenFolder)
            return chooseFolder();
        if (a == Full)
            return fullscreen();
        if (a == ToggleBorderless)
            return setBorderMode(borderless() ? BorderOff : lastBorderMode);
        if (a >= BorderOff && a <= BorderFollow)
            return setBorderMode(a);
        if (a == PinWindow) {
            SetWindowPos(win, pinned() ? HWND_NOTOPMOST : HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return redraw();
        }
        if (a == More)
            return menu();
        if (files.empty())
            return;
        if (a == Prev || a == Next)
            return navigate(a == Prev ? -1 : 1);
        if (loading && pic && displayedIndex == detachedFrame)
            return;
        size_t selected = loading && pic ? displayedIndex : index;
        auto path = files[selected].diskPath();
        switch (a) {
        case Refresh:
            open(path, selected);
            return;
        case Locate: {
            auto pidl = ILCreateFromPath(path.c_str());
            if (pidl) {
                SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
                ILFree(pidl);
            }
            return;
        }
        case Properties: {
            SHELLEXECUTEINFO exec{sizeof(exec)};
            exec.fMask = SEE_MASK_INVOKEIDLIST;
            exec.hwnd = win;
            exec.lpVerb = L"properties";
            exec.lpFile = path.c_str();
            exec.nShow = SW_SHOW;
            ShellExecuteEx(&exec);
            return;
        }
        case Copy: {
            if (OpenClipboard(win)) {
                size_t bytes = (path.native().size() + 1) * sizeof(wchar_t);
                auto mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
                if (auto ptr = GlobalLock(mem)) {
                    memcpy(ptr, path.c_str(), bytes);
                    GlobalUnlock(mem);
                    EmptyClipboard();
                    if (SetClipboardData(CF_UNICODETEXT, mem))
                        mem = nullptr;
                }
                if (mem)
                    GlobalFree(mem);
                CloseClipboard();
            }
            return;
        }
        default:
            break;
        }
        if (!pic)
            return;
        switch (a) {
        case Fit:
            zoomBaseWidth = 0;
            fit = true;
            break;
        case FitWidth:
        case FitHeight:
        case Actual:
            if (W <= 0 || bottom() <= 0)
                return;
            zoomBaseWidth = 0;
            if (a == Actual && windowFollowsZoom) {
                dx = dy = 0;
                return zoom(1, W / 2, bottom() / 2);
            }
            fit = false;
            dx = dy = 0;
            z = a == Actual ? 1 : a == FitWidth ? W / iw() : bottom() / ih();
            break;
        case Minus:
        case Plus:
            return zoom(z * (a == Plus ? 1.25f : .8f), W / 2, bottom() / 2);
        case Left:
        case Right:
            turns = (turns + (a == Right ? 1 : 3)) % 4;
            std::swap(mx, my);
            followPicture();
            break;
        case Mirror:
            mx = -mx;
            break;
        case Vertical:
            my = -my;
            break;
        case Pause:
            paused = !paused;
            timer();
            break;
        default:
            break;
        }
        adapt();
        redraw();
    }

    static constexpr float toolbarUnits = buttonCount + .75f + .5f + .4f + .6f;
    float unit() const { return std::min(42.f, (W / dpi - 24) / toolbarUnits); }
    D2D1_RECT_F button(int i) const {
        float u = unit(), x = (W / dpi - toolbarUnits * u) / 2;
        x += u * (i + (i > 2 ? .75f : 0) + (i >= 4 ? .5f : 0) + (i >= 6 ? .4f : 0) +
                  (buttons[i].action == Recycle ? .6f : 0));
        return RectF(x, H / dpi - 49, x + u * (buttons[i].action == Actual ? 1.75f : 1), H / dpi - 13);
    }
    int hit(float x, float y) const {
        if (files.empty()) {
            for (int i = 0; i < 2; ++i) {
                auto r = welcomeButton(i);
                if (PtInRect(&r, {LONG(x), LONG(y)}))
                    return i;
            }
            return -1;
        }
        if (pic && hasInfo() && (!loading || reloadingRaw) && !infoLayout.badge.empty() &&
            infoLayout.available == W / dpi && infoLayout.mode == infoMode) {
            auto r = infoLayout.badgeRect(bottom() / dpi);
            if (x >= r.left * dpi && x < r.right * dpi && y >= r.top * dpi && y < r.bottom * dpi)
                return rawBadgeHit;
        }
        if (!imageOnly())
            for (int i = 0; i < buttonCount; i++) {
                auto r = button(i);
                if (browsingArchive && buttons[i].action == Recycle)
                    continue;
                if (x >= r.left * dpi && x < r.right * dpi && y >= r.top * dpi && y < r.bottom * dpi)
                    return i;
            }
        return -1;
    }
    void toolbar(float w, float b) {
        float h = H / dpi;
        g.rect(RectF(0, b, w, h), colors.canvas);
        if (pic && hasInfo())
            info(w, b);
        auto base = Matrix3x2F::Scale(dpi, dpi);
        const bool topmost = pinned();
        for (auto group : {std::pair{0, 3}, std::pair{4, 5}, std::pair{6, buttonCount - 2},
                           std::pair{buttonCount - 1, buttonCount - 1}}) {
            auto l = button(group.first), r = button(group.second);
            g.rect(RectF(l.left - 3, l.top - 3, r.right + 3, l.bottom + 3), colors.panel, 14);
        }
        for (int i = 0; i < buttonCount; i++) {
            auto r = button(i);
            Action cmd = buttons[i].action;
            bool selected = cmd == PinWindow ? topmost
                                             : pic && ((cmd == Fit && fit) || (cmd == Actual && !fit && z == 1));
            bool muted = (browsingArchive && cmd == Recycle) ||
                         (!pic && cmd != Full && cmd != PinWindow && cmd != More);
            if (selected || hover == i)
                g.rect(RectF(r.left + 1, r.top, r.right - 1, r.bottom),
                       selected ? colors.accent : colors.hover, 11);
            UINT color = selected         ? colors.onAccent
                         : muted          ? colors.muted
                         : cmd == Recycle ? (colors.dark ? 0xff9099 : 0xb52539)
                         : cmd == Actual  ? colors.accent
                                          : colors.text;
            if (cmd == Actual) {
                wstring s = pic ? std::to_wstring(int(std::round(z * 100))) + L"%" : L"1:1";
                g.label(s, r, color, g.body.Get());
                continue;
            }
            auto center = Matrix3x2F::Translation((r.left + r.right) / 2, (r.top + r.bottom) / 2) * base;
            g.dc->SetTransform(center);
            g.brush->SetColor(ColorF(color));
            auto line = [&](float x, float y, float a, float c) {
                g.dc->DrawLine(Point2F(x, y), Point2F(a, c), g.brush.Get(), 1.65f);
            };
            if (cmd == Minus || cmd == Plus) {
                line(-6, 0, 6, 0);
                if (cmd == Plus)
                    line(0, -6, 0, 6);
            } else if (cmd == Fit || cmd == Full) {
                for (float a : {-1.f, 1.f})
                    for (float c : {-1.f, 1.f}) {
                        line(7 * a, 7 * c, 7 * a, 3 * c);
                        line(7 * a, 7 * c, 3 * a, 7 * c);
                    }
                if (cmd == Fit)
                    g.dc->FillRectangle(RectF(-3, -2, 3, 2), g.brush.Get());
            } else if (cmd == ToggleBorderless) {
                g.dc->DrawRoundedRectangle(RoundedRect(RectF(-8, -6, 8, 6), 1.5f, 1.5f), g.brush.Get(), 1.5f);
                g.dc->FillEllipse(Ellipse(Point2F(-4, -2.5f), 1.3f, 1.3f), g.brush.Get());
                line(-7.5f, 4, -3.5f, .5f);
                line(-3.5f, .5f, -1, 2.5f);
                line(-1, 2.5f, 3.5f, -2);
                line(3.5f, -2, 7.5f, 2);
            } else if (cmd == More) {
                for (float a : {-6.f, 0.f, 6.f})
                    g.dc->FillEllipse(Ellipse(Point2F(a, 0), 1.5f, 1.5f), g.brush.Get());
            } else {
                if (cmd == Left)
                    g.dc->SetTransform(Matrix3x2F::Scale(-1, 1) * center);
                g.label(buttons[i].icon, RectF(-15, -16, 15, 16), color, g.icons.Get());
            }
            g.dc->SetTransform(base);
        }
        if (hover == rawBadgeHit && hasInfo() && !infoLayout.badge.empty()) {
            auto r = infoLayout.badgeRect(b);
            float x = std::clamp((r.left + r.right) / 2, 92.f, std::max(92.f, w - 92));
            auto tip = RectF(x - 88, b - 43, x + 88, b - 9);
            g.rect(tip, colors.hover, 9);
            g.label(rawMode == RawMode::Preview ? L"所有 RAW 切换为高清" : L"所有 RAW 切换为预览",
                    tip, colors.text, g.body.Get());
        } else if (hover >= 0) {
            auto r = button(hover);
            float x = std::clamp((r.left + r.right) / 2, 84.f, std::max(84.f, w - 84));
            auto tip = RectF(x - 79, b - 43, x + 79, b - 9);
            g.rect(tip, colors.hover, 9);
            auto &btn = buttons[hover];
            g.label(btn.action == PinWindow && topmost ? L"取消置顶" : btn.name, tip, colors.text, g.body.Get());
        }
    }
    Graphics::ImageView displayedView() const {
        if (!pic || !g.bitmap || W <= 0 || bottom() <= 0)
            return {};
        bool sharp = tile && tile->area == wanted && g.detail;
        auto area = sharp ? tile->area : Region{0, 0, pic->sourceWidth(), pic->sourceHeight()};
        auto dest = RectF(float(area.x), float(area.y), float(area.x + area.w), float(area.y + area.h));
        float scale = sharp ? (pic->scalable() ? z / tile->previewScale() : z * area.step) : z / pic->previewScale();
        float cell = (sharp ? tile : pic)->hasTransparency && z > 0 ? std::round(10.f * dpi) / z : 0;
        return {sharp ? g.detail : g.bitmap, view(), dest, scale, cell, W, bottom()};
    }
    bool preferGpu() const { return W * H > (g.gpuRequested ? 2300000 : 2600000); }
    void paint(const RECT *dirty = nullptr) {
        if (!W || !H)
            return;
        // Keep one device across mixed directories. Switching it for every
        // animated file can leave large driver allocations resident.
        bool partial = dirty && !fullPaint && g.compact && pic && g.bitmap && !g.outgoing.image && !imageOnly() &&
                       dirty->top >= controlsRect().top && g.width == UINT(W) && g.height == UINT(H);
        fullPaint = false;
        // Avoid destroying and recreating both devices on every resize tick
        // near the switching threshold.
        bool useGpu = deferRendererSwitch && g.dc ? g.gpuRequested : preferGpu();
        if (g.dc && useGpu != g.gpuRequested && !g.outgoing.image) {
            schedule({});
            g = Graphics{};
        }
        try {
            if (!g.dc)
                g.init(win, UINT(W), UINT(H), useGpu);
            g.resize(UINT(W), UINT(H));
        } catch (HRESULT) {
            if (!useGpu)
                throw;
            schedule({});
            g = Graphics{};
            g.init(win, UINT(W), UINT(H), false);
            g.resize(UINT(W), UINT(H));
            g.gpuRequested = true; // Keep this fallback until the size class changes.
            partial = false;
        }
        auto dc = g.dc.Get();
        bool tooLarge = pic && std::max(pic->width, pic->height) > dc->GetMaximumBitmapSize();
        if (pic && !g.bitmap && !tooLarge)
            g.sharedStill = g.upload(pic, frame, g.bitmap);
        if (!loading)
            schedule(visible());
        if (tile && !g.detail) {
            // Shared tiles need the original pixels; uploaded tiles do not.
            if (!g.upload(tile, 0, g.detail))
                tile->frames.clear();
        }
        dc->BeginDraw();
        if (partial) {
            dc->SetTransform(Matrix3x2F::Identity());
            dc->PushAxisAlignedClip(RectF(0, float(controlsRect().top), W, H), D2D1_ANTIALIAS_MODE_ALIASED);
        }
        UINT background = imageOnly() ? 0x000000 : colors.canvas;
        dc->Clear(ColorF(background));
        float w = W / dpi, b = bottom() / dpi;
        auto base = Matrix3x2F::Scale(dpi, dpi);
        auto current = displayedView();
        if (current.image) {
            if (g.outgoing.image) {
                float t = std::min(1.f, float(GetTickCount64() - slides.animationStart) / Slideshow::animationMs);
                g.drawTransition(current, slides.effect, t, background);
            } else
                g.drawView(current);
        } else {
            dc->SetTransform(base);
            if (tooLarge || !message.empty())
                g.label(tooLarge ? L"图片尺寸超过显卡纹理上限" : message, RectF(0, 0, w, b), colors.secondary,
                        g.body.Get());
        }
        dc->SetTransform(base);
        if (!imageOnly())
            toolbar(w, b);
        if (!borderless() && pic && loading && !message.empty()) {
            auto tip = RectF(w / 2 - 62, 18, w / 2 + 62, 54);
            g.rect(tip, colors.panel, 18);
            g.label(message, tip, colors.text, g.body.Get());
        } else if ((!borderless() || slideNotice) && boundaryUntil > GetTickCount64()) {
            float half = detailNotice.empty() ? 62.f : 155.f;
            if (slideNotice)
                half = std::min({half, 20.f + 6.5f * float(detailNotice.size()), std::max(1.f, w / 2 - 5)});
            float top = std::clamp((b - 36) / 2, 0.f, 18.f);
            auto tip = RectF(w / 2 - half, top, w / 2 + half, top + 36);
            g.rect(tip, colors.panel, 18);
            g.label(detailNotice.empty() ? (index == 0 ? L"已到第一张" : L"已到最后一张") : detailNotice,
                    tip, colors.text, g.body.Get());
        }
        drawCaption([&](RECT r, LPCWSTR symbol, float iconSize, UINT bg, UINT fg) {
            dc->SetTransform(Matrix3x2F::Identity());
            g.rect(RectF(float(r.left), 0, float(r.right), float(r.bottom)), bg);
            float scale = iconSize / 17.f;
            dc->SetTransform(Matrix3x2F::Scale(scale, scale) *
                             Matrix3x2F::Translation((r.left + r.right) * .5f, r.bottom * .5f));
            g.label(symbol, RectF(-11, -11, 11, 11), fg, g.icons.Get());
            dc->SetTransform(base);
        });
        if (partial)
            dc->PopAxisAlignedClip();
        check(dc->EndDraw());
        if (g.swap)
            check(g.swap->Present(1, 0));
    }
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp) {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        switch (msg) {
        case WM_MEASUREITEM: {
            auto &d = *reinterpret_cast<MEASUREITEMSTRUCT *>(lp);
            if (!trackingMenu || d.CtlType != ODT_MENU || !d.itemData)
                break;
            ActionsMenu::measure(d);
            return TRUE;
        }
        case WM_DRAWITEM: {
            auto &d = *reinterpret_cast<DRAWITEMSTRUCT *>(lp);
            if (!trackingMenu || d.CtlType != ODT_MENU || !d.itemData)
                break;
            ActionsMenu::render(d);
            return TRUE;
        }
        case WM_CREATE: {
            setWindowIcons(GetDpiForWindow(win));
            wchar_t exe[32768]{};
            if (GetModuleFileName(nullptr, exe, 32768)) {
                preferences = Path(exe).replace_extension(L".ini");
                preload = GetPrivateProfileIntW(L"View", L"Preload", 1, preferences.c_str()) != 0;
                rawMode = readRawMode(preferences);
                slides.read(preferences);
                readControls();
                auto mode = GetPrivateProfileIntW(L"View", L"Metadata", 0, preferences.c_str());
                if (mode <= 2)
                    infoMode = Action(InfoAll + mode);
            }
            dpi = GetDpiForWindow(win) / 96.f;
            setTheme(preferences.empty() ? 0
                                         : GetPrivateProfileIntW(L"View", L"Theme", 0, preferences.c_str()));
            DragAcceptFiles(win, TRUE);
            return 0;
        }
        case WM_DROPFILES: {
            auto drop = HDROP(wp);
            wchar_t path[32768]{};
            DragQueryFile(drop, 0, path, 32768);
            DragFinish(drop);
            if (*path)
                open(path);
            return 0;
        }
        case listed: {
            List found;
            if (!scanner.take(UINT(wp), found))
                return 0;
            bool changedScope = std::exchange(rescanning, false);
            if (changedScope && !files.empty() && !lp && found.empty()) {
                stopSlides(false);
                files.clear();
                displayedIndex = index = 0;
                request();
            }
            if (files.empty()) {
                if (found.empty()) {
                    KillTimer(win, 3);
                    loading = false;
                    message = browsingArchive
                                  ? (lp ? L"无法读取压缩包，请检查文件、加密状态或 7z.dll" : L"压缩包中没有支持的图片")
                                  : (lp ? L"无法读取此文件夹" : L"此文件夹中没有支持的图片");
                    redraw();
                } else {
                    files = std::move(found);
                    index = 0;
                    if (browsingArchive && !refreshMember.empty()) {
                        for (size_t i = 0; i < files.size(); ++i) {
                            if (files[i].path == refreshMember) {
                                index = i;
                                if (!refreshOccurrence)
                                    break;
                                --refreshOccurrence;
                            }
                        }
                        refreshMember.clear();
                    }
                    request();
                }
            } else {
                auto locate = [&](size_t old) {
                    if (old >= files.size())
                        return detachedFrame;
                    auto it = std::find_if(found.begin(), found.end(),
                                           [&](const auto &file) { return sameFile(file, files[old]); });
                    return it == found.end() ? detachedFrame : size_t(it - found.begin());
                };
                auto target = locate(index);
                if (target != detachedFrame) {
                    displayedIndex = loading && pic ? locate(displayedIndex) : target;
                    index = target;
                    files = std::move(found);
                    if (changedScope) {
                        if (slides.active && files.size() < 2)
                            stopSlides(false);
                        else
                            armSlides();
                    }
                    preloadNext();
                    title();
                    redraw();
                } else if (changedScope && !lp && !found.empty()) {
                    // The current file was below the newly selected depth.
                    files = std::move(found);
                    index = 0;
                    displayedIndex = detachedFrame;
                    if (files.size() < 2)
                        stopSlides(false);
                    request();
                }
            }
            return 0;
        }
        case loaded: {
            HRESULT hr;
            auto previous = slides.advancing && slides.effect != SlideEffect::Cut && !IsIconic(win)
                                ? displayedView() : Graphics::ImageView{};
            float oldWidth = reloadingRaw && pic ? iw() * z : 0;
            float oldHeight = reloadingRaw && pic ? ih() * z : 0;
            auto oldSource = pic ? pic->rawSource : Image::RawSource::None;
            if (loader.take(UINT(wp), pic, hr, preload && displayedIndex != detachedFrame && !IsIconic(win))) {
                loading = false;
                slides.advancing = false;
                bool preserve = pic && oldWidth > 0 && oldHeight > 0;
                reloadingRaw = false;
                resetView(preserve);
                if (preserve && !fit) {
                    // Keep the same relative view when preview and RAW resolutions differ.
                    z = std::clamp(oldWidth / iw(), .001f, 128.f);
                    dx *= iw() * z / oldWidth;
                    dy *= ih() * z / oldHeight;
                }
                displayedIndex = index;
                title();
                if (preserve && pic->rawSource == oldSource) {
                    bool preview = pic->rawSource == Image::RawSource::EmbeddedPreview;
                    if (rawMode == RawMode::Preview)
                        detailNotice = preview ? L"RAW 加载方式已设为预览" : L"此图无可用预览，已显示 RAW";
                    else
                        detailNotice = preview ? L"此图无法解码 RAW，已显示预览" : L"RAW 加载方式已设为高清";
                    boundaryUntil = GetTickCount64() + 2000;
                    SetTimer(win, 4, 2000, nullptr);
                } else if (showBoundary) {
                    boundaryUntil = GetTickCount64() + 1200;
                    SetTimer(win, 4, 1200, nullptr);
                }
                if (IsIconic(win))
                    loader.trim();
                trimArchiveData(files[index], pic && !IsIconic(win));
                KillTimer(win, 3);
                message = pic                   ? L""
                          : hr == E_OUTOFMEMORY ? L"图片或动画超出解码内存限制"
                          : hr == HRESULT_FROM_WIN32(ERROR_FILE_INVALID) ? L"加载时文件已更改，请按 F5 重新加载"
                          : browsingArchive && hr == E_ACCESSDENIED ? L"暂不支持加密图片"
                          : same(files[index].path.extension(), L".psd") ? L"无法预览 PSD，请开启「最大兼容性」后重新保存"
                          : same(files[index].path.extension(), L".ai") ? L"无法预览 AI，请勾选「创建 PDF 兼容文件」后重新保存"
                          : same(files[index].path.extension(), L".svg") ? L"无法打开 SVG，请检查文件内容和画布尺寸"
                          : cameraRaw(files[index].path) ? L"无法读取 RAW，请检查文件或安装 RAW 图像扩展"
                                                : L"无法打开图片，请检查文件或系统解码器";
                followPicture();
                adapt();
                if (previous.image && pic && g.dc && !IsIconic(win) &&
                    SetTimer(win, Slideshow::animationTimer, 16, nullptr)) {
                    g.outgoing = std::move(previous);
                    slides.animationStart = GetTickCount64();
                }
                timer();
                armSlides();
                preloadNext();
                redraw();
            }
            return 0;
        }
        case detailed: {
            HRESULT hr;
            Picture result;
            if (!detailLoader.take(UINT(wp), result, hr))
                return 0;
            if (!pic || loading)
                return 0;
            if (!result && hr != E_ABORT) {
                detailNotice = hr == HRESULT_FROM_WIN32(ERROR_FILE_INVALID) ? L"文件已更改，请按 F5 重新加载"
                               : pic->animationPreview ? L"动画加载失败，仅显示首帧"
                                                       : L"无法加载高清细节，保留当前预览";
                boundaryUntil = GetTickCount64() + 2500;
                SetTimer(win, 4, 2500, nullptr);
                redraw();
            } else if (pic->animationPreview) {
                if (result && !result->area.w) {
                    result->metadata = pic->metadata;
                    pic = std::move(result);
                    g.bitmap.Reset();
                    schedule({});
                    timer();
                }
                redraw();
            } else if (result && result->area == wanted) {
                if (fit && pic && result->area == pic->fittedRegion(previewBounds(), turns % 2 != 0)) {
                    // Replace the old preview after resizing, without keeping a second full view.
                    result->metadata = pic->metadata;
                    infoLayout = {};
                    pic = std::move(result);
                    g.bitmap.Reset();
                    schedule({});
                } else {
                    tile = std::move(result);
                    g.detail.Reset();
                }
                redraw();
            }
            return 0;
        }
        case WM_TIMER:
            if (wp == zoomSettleTimer) {
                KillTimer(win, zoomSettleTimer);
                deferRendererSwitch = false;
                if (g.dc && preferGpu() != g.gpuRequested)
                    redraw();
                return 0;
            }
            if (wp == Slideshow::advanceTimer) {
                advanceSlide();
                return 0;
            }
            if (wp == Slideshow::animationTimer) {
                if (!g.outgoing.image || GetTickCount64() - slides.animationStart >= Slideshow::animationMs) {
                    KillTimer(win, Slideshow::animationTimer);
                    g.outgoing = {};
                }
                redraw();
                return 0;
            }
            if (wp == 6) {
                preloadNext();
                return 0;
            }
            if (wp == 5) {
                KillTimer(win, 5);
                if (!wheelDirection)
                    return 0;
                auto now = GetTickCount64();
                if (now < wheelDue && SetTimer(win, 5, UINT(wheelDue - now), nullptr))
                    return 0;
                int direction = wheelDirection;
                wheelDirection = 0;
                loadTarget(direction, wheelBurst, true);
                return 0;
            }
            if (wp == 4) {
                if (GetTickCount64() >= boundaryUntil) {
                    KillTimer(win, 4);
                    boundaryUntil = 0;
                    slideNotice = false;
                    redraw();
                }
                return 0;
            }
            if (wp == 3) {
                if (loading && !wheelDirection && GetTickCount64() - loadingSince >= 500) {
                    message = L"正在加载…";
                    KillTimer(win, 3);
                    redraw();
                }
                return 0;
            }
            if (wp == 2) {
                KillTimer(win, 2);
                if (!loading && pic && wanted.w)
                    detailLoader.request(win, files[index], rawMode, wanted, {}, false, pic);
                return 0;
            }
            if (wp == 1 && !loading && pic && !paused && pic->frames.size() > 1) {
                frame = (frame + 1) % UINT(pic->frames.size());
                if (g.bitmap && FAILED(g.bitmap->CopyFromMemory(nullptr, pic->frames[frame].pixels.data(),
                                                                pic->width * 4)))
                    g.bitmap.Reset();
                timer();
                redraw();
            }
            return 0;
        case WM_SIZING:
            // Fixed mode keeps the user's final rectangle across image changes.
            // Only follow mode constrains the drag to the image aspect ratio.
            if (borderMode == BorderFollow && !full) {
                auto &area = *reinterpret_cast<RECT *>(lp);
                if (pic)
                    constrainSizing(area, wp);
                followLength = std::max(area.right - area.left, area.bottom - area.top);
                return TRUE;
            }
            break;
        case WM_NCACTIVATE:
            if (borderless() && !IsIconic(win))
                return DefWindowProc(win, msg, wp, -1); // Update activation without painting the frame.
            break;
        case WM_NCPAINT:
            if (borderless() && !IsIconic(win))
                return 0;
            break;
        case WM_NCCALCSIZE:
            if (borderless() && !full) {
                // Keep the native sizing frame but give its pixels to the image.
                if (IsZoomed(win)) {
                    auto &area = *reinterpret_cast<RECT *>(lp);
                    MONITORINFO info{sizeof(info)};
                    if (GetMonitorInfo(MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST), &info))
                        area = info.rcWork;
                }
                return 0;
            }
            break;
        case WM_NCHITTEST:
            if (borderless() && !full) {
                if (IsZoomed(win))
                    return HTCLIENT;
                ScreenToClient(win, &p);
                if (captionHit(p) >= 0)
                    return HTCLIENT;
                float edge = 6 * dpi;
                bool left = p.x < edge, right = p.x >= W - edge;
                // Keep diagonal resizing just below the flush close button.
                if (right && p.y < captionButton(2).bottom + 2 * edge)
                    return HTTOPRIGHT;
                if (p.y < edge)
                    return left ? HTTOPLEFT : HTTOP;
                if (p.y >= H - edge)
                    return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                return left ? HTLEFT : right ? HTRIGHT : HTCLIENT;
            }
            break;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO *>(lp)->ptMinTrackSize = minWindowSize();
            return 0;
        case WM_DPICHANGED: {
            setWindowIcons(HIWORD(wp));
            dpi = HIWORD(wp) / 96.f;
            auto r = reinterpret_cast<RECT *>(lp);
            SetWindowPos(win, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
            return 0;
        }
        case WM_ENABLE:
            if (slides.active) {
                if (wp)
                    armSlides();
                else {
                    cancelAdvance();
                    disarmSlides();
                }
            }
            break;
        case WM_SIZE:
            if (!resizingForZoom) {
                zoomBaseWidth = 0;
                if (deferRendererSwitch) {
                    KillTimer(win, zoomSettleTimer);
                    deferRendererSwitch = false;
                }
            }
            captionVisible = false;
            captionHot = -1;
            W = LOWORD(lp);
            H = HIWORD(lp);
            KillTimer(win, 6);
            endTransition();
            if (wp == SIZE_MINIMIZED) {
                cancelAdvance();
                disarmSlides();
                welcomeMark.clear();
                schedule({});
                loader.trim();
                if (browsingArchive && !files.empty())
                    trimArchiveData(files[index], false);
                g = Graphics{};
                KillTimer(win, 1);
                return 0;
            }
            if (!g.dc)
                timer();
            if (slides.active && !slides.due)
                armSlides();
            if (preload && !loading && files.size() > 1)
                SetTimer(win, 6, 180, nullptr);
            if (resizingForZoom) {
                // Avoid rebuilding the device and reuploading the image while
                // successive wheel steps cross the GPU size threshold.
                if (g.dc && (deferRendererSwitch || preferGpu() != g.gpuRequested))
                    deferRendererSwitch = SetTimer(win, zoomSettleTimer, 160, nullptr) != 0;
                return 0; // zoom() still has to translate the cursor and update z.
            }
            adapt();
            redraw();
            return 0;
        case WM_ERASEBKGND:
            // Both the welcome screen and Direct2D cover the entire dirty area.
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(win, &ps);
            if (resizingForZoom) {
                EndPaint(win, &ps);
                return 0;
            }
            try {
                if (files.empty() || (!pic && loading && !g.dc))
                    welcome(ps.hdc);
                else
                    paint(&ps.rcPaint);
            } catch (HRESULT hr) {
                schedule({});
                g = Graphics{};
                if (hr == D2DERR_RECREATE_TARGET || hr == DXGI_ERROR_DEVICE_REMOVED ||
                    hr == DXGI_ERROR_DEVICE_RESET)
                    redraw();
                else {
                    wchar_t buf[100];
                    swprintf_s(buf, L"绘制失败 0x%08X", unsigned(hr));
                    SetWindowText(win, buf);
                }
            }
            EndPaint(win, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (bool(GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) == zoomWithCtrl) {
                wheelRemainder = 0;
                if (!wheelStep || !delta)
                    return 0;
                ScreenToClient(win, &p);
                zoom(z * std::pow(1.f + wheelStep / 100.f, float(delta) / WHEEL_DELTA), float(p.x),
                     float(p.y));
            } else if (files.size() > 1) {
                wheelRemainder += delta;
                int steps = wheelRemainder / WHEEL_DELTA;
                wheelRemainder %= WHEEL_DELTA;
                if (!steps && wheelDirection) {
                    // A precision wheel can send several sub-detents per step.
                    // Keep the same target but wait for the gesture to finish.
                    wheelDue = GetTickCount64() + wheelQuietMs;
                    wheelBurst = true;
                } else {
                    navigate(-steps, true);
                }
            }
            return 0;
        }
        case WM_LBUTTONDBLCLK:
            if (captionHit(p) >= 0 || hit(float(p.x), float(p.y)) == rawBadgeHit)
                return 0;
            if (p.y < bottom()) {
                if (pic)
                    fullscreen();
                return 0;
            }
            [[fallthrough]];
        case WM_LBUTTONDOWN: {
            if (int button = captionHit(p); button >= 0) {
                updateCaption(p);
                captionPressed = button;
                SetCapture(win);
                return 0;
            }
            int i = hit(float(p.x), float(p.y));
            if (i == rawBadgeHit)
                action(rawMode == RawMode::Preview ? RawHighQuality : RawPreview);
            else if (i >= 0)
                action(files.empty() ? (i == 1 ? OpenFolder : Open) : buttons[i].action);
            else if (borderless() && !full && (fit || !pic || (wp & MK_SHIFT))) {
                ClientToScreen(win, &p);
                SendMessage(win, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(p.x, p.y));
            } else if (pic && p.y < bottom()) {
                drag = true;
                last = p;
                SetCapture(win);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (captionPressed >= 0) {
                int button = std::exchange(captionPressed, -1);
                ReleaseCapture();
                if (captionHit(p) != button)
                    return 0;
                updateCaption({-1, -1});
                if (button == 0)
                    ShowWindow(win, SW_MINIMIZE);
                else if (button == 2)
                    SendMessage(win, WM_CLOSE, 0, 0);
                else if (full)
                    fullscreen();
                else
                    ShowWindow(win, IsZoomed(win) ? SW_RESTORE : SW_MAXIMIZE);
                return 0;
            }
            if (drag)
                ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            captionPressed = -1;
            drag = false;
            return 0;
        case WM_SETCURSOR: {
            // Choose the hand before DefWindowProc restores the class arrow.
            POINT cursor{};
            if (LOWORD(lp) == HTCLIENT && GetCursorPos(&cursor) && ScreenToClient(win, &cursor) &&
                hit(float(cursor.x), float(cursor.y)) != -1) {
                SetCursor(LoadCursor(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (imageOnly()) {
                bool wasOverButton = captionHot >= 0;
                updateCaption(p);
                if (!wasOverButton && captionHot >= 0) {
                    TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, win, 0};
                    TrackMouseEvent(&e);
                }
            }
            if (drag) {
                dx += p.x - last.x;
                dy += p.y - last.y;
                last = p;
                fit = false;
                redraw();
            }
            int i = hit(float(p.x), float(p.y));
            if (i != hover) {
                int previous = hover;
                hover = i;
                redrawHover(previous);
                TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, win, 0};
                TrackMouseEvent(&e);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (captionVisible)
                updateCaption({-1, -1});
            if (hover == -1)
                return 0;
            redrawHover(std::exchange(hover, -1));
            return 0;
        case WM_CONTEXTMENU:
            menu();
            return 0;
        case WM_SYSKEYDOWN:
            if (wp == VK_RETURN) {
                action(Properties);
                return 0;
            }
            break;
        case WM_KEYDOWN:
            if (GetKeyState(VK_CONTROL) < 0) {
                if (wp == 'O')
                    action(GetKeyState(VK_SHIFT) < 0 ? OpenFolder : Open);
                if (wp == 'E')
                    action(Locate);
                if (wp == 'C')
                    action(Copy);
                return 0;
            }
            switch (wp) {
            case VK_DELETE:
                if (!(lp & (1LL << 30)))
                    action(Recycle);
                break;
            case VK_ESCAPE:
                if (lp & (1LL << 30))
                    break;
                if (slides.active)
                    action(SlideStop);
                else if (full)
                    fullscreen();
                else if (borderless())
                    setBorderMode(BorderOff);
                else
                    SendMessage(win, WM_CLOSE, 0, 0);
                break;
            case 'B':
                if (!(lp & (1LL << 30)))
                    action(ToggleBorderless);
                break;
            case VK_F11:
            case VK_RETURN:
                if (!(lp & (1LL << 30)))
                    fullscreen();
                break;
            case VK_LEFT:
            case VK_PRIOR:
                action(Prev);
                break;
            case VK_RIGHT:
            case VK_NEXT:
                action(Next);
                break;
            case VK_HOME:
                if (index != 0) {
                    index = 0;
                    request(1);
                }
                break;
            case VK_END:
                if (index + 1 < files.size()) {
                    index = files.size() - 1;
                    request(-1);
                }
                break;
            case VK_SPACE:
                if (!(lp & (1LL << 30)))
                    action(slides.active ? SlidePause : Pause);
                break;
            case VK_F6:
                if (!(lp & (1LL << 30)))
                    action(GetKeyState(VK_SHIFT) < 0 ? SlideBeginning : slides.active ? SlideStop : SlideCurrent);
                break;
            case VK_F5:
                action(Refresh);
                break;
            case 'X':
                action(Mirror);
                break;
            case 'Y':
                action(Vertical);
                break;
            case 'W':
                action(FitWidth);
                break;
            case 'H':
                action(FitHeight);
                break;
            case 'R':
                action(Right);
                break;
            case 'L':
                action(Left);
                break;
            case '0':
                action(Fit);
                break;
            case '1':
                action(Actual);
                break;
            case VK_ADD:
            case VK_OEM_PLUS:
                action(Plus);
                break;
            case VK_SUBTRACT:
            case VK_OEM_MINUS:
                action(Minus);
                break;
            }
            return 0;
        case WM_CLOSE:
            saveWindowState();
            DestroyWindow(win);
            return 0;
        case WM_ENDSESSION:
            if (wp)
                saveWindowState();
            break;
        case WM_DESTROY:
            stopSlides(false);
            scanner.cancel();
            loader.clear(true);
            detailLoader.clear(true);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProc(win, msg, wp, lp);
    }
};

#include "settings.h"

static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto app = reinterpret_cast<App *>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        app = static_cast<App *>(reinterpret_cast<CREATESTRUCT *>(lp)->lpCreateParams);
        app->win = hwnd;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, LONG_PTR(app));
    }
    return app ? app->handle(msg, wp, lp) : DefWindowProc(hwnd, msg, wp, lp);
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    Apartment com;
    SetCurrentProcessExplicitAppUserModelID(L"MyPic.Desktop.Viewer");
    App app;
    WNDCLASSEX wc{sizeof(WNDCLASSEX)};
    wc.style = CS_DBLCLKS;
    wc.hInstance = instance;
    wc.lpfnWndProc = windowProc;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"MyPic.Window";
    wc.hIcon =
        static_cast<HICON>(LoadImage(instance, MAKEINTRESOURCE(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                     GetSystemMetrics(SM_CYICON), LR_SHARED));
    wc.hIconSm = static_cast<HICON>(LoadImage(instance, MAKEINTRESOURCE(101), IMAGE_ICON,
                                              GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                              LR_SHARED));
    if (!RegisterClassEx(&wc))
        return 1;
    HWND hwnd = CreateWindow(wc.lpszClassName, L"MyPic", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             1120, 760, nullptr, nullptr, instance, &app);
    if (!hwnd)
        return 2;
    show = app.restoreWindowState(show);
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLine(), &argc);
    if (argc > 1)
        app.open(argv[1]);
    LocalFree(argv);
    ShowWindow(hwnd, show);
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        if (app.settings && app.settings->translate(msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
