#include "theme.h"

#include <cmath>

namespace {
bool dwm_set(HWND hwnd, DWORD attribute, DWORD value) {
    using SetAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static SetAttributeFn fn = []() -> SetAttributeFn {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        if (!module) return nullptr;
        return reinterpret_cast<SetAttributeFn>(reinterpret_cast<void*>(GetProcAddress(module, "DwmSetWindowAttribute")));
    }();
    return fn && fn(hwnd, attribute, &value, sizeof(value)) == 0;
}
bool system_uses_light_theme() {
    DWORD light = 1, size = sizeof(light);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS) return true;
    return light != 0;
}
// DWM colorization is a fallback when Explorer's accent palette is absent (can lag/differ).
bool read_accent_from_dwm(COLORREF& accent) {
    using GetColorizationFn = HRESULT(WINAPI*)(COLORREF*, BOOL*);
    static GetColorizationFn fn = []() -> GetColorizationFn {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        if (!module) return nullptr;
        return reinterpret_cast<GetColorizationFn>(reinterpret_cast<void*>(GetProcAddress(module, "DwmGetColorizationColor")));
    }();
    if (!fn) return false;
    COLORREF color = 0; BOOL has_colorization = FALSE;
    if (FAILED(fn(&color, &has_colorization)) || !has_colorization) return false;
    accent = color; // already a COLORREF (0x00BBGGRR)
    return true;
}
bool read_accent_palette(BYTE palette[32]) {
    DWORD bytes = 32;
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &bytes) == ERROR_SUCCESS && bytes == 32;
}
} // namespace

Theme load_theme(int theme_mode) {
    Theme theme;
    theme.dark = theme_mode == 2 ? true : theme_mode == 1 ? false : !system_uses_light_theme();
    const theme_palette::Palette& c = theme.dark ? theme_palette::kDark : theme_palette::kLight;
    theme.bg = c.bg; theme.card = c.card; theme.border = c.border; theme.text = c.text; theme.text2 = c.text2; theme.accent = c.accent; theme.on_accent = c.on_accent;
    theme.control = c.control; theme.hover = c.hover; theme.track = c.track; theme.good = c.good; theme.warn = c.warn; theme.bad = c.bad;
    BYTE palette[32];
    if (read_accent_palette(palette)) {
        // Entries are B,G,R,0; entry 4 is light accent, entry 1 the brighter dark variant.
        const BYTE* color = palette + (theme.dark ? 1 : 4) * 4;
        theme.accent = RGB(color[2], color[1], color[0]);
    } else { COLORREF accent = 0; if (read_accent_from_dwm(accent)) theme.accent = accent; }
    return theme;
}
bool apply_rounded_corners(HWND hwnd) { return hwnd && dwm_set(hwnd, 33, 2); } // DWMWA_WINDOW_CORNER_PREFERENCE = rounded
void apply_window_theme(HWND hwnd, const Theme& theme) {
    if (!hwnd) return;
    dwm_set(hwnd, 20, theme.dark ? 1u : 0u); // DWMWA_USE_IMMERSIVE_DARK_MODE
    dwm_set(hwnd, 34, static_cast<DWORD>(theme.border)); // DWMWA_BORDER_COLOR
    dwm_set(hwnd, 35, static_cast<DWORD>(theme.bg)); // DWMWA_CAPTION_COLOR
    dwm_set(hwnd, 36, static_cast<DWORD>(theme.text)); // DWMWA_TEXT_COLOR
}
COLORREF blend_color(COLORREF a, COLORREF b, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    auto mix = [t](int x, int y) { return static_cast<int>(std::lround(x * (1.0 - t) + y * t)); };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)), mix(GetBValue(a), GetBValue(b)));
}
