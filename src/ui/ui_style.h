#pragma once

#include <algorithm>
#include <string>

#include "gfx.h"
#include "text.h"
#include "theme.h"

// Shared font set, rebuilt by the main window whenever the DPI changes.
struct UiFonts {
    UiFont wordmark;     // 15 display semibold
    UiFont title;        // 15 display semibold (pane header / empty state title)
    UiFont subtitle;     // 12 text regular
    UiFont section;      // 11 text semibold (uppercase sidebar headers)
    UiFont body;         // 13 text regular
    UiFont body_strong;  // 13 text semibold
    UiFont small;        // 11 text regular
    UiFont small_strong; // 11 text semibold
    UiFont button;       // 12 text semibold
    UiFont column;       // 11 text semibold
    UiFont icons;        // 14 icon font
    UiFont icons_small;  // 10 icon font
    UiFont icons_large;  // 18 icon font (transport)
    UiFont icons_play;   // 20 icon font (play/pause)
    UiFont time;         // 12 text regular (transport times)
};

// zoom_percent: UI zoom level, 70..130; 100 is the 1:1 size, 120 the default.
// Scales text sizes; icon fonts (transport glyphs) keep their sizes.
inline UiFonts make_ui_fonts(int dpi, int zoom_percent = 120)
{
    const wchar_t* display = L"Segoe UI Variable Display";
    const wchar_t* body = L"Segoe UI Variable Text";
    const int zoom = zoom_percent < 70 ? 70 : (zoom_percent > 130 ? 130 : zoom_percent);
    const double factor = static_cast<double>(zoom) / 100.0;
    auto px = [factor](int logical) {
        return std::max(6, static_cast<int>(logical * factor + 0.5));
    };
    UiFonts f;
    f.wordmark = make_ui_font(px(15), 600, display, dpi);
    f.title = make_ui_font(px(15), 600, display, dpi);
    f.subtitle = make_ui_font(px(12), 400, body, dpi);
    f.section = make_ui_font(px(11), 600, body, dpi);
    f.body = make_ui_font(px(13), 400, body, dpi);
    f.body_strong = make_ui_font(px(13), 600, body, dpi);
    f.small = make_ui_font(px(11), 400, body, dpi);
    f.small_strong = make_ui_font(px(11), 600, body, dpi);
    f.button = make_ui_font(px(12), 600, body, dpi);
    f.column = make_ui_font(px(11), 600, body, dpi);
    f.icons = make_icon_font(14, dpi);
    f.icons_small = make_icon_font(10, dpi);
    f.icons_large = make_icon_font(18, dpi);
    f.icons_play = make_icon_font(20, dpi);
    f.time = make_ui_font(px(12), 400, body, dpi);
    return f;
}

// Effective UI scale derived from the chosen global font size (0.88 / 1.0 /
// 1.16) relative to the medium baseline at the current DPI. Layouts use it to
// scale row heights and fixed column widths so larger text never clips.
inline double ui_font_scale_from_fonts(const UiFonts& fonts, int dpi)
{
    const double base = 13.0 * static_cast<double>(dpi > 0 ? dpi : 96) / 96.0;
    if (fonts.body.pixel_size <= 0.0f || base <= 0.0)
        return 1.0;
    const double scale = static_cast<double>(fonts.body.pixel_size) / base;
    return scale < 0.6 ? 0.6 : (scale > 1.4 ? 1.4 : scale);
}

// Native Fluent icon glyphs (identical code points in Segoe MDL2 Assets).
namespace glyph {
inline constexpr wchar_t kAdd[] = L"\uE710";
inline constexpr wchar_t kCancel[] = L"\uE711";
inline constexpr wchar_t kSearch[] = L"\uE721";
inline constexpr wchar_t kChevronDown[] = L"\uE70D";
inline constexpr wchar_t kChevronUp[] = L"\uE70E";
inline constexpr wchar_t kChevronRight[] = L"\uE76C";
inline constexpr wchar_t kUp[] = L"\uE74A";
inline constexpr wchar_t kFolder[] = L"\uE8B7";
inline constexpr wchar_t kFolderOpen[] = L"\uE838";
inline constexpr wchar_t kMusicNote[] = L"\uE8D6";
inline constexpr wchar_t kArtist[] = L"\uE77B";
inline constexpr wchar_t kAlbum[] = L"\uE93C";
inline constexpr wchar_t kGenre[] = L"\uE8EC";
inline constexpr wchar_t kQueue[] = L"\uE90B";
inline constexpr wchar_t kShuffle[] = L"\uE8B1";
inline constexpr wchar_t kRepeatAll[] = L"\uE8EE";
inline constexpr wchar_t kRepeatOne[] = L"\uE8ED";
inline constexpr wchar_t kVolume[] = L"\uE767";
inline constexpr wchar_t kPlay[] = L"\uE768";
inline constexpr wchar_t kPause[] = L"\uE769";
inline constexpr wchar_t kStop[] = L"\uE71A";
inline constexpr wchar_t kPrev[] = L"\uE892";
inline constexpr wchar_t kNext[] = L"\uE893";
} // namespace glyph

// Theme-derived colours shared by every custom-drawn surface.
inline COLORREF style_hover_fill(const Theme& t)
{
    return blend_color(t.bg, t.text, t.dark ? 0.10 : 0.07);
}
inline COLORREF style_press_fill(const Theme& t)
{
    return blend_color(t.bg, t.text, t.dark ? 0.17 : 0.12);
}
inline COLORREF style_hover_card(const Theme& t)
{
    return blend_color(t.card, t.text, t.dark ? 0.07 : 0.05);
}
inline COLORREF style_selected_card(const Theme& t)
{
    return blend_color(t.card, t.accent, t.dark ? 0.26 : 0.14);
}
inline COLORREF style_selected_focus_card(const Theme& t)
{
    return blend_color(t.card, t.accent, t.dark ? 0.34 : 0.21);
}
inline COLORREF style_selected_side(const Theme& t)
{
    return blend_color(t.bg, t.accent, t.dark ? 0.26 : 0.14);
}
inline COLORREF style_current_row(const Theme& t)
{
    return blend_color(t.card, t.accent, t.dark ? 0.11 : 0.07);
}
inline COLORREF style_current_side(const Theme& t)
{
    return blend_color(t.bg, t.accent, t.dark ? 0.15 : 0.10);
}
inline COLORREF style_alt_row(const Theme& t)
{
    return blend_color(t.card, t.bg, 0.5);
}
inline COLORREF style_header_bg(const Theme& t)
{
    return blend_color(t.card, t.bg, 0.55);
}
inline COLORREF style_accent_hover(const Theme& t)
{
    return blend_color(t.accent, t.on_accent, 0.14);
}
inline COLORREF style_accent_pressed(const Theme& t)
{
    return blend_color(t.accent, t.on_accent, 0.26);
}
inline COLORREF style_chip_bg(const Theme& t)
{
    return blend_color(t.bg, t.accent, t.dark ? 0.20 : 0.12);
}
inline COLORREF style_chip_hover(const Theme& t)
{
    return blend_color(t.bg, t.accent, t.dark ? 0.28 : 0.19);
}
inline COLORREF style_disabled(const Theme& t)
{
    return blend_color(t.bg, t.text2, 0.45);
}
