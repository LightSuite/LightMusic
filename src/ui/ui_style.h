#pragma once

#include <algorithm>
#include <cmath>
#include <string>

#include "gfx.h"
#include "text.h"
#include "theme.h"

struct UiFonts {
    UiFont wordmark, title, hero, subtitle, section, body, body_strong, small, small_strong, button, column;
    UiFont icons, icons_small, icons_large, icons_play, time;
};
// zoom_percent: UI zoom 90..110 (100 = classic 110% baseline, each step adds 1%). Scales text, not icons.
inline UiFonts make_ui_fonts(int dpi, int zoom_percent = 100) {
    const wchar_t* display = L"Segoe UI Variable Display"; const wchar_t* body = L"Segoe UI Variable Text";
    const int zoom = zoom_percent < 90 ? 90 : (zoom_percent > 110 ? 110 : zoom_percent);
    const double factor = static_cast<double>(zoom + 10) / 100.0;
    auto px = [factor](int logical) { return std::max(6, static_cast<int>(logical * factor + 0.5)); };
    auto df = [&](int sz) { return make_ui_font(px(sz), 600, display, dpi); };
    auto bf = [&](int sz, int wt) { return make_ui_font(px(sz), wt, body, dpi); };
    return UiFonts{ df(15), df(15), df(24), bf(12, 400), bf(11, 600), bf(13, 400), bf(13, 600), bf(11, 400),
                    bf(11, 600), bf(12, 600), bf(11, 600), make_icon_font(14, dpi), make_icon_font(10, dpi),
                    make_icon_font(18, dpi), make_icon_font(20, dpi), bf(12, 400) };
}
// Effective UI scale from the chosen global font size relative to medium baseline at current DPI.
inline double ui_font_scale_from_fonts(const UiFonts& fonts, int dpi) {
    const double base = 13.0 * static_cast<double>(dpi > 0 ? dpi : 96) / 96.0;
    if (fonts.body.pixel_size <= 0.0f || base <= 0.0) return 1.0;
    const double scale = static_cast<double>(fonts.body.pixel_size) / base;
    return scale < 0.6 ? 0.6 : (scale > 1.4 ? 1.4 : scale);
}
namespace glyph {
inline constexpr wchar_t kAdd[] = L"\uE710", kCancel[] = L"\uE711", kSearch[] = L"\uE721", kRefresh[] = L"\uE72C", kChevronDown[] = L"\uE70D",
    kChevronUp[] = L"\uE70E", kChevronRight[] = L"\uE76C", kChevronLeft[] = L"\uE76B", kUp[] = L"\uE74A", kFolder[] = L"\uE8B7",
    kFolderOpen[] = L"\uE838", kMusicNote[] = L"\uE8D6", kArtist[] = L"\uE77B", kAlbum[] = L"\uE93C", kGenre[] = L"\uE8EC", kQueue[] = L"\uE90B",
    kShuffle[] = L"\uE8B1", kRepeatAll[] = L"\uE8EE", kRepeatOne[] = L"\uE8ED", kVolume[] = L"\uE767", kPlay[] = L"\uE768", kPlaySolid[] = L"\uF5B0",
    kPause[] = L"\uE769", kStop[] = L"\uE71A", kPrev[] = L"\uE892", kNext[] = L"\uE893", kSettings[] = L"\uE713", kMinimize[] = L"\uE921",
    kMaximize[] = L"\uE922", kRestore[] = L"\uE923", kChromeClose[] = L"\uE8BB", kCheck[] = L"\uE73E";
}
namespace ui_metrics {
inline constexpr int kSpaceSmall = 8, kSpaceMedium = 12, kRadiusSmall = 6, kRadiusControl = 8, kSegmentPad = 3, kSegmentTextPad = 24,
    kSegmentMinHeight = 32, kSegmentTextVPad = 10, kSegmentRadius = kRadiusControl, kSegmentInnerRadius = kRadiusSmall;
}
inline COLORREF style_contrast_text(COLORREF fill) {
    const int lum = (GetRValue(fill) * 299 + GetGValue(fill) * 587 + GetBValue(fill) * 114) / 1000;
    return lum > 145 ? RGB(20, 20, 20) : RGB(255, 255, 255);
}
inline COLORREF style_modal_veil(const Theme& t) { return blend_color(t.bg, RGB(0, 0, 0), t.dark ? 0.55 : 0.35); }
inline COLORREF style_icon_glyph(COLORREF accent) {
    const double lum = (0.299 * GetRValue(accent) + 0.587 * GetGValue(accent) + 0.114 * GetBValue(accent)) / 255.0;
    return lum > 0.55 ? RGB(24, 24, 24) : RGB(255, 255, 255);
}
inline COLORREF style_hover_fill(const Theme& t) { return blend_color(t.bg, t.text, t.dark ? 0.10 : 0.07); }
inline COLORREF style_press_fill(const Theme& t) { return blend_color(t.bg, t.text, t.dark ? 0.17 : 0.12); }
inline COLORREF style_hover_card(const Theme& t) { return blend_color(t.card, t.text, t.dark ? 0.15 : 0.12); }
inline COLORREF style_selected_card(const Theme& t) { return blend_color(t.card, t.text, t.dark ? 0.22 : 0.14); }
inline COLORREF style_selected_focus_card(const Theme& t) { return blend_color(t.card, t.text, t.dark ? 0.30 : 0.20); }
inline COLORREF style_selected_side(const Theme& t) { return blend_color(t.bg, t.text, t.dark ? 0.22 : 0.14); }
inline COLORREF style_current_row(const Theme& t) { return blend_color(t.card, t.accent, t.dark ? 0.11 : 0.07); }
inline COLORREF style_current_side(const Theme& t) { return blend_color(t.bg, t.accent, t.dark ? 0.11 : 0.07); }
inline COLORREF style_alt_row(const Theme& t) { return blend_color(t.card, t.bg, t.dark ? 0.8 : 1.0); }
inline COLORREF style_header_bg(const Theme& t) { return blend_color(t.card, t.bg, 0.55); }
inline COLORREF style_accent_hover(const Theme& t) { return blend_color(t.accent, t.on_accent, 0.14); }
inline COLORREF style_accent_pressed(const Theme& t) { return blend_color(t.accent, t.on_accent, 0.26); }
inline COLORREF style_chip_bg(const Theme& t) { return blend_color(t.bg, t.accent, t.dark ? 0.20 : 0.12); }
inline COLORREF style_disabled(const Theme& t) { return blend_color(t.bg, t.text2, 0.45); }
inline COLORREF style_disabled_glyph(const Theme& t) { return blend_color(t.card, t.text2, 0.42); }
inline COLORREF style_secondary_text(const Theme& t) { return blend_color(t.text, t.text2, 0.35); }
inline COLORREF style_header_hover(const Theme& t) { return blend_color(style_header_bg(t), t.text, 0.07); }
inline COLORREF style_crumb_hover(const Theme& t) { return blend_color(t.card, t.text, t.dark ? 0.09 : 0.06); }
inline COLORREF style_control_hover(const Theme& t) { return blend_color(t.control, t.text, 0.10); }
inline COLORREF style_accent_glow(const Theme& t, double intensity) { return blend_color(t.bg, t.accent, std::clamp(intensity * (t.dark ? 1.2 : 1.0), 0.0, 1.0)); }
inline COLORREF style_accent_glow_text(const Theme& t) { return blend_color(t.text, t.accent, 0.72); }
inline COLORREF style_volume_track(const Theme& t) { return blend_color(t.bg, t.track, 0.55); }
inline COLORREF style_thumb_drag(const Theme& t) { return blend_color(t.track, t.text, 0.35); }
inline COLORREF style_switch_knob(const Theme& t) { return t.dark ? t.text : t.card; }
inline COLORREF style_primary_fill(const Theme& t, bool hot, bool down) { return down ? style_accent_pressed(t) : (hot ? style_accent_hover(t) : t.accent); }
inline COLORREF style_neutral_fill(const Theme& t, bool hot, bool down) { return down ? style_press_fill(t) : (hot ? style_hover_fill(t) : t.control); }
template <typename ScaleFn> inline int segmented_control_height(const ScaleFn& s, int max_text_height) {
    int height = std::max(s(ui_metrics::kSegmentMinHeight), max_text_height + s(ui_metrics::kSegmentTextVPad));
    return height + (height & 1); // even height keeps symmetric centring and integer concentric radii
}
template <typename ScaleFn> inline int segmented_control_width(const ScaleFn& s, int text_width, int min_logical_width) {
    return std::max(text_width + s(ui_metrics::kSegmentTextPad), s(min_logical_width));
}
inline double slider_fraction_at(int x, const RECT& track) {
    const int width = std::max(1, static_cast<int>(track.right - track.left));
    return std::clamp(static_cast<double>(x - track.left) / static_cast<double>(width), 0.0, 1.0);
}
inline int slider_x_for_fraction(const RECT& track, double frac) {
    const int width = static_cast<int>(track.right - track.left);
    return track.left + static_cast<int>(std::lround(std::clamp(frac, 0.0, 1.0) * width));
}
inline int snap_step(int value, int step, int min_value, int max_value) {
    const int clamped = std::clamp(value, min_value, max_value);
    if (step <= 0) return clamped;
    const int snapped = static_cast<int>(std::lround(static_cast<double>(clamped) / step)) * step;
    return std::clamp(snapped, min_value, max_value);
}
struct SegmentButton { RECT rect{}; const wchar_t* label = nullptr; bool active = false; int id = 0; };
// Two-segment button with accent active segment and hover/press states (8 outer / 6 inner radii).
inline void paint_segmented_control(Canvas& canvas, const Theme& theme, const UiFont& font, const RECT& outer, const SegmentButton& first,
                                    const SegmentButton& second, int hover_id, int pressed_id, bool neutral_active = false) {
    if (outer.right <= outer.left) return;
    canvas.boxed(outer.left, outer.top, outer.right, outer.bottom, canvas.s(ui_metrics::kSegmentRadius), theme.control, theme.border);
    const int pad = std::max(1, canvas.s(ui_metrics::kSegmentPad)), inner_r = canvas.s(ui_metrics::kSegmentInnerRadius);
    auto draw_segment = [&](const SegmentButton& segment) {
        RECT sr = segment.rect; InflateRect(&sr, -pad, -pad);
        const bool hot = hover_id == segment.id, down = hot && pressed_id == segment.id;
        const wchar_t* label = segment.label ? segment.label : L"";
        if (segment.active && neutral_active) {
            canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, down ? style_press_fill(theme) : (hot ? style_hover_card(theme) : style_selected_card(theme)));
            canvas.text(font, label, sr, DT_CENTER, theme.text);
        } else if (segment.active) {
            canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, down ? style_accent_pressed(theme) : (hot ? style_accent_hover(theme) : theme.accent));
            canvas.text(font, label, sr, DT_CENTER, theme.on_accent);
        } else {
            if (hot) canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, style_hover_fill(theme));
            canvas.text(font, label, sr, DT_CENTER, hot ? theme.text : theme.text2);
        }
    };
    draw_segment(first); draw_segment(second);
}
inline void paint_primary_button(Canvas& canvas, const Theme& theme, const UiFont& font, const RECT& rect, const std::wstring& label, bool hot, bool down, int radius) {
    canvas.round_fill(rect.left, rect.top, rect.right, rect.bottom, radius, style_primary_fill(theme, hot, down));
    canvas.text(font, label, rect, DT_CENTER, theme.on_accent);
}
inline void paint_neutral_button(Canvas& canvas, const Theme& theme, const UiFont& font, const RECT& rect, const std::wstring& label, bool hot, bool down, int radius) {
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, radius, style_neutral_fill(theme, hot, down), theme.border);
    canvas.text(font, label, rect, DT_CENTER, theme.text);
}
inline void paint_toggle_button(Canvas& canvas, const Theme& theme, const RECT& rect, bool on, bool hot, bool down, int radius) {
    const COLORREF fill = down ? style_press_fill(theme) : hot ? style_hover_fill(theme) : on ? style_selected_card(theme) : theme.control;
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, radius, fill, on ? theme.accent : theme.border);
}
inline void paint_ghost_icon_button(Canvas& canvas, const Theme& theme, const UiFont& font, const RECT& rect, const wchar_t* glyph_text, bool hot,
                                    bool down, bool enabled, int radius, bool control_hover = false) {
    if (!enabled) hot = false;
    if (hot) {
        const COLORREF fill = down ? style_press_fill(theme) : (control_hover ? style_control_hover(theme) : style_hover_fill(theme));
        canvas.round_fill(rect.left, rect.top, rect.right, rect.bottom, radius, fill);
    }
    canvas.text(font, glyph_text, rect, DT_CENTER, enabled ? (hot ? theme.text : theme.text2) : style_disabled_glyph(theme));
}
inline void paint_switch(Canvas& canvas, const Theme& theme, const RECT& rect, bool on, bool enabled) {
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, (rect.bottom - rect.top) / 2,
                 on && enabled ? theme.accent : theme.track, on && enabled ? theme.accent : theme.border);
    const int cy = (rect.top + rect.bottom) / 2, knob_r = (rect.bottom - rect.top) * 3 / 10;
    const int cx = on && enabled ? rect.right - (rect.bottom - rect.top) / 2 : rect.left + (rect.bottom - rect.top) / 2;
    canvas.fill_circle(cx, cy, knob_r, style_switch_knob(theme));
}
inline void paint_checkbox(Canvas& canvas, const Theme& theme, const UiFont& icon_font, const RECT& box, bool checked, int radius) {
    if (checked) { canvas.round_fill(box.left, box.top, box.right, box.bottom, radius, theme.accent); canvas.text(icon_font, glyph::kCheck, box, DT_CENTER, theme.on_accent); }
    else canvas.boxed(box.left, box.top, box.right, box.bottom, radius, theme.control, theme.border);
}
inline void paint_edit_frame(Canvas& canvas, const Theme& theme, const RECT& frame, bool focused, int radius) {
    canvas.ring(frame.left, frame.top, frame.right, frame.bottom, radius, focused ? std::max(1, canvas.s(2)) : 1, focused ? theme.accent : theme.border, theme.control);
}
// Horizontal slider: rounded track, accent fill up to frac, knob and optional 25/50/75 ticks.
inline void paint_slider(Canvas& canvas, const Theme& theme, const RECT& track, double frac, bool enabled, bool hot, bool ticks) {
    const int l = static_cast<int>(track.left), r = static_cast<int>(track.right);
    if (r <= l) return;
    const int cy = static_cast<int>(track.top + track.bottom) / 2, half = std::max(1, static_cast<int>(track.bottom - track.top) / 2);
    const int mid = slider_x_for_fraction(track, std::clamp(frac, 0.0, 1.0));
    if (ticks) {
        const int tick_half = std::max(1, canvas.s(1));
        for (int pct : { 25, 50, 75 }) {
            const int tx = l + static_cast<int>(std::lround(pct / 100.0 * (r - l)));
            canvas.round_fill(tx - tick_half, cy + canvas.s(6), tx + tick_half, cy + canvas.s(9), tick_half, style_disabled(theme));
        }
    }
    canvas.round_fill(l, cy - half, r, cy + half, half, enabled ? theme.track : style_volume_track(theme));
    if (!enabled) return;
    if (mid > l) canvas.round_fill(l, cy - half, mid, cy + half, half, theme.accent);
    const int outer = hot ? canvas.s(8) : canvas.s(7), inner = canvas.s(3);
    canvas.fill_circle(mid, cy, outer, theme.accent); canvas.fill_circle(mid, cy, inner, theme.bg);
}
