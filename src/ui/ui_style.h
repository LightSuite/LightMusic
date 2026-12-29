#pragma once

#include <algorithm>
#include <cmath>
#include <string>

#include "gfx.h"
#include "text.h"
#include "theme.h"

// Shared font set, rebuilt by the main window whenever the DPI changes.
struct UiFonts {
    UiFont wordmark;     // 15 display semibold
    UiFont title;        // 15 display semibold (pane header / empty state title)
    UiFont hero;         // 24 display semibold (Player now-playing title)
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

// zoom_percent: UI zoom level, 90..110; 100 is the default baseline (renders
// at the classic 110% scale), each step adds 1% on top of that baseline.
// Scales text sizes; icon fonts (transport glyphs) keep their sizes.
inline UiFonts make_ui_fonts(int dpi, int zoom_percent = 100)
{
    const wchar_t* display = L"Segoe UI Variable Display";
    const wchar_t* body = L"Segoe UI Variable Text";
    const int zoom = zoom_percent < 90 ? 90 : (zoom_percent > 110 ? 110 : zoom_percent);
    const double factor = static_cast<double>(zoom + 10) / 100.0;
    auto px = [factor](int logical) {
        return std::max(6, static_cast<int>(logical * factor + 0.5));
    };
    UiFonts f;
    f.wordmark = make_ui_font(px(15), 600, display, dpi);
    f.title = make_ui_font(px(15), 600, display, dpi);
    f.hero = make_ui_font(px(24), 600, display, dpi);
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
inline constexpr wchar_t kAddTo[] = L"\uECC8";
inline constexpr wchar_t kCancel[] = L"\uE711";
inline constexpr wchar_t kSearch[] = L"\uE721";
inline constexpr wchar_t kRefresh[] = L"\uE72C";
inline constexpr wchar_t kChevronDown[] = L"\uE70D";
inline constexpr wchar_t kChevronUp[] = L"\uE70E";
inline constexpr wchar_t kChevronRight[] = L"\uE76C";
inline constexpr wchar_t kChevronLeft[] = L"\uE76B";
inline constexpr wchar_t kUp[] = L"\uE74A";
inline constexpr wchar_t kFolder[] = L"\uE8B7";
inline constexpr wchar_t kFolderOpen[] = L"\uE838";
inline constexpr wchar_t kMusicNote[] = L"\uE8D6";
inline constexpr wchar_t kArtist[] = L"\uE77B";
inline constexpr wchar_t kAlbum[] = L"\uE93C";
inline constexpr wchar_t kGenre[] = L"\uE8EC";
inline constexpr wchar_t kQueue[] = L"\uE90B";
inline constexpr wchar_t kHome[] = L"\uE80F";
inline constexpr wchar_t kShuffle[] = L"\uE8B1";
inline constexpr wchar_t kRepeatAll[] = L"\uE8EE";
inline constexpr wchar_t kRepeatOne[] = L"\uE8ED";
inline constexpr wchar_t kVolume[] = L"\uE767";
inline constexpr wchar_t kPlay[] = L"\uE768";
inline constexpr wchar_t kPlaySolid[] = L"\uF5B0";
inline constexpr wchar_t kPause[] = L"\uE769";
inline constexpr wchar_t kStop[] = L"\uE71A";
inline constexpr wchar_t kPrev[] = L"\uE892";
inline constexpr wchar_t kNext[] = L"\uE893";
inline constexpr wchar_t kSettings[] = L"\uE713";
inline constexpr wchar_t kMinimize[] = L"\uE921";
inline constexpr wchar_t kMaximize[] = L"\uE922";
inline constexpr wchar_t kRestore[] = L"\uE923";
inline constexpr wchar_t kChromeClose[] = L"\uE8BB";
inline constexpr wchar_t kCheck[] = L"\uE73E";
} // namespace glyph

// Shared design tokens (logical px) for spacing, radii and segmented controls.
namespace ui_metrics {
inline constexpr int kSpaceXSmall = 4;
inline constexpr int kSpaceSmall = 8;
inline constexpr int kSpaceMedium = 12;
inline constexpr int kSpaceLarge = 16;
// Windows 11 / LightExplorer hover contour: subtly curved (4 px), never
// pill-like, shared by every hover/selection/control surface.
inline constexpr int kRadiusHover = 2;
inline constexpr int kRadiusSmall = 4;
inline constexpr int kRadiusControl = 4;
inline constexpr int kRadiusChip = 14;
inline constexpr int kRadiusRound = 16;
inline constexpr int kSegmentPad = 3;
inline constexpr int kSegmentTextPad = 24;
inline constexpr int kSegmentMinHeight = 32;
inline constexpr int kSegmentTextVPad = 10;
// Segmented buttons (Local|Radio|YouTube tabs, Library|Explorer view switch):
// standard button corners, never a capsule/pill (UI §9 F6).
inline constexpr int kSegmentRadius = kRadiusControl;      // outer track 8
inline constexpr int kSegmentInnerRadius = kRadiusSmall;   // selected segment 6
} // namespace ui_metrics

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
    // Clearly stronger than the zebra band so hover always reads as its own
    // state, including when it lands on an alternating row.
    return blend_color(t.card, t.text, t.dark ? 0.15 : 0.12);
}
inline COLORREF style_selected_card(const Theme& t)
{
    return blend_color(t.card, t.text, t.dark ? 0.22 : 0.14);
}
inline COLORREF style_selected_focus_card(const Theme& t)
{
    return blend_color(t.card, t.text, t.dark ? 0.30 : 0.20);
}
inline COLORREF style_selected_side(const Theme& t)
{
    // Sidebar selected row: neutral gray like the main list selected rows.
    return blend_color(t.bg, t.text, t.dark ? 0.22 : 0.14);
}
inline COLORREF style_current_row(const Theme& t)
{
    return blend_color(t.card, t.accent, t.dark ? 0.11 : 0.07);
}
inline COLORREF style_current_side(const Theme& t)
{
    // Sidebar playing row: subtle accent tint like the main list current row.
    return blend_color(t.bg, t.accent, t.dark ? 0.11 : 0.07);
}
inline COLORREF style_alt_row(const Theme& t)
{
    // Zebra banding: a gentle step from the card surface toward the page
    // background. Stays lighter than the hover tint in light mode and
    // darker than the card in dark mode so hover/selection stay distinct.
    return blend_color(t.card, t.bg, t.dark ? 0.8 : 1.0);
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
inline COLORREF style_disabled_glyph(const Theme& t)
{
    return blend_color(t.card, t.text2, 0.42);
}
inline COLORREF style_secondary_text(const Theme& t)
{
    return blend_color(t.text, t.text2, 0.35);
}
inline COLORREF style_header_hover(const Theme& t)
{
    return blend_color(style_header_bg(t), t.text, 0.07);
}
inline COLORREF style_crumb_hover(const Theme& t)
{
    return blend_color(t.card, t.text, t.dark ? 0.09 : 0.06);
}
inline COLORREF style_control_hover(const Theme& t)
{
    return blend_color(t.control, t.text, 0.10);
}
inline COLORREF style_accent_glow(const Theme& t, double intensity)
{
    return blend_color(t.bg, t.accent,
                       std::clamp(intensity * (t.dark ? 1.2 : 1.0), 0.0, 1.0));
}
inline COLORREF style_accent_glow_text(const Theme& t)
{
    return blend_color(t.text, t.accent, 0.72);
}
inline COLORREF style_volume_track(const Theme& t)
{
    return blend_color(t.bg, t.track, 0.55);
}
inline COLORREF style_thumb_drag(const Theme& t)
{
    return blend_color(t.track, t.text, 0.35);
}
inline COLORREF style_switch_knob(const Theme& t)
{
    return t.dark ? t.text : t.card;
}

// Resolved button fills for idle/hover/pressed states.
inline COLORREF style_primary_fill(const Theme& t, bool hot, bool down)
{
    return down ? style_accent_pressed(t) : (hot ? style_accent_hover(t) : t.accent);
}
inline COLORREF style_neutral_fill(const Theme& t, bool hot, bool down)
{
    return down ? style_press_fill(t) : (hot ? style_hover_fill(t) : t.control);
}
inline COLORREF style_toggle_text(const Theme& t, bool on)
{
    return on ? t.text : t.text2;
}
inline COLORREF style_toggle_icon(const Theme& t, bool on)
{
    return on ? t.accent : t.text2;
}

// Segmented pill control geometry helpers. `s` scales logical pixels to device px.
template <typename ScaleFn>
inline int segmented_control_height(const ScaleFn& s, int max_text_height)
{
    int height = std::max(s(ui_metrics::kSegmentMinHeight),
                          max_text_height + s(ui_metrics::kSegmentTextVPad));
    // Even height keeps `center - height / 2` symmetric (no half-pixel drop)
    // and gives the pill and its inner segment integer concentric radii.
    return height + (height & 1);
}
template <typename ScaleFn>
inline int segmented_control_width(const ScaleFn& s, int text_width, int min_logical_width)
{
    return std::max(text_width + s(ui_metrics::kSegmentTextPad), s(min_logical_width));
}

// Compact icon toggles (transport/tray shuffle, repeat, queue, speaker) use a
// circular fill so their active/hover/pressed state matches the round
// play/pause and pill prev/next controls they sit beside.
inline int compact_toggle_radius(const RECT& r)
{
    const int w = static_cast<int>(r.right - r.left);
    const int h = static_cast<int>(r.bottom - r.top);
    return std::max(0, std::min(w, h) / 2);
}

// Horizontal slider helpers: fraction (0..1) from a client x over `track`, and
// the matching x position for a fraction.
inline double slider_fraction_at(int x, const RECT& track)
{
    const int width = std::max(1, static_cast<int>(track.right - track.left));
    return std::clamp(static_cast<double>(x - track.left) / static_cast<double>(width), 0.0, 1.0);
}
inline int slider_x_for_fraction(const RECT& track, double frac)
{
    const int width = static_cast<int>(track.right - track.left);
    return track.left + static_cast<int>(std::lround(std::clamp(frac, 0.0, 1.0) * width));
}

// Snaps a value to the nearest multiple of `step`, clamped to [min_value, max_value].
inline int snap_step(int value, int step, int min_value, int max_value)
{
    const int clamped = std::clamp(value, min_value, max_value);
    if (step <= 0)
        return clamped;
    const int snapped =
        static_cast<int>(std::lround(static_cast<double>(clamped) / static_cast<double>(step))) *
        step;
    return std::clamp(snapped, min_value, max_value);
}

struct SegmentButton {
    RECT rect{};
    const wchar_t* label = nullptr;
    bool active = false;
    int id = 0;
};

// Two-segment button (Library|Explorer, YouTube Songs|Playlists) with accent
// active segment and hover/press states. Corners use the standard button
// radii (8 outer track / 6 inner segment, UI §9 F6), never a capsule pill.
inline void paint_segmented_control(Canvas& canvas, const Theme& theme, const UiFont& font,
                                    const RECT& outer, const SegmentButton& first,
                                    const SegmentButton& second, int hover_id, int pressed_id,
                                    bool neutral_active = false)
{
    if (outer.right <= outer.left)
        return;
    canvas.boxed(outer.left, outer.top, outer.right, outer.bottom,
                 canvas.s(ui_metrics::kSegmentRadius), theme.control, theme.border);
    const int pad = std::max(1, canvas.s(ui_metrics::kSegmentPad));
    const int inner_r = canvas.s(ui_metrics::kSegmentInnerRadius);
    auto draw_segment = [&](const SegmentButton& segment) {
        RECT sr = segment.rect;
        InflateRect(&sr, -pad, -pad);
        const bool hot = hover_id == segment.id;
        const bool down = hot && pressed_id == segment.id;
        const wchar_t* label = segment.label ? segment.label : L"";
        if (segment.active && neutral_active) {
            // View-switch style: soft gray selected fill, dark text,
            // no accent (navigation switches keep the accent fill).
            const COLORREF fill = down ? style_press_fill(theme)
                                       : (hot ? style_hover_card(theme)
                                              : style_selected_card(theme));
            canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, fill);
            canvas.text(font, label, sr, DT_CENTER, theme.text);
        } else if (segment.active) {
            const COLORREF fill = down ? style_accent_pressed(theme)
                                       : (hot ? style_accent_hover(theme) : theme.accent);
            canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, fill);
            canvas.text(font, label, sr, DT_CENTER, theme.on_accent);
        } else {
            if (hot)
                canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r,
                                  style_hover_fill(theme));
            canvas.text(font, label, sr, DT_CENTER, hot ? theme.text : theme.text2);
        }
    };
    draw_segment(first);
    draw_segment(second);
}

