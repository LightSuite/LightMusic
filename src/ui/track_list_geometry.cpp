#include "track_list.h"
#include "track_list_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <string>

#include "format.h"
#include "scrollbar.h"

namespace {

// Fixed logical widths for the non-flexible columns; #, Duration, Format,
// Bitrate and Size stay readable while Title/Artist/Album/Path share the rest.
const int kFixedLogical[COL_COUNT] = { 48, 0, 0, 0, 58, 56, 72, 72, 0 };
// Flex shares: Title gets the bulk, Album next, Path last (Artist is hidden
// by default and shares the remaining space when enabled).
const int kFlexWeight[COL_COUNT] = { 0, 40, 18, 24, 0, 0, 0, 0, 20 };
// Minimum flex width (logical) the Title/Album/Path columns keep before the
// low-priority technical columns drop out of the narrow layout (persisted
// mask untouched).
constexpr int kMinFlexReadableLogical = 430;
const int kResponsiveDropOrder[] = { COL_SIZE, COL_BITRATE, COL_FORMAT };

} // namespace

void TrackList::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void TrackList::set_fonts(const UiFonts& fonts)
{
    // layout() calls this on every splitter/resize step; skip the copy of 16
    // font descriptors (16 wstring assignments) when nothing changed.
    const UiFont* mine[] = { &fonts_.wordmark, &fonts_.title,  &fonts_.hero,
                             &fonts_.subtitle,  &fonts_.section, &fonts_.body,
                             &fonts_.body_strong, &fonts_.small, &fonts_.small_strong,
                             &fonts_.button,    &fonts_.column,  &fonts_.icons,
                             &fonts_.icons_small, &fonts_.icons_large, &fonts_.icons_play,
                             &fonts_.time };
    const UiFont* next[] = { &fonts.wordmark, &fonts.title,  &fonts.hero,
                             &fonts.subtitle,  &fonts.section, &fonts.body,
                             &fonts.body_strong, &fonts.small, &fonts.small_strong,
                             &fonts.button,    &fonts.column,  &fonts.icons,
                             &fonts.icons_small, &fonts.icons_large, &fonts.icons_play,
                             &fonts.time };
    bool same = true;
    for (size_t i = 0; i < 16 && same; ++i)
        same = mine[i]->pixel_size == next[i]->pixel_size &&
               mine[i]->weight == next[i]->weight && mine[i]->face == next[i]->face;
    if (same)
        return;
    const double next_scale = ui_font_scale_from_fonts(fonts, dpi_);
    const bool pixels_changed = fonts_.body.pixel_size != fonts.body.pixel_size ||
                                fonts_.column.pixel_size != fonts.column.pixel_size;
    fonts_ = fonts;
    font_scale_ = next_scale;
    if (pixels_changed)
        relayout();
}

void TrackList::set_bounds(const RECT& bounds)
{
    if (bounds.left == bounds_.left && bounds.top == bounds_.top &&
        bounds.right == bounds_.right && bounds.bottom == bounds_.bottom)
        return;
    bounds_ = bounds;
    relayout();
}

void TrackList::set_visible_columns(uint32_t mask)
{
    mask &= kAllColumnsMask;
    if (mask == 0)
        mask = kAllColumnsMask;
    if (mask == visible_mask_)
        return;
    visible_mask_ = mask;
    relayout();
}

void TrackList::set_column_widths(const std::vector<int>& logical_widths)
{
    if (logical_widths == custom_widths_)
        return;
    custom_widths_.clear();
    custom_widths_.reserve(logical_widths.size());
    for (int value : logical_widths)
        custom_widths_.push_back(std::clamp(value, 20, 4000));
    relayout();
}

RECT TrackList::column_rect(int column) const
{
    if (column < 0 || column >= COL_COUNT)
        return RECT{};
    return columns_[column];
}

