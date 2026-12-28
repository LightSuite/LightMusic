#pragma once
#include <algorithm>
#include <string>
#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

// Shared row/section painting for the virtual lists (TrackList, PlaylistSidebar):
// one background tint by priority (selected > current > hover > alternate), the
// current-row accent tick, shared section headers, and transport glyph helpers.

struct RowPaintState { bool selected = false, focused = false, current = false, hover = false, alternate = false; };

inline void paint_row_background(Canvas& canvas, const Theme& theme, int left, int top, int right,
                                 int bottom, const RowPaintState& state, bool always_fill = false) {
    COLORREF fill = theme.card;
    bool has_fill = true;
    if (state.selected) fill = state.focused ? style_selected_focus_card(theme) : style_selected_card(theme);
    else if (state.current) fill = style_current_row(theme);
    else if (state.hover) fill = style_hover_card(theme);
    else if (state.alternate) fill = style_alt_row(theme);
    else has_fill = false;
    if (has_fill || always_fill)
        canvas.round_fill(left, top + canvas.s(1), right, bottom - canvas.s(1), canvas.s(6), fill);
    if (state.current)
        canvas.fill_rect(left + canvas.s(3), top + canvas.s(6), left + canvas.s(3) + canvas.s(2),
                         bottom - canvas.s(6), theme.accent);
}

// Three accent equalizer bars (2px wide, 2px gap, shared 8-step height table)
// centered in `area`; `phase` advances only while Playing (UI §2/§9).
inline void paint_eq_bars(Canvas& canvas, const Theme& theme, const RECT& area, int phase) {
    const int cx = (area.left + area.right) / 2, cy = (area.top + area.bottom) / 2;
    static const int kBarHeights[8] = { 5, 9, 6, 11, 4, 8, 10, 5 };
    const int bar = canvas.s(2), gap = canvas.s(2), total = bar * 3 + gap * 2;
    const int x0 = cx - total / 2, bottom = cy + canvas.s(6);
    for (int i = 0; i < 3; ++i) {
        const int h = canvas.s(kBarHeights[(phase + i * 3) % 8]), x = x0 + i * (bar + gap);
        canvas.round_fill(x, bottom - h, x + bar, bottom, canvas.s(1), theme.accent);
    }
}

inline void paint_section_header(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                                 int left, int top, int right, int bottom, const std::wstring& label) {
    // Subtle band + top border; the accent rail stays reserved for the playing row.
    canvas.fill_rect(left, top + canvas.s(1), right, bottom - canvas.s(1), style_header_bg(theme));
    canvas.fill_rect(left, top + canvas.s(1), right, top + canvas.s(2), theme.border);
    RECT lr{ left + canvas.s(14), top, right - canvas.s(8), bottom };
    canvas.text(fonts.small_strong, label, lr, DT_LEFT | DT_END_ELLIPSIS, theme.accent);
}

// Hover/pressed accent glow for a round transport glyph button; updates `fg`.
inline void paint_round_button_glow(Canvas& c, const Theme& theme, const RECT& r, bool hot, bool down, COLORREF& fg) {
    const int rr = (r.bottom - r.top) / 2;
    if (hot) {
        c.round_fill(r.left - c.s(2), r.top - c.s(2), r.right + c.s(2), r.bottom + c.s(2), rr + c.s(2), style_accent_glow(theme, 0.14));
        c.round_fill(r.left - c.s(1), r.top - c.s(1), r.right + c.s(1), r.bottom + c.s(1), rr + c.s(1), style_accent_glow(theme, 0.24));
        c.round_fill(r.left, r.top, r.right, r.bottom, rr, style_accent_glow(theme, 0.34));
        fg = style_accent_glow_text(theme);
    } else if (down) {
        c.round_fill(r.left - c.s(1), r.top - c.s(1), r.right + c.s(1), r.bottom + c.s(1), rr + c.s(1), style_accent_glow(theme, 0.18));
        c.round_fill(r.left, r.top, r.right, r.bottom, rr, style_accent_pressed(theme));
        fg = theme.on_accent;
    }
}

// Accent play/pause circle with multi-ring hover halo.
inline void paint_play_circle(Canvas& c, const Theme& theme, int cx, int cy, int radius, bool hot, bool down) {
    if (down) {
        c.fill_circle(cx, cy, radius + c.s(2), style_accent_glow(theme, 0.22));
        c.fill_circle(cx, cy, radius, style_accent_pressed(theme));
    } else if (hot) {
        c.fill_circle(cx, cy, radius + c.s(4), style_accent_glow(theme, 0.14));
        c.fill_circle(cx, cy, radius + c.s(2), style_accent_glow(theme, 0.26));
        c.fill_circle(cx, cy, radius, style_accent_hover(theme));
    } else {
        c.fill_circle(cx, cy, radius, theme.accent);
    }
}

// LIVE chip with accent dot + label; returns the badge rect for trailing content.
inline RECT paint_live_badge(Canvas& c, const Theme& theme, const UiFonts& fonts, const RECT& row) {
    const std::wstring label = L"LIVE";
    const SIZE label_size = c.text_size(fonts.small_strong, label);
    const int pad_x = c.s(7), dot = c.s(5), gap = c.s(5), badge_h = c.s(18);
    const int content_w = dot + gap + static_cast<int>(label_size.cx), cy = (row.top + row.bottom) / 2;
    const RECT badge{ row.left, cy - badge_h / 2, std::min<int>(row.right, row.left + content_w + pad_x * 2), cy - badge_h / 2 + badge_h };
    if (badge.right > badge.left) {
        c.round_fill(badge.left, badge.top, badge.right, badge.bottom, badge_h / 2, style_chip_bg(theme));
        c.fill_circle(badge.left + pad_x + dot / 2, cy, dot / 2, theme.accent);
        const int label_left = std::min(badge.right - pad_x, badge.left + pad_x + dot + gap);
        RECT label_rect{ label_left, badge.top - c.s(1), std::max<int>(label_left, badge.right - pad_x), badge.bottom - c.s(1) };
        c.text(fonts.small_strong, label, label_rect, DT_LEFT, theme.accent);
    }
    return badge;
}
