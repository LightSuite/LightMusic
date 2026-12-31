#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct Theme {
    bool dark = false;
    COLORREF bg = RGB(32, 32, 32);
    COLORREF card = RGB(43, 43, 43);
    COLORREF border = RGB(58, 58, 58);
    COLORREF text = RGB(255, 255, 255);
    COLORREF text2 = RGB(196, 196, 196);
    COLORREF accent = RGB(96, 205, 255);
    COLORREF on_accent = RGB(0, 0, 0);
    COLORREF control = RGB(55, 55, 55);
    COLORREF hover = RGB(64, 64, 64);
    COLORREF pressed = RGB(50, 50, 50);
    COLORREF track = RGB(110, 110, 110);
    COLORREF thumb = RGB(69, 69, 69);
    COLORREF good = RGB(52, 211, 153);
    COLORREF warn = RGB(251, 191, 36);
    COLORREF bad = RGB(248, 113, 113);
    COLORREF menu_bg = RGB(250, 250, 250);
    COLORREF menu_border = RGB(229, 229, 229);
    COLORREF menu_text = RGB(26, 26, 26);
    COLORREF menu_hover = RGB(238, 239, 241);
    COLORREF menu_sep = RGB(221, 221, 221);
    COLORREF menu_disabled = RGB(160, 160, 160);
    COLORREF menu_shortcut = RGB(96, 96, 96);
    COLORREF menu_check = RGB(0, 95, 184);
};

// Follows the user's Windows light/dark setting and accent colour, unless
// theme_mode forces it: 0 = system, 1 = light, 2 = dark.
Theme load_theme(int theme_mode = 0);
void apply_window_theme(HWND hwnd, const Theme& theme);
// Requests DWM rounded corners (Win11); false when unsupported/failed, so
// borderless popups can fall back to a rounded window region.
bool apply_rounded_corners(HWND hwnd);
// Keeps the window out of DWM composition until its first frame is painted.
bool apply_window_cloak(HWND hwnd, bool cloaked);

// Linear mix: t = 0 returns a, t = 1 returns b.
COLORREF blend_color(COLORREF a, COLORREF b, double t);