int TrackList::column_resize_target_at(POINT pt) const
{
    const RECT header = header_rect();
    if (pt.x < header.left || pt.x >= header.right || pt.y < header.top || pt.y >= header.bottom)
        return -1;
    const int ncols = explorer_mode_ ? kExplorerColumnCount : COL_COUNT;
    const int tol = std::max(2, MulDiv(3, dpi_, 96));
    for (int i = 0; i < ncols; ++i) {
        if (!column_visible(i) || columns_[i].right <= columns_[i].left)
            continue;
        if (std::abs(pt.x - columns_[i].right) <= tol)
            return i;
    }
    return -1;
}

void TrackList::begin_column_resize(int column)
{
    const int ncols = COL_COUNT;
    if (column < 0 || column >= ncols || static_cast<int>(custom_widths_.size()) == ncols)
        return;
    const double scale = static_cast<double>(dpi_) * font_scale_ / 96.0;
    if (scale <= 0.0)
        return;
    custom_widths_.assign(static_cast<size_t>(ncols), 0);
    for (int i = 0; i < ncols; ++i) {
        const RECT r = columns_[i];
        if (column_visible(i) && r.right > r.left) {
            custom_widths_[static_cast<size_t>(i)] =
                std::clamp(static_cast<int>(std::lround((r.right - r.left) / scale)), 20, 4000);
        } else {
            const int base = kFixedLogical[i] > 0 ? kFixedLogical[i] : 140;
            custom_widths_[static_cast<size_t>(i)] = base;
        }
    }
}

void TrackList::resize_column_to_px(int column, int pixel_width)
{
    const int ncols = explorer_mode_ ? kExplorerColumnCount : COL_COUNT;
    if (column < 0 || column >= ncols)
        return;
    begin_column_resize(column);
    if (static_cast<int>(custom_widths_.size()) != ncols)
        return;
    const double scale = static_cast<double>(dpi_) * font_scale_ / 96.0;
    if (scale <= 0.0)
        return;
    auto sy = [this](int logical) {
        return std::max(1, static_cast<int>(
                               std::lround(logical * font_scale_ * dpi_ / 96.0)));
    };
    // Same spacer relayout() inserts before the anchor column.
    const int like_anchor = column_visible(COL_DURATION) ? COL_DURATION
                            : column_visible(COL_FORMAT)   ? COL_FORMAT
                                                           : -1;
    const int like_spacer = like_anchor >= 0 ? like_spacer_px() : 0;
    (void)like_spacer;

    const int min_logical = 28;
    const int min_px = sy(min_logical);
    const int old_col_px = sy(custom_widths_[static_cast<size_t>(column)]);
    int new_col_px = std::max(min_px, pixel_width);
    int next_col = -1;
    for (int i = column + 1; i < ncols; ++i) {
        if (column_visible(i)) {
            next_col = i;
            break;
        }
    }
    if (next_col >= 0) {
        // Move the shared border: the next visible column absorbs the delta.
        const int next_px = sy(custom_widths_[static_cast<size_t>(next_col)]);
        int next_new_px = next_px - (new_col_px - old_col_px);
        if (next_new_px < min_px) {
            next_new_px = min_px;
            new_col_px = old_col_px + (next_px - min_px);
        }
        custom_widths_[static_cast<size_t>(next_col)] =
            std::clamp(static_cast<int>(std::lround(next_new_px / scale)), min_logical, 4000);
    }
    // Last visible column: free to grow/shrink; overflow scrolls horizontally.
    custom_widths_[static_cast<size_t>(column)] =
        std::clamp(static_cast<int>(std::lround(new_col_px / scale)), min_logical, 4000);
    relayout();
}

