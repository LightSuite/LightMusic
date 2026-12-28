#include "playlist_sidebar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "format.h"
#include "row_paint.h"
#include "scrollbar.h"
#include "text.h"

namespace {

void paint_queue_bars(Canvas& canvas, const Theme& theme, const RECT& area, int phase)
{
    // Shared 3-bar indicator (row_paint.h): sidebar marker and queue rows
    // use the exact same glyph.
    paint_eq_bars(canvas, theme, area, phase);
}

// Add-to-queue glyph: list lines with an arrow, intentionally distinct from
// the transport panel's queue glyph. Drawn in a 20x20 logical box inside the
// button rect so the ink stays 20px logical (canvas.s scales with DPI).
void paint_add_to_queue_icon(Canvas& canvas, COLORREF color, const RECT& button)
{
    const int size = std::min(canvas.s(20), static_cast<int>(
                                               std::min(button.right - button.left,
                                                        button.bottom - button.top)));
    if (size <= 0)
        return;
    const int left = (button.left + button.right - size) / 2;
    const int top = (button.top + button.bottom - size) / 2;
    auto X = [&](int logical) { return left + MulDiv(logical, size, 20); };
    auto Y = [&](int logical) { return top + MulDiv(logical, size, 20); };
    const int stroke = std::max(1, MulDiv(2, size, 20));
    auto hline = [&](int x0, int x1, int y) {
        canvas.fill_rect(X(x0), Y(y) - stroke / 2, X(x1), Y(y) + stroke / 2 + (stroke & 1),
                         color);
    };
    hline(1, 11, 4);
    hline(1, 7, 10);
    hline(1, 11, 16);
    hline(8, 16, 10);
    // Arrow head pointing right at x=14..19.
    for (int dy = -4; dy <= 4; ++dy) {
        const int len = 4 - std::abs(dy);
        canvas.fill_rect(X(15), Y(10 + dy) - stroke / 2, X(15 + len + 1),
                         Y(10 + dy) + stroke / 2 + (stroke & 1), color);
    }
}

} // namespace

