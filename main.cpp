// Copyright (C) 2026 Hippo-yf
// SPDX-License-Identifier: GPL-3.0-only

#include "actions_menu.h"
#include "about.h"
#include "associations.h"
#include "browser.h"
#include "graphics.h"
#include "loader.h"
#include "playback.h"
#include "recycle.h"
#include "themes.h"
#include "verses.h"
#include "welcome.h"
#include <chrono>
#include <cmath>
#include <commdlg.h>
#include <dwmapi.h>
#include <future>
#include <numbers>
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
    ToggleArchives,
    ToggleSubfolders,
    DepthLimited,
    DepthAll,
    EscRestoreBorder,
    EscCloseWindow,
    SlideCurrent,
    SlideBeginning,
    SlidePause,
    SlideStop,
    SlideLoop,
    SlideEffectFirst,
    SlideEffectLast = SlideEffectFirst + int(std::size(slideEffects)) - 1,
    OpenSettings,
    PreviousFrame,
    NextFrame,
    RateFirst,
    RateLast = RateFirst + int(std::size(Playback::rates)) - 1,
    ThemeFirst = 100,
    ThemeLast = ThemeFirst + int(std::size(themes)) - 1
};
static_assert(RateLast < ThemeFirst);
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
#ifdef MYPIC_TEST
constexpr UINT zoomLayerSubmitted = WM_APP + 40;
#endif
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
    Playback playback;
    Slideshow slides;
    Action borderMode = BorderOff, lastBorderMode = BorderFollow;
    bool closeOnBorderlessEsc = false;
    LONG followLength = 0;
    SIZE beforeFollow{};
    bool borderless() const { return borderMode != BorderOff; }
    bool imageOnly() const { return full || borderless(); }
    float W = 0, H = 0, dpi = 1, z = 1, dx = 0, dy = 0, mx = 1, my = 1;
    enum class ReadingMode { Normal, Tall, Wide };
    struct ReadingView {
        ReadingMode mode = ReadingMode::Normal;
        // Zoom relative to the short side, and fractions of the scrollable
        // distance. Resizing or entering fullscreen preserves the reading point.
        float zoom = 1, x = .5f, y = .5f;
        explicit operator bool() const { return mode != ReadingMode::Normal; }
    } reading;
    int turns = 0, hover = -1;
    int captionHot = -1, captionPressed = -1;
    bool captionVisible = false;
    POINT last{};
    WINDOWPLACEMENT saved{sizeof(WINDOWPLACEMENT)};
    wstring message, captionText;
    ULONGLONG loadingSince = 0;
    bool loading = false;
    int wheelRemainder = 0;
    UINT wheelStep = 25;
    bool zoomWithCtrl = true, windowFollowsZoom = false;
    struct ZoomFrame {
        float scale, centerX, centerY;
        POINT origin{};
        bool drawn = false;
    };
    std::optional<ZoomFrame> pendingZoom;
    bool zoomLayered = false;
    HWND zoomOverlay = nullptr;
    bool relativeZoom = false;
    struct ResizeView {
        float fitScale, scale, offsetX, offsetY;
    };
    std::optional<ResizeView> resizeView;
    struct WindowZoom {
        ResizeView view;
        double baseWidth, baseHeight, remainderX, remainderY;
    };
    std::optional<WindowZoom> beforeFull, beforeMaximize;
    bool maximizedView = false;
    static constexpr UINT_PTR zoomSettleTimer = 9;
    static constexpr unsigned transitionFrames = 6;
    static constexpr auto transitionDuration = std::chrono::milliseconds(100);
    struct ZoomAnchor {
        D2D1_POINT_2F screen;
        float imageX, imageY; // Offset from image center in oriented image units.
        // Only the viewport scales. The title bar and controls keep their size.
        double viewportX = 0, viewportY = 0, frameOffsetX = 0, frameOffsetY = 0;
    };
    struct ZoomMotion {
        float target;
        bool local = false;
        float fitFrom = 0;
        float nextSteps = 0;
        std::optional<POINT> nextPointer;
        RECT canvas{};
        Graphics layer;
        ComPtr<ID2D1GdiInteropRenderTarget> interop;
        ZoomAnchor anchor;
        unsigned frame = 0;
        std::array<float, transitionFrames> scales{};

        void retarget(float current, float next) {
            // Each detent follows a half-cosine curve. Keep pending movement
            // only when the new input continues in the same direction.
            bool continuing = (target - current) * (next - target) > 0;
            float base = continuing ? target : current;
            for (unsigned i = 0; i < transitionFrames; ++i) {
                float pending = continuing && frame + i < transitionFrames ? scales[frame + i] : base;
                float elapsed = float(i + 1) / transitionFrames;
                float progress = (1.f - std::cos(elapsed * std::numbers::pi_v<float>)) * .5f;
                scales[i] = pending + (next - base) * progress;
            }
            scales.back() = target = next;
            frame = 0;
        }
    };
    std::optional<ZoomMotion> zoomMotion;
    using TransitionClock = std::chrono::steady_clock;
    TransitionClock::time_point transitionStarted;
    long long transitionTick = 0;
    TransitionClock::time_point transitionDeadline() const {
        constexpr auto duration = std::chrono::duration_cast<TransitionClock::duration>(transitionDuration);
        return transitionStarted + duration * (transitionTick + 1) / transitionFrames;
    }
    HANDLE transitionTimer = nullptr;
    bool deferRendererSwitch = false;
    double zoomBaseWidth = 0, zoomBaseHeight = 0;
    double zoomRemainderX = 0, zoomRemainderY = 0;
    bool includeArchives = false, includeSubfolders = false, allDepths = false;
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
    Path refreshArchive, refreshMember;
    size_t refreshOccurrence = 0;
    ~App() {
        if (transitionTimer)
            CloseHandle(transitionTimer);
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
            auto strip = captionButton(0);
            strip.right = LONG(W);
            InvalidateRect(win, &strip, FALSE);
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
    bool animated() const { return pic && pic->frames.size() > 1; }
    float infoTop() const { return H - (imageOnly() || files.empty() ? 0 : (hasInfo() ? 94 : 62) * dpi); }
    float bottom() const {
        // Reserve the strip even while the first frame of a large animation
        // is being shown, so decoding the rest cannot move the image.
        bool strip = !imageOnly() && pic && (animated() || pic->animationPreview);
        return infoTop() - (strip ? PlaybackBar::height * dpi : 0);
    }
    bool showPlayback() const {
        return animated() && (!imageOnly() || playback.revealed || playback.seeking);
    }
    PlaybackBar playbackBar() const { return {W / dpi, bottom() / dpi, imageOnly()}; }
    // A pointer-anchored resize rounds each edge, so the full extent can
    // differ from the ideal one by a pixel even after switching back to Fit.
    bool alignedWindow() const {
        return borderMode == BorderFollow && !full && W > 0 && H > 0 &&
               std::abs(W * ih() - H * iw()) <= 1.001f * (iw() + ih());
    }
    bool coversViewport(float scale, float width, float height, float offsetX, float offsetY) const {
        // An edge rounded to the nearest physical pixel can differ by half
        // a pixel. viewScale handles that tie without exposing the background.
        return iw() * scale + 1.002f >= width + 2 * std::abs(offsetX) &&
               ih() * scale + 1.002f >= height + 2 * std::abs(offsetY);
    }
    bool requireImageCoverage() const {
        return borderMode == BorderFollow && !full && !IsZoomed(win);
    }
    bool atRoundedImageSize() const {
        return std::abs(iw() * z - W) <= 1.001f && std::abs(ih() * z - bottom()) <= 1.001f &&
               std::abs(dx) <= .501f && std::abs(dy) <= .501f;
    }
    bool snapToWindow() const {
        if (fit)
            return alignedWindow();
        if (full)
            return false;
        // Restored and manually sized windows can have a rounded extent
        // as well as a fractional offset. Keep both errors out of the raster.
        return (borderMode == BorderFollow && coversViewport(z, W, H, dx, dy)) ||
               (relativeZoom && windowFollowsZoom && atRoundedImageSize());
    }
    D2D1_POINT_2F viewScale() const {
        if (!snapToWindow())
            return Point2F(z, z);
        if (!windowFollowsZoom && fit)
            return Point2F(W / iw(), H / ih());
        // Keep the nominal scale unless an edge sits on a pixel center.
        return Point2F(std::max(z, (W + 2 * std::abs(dx) - .98f) / iw()),
                       std::max(z, (bottom() + 2 * std::abs(dy) - .98f) / ih()));
    }
    Matrix3x2F view() const {
        auto [sx, sy] = viewScale();
        return Matrix3x2F::Translation(-float(pic->sourceWidth()) / 2, -float(pic->sourceHeight()) / 2) *
               exifTransform(pic->orientation) * Matrix3x2F::Rotation(90.f * turns) *
               Matrix3x2F::Scale(sx * mx, sy * my) *
               Matrix3x2F::Translation(W / 2 + dx, bottom() / 2 + dy);
    }
    static RECT desktopBounds() {
        LONG x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        return {x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    }
    RECT visibleClient() const {
        RECT area{0, 0, LONG(W), LONG(H)};
        auto desktop = desktopBounds();
        POINT origin{};
        if (ClientToScreen(win, &origin)) {
            OffsetRect(&desktop, -origin.x, -origin.y);
            IntersectRect(&area, &area, &desktop);
        }
        return area;
    }
    UINT rasterLimit() const {
        return g.dc ? std::clamp(g.dc->GetMaximumBitmapSize(), 1u, 16384u) : 8192u;
    }
    Region fittedView() const {
        // The initial preview stays small. Once the view settles, a large
        // still can fill the actual display resolution on the detail worker.
        return pic->fittedRegion(previewBounds(), turns % 2 != 0, pic->scalable() ? 0 : rasterLimit());
    }
    Region visible() const {
        if (!pic || !pic->area.w || bottom() <= 0 || !(z > 0) || !std::isfinite(z))
            return {};
        if (pic->animationPreview)
            return {0, 0, pic->sourceWidth(), pic->sourceHeight(), 1};
        if (fit) {
            auto fitted = fittedView();
            return fitted == pic->area ? Region{} : fitted;
        }
        if ((!pic->scalable() && pic->previewScale() >= 1) ||
            z <= pic->previewScale() + 1.f / std::max(pic->sourceWidth(), pic->sourceHeight()))
            return {};
        auto inverse = view();
        if (!inverse.Invert())
            return {};
        // Quarter turns and reflections preserve axis-aligned rectangles.
        D2D1_POINT_2F tl{}, br = Point2F(W, bottom());
        if (g.clipped && !zoomMotion) {
            auto area = visibleClient();
            tl = Point2F(float(area.left), float(area.top));
            br = Point2F(float(area.right), std::min(br.y, float(area.bottom)));
            if (tl.x >= br.x || tl.y >= br.y)
                return {};
        }
        auto a = inverse.TransformPoint(tl), b = inverse.TransformPoint(br);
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
        auto limit = rasterLimit();
        while (std::max(result.cols(), result.rows()) > limit)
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
    void info(Graphics &output, float w, float b) {
        // A fully fitting single row only moves horizontally on a resize.
        // Remeasure when crossing the wrap threshold or changing content.
        if (infoLayout.mode == infoMode && !infoLayout.compactText && infoLayout.firstWidth() <= w - 24)
            infoLayout.available = w;
        else if (infoLayout.available != w || infoLayout.mode != infoMode)
            measureInfo(w);
        const auto &row = infoLayout;
        float x = (w - row.firstWidth()) / 2;
        float y = b + (row.second.empty() ? 18 : 10);
        auto font = row.compactText ? output.infoSmall.Get() : output.body.Get();
        if (!row.badge.empty()) {
            auto r = row.badgeRect(b);
            auto box = RectF(r.left + .5f, r.top + 1.5f, r.right - .5f, r.bottom - 1.5f);
            bool hot = hover == rawBadgeHit;
            if (hot)
                output.rect(box, colors.accent, 4);
            output.brush->SetColor(ColorF(colors.accent));
            output.dc->DrawRoundedRectangle(RoundedRect(box, 4, 4), output.brush.Get(), 1);
            output.label(row.badge, r, hot ? colors.onAccent : colors.accent, output.badge.Get());
            x += row.badgeSpace;
        }
        output.label(row.basic, RectF(x, y - 10, x + row.basicWidth, y + 10), colors.accent, font);
        if (!row.extra.empty()) {
            x += row.basicWidth;
            output.rect(RectF(x + 9, y - 6, x + 10, y + 6), colors.hover);
            x += row.gap;
            output.label(row.extra, RectF(x, y - 10, x + row.extraWidth, y + 10), colors.secondary, font);
        }
        if (!row.second.empty()) {
            float left = (w - row.secondWidth) / 2;
            output.label(row.second, RectF(left, b + 19, left + row.secondWidth, b + 39), colors.secondary,
                    output.infoSmall.Get(), DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }
    float iw() const { return float(turns % 2 ? pic->displayHeight() : pic->displayWidth()); }
    float ih() const { return float(turns % 2 ? pic->displayWidth() : pic->displayHeight()); }
    ReadingMode readingMode() const {
        // Use the oriented source dimensions, never the rounded preview.
        if (!pic)
            return ReadingMode::Normal;
        uint64_t width = pic->displayWidth(), height = pic->displayHeight();
        if (turns % 2)
            std::swap(width, height);
        if (height > 2 * width)
            return ReadingMode::Tall;
        if (width > 2 * height)
            return ReadingMode::Wide;
        return ReadingMode::Normal;
    }
    void setReadingMode(ReadingMode mode) {
        reading = {mode};
        if (mode == ReadingMode::Tall)
            reading.y = 0;
        if (mode == ReadingMode::Wide)
            reading.x = 0;
        fit = !reading;
        relativeZoom = false;
        zoomBaseWidth = 0;
    }
    float readingScale() const {
        return reading.mode == ReadingMode::Tall ? W / iw() : bottom() / ih();
    }
    float minReadingScale() const {
        return requireImageCoverage() ? std::max(W / iw(), bottom() / ih()) : fitScale();
    }
    void rememberReadingPosition() {
        boundImagePosition();
        float spanX = iw() * z - W, spanY = ih() * z - bottom();
        reading.x = spanX > .01f ? .5f - dx / spanX : .5f;
        reading.y = spanY > .01f ? .5f - dy / spanY : .5f;
        reading.zoom = z / readingScale();
    }
    void panReading(float x, float y) {
        if (!reading || !pic || W <= 0 || bottom() <= 0)
            return;
        stopZoomMotion();
        endTransition();
        float oldX = dx, oldY = dy;
        dx += x;
        dy += y;
        rememberReadingPosition();
        if (dx != oldX || dy != oldY)
            redraw();
    }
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
    float fitScale() const {
        if (alignedWindow()) {
            float scale = std::max(W, H) / std::max(iw(), ih());
            // If the two dimensions rounded in opposite directions, split
            // their error equally. Neither edge then misses by over 0.5 px.
            if (std::abs(W - iw() * scale) > 1 || std::abs(H - ih() * scale) > 1)
                return (W + H) / (iw() + ih());
            return scale;
        }
        return std::min(W / iw(), bottom() / ih());
    }
    void boundImagePosition() {
        float limitX = std::max(0.f, (iw() * z - W) / 2);
        float limitY = std::max(0.f, (ih() * z - bottom()) / 2);
        dx = std::clamp(dx, -limitX, limitX);
        dy = std::clamp(dy, -limitY, limitY);
    }
    void scaleView(const ResizeView &start) {
        z = clampZoom(start.scale * (fitScale() / start.fitScale));
        dx = start.offsetX * (z / start.scale);
        dy = start.offsetY * (z / start.scale);
    }
    void fitExpanded(std::optional<WindowZoom> &savedView) {
        savedView.reset();
        if (pic && !fit && relativeZoom && W > 0 && bottom() > 0) {
            savedView = WindowZoom{{fitScale(), z, dx, dy}, zoomBaseWidth, zoomBaseHeight,
                                   zoomRemainderX, zoomRemainderY};
            fit = true;
        }
    }
    void restoreExpanded(std::optional<WindowZoom> &savedView) {
        if (reading) {
            savedView.reset();
            return;
        }
        // Fullscreen and maximized gestures scale only the image. Do not
        // carry that independent magnification into a following window.
        if (pic && !fit && ((relativeZoom && canFollowZoom()) ||
                           (requireImageCoverage() && !coversViewport(z, W, H, dx, dy)))) {
            fit = true;
            relativeZoom = false;
            zoomBaseWidth = 0;
        }
        if (savedView && pic && fit && W > 0 && bottom() > 0) {
            fit = false;
            relativeZoom = true;
            scaleView(savedView->view);
            zoomBaseWidth = savedView->baseWidth;
            zoomBaseHeight = savedView->baseHeight;
            zoomRemainderX = savedView->remainderX;
            zoomRemainderY = savedView->remainderY;
        }
        savedView.reset();
    }
    void adapt() {
        if (!pic || W <= 0 || bottom() <= 0)
            return;
        if (reading) {
            z = std::max(minReadingScale(), readingScale() * reading.zoom);
            dx = (.5f - reading.x) * std::max(0.f, iw() * z - W);
            dy = (.5f - reading.y) * std::max(0.f, ih() * z - bottom());
        } else if (fit) {
            z = fitScale();
            dx = dy = 0;
        }
    }
    POINT minWindowSize() const {
        return borderless() ? POINT{LONG(48 * dpi), LONG(48 * dpi)} : POINT{LONG(448 * dpi), LONG(320 * dpi)};
    }
    struct ZoomLimits {
        RECT window, work;
        POINT minimum;
        double frameW, frameH, minScale, maxScale;
        bool atMax;
    };
    std::optional<ZoomLimits> zoomLimits() {
        if (!canFollowZoom())
            return {};
        RECT r{};
        MONITORINFO monitor{sizeof(monitor)};
        if (!GetWindowRect(win, &r) ||
            !GetMonitorInfo(MonitorFromWindow(win, MONITOR_DEFAULTTONEAREST), &monitor))
            return {};
        auto work = monitor.rcWork;
        const double contentW = W, contentH = bottom();
        const double frameW = r.right - r.left - contentW, frameH = r.bottom - r.top - contentH;
        // Keep the initial viewport even after hitting a size limit so reversing
        // a wheel gesture returns to the same size without accumulating rounding.
        if (zoomBaseWidth == 0) {
            zoomRemainderX = zoomRemainderY = 0;
            // Do not propagate the rounded window's aspect error to later frames.
            zoomBaseWidth = std::abs(iw() * z - contentW) <= 1.001 ? iw() : contentW / z;
            zoomBaseHeight = std::abs(ih() * z - contentH) <= 1.001 ? ih() : contentH / z;
        }
        // At the upper stop the picture, not a previously letterboxed
        // viewport, determines the aspect ratio. The chrome stays fixed.
        auto maxScale = std::min((work.right - work.left - frameW) / iw(),
                                 (work.bottom - work.top - frameH) / ih());
        if (maxScale <= 0)
            return {};
        bool atMax = std::abs(contentW - iw() * maxScale) <= 1.001 &&
                     std::abs(contentH - ih() * maxScale) <= 1.001;
        if (atMax) {
            zoomBaseWidth = iw();
            zoomBaseHeight = ih();
        }
        auto minimum = minWindowSize();
        auto minScale = std::max((minimum.x - frameW) / zoomBaseWidth, (minimum.y - frameH) / zoomBaseHeight);
        return ZoomLimits{r, work, minimum, frameW, frameH, std::min(minScale, maxScale), maxScale, atMax};
    }
    ZoomAnchor zoomAnchor(D2D1_POINT_2F point, POINT origin, const std::optional<ZoomLimits> &limits) const {
        if (zoomMotion && !zoomMotion->local && !zoomMotion->fitFrom &&
            point.x == zoomMotion->anchor.screen.x && point.y == zoomMotion->anchor.screen.y)
            return zoomMotion->anchor;
        auto [sx, sy] = viewScale();
        ZoomAnchor m{point, (point.x - origin.x - W / 2 - dx) / sx,
                            (point.y - origin.y - bottom() / 2 - dy) / sy};
        if (!limits)
            return m;
        auto r = limits->window;
        m.frameOffsetX = (r.left + r.right) * .5 - origin.x - W * .5;
        m.frameOffsetY = (r.top + r.bottom) * .5 - origin.y - bottom() * .5;
        m.viewportX = (point.x - origin.x - W * .5 - zoomRemainderX) / z;
        m.viewportY = (point.y - origin.y - bottom() * .5 - zoomRemainderY) / z;
        // After a manual resize the previous rounding remainders are gone.
        // For a fitted picture round the image's own edges, including any
        // subpixel pan, rather than starting from the rounded window center.
        if (zoomBaseWidth == iw() && zoomBaseHeight == ih()) {
            m.viewportX = m.imageX;
            m.viewportY = m.imageY;
        }
        return m;
    }
    struct ZoomSize {
        RECT window;
        POINT position, shift;
        LONG width, height;
        double remainderX, remainderY;
    };
    std::optional<ZoomSize> zoomSize(float nz) {
        auto limits = zoomLimits();
        if (!limits)
            return {};
        auto [r, work, minimum, frameW, frameH, minScale, maxScale, atMax] = *limits;
        double scale = std::clamp(double(nz), minScale, maxScale);
        double width = zoomBaseWidth * scale, height = zoomBaseHeight * scale;
        double midX = (r.left + r.right) * .5, midY = (r.top + r.bottom) * .5;
        if (zoomMotion) {
            auto &m = zoomMotion->anchor;
            midX = m.screen.x + m.frameOffsetX - m.viewportX * scale;
            midY = m.screen.y + m.frameOffsetY - m.viewportY * scale;
            // Ease away any padding from a manually sized window over
            // the same six frames used to reach the largest fitted image.
            if (float from = zoomMotion->fitFrom) {
                double t = std::clamp((scale - from) / (maxScale - from), 0., 1.);
                width = std::lerp(zoomBaseWidth * from, iw() * maxScale, t);
                height = std::lerp(zoomBaseHeight * from, ih() * maxScale, t);
            }
        }
        // Round the two edges independently. Rounding the extent first
        // can leave an entire background pixel on the far side.
        struct Axis { LONG start, extent, shift; double remainder; };
        auto axis = [](double mid, double span, LONG minimum, LONG low, LONG high) -> Axis {
            LONG start = std::lround(mid - span * .5);
            LONG extent = std::clamp(std::lround(mid + span * .5) - start, std::min(minimum, high - low), high - low);
            double remainder = mid - (start + extent * .5);
            LONG position = std::clamp(start, low, high - extent);
            return {position, extent, position - start, std::abs(remainder) <= .501 ? remainder : 0.};
        };
        auto x = axis(midX, width + frameW, minimum.x, work.left, work.right);
        auto y = axis(midY, height + frameH, minimum.y, work.top, work.bottom);
        return ZoomSize{r, {x.start, y.start}, {x.shift, y.shift}, x.extent, y.extent, x.remainder, y.remainder};
    }
    void resizeForZoom(const ZoomSize &size, float scale, float centerX, float centerY) {
        auto r = size.window;
        auto [left, top] = size.position;
        LONG width = size.width, height = size.height;
        zoomRemainderX = size.remainderX;
        zoomRemainderY = size.remainderY;
        if (!zoomLayered && width == r.right - r.left && height == r.bottom - r.top &&
            left == r.left && top == r.top) {
            layoutZoom(scale, centerX, centerY, true);
            return redraw();
        }
        // WM_SIZE and WM_PAINT can run inside SetWindowPos. Supply the new
        // transform before either can see the resized client rectangle.
        pendingZoom = ZoomFrame{scale, centerX, centerY};
        ClientToScreen(win, &pendingZoom->origin);
        // SetWindowPos can move the old pixels for a whole display refresh,
        // even when WM_SIZE presents a pre-rendered frame synchronously.
        if (zoomMotion && g.bitmap && pic && !loading && IsWindowVisible(win) &&
            presentZoomLayer(r, {left, top}, {width, height})) {
            pendingZoom.reset();
            return;
        }
        releaseZoomLayer();
        // The dimensions already respect minWindowSize and the work area.
        // DefWindowProc can otherwise impose the hidden caption's minimum width.
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS;
        if (borderless())
            flags |= SWP_NOSENDCHANGING;
        SetWindowPos(win, nullptr, left, top, width, height, flags);
        if (!pendingZoom->drawn)
            drawZoomFrame(); // Windows can suppress WM_SIZE when it clamps a size.
        pendingZoom.reset();
    }
    void releaseZoomLayer(bool repaint = false) {
        if (!zoomOverlay)
            return;
        zoomLayered = false;
        // Keep the last image on screen until the native client is ready.
        if (repaint) {
            redraw();
            if (IsWindowVisible(win) && !IsIconic(win)) {
                UpdateWindow(win);
                // The HWND paint can still be queued while the cover is
                // removed. Wait only at handoff, never between zoom frames.
                DwmFlush();
            }
        }
        DestroyWindow(std::exchange(zoomOverlay, nullptr));
    }
    void deferZoomRendererSwitch() {
        // Keep the current device if a gesture crosses the GPU threshold.
        if (g.dc && (deferRendererSwitch || preferGpu() != g.gpuRequested))
            deferRendererSwitch = SetTimer(win, zoomSettleTimer, 160, nullptr) != 0;
    }
    bool submitZoomLayer(HDC surface, POINT position, SIZE size, SIZE client, bool shrinking) {
        // The compositor can move even a layered HWND before replacing its
        // pixels. Keep the overlay in screen coordinates and animate within it.
        if (!zoomOverlay)
            zoomOverlay = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_LAYERED,
                                          L"STATIC", nullptr, WS_POPUP, 0, 0, 0, 0, win, nullptr,
                                          GetModuleHandle(nullptr), nullptr);
        if (!zoomOverlay)
            return false;
        constexpr UINT flags = SWP_NOACTIVATE | SWP_NOZORDER;
        auto moveFrame = [&] {
            UINT options = flags | SWP_NOCOPYBITS;
            if (borderless())
                options |= SWP_NOSENDCHANGING;
            return SetWindowPos(win, nullptr, position.x, position.y, size.cx, size.cy, options);
        };
        // Always cover the larger of the two rectangles. Contract the frame
        // under the old image, or grow it after presenting the larger image.
        if (zoomLayered && shrinking && !moveFrame())
            return false;
        const auto &canvas = zoomMotion->canvas;
        POINT source{}, origin{canvas.left, canvas.top};
        SIZE extent{canvas.right - canvas.left, canvas.bottom - canvas.top};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        if (!UpdateLayeredWindow(zoomOverlay, nullptr, &origin, &extent, surface, &source, 0, &blend, ULW_ALPHA))
            return false;
        fullPaint = false;
        if (!zoomLayered && !borderless()) {
            auto batch = BeginDeferWindowPos(2);
            if (batch)
                batch = DeferWindowPos(batch, zoomOverlay, nullptr, 0, 0, 0, 0,
                                       flags | SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
            if (batch)
                batch = DeferWindowPos(batch, win, nullptr, position.x, position.y, size.cx, size.cy,
                                       flags | SWP_NOCOPYBITS);
            zoomLayered = true;
            if (!batch || !EndDeferWindowPos(batch))
                return false;
        } else if (!zoomLayered || !shrinking) {
            if (!zoomLayered)
                ShowWindow(zoomOverlay, SW_SHOWNOACTIVATE);
            zoomLayered = true;
            if (!moveFrame())
                return false;
        }
        if (W != client.cx || H != client.cy)
            return false;
#ifdef MYPIC_TEST
        SendMessage(win, zoomLayerSubmitted, WPARAM(surface), MAKELPARAM(client.cx, client.cy));
#endif
        return true;
    }
    bool presentZoomLayer(const RECT &previous, POINT position, SIZE size) {
        auto &next = *pendingZoom;
        // Keep the measured non-client margins constant in physical pixels.
        POINT origin{position.x + (next.origin.x - previous.left), position.y + (next.origin.y - previous.top)};
        SIZE client{size.cx - (previous.right - previous.left - LONG(W)),
                    size.cy - (previous.bottom - previous.top - LONG(H))};
        if (client.cx <= 0 || client.cy <= 0)
            return false;
        auto &canvas = zoomMotion->canvas;
        // Anchor the top-left for the whole trajectory. The far edges track
        // the client so each resize publishes a fresh surface instead of
        // overwriting a same-size bitmap the compositor may still be reading.
        if (IsRectEmpty(&canvas) || zoomMotion->frame == 1) {
            UnionRect(&canvas, &canvas, &previous);
            if (auto goal = zoomSize(zoomMotion->target)) {
                auto [x, y] = goal->position;
                RECT end{x, y, x + goal->width, y + goal->height};
                UnionRect(&canvas, &canvas, &end);
            }
        }
        // Keep the full client geometry (including negative coordinates)
        // for the transform, but never allocate an offscreen-sized overlay.
        auto desktop = desktopBounds();
        RECT area{origin.x, origin.y, origin.x + client.cx, origin.y + client.cy};
        if (!IntersectRect(&area, &area, &desktop))
            return false;
        UnionRect(&canvas, &canvas, &area);
        IntersectRect(&canvas, &canvas, &desktop);
        // Allocate for the trajectory, but submit only the current extent.
        // Keeping UpdateLayeredWindow's varying size is important for DWM.
        UINT capacityW = canvas.right - canvas.left, capacityH = canvas.bottom - canvas.top;
        canvas.right = area.right;
        canvas.bottom = area.bottom;
        auto offset = Point2F(float(origin.x - canvas.left), float(origin.y - canvas.top));
        auto &layer = zoomMotion->layer;
        auto &interop = zoomMotion->interop;
        if (!interop || layer.brush.Get() != g.brush.Get() || layer.width < capacityW || layer.height < capacityH) {
            interop.Reset();
            layer = {};
            try {
                layer.initLayer(g, capacityW, capacityH);
                check(layer.dc.As(&interop));
            } catch (HRESULT) {
                return false; // Some devices have no GDI-compatible target.
            }
        }
        float oldW = W, oldH = H;
        W = float(client.cx);
        H = float(client.cy);
        captionVisible = false;
        captionHot = -1;
        layoutZoom(next.scale, next.centerX + (next.origin.x - origin.x),
                   next.centerY + (next.origin.y - origin.y), true);
        bool submitted = false;
        auto dc = layer.dc;
        dc->BeginDraw();
        try {
            dc->SetTransform(Matrix3x2F::Identity());
            // drawScene clears the client. Clear only the exposed padding,
            // including pixels left by the preceding larger frame.
            auto clearPadding = [&](D2D1_RECT_F r) {
                dc->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
                dc->Clear(ColorF(0.f, 0.f, 0.f, 0.f));
                dc->PopAxisAlignedClip();
            };
            if (offset.x > 0)
                clearPadding(RectF(0, 0, offset.x, offset.y + H));
            if (offset.y > 0)
                clearPadding(RectF(std::max(0.f, offset.x), 0, offset.x + W, offset.y));
            dc->PushAxisAlignedClip(RectF(offset.x, offset.y, offset.x + W, offset.y + H),
                                    D2D1_ANTIALIAS_MODE_ALIASED);
            drawScene(layer, nullptr, false, offset);
            dc->PopAxisAlignedClip();
            HDC surface = nullptr;
            auto active = interop; // Native resizing can dispatch messages synchronously.
            check(active->GetDC(D2D1_DC_INITIALIZE_MODE_COPY, &surface));
            submitted = submitZoomLayer(surface, position, size, client, W < oldW || H < oldH);
            RECT unchanged{};
            check(active->ReleaseDC(&unchanged));
        } catch (HRESULT) {
            // Use the ordinary resize and paint path below on device loss.
            submitted = false;
        }
        if (FAILED(dc->EndDraw()) || !submitted) {
            if (zoomMotion)
                zoomMotion->interop.Reset();
            submitted = false;
        }
        if (submitted) {
            deferZoomRendererSwitch();
            if (borderMode == BorderFollow)
                followLength = std::max(size.cx, size.cy);
            return true;
        }
        // A shrink may have committed the native resize before a layer
        // failure. Retrying the same size need not trigger another WM_SIZE.
        RECT actual{};
        if (GetClientRect(win, &actual)) {
            W = float(actual.right);
            H = float(actual.bottom);
        } else {
            W = oldW;
            H = oldH;
        }
        return false;
    }
    void drawZoomFrame() {
        auto &next = *pendingZoom;
        POINT origin{};
        ClientToScreen(win, &origin);
        if (borderMode == BorderFollow)
            followLength = LONG(std::max(W, H));
        layoutZoom(next.scale, next.centerX + (next.origin.x - origin.x),
                   next.centerY + (next.origin.y - origin.y), true);
        next.drawn = true;
        redraw();
        if (IsWindowVisible(win))
            UpdateWindow(win);
    }
    bool canFollowZoom() const {
        return windowFollowsZoom && !reading && !full && !IsZoomed(win) && !IsIconic(win) && W > 0 && bottom() > 0;
    }
    float clampZoom(float value) const {
        float limit = pic->scalable() ? std::max(128.f, 8192.f / std::max(iw(), ih())) : 128.f;
        if (reading)
            limit = std::max(limit, std::max(W / iw(), bottom() / ih()));
        return std::clamp(value, .001f, limit);
    }
    void stopZoomMotion(bool completed = false) {
        if (!zoomMotion)
            return;
        if (transitionTimer)
            CancelWaitableTimer(transitionTimer);
        if (zoomMotion->fitFrom)
            zoomBaseWidth = 0;
        zoomMotion.reset();
        releaseZoomLayer(completed || zoomOverlay != nullptr);
        if (preload && !loading && files.size() > 1 && !IsIconic(win))
            SetTimer(win, 6, 180, nullptr);
        title();
        if (!completed)
            redraw();
    }
    void startTransitionClock() {
        if (!transitionTimer)
            transitionTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                               TIMER_MODIFY_STATE | SYNCHRONIZE);
        transitionStarted = TransitionClock::now();
        transitionTick = 0;
    }
    // Wait on the UI thread alongside input, without sleeping through wheel
    // messages. Keep deadlines independent of the time spent resizing/painting.
    bool transitionActive() const { return zoomMotion || g.outgoing.image; }
    void waitTransitionFrame() {
        if (!transitionActive())
            return;
        auto now = TransitionClock::now();
        // Begin drawing halfway through each frame slot so the last resize
        // and paint have time to finish before the 100 ms presentation deadline.
        constexpr auto lead = std::chrono::duration_cast<TransitionClock::duration>(transitionDuration) / (2 * transitionFrames);
        auto nextFrame = transitionDeadline() - lead;
        if (now < nextFrame) {
            auto remaining = nextFrame - now;
            LARGE_INTEGER due{};
            due.QuadPart = -std::max<LONGLONG>(1, std::chrono::duration_cast<std::chrono::nanoseconds>(remaining).count() / 100);
            bool armed = transitionTimer && SetWaitableTimer(transitionTimer, &due, 0, nullptr, nullptr, FALSE);
            DWORD timeout = DWORD(std::chrono::ceil<std::chrono::milliseconds>(remaining).count());
            MsgWaitForMultipleObjectsEx(armed ? 1 : 0, armed ? &transitionTimer : nullptr, timeout,
                                        QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            now = TransitionClock::now();
            if (!transitionActive() || now < transitionDeadline() - lead)
                return;
        }
        if (zoomMotion) {
            stepZoom();
        } else {
            if (++transitionTick >= transitionFrames)
                g.outgoing = {};
            redraw();
            if (IsWindowVisible(win))
                UpdateWindow(win);
        }
    }
    void zoomBy(float steps, std::optional<POINT> cursor = {}) {
        if (!pic || !(z > 0) || !steps || IsIconic(win) || (loading && displayedIndex == detachedFrame))
            return;
        // A zero setting disables only the wheel, not the toolbar or keys.
        float factor = 1.f + (wheelStep ? wheelStep : 25u) / 100.f;
        float pending = zoomMotion ? zoomMotion->target : z;
        // The fitted endpoint can have a different aspect ratio than the
        // starting window. Reverse from the current intermediate rectangle.
        if (zoomMotion && zoomMotion->fitFrom && steps < 0)
            zoomBaseWidth = 0;
        auto limits = zoomLimits();
        // Once a wheel burst starts moving, reverse from the visible scale.
        // A button can still undo one detent, unless the remaining target
        // would make the window keep moving in the wrong direction.
        float multiplier = std::pow(factor, steps);
        float target = clampZoom(pending * multiplier);
        if ((limits || reading) && transitionTick && (pending - z) * steps < 0 && (cursor || (target - z) * steps <= 0))
            target = clampZoom(z * multiplier);
        // Stop once at the full-picture scale in either direction. A
        // subsequent detent crosses between resizing and image-only zoom.
        bool local = false;
        float fitFrom = 0;
        if (limits) {
            float ceiling = float(limits->maxScale);
            // Reciprocal steps can miss the boundary by one float ULP.
            // Do not spend a detent on a subpixel correction.
            bool fitted = std::abs(z - ceiling) <= 1.e-6f * ceiling || (!zoomMotion && atRoundedImageSize());
            local = limits->atMax && (fitted ? target > ceiling : z > ceiling);
            if (local) {
                if (target <= ceiling * (1.f + 1.e-6f))
                    target = ceiling;
            } else if (target >= ceiling && z < ceiling) {
                target = ceiling;
                fitFrom = z;
            }
        }
        if (steps < 0 && limits && !local) {
            // A manual resize can hit the physical minimum even when the
            // rounded aspect ratio puts the fitted scale just above it.
            auto r = limits->window;
            if (!zoomMotion && limits->minScale < limits->maxScale &&
                (r.right - r.left <= limits->minimum.x || r.bottom - r.top <= limits->minimum.y))
                return;
            // Clamp the target before retargeting the six frames. A small
            // image already shown at 1:1 must never grow on a zoom-out input.
            target = std::max(target, std::min(z, float(limits->minScale)));
        } else if (steps < 0 && reading) {
            target = std::max(target, std::min(z, minReadingScale()));
        } else if (steps < 0 && !limits && requireImageCoverage()) {
            // A fixed viewport cannot shrink with the image.
            target = std::max(target, std::min(z, fitScale()));
        }
        if (target == pending) {
            // Keep additional wheel input arriving during the last few
            // frames before the boundary. Finish the fitted view first.
            if (zoomMotion && limits && pending == float(limits->maxScale) &&
                (pending - z) * steps > 0) {
                zoomMotion->nextSteps += steps;
                zoomMotion->nextPointer = cursor;
            }
            return;
        }
        // Opposite detents in the same input batch can cancel before frame one.
        if (zoomMotion && std::abs(target - z) <= 1.e-6f * z)
            return stopZoomMotion();
        POINT origin{};
        ClientToScreen(win, &origin);
        auto anchor = Point2F(origin.x + W / 2, origin.y + bottom() / 2);
        POINT pointer{};
        if (limits && !cursor && GetCursorPos(&pointer))
            cursor = pointer;
        if (cursor && cursor->x >= origin.x && cursor->x - origin.x < W &&
            cursor->y >= origin.y && cursor->y - origin.y < bottom()) {
            anchor = Point2F(float(cursor->x), float(cursor->y));
        }
        auto pivot = zoomAnchor(anchor, origin, limits);
        if (!zoomMotion) {
            KillTimer(win, 6);
            hover = -1;
            endTransition();
            startTransitionClock();
            zoomMotion.emplace();
            zoomMotion->target = z;
        }
        zoomMotion->anchor = pivot;
        zoomMotion->local = local;
        zoomMotion->fitFrom = fitFrom;
        zoomMotion->nextSteps = 0;
        zoomMotion->retarget(z, target);
    }
    void stepZoom() {
        if (!zoomMotion)
            return;
        ++transitionTick;
        float scale = zoomMotion->scales[zoomMotion->frame++];
        zoom(scale, W / 2, bottom() / 2);
        // At size limits or for fractional detents, WM_SIZE may not run.
        // Submit that image-only frame before another input can supersede it.
        if (fullPaint && IsWindowVisible(win))
            UpdateWindow(win);
        if (zoomMotion && zoomMotion->frame == transitionFrames) {
            auto steps = zoomMotion->nextSteps;
            auto pointer = zoomMotion->nextPointer;
            stopZoomMotion(true);
            if (steps)
                zoomBy(steps, pointer);
        }
    }
    void layoutZoom(float nz, float centerX, float centerY, bool follow) {
        z = nz;
        dx = centerX - W / 2;
        dy = centerY - bottom() / 2;
        if (follow && !zoomMotion)
            boundImagePosition();
    }
    void zoom(float value, float x, float y) {
        if (!pic || !(z > 0) || !std::isfinite(value))
            return;
        float nz = clampZoom(value);
        if (zoomMotion) {
            POINT origin{};
            ClientToScreen(win, &origin);
            x = zoomMotion->anchor.screen.x - origin.x;
            y = zoomMotion->anchor.screen.y - origin.y;
        }
        float imageX = zoomMotion ? zoomMotion->anchor.imageX : (x - W / 2 - dx) / z;
        float imageY = zoomMotion ? zoomMotion->anchor.imageY : (y - bottom() / 2 - dy) / z;
        float centerX = x - imageX * nz;
        float centerY = y - imageY * nz;
        if (reading || (zoomMotion && zoomMotion->local)) {
            // The HWND and render target are already the right size. When
            // reversing at another pointer, stop panning at the image edges.
            fit = false;
            relativeZoom = !reading;
            endTransition();
            layoutZoom(nz, centerX, centerY, false);
            if (reading)
                rememberReadingPosition();
            else
                boundImagePosition();
            return redraw();
        }
        auto size = nz != z || zoomLayered ? zoomSize(nz) : std::nullopt;
        if (size) {
            // When an edge meets the work area, translate the picture
            // together with its window instead of exposing the background.
            centerX += size->shift.x;
            centerY += size->shift.y;
        }
        if (zoomMotion && requireImageCoverage()) {
            // Check the actual rounded client rectangle before publishing
            // either its HWND or its pixels. Moving the image to cover a gap
            // here would move the feature under the pointer as well.
            float width = W, height = H, cx = centerX, cy = centerY;
            if (size) {
                auto r = size->window;
                width += size->width - (r.right - r.left);
                height += size->height - (r.bottom - r.top);
                cx += r.left - size->position.x;
                cy += r.top - size->position.y;
            }
            if (!coversViewport(nz, width, height, cx - width / 2, cy - height / 2))
                return stopZoomMotion();
        }
        fit = false;
        relativeZoom = true;
        endTransition();
        if (size)
            return resizeForZoom(*size, nz, centerX, centerY);
        releaseZoomLayer();
        layoutZoom(nz, centerX, centerY, canFollowZoom());
        redraw();
    }
    static wstring captionPath(HDC dc, const Path &path, int width) {
        auto fits = [&](const wstring &s) {
            SIZE size{};
            return GetTextExtentPoint32W(dc, s.data(), int(s.size()), &size) && size.cx <= width;
        };
        if (fits(path.native()))
            return path.native();
        auto name = path.filename().wstring();
        auto parent = path.parent_path().filename().wstring();
        if (!parent.empty()) {
            auto tail = parent + L"\\" + name;
            auto root = path.root_path().wstring();
            for (auto &prefix : {root + L"…\\", wstring(L"…\\"), wstring()})
                if (fits(prefix + tail))
                    return prefix + tail;
        }
        if (fits(name)) {
            // Use any space left before the filename for the end of its parent.
            size_t low = 0, high = parent.size();
            wstring best = name;
            while (low < high) {
                size_t start = (low + high) / 2;
                auto offset = start + (IS_LOW_SURROGATE(parent[start]) ? 1 : 0);
                auto candidate = L"…" + parent.substr(offset) + L"\\" + name;
                if (fits(candidate)) {
                    best = std::move(candidate);
                    high = start;
                } else
                    low = start + 1;
            }
            return best;
        }
        // Keep the extension and avoid cutting a UTF-16 surrogate pair.
        wstring best = L"…";
        size_t low = 0, high = name.size();
        while (low < high) {
            size_t n = (low + high) / 2;
            size_t left = n / 2, right = name.size() - (n - left);
            if (left && IS_HIGH_SURROGATE(name[left - 1]))
                --left;
            if (right < name.size() && IS_LOW_SURROGATE(name[right]))
                ++right;
            auto candidate = name.substr(0, left) + L"…" + name.substr(right);
            if (fits(candidate)) {
                best = std::move(candidate);
                low = n + 1;
            } else
                high = n;
        }
        return best;
    }
    void title() {
        wstring suffix = L"MyPic";
        if (reading)
            suffix.insert(0, reading.mode == ReadingMode::Tall ? L"长图模式 · " : L"宽图模式 · ");
        if (slides.active)
            suffix.insert(0, slides.paused ? L"放映已暂停 · " : L"放映中 · ");
        auto pos = loading && pic ? displayedIndex : index;
        if (pos < files.size()) {
            const auto &file = files[pos];
            Path path = file.diskPath();
            if (file.archive)
                path += L"\\" + file.path.native();
            path.make_preferred();
            auto counter = std::to_wstring(pos + 1) + L" / " + std::to_wstring(files.size());
            suffix = L"   ·   " + counter + L"   —   " + suffix;
            NONCLIENTMETRICSW metrics{sizeof(metrics)};
            SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, GetDpiForWindow(win));
            auto font = CreateFontIndirectW(&metrics.lfCaptionFont);
            auto dc = GetDC(win);
            auto old = SelectObject(dc, font);
            int width = int(W - 176 * dpi); // icon, margins and three caption buttons
            SIZE size{};
            GetTextExtentPoint32W(dc, suffix.data(), int(suffix.size()), &size);
            SIZE tail{};
            auto tailPath = path.parent_path().filename() / path.filename();
            GetTextExtentPoint32W(dc, tailPath.c_str(), int(tailPath.native().size()), &tail);
            if (width - size.cx < tail.cx) {
                suffix = L"  ·  " + counter;
                GetTextExtentPoint32W(dc, suffix.data(), int(suffix.size()), &size);
            }
            if (width - size.cx < tail.cx) {
                suffix.clear();
                size.cx = 0;
            }
            suffix.insert(0, captionPath(dc, path, width - size.cx));
            SelectObject(dc, old);
            DeleteObject(font);
            ReleaseDC(win, dc);
        }
        if (captionText != suffix && SetWindowText(win, suffix.c_str()))
            captionText = std::move(suffix);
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
        if (a == SlideLoop) {
            slides.loop = !slides.loop;
            Slideshow::save(preferences, L"Loop", slides.loop);
        } else if (a >= SlideEffectFirst && a <= SlideEffectLast && slides.effect != SlideEffect(a - SlideEffectFirst)) {
            endTransition();
            slides.effect = SlideEffect(a - SlideEffectFirst);
            Slideshow::save(preferences, L"Effect", UINT(slides.effect));
        }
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
        stopZoomMotion();
        resizeView.reset();
        if (!preserveTransform) {
            relativeZoom = false;
            beforeFull.reset();
            beforeMaximize.reset();
        }
        zoomBaseWidth = 0;
        schedule({});
        infoLayout = {};
        g.bitmap.Reset();
        frame = 0;
        paused = false;
        playback.due = {};
        playback.waiting.reset();
        playback.decoding.reset();
        playback.cached.clear();
        if (preserveTransform)
            return;
        turns = 0;
        mx = my = 1;
        setReadingMode(readingMode());
    }
    void request(int direction = 0, bool wheel = false, bool multi = false) {
        stopZoomMotion();
        hidePlayback();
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
        playback.waiting.reset();
        playback.decoding.reset();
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
        // Neighbouring stills may need the full area without the playback strip.
        return {client.right, std::max(1L, client.bottom - LONG(H - infoTop()))};
    }
    void preloadNext() {
        KillTimer(win, 6);
        // A failed decode still has a position in the list and a valid neighbour.
        if (preload && !loading && files.size() > 1 && !IsIconic(win) && W && H) {
            // Keep the last view and prepare the next one in the browsing direction.
            int direction = slides.active ? 1 : browseDirection;
            loader.prefetch(files[wrapped(direction)], previewBounds(), rawMode, direction);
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
    bool currentArchive() const {
        auto pos = loading && pic ? displayedIndex : index;
        return pos < files.size() && files[pos].archive;
    }
    UINT scanDepth() const { return !includeSubfolders ? 0 : allDepths ? UINT_MAX : subfolderDepth; }
    void rescanFolder() {
        if (browsingArchive || browseRoot.empty())
            return;
        rescanning = true;
        scanner.start(win, browseRoot, ImageScanner::Kind::Folder, scanDepth(), includeArchives);
    }
    void open(Path path, size_t restoreMember = detachedFrame) {
        stopSlides(false);
        refreshMember.clear();
        refreshArchive.clear();
        if (restoreMember < files.size() && files[restoreMember].archive) {
            // Entry indices can change when a ZIP is rewritten. Preserve the
            // occurrence of a duplicate path in the stable directory order.
            refreshArchive = files[restoreMember].diskPath();
            refreshMember = files[restoreMember].path;
            refreshOccurrence = std::count_if(files.begin(), files.begin() + restoreMember,
                [&](const ImageFile &file) { return file.diskPath() == refreshArchive && file.path == refreshMember; });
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
        bool keepRoot = restoreMember != detachedFrame && scanDepth() && !browseRoot.empty();
        browsingArchive = !keepRoot && !folder && isArchive(path);
        rescanning = false;
        if (!keepRoot)
            browseRoot = browsingArchive ? Path{} : folder ? path : path.parent_path();
        files = List{};
        if (!folder && !browsingArchive && refreshMember.empty())
            files.emplace_back(path);
        index = 0;
        request();
        using Kind = ImageScanner::Kind;
        if (keepRoot)
            scanner.start(win, browseRoot, Kind::Folder, scanDepth(), includeArchives);
        else
            scanner.start(win, std::move(path), browsingArchive ? Kind::Archive : folder ? Kind::Folder : Kind::File,
                          scanDepth(), includeArchives);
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
    static LPCWSTR openFilter() {
        static const auto filter = [] {
            wstring s = L"图片和压缩包";
            s.push_back(0);
            auto append = [&](const auto &extensions) {
                for (auto ext : extensions) {
                    s += L"*";
                    s += ext;
                    s += L";";
                }
            };
            append(imageExtensions);
            append(archiveExtensions);
            s.back() = 0;
            s += L"所有文件";
            s.push_back(0);
            s += L"*.*";
            s.push_back(0);
            return s;
        }();
        return filter.c_str();
    }
    void choose() {
        wchar_t path[32768]{};
        OPENFILENAME dlg{sizeof(dlg)};
        dlg.hwndOwner = win;
        dlg.lpstrFile = path;
        dlg.nMaxFile = 32768;
        dlg.lpstrFilter = openFilter();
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
        if (!(desiredWidth > 0 && desiredHeight > 0))
            return;
        auto work = info.rcWork;
        auto minimum = minWindowSize();
        double scale = std::min({std::max({1., minimum.x / desiredWidth, minimum.y / desiredHeight}),
                                 (work.right - work.left) / desiredWidth,
                                 (work.bottom - work.top) / desiredHeight});
        LONG width = std::max(minimum.x, std::lround(desiredWidth * scale));
        LONG height = std::max(minimum.y, std::lround(desiredHeight * scale));
        width = std::min(width, work.right - work.left);
        height = std::min(height, work.bottom - work.top);
        // Round old and new half-sizes independently so odd/even transitions
        // are reversible, including on monitors with negative coordinates.
        LONG x = std::clamp(r.left + (r.right - r.left) / 2 - width / 2, work.left, work.right - width);
        LONG y = std::clamp(r.top + (r.bottom - r.top) / 2 - height / 2, work.top, work.bottom - height);
        UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
        if (borderless())
            flags |= SWP_NOSENDCHANGING;
        SetWindowPos(win, nullptr, x, y, width, height, flags);
    }
    void followPicture() {
        if (borderMode != BorderFollow || !pic || full || IsIconic(win) || IsZoomed(win))
            return;
        if (reading) {
            // Reopening a strip-shaped window from Fit must leave space to
            // scroll. Otherwise keep the existing reading viewport intact.
            if (reading.mode == ReadingMode::Tall && H > W * 2)
                resizeCentered(H * 2 / 3, H);
            else if (reading.mode == ReadingMode::Wide && W > H * 2)
                resizeCentered(W, W * 2 / 3);
            return;
        }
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
        auto minimum = minWindowSize();
        double minHeight = std::min(maxHeight, std::max(double(minimum.y), minimum.x / ratio));
        // With a fixed scale (including 1:1), the viewport can only grow
        // to the nearest edge of the image without exposing the background.
        if (!fit && !(relativeZoom && canFollowZoom())) {
            double available = std::min((iw() * z - 2 * std::abs(dx)) / ratio,
                                        double(ih() * z - 2 * std::abs(dy)));
            maxHeight = std::clamp(available, minHeight, maxHeight);
        }
        height = std::clamp(height, minHeight, maxHeight);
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
        stopZoomMotion();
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
                fit = !reading;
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
        stopZoomMotion();
        hover = -1;
        auto visible = GetWindowLongPtr(win, GWL_STYLE) & WS_VISIBLE;
        // Save the windowed scale before full changes the available image height.
        if (!full)
            fitExpanded(beforeFull);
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
            // Keep the restored rectangle when it already fits. A previously
            // recorded long side may belong to an earlier wheel gesture.
            if (pic && !alignedWindow())
                followPicture();
        }
        if (!full)
            restoreExpanded(beforeFull);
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
        if (a == EscRestoreBorder || a == EscCloseWindow)
            return closeOnBorderlessEsc == (a == EscCloseWindow);
        if (a == DepthLimited || a == DepthAll)
            return allDepths == (a == DepthAll);
        if (a == ToggleArchives)
            return includeArchives;
        if (a == ToggleSubfolders)
            return includeSubfolders;
        if (a >= SlideEffectFirst && a <= SlideEffectLast)
            return UINT(slides.effect) == UINT(a - SlideEffectFirst);
        return (a == RawPreview && rawMode == RawMode::Preview) ||
               (a == RawHighQuality && rawMode == RawMode::HighQuality) ||
               (a == TogglePreload && preload) || (a == SlideLoop && slides.loop);
    }
    void addRates(ActionsMenu &m, HMENU parent) const {
        for (int i = 0; i < int(std::size(Playback::rates)); ++i)
            m.add(parent, RateFirst + i, Playback::rates[i].label, L"",
                  i == Playback::normal ? L"原速" : L"", playback.rate == i);
    }
    void populateMenu(ActionsMenu &m) const {
        auto root = m.root;
        m.add(root, Open, L"打开图片…", L"\uEB9F", L"Ctrl+O");
        m.add(root, OpenFolder, L"打开文件夹…", L"\uE8E5", L"Ctrl+Shift+O");
        if (!files.empty()) {
            m.add(root, Refresh, L"重新加载", L"\uE72C", L"F5");

            m.separator();
            m.add(root, Prev, L"上一张", L"\uE76B", reading ? L"PgUp" : L"←");
            m.add(root, Next, L"下一张", L"\uE76C", reading ? L"PgDn" : L"→");
            addSlideshowMenu(m);
            if (animated()) {
                auto animation = m.branch(L"动图播放", L"\uE768", paused ? L"已暂停" : Playback::rates[playback.rate].label);
                m.add(animation, Pause, paused ? L"播放动图" : L"暂停动图", paused ? L"\uE768" : L"\uE769",
                      slides.active ? L"" : L"空格");
                m.add(animation, PreviousFrame, L"上一帧", L"\uE892", L",");
                m.add(animation, NextFrame, L"下一帧", L"\uE893", L".");
                addRates(m, m.branch(L"播放速度", L"\uEC4A", Playback::rates[playback.rate].label, animation));
            }

            m.separator();
            auto mode = readingMode();
            auto scale = m.branch(L"缩放方式", L"\uE71E",
                                  reading.mode == ReadingMode::Tall ? L"长图模式" :
                                  reading.mode == ReadingMode::Wide ? L"宽图模式" : L"");
            m.add(scale, Fit, L"适应窗口", L"\uE9A6", L"0");
            m.add(scale, Actual, L"原始尺寸", L"", L"1");
            m.add(scale, FitWidth, mode == ReadingMode::Tall ? L"长图模式（适应宽度）" : L"适应宽度",
                  L"", L"W", reading.mode == ReadingMode::Tall);
            m.add(scale, FitHeight, mode == ReadingMode::Wide ? L"宽图模式（适应高度）" : L"适应高度",
                  L"", L"H", reading.mode == ReadingMode::Wide);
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
            m.add(root, Copy, currentArchive() ? L"复制压缩包路径" : L"复制文件路径", L"\uE8C8", L"Ctrl+C");
            m.add(root, Locate, L"在资源管理器中显示", L"\uE838", L"Ctrl+E");
            m.add(root, Properties, currentArchive() ? L"压缩包属性" : L"文件属性", L"\uE946", L"Alt+Enter");
        }

        m.separator();
        m.add(root, OpenSettings, L"设置…", L"\uE713");
        m.add(root, About, L"关于和更新", L"\uE946", currentVersion);
    }
    bool pinned() const { return (GetWindowLongPtr(win, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; }
    bool trackingMenu = false;
    std::future<wstring> updateCheck;
    void menu(bool ratesOnly = false) {
        if (trackingMenu)
            return;
        stopZoomMotion();
        cancelAdvance();
        ActionsMenu m(colors, GetDpiForWindow(win));
        if (ratesOnly)
            addRates(m, m.root);
        else
            populateMenu(m);
        POINT p;
        GetCursorPos(&p);
        int anchorIndex = hover;
        bool fromToolbar = anchorIndex >= 0 && !files.empty() && buttons[anchorIndex].action == More;
        hover = -1;
        redraw();
        UINT flags = TPM_RETURNCMD | TPM_RIGHTBUTTON;
        if (ratesOnly || fromToolbar) {
            auto anchor = ratesOnly ? playbackBar().speed : button(anchorIndex);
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
    void queueFrame(UINT next) {
        if (playback.decoding == next || !pic->frames[next].pixels.empty())
            return;
        playback.decoding = next;
        detailLoader.requestFrame(win, pic->stream, next, playback.takeBuffer(*pic, frame));
    }
    void timer(bool restart = true) {
        KillTimer(win, 1);
        if (!W || !H || loading || !animated() || paused || IsIconic(win)) {
            playback.due = {};
            return;
        }
        if (playback.waiting)
            return;
        auto now = Playback::Clock::now();
        if (restart || playback.due == Playback::Clock::time_point{})
            playback.due = now + playback.duration(pic->frames[frame].delay);
        auto delay = std::chrono::ceil<std::chrono::milliseconds>(playback.due - now);
        SetTimer(win, 1, UINT(std::max(1LL, delay.count())), nullptr);
        if (pic->stream)
            queueFrame((frame + 1) % UINT(pic->frames.size()));
    }
    void showFrame(UINT next) {
        if (pic->stream && pic->frames[next].pixels.empty()) {
            playback.waiting = next;
            queueFrame(next);
            if (paused)
                redraw();
            return;
        }
        if (playback.waiting && paused)
            redraw();
        playback.waiting.reset();
        if (frame == next)
            return;
        frame = next;
        if (g.bitmap && FAILED(g.bitmap->CopyFromMemory(nullptr, pic->frames[frame].pixels.data(),
                                                       pic->width * 4)))
            g.bitmap.Reset();
        redraw();
    }
    void seekFrame(UINT next) {
        if (!paused) {
            paused = true;
            timer();
            redraw();
        }
        showFrame(next);
    }
    void playbackAction(Action cmd) {
        if (!animated() || loading || playback.seeking)
            return;
        endTransition();
        if (cmd == PreviousFrame || cmd == NextFrame) {
            UINT count = UINT(pic->frames.size());
            return seekFrame((playback.waiting.value_or(frame) + (cmd == PreviousFrame ? count - 1 : 1)) % count);
        }
        if (cmd == Pause) {
            paused = !paused;
            if (paused)
                playback.waiting.reset();
            timer();
        } else {
            int rate = cmd - RateFirst;
            auto now = Playback::Clock::now();
            if (!paused && playback.due > now)
                playback.due = now + (playback.due - now) * Playback::rates[playback.rate].percent /
                                     Playback::rates[rate].percent;
            playback.rate = rate;
            timer(false);
        }
        redraw();
    }
    void hidePlayback() {
        playback.revealed = false;
        if (PlaybackBar::contains(hover))
            hover = -1;
        if (std::exchange(playback.seeking, false) && GetCapture() == win)
            ReleaseCapture();
    }
    void playbackClick(int id, LONG x) {
        switch (id) {
        case PlaybackBar::Back:
            return action(PreviousFrame);
        case PlaybackBar::Toggle:
            return action(Pause);
        case PlaybackBar::Forward:
            return action(NextFrame);
        case PlaybackBar::Speed:
            return menu(true);
        case PlaybackBar::Seek:
            endTransition();
            SetCapture(win);
            playback.seeking = GetCapture() == win;
            seekFrame(playbackBar().frameAt(x / dpi, UINT(pic->frames.size())));
            redraw();
            break;
        }
    }
    bool deleting = false;
    bool (*confirmDelete)(HWND, const Path &) = nullptr;
    void (*reportDeleteFailure)(HWND) = nullptr;
    void deleteCurrent() {
        if (!pic || loading || deleting || files.empty() || files[index].archive)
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
        bool unchanged = stamp && pic && pic->stamp == stamp && !loading &&
                         index < files.size() && !files[index].archive && same(files[index].path, path) && fileStamp(path) == stamp;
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
        closeOnBorderlessEsc = get(L"CloseOnBorderlessEsc", 0) == 1;
        includeArchives = get(L"IncludeArchives", 0) == 1;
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
            Slideshow::save(preferences, L"IntervalMs", ms);
    }
    void action(Action a) {
        if (!files.empty() && (a == Plus || a == Minus))
            return zoomBy(a == Plus ? 1.f : -1.f);
        stopZoomMotion();
        if (a == Pause || (a >= PreviousFrame && a <= RateLast))
            return playbackAction(a);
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
            relativeZoom = false;
            zoomBaseWidth = 0;
            return saveView(L"WindowFollowsZoom", windowFollowsZoom);
        }
        if (a == EscRestoreBorder || a == EscCloseWindow) {
            if (!selected(a)) {
                closeOnBorderlessEsc = a == EscCloseWindow;
                saveView(L"CloseOnBorderlessEsc", closeOnBorderlessEsc);
            }
            return;
        }
        if (a == ToggleArchives) {
            includeArchives = !includeArchives;
            saveView(L"IncludeArchives", includeArchives);
            if (includeSubfolders)
                rescanFolder();
            return;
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
        case Fit: {
            bool wasReading = bool(reading);
            setReadingMode(ReadingMode::Normal);
            if (wasReading) {
                followPicture();
                title();
            }
            break;
        }
        case FitWidth:
        case FitHeight:
        case Actual: {
            if (W <= 0 || bottom() <= 0)
                return;
            auto mode = readingMode();
            if ((a == FitWidth && mode == ReadingMode::Tall) || (a == FitHeight && mode == ReadingMode::Wide)) {
                setReadingMode(mode);
                followPicture();
                title();
                break;
            }
            float next = a == Actual ? 1 : a == FitWidth ? W / iw() : bottom() / ih();
            if (requireImageCoverage()) {
                // The original-size command may resize the window, but it
                // cannot make it smaller than the native minimum.
                bool resize = a == Actual && canFollowZoom();
                auto minimum = minWindowSize();
                if (!coversViewport(next, resize ? float(minimum.x) : W, resize ? float(minimum.y) : H, 0, 0))
                    return;
            }
            if (reading) {
                reading = {};
                title();
            }
            zoomBaseWidth = 0;
            if (a == Actual && windowFollowsZoom) {
                dx = dy = 0;
                zoom(1, W / 2, bottom() / 2);
                // A 1:1 image may be larger than its window. Subsequent
                // gestures start from that actual viewport.
                zoomBaseWidth = 0;
                relativeZoom = false;
                return;
            }
            relativeZoom = false;
            fit = false;
            dx = dy = 0;
            z = next;
            break;
        }
        case Left:
        case Right:
            turns = (turns + (a == Right ? 1 : 3)) % 4;
            std::swap(mx, my);
            if (reading) {
                setReadingMode(readingMode());
                title();
            }
            followPicture();
            break;
        case Mirror:
            mx = -mx;
            break;
        case Vertical:
            my = -my;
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
    bool toolbarEnabled(Action cmd) const {
        if (cmd == Full || cmd == PinWindow || cmd == More)
            return true;
        return pic && (cmd != Recycle || !currentArchive());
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
        if (showPlayback() && !loading) {
            int id = playbackBar().hit(x / dpi, y / dpi);
            if (id != -1)
                return id;
        }
        if (pic && hasInfo() && (!loading || reloadingRaw) && !infoLayout.badge.empty() &&
            infoLayout.available == W / dpi && infoLayout.mode == infoMode) {
            auto r = infoLayout.badgeRect(infoTop() / dpi);
            if (x >= r.left * dpi && x < r.right * dpi && y >= r.top * dpi && y < r.bottom * dpi)
                return rawBadgeHit;
        }
        if (!imageOnly() && y >= H - 49 * dpi && y < H - 13 * dpi)
            for (int i = 0; i < buttonCount; i++) {
                auto r = button(i);
                if (x >= r.left * dpi && x < r.right * dpi && y >= r.top * dpi && y < r.bottom * dpi)
                    return toolbarEnabled(buttons[i].action) ? i : -1;
            }
        return -1;
    }
    void toolbar(Graphics &output, float w, float b, const Matrix3x2F &base) {
        float h = H / dpi;
        output.rect(RectF(0, b, w, h), colors.canvas);
        if (pic && hasInfo())
            info(output, w, infoTop() / dpi);
        const bool topmost = pinned();
        for (auto group : {std::pair{0, 3}, std::pair{4, 5}, std::pair{6, buttonCount - 2},
                           std::pair{buttonCount - 1, buttonCount - 1}}) {
            auto l = button(group.first), r = button(group.second);
            output.rect(RectF(l.left - 3, l.top - 3, r.right + 3, l.bottom + 3), colors.panel, 14);
        }
        for (int i = 0; i < buttonCount; i++) {
            auto r = button(i);
            Action cmd = buttons[i].action;
            bool selected = cmd == PinWindow ? topmost
                                             : pic && ((cmd == Fit && fit) || (cmd == Actual && !fit && z == 1));
            bool muted = !toolbarEnabled(cmd);
            if (selected || hover == i)
                output.rect(RectF(r.left + 1, r.top, r.right - 1, r.bottom),
                       selected ? colors.accent : colors.hover, 11);
            UINT color = selected         ? colors.onAccent
                         : muted          ? colors.muted
                         : cmd == Recycle ? (colors.dark ? 0xff9099 : 0xb52539)
                         : cmd == Actual  ? colors.accent
                                          : colors.text;
            if (cmd == Actual) {
                wstring s = pic ? std::to_wstring(int(std::round(z * 100))) + L"%" : L"1:1";
                output.label(s, r, color, output.body.Get());
                continue;
            }
            auto center = Matrix3x2F::Translation((r.left + r.right) / 2, (r.top + r.bottom) / 2) * base;
            output.dc->SetTransform(center);
            output.brush->SetColor(ColorF(color));
            auto line = [&](float x, float y, float a, float c) {
                output.dc->DrawLine(Point2F(x, y), Point2F(a, c), output.brush.Get(), 1.65f);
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
                    output.dc->FillRectangle(RectF(-3, -2, 3, 2), output.brush.Get());
            } else if (cmd == ToggleBorderless) {
                output.dc->DrawRoundedRectangle(RoundedRect(RectF(-8, -6, 8, 6), 1.5f, 1.5f), output.brush.Get(), 1.5f);
                output.dc->FillEllipse(Ellipse(Point2F(-4, -2.5f), 1.3f, 1.3f), output.brush.Get());
                line(-7.5f, 4, -3.5f, .5f);
                line(-3.5f, .5f, -1, 2.5f);
                line(-1, 2.5f, 3.5f, -2);
                line(3.5f, -2, 7.5f, 2);
            } else if (cmd == More) {
                for (float a : {-6.f, 0.f, 6.f})
                    output.dc->FillEllipse(Ellipse(Point2F(a, 0), 1.5f, 1.5f), output.brush.Get());
            } else {
                if (cmd == Left)
                    output.dc->SetTransform(Matrix3x2F::Scale(-1, 1) * center);
                output.label(buttons[i].icon, RectF(-15, -16, 15, 16), color, output.icons.Get());
            }
            output.dc->SetTransform(base);
        }
        if (hover == rawBadgeHit && hasInfo() && !infoLayout.badge.empty()) {
            auto r = infoLayout.badgeRect(infoTop() / dpi);
            float x = std::clamp((r.left + r.right) / 2, 92.f, std::max(92.f, w - 92));
            auto tip = RectF(x - 88, b - 43, x + 88, b - 9);
            output.rect(tip, colors.hover, 9);
            output.label(rawMode == RawMode::Preview ? L"所有 RAW 切换为高清" : L"所有 RAW 切换为预览",
                    tip, colors.text, output.body.Get());
        } else if (hover >= 0) {
            auto r = button(hover);
            float x = std::clamp((r.left + r.right) / 2, 84.f, std::max(84.f, w - 84));
            auto tip = RectF(x - 79, b - 43, x + 79, b - 9);
            output.rect(tip, colors.hover, 9);
            auto &btn = buttons[hover];
            output.label(btn.action == PinWindow && topmost ? L"取消置顶" : btn.name, tip, colors.text, output.body.Get());
        }
    }
    Graphics::ImageView displayedView() const {
        if (!pic || !g.bitmap || W <= 0 || bottom() <= 0)
            return {};
        // A crop for the previous viewport can leave blank strips on zoom-out.
        // Fall back to the full preview until the new detail region is ready.
        bool sharp = tile && tile->area == wanted && g.detail && (!zoomMotion || visible() == wanted);
        auto area = sharp ? tile->area : Region{0, 0, pic->sourceWidth(), pic->sourceHeight()};
        auto dest = RectF(float(area.x), float(area.y), float(area.x + area.w), float(area.y + area.h));
        float scale = sharp ? (pic->scalable() ? z / tile->previewScale() : z * area.step) : z / pic->previewScale();
        float cell = (sharp ? tile : pic)->hasTransparency && z > 0 ? std::round(10.f * dpi) / z : 0;
        return {sharp ? g.detail : g.bitmap, view(), dest, scale, cell, W, bottom(),
                snapToWindow()};
    }
    bool preferGpu() const { return W * H > (g.gpuRequested ? 2300000 : 2600000); }
    void paint(const RECT *dirty = nullptr, HDC hdc = nullptr) {
        if (!W || !H)
            return;
        // Keep one device across mixed directories. Switching it for every
        // animated file can leave large driver allocations resident.
        bool partial = dirty && !pendingZoom && !zoomMotion && !fullPaint && g.compact && pic && g.bitmap &&
                       !g.outgoing.image && !IsRectEmpty(dirty) &&
                       g.width == UINT(W) && g.height == UINT(H);
        fullPaint = false;
        // Avoid destroying and recreating both devices on every resize tick
        // near the switching threshold.
        bool useGpu = (zoomMotion || deferRendererSwitch) && g.dc ? g.gpuRequested : preferGpu();
        bool clip = hdc && (W > GetSystemMetrics(SM_CXVIRTUALSCREEN) || H > GetSystemMetrics(SM_CYVIRTUALSCREEN));
        if (g.dc && (clip != bool(g.clipped) || (useGpu != g.gpuRequested && !g.outgoing.image && !clip))) {
            schedule({});
            g = Graphics{};
        }
        D2D1_POINT_2F offset{};
        try {
            if (!g.dc)
                g.init(win, UINT(W), UINT(H), useGpu, clip);
            if (clip) {
                auto area = visibleClient();
                if (IsRectEmpty(&area))
                    return;
                check(g.clipped->BindDC(hdc, &area));
                g.width = area.right - area.left;
                g.height = area.bottom - area.top;
                offset = Point2F(-float(area.left), -float(area.top));
            } else
                g.resize(UINT(W), UINT(H));
        } catch (HRESULT) {
            if (!useGpu || clip)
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
        bool settling = !zoomMotion || zoomMotion->frame == transitionFrames;
        if (!loading && settling)
            schedule(visible());
        // A decode from the previous viewport can complete mid-animation.
        // Upload it only if the final viewport still needs it.
        if (settling && tile && !g.detail) {
            // Shared tiles need the original pixels; uploaded tiles do not.
            if (!g.upload(tile, 0, g.detail))
                tile->frames.clear();
        }
        dc->BeginDraw();
        drawScene(g, partial ? dirty : nullptr, tooLarge, offset);
        check(dc->EndDraw());
        if (g.swap)
            check(g.swap->Present(zoomMotion ? 0 : 1, 0));
    }
    void drawScene(Graphics &output, const RECT *dirty, bool tooLarge, D2D1_POINT_2F offset = {}) {
        auto dc = output.dc.Get();
        if (dirty) {
            dc->SetTransform(Matrix3x2F::Identity());
            dc->PushAxisAlignedClip(RectF(float(dirty->left), float(dirty->top),
                                          float(dirty->right), float(dirty->bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
        }
        UINT background = imageOnly() ? 0x000000 : colors.canvas;
        dc->Clear(ColorF(background));
        float w = W / dpi, b = bottom() / dpi;
        auto translation = Matrix3x2F::Translation(offset.x, offset.y);
        auto base = Matrix3x2F::Scale(dpi, dpi) * translation;
        auto current = displayedView();
        if (current.image) {
            if (g.outgoing.image) {
                float t = float(transitionTick) / transitionFrames;
                output.drawTransition(current, slides.effect, t, background, offset);
            } else {
                // A fractional anchor must not blend the outer bitmap rectangle
                // with the background. Interior bitmap filtering stays enabled.
                bool snap = snapToWindow();
                auto previous = dc->GetAntialiasMode();
                if (snap)
                    dc->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
                output.drawView(current, offset.x, offset.y);
                if (snap)
                    dc->SetAntialiasMode(previous);
            }
        } else {
            dc->SetTransform(base);
            if (tooLarge || !message.empty())
                output.label(tooLarge ? L"图片尺寸超过显卡纹理上限" : message, RectF(0, 0, w, b), colors.secondary,
                             output.body.Get());
        }
        dc->SetTransform(base);
        if (!imageOnly() && (!dirty || dirty->bottom >= controlsRect().top))
            toolbar(output, w, b, base);
        if (showPlayback())
            playbackBar().draw(output, colors, playback, paused ? playback.waiting.value_or(frame) : frame,
                               UINT(pic->frames.size()), paused, hover);
        if (!borderless() && pic && loading && !message.empty()) {
            auto tip = RectF(w / 2 - 62, 18, w / 2 + 62, 54);
            output.rect(tip, colors.panel, 18);
            output.label(message, tip, colors.text, output.body.Get());
        } else if ((!borderless() || slideNotice) && boundaryUntil > GetTickCount64()) {
            float half = detailNotice.empty() ? 62.f : 155.f;
            if (slideNotice)
                half = std::min({half, 20.f + 6.5f * float(detailNotice.size()), std::max(1.f, w / 2 - 5)});
            float top = std::clamp((b - 36) / 2, 0.f, 18.f);
            auto tip = RectF(w / 2 - half, top, w / 2 + half, top + 36);
            output.rect(tip, colors.panel, 18);
            output.label(detailNotice.empty() ? (index == 0 ? L"已到第一张" : L"已到最后一张") : detailNotice,
                         tip, colors.text, output.body.Get());
        }
        drawCaption([&](RECT r, LPCWSTR symbol, float iconSize, UINT bg, UINT fg) {
            dc->SetTransform(translation);
            output.rect(RectF(float(r.left), 0, float(r.right), float(r.bottom)), bg);
            float scale = iconSize / 17.f;
            dc->SetTransform(Matrix3x2F::Scale(scale, scale) *
                             Matrix3x2F::Translation((r.left + r.right) * .5f, r.bottom * .5f) * translation);
            output.label(symbol, RectF(-11, -11, 11, 11), fg, output.icons.Get());
            dc->SetTransform(base);
        });
        if (dirty)
            dc->PopAxisAlignedClip();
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
                    if (browsingArchive && lp == HRESULT_FROM_WIN32(ERROR_FILE_TOO_LARGE))
                        message = L"解压后的 TAR 超过 512 MiB，请先解压外层，再打开 .tar 文件";
                    else if (browsingArchive)
                        message = lp ? L"无法读取压缩包，请检查文件、加密状态或 7z.dll" : L"压缩包中没有支持的图片";
                    else
                        message = lp ? L"无法读取此文件夹" : L"此文件夹中没有支持的图片";
                    redraw();
                } else {
                    files = std::move(found);
                    index = 0;
                    if (!refreshMember.empty()) {
                        for (size_t i = 0; i < files.size(); ++i) {
                            if (files[i].diskPath() == refreshArchive && files[i].path == refreshMember) {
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
                                           [&](const auto &file) {
                                               const auto &prev = files[old];
                                               return sameFile(file, prev) ||
                                                   (prev.archive && file.archive && file.entry == prev.entry &&
                                                    file.path == prev.path && file.diskPath() == prev.diskPath());
                                           });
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
                if (displayedIndex < files.size() && files[displayedIndex].archive != files[index].archive)
                    trimArchiveData(files[displayedIndex], false);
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
                // A fully decoded raster or animation needs no second copy of
                // the extracted member. Keep only sources needed for detail.
                bool needSource = pic && (pic->animationPreview || pic->scalable() ||
                                          pic->width != pic->sourceWidth() || pic->height != pic->sourceHeight());
                trimArchiveData(files[index], needSource && !IsIconic(win));
                KillTimer(win, 3);
                message = pic                   ? L""
                          : hr == E_OUTOFMEMORY ? L"图片或动画超出解码内存限制"
                          : hr == HRESULT_FROM_WIN32(ERROR_FILE_INVALID) ? L"加载时文件已更改，请按 F5 重新加载"
                          : files[index].archive && hr == E_ACCESSDENIED ? L"暂不支持加密图片"
                          : same(files[index].path.extension(), L".psd") ? L"无法预览 PSD，请开启「最大兼容性」后重新保存"
                          : same(files[index].path.extension(), L".ai") ? L"无法预览 AI，请勾选「创建 PDF 兼容文件」后重新保存"
                          : same(files[index].path.extension(), L".svg") ? L"无法打开 SVG，请检查文件内容和画布尺寸"
                          : cameraRaw(files[index].path) ? L"无法读取 RAW，请检查文件或安装 RAW 图像扩展"
                                                : L"无法打开图片，请检查文件或系统解码器";
                followPicture();
                adapt();
                if (previous.image && pic && g.dc && !IsIconic(win) && !zoomMotion) {
                    g.outgoing = std::move(previous);
                    startTransitionClock();
                }
                timer();
                armSlides();
                preloadNext();
                redraw();
            }
            return 0;
        }
        case frameReady: {
            Bytes pixels;
            UINT indexReady = UINT(lp);
            if (!pic || !pic->stream || loading || playback.decoding != indexReady ||
                !detailLoader.takeFrame(UINT(wp), pixels))
                return 0;
            playback.decoding.reset();
            if (pixels.empty()) {
                playback.waiting.reset();
                paused = true;
                timer();
                detailNotice = L"无法解码此帧，已暂停播放";
                boundaryUntil = GetTickCount64() + 2500;
                SetTimer(win, 4, 2500, nullptr);
                redraw();
                return 0;
            }
            pic->frames[indexReady].pixels = std::move(pixels);
            playback.cached.push_back(indexReady);
            if (playback.waiting == indexReady) {
                showFrame(indexReady);
                timer(false);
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
                    trimArchiveData(files[index], false);
                    g.bitmap.Reset();
                    schedule({});
                    timer();
                }
                redraw();
            } else if (result && result->area == wanted) {
                if (fit && pic && result->area == fittedView()) {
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
            if (wp == 6) {
                if (!zoomMotion)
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
                if (zoomMotion)
                    return 0;
                KillTimer(win, 2);
                if (!loading && pic && wanted.w)
                    detailLoader.request(win, files[index], rawMode, wanted, {}, false, pic);
                return 0;
            }
            if (wp == 1 && !loading && animated() && !paused && W && H && !IsIconic(win)) {
                showFrame(playback.advance(*pic, frame, Playback::Clock::now()));
                timer(false);
            }
            return 0;
        case WM_ENTERSIZEMOVE:
            stopZoomMotion();
            resizeView.reset();
            break;
        case WM_EXITSIZEMOVE:
            resizeView.reset();
            break;
        case WM_MOVE:
        case WM_DISPLAYCHANGE:
            // Moving an oversized client can uncover pixels that were
            // outside the previous render target.
            if (g.clipped && !pendingZoom && !IsIconic(win))
                redraw();
            break;
        case WM_SIZING:
            // Capture only an actual edge drag, not a move or programmatic resize.
            if (!resizeView && pic && !fit && relativeZoom && canFollowZoom()) {
                float fitted = fitScale();
                // A fitted wheel frame can have a fractional offset because
                // its HWND has integer edges. Don't magnify that as a pan.
                resizeView = borderMode == BorderFollow && atRoundedImageSize()
                                 ? ResizeView{fitted, fitted, 0, 0}
                                 : ResizeView{fitted, z, dx, dy};
            }
            // Fixed mode keeps the user's final rectangle across image changes.
            // Only follow mode constrains the drag to the image aspect ratio.
            if (borderMode == BorderFollow && !full) {
                auto &area = *reinterpret_cast<RECT *>(lp);
                if (pic && !reading)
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
        case WM_WINDOWPOSCHANGING: {
            auto &pos = *reinterpret_cast<WINDOWPOS *>(lp);
            if ((pos.flags & SWP_NOSIZE) || !borderless() || full || IsZoomed(win) || IsIconic(win))
                break;
            // Even a move can resubmit the current size. DefWindowProc
            // enforces room for the native caption buttons after WM_SIZING,
            // despite our smaller WM_GETMINMAXINFO minimum. Keep all other
            // placement adjustments, but don't widen a captionless window.
            SIZE requested{pos.cx, pos.cy};
            auto result = DefWindowProc(win, msg, wp, lp);
            auto minimum = minWindowSize();
            pos.cx = std::min<LONG>(pos.cx, std::max(requested.cx, minimum.x));
            pos.cy = std::min<LONG>(pos.cy, std::max(requested.cy, minimum.y));
            return result;
        }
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
            hidePlayback();
            if (!full && wp == SIZE_MAXIMIZED && !maximizedView) {
                fitExpanded(beforeMaximize);
                maximizedView = true;
            }
            if (!pendingZoom) {
                stopZoomMotion();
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
            if (!zoomMotion && wp != SIZE_MINIMIZED && !files.empty())
                title();
            if (!zoomMotion)
                KillTimer(win, 6);
            endTransition();
            if (wp == SIZE_MINIMIZED) {
                cancelAdvance();
                disarmSlides();
                welcomeMark.clear();
                schedule({});
                loader.trim();
                if (!files.empty())
                    trimArchiveData(files[index], false);
                g = Graphics{};
                KillTimer(win, 1);
                return 0;
            }
            if (!g.dc)
                timer();
            if (slides.active && !slides.due)
                armSlides();
            if (!zoomMotion && preload && !loading && files.size() > 1)
                SetTimer(win, 6, 180, nullptr);
            if (pendingZoom) {
                if (!zoomLayered) {
                    deferZoomRendererSwitch();
                    drawZoomFrame();
                }
                return 0;
            }
            if (!full && wp == SIZE_RESTORED && maximizedView) {
                maximizedView = false;
                restoreExpanded(beforeMaximize);
            }
            if (resizeView && pic && !fit && relativeZoom && canFollowZoom()) {
                // Always use the drag's original transform to avoid rounding drift.
                scaleView(*resizeView);
                if (borderMode == BorderFollow)
                    boundImagePosition();
            } else
                adapt();
            redraw();
            return 0;
        case WM_ERASEBKGND:
            // Both the welcome screen and Direct2D cover the entire dirty area.
            return TRUE;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(win, &ps);
            // A layered frame already contains the entire client. A normal
            // HWND paint here could publish a second, differently sized image.
            if (zoomLayered) {
                EndPaint(win, &ps);
                return 0;
            }
            try {
                if (files.empty() || (!pic && loading && !g.dc))
                    welcome(ps.hdc);
                else
                    paint(&ps.rcPaint, ps.hdc);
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
        case WM_MOUSEHWHEEL:
            if (!reading)
                break;
            panReading(-GET_WHEEL_DELTA_WPARAM(wp) * W / (6 * WHEEL_DELTA), 0);
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (reading && (GET_KEYSTATE_WPARAM(wp) & (MK_SHIFT | MK_CONTROL)) == MK_SHIFT) {
                float distance = float(delta) / (6 * WHEEL_DELTA);
                if (reading.mode == ReadingMode::Tall)
                    panReading(0, distance * bottom());
                else
                    panReading(distance * W, 0);
                return 0;
            }
            if (bool(GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) == zoomWithCtrl) {
                wheelRemainder = 0;
                if (!wheelStep || !delta)
                    return 0;
                zoomBy(float(delta) / WHEEL_DELTA, p);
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
        case WM_LBUTTONDBLCLK: {
            int id = hit(float(p.x), float(p.y));
            if (captionHit(p) >= 0 || id == rawBadgeHit)
                return 0;
            if (p.y < bottom() && !PlaybackBar::contains(id)) {
                if (pic)
                    fullscreen();
                return 0;
            }
            [[fallthrough]];
        }
        case WM_LBUTTONDOWN: {
            int i = hit(float(p.x), float(p.y));
            if (i < 0 || files.empty() || (buttons[i].action != Plus && buttons[i].action != Minus))
                stopZoomMotion();
            if (int button = captionHit(p); button >= 0) {
                updateCaption(p);
                captionPressed = button;
                SetCapture(win);
                return 0;
            }
            if (PlaybackBar::contains(i))
                playbackClick(i, p.x);
            else if (i == rawBadgeHit)
                action(rawMode == RawMode::Preview ? RawHighQuality : RawPreview);
            else if (i >= 0)
                action(files.empty() ? (i == 1 ? OpenFolder : Open) : buttons[i].action);
            else if (borderless() && !full && (!reading || (wp & MK_SHIFT))) {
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
            if (playback.seeking) {
                seekFrame(playbackBar().frameAt(p.x / dpi, UINT(pic->frames.size())));
                ReleaseCapture();
                playback.revealed = imageOnly() && p.x >= 0 && p.x < W && p.y >= H - 62 * dpi && p.y < H;
                return 0;
            }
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
            if (std::exchange(playback.seeking, false)) {
                playback.revealed = false;
                hover = -1;
                redraw();
            }
            captionPressed = -1;
            drag = false;
            return 0;
        case WM_SETCURSOR: {
            // Choose the hand before DefWindowProc restores the class arrow.
            POINT cursor{};
            if (LOWORD(lp) == HTCLIENT && GetCursorPos(&cursor) && ScreenToClient(win, &cursor)) {
                int id = hit(float(cursor.x), float(cursor.y));
                if (id != -1 && id != PlaybackBar::Panel) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (playback.seeking) {
                seekFrame(playbackBar().frameAt(p.x / dpi, UINT(pic->frames.size())));
                return 0;
            }
            if (zoomMotion && !drag && captionPressed < 0)
                return 0;
            if (imageOnly()) {
                bool reveal = animated() && !loading && !drag && captionPressed < 0 && p.y >= H - 62 * dpi;
                if (playback.revealed != reveal) {
                    playback.revealed = reveal;
                    redraw();
                    if (reveal) {
                        TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, win, 0};
                        TrackMouseEvent(&e);
                    }
                }
                bool wasOverButton = captionHot >= 0;
                updateCaption(p);
                if (!wasOverButton && captionHot >= 0) {
                    TRACKMOUSEEVENT e{sizeof(e), TME_LEAVE, win, 0};
                    TrackMouseEvent(&e);
                }
            }
            if (drag) {
                if (p.x == last.x && p.y == last.y)
                    return 0;
                auto delta = Point2F(float(p.x - last.x), float(p.y - last.y));
                last = p;
                if (reading) {
                    panReading(delta.x, delta.y);
                    return 0;
                }
                dx += delta.x;
                dy += delta.y;
                fit = false;
                redraw();
                return 0;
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
            if (std::exchange(playback.revealed, false))
                redraw();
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
            if (reading && wp >= VK_LEFT && wp <= VK_DOWN) {
                float stepX = std::round(W / 6), stepY = std::round(bottom() / 6);
                panReading(wp == VK_LEFT ? stepX : wp == VK_RIGHT ? -stepX : 0,
                           wp == VK_UP ? stepY : wp == VK_DOWN ? -stepY : 0);
                return 0;
            }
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
                else if (borderless() && !closeOnBorderlessEsc)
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
            case VK_OEM_COMMA:
            case VK_OEM_PERIOD:
                if (animated())
                    action(wp == VK_OEM_COMMA ? PreviousFrame : NextFrame);
                break;
            case VK_OEM_4: // [
            case VK_OEM_6: // ]
            case VK_OEM_5: // backslash
                if (animated()) {
                    int rate = wp == VK_OEM_5 ? Playback::normal : playback.rate + (wp == VK_OEM_4 ? -1 : 1);
                    action(Action(RateFirst + std::clamp(rate, 0, int(std::size(Playback::rates)) - 1)));
                }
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
    for (;;) {
        if (app.transitionActive()) {
            app.waitTransitionFrame();
            if (!PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
                continue;
            if (msg.message == WM_QUIT)
                break;
        } else if (GetMessage(&msg, nullptr, 0, 0) <= 0)
            break;
        if (app.settings && app.settings->translate(msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