std::vector<int> TrackList::auto_fit_widths(const TrackRowModel& model,
                                            const ExplorerRowModel* explorer,
                                            const CollectionListRowModel* collection_list) const
{
    const bool exp = explorer_mode_;
    const int ncols = COL_COUNT;
    const double scale = static_cast<double>(dpi_) * font_scale_ / 96.0;
    const int pad = MulDiv(6, dpi_, 96);
    const int header_extra = MulDiv(16, dpi_, 96);
    int need[COL_COUNT] = {};

    auto grow_text = [&](int col, const UiFont& font, const std::wstring& text, int extra) {
        if (col < 0 || col >= ncols || text.empty() || font.pixel_size <= 0.0f)
            return;
        const int w = static_cast<int>(text_measure(font, text).cx) + 2 * pad + extra;
        need[col] = std::max(need[col], w);
    };

    for (int c = 0; c < ncols; ++c) {
        const wchar_t* label =
            track_list_internal_column_label(c, exp, radio_mode_, youtube_mode_).c_str();
        const bool sortable =
            list_mode_ ? false
                             : (exp ? (c != COL_NUMBER) : track_sort_column_for_ui(c) >= 0);
        grow_text(c, fonts_.column, label, header_extra + (sortable ? MulDiv(12, dpi_, 96) : 0));
    }
    const int art_extra = MulDiv(44, dpi_, 96);
    const size_t count = model.row_count();
    const size_t max_samples = 600;
    const size_t step = count > max_samples ? (count + max_samples - 1) / max_samples : 1;
    size_t sampled = 0;
    wchar_t buf[64];
    for (size_t r = 0; r < count && sampled < max_samples; r += step, ++sampled) {
        if (list_mode_ && collection_list) {
            grow_text(COL_TITLE, fonts_.body_strong,
                      collection_list->list_entry(r).title, art_extra);
            continue;
        }
        if (exp && explorer) {
            const ExplorerEntry& entry = explorer->explorer_entry(r);
            if (entry.is_folder) {
                grow_text(COL_TITLE, fonts_.body_strong, entry.name, art_extra);
                if (explorer->explorer_top_level())
                    grow_text(COL_TITLE, fonts_.small, entry.full_path, art_extra);
                continue;
            }
        }
        const Track& track = model.row_track(r);
        swprintf(buf, 64, L"%d", model.row_number(r));
        grow_text(COL_NUMBER, fonts_.small, buf, 0);
        grow_text(COL_TITLE, fonts_.body_strong, track_display_title(track), art_extra);
        grow_text(COL_ARTIST, fonts_.body, track_display_artist(track), 0);
        grow_text(COL_ALBUM, fonts_.time, track_display_album(track), 0);
        format_duration_buf(track.duration_sec, buf, 64);
        grow_text(COL_DURATION, fonts_.time, buf, 0);
        format_extension_upper_buf(track.format_ext, track.path, buf, 64);
        grow_text(COL_FORMAT, fonts_.small_strong, buf, 0);
        format_bitrate_buf(track.bitrate_kbps, buf, 64);
        grow_text(COL_BITRATE, fonts_.small, buf, 0);
        format_file_size_buf(track.file_size, buf, 64);
        grow_text(COL_SIZE, fonts_.small, buf, 0);
        grow_text(COL_PATH, fonts_.small, track.path, 0);
    }

    std::vector<int> widths(static_cast<size_t>(ncols), 80);
    for (int c = 0; c < ncols; ++c) {
        const int px = std::max(need[c], MulDiv(32, dpi_, 96));
        const int logical = scale > 0.0
                                ? static_cast<int>(std::ceil(static_cast<double>(px) / scale))
                                : px;
        widths[static_cast<size_t>(c)] = std::clamp(logical, 28, 4000);
    }
    return widths;
}

double TrackList::layout_scale() const
{
    return static_cast<double>(dpi_) * font_scale_ / 96.0;
}

int TrackList::like_size_px() const
{
    return std::max(1, static_cast<int>(std::lround(20.0 * layout_scale())));
}

int TrackList::like_gap_px() const
{
    return std::max(1, static_cast<int>(std::lround(8.0 * layout_scale())));
}

int TrackList::like_spacer_px() const
{
    // Spacer = box + gap from the same rounding so the anchor box's left edge
    // lands exactly on the previous column's right edge (never inside it).
    return like_size_px() + like_gap_px();
}

bool TrackList::column_visible(int column) const
{
    if (column < 0 || column >= COL_COUNT)
        return false;
    if ((compact_hidden_mask_ & (1u << static_cast<unsigned>(column))) != 0)
        return false;
    return column_base_visible(column);
}

