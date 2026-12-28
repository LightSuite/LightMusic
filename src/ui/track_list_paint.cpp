#include "track_list.h"
#include "track_list_internal.h"

#include <algorithm>
#include <cstdio>
#include <cwchar>

#include "format.h"
#include "row_paint.h"
#include "scrollbar.h"

namespace {

const bool kColumnRight[COL_COUNT] = {
    true, false, false, false, true, false, true, true, false
};

} // namespace

void TrackList::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                      const TrackRowModel& model, int sort_column, bool sort_desc,
                      int hover_column, bool /*playing*/, const TrackListEmptyState& empty,
                      const ExplorerRowModel* explorer,
                      const CollectionListRowModel* collection_list) const
{
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    const int pad = canvas.s(6);
    const RECT header = header_rect();
    const RECT rows = rows_rect();
    const bool exp = explorer_mode_;
    const int ncols = exp ? kExplorerColumnCount : COL_COUNT;

    // Column header.
    canvas.fill_rect(header.left, header.top, header.right, header.bottom,
                     style_header_bg(theme));
    canvas.fill_rect(header.left, header.bottom - 1, header.right, header.bottom, theme.border);
    const RECT content_clip{ bounds_.left, bounds_.top,
                             std::max<int>(bounds_.left, static_cast<int>(bounds_.right) - gutter_),
                             bounds_.bottom };
    auto clip_for_column = [&](int) { return content_clip; };
    auto clip_scrollable_right = [&]() { return content_clip; };
    canvas.set_clip_rect(content_clip);

    const int sorted_ui =
        exp ? ((sort_column >= 0 && sort_column < COL_COUNT) ? sort_column : -1)
            : track_ui_column_for_sort(sort_column);
    for (int c = 0; c < ncols; ++c) {
        if (!column_visible(c))
            continue;
        const RECT col = columns_[c];
        if (col.right <= col.left)
            continue;
        canvas.set_clip_rect(clip_for_column(c));
        const bool sortable =
            list_mode_ ? false
                             : (exp ? (c != COL_NUMBER) : track_sort_column_for_ui(c) >= 0);
        if (hover_column == c && sortable) {
            canvas.round_fill(col.left + canvas.s(2), header.top + canvas.s(3),
                              col.right - canvas.s(2), header.bottom - canvas.s(3), canvas.s(5),
                              blend_color(style_header_bg(theme), theme.text, 0.07));
        }
        RECT tr{ col.left + pad, header.top, col.right - pad, header.bottom };
        if (tr.right - tr.left < canvas.s(8))
            continue;
        const bool sorted = (c == sorted_ui);
        const COLORREF color = sorted ? theme.text : theme.text2;
        const std::wstring list_title =
            list_mode_ && collection_list && c == COL_TITLE
                ? collection_list->list_header()
                : std::wstring();
        const std::wstring& label =
            !list_title.empty()
                ? list_title
                : track_list_internal_column_label(c, exp, radio_mode_, youtube_mode_);
        const bool right_aligned = kColumnRight[c];
        const SIZE label_size = canvas.text_size(fonts.column, label);
        const int chev_w = canvas.s(12);
        const int chev_gap = canvas.s(2);
        const wchar_t* chevron = sort_desc ? glyph::kChevronDown : glyph::kChevronUp;
        const bool fits = (tr.right - tr.left) > label_size.cx + chev_w + chev_gap;

        if (right_aligned)
            canvas.text(fonts.column, label, tr, DT_RIGHT | DT_END_ELLIPSIS, color);
        else
            canvas.text(fonts.column, label, tr, DT_LEFT | DT_END_ELLIPSIS, color);

        if (sorted && fits) {
            RECT gr;
            if (right_aligned) {
                const int label_left = tr.right - label_size.cx;
                gr = RECT{ label_left - chev_gap - chev_w, header.top, label_left - chev_gap,
                           header.bottom };
            } else {
                const int label_right = tr.left + label_size.cx;
                gr = RECT{ label_right + chev_gap, header.top, label_right + chev_gap + chev_w,
                           header.bottom };
            }
            canvas.text(fonts.icons_small, chevron, gr, DT_CENTER, theme.accent);
        }
    }

    // Rows background.
    canvas.clear_clip_rect();
    canvas.fill_rect(rows.left, rows.top, rows.right, rows.bottom, theme.card);
    canvas.set_clip_rect(content_clip);

    const int count = empty.hide_rows ? 0 : static_cast<int>(model.row_count());
    if (count == 0) {
        canvas.clear_clip_rect();
        const int cy = (rows.top + rows.bottom) / 2;
        const int cx = (rows.left + rows.right - gutter_) / 2;
        const int half = (rows.right - gutter_ - rows.left) / 2 - canvas.s(16);
        if (!empty.title.empty()) {
            RECT tr{ cx - half, cy - canvas.s(46), cx + half, cy - canvas.s(20) };
            canvas.text(fonts.title, empty.title, tr, DT_CENTER | DT_END_ELLIPSIS, theme.text);
        }
        if (!empty.hint.empty()) {
            RECT hr{ cx - half, cy - canvas.s(16), cx + half, cy + canvas.s(10) };
            canvas.text(fonts.subtitle, empty.hint, hr, DT_CENTER | DT_END_ELLIPSIS, theme.text2);
        }
        return;
    }

    const int vis = visible_rows();
    const int total = total_rows(static_cast<size_t>(count));
    const int first = std::clamp(first_row_, 0, std::max(0, total - vis));

    // Drop pending artwork requests from previous scroll positions: only the
    // rows visible in this paint pass are queued (visible-first loading).
    // Purge only when the scroll position changed: purging on every paint
    // (e.g. each splitter-drag step) discards queued requests before the
    // decode workers can take them, starving visible thumbnails.
    if (first != artwork_first_row_) {
        artwork_first_row_ = first;
        artwork_.begin_paint();
    }
    artwork_.drain_results(); // once per paint, not per row (mutex)
    const int content_left = rows.left + canvas.s(4);
    const int content_right = rows.right - gutter_ - canvas.s(4);

    auto paint_row_bg = [&](int r, int y0, int y1, bool is_sel, bool is_focused,
                            bool is_current, bool is_hover) {
        RowPaintState state;
        state.selected = is_sel;
        state.focused = is_focused;
        state.current = is_current;
        state.hover = is_hover;
        state.alternate = (r & 1) != 0;
        paint_row_background(canvas, theme, content_left, y0, content_right, y1, state);
    };

    auto paint_like_button = [&](int r, bool row_hover) {
        const RECT b = like_button_rect(r);
        if (b.right <= b.left || b.bottom <= b.top)
            return;
        const bool liked = model.row_is_liked(static_cast<size_t>(r));
        if (!liked && !row_hover)
            return;
        const int radius = (b.bottom - b.top) / 2;
        if (liked) {
            const COLORREF fill = row_hover ? style_accent_hover(theme) : theme.accent;
            canvas.round_fill(b.left, b.top, b.right, b.bottom, radius, fill);
            RECT ir = b;
            ir.top += canvas.s(1);
            canvas.text(fonts.icons_small, glyph::kCheck, ir, DT_CENTER, theme.on_accent);
            return;
        }
        const COLORREF edge = blend_color(theme.card, theme.text, theme.dark ? 0.38 : 0.30);
        const COLORREF fill = blend_color(theme.card, theme.text, theme.dark ? 0.10 : 0.05);
        canvas.ring(b.left, b.top, b.right, b.bottom, radius, std::max(1, canvas.s(1)), edge,
                    fill);
        RECT ir = b;
        ir.top += canvas.s(1);
        canvas.text(fonts.icons_small, glyph::kAdd, ir, DT_CENTER, theme.text2);
    };

    // Scratch buffers reused across rows: no per-row heap churn.
    std::wstring scratch_title;
    wchar_t buf_duration[32];
    wchar_t buf_bitrate[32];
    wchar_t buf_size[32];
    wchar_t buf_ext[16];
    wchar_t buf_number[24];

    for (int d = first; d < total && d - first < vis; ++d) {
        const int y0 = rows.top + (d - first) * row_h_;
        const int y1 = y0 + row_h_;
        // Partial repaints (e.g. the 100 ms playing-row timer) only dirty one
        // row; skip rows outside the canvas clip entirely instead of paying
        // per-row model/artwork/text work that ends up clipped away.
        if (y1 <= canvas.origin_y() || y0 >= canvas.origin_y() + canvas.height())
            continue;
        int r = d;
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(d)];
            if (dr.header) {
                paint_section_header(canvas, theme, fonts, content_left, y0, content_right, y1,
                                     dr.label);
                continue;
            }
            r = dr.row;
        }
        const bool is_sel = is_selected(r);
        const bool is_focused = is_sel && r == focus_;
        const bool is_current = model.row_is_current(static_cast<size_t>(r));
        const bool is_hover = (r == hover_) && !marquee_active_;
        const bool dimmed = model.row_is_dimmed(static_cast<size_t>(r));
        canvas.set_clip_rect(content_clip);
        paint_row_bg(r, y0, y1, is_sel, is_focused, is_current, is_hover);

        // Explorer folders share the Library row layout: the same rounded tile
        // sits in the Title column with the folder name and a small subtitle,
        // keeping folder rows visually part of the Spotify-style list.
        if (exp && explorer) {
            const ExplorerEntry& entry = explorer->explorer_entry(static_cast<size_t>(r));
            if (entry.is_folder) {
                if (column_visible(COL_TITLE)) {
                    canvas.set_clip_rect(clip_for_column(COL_TITLE));
                    const RECT col = columns_[COL_TITLE];
                    const RECT tr{ col.left + pad, y0, col.right - pad, y1 };
                    const int art_sz =
                        std::min(canvas.s(34), std::max(canvas.s(16), (y1 - y0) - canvas.s(8)));
                    const int art_top = y0 + ((y1 - y0) - art_sz) / 2;
                    const RECT art_rect{ tr.left, art_top, tr.left + art_sz, art_top + art_sz };
                    if (tr.right - tr.left >= art_sz + canvas.s(16)) {
                        const COLORREF tile_fill =
                            blend_color(theme.card, theme.accent, theme.dark ? 0.22 : 0.14);
                        const COLORREF tile_edge =
                            blend_color(theme.card, theme.accent, theme.dark ? 0.40 : 0.30);
                        canvas.round_fill(art_rect.left, art_rect.top, art_rect.right,
                                          art_rect.bottom, canvas.s(4), tile_fill);
                        canvas.ring(art_rect.left, art_rect.top, art_rect.right, art_rect.bottom,
                                    canvas.s(4), std::max(1, canvas.s(1)), tile_edge, tile_fill);
                        RECT ir = art_rect;
                        canvas.text(fonts.icons, glyph::kFolder, ir, DT_CENTER, theme.accent);
                        const int text_left = art_rect.right + canvas.s(8);
                        const int mid = y0 + (y1 - y0) / 2;
                        RECT title_rect{ text_left, y0 + canvas.s(5), tr.right, mid + canvas.s(2) };
                        canvas.text(fonts.body_strong, entry.name, title_rect,
                                    DT_LEFT | DT_END_ELLIPSIS,
                                    is_current ? theme.accent : theme.text);
                        const std::wstring second =
                            explorer->explorer_top_level() ? entry.full_path : L"Folder";
                        if (!second.empty()) {
                            RECT sub_rect{ text_left, mid - canvas.s(1), tr.right, y1 - canvas.s(5) };
                            canvas.text(fonts.small, second, sub_rect,
                                        DT_LEFT | DT_END_ELLIPSIS, theme.text2);
                        }
                    }
                }
                const RECT chev = like_button_rect(r);
                if (chev.right > chev.left) {
                    RECT cr = chev;
                    cr.top += canvas.s(1);
                    canvas.set_clip_rect(clip_scrollable_right());
                    canvas.text(fonts.icons_small, glyph::kChevronRight, cr, DT_CENTER,
                                is_hover ? theme.accent : theme.text2);
                }
                continue;
            }
        }

        // Collection-list rows share the folder-row layout: 32px tile
        // (cover art or glyph), bold title, optional subtitle, and an
        // optional count at the right edge.
        if (list_mode_ && collection_list) {
            const CollectionEntry& entry =
                collection_list->list_entry(static_cast<size_t>(r));
            if (column_visible(COL_TITLE)) {
                canvas.set_clip_rect(clip_for_column(COL_TITLE));
                const RECT col = columns_[COL_TITLE];
                const RECT tr{ col.left + pad, y0, col.right - pad, y1 };
                const int art_sz =
                    std::min(canvas.s(32), std::max(canvas.s(16), (y1 - y0) - canvas.s(8)));
                const int art_top = y0 + ((y1 - y0) - art_sz) / 2;
                const RECT art_rect{ tr.left, art_top, tr.left + art_sz, art_top + art_sz };
                if (tr.right - tr.left >= art_sz + canvas.s(16)) {
                    bool drew_art = false;
                    if (!entry.art_path.empty())
                        drew_art = artwork_.paint(canvas, theme, entry.art_path, art_rect, 4);
                    if (!drew_art) {
                        const COLORREF tile_fill =
                            blend_color(theme.card, theme.accent, theme.dark ? 0.22 : 0.14);
                        const COLORREF tile_edge =
                            blend_color(theme.card, theme.accent, theme.dark ? 0.40 : 0.30);
                        canvas.round_fill(art_rect.left, art_rect.top, art_rect.right,
                                          art_rect.bottom, canvas.s(4), tile_fill);
                        canvas.ring(art_rect.left, art_rect.top, art_rect.right, art_rect.bottom,
                                    canvas.s(4), std::max(1, canvas.s(1)), tile_edge, tile_fill);
                        canvas.text(fonts.icons,
                                    entry.glyph ? entry.glyph : glyph::kMusicNote, art_rect,
                                    DT_CENTER, theme.accent);
                    }
                    const int text_left = art_rect.right + canvas.s(8);
                    const int count_w = entry.show_count ? canvas.s(64) : 0;
                    const int mid = y0 + (y1 - y0) / 2;
                    RECT title_rect{ text_left, y0 + canvas.s(5),
                                     tr.right - count_w, mid + canvas.s(2) };
                    canvas.text(fonts.body_strong, entry.title, title_rect,
                                DT_LEFT | DT_END_ELLIPSIS, theme.text);
                    if (!entry.subtitle.empty()) {
                        RECT sub_rect{ text_left, mid - canvas.s(1), tr.right - count_w,
                                       y1 - canvas.s(5) };
                        canvas.text(fonts.small, entry.subtitle, sub_rect,
                                    DT_LEFT | DT_END_ELLIPSIS, theme.text2);
                    }
                    if (entry.show_count) {
                        RECT count_rect{ tr.right - count_w, y0, tr.right, y1 };
                        canvas.text(fonts.small, std::to_wstring(entry.count), count_rect,
                                    DT_RIGHT, theme.text2);
                    }
                }
            }
            continue;
        }

        const Track& track = model.row_track(static_cast<size_t>(r));
        auto row_color = [&](COLORREF color) {
            return dimmed ? style_disabled(theme) : color;
        };

        for (int c = 0; c < COL_COUNT; ++c) {
            if (!column_visible(c))
                continue;
            const RECT col = columns_[c];
            if (col.right - col.left < canvas.s(10))
                continue;
            RECT tr{ col.left + pad, y0, col.right - pad, y1 };
            canvas.set_clip_rect(clip_for_column(c));

            switch (c) {
            case COL_NUMBER: {
                swprintf(buf_number, 24, L"%d", model.row_number(static_cast<size_t>(r)));
                if (is_current) { // bars also in pause (phase frozen: static)
                    // Bars and number share the cell side by side: bars at the
                    // left pad, number right-aligned in the remaining space
                    // after a fixed gap. relayout() reserves enough width for
                    // both (see the COL_NUMBER minimum there), so neither is
                    // ever dropped or overlapped.
                    const int bar = canvas.s(2);
                    const int gap = canvas.s(2);
                    const int bars_w = bar * 3 + gap * 2;
                    const int x0 = col.left + pad;
                    const int cy = (y0 + y1) / 2;
                    const int bottom = cy + canvas.s(6);
                    static const int kBarHeights[8] = { 5, 9, 6, 11, 4, 8, 10, 5 };
                    for (int i = 0; i < 3; ++i) {
                        const int h = canvas.s(kBarHeights[(playing_phase_ + i * 3) % 8]);
                        canvas.round_fill(x0 + i * (bar + gap), bottom - h,
                                          x0 + i * (bar + gap) + bar, bottom, canvas.s(1),
                                          row_color(theme.accent));
                    }
                    // Number starts after a fixed gap past the bars, clamped
                    // so right-alignment can never push it back into the
                    // bars when the column is squeezed; left alignment then
                    // overflows right (into the title pad) instead of left.
                    const int num_w = text_measure(fonts.small, buf_number).cx;
                    RECT nr = tr;
                    nr.left = std::max<LONG>(x0 + bars_w + canvas.s(6),
                                             std::min<LONG>(tr.right, tr.right - num_w));
                    canvas.text(fonts.small, buf_number, nr, DT_LEFT, row_color(theme.text2));
                } else {
                    canvas.text(fonts.small, buf_number, tr, DT_RIGHT, row_color(theme.text2));
                }
                break;
            }
            case COL_TITLE: {
                scratch_title = track_display_title(track);
                const int art_sz =
                    std::min(canvas.s(34), std::max(canvas.s(16), (y1 - y0) - canvas.s(8)));
                RECT art_rect{ col.left + pad, y0 + ((y1 - y0) - art_sz) / 2,
                               col.left + pad + art_sz, y0 + ((y1 - y0) - art_sz) / 2 + art_sz };
                const std::wstring art_path = model.row_artwork_path(static_cast<size_t>(r));
                const bool drew_art =
                    !art_path.empty() &&
                    artwork_.paint(canvas, theme, art_path, art_rect, 4);
                if (!drew_art) {
                    canvas.round_fill(art_rect.left, art_rect.top, art_rect.right,
                                      art_rect.bottom, canvas.s(4),
                                      blend_color(theme.card, theme.bg, 0.6));
                    canvas.ring(art_rect.left, art_rect.top, art_rect.right, art_rect.bottom,
                                canvas.s(4), 1, theme.border,
                                blend_color(theme.card, theme.bg, 0.6));
                    RECT ir = art_rect;
                    canvas.text(fonts.icons, glyph::kMusicNote, ir, DT_CENTER,
                                row_color(theme.text2));
                }
                const int text_left = art_rect.right + canvas.s(8);
                if (text_left < col.right - pad) {
                    if (radio_mode_) {
                        // Radio rows show the format only in its column:
                        // no subtitle under the station name.
                        RECT title_rect{ text_left, y0, col.right - pad, y1 };
                        canvas.text(fonts.body_strong, scratch_title, title_rect,
                                    DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER,
                                    row_color(is_current ? theme.accent : theme.text));
                    } else {
                        const int mid = y0 + (y1 - y0) / 2;
                        RECT title_rect{ text_left, y0 + canvas.s(5), col.right - pad,
                                         mid + canvas.s(2) };
                        canvas.text(fonts.body_strong, scratch_title, title_rect,
                                    DT_LEFT | DT_END_ELLIPSIS,
                                    row_color(is_current ? theme.accent : theme.text));
                        const std::wstring second = track_display_artist(track);
                        if (!second.empty()) {
                            RECT artist_rect{ text_left, mid - canvas.s(1), col.right - pad,
                                              y1 - canvas.s(5) };
                            canvas.text(fonts.small, second, artist_rect,
                                        DT_LEFT | DT_END_ELLIPSIS, row_color(theme.text2));
                        }
                    }
                }
                break;
            }
            case COL_ARTIST: {
                if (track.artist.empty())
                    canvas.text(fonts.body, track_display_artist(track), tr,
                                DT_LEFT | DT_END_ELLIPSIS, row_color(theme.text2));
                else
                    canvas.text(fonts.body, track.artist, tr, DT_LEFT | DT_END_ELLIPSIS,
                                row_color(is_current ? theme.text
                                                     : blend_color(theme.text, theme.text2, 0.35)));
                break;
            }
            case COL_ALBUM: {
                canvas.text(fonts.time, track_display_album(track), tr,
                            DT_LEFT | DT_END_ELLIPSIS, row_color(theme.text2));
                break;
            }
            case COL_DURATION: {
                format_duration_buf(track.duration_sec, buf_duration, 32);
                canvas.text(fonts.time, buf_duration, tr, DT_RIGHT, row_color(theme.text2));
                break;
            }
            case COL_FORMAT: {
                format_extension_upper_buf(track.format_ext, track.path, buf_ext, 16);
                canvas.text(fonts.small_strong, buf_ext, tr, DT_LEFT, row_color(theme.text2));
                break;
            }
            case COL_BITRATE: {
                format_bitrate_buf(track.bitrate_kbps, buf_bitrate, 32);
                canvas.text(fonts.small, buf_bitrate, tr, DT_RIGHT, row_color(theme.text2));
                break;
            }
            case COL_SIZE: {
                format_file_size_buf(track.file_size, buf_size, 32);
                canvas.text(fonts.small, buf_size, tr, DT_RIGHT, row_color(theme.text2));
                break;
            }
            case COL_PATH: {
                canvas.text(fonts.small, track.path, tr, DT_LEFT | DT_END_ELLIPSIS,
                            row_color(theme.text2));
                break;
            }
            default:
                break;
            }
        }
        canvas.set_clip_rect(clip_scrollable_right());
        paint_like_button(r, is_hover);
        canvas.set_clip_rect(content_clip);
    }

    canvas.clear_clip_rect();

    // Scrollbar thumb.
    const scrollbar::Layout sb_layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
    const scrollbar::Metrics sb_metrics =
        scrollbar::row_metrics(total_rows(model.row_count()), visible_rows(), first_row_);
    scrollbar::paint(canvas, theme, sb_layout, sb_metrics, scrollbar_hot_, scrollbar_drag_);

    // Horizontal scrollbar: subtle track + thumb, only when columns overflow.
    if (need_hscroll()) {
        const RECT th = hscroll_thumb_rect();
        if (th.right > th.left && th.bottom > th.top) {
            const int track_right = std::max<int>(th.left, static_cast<int>(rows.right) - gutter_);
            canvas.round_fill(rows.left, th.top, track_right, th.bottom, canvas.s(2),
                              blend_color(theme.card, theme.track, 0.55));
            COLORREF color = theme.track;
            if (hscroll_drag_)
                color = theme.accent;
            else if (hscroll_hot_)
                color = blend_color(theme.track, theme.text, 0.35);
            canvas.round_fill(th.left, th.top, th.right, th.bottom, canvas.s(2), color);
        }
    }

    // Rubber-band selection marquee, clipped to the rows area. Border only:
    // rows inside the marquee already draw their single selection tint, so a
    // translucent fill here would double-colour the intersection.
    if (marquee_active_) {
        const RECT clip = rows_content_rect();
        const int l = std::max(marquee_rect_.left, clip.left);
        const int t = std::max(marquee_rect_.top, clip.top);
        const int r = std::min(marquee_rect_.right, clip.right);
        const int b = std::min(marquee_rect_.bottom, clip.bottom);
        if (r > l && b > t) {
            const int bw = std::max(1, canvas.s(1));
            canvas.fill_rect(l, t, r, t + bw, theme.accent);
            canvas.fill_rect(l, b - bw, r, b, theme.accent);
            canvas.fill_rect(l, t, l + bw, b, theme.accent);
            canvas.fill_rect(r - bw, t, r, b, theme.accent);
        }
    }
}
