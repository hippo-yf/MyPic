// Copyright (C) 2026 Hippo-yf
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "graphics.h"
#include "themes.h"
#include <chrono>

struct Playback {
    struct Rate {
        int percent;
        LPCWSTR label;
    };
    static constexpr Rate rates[] = {{25, L"0.25×"}, {50, L"0.5×"}, {75, L"0.75×"}, {100, L"1×"},
                                     {125, L"1.25×"}, {150, L"1.5×"}, {200, L"2×"}, {300, L"3×"}, {400, L"4×"}};
    static constexpr int normal = 3;
    int rate = normal;
    bool seeking = false, revealed = false;
    // The displayed frame stays valid during an asynchronous seek. Only the
    // newest request can move playback, even if input outruns decoding.
    std::optional<UINT> decoding, waiting;
    std::vector<UINT> cached;
    Bytes takeBuffer(Image &image, UINT displayed) {
        // Frame zero is pinned for looping. Reserve at least the current
        // frame and one lookahead, keeping recent frames for reverse steps.
        size_t limit = std::clamp<size_t>(previewBudget / image.frames[0].pixels.size(), 2, 8);
        if (cached.size() < limit)
            return {};
        auto old = cached.begin() + (cached.front() == displayed);
        auto pixels = std::move(image.frames[*old].pixels);
        cached.erase(old);
        return pixels;
    }

    using Clock = std::chrono::steady_clock;
    Clock::time_point due{};
    auto duration(UINT delayMs) const {
        return std::chrono::microseconds(100000LL * std::max(1u, delayMs) / rates[rate].percent);
    }
    // Keep the original frame deadlines across late WM_TIMER messages. Upload
    // only the visible frame when several short delays fit in a timer tick.
    UINT advance(const Image &image, UINT current, Clock::time_point now) {
        using namespace std::chrono;
        if (now - due > milliseconds(250))
            due = now;
        while (due <= now) {
            current = (current + 1) % UINT(image.frames.size());
            due += duration(image.frames[current].delay);
        }
        return current;
    }
};

struct PlaybackBar {
    // Nonnegative hit IDs belong to the main toolbar. -1 and -2 are used
    // for the canvas and the RAW mode badge.
    enum Hit { Back = -3, Toggle = -4, Forward = -5, Seek = -6, Speed = -7, Panel = -8 };
    static bool contains(int id) { return id >= Panel && id <= Back; }
    static constexpr float height = 42;
    D2D1_RECT_F panel{}, back{}, toggle{}, forward{}, seek{}, counter{}, speed{};

    PlaybackBar(float width, float bottom, bool overlay) {
        float w = std::min(width - 20, 496.f);
        float y = overlay ? bottom - 30 : bottom + height / 2;
        if (w < 36 || y < 18)
            return;
        float l = (width - w) / 2, r = l + w;
        panel = RectF(l, y - 18, r, y + 18);
        auto slot = [y](float x, float n) { return RectF(x, y - 15, x + n, y + 15); };
        if (w < 106) {
            toggle = slot(width / 2 - 15, 30);
            return;
        }
        l += w < 156 ? (w - 94) / 2 : 5;
        back = slot(l, 30);
        toggle = slot(l + 32, 30);
        forward = slot(l + 64, 30);
        r -= 5;
        if (w >= 232) {
            speed = slot(r - 54, 54);
            r -= 58;
        }
        if (w >= 336) {
            counter = slot(r - 94, 94);
            r -= 94;
        }
        if (r - l >= 146)
            seek = slot(l + 96, r - l - 96);
    }
    int hit(float x, float y) const {
        auto inside = [&](D2D1_RECT_F r) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; };
        if (!inside(panel))
            return -1;
        if (inside(back))
            return Back;
        if (inside(toggle))
            return Toggle;
        if (inside(forward))
            return Forward;
        if (inside(seek))
            return Seek;
        if (inside(speed))
            return Speed;
        return Panel;
    }
    float start() const { return seek.left + 9; }
    float end() const { return seek.right - 9; }
    UINT frameAt(float x, UINT count) const {
        return UINT(std::lround(std::clamp((x - start()) / (end() - start()), 0.f, 1.f) * (count - 1)));
    }
    void draw(Graphics &out, const Palette &colors, const Playback &playback, UINT frame, UINT count,
              bool paused, int hover) const {
        if (!panel.right)
            return;
        out.rect(panel, colors.panel, 16);
        auto icon = [&](D2D1_RECT_F r, int id, LPCWSTR symbol) {
            if (!r.right)
                return;
            bool primary = id == Toggle;
            if (primary || hover == id)
                out.rect(r, primary ? (hover == id ? colors.highlight : colors.accent) : colors.hover, 15);
            out.label(symbol, r, primary ? colors.onAccent : colors.text, out.icons.Get());
        };
        icon(back, Back, L"\uE892");
        icon(toggle, Toggle, paused ? L"\uE768" : L"\uE769");
        icon(forward, Forward, L"\uE893");
        if (seek.right) {
            float y = (seek.top + seek.bottom) / 2;
            float x = start() + (end() - start()) * frame / (count - 1);
            bool active = hover == Seek || playback.seeking;
            float radius = active ? 6.f : 4.5f;
            out.rect(RectF(start(), y - 2, end(), y + 2), colors.muted, 2);
            if (frame)
                out.rect(RectF(start(), y - 2, x, y + 2), colors.accent, 2);
            out.brush->SetColor(ColorF(active ? colors.highlight : colors.accent));
            out.dc->FillEllipse(Ellipse(Point2F(x, y), radius, radius), out.brush.Get());
        }
        if (counter.right || playback.seeking) {
            auto label = std::to_wstring(frame + 1) + L" / " + std::to_wstring(count);
            if (counter.right)
                out.label(label, counter, colors.secondary, out.infoSmall.Get());
            else if (panel.top >= 32) {
                float x = (panel.left + panel.right) / 2;
                auto tip = RectF(x - 54, panel.top - 32, x + 54, panel.top - 5);
                out.rect(tip, colors.hover, 9);
                out.label(label, tip, colors.text, out.infoSmall.Get());
            }
        }
        if (speed.right) {
            out.rect(speed, hover == Speed ? colors.hover : colors.canvas, 12);
            out.label(Playback::rates[playback.rate].label, speed, colors.accent, out.body.Get());
        }
    }
};