// Accent primary button (e.g. Add Folder): accent fill, on_accent label.
inline void paint_primary_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                                 const RECT& rect, const std::wstring& label, bool hot, bool down,
                                 int radius)
{
    canvas.round_fill(rect.left, rect.top, rect.right, rect.bottom, radius,
                      style_primary_fill(theme, hot, down));
    canvas.text(font, label, rect, DT_CENTER, theme.on_accent);
}

// Neutral bordered button (e.g. Rescan): control fill with border, text label.
inline void paint_neutral_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                                 const RECT& rect, const std::wstring& label, bool hot, bool down,
                                 int radius)
{
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, radius,
                 style_neutral_fill(theme, hot, down), theme.border);
    canvas.text(font, label, rect, DT_CENTER, theme.text);
}

// Neutral boxed toggle button shape (e.g. Music Folders): selected state uses
// chip-style selected fill and accent edge.
inline void paint_toggle_button(Canvas& canvas, const Theme& theme, const RECT& rect, bool on,
                                bool hot, bool down, int radius)
{
    const COLORREF fill = down ? style_press_fill(theme)
                              : hot ? style_hover_fill(theme)
                                    : on ? style_selected_card(theme) : theme.control;
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, radius, fill,
                 on ? theme.accent : theme.border);
}

// Ghost icon button (search clear, options gear, explorer Up): optional
// hover/pressed fill without border or idle fill.
inline void paint_ghost_icon_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                                    const RECT& rect, const wchar_t* glyph_text, bool hot, bool down,
                                    bool enabled, int radius, bool control_hover = false)
{
    if (!enabled)
        hot = false;
    if (hot) {
        const COLORREF fill = down ? style_press_fill(theme)
                                   : (control_hover ? style_control_hover(theme)
                                                    : style_hover_fill(theme));
        canvas.round_fill(rect.left, rect.top, rect.right, rect.bottom, radius, fill);
    }
    const COLORREF fg = enabled ? (hot ? theme.text : theme.text2) : style_disabled_glyph(theme);
    canvas.text(font, glyph_text, rect, DT_CENTER, fg);
}