bool TrackList::column_base_visible(int column) const
{
    if (list_mode_)
        return column == COL_TITLE;
    if (hide_playlist_column_ && column == COL_ALBUM &&
        (youtube_mode_ == 1 || youtube_mode_ == 3))
        return false;
    if (explorer_mode_ && explorer_folders_only_ &&
        (column == COL_ALBUM || column == COL_DURATION || column == COL_FORMAT ||
         column == COL_BITRATE || column == COL_SIZE))
        return false;
    if (youtube_mode_ == 1) {
        if (column < 0 || column > COL_DURATION)
            return false;
        const uint32_t mask = visible_mask_ & 0x1Fu;
        return ((mask != 0 ? mask : 0x1Fu) & (1u << static_cast<unsigned>(column))) != 0;
    }
    if (youtube_mode_ == 2) {
        if (column != COL_NUMBER && column != COL_TITLE && column != COL_ARTIST &&
            column != COL_PATH)
            return false;
        const uint32_t mask = visible_mask_ & 0x107u;
        return ((mask != 0 ? mask : 0x107u) & (1u << static_cast<unsigned>(column))) != 0;
    }
    if (youtube_mode_ == 3) {
        if (column != COL_NUMBER && column != COL_TITLE && column != COL_ARTIST &&
            column != COL_DURATION)
            return false;
        const uint32_t mask = visible_mask_ & 0x17u;
        return ((mask != 0 ? mask : 0x17u) & (1u << static_cast<unsigned>(column))) != 0;
    }
    if (radio_mode_) {
        if (column < 0 || column >= COL_COUNT)
            return false;
        const uint32_t allowed = 0x2Fu; // # Station Tags Country Format
        const uint32_t mask = visible_mask_ & allowed;
        return ((mask != 0 ? mask : 0x23u) & (1u << static_cast<unsigned>(column))) != 0;
    }
    if (column < 0 || column >= COL_COUNT)
        return false;
    return (visible_mask_ & (1u << static_cast<unsigned>(column))) != 0;
}

