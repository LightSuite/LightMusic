#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace theme_palette {
struct Palette {
    COLORREF bg;
    COLORREF card;
    COLORREF border;
    COLORREF text;
    COLORREF text2;
    COLORREF accent;
    COLORREF on_accent;
    COLORREF control;
    COLORREF hover;
    COLORREF track;
    COLORREF good;
    COLORREF warn;
    COLORREF bad;
};

inline constexpr Palette kDark{
    RGB(32, 32, 32),   RGB(43, 43, 43),   RGB(58, 58, 58),   RGB(255, 255, 255),
    RGB(196, 196, 196), RGB(96, 205, 255), RGB(0, 0, 0),     RGB(55, 55, 55),
    RGB(64, 64, 64),   RGB(110, 110, 110), RGB(52, 211, 153), RGB(251, 191, 36),
    RGB(248, 113, 113),
};

inline constexpr Palette kLight{
    RGB(243, 243, 243), RGB(251, 251, 251), RGB(229, 229, 229), RGB(26, 26, 26),
    RGB(96, 96, 96),    RGB(0, 95, 184),    RGB(255, 255, 255), RGB(255, 255, 255),
    RGB(246, 246, 246), RGB(180, 180, 180), RGB(5, 150, 105),   RGB(180, 83, 9),
    RGB(185, 28, 28),
};
} // namespace theme_palette

struct Theme {
    bool dark = false;
    COLORREF bg = theme_palette::kDark.bg;
    COLORREF card = theme_palette::kDark.card;
    COLORREF border = theme_palette::kDark.border;
    COLORREF text = theme_palette::kDark.text;
    COLORREF text2 = theme_palette::kDark.text2;
    COLORREF accent = theme_palette::kDark.accent;
    COLORREF on_accent = theme_palette::kDark.on_accent;
    COLORREF control = theme_palette::kDark.control;
    COLORREF hover = theme_palette::kDark.hover;
    COLORREF track = theme_palette::kDark.track;
    COLORREF good = theme_palette::kDark.good;
    COLORREF warn = theme_palette::kDark.warn;
    COLORREF bad = theme_palette::kDark.bad;
};

// Follows the user's Windows light/dark setting and accent colour, unless
// theme_mode forces it: 0 = system, 1 = light, 2 = dark.
Theme load_theme(int theme_mode = 0);
void apply_window_theme(HWND hwnd, const Theme& theme);
// Requests DWM rounded corners (Win11); false when unsupported/failed, so
// borderless popups can fall back to a rounded window region.
bool apply_rounded_corners(HWND hwnd);

// Linear mix: t = 0 returns a, t = 1 returns b.
COLORREF blend_color(COLORREF a, COLORREF b, double t);
