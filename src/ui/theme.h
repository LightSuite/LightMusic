#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace theme_palette {
struct Palette { COLORREF bg, card, border, text, text2, accent, on_accent, control, hover, track, good, warn, bad; };
inline constexpr Palette kDark{
    RGB(32, 32, 32), RGB(43, 43, 43), RGB(58, 58, 58), RGB(255, 255, 255), RGB(196, 196, 196), RGB(96, 205, 255), RGB(0, 0, 0),
    RGB(55, 55, 55), RGB(64, 64, 64), RGB(110, 110, 110), RGB(52, 211, 153), RGB(251, 191, 36), RGB(248, 113, 113),
};
inline constexpr Palette kLight{
    RGB(243, 243, 243), RGB(251, 251, 251), RGB(229, 229, 229), RGB(26, 26, 26), RGB(96, 96, 96), RGB(0, 95, 184), RGB(255, 255, 255),
    RGB(255, 255, 255), RGB(246, 246, 246), RGB(180, 180, 180), RGB(5, 150, 105), RGB(180, 83, 9), RGB(185, 28, 28),
};
}
struct Theme {
    bool dark = false;
    COLORREF bg = theme_palette::kDark.bg, card = theme_palette::kDark.card, border = theme_palette::kDark.border, text = theme_palette::kDark.text,
             text2 = theme_palette::kDark.text2, accent = theme_palette::kDark.accent, on_accent = theme_palette::kDark.on_accent,
             control = theme_palette::kDark.control, hover = theme_palette::kDark.hover, track = theme_palette::kDark.track,
             good = theme_palette::kDark.good, warn = theme_palette::kDark.warn, bad = theme_palette::kDark.bad;
};
// Follows Windows light/dark and accent unless theme_mode forces it: 0 = system, 1 = light, 2 = dark.
Theme load_theme(int theme_mode = 0);
void apply_window_theme(HWND hwnd, const Theme& theme);
bool apply_rounded_corners(HWND hwnd);
COLORREF blend_color(COLORREF a, COLORREF b, double t);