void TrackList::relayout()
{
    const double fs = font_scale_;
    auto sy = [this, fs](int logical) {
        return std::max(1, static_cast<int>(std::lround(logical * fs * dpi_ / 96.0)));
    };
    row_h_ = sy(kRowLogical);
    header_h_ = sy(kHeaderLogical);
    gutter_ = MulDiv(kGutterLogical, dpi_, 96);

    for (int i = 0; i < COL_COUNT; ++i)
        columns_[i] = RECT{};
    compact_hidden_mask_ = 0;

    // Fixed Liked-indicator anchor: a spacer (20px box + 8px gap, same
    // scale rounding as like_button_rect) sits immediately before Duration
    // (else Format; else no spacer and the indicator falls back to the right
    // edge). Columns share the remaining width; the spacer is inserted where
    // they are assigned.
    const int like_anchor = column_visible(COL_DURATION) ? COL_DURATION
                            : column_visible(COL_FORMAT)   ? COL_FORMAT
                                                           : -1;
    const int like_spacer = like_anchor >= 0 ? like_spacer_px() : 0;
    const int margin = MulDiv(12, dpi_, 96);
    const int view_left = bounds_.left;
    const int view_right = std::max<int>(view_left, static_cast<int>(bounds_.right) - gutter_);
    const int view_w = view_right - view_left;
    const int left = bounds_.left + margin;
    const int right = bounds_.right - gutter_ - margin;
    const int avail = right - left - like_spacer;
    if (avail <= 0)
        return;

    const int ncols = COL_COUNT;
    if (static_cast<int>(custom_widths_.size()) == ncols) {
        int widths[COL_COUNT] = {};
        long long total = 0;
        for (int i = 0; i < ncols; ++i) {
            if (!column_visible(i))
                continue;
            widths[i] = std::max(1, sy(custom_widths_[static_cast<size_t>(i)]));
            total += widths[i];
        }
        if (total <= 0)
            return;
        // Custom widths (auto-fit or manual resize) keep their natural size:
        // when the columns do not fit the pane they scroll horizontally
        // instead of being squeezed until the text overlaps.
        content_width_ = 2 * margin + like_spacer + static_cast<int>(total);
        scroll_x_ = std::clamp(scroll_x_, 0, std::max(0, content_width_ - view_w));
        // The playing row draws the equalizer bars and the track number side
        // by side in this cell; never let proportional shrinking (or a narrow
        // saved width) squeeze it below what paint needs. The minimum derives
        // from paint's own metrics: Canvas::s is DPI-only (MulDiv), while the
        // digit width uses the zoom-scaled small font. Using sy() here (zoom
        // included on the whole minimum) mismatched paint at zoom != 100.
        if (column_visible(COL_NUMBER)) {
            auto sc = [this](int logical) { return MulDiv(logical, dpi_, 96); };
            int min_number = sy(48);
            if (fonts_.small.pixel_size > 0.0f) {
                const int digits =
                    static_cast<int>(std::max<size_t>(mapped_rows_, 9999));
                const int num_w =
                    static_cast<int>(text_measure(fonts_.small, std::to_wstring(digits)).cx);
                min_number = sc(6) + sc(10) + sc(6) + num_w + sc(6);
            }
            if (widths[COL_NUMBER] < min_number) {
                int deficit = min_number - widths[COL_NUMBER];
                widths[COL_NUMBER] = min_number;
                for (int pass = 0; pass < 2 && deficit > 0; ++pass) {
                    const int donor_min = pass == 0 ? sy(28) : sy(20);
                    for (int i = COL_TITLE; i < ncols && deficit > 0; ++i) {
                        if (!column_visible(i) || i == COL_NUMBER)
                            continue;
                        const int take =
                            std::min(deficit, std::max(0, widths[i] - donor_min));
                        widths[i] -= take;
                        deficit -= take;
                    }
                }
            }
        }
        int x = left;
        for (int i = 0; i < ncols; ++i) {
            if (!column_visible(i))
                continue;
            if (i == like_anchor)
                x += like_spacer;
            // No frozen columns: every column scrolls together horizontally.
            const int draw_x = x - scroll_x_;
            columns_[i] = { draw_x, bounds_.top, draw_x + widths[i], bounds_.top + header_h_ };
            x += widths[i];
        }
        return;
    }

    content_width_ = view_w;
    scroll_x_ = 0;

    // Compact fixed widths when the pane is narrow (minimum window size) so
    // the flexible columns keep a readable share of the row.
    const bool compact = avail < static_cast<int>(640.0 * fs * dpi_ / 96.0);
    static const int kCompactFixed[COL_COUNT] = { 44, 0, 0, 0, 60, 48, 62, 60, 0 };

    auto base_fixed_for = [&](int i) -> int {
        return compact ? kCompactFixed[i] : kFixedLogical[i];
    };
    auto sample_for = [&](int i) -> const wchar_t* {
        switch (i) {
        case 0: return L"9999";
        case 4: return L"1:29:45";
        case 5: return L"FLAC";
        case 6: return L"1024 kbps";
        case 7: return L"32.2 MB";
        default: return nullptr;
        }
    };
    auto fixed_for = [&](int i) -> int {
        const int scaled = sy(base_fixed_for(i));
        const bool have_fonts = fonts_.column.pixel_size > 0.0f && fonts_.body.pixel_size > 0.0f;
        if (!have_fonts)
            return scaled;
        if (i == COL_NUMBER && fonts_.small.pixel_size > 0.0f) {
            // Paint metrics: pad + bars + gap + digits (small font, the one
            // actually painted) + pad, all in Canvas::s (DPI-only) units.
            auto sc = [this](int logical) { return MulDiv(logical, dpi_, 96); };
            const int digits = static_cast<int>(std::max<size_t>(mapped_rows_, 9999));
            const int num_w =
                static_cast<int>(text_measure(fonts_.small, std::to_wstring(digits)).cx);
            return std::max(scaled, sc(6) + sc(10) + sc(6) + num_w + sc(6));
        }
        int need = 0;
        const wchar_t* label =
            track_list_internal_column_label(i, false, radio_mode_, youtube_mode_).c_str();
        need = static_cast<int>(text_measure(fonts_.column, label).cx);
        if (const wchar_t* sample = sample_for(i)) {
            need = std::max(need, static_cast<int>(text_measure(fonts_.body, sample).cx));
        }
        // column_text_rect pads 6 px per side; keep 2 extra px of air.
        const int pad = MulDiv(14, dpi_, 96);
        return std::max(scaled, need + pad);
    };
    auto weight_for = [&](int i) -> int { return kFlexWeight[i]; };

    // Responsive column priority: when the pane is too narrow for all fixed
    // columns plus a readable Title/Album/Path share, low-priority technical
    // columns drop out of the layout in order (Size, Bitrate, Format) without
    // touching the persisted visibility mask. The anchor column (Duration,
    // else Format) never drops; radio/list modes keep their own column sets.
    if (!radio_mode_ && !list_mode_) {
        long fixed_total = 0;
        int flex_count = 0;
        for (int i = 0; i < ncols; ++i) {
            if (!column_visible(i))
                continue;
            if (weight_for(i) > 0)
                ++flex_count;
            else
                fixed_total += fixed_for(i);
        }
        const int min_flex = sy(kMinFlexReadableLogical);
        if (flex_count > 0) {
            for (int c : kResponsiveDropOrder) {
                if (avail - fixed_total >= min_flex)
                    break;
                if (!column_visible(c) || c == like_anchor)
                    continue;
                compact_hidden_mask_ |= (1u << static_cast<unsigned>(c));
                fixed_total -= fixed_for(c);
            }
        }
    }

    long fixed_total = 0;
    long weight_total = 0;
    int last_visible = -1;
    int last_flex_visible = -1;
    for (int i = 0; i < ncols; ++i) {
        if (!column_visible(i))
            continue;
        last_visible = i;
        if (weight_for(i) > 0) {
            weight_total += weight_for(i);
            last_flex_visible = i;
        } else {
            fixed_total += fixed_for(i);
        }
    }
    if (last_visible < 0)
        return;

    const int flex = std::max(0, avail - static_cast<int>(fixed_total));
    long used = 0;
    if (weight_total > 0) {
        for (int i = 0; i < ncols; ++i) {
            if (column_visible(i) && weight_for(i) > 0)
                used += flex * weight_for(i) / weight_total;
        }
    }
    const int remainder = weight_total > 0 ? flex - static_cast<int>(used) : 0;
    const int fixed_leftover = weight_total > 0 ? 0 : std::max(0, avail - static_cast<int>(fixed_total));

    int x = left - scroll_x_;
    for (int i = 0; i < ncols; ++i) {
        if (!column_visible(i))
            continue;
        if (i == like_anchor)
            x += like_spacer;
        int w;
        if (weight_total > 0 && weight_for(i) > 0) {
            w = flex * weight_for(i) / static_cast<int>(weight_total);
        } else {
            w = fixed_for(i);
        }
        if (i == last_flex_visible)
            w += remainder;
        if (weight_total == 0 && i == last_visible)
            w += fixed_leftover;
        columns_[i] = { x, bounds_.top, x + w, bounds_.top + header_h_ };
        x += w;
    }
}

