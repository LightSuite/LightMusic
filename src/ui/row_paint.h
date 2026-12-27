#pragma once

#include <string>

#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

// Shared row/section painting for the virtual lists (TrackList,
// PlaylistSidebar). Each row paints exactly one background tint using the
// priority selected > current > hover > alternate, plus the current-row accent
// tick; section headers share the same background/border/accent bar/label.

struct RowPaintState {
    bool selected = false;
    bool focused = false;
    bool current = false;
    bool hover = false;
    bool alternate = false;
};

inline void paint_row_background(Canvas& canvas, const Theme& theme, int left, int top, int right,
                                 int bottom, const RowPaintState& state, bool always_fill = false)
{
    COLORREF fill = theme.card;
    bool has_fill = false;
    if (state.selected) {
        fill = state.focused ? style_selected_focus_card(theme) : style_selected_card(theme);
        has_fill = true;
    } else if (state.current) {
        fill = style_current_row(theme);
        has_fill = true;
    } else if (state.hover) {
        fill = style_hover_card(theme);
        has_fill = true;
    } else if (state.alternate) {
        fill = style_alt_row(theme);
        has_fill = true;
    }
    if (has_fill || always_fill) {
        canvas.round_fill(left, top + canvas.s(1), right, bottom - canvas.s(1), canvas.s(6),
                          fill);
    }
    if (state.current) {
        canvas.fill_rect(left + canvas.s(3), top + canvas.s(6), left + canvas.s(3) + canvas.s(2),
                         bottom - canvas.s(6), theme.accent);
    }
}

inline void paint_section_header(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                                 int left, int top, int right, int bottom, const std::wstring& label)
{
    // Section headers are just a subtle band + top border; the accent rail is
    // reserved exclusively for the playing row so the two never read as the
    // same marker. The label aligns with the row artwork/text inset.
    canvas.fill_rect(left, top + canvas.s(1), right, bottom - canvas.s(1), style_header_bg(theme));
    canvas.fill_rect(left, top + canvas.s(1), right, top + canvas.s(2), theme.border);
    RECT lr{ left + canvas.s(14), top, right - canvas.s(8), bottom };
    // Section header label in the native system accent: album/artist/
    // folder headers read as hierarchy anchors over their rows.
    canvas.text(fonts.small_strong, label, lr, DT_LEFT | DT_END_ELLIPSIS, theme.accent);
}
