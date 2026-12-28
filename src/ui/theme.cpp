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

    const theme_palette::Palette& colors =
        theme.dark ? theme_palette::kDark : theme_palette::kLight;
    theme.bg = colors.bg;
    theme.card = colors.card;
    theme.border = colors.border;
    theme.text = colors.text;
    theme.text2 = colors.text2;
    theme.accent = colors.accent;
    theme.on_accent = colors.on_accent;
    theme.control = colors.control;
    theme.hover = colors.hover;
    theme.track = colors.track;
    theme.good = colors.good;
    theme.warn = colors.warn;
    theme.bad = colors.bad;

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
    return theme;
}

bool apply_rounded_corners(HWND hwnd)
{
    if (!hwnd)
        return false;
    /* 33 = DWMWA_WINDOW_CORNER_PREFERENCE (Win11); 2 = rounded corners. */
    return dwm_set(hwnd, 33, 2);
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