RECT TrackList::header_rect() const
{
    return RECT{ bounds_.left, bounds_.top, bounds_.right, bounds_.top + header_h_ };
}

RECT TrackList::rows_rect() const
{
    return RECT{ bounds_.left, bounds_.top + header_h_, bounds_.right, bounds_.bottom };
}

RECT TrackList::rows_content_rect() const
{
    const RECT rows = rows_rect();
    return RECT{ rows.left, rows.top, std::max(rows.left, rows.right - gutter_), rows.bottom };
}

int TrackList::visible_rows() const
{
    const RECT rows = rows_rect();
    const int h = rows.bottom - rows.top;
    if (h <= 0 || row_h_ <= 0)
        return 0;
    return h / row_h_;
}

int TrackList::column_at_x(int x) const
{
    const int ncols = explorer_mode_ ? kExplorerColumnCount : COL_COUNT;
    for (int i = 0; i < ncols; ++i) {
        if (columns_[i].right > columns_[i].left && x >= columns_[i].left && x < columns_[i].right)
            return i;
    }
    return -1;
}

int TrackList::row_at_y(int y) const
{
    const RECT rows = rows_rect();
    if (y < rows.top || y >= rows.bottom || row_h_ <= 0)
        return -1;
    const int display = first_row_ + (y - rows.top) / row_h_;
    if (display_rows_.empty())
        return display;
    if (display < 0 || display >= static_cast<int>(display_rows_.size()))
        return -1;
    const DisplayRow& row = display_rows_[static_cast<size_t>(display)];
    return row.header ? -1 : row.row;
}