// Pill toggle switch: accent track when on and enabled, Theme track otherwise,
// knob derived from Theme tokens.
inline void paint_switch(Canvas& canvas, const Theme& theme, const RECT& rect, bool on,
                         bool enabled)
{
    const COLORREF track = on && enabled ? theme.accent : theme.track;
    const COLORREF border = on && enabled ? theme.accent : theme.border;
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, (rect.bottom - rect.top) / 2,
                 track, border);
    const int cy = (rect.top + rect.bottom) / 2;
    const int knob_r = (rect.bottom - rect.top) * 3 / 10;
    const int cx = on && enabled ? rect.right - (rect.bottom - rect.top) / 2
                                 : rect.left + (rect.bottom - rect.top) / 2;
    canvas.fill_circle(cx, cy, knob_r, style_switch_knob(theme));
}

// Rounded checkbox: accent fill with check glyph when checked, control fill with
// border when empty.
inline void paint_checkbox(Canvas& canvas, const Theme& theme, const UiFont& icon_font,
                           const RECT& box, bool checked, int radius)
{
    if (checked) {
        canvas.round_fill(box.left, box.top, box.right, box.bottom, radius, theme.accent);
        canvas.text(icon_font, glyph::kCheck, box, DT_CENTER, theme.on_accent);
    } else {
        canvas.boxed(box.left, box.top, box.right, box.bottom, radius, theme.control,
                     theme.border);
    }
}

