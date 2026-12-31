// Copyright (C) 2026 Hippo-yf
// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "viewer.h"

enum class SlideEffect : UINT { Cut, Fade, Left, Up, Reveal };
inline constexpr LPCWSTR slideEffects[] = {L"直接切换", L"淡入淡出", L"向左推移", L"向上推移", L"中心展开"};

struct Slideshow {
    static constexpr UINT_PTR advanceTimer = 7, animationTimer = 8;
    static constexpr UINT animationMs = 360;
    SlideEffect effect = SlideEffect::Fade;
    static constexpr UINT minMs = 1000, maxMs = 60000, stepMs = 100;
    UINT intervalMs = 3000;
    bool loop = false;

    // Only preferences survive a restart. The two timers are independent of GIF/WebP playback.
    bool active = false, paused = false, advancing = false;
    ULONGLONG due = 0, animationStart = 0;

    void read(const Path &ini) {
        auto get = [&](LPCWSTR key, UINT fallback) {
            return GetPrivateProfileIntW(L"Slideshow", key, fallback, ini.c_str());
        };
        UINT legacy = get(L"Seconds", 3);
        UINT value = get(L"IntervalMs", legacy >= 1 && legacy <= 60 ? legacy * 1000 : 3000);
        intervalMs = value >= minMs && value <= maxMs ? (value + stepMs / 2) / stepMs * stepMs : 3000;
        UINT choice = get(L"Effect", UINT(SlideEffect::Fade));
        effect = choice < std::size(slideEffects) ? SlideEffect(choice) : SlideEffect::Fade;
        loop = get(L"Loop", 0) == 1;
    }
    void save(const Path &ini) const {
        if (ini.empty())
            return;
        auto put = [&](LPCWSTR key, UINT value) {
            WritePrivateProfileStringW(L"Slideshow", key, std::to_wstring(value).c_str(), ini.c_str());
        };
        put(L"IntervalMs", intervalMs);
        put(L"Effect", UINT(effect));
        put(L"Loop", loop);
    }
};