RECT TrackList::row_rect(int row) const
{
    const RECT rows = rows_rect();
    const int display = display_index_for_row(row);
    const int y = rows.top + (display - first_row_) * row_h_;
    return RECT{ bounds_.left, y, bounds_.right, y + row_h_ };
}

RECT TrackList::like_button_rect(int row) const
{
    const RECT rows = rows_rect();
    const int display = display_index_for_row(row);
    if (display < 0 || display < first_row_ || display >= first_row_ + visible_rows())
        return RECT{};
    const int y0 = rows.top + (display - first_row_) * row_h_;
    const int size = like_size_px();
    // Fixed anchor: 8px (scaled) left of the Duration column (else
    // Format). No anchor column visible -> right-edge fallback.
    const int anchor = column_visible(COL_DURATION) ? COL_DURATION
                       : column_visible(COL_FORMAT)   ? COL_FORMAT
                                                      : -1;
    int right;
    if (anchor >= 0 && columns_[anchor].right > columns_[anchor].left) {
        right = columns_[anchor].left - like_gap_px();
    } else {
        const int gutter_left = bounds_.right - gutter_;
        right = gutter_left - MulDiv(14, dpi_, 96);
    }
    const int left = right - size;
    const int top = y0 + (row_h_ - size) / 2;
    return RECT{ left, top, right, top + size };
}

int TrackList::like_button_row_at(POINT pt, size_t row_count) const
{
    const RECT rows = rows_rect();
    if (pt.y < rows.top || pt.y >= rows.bottom || pt.x < bounds_.left ||
        pt.x >= bounds_.right - gutter_) {
        return -1;
    }
    const int row = row_at_y(pt.y);
    if (row < 0 || row >= static_cast<int>(row_count))
        return -1;
    const RECT b = like_button_rect(row);
    if (pt.x >= b.left && pt.x < b.right && pt.y >= b.top && pt.y < b.bottom)
        return row;
    return -1;
}

TrackListHit TrackList::hit_test(POINT pt, size_t row_count) const
{
    TrackListHit hit;
    const RECT rows = rows_rect();
    if (pt.y < bounds_.top || pt.y >= bounds_.bottom || pt.x < bounds_.left ||
        pt.x >= bounds_.right)
        return hit;

    if (pt.y < rows.top) {
        const int column = column_at_x(pt.x);
        if (column >= 0) {
            hit.kind = TrackListHit::Header;
            hit.column = column;
        }
        return hit;
    }

    const int gutter_left = bounds_.right - gutter_;
    if (pt.x >= gutter_left) {
        const scrollbar::Layout layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
        const scrollbar::Metrics metrics =
            scrollbar::row_metrics(total_rows(row_count), visible_rows(), first_row_);
        int grab_offset = 0;
        const scrollbar::Hit sb = scrollbar::hit_test(layout, metrics, pt, &grab_offset);
        if (sb == scrollbar::Hit::Thumb) {
            hit.kind = TrackListHit::Scrollbar;
            hit.row = grab_offset;
        } else if (sb == scrollbar::Hit::Track) {
            hit.kind = TrackListHit::ScrollTrack;
            hit.row = pt.y;
        }
        return hit;
    }

    if (row_count > 0 && need_hscroll() && pt.y >= rows.bottom - MulDiv(12, dpi_, 96)) {
        const RECT th = hscroll_thumb_rect();
        if (pt.x >= th.left && pt.x < th.right && pt.y >= th.top && pt.y < th.bottom) {
            hit.kind = TrackListHit::HScrollbar;
            hit.row = pt.x - th.left;
        } else {
            hit.kind = TrackListHit::HScrollTrack;
            hit.row = pt.x;
        }
        return hit;
    }

    const int row = row_at_y(pt.y);
    if (row >= 0 && row < static_cast<int>(row_count)) {
        hit.kind = TrackListHit::Row;
        hit.row = row;
    }
    return hit;
}

