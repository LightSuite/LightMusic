#include "theme.h"

#include <cmath>

namespace {

bool dwm_set(HWND hwnd, DWORD attribute, DWORD value)
{
    using SetAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttributeFn fn = []() -> SetAttributeFn {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        if (!module)
            return nullptr;
        return reinterpret_cast<SetAttributeFn>(
            reinterpret_cast<void*>(GetProcAddress(module, "DwmSetWindowAttribute")));
    }();
    return fn && fn(hwnd, attribute, &value, sizeof(value)) == 0;
}

bool system_uses_light_theme()
{
    DWORD light = 1;
    DWORD size = sizeof(light);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS)
        return true;
    return light != 0;
}

// DWM colorization is a fallback when Explorer's accent palette is absent.
// The palette is the source that also tracks Windows' automatic wallpaper
// accent; DWM colorization can lag or differ from that user-selected accent.
bool read_accent_from_dwm(COLORREF& accent)
{
    using GetColorizationFn = HRESULT(WINAPI*)(COLORREF*, BOOL*);
    static GetColorizationFn fn = []() -> GetColorizationFn {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        if (!module)
            return nullptr;
        return reinterpret_cast<GetColorizationFn>(
            reinterpret_cast<void*>(GetProcAddress(module, "DwmGetColorizationColor")));
    }();
    if (!fn)
        return false;
    COLORREF color = 0;
    BOOL has_colorization = FALSE;
    if (FAILED(fn(&color, &has_colorization)) || !has_colorization)
        return false;
    accent = color; // already a COLORREF (0x00BBGGRR)
    return true;
}

bool read_accent_palette(BYTE palette[32])
{
    DWORD bytes = 32;
    return RegGetValueW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                        L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &bytes) == ERROR_SUCCESS &&
           bytes == 32;
}

} // namespace

Theme load_theme(int theme_mode)
{
    Theme theme;
    theme.dark = theme_mode == 2 ? true : theme_mode == 1 ? false : !system_uses_light_theme();

    if (theme.dark) {
        theme.bg = RGB(32, 32, 32);
        theme.card = RGB(43, 43, 43);
        theme.border = RGB(58, 58, 58);
        theme.text = RGB(255, 255, 255);
        theme.text2 = RGB(196, 196, 196);
        theme.accent = RGB(96, 205, 255);
        theme.on_accent = RGB(0, 0, 0);
        theme.control = RGB(55, 55, 55);
        theme.hover = RGB(64, 64, 64);
        theme.pressed = RGB(50, 50, 50);
        theme.track = RGB(110, 110, 110);
        theme.thumb = RGB(69, 69, 69);
        theme.good = RGB(52, 211, 153);
        theme.warn = RGB(251, 191, 36);
        theme.bad = RGB(248, 113, 113);
    } else {
        theme.bg = RGB(243, 243, 243);
        theme.card = RGB(251, 251, 251);
        theme.border = RGB(229, 229, 229);
        theme.text = RGB(26, 26, 26);
        theme.text2 = RGB(96, 96, 96);
        theme.accent = RGB(0, 95, 184);
        theme.on_accent = RGB(255, 255, 255);
        theme.control = RGB(255, 255, 255);
        theme.hover = RGB(246, 246, 246);
        theme.pressed = RGB(238, 238, 238);
        theme.track = RGB(180, 180, 180);
        theme.thumb = RGB(255, 255, 255);
        theme.good = RGB(5, 150, 105);
        theme.warn = RGB(180, 83, 9);
        theme.bad = RGB(185, 28, 28);
    }

    BYTE palette[32];
    if (read_accent_palette(palette)) {
        // Palette entries are stored as B,G,R,0. Entry 4 is the selected
        // accent for light mode; entry 1 is the brighter variant for dark.
        const BYTE* color = palette + (theme.dark ? 1 : 4) * 4;
        theme.accent = RGB(color[2], color[1], color[0]);
    } else {
        COLORREF accent = 0;
        if (read_accent_from_dwm(accent))
            theme.accent = accent;
    }

    // Windows 11 popup menu tokens: flat near-white light / dark surface,
    // hairline border, accent-tinted hover, muted disabled.
    const COLORREF accent = theme.accent;
    if (theme.dark) {
        theme.menu_bg = blend_color(RGB(44, 44, 44), accent, 0.015);
        theme.menu_text = RGB(242, 242, 242);
        theme.menu_border = blend_color(blend_color(theme.menu_bg, theme.menu_text, 0.07), accent, 0.01);
        theme.menu_hover = blend_color(RGB(62, 64, 67), accent, 0.12);
        theme.menu_sep = blend_color(theme.menu_bg, theme.menu_text, 0.085);
        theme.menu_disabled = RGB(124, 124, 124);
        theme.menu_shortcut = RGB(160, 160, 160);
        theme.menu_check = accent;
    } else {
        theme.menu_bg = blend_color(RGB(250, 250, 250), accent, 0.01);
        theme.menu_text = RGB(26, 26, 26);
        theme.menu_border = blend_color(blend_color(theme.menu_bg, theme.menu_text, 0.085), accent, 0.01);
        theme.menu_hover = blend_color(RGB(240, 240, 240), accent, 0.10);
        theme.menu_sep = blend_color(theme.menu_bg, theme.menu_text, 0.085);
        theme.menu_disabled = RGB(160, 160, 160);
        theme.menu_shortcut = RGB(96, 96, 96);
        theme.menu_check = accent;
    }
    return theme;
}

bool apply_rounded_corners(HWND hwnd)
{
    if (!hwnd)
        return false;
    /* 33 = DWMWA_WINDOW_CORNER_PREFERENCE (Win11); 2 = rounded corners. */
    return dwm_set(hwnd, 33, 2);
}

bool apply_window_cloak(HWND hwnd, bool cloaked)
{
    if (!hwnd)
        return false;
    /* 13 = DWMWA_CLOAK: DWM skips compositing while the first frame paints. */
    return dwm_set(hwnd, 13, cloaked ? 1u : 0u);
}

void apply_window_theme(HWND hwnd, const Theme& theme)
{
    if (!hwnd)
        return;
    const DWORD dark = theme.dark ? 1u : 0u;
    /* 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Win10 1809+). */
    dwm_set(hwnd, 20, dark);
    /* 34/35/36 = DWMWA_BORDER_COLOR / DWMWA_CAPTION_COLOR / DWMWA_TEXT_COLOR (Win11). */
    dwm_set(hwnd, 34, static_cast<DWORD>(theme.border));
    dwm_set(hwnd, 35, static_cast<DWORD>(theme.bg));
    dwm_set(hwnd, 36, static_cast<DWORD>(theme.text));
}

COLORREF blend_color(COLORREF a, COLORREF b, double t)
{
    if (t < 0.0)
        t = 0.0;
    if (t > 1.0)
        t = 1.0;
    auto mix = [t](int x, int y) {
        return static_cast<int>(std::lround(x * (1.0 - t) + y * t));
    };
    return RGB(mix(GetRValue(a), GetRValue(b)),
               mix(GetGValue(a), GetGValue(b)),
               mix(GetBValue(a), GetBValue(b)));
}