// Input frame (EDIT container): control fill with border, accent ring on focus.
inline void paint_edit_frame(Canvas& canvas, const Theme& theme, const RECT& frame, bool focused,
                             int radius)
{
    const int thickness = focused ? std::max(1, canvas.s(2)) : 1;
    canvas.ring(frame.left, frame.top, frame.right, frame.bottom, radius, thickness,
                focused ? theme.accent : theme.border, theme.control);
}

// Horizontal slider: rounded track, accent fill up to `frac` (0..1), circular
// knob (accent ring with background centre) and optional 25/50/75 tick marks.
// `track` is the thin bar rect; callers centre it on their layout line.
inline void paint_slider(Canvas& canvas, const Theme& theme, const RECT& track, double frac,
                         bool enabled, bool hot, bool ticks)
{
    const int l = static_cast<int>(track.left);
    const int r = static_cast<int>(track.right);
    if (r <= l)
        return;
    const int cy = static_cast<int>(track.top + track.bottom) / 2;
    const int half = std::max(1, static_cast<int>(track.bottom - track.top) / 2);
    const double clamped = std::clamp(frac, 0.0, 1.0);
    const int mid = slider_x_for_fraction(track, clamped);
    if (ticks) {
        const int tick_half = std::max(1, canvas.s(1));
        for (int pct : { 25, 50, 75 }) {
            const int tx = l + static_cast<int>(std::lround(pct / 100.0 * (r - l)));
            canvas.round_fill(tx - tick_half, cy + canvas.s(6), tx + tick_half, cy + canvas.s(9),
                              tick_half, style_disabled(theme));
        }
    }
    canvas.round_fill(l, cy - half, r, cy + half, half,
                      enabled ? theme.track : style_volume_track(theme));
    if (!enabled)
        return;
    if (mid > l)
        canvas.round_fill(l, cy - half, mid, cy + half, half, theme.accent);
    const int outer = hot ? canvas.s(8) : canvas.s(7);
    const int inner = canvas.s(3);
    canvas.fill_circle(mid, cy, outer, theme.accent);
    canvas.fill_circle(mid, cy, inner, theme.bg);
}