bool TrackList::need_scrollbar(size_t row_count) const
{
    return scrollbar::need_scrollbar(
        scrollbar::row_metrics(total_rows(row_count), visible_rows(), first_row_));
}

RECT TrackList::scrollbar_thumb_rect(size_t row_count) const
{
    const RECT rows = rows_rect();
    const scrollbar::Layout layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
    const scrollbar::Metrics metrics =
        scrollbar::row_metrics(total_rows(row_count), visible_rows(), first_row_);
    return scrollbar::thumb_rect(layout, metrics);
}

int TrackList::scroll_from_thumb_top(int thumb_top, size_t row_count) const
{
    const RECT rows = rows_rect();
    const scrollbar::Layout layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
    const scrollbar::Metrics metrics =
        scrollbar::row_metrics(total_rows(row_count), visible_rows(), first_row_);
    return scrollbar::scroll_from_thumb_top(layout, metrics, thumb_top);
}

void TrackList::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
}

int TrackList::max_scroll_x() const
{
    const int view_w = std::max<int>(0, (static_cast<int>(bounds_.right) - gutter_) - bounds_.left);
    return std::max(0, content_width_ - view_w);
}

void TrackList::set_scroll_x(int x)
{
    x = std::clamp(x, 0, max_scroll_x());
    if (x == scroll_x_)
        return;
    scroll_x_ = x;
    relayout();
}

void TrackList::scroll_x_by(int delta)
{
    set_scroll_x(scroll_x_ + delta);
}

RECT TrackList::hscroll_thumb_rect() const
{
    const int max_x = max_scroll_x();
    if (max_x <= 0)
        return RECT{};
    const RECT rows = rows_rect();
    const int view_w = std::max<int>(0, (static_cast<int>(rows.right) - gutter_) - rows.left);
    if (view_w <= 0)
        return RECT{};
    const int total = std::max(1, content_width_);
    const int vis = std::max(1, std::min(view_w, total));
    const int min_thumb = MulDiv(28, dpi_, 96);
    int thumb_w = std::max(min_thumb,
                           static_cast<int>(static_cast<long long>(view_w) * vis / total));
    thumb_w = std::min(thumb_w, view_w);
    const int travel = view_w - thumb_w;
    const int left = rows.left +
                     (travel > 0 ? static_cast<int>(static_cast<long long>(travel) *
                                                    std::clamp(scroll_x_, 0, max_x) / max_x)
                                 : 0);
    const int thumb_h = std::max(1, MulDiv(4, dpi_, 96));
    const int bottom = rows.bottom - MulDiv(4, dpi_, 96);
    return RECT{ left, bottom - thumb_h, left + thumb_w, bottom };
}

int TrackList::scroll_x_from_drag(int start_scroll, int delta_px) const
{
    const int max_x = max_scroll_x();
    if (max_x <= 0)
        return 0;
    const RECT rows = rows_rect();
    const RECT th = hscroll_thumb_rect();
    const int view_w = std::max<int>(0, (static_cast<int>(rows.right) - gutter_) - rows.left);
    const int travel = view_w - (th.right - th.left);
    if (travel <= 0)
        return std::clamp(start_scroll, 0, max_x);
    const int next = start_scroll +
                     static_cast<int>(std::lround(static_cast<double>(delta_px) * max_x / travel));
    return std::clamp(next, 0, max_x);
}

void TrackList::set_hscroll_active(bool hot, bool dragging)
{
    hscroll_hot_ = hot;
    hscroll_drag_ = dragging;
}

RECT TrackList::empty_action_rect() const
{
    const RECT rows = rows_rect();
    const int cy = (rows.top + rows.bottom) / 2;
    const int width = MulDiv(128, dpi_, 96);
    const int height = MulDiv(32, dpi_, 96);
    const int cx = (rows.left + rows.right - gutter_) / 2;
    return RECT{ cx - width / 2, cy + MulDiv(24, dpi_, 96), cx + width / 2,
                 cy + MulDiv(24, dpi_, 96) + height };
}