void PlaylistSidebar::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                            const QueueRowModel& model, bool clear_hover, bool clear_pressed,
                            bool /*playing*/, int playing_phase, bool action_hover,
                            bool action_pressed, int autoplay_flash_index,
                            double autoplay_flash_strength) const
{
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    autoplay_switch_rect_ = RECT{};
    autoplay_header_rect_ = RECT{};
    auto S = [&canvas](int v) { return canvas.s(v); };
    const bool narrow = false;
    const RECT header = header_rect();
    const RECT rows = rows_rect();

    // Shell: background, border, header and card rows area.
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right, bounds_.bottom, theme.bg);
    if (!full_mode_) {
        canvas.fill_rect(bounds_.left, bounds_.top, bounds_.left + std::max(1, S(1)),
                         bounds_.bottom, theme.border);
        canvas.fill_rect(header.left + 1, header.top, header.right, header.bottom, theme.bg);
        canvas.fill_rect(header.left + 1, header.bottom - 1, header.right, header.bottom,
                         theme.border);
        canvas.fill_rect(rows.left + 1, rows.top, rows.right, rows.bottom, theme.card);
    } else {
        canvas.fill_rect(header.left, header.top, header.right, header.bottom, theme.bg);
        canvas.fill_rect(header.left, header.bottom - 1, header.right, header.bottom, theme.border);
        if (columns_rect_.right > columns_rect_.left) {
            canvas.fill_rect(columns_rect_.left, columns_rect_.top, columns_rect_.right,
                             columns_rect_.bottom, style_header_bg(theme));
            canvas.fill_rect(columns_rect_.left, columns_rect_.bottom - 1, columns_rect_.right,
                             columns_rect_.bottom, theme.border);
            static const wchar_t* const kLabels[FCOL_COUNT] = {
                L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format"
            };
            for (int c = 0; c < FCOL_COUNT; ++c) {
                RECT tr = full_cols_[c];
                if (tr.right <= tr.left)
                    continue;
                const bool sorted = (c == sort_column_);
                UINT fmt = DT_LEFT | DT_END_ELLIPSIS;
                if (c == FCOL_NUMBER) {
                    tr.right -= S(8);
                    fmt = DT_RIGHT;
                } else if (c == FCOL_DURATION) {
                    tr.right -= S(8);
                    fmt = DT_RIGHT;
                } else {
                    tr.left += S(8);
                }
                if (sorted) {
                    const int chev_w = S(14);
                    RECT gr{ std::max(tr.left, tr.right - chev_w), tr.top, tr.right, tr.bottom };
                    tr.right = std::max(tr.left, tr.right - chev_w);
                    canvas.text(fonts.icons_small, sort_desc_ ? glyph::kChevronDown
                                                             : glyph::kChevronUp,
                                gr, DT_CENTER, theme.accent);
                }
                canvas.text(fonts.column, kLabels[c], tr, fmt,
                            sorted ? theme.text : theme.text2);
            }
        }
        canvas.fill_rect(rows.left, rows.top, rows.right, rows.bottom, theme.card);
    }

    const int count = static_cast<int>(model.queue_size());
    const int autoplay_n = static_cast<int>(model.autoplay_size());
    const int current = model.queue_current_index();
    double queue_duration = 0.0;
    for (int i = 0; i < count; ++i) {
        if (const Track* track = model.queue_track(static_cast<size_t>(i)))
            queue_duration += std::max(0.0, track->duration_sec);
    }

    // Header: small uppercase title, count, Clear text button.
    {
        const int left = header.left + S(full_mode_ ? 16 : 14);
        const int meta_right =
            header_action_rect_.right > header_action_rect_.left ? header_action_rect_.left
                                                                 : clear_rect_.left;
        // Queue context name as the header title (playlist/group name);
        // generic "Queue" label only for untitled contexts (both modes).
        // Counts (tracks · recommended) sit on a second line as a subtitle.
        const std::wstring header_label =
            narrow ? std::wstring(L"Queue")
                   : (!queue_title_.empty() ? queue_title_ : std::wstring(L"Queue"));
        const SIZE title_sz = canvas.text_size(fonts.section, header_label);
        const int text_right = std::max(left + S(20), meta_right - S(8));
        RECT tr{ left, header.top,
                 std::min(left + static_cast<int>(title_sz.cx) + S(4), text_right),
                 header.bottom };
        title_rect_ = tr;
        const int mid = (header.top + header.bottom) / 2;
        RECT label_r{ left, narrow ? header.top : header.top + S(5), text_right,
                      narrow ? header.bottom : mid + S(2) };
        canvas.text(fonts.section, header_label, label_r, DT_LEFT | DT_END_ELLIPSIS,
                    theme.accent);

        std::wstring count_text;
        if (!narrow) {
            count_text =
                format_number(static_cast<uint64_t>(count)) + (count == 1 ? L" track" : L" tracks");
            if (count > 0)
                count_text += L" \u00B7 " + format_total_duration(queue_duration);
            if (autoplay_n > 0)
                count_text += L" \u00B7 " + format_number(static_cast<uint64_t>(autoplay_n)) +
                              L" recommended";
        }
        RECT sr = narrow ? RECT{} : RECT{ left, mid, text_right, header.bottom - S(5) };
        subtitle_rect_ = sr;
        subtitle_text_ = count_text;
        if (!narrow && sr.right - sr.left > S(28))
            canvas.text(fonts.small, count_text, sr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);

        if (header_action_rect_.right > header_action_rect_.left) {
            paint_neutral_button(canvas, theme, fonts.button, header_action_rect_,
                                 header_action_label_, action_hover, action_pressed, S(8));
        }

        const bool enabled = count > 0 || autoplay_n > 0;
        const COLORREF fill = !enabled ? theme.bg
                              : clear_pressed ? style_press_fill(theme)
                              : clear_hover ? style_hover_fill(theme)
                                            : theme.bg;
        if (enabled && (clear_pressed || clear_hover)) {
            canvas.round_fill(clear_rect_.left, clear_rect_.top, clear_rect_.right,
                              clear_rect_.bottom, S(6), fill);
        }
        canvas.text(fonts.button, L"Clear", clear_rect_, DT_CENTER,
                    enabled ? (clear_hover ? theme.text : theme.accent) : style_disabled(theme));
    }

    if (count == 0 && autoplay_n == 0 && model.pending_queue_size() == 0) {
        if (full_mode_) {
            const int cx = (rows.left + rows.right) / 2;
            const int cy = (rows.top + rows.bottom) / 2;
            const int half = std::max<int>(0, (rows.right - rows.left) / 2 - S(24));
            RECT tr{ cx - half, cy - S(48), cx + half, cy - S(20) };
            canvas.text(fonts.title, L"Queue is empty", tr, DT_CENTER | DT_END_ELLIPSIS,
                        theme.text);
            RECT h1{ cx - half, cy - S(8), cx + half, cy + S(12) };
            canvas.text(fonts.subtitle, L"Drop audio files or folders", h1,
                        DT_CENTER | DT_END_ELLIPSIS, theme.text2);
            RECT h2{ cx - half, cy + S(12), cx + half, cy + S(32) };
            canvas.text(fonts.subtitle, L"here to play.", h2, DT_CENTER | DT_END_ELLIPSIS,
                        theme.text2);
            return;
        }
        const int cx = (rows.left + 1 + rows.right - gutter_) / 2;
        const int cy = (rows.top + rows.bottom) / 2;
        const int half = std::max<int>(0, (rows.right - gutter_ - rows.left) / 2 - S(14));
        RECT tr{ cx - half, cy - S(42), cx + half, cy - S(18) };
        canvas.text(fonts.body_strong, L"Playlist is empty", tr, DT_CENTER | DT_END_ELLIPSIS,
                    theme.text);
        if (!narrow) {
            RECT h1{ cx - half, cy - S(10), cx + half, cy + S(10) };
            canvas.text(fonts.small, L"Double-click a track or right-click >", h1,
                        DT_CENTER | DT_END_ELLIPSIS, theme.text2);
            RECT h2{ cx - half, cy + S(10), cx + half, cy + S(30) };
            canvas.text(fonts.small, L"Add to Queue", h2, DT_CENTER | DT_END_ELLIPSIS,
                        theme.text2);
        }
        return;
    }

    const int total = total_rows(static_cast<size_t>(count));
    const int first = std::clamp(first_row_, 0, max_first_row(static_cast<size_t>(count)));
    // Full-width queue matches the library row rail inset (4 px) so the
    // section-header/current-row accent bars sit outside the # cell instead of
    // colliding with the equalizer bars.
    const int content_left = rows.left + S(full_mode_ ? 4 : 6);
    const int content_right = rows.right - gutter_ - S(4);
    const int pad = S(8);

    std::wstring scratch_title;
    wchar_t buf_number[24];
    wchar_t buf_ext[16];

    auto paint_action_button = [&](const RECT& b, bool hovered, bool saved, bool add_to_queue) {
        if (b.right <= b.left || b.bottom <= b.top)
            return;
        if (hovered)
            canvas.round_fill(b.left, b.top, b.right, b.bottom, S(ui_metrics::kRadiusSmall),
                              style_selected_focus_card(theme));
        // Same 20px circular mark style/size as the main track list's Liked
        // widget (accent circle + check; ring circle + plus/queue-add).
        const int sz =
            std::max(1, static_cast<int>(std::lround(20.0 * font_scale_ * dpi_ / 96.0)));
        const int cx = (b.left + b.right) / 2;
        const int cy = (b.top + b.bottom) / 2;
        const RECT mark{ cx - sz / 2, cy - sz / 2, cx + sz / 2, cy + sz / 2 };
        if (saved) {
            const COLORREF fill = hovered ? style_accent_hover(theme) : theme.accent;
            canvas.round_fill(mark.left, mark.top, mark.right, mark.bottom,
                              std::max(1, sz / 2), fill);
            RECT ir = mark;
            ir.top += canvas.s(1);
            canvas.text(fonts.icons_small, glyph::kCheck, ir, DT_CENTER, theme.on_accent);
        } else {
            const COLORREF edge =
                blend_color(theme.card, theme.text, theme.dark ? 0.38 : 0.30);
            const COLORREF fill =
                blend_color(theme.card, theme.text, theme.dark ? 0.10 : 0.05);
            canvas.ring(mark.left, mark.top, mark.right, mark.bottom, std::max(1, sz / 2),
                        std::max(1, canvas.s(1)), edge, fill);
            if (add_to_queue) {
                const int inset = std::max(2, MulDiv(5, sz, 20));
                const RECT icon{ mark.left + inset, mark.top + inset,
                                 mark.right - inset, mark.bottom - inset };
                paint_add_to_queue_icon(canvas, hovered ? theme.text : theme.text2, icon);
            } else {
                RECT ir = mark;
                ir.top += canvas.s(1);
                canvas.text(fonts.icons_small, glyph::kAdd, ir, DT_CENTER, theme.text2);
            }
        }
    };

    int y = static_cast<int>(rows.top);
    for (int d = first; d < total && y < rows.bottom; ++d) {
        const int y0 = y;
        const int y1 = y0 + row_height_at(d);
        y = y1;
        // Partial repaints (playing-row timer) dirty one row; skip rows
        // outside the canvas clip instead of paying per-row work for them.
        if (y1 <= canvas.origin_y() || y0 >= canvas.origin_y() + canvas.height())
            continue;
        int r = d;
        bool pending_row = false;
        int pending_index = -1;
        bool autoplay_row = false;
        int autoplay_index = -1;
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(d)];
            if (dr.autoplay_header) {
                const bool on = model.autoplay_enabled();
                canvas.fill_rect(content_left, y0 + canvas.s(1), content_right,
                                 y1 - canvas.s(1), style_header_bg(theme));
                canvas.fill_rect(content_left, y0 + canvas.s(1), content_right,
                                 y0 + canvas.s(2), theme.border);
                const int sw_w = S(38);
                const int sw_h = S(20);
                const int sw_right = content_right - S(8);
                const int sw_cy = (y0 + y1) / 2;
                autoplay_switch_rect_ = RECT{ sw_right - sw_w, sw_cy - sw_h / 2, sw_right,
                                              sw_cy + sw_h / 2 };
                autoplay_header_rect_ = RECT{ content_left, y0, content_right, y1 };
                // 32x32 accent-soft tile with a large accent infinity; gray
                // when autoplay is off.
                const int box_sz = S(32);
                const int box_left = content_left + S(6);
                const int box_top = y0 + (static_cast<int>(y1 - y0) - box_sz) / 2;
                const RECT box{ box_left, box_top, box_left + box_sz, box_top + box_sz };
                canvas.round_fill(box.left, box.top, box.right, box.bottom, S(8),
                                  on ? style_chip_bg(theme) : style_selected_card(theme));
                canvas.text(fonts.hero, L"\u221E", box, DT_CENTER,
                            on ? theme.accent : theme.text2);
                const bool collapsed = model.autoplay_collapsed();
                const int mid = (y0 + y1) / 2;
                const RECT chev{ autoplay_switch_rect_.left - S(17), mid - S(9),
                                 autoplay_switch_rect_.left - S(5), mid + S(9) };
                canvas.text(fonts.icons_small,
                            collapsed ? glyph::kChevronRight : glyph::kChevronDown,
                            chev, DT_CENTER, theme.text2);
                const int text_left = box.right + S(6);
                const int text_right = chev.left - S(2);
                RECT tr{ text_left, y0 + S(8), text_right, mid + S(3) };
                RECT sr{ text_left, mid - S(1), text_right, y1 - S(7) };
                if (!narrow && tr.right > tr.left) {
                    canvas.text(fonts.body_strong, L"Recommended for you", tr,
                                DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text);
                    canvas.text(fonts.small,
                                on ? L"Plays when your queue ends" : L"Autoplay is off", sr,
                                DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text2);
                }
                paint_switch(canvas, theme, autoplay_switch_rect_, on, true);
                continue;
            }
            if (dr.header) {
                paint_section_header(canvas, theme, fonts, content_left, y0, content_right, y1,
                                     dr.label);
                continue;
            }
            r = dr.queue_index;
            pending_row = dr.pending_index >= 0;
            pending_index = dr.pending_index;
            autoplay_row = dr.autoplay_index >= 0;
            autoplay_index = dr.autoplay_index;
        }
        const Track* track =
            autoplay_row
                ? model.autoplay_track(static_cast<size_t>(autoplay_index))
                : pending_row
                      ? model.pending_queue_track(static_cast<size_t>(pending_index))
                      : model.queue_track(static_cast<size_t>(r));
        if (!track)
            continue;
        const bool is_sel = autoplay_row ? (autoplay_index == selected_autoplay_)
                                         : (!pending_row && (r == selected_));
        const bool is_current = !autoplay_row && !pending_row && (r == current);
        const bool is_hover = autoplay_row ? (autoplay_index == hover_autoplay_)
                                           : (!pending_row && (r == hover_));
        // Pending rows continue the numbering after the live queue;
        // autoplay rows carry the infinity marker instead of a number.
        const int display_number =
            autoplay_row
                ? -1
                : pending_row ? static_cast<int>(model.queue_size()) + pending_index + 1
                              : r + 1;
        const COLORREF title_color =
            is_current ? theme.accent : (autoplay_row ? theme.text2 : theme.text);

        RowPaintState row_state;
        row_state.selected = is_sel;
        row_state.current = is_current;
        row_state.hover = is_hover;
        row_state.alternate =
            autoplay_row ? false : (pending_row ? ((d & 1) != 0) : ((r & 1) != 0));
        paint_row_background(canvas, theme, content_left, y0, content_right, y1, row_state,
                             full_mode_);
        if (autoplay_row && autoplay_flash_index == autoplay_index &&
            autoplay_flash_strength > 0.0) {
            const double k = std::clamp(autoplay_flash_strength, 0.0, 1.0);
            const COLORREF glow = blend_color(theme.card, theme.accent, 0.30 * k);
            canvas.round_fill(content_left, y0 + canvas.s(1), content_right,
                              y1 - canvas.s(1), canvas.s(6), glow);
        }

        scratch_title = track_display_title(*track);
        const std::wstring* title = &scratch_title;
        const std::wstring display_artist = track_queue_subtitle(*track);
        const std::wstring display_album = track_queue_album(*track);
        const std::wstring display_duration = track_queue_duration_text(*track);

        auto col_rect = [&](int column) {
            RECT rr = full_cols_[column];
            rr.top = y0;
            rr.bottom = y1;
            return rr;
        };

        if (full_mode_) {
            auto col_visible = [&](int c) {
                const RECT rr = col_rect(c);
                return rr.right - rr.left > S(4);
            };
            if (col_visible(FCOL_NUMBER) && !autoplay_row) {
                RECT nr = col_rect(FCOL_NUMBER);
                swprintf(buf_number, 24, L"%d", display_number);
                if (is_current) { // bars also in pause (phase frozen: static)
                    // Bars and number share the cell: bars in a fixed left
                    // strip, number after a fixed gap. The number start is
                    // clamped past the bars so right-alignment in a squeezed
                    // column can never push it back into them.
                    RECT bar_area{ nr.left + S(6), y0, nr.left + S(24), y1 };
                    paint_queue_bars(canvas, theme, bar_area, playing_phase);
                    const int num_w = text_measure(fonts.small, buf_number).cx;
                    const int right_edge = nr.right - S(6);
                    nr.left = std::max<LONG>(bar_area.right + S(4),
                                             std::min<LONG>(right_edge, right_edge - num_w));
                    nr.right = right_edge;
                    canvas.text(fonts.small, buf_number, nr, DT_LEFT, theme.text2);
                } else {
                    nr.right -= S(6);
                    canvas.text(fonts.small, buf_number, nr, DT_RIGHT, theme.text2);
                }
            }
            if (col_visible(FCOL_TITLE)) {
                RECT tr = col_rect(FCOL_TITLE);
                tr.left += S(8);
                tr.right -= S(8);
                if (tr.right > tr.left) {
                    if (display_artist.empty()) {
                        // No subtitle: the title takes the full row height,
                        // vertically centered.
                        RECT title_rect{ tr.left, y0 + S(5), tr.right, y1 - S(5) };
                        canvas.text(fonts.body_strong, *title, title_rect,
                                    DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER,
                                    title_color);
                    } else {
                        const int mid = y0 + (y1 - y0) / 2;
                        RECT title_rect{ tr.left, y0 + S(5), tr.right, mid + S(2) };
                        RECT artist_rect{ tr.left, mid - S(1), tr.right, y1 - S(5) };
                        canvas.text(fonts.body_strong, *title, title_rect,
                                    DT_LEFT | DT_END_ELLIPSIS,
                                    title_color);
                        canvas.text(fonts.small, display_artist, artist_rect,
                                    DT_LEFT | DT_END_ELLIPSIS, theme.text2);
                    }
                }
            }
            if (col_visible(FCOL_ARTIST)) {
                RECT ar = col_rect(FCOL_ARTIST);
                ar.left += S(8);
                canvas.text(fonts.small, display_artist, ar, DT_LEFT | DT_END_ELLIPSIS,
                            theme.text2);
            }
            if (col_visible(FCOL_ALBUM)) {
                RECT alr = col_rect(FCOL_ALBUM);
                alr.left += S(8);
                canvas.text(fonts.small, display_album, alr, DT_LEFT | DT_END_ELLIPSIS,
                            theme.text2);
            }
            if (col_visible(FCOL_FORMAT)) {
                format_extension_upper_buf(track->format_ext, track->path, buf_ext, 16);
                RECT fr = col_rect(FCOL_FORMAT);
                fr.left += S(8);
                canvas.text(fonts.small, buf_ext, fr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
            }
            if (col_visible(FCOL_DURATION)) {
                RECT dr = col_rect(FCOL_DURATION);
                dr.right -= S(8);
                canvas.text(fonts.small, display_duration, dr, DT_RIGHT, theme.text2);
            }
            const bool liked =
                autoplay_row
                    ? model.autoplay_row_is_liked(static_cast<size_t>(autoplay_index))
                    : (!pending_row && model.queue_row_is_liked(static_cast<size_t>(r)));
            const int action_row = autoplay_row ? autoplay_index : r;
            const bool save_hover = hover_action_ == ActionButton::Save &&
                                    hover_action_autoplay_ == autoplay_row &&
                                    hover_action_row_ == action_row;
            const bool add_hover = hover_action_ == ActionButton::AddToQueue &&
                                   hover_action_autoplay_ && autoplay_row &&
                                   hover_action_row_ == autoplay_index;
            if (liked || is_hover)
                paint_action_button(display_like_rect(d, model), save_hover, liked, false);
            if (autoplay_row && is_hover)
                paint_action_button(display_add_rect(d, model), add_hover, false, true);
            continue;
        }

        // Narrow sidebar: position, title + artist, duration.
        const int num_left = content_left + pad;
        const int num_w = S(42);
        RECT nr{ num_left, y0, num_left + num_w, y1 };
        if (!autoplay_row) {
            swprintf(buf_number, 24, L"%d", display_number);
            if (is_current) { // bars also in pause (phase frozen: static)
                // Bars in a fixed left strip; number start clamped past the bars
                // so alignment can never push it back into them.
                RECT bar_area{ num_left, y0, num_left + S(18), y1 };
                paint_queue_bars(canvas, theme, bar_area, playing_phase);
                const int num_w = text_measure(fonts.small, buf_number).cx;
                nr.left = std::max<LONG>(bar_area.right + S(4),
                                         std::min<LONG>(nr.right, nr.right - num_w));
                canvas.text(fonts.small, buf_number, nr, DT_LEFT, theme.text2);
            } else {
                canvas.text(fonts.small, buf_number, nr, DT_RIGHT, theme.text2);
            }
        }

        const int dur_w = S(40);
        const int dur_right = content_right - pad;
        RECT dr{ dur_right - dur_w, y0, dur_right, y1 };
        const RECT action_col = display_action_column_rect(d, model);
        if (!narrow) {
            canvas.text(fonts.small, display_duration, dr, DT_RIGHT, theme.text2);
            const int mid_left = num_left + num_w + S(6);
            // Fixed 88px action column before Duration: both queue and
            // recommended rows clip the title at the same x.
            const int mid_right =
                (action_col.right > action_col.left ? action_col.left : dr.left) - S(4);
            const int mid_w = mid_right - mid_left;
            if (mid_w >= S(24)) {
                if (display_artist.empty()) {
                    // No subtitle: the title is vertically centered in the row.
                    RECT title_rect{ mid_left, y0 + S(4), mid_right, y1 - S(4) };
                    canvas.text(fonts.body_strong, *title, title_rect,
                                DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER,
                                title_color);
                } else {
                    const int mid = y0 + (y1 - y0) / 2;
                    RECT title_rect{ mid_left, y0 + S(4), mid_right, mid + S(2) };
                    canvas.text(fonts.body_strong, *title, title_rect,
                                DT_LEFT | DT_END_ELLIPSIS, title_color);
                    RECT artist_rect{ mid_left, mid - S(1), mid_right, y1 - S(4) };
                    canvas.text(fonts.small, display_artist, artist_rect,
                                DT_LEFT | DT_END_ELLIPSIS, theme.text2);
                }
            }
        } else if (autoplay_row) {
            // Narrow queue: no title/artist/duration; keep an icon marker
            // (queue rows keep their number / playing bars at the left).
            const int icon_right = action_col.right > action_col.left ? action_col.left
                                                                       : content_right;
            RECT gr{ content_left, y0, std::max<LONG>(content_left, icon_right), y1 };
            canvas.text(fonts.icons_large, glyph::kMusicNote, gr, DT_CENTER,
                        is_hover ? theme.text : theme.text2);
        }
        const bool liked =
            autoplay_row
                ? model.autoplay_row_is_liked(static_cast<size_t>(autoplay_index))
                : (!pending_row && model.queue_row_is_liked(static_cast<size_t>(r)));
        const int action_row = autoplay_row ? autoplay_index : r;
        const bool save_hover = hover_action_ == ActionButton::Save &&
                                hover_action_autoplay_ == autoplay_row &&
                                hover_action_row_ == action_row;
        const bool add_hover = hover_action_ == ActionButton::AddToQueue &&
                               hover_action_autoplay_ && autoplay_row &&
                               hover_action_row_ == autoplay_index;
        if (liked || is_hover)
            paint_action_button(display_like_rect(d, model), save_hover, liked, false);
        if (autoplay_row && is_hover)
            paint_action_button(display_add_rect(d, model), add_hover, false, true);
    }

    // Drag-reorder insertion line.
    if (drag_active_ && drag_drop_index_ >= 0) {
        int display_pos = total;
        if (drag_drop_index_ >= count) {
            display_pos = total;
        } else if (!display_rows_.empty()) {
            display_pos = display_index_for_queue(drag_drop_index_);
        } else {
            display_pos = drag_drop_index_;
        }
        const int line_y = row_top_at(display_pos);
        if (line_y >= rows.top && line_y <= rows.bottom) {
            const int lo = static_cast<int>(rows.top) + 1;
            const int hi = std::max(lo, static_cast<int>(rows.bottom) - 1);
            const int ly = std::clamp(line_y, lo, hi);
            const int half = std::max(1, S(1));
            canvas.fill_rect(content_left, ly - half, content_right, ly + half, theme.accent);
        }
    }

    // Scrollbar thumb.
    const scrollbar::Layout sb_layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
    const scrollbar::Metrics sb_metrics =
        scrollbar::row_metrics(total_rows(model.queue_size()), visible_rows(), first_row_);
    scrollbar::paint(canvas, theme, sb_layout, sb_metrics, scrollbar_hot_, scrollbar_drag_);
}
