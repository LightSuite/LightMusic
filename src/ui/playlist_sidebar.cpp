#include "playlist_sidebar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>

#include "format.h"
#include "row_paint.h"
#include "scrollbar.h"
#include "sections.h"
#include "text.h"

namespace {

void paint_queue_bars(Canvas& canvas, const Theme& theme, const RECT& area, int phase)
{
    // Shared 3-bar indicator (row_paint.h): sidebar marker and queue rows
    // use the exact same glyph.
    paint_eq_bars(canvas, theme, area, phase);
}

} // namespace

void PlaylistSidebar::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void PlaylistSidebar::set_fonts(const UiFonts& fonts)
{
    // layout() calls this on every splitter/resize step; skip the copy of 16
    // font descriptors when nothing changed.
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

void PlaylistSidebar::set_bounds(const RECT& bounds)
{
    if (bounds.left == bounds_.left && bounds.top == bounds_.top &&
        bounds.right == bounds_.right && bounds.bottom == bounds_.bottom)
        return;
    bounds_ = bounds;
    relayout();
}

void PlaylistSidebar::set_full_mode(bool on)
{
    if (full_mode_ == on)
        return;
    full_mode_ = on;
    relayout();
}

void PlaylistSidebar::set_header_action(const std::wstring& label)
{
    if (header_action_label_ == label)
        return;
    header_action_label_ = label;
    relayout();
}

void PlaylistSidebar::set_header_trailing_reserve(int px)
{
    if (trailing_reserve_px_ == px)
        return;
    trailing_reserve_px_ = px;
    relayout();
}

void PlaylistSidebar::relayout()
{
    const double fs = font_scale_;
    auto sy = [this, fs](int logical) {
        return std::max(1, static_cast<int>(std::lround(logical * fs * dpi_ / 96.0)));
    };
    row_h_ = sy(full_mode_ ? kFullRowLogical : kRowLogical);
    header_h_ = sy(kHeaderLogical);
    autoplay_header_h_ = sy(52); // Recommended for you header (2-line tile)
    columns_h_ = full_mode_ ? sy(kColumnsLogical) : 0;
    gutter_ = MulDiv(kGutterLogical, dpi_, 96);
    clear_rect_ = RECT{};
    header_action_rect_ = RECT{};
    columns_rect_ = RECT{};
    for (RECT& r : full_cols_)
        r = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    const int margin = MulDiv(full_mode_ ? 16 : 12, dpi_, 96);
    const int cy = bounds_.top + header_h_ / 2;
    const int bw = std::max(MulDiv(54, dpi_, 96), sy(54));
    const int bh = sy(26);
    const int reserve = full_mode_ ? trailing_reserve_px_ : 0;
    clear_rect_ = { bounds_.right - margin - reserve - bw, cy - bh / 2,
                    bounds_.right - margin - reserve, cy + bh / 2 };
    if (!header_action_label_.empty()) {
        const int gap = MulDiv(8, dpi_, 96);
        const int max_left = bounds_.left + margin;
        int aw = static_cast<int>(text_measure(fonts_.button, header_action_label_).cx) +
                 MulDiv(24, dpi_, 96);
        aw = std::max(aw, MulDiv(48, dpi_, 96));
        const int right = clear_rect_.left - gap;
        const int left = std::max(max_left, right - aw);
        if (right - left >= MulDiv(40, dpi_, 96)) {
            header_action_rect_ = { left, cy - bh / 2, right, cy + bh / 2 };
        }
    }
    if (!full_mode_)
        return;

    columns_rect_ = { bounds_.left, bounds_.top + header_h_, bounds_.right,
                      bounds_.top + header_h_ + columns_h_ };
    const int left = bounds_.left + MulDiv(12, dpi_, 96);
    // Fixed Liked-indicator anchor, same rule as the library table: a
    // sy(28) spacer (20px box + 8px gap) immediately before Duration
    // (else Format; else right-edge fallback in full_like_rect).
    const int like_anchor = (columns_mask_ & (1u << FCOL_DURATION)) != 0 ? FCOL_DURATION
                            : (columns_mask_ & (1u << FCOL_FORMAT)) != 0   ? FCOL_FORMAT
                                                                             : -1;
    const int like_spacer =
        like_anchor >= 0 ? MulDiv(kActionColumnLogical, dpi_, 96) : 0;
    const int right = bounds_.right - gutter_ - MulDiv(4, dpi_, 96);
    const int avail = right - left - like_spacer;
    if (avail <= 0)
        return;

    static const int kFixedFull[FCOL_COUNT] = { 48, 0, 0, 0, 58, 56 };
    static const int kCompactFull[FCOL_COUNT] = { 44, 0, 0, 0, 52, 48 };
    static const int kWeight[FCOL_COUNT] = { 0, 30, 24, 20, 0, 0 };
    static const wchar_t* const kHeaderLabels[FCOL_COUNT] = {
        L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format"
    };
    if (static_cast<int>(custom_widths_.size()) == FCOL_COUNT) {
        int widths[FCOL_COUNT] = {};
        long long total = 0;
        for (int i = 0; i < FCOL_COUNT; ++i) {
            if ((columns_mask_ & (1u << i)) == 0)
                continue;
            widths[i] = std::max(1, sy(custom_widths_[static_cast<size_t>(i)]));
            total += widths[i];
        }
        if (total > 0) {
            if (total > avail) {
                int remaining = avail;
                for (int i = 0; i < FCOL_COUNT; ++i) {
                    if ((columns_mask_ & (1u << i)) == 0)
                        continue;
                    const int next =
                        static_cast<int>((static_cast<long long>(widths[i]) * avail) / total);
                    widths[i] = std::max(1, std::min(remaining, next));
                    remaining -= widths[i];
                }
            }
            // Same playing-cell invariant as TrackList: bars strip + gap +
            // number (paint metrics in Canvas::s units) must always fit.
            if ((columns_mask_ & (1u << FCOL_NUMBER)) != 0 &&
                fonts_.small.pixel_size > 0.0f) {
                auto sc = [this](int logical) { return MulDiv(logical, dpi_, 96); };
                const int num_w =
                    static_cast<int>(text_measure(fonts_.small, L"9999").cx);
                const int min_number = sc(6) + sc(18) + sc(4) + num_w + sc(6);
                if (widths[FCOL_NUMBER] < min_number) {
                    int deficit = min_number - widths[FCOL_NUMBER];
                    widths[FCOL_NUMBER] = min_number;
                    for (int pass = 0; pass < 2 && deficit > 0; ++pass) {
                        const int donor_min = pass == 0 ? sy(28) : sy(20);
                        for (int i = FCOL_TITLE; i < FCOL_COUNT && deficit > 0; ++i) {
                            if ((columns_mask_ & (1u << i)) == 0 || i == FCOL_NUMBER)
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
            for (int i = 0; i < FCOL_COUNT; ++i) {
                if ((columns_mask_ & (1u << i)) == 0)
                    continue;
                if (i == like_anchor)
                    x += like_spacer;
                full_cols_[i] = { x, columns_rect_.top, x + widths[i], columns_rect_.bottom };
                x += widths[i];
            }
            return;
        }
    }

    const bool compact = avail < static_cast<int>(560.0 * fs * dpi_ / 96.0);
    auto fixed_for = [&](int i) -> int {
        const int scaled = sy(compact ? kCompactFull[i] : kFixedFull[i]);
        if (fonts_.column.pixel_size <= 0.0f || fonts_.body.pixel_size <= 0.0f)
            return scaled;
        if (i == FCOL_NUMBER && fonts_.small.pixel_size > 0.0f) {
            auto sc = [this](int logical) { return MulDiv(logical, dpi_, 96); };
            const int num_w = static_cast<int>(text_measure(fonts_.small, L"9999").cx);
            return std::max(scaled, sc(6) + sc(18) + sc(4) + num_w + sc(6));
        }
        int need = static_cast<int>(text_measure(fonts_.column, kHeaderLabels[i]).cx);
        if (i == FCOL_NUMBER)
            need = std::max(need, static_cast<int>(text_measure(fonts_.body, L"9999").cx));
        else if (i == FCOL_DURATION)
            need = std::max(need, static_cast<int>(text_measure(fonts_.body, L"1:29:45").cx));
        else if (i == FCOL_FORMAT)
            need = std::max(need, static_cast<int>(text_measure(fonts_.body, L"FLAC").cx));
        return std::max(scaled, need + MulDiv(18, dpi_, 96));
    };

    auto visible = [this](int i) { return (columns_mask_ & (1u << i)) != 0; };
    long fixed_total = 0;
    long weight_total = 0;
    int last_flex = -1;
    for (int i = 0; i < FCOL_COUNT; ++i) {
        if (!visible(i))
            continue;
        if (kWeight[i] > 0) {
            weight_total += kWeight[i];
            last_flex = i;
        } else {
            fixed_total += fixed_for(i);
        }
    }
    const int flex = std::max(0, avail - static_cast<int>(fixed_total));
    long used = 0;
    if (weight_total > 0) {
        for (int i = 0; i < FCOL_COUNT; ++i) {
            if (kWeight[i] > 0 && visible(i))
                used += flex * kWeight[i] / weight_total;
        }
    }
    const int remainder = weight_total > 0 ? flex - static_cast<int>(used) : 0;

    int x = left;
    for (int i = 0; i < FCOL_COUNT; ++i) {
        if (i == like_anchor)
            x += like_spacer;
        int w = 0;
        if (visible(i)) {
            if (kWeight[i] > 0) {
                w = flex * kWeight[i] / static_cast<int>(weight_total);
                if (i == last_flex)
                    w += remainder;
            } else {
                w = fixed_for(i);
            }
        }
        full_cols_[i] = { x, columns_rect_.top, x + w, columns_rect_.bottom };
        x += w;
    }
}

void PlaylistSidebar::set_columns_mask(uint32_t mask)
{
    mask &= 0x3Fu;
    if (mask == columns_mask_)
        return;
    columns_mask_ = mask;
    relayout();
}

void PlaylistSidebar::set_sort_state(int column, bool descending)
{
    if (sort_column_ == column && sort_desc_ == descending)
        return;
    sort_column_ = column;
    sort_desc_ = descending;
}

void PlaylistSidebar::set_drag_state(bool active, int source_row, int drop_index)
{
    drag_active_ = active;
    drag_source_row_ = active ? source_row : -1;
    drag_drop_index_ = active ? drop_index : -1;
}

int PlaylistSidebar::drop_index_at_y(int y, size_t count) const
{
    const int n = static_cast<int>(count);
    const RECT rows = rows_rect();
    if (y <= rows.top || row_h_ <= 0)
        return 0;
    if (y >= rows.bottom)
        return n;
    if (display_rows_.empty()) {
        const int display = first_row_ + (y - rows.top) / row_h_;
        const int offset = (y - rows.top) % row_h_;
        const bool after = offset > row_h_ / 2;
        return std::clamp(display + (after ? 1 : 0), 0, n);
    }
    const int total = static_cast<int>(display_rows_.size());
    int display = -1;
    int offset = 0;
    int row_h = row_h_;
    int top = static_cast<int>(rows.top);
    for (int d = first_row_; d < total; ++d) {
        row_h = row_height_at(d);
        if (y < top + row_h) {
            display = d;
            offset = y - top;
            break;
        }
        top += row_h;
    }
    if (display < 0)
        return n;
    const bool after = offset > row_h / 2;
    auto first_track_at_or_after = [&](int index) -> int {
        for (int i = std::max(0, index); i < total; ++i) {
            const DisplayRow& row = display_rows_[static_cast<size_t>(i)];
            if (!row.header && row.queue_index >= 0)
                return row.queue_index;
        }
        return n;
    };
    if (after)
        return first_track_at_or_after(display + 1);
    return first_track_at_or_after(display);
}

void PlaylistSidebar::set_column_widths(const std::vector<int>& logical_widths)
{
    if (logical_widths == custom_widths_)
        return;
    custom_widths_.clear();
    custom_widths_.reserve(logical_widths.size());
    for (int value : logical_widths)
        custom_widths_.push_back(std::clamp(value, 20, 2000));
    relayout();
}

RECT PlaylistSidebar::column_rect(int column) const
{
    if (column < 0 || column >= FCOL_COUNT)
        return RECT{};
    return full_cols_[column];
}

int PlaylistSidebar::column_resize_target_at(POINT pt) const
{
    if (!full_mode_ || pt.x < columns_rect_.left || pt.x >= columns_rect_.right ||
        pt.y < columns_rect_.top || pt.y >= columns_rect_.bottom) {
        return -1;
    }
    const int tol = std::max(2, MulDiv(3, dpi_, 96));
    for (int i = 0; i < FCOL_COUNT; ++i) {
        if ((columns_mask_ & (1u << i)) == 0 || full_cols_[i].right <= full_cols_[i].left)
            continue;
        if (std::abs(pt.x - full_cols_[i].right) <= tol)
            return i;
    }
    return -1;
}

void PlaylistSidebar::begin_column_resize(int column)
{
    if (!full_mode_ || column < 0 || column >= FCOL_COUNT ||
        static_cast<int>(custom_widths_.size()) == FCOL_COUNT) {
        return;
    }
    const double scale = static_cast<double>(dpi_) * font_scale_ / 96.0;
    if (scale <= 0.0)
        return;
    custom_widths_.assign(FCOL_COUNT, 0);
    for (int i = 0; i < FCOL_COUNT; ++i) {
        const RECT r = full_cols_[i];
        if ((columns_mask_ & (1u << i)) != 0 && r.right > r.left) {
            custom_widths_[static_cast<size_t>(i)] =
                std::clamp(static_cast<int>(std::lround((r.right - r.left) / scale)), 20, 2000);
        } else {
            custom_widths_[static_cast<size_t>(i)] = 140;
        }
    }
}

void PlaylistSidebar::resize_column_to_px(int column, int pixel_width)
{
    if (!full_mode_ || column < 0 || column >= FCOL_COUNT)
        return;
    begin_column_resize(column);
    if (static_cast<int>(custom_widths_.size()) != FCOL_COUNT)
        return;
    const double scale = static_cast<double>(dpi_) * font_scale_ / 96.0;
    if (scale <= 0.0)
        return;
    const int left = bounds_.left + MulDiv(12, dpi_, 96);
    // Same spacer relayout() inserts before the anchor column.
    const int like_anchor = (columns_mask_ & (1u << FCOL_DURATION)) != 0 ? FCOL_DURATION
                            : (columns_mask_ & (1u << FCOL_FORMAT)) != 0   ? FCOL_FORMAT
                                                                             : -1;
    const int like_spacer =
        like_anchor >= 0 ? MulDiv(kActionColumnLogical, dpi_, 96) : 0;
    const int right = bounds_.right - gutter_ - MulDiv(4, dpi_, 96) - like_spacer;
    const int avail = std::max(1, right - left);
    auto sy = [this](int logical) {
        return std::max(1, static_cast<int>(
                               std::lround(logical * font_scale_ * dpi_ / 96.0)));
    };
    const int min_logical = 28;
    const int min_px = sy(min_logical);
    const int old_col_px = sy(custom_widths_[static_cast<size_t>(column)]);
    int new_col_px = std::max(min_px, pixel_width);
    int next_col = -1;
    for (int i = column + 1; i < FCOL_COUNT; ++i) {
        if ((columns_mask_ & (1u << i)) != 0) {
            next_col = i;
            break;
        }
    }
    if (next_col >= 0) {
        const int next_px = sy(custom_widths_[static_cast<size_t>(next_col)]);
        int next_new_px = next_px - (new_col_px - old_col_px);
        if (next_new_px < min_px) {
            next_new_px = min_px;
            new_col_px = old_col_px + (next_px - min_px);
        }
        custom_widths_[static_cast<size_t>(next_col)] =
            std::clamp(static_cast<int>(std::lround(next_new_px / scale)), min_logical, 2000);
    } else {
        long long other_px = 0;
        for (int i = 0; i < FCOL_COUNT; ++i) {
            if (i == column || (columns_mask_ & (1u << i)) == 0)
                continue;
            other_px += sy(custom_widths_[static_cast<size_t>(i)]);
        }
        const int max_px = std::max(min_px, avail - static_cast<int>(other_px));
        new_col_px = std::min(new_col_px, max_px);
    }
    custom_widths_[static_cast<size_t>(column)] =
        std::clamp(static_cast<int>(std::lround(new_col_px / scale)), min_logical, 2000);
    relayout();
}

std::vector<int> PlaylistSidebar::auto_fit_widths(const QueueRowModel& model) const
{
    static const wchar_t* const kHeaderLabels[FCOL_COUNT] = {
        L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format"
    };
    const double scale = static_cast<double>(dpi_) * font_scale_ / 96.0;
    const int pad = MulDiv(6, dpi_, 96);
    const int header_extra = MulDiv(16, dpi_, 96);
    int need[FCOL_COUNT] = {};
    auto grow_text = [&](int col, const UiFont& font, const std::wstring& text, int extra) {
        if (col < 0 || col >= FCOL_COUNT || text.empty() || font.pixel_size <= 0.0f)
            return;
        const int w = static_cast<int>(text_measure(font, text).cx) + 2 * pad + extra;
        need[col] = std::max(need[col], w);
    };
    for (int c = 0; c < FCOL_COUNT; ++c)
        grow_text(c, fonts_.column, kHeaderLabels[c], header_extra);

    const size_t count = model.queue_size();
    const size_t max_samples = 600;
    const size_t step = count > max_samples ? (count + max_samples - 1) / max_samples : 1;
    size_t sampled = 0;
    wchar_t buf[64];
    for (size_t r = 0; r < count && sampled < max_samples; r += step, ++sampled) {
        const Track* track = model.queue_track(r);
        if (!track)
            continue;
        swprintf(buf, 64, L"%zu", r + 1);
        grow_text(FCOL_NUMBER, fonts_.small, buf, 0);
        const std::wstring title = track_display_title(*track);
        grow_text(FCOL_TITLE, fonts_.body_strong, title, 0);
        grow_text(FCOL_ARTIST, fonts_.small, track_queue_subtitle(*track), 0);
        grow_text(FCOL_ALBUM, fonts_.small, track_queue_album(*track), 0);
        grow_text(FCOL_DURATION, fonts_.small, track_queue_duration_text(*track), 0);
        format_extension_upper_buf(track->format_ext, track->path, buf, 64);
        grow_text(FCOL_FORMAT, fonts_.small, buf, 0);
    }

    std::vector<int> widths(FCOL_COUNT, 80);
    for (int c = 0; c < FCOL_COUNT; ++c) {
        const int px = std::max(need[c], MulDiv(32, dpi_, 96));
        const int logical = scale > 0.0
                                ? static_cast<int>(std::ceil(static_cast<double>(px) / scale))
                                : px;
        widths[static_cast<size_t>(c)] = std::clamp(logical, 28, 600);
    }
    return widths;
}

RECT PlaylistSidebar::header_rect() const
{
    return RECT{ bounds_.left, bounds_.top, bounds_.right, bounds_.top + header_h_ };
}

RECT PlaylistSidebar::rows_rect() const
{
    return RECT{ bounds_.left, bounds_.top + header_h_ + columns_h_, bounds_.right,
                 bounds_.bottom };
}

RECT PlaylistSidebar::full_column_rect(int column) const
{
    if (column < 0 || column >= FCOL_COUNT)
        return RECT{};
    return full_cols_[column];
}

RECT PlaylistSidebar::queue_row_rect(int queue_row) const
{
    const RECT rows = rows_rect();
    if (queue_row < 0 || rows.bottom <= rows.top || row_h_ <= 0)
        return RECT{};
    const int di = display_rows_.empty() ? queue_row : display_index_for_queue(queue_row);
    if (di < 0)
        return RECT{};
    const int total = total_rows(synced_count_);
    const int first = std::clamp(first_row_, 0, max_first_row(synced_count_));
    if (di < first || di >= total)
        return RECT{};
    const int y0 = row_top_at(di);
    const int h = row_height_at(di);
    if (y0 < rows.top || y0 + h > rows.bottom)
        return RECT{};
    return RECT{ rows.left, y0, rows.right, y0 + h };
}

RECT PlaylistSidebar::full_like_rect(int queue_row, const QueueRowModel& model) const
{
    if (!full_mode_ || queue_row < 0)
        return RECT{};
    const int di = display_rows_.empty() ? queue_row : display_index_for_queue(queue_row);
    if (di < 0)
        return RECT{};
    return display_like_rect(di, model);
}

RECT PlaylistSidebar::compact_like_rect(int queue_row, const QueueRowModel& model) const
{
    if (full_mode_ || queue_row < 0)
        return RECT{};
    const int di = display_rows_.empty() ? queue_row : display_index_for_queue(queue_row);
    if (di < 0)
        return RECT{};
    return display_like_rect(di, model);
}

// Single geometry source for the fixed action column and its buttons (paint
// and hit-testing both go through these helpers).
RECT PlaylistSidebar::display_action_column_rect(int display_row,
                                                 const QueueRowModel& model) const
{
    const RECT rows = rows_rect();
    if (display_row < 0 || row_h_ <= 0)
        return RECT{};
    const int total = total_rows(model.queue_size());
    const int first = std::clamp(first_row_, 0, max_first_row(model.queue_size()));
    if (display_row < first || display_row >= total)
        return RECT{};
    const int y0 = row_top_at(display_row);
    const int row_h = row_height_at(display_row);
    if (y0 < rows.top || y0 + row_h > rows.bottom)
        return RECT{};
    auto A = [this](int logical) { return MulDiv(logical, dpi_, 96); };
    auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
    const bool narrow = false;
    int right = 0;
    if (full_mode_) {
        const int anchor = (columns_mask_ & (1u << FCOL_DURATION)) != 0 ? FCOL_DURATION
                           : (columns_mask_ & (1u << FCOL_FORMAT)) != 0   ? FCOL_FORMAT
                                                                           : -1;
        if (anchor >= 0 && full_cols_[anchor].right > full_cols_[anchor].left)
            right = full_cols_[anchor].left;
        else
            right = bounds_.right - gutter_ - S(4);
    } else if (narrow) {
        right = rows.right - gutter_ - S(8);
    } else {
        const int content_right = rows.right - gutter_ - S(4);
        const int dur_right = content_right - S(8);
        const int dur_left = dur_right - S(40);
        right = dur_left;
    }
    const int width = A(kActionColumnLogical);
    return RECT{ right - width, y0, right, y0 + row_h };
}

RECT PlaylistSidebar::display_action_button_rect(int display_row, bool add,
                                                 const QueueRowModel& model) const
{
    const RECT col = display_action_column_rect(display_row, model);
    if (col.right <= col.left || col.bottom <= col.top)
        return RECT{};
    auto A = [this](int logical) { return MulDiv(logical, dpi_, 96); };
    const int btn = A(kActionButtonLogical);
    const int gap = A(kActionGapLogical);
    const int margin = A(kActionGapLogical);
    const int save_right = col.right - margin;
    const int right = add ? save_right - btn - gap : save_right;
    const int left = right - btn;
    const int mid = (col.top + col.bottom) / 2;
    const int top = mid - btn / 2;
    return RECT{ left, top, right, top + btn };
}

int PlaylistSidebar::display_index_for_autoplay(int autoplay_index) const
{
    for (int i = 0; i < static_cast<int>(display_rows_.size()); ++i) {
        if (display_rows_[static_cast<size_t>(i)].autoplay_index == autoplay_index)
            return i;
    }
    return -1;
}

RECT PlaylistSidebar::display_like_rect(int display_row, const QueueRowModel& model) const
{
    return display_action_button_rect(display_row, false, model);
}

RECT PlaylistSidebar::display_add_rect(int display_row, const QueueRowModel& model) const
{
    return display_action_button_rect(display_row, true, model);
}

RECT PlaylistSidebar::autoplay_like_rect(int autoplay_index,
                                         const QueueRowModel& model) const
{
    const int di = display_index_for_autoplay(autoplay_index);
    return di >= 0 ? display_like_rect(di, model) : RECT{};
}

RECT PlaylistSidebar::autoplay_add_rect(int autoplay_index,
                                        const QueueRowModel& model) const
{
    const int di = display_index_for_autoplay(autoplay_index);
    return di >= 0 ? display_add_rect(di, model) : RECT{};
}

int PlaylistSidebar::autoplay_like_button_at(POINT pt, const QueueRowModel& model) const
{
    const RECT rows = rows_rect();
    if (pt.y < rows.top || pt.y >= rows.bottom || pt.x < bounds_.left ||
        pt.x >= bounds_.right - gutter_ || row_h_ <= 0 || display_rows_.empty())
        return -1;
    const int display_row = display_row_at_y(static_cast<int>(pt.y), model.queue_size());
    if (display_row < 0 || display_row >= static_cast<int>(display_rows_.size()))
        return -1;
    const DisplayRow& dr = display_rows_[static_cast<size_t>(display_row)];
    if (dr.header || dr.autoplay_index < 0)
        return -1;
    const RECT b = display_like_rect(display_row, model);
    if (b.right > b.left && pt.x >= b.left && pt.x < b.right && pt.y >= b.top &&
        pt.y < b.bottom)
        return dr.autoplay_index;
    return -1;
}

int PlaylistSidebar::autoplay_add_button_at(POINT pt, const QueueRowModel& model) const
{
    const RECT rows = rows_rect();
    if (pt.y < rows.top || pt.y >= rows.bottom || pt.x < bounds_.left ||
        pt.x >= bounds_.right - gutter_ || row_h_ <= 0 || display_rows_.empty())
        return -1;
    const int display_row = display_row_at_y(static_cast<int>(pt.y), model.queue_size());
    if (display_row < 0 || display_row >= static_cast<int>(display_rows_.size()))
        return -1;
    const DisplayRow& dr = display_rows_[static_cast<size_t>(display_row)];
    if (dr.header || dr.autoplay_index < 0)
        return -1;
    const RECT b = display_add_rect(display_row, model);
    if (b.right > b.left && pt.x >= b.left && pt.x < b.right && pt.y >= b.top &&
        pt.y < b.bottom)
        return dr.autoplay_index;
    return -1;
}

void PlaylistSidebar::set_hover_action(ActionButton button, int row, bool autoplay)
{
    hover_action_ = button;
    hover_action_row_ = row;
    hover_action_autoplay_ = autoplay;
}

RECT PlaylistSidebar::hover_action_rect(const QueueRowModel& model) const
{
    if (hover_action_ == ActionButton::None || hover_action_row_ < 0)
        return RECT{};
    if (hover_action_autoplay_) {
        return hover_action_ == ActionButton::AddToQueue
                   ? autoplay_add_rect(hover_action_row_, model)
                   : autoplay_like_rect(hover_action_row_, model);
    }
    if (hover_action_ != ActionButton::Save)
        return RECT{};
    const int di = display_index_for_queue(hover_action_row_);
    return di >= 0 ? display_like_rect(di, model) : RECT{};
}

std::wstring PlaylistSidebar::hover_action_tooltip(const QueueRowModel& model) const
{
    if (hover_action_ == ActionButton::AddToQueue)
        return L"Add to queue";
    if (hover_action_ != ActionButton::Save || hover_action_row_ < 0)
        return std::wstring();
    bool liked = false;
    if (hover_action_autoplay_) {
        liked = model.autoplay_row_is_liked(static_cast<size_t>(hover_action_row_));
    } else {
        liked = model.queue_row_is_liked(static_cast<size_t>(hover_action_row_));
    }
    return liked ? L"Save to playlist" : L"Save to Liked Songs";
}

RECT PlaylistSidebar::like_rect(int queue_row, const QueueRowModel& model) const
{
    return full_mode_ ? full_like_rect(queue_row, model)
                      : compact_like_rect(queue_row, model);
}

int PlaylistSidebar::like_button_row_at(POINT pt, const QueueRowModel& model, size_t count) const
{
    const RECT rows = rows_rect();
    if (pt.y < rows.top || pt.y >= rows.bottom || pt.x < bounds_.left ||
        pt.x >= bounds_.right - gutter_ || row_h_ <= 0) {
        return -1;
    }
    const int display_row = display_row_at_y(static_cast<int>(pt.y), count);
    int queue_row = -1;
    if (!display_rows_.empty()) {
        if (display_row < 0 || display_row >= static_cast<int>(display_rows_.size()))
            return -1;
        const DisplayRow& dr = display_rows_[static_cast<size_t>(display_row)];
        if (dr.header || dr.queue_index < 0)
            return -1;
        queue_row = dr.queue_index;
    } else {
        if (display_row < 0 || display_row >= static_cast<int>(count))
            return -1;
        queue_row = display_row;
    }
    const RECT b = like_rect(queue_row, model);
    if (b.right > b.left && pt.x >= b.left && pt.x < b.right && pt.y >= b.top &&
        pt.y < b.bottom) {
        return queue_row;
    }
    return -1;
}

void PlaylistSidebar::sync_rows(const QueueRowModel& model, uint64_t revision)
{
    const size_t n = model.queue_size();
    const size_t pending_n = model.pending_queue_size();
    const size_t autoplay_n = model.autoplay_size();
    const std::wstring autoplay_seed = model.autoplay_seed_title();
    const bool autoplay_collapsed = model.autoplay_collapsed();
    if (synced_ && revision == synced_revision_ && n == synced_count_ &&
        pending_n == synced_pending_count_ && autoplay_n == synced_autoplay_count_ &&
        autoplay_seed == synced_autoplay_seed_ &&
        autoplay_collapsed == synced_autoplay_collapsed_)
        return;
    const size_t prev_autoplay_n = synced_autoplay_count_;
    synced_ = true;
    synced_revision_ = revision;
    synced_count_ = n;
    synced_pending_count_ = pending_n;
    synced_autoplay_count_ = autoplay_n;
    synced_autoplay_seed_ = autoplay_seed;
    synced_autoplay_collapsed_ = autoplay_collapsed;
    display_rows_.clear();
    queue_to_display_.assign(n, -1);
    if (autoplay_collapsed || selected_autoplay_ >= static_cast<int>(autoplay_n))
        selected_autoplay_ = -1;
    if (autoplay_collapsed || hover_autoplay_ >= static_cast<int>(autoplay_n))
        hover_autoplay_ = -1;
    if (n == 0 && pending_n == 0 && autoplay_n == 0) {
        first_row_ = 0;
        return;
    }

    std::vector<int> order = model.queue_playback_order();
    if (order.size() != n) {
        order.resize(n);
        for (size_t i = 0; i < n; ++i)
            order[i] = static_cast<int>(i);
    }
    bool ordered_identity = true;
    for (size_t i = 0; i < n; ++i) {
        if (order[i] != static_cast<int>(i)) {
            ordered_identity = false;
            break;
        }
    }
    struct Group {
        std::wstring key;
        std::wstring label;
        bool show = false;
        int start = 0;
        int count = 0;
    };
    std::vector<Group> groups;
    size_t header_groups = 0;
    for (int i = 0; i < static_cast<int>(n); ++i) {
        const int entry_index = order[static_cast<size_t>(i)];
        if (entry_index < 0 || static_cast<size_t>(entry_index) >= n)
            continue;
        const Track* track = model.queue_track(static_cast<size_t>(entry_index));
        if (!track)
            continue;
        // Queue group headers: only a local track with a real album tag
        // shows one (see queue_group_for_track in core/sections). YouTube,
        // radio and untagged tracks merge into headerless runs.
        const QueueGroup qgroup = queue_group_for_track(*track);
        const std::wstring key = qgroup.show ? qgroup.key : std::wstring(L"\x1fnone");
        if (groups.empty() || groups.back().key != key || groups.back().show != qgroup.show) {
            Group g;
            g.key = key;
            g.label = qgroup.label;
            g.show = qgroup.show;
            g.start = i;
            g.count = 1;
            if (g.show)
                ++header_groups;
            groups.push_back(std::move(g));
        } else {
            groups.back().count++;
        }
    }
    // Show section headers for album-like queues (saved albums) but not for a
    // mixed "all tracks by title" queue where nearly every track would start
    // a new section, and never when shuffle reorders the queue (album runs
    // would fragment into one header per row). Only header-eligible groups
    // count toward the heuristic; a queue with none shows no headers at all.
    const bool show_headers =
        ordered_identity &&
        (header_groups == 1 ||
         (header_groups >= 2 && (header_groups * 2 <= n || header_groups <= 8)));
    display_rows_.reserve(n + pending_n + autoplay_n + (show_headers ? groups.size() : 0) + 2);
    size_t next_group = 0;
    for (int i = 0; i < static_cast<int>(n); ++i) {
        const int entry_index = order[static_cast<size_t>(i)];
        if (entry_index < 0 || static_cast<size_t>(entry_index) >= n)
            continue;
        while (next_group < groups.size() && groups[next_group].start == i) {
            if (show_headers && groups[next_group].show) {
                DisplayRow header;
                header.header = true;
                header.label = groups[next_group].label;
                display_rows_.push_back(std::move(header));
            }
            ++next_group;
        }
        DisplayRow row;
        row.queue_index = entry_index;
        row.queue_number = i + 1;
        queue_to_display_[static_cast<size_t>(entry_index)] =
            static_cast<int>(display_rows_.size());
        display_rows_.push_back(std::move(row));
    }
    if (pending_n > 0) {
        // Themes enqueued during radio, waiting for Next: listed after
        // the live queue so the enqueue is visibly accepted.
        DisplayRow pending_header;
        pending_header.header = true;
        pending_header.label = L"Up Next (starts with Next)";
        display_rows_.push_back(std::move(pending_header));
        for (size_t i = 0; i < pending_n; ++i) {
            DisplayRow row;
            row.pending_index = static_cast<int>(i);
            display_rows_.push_back(std::move(row));
        }
    }
    // Autoplay recommendations: their own section below the user's queue
    // (not the radio pending-theme "Up Next" list above). The toggle header
    // stays in the playlist even with no recommendations loaded or autoplay
    // switched off, so the control never disappears.
    DisplayRow autoplay_header;
    autoplay_header.header = true;
    autoplay_header.autoplay_header = true;
    autoplay_header.label = autoplay_seed;
    display_rows_.push_back(std::move(autoplay_header));
    if (!autoplay_collapsed)
        for (size_t i = 0; i < autoplay_n; ++i) {
            DisplayRow row;
            row.autoplay_index = static_cast<int>(i);
            display_rows_.push_back(std::move(row));
        }
    // When recommendations first arrive while the recommended header is
    // already visible at the bottom of the sidebar, reveal the first row so
    // the section never looks empty below its header.
    if (prev_autoplay_n == 0 && autoplay_n > 0 && !autoplay_collapsed) {
        int header_display = -1;
        for (size_t i = 0; i < display_rows_.size(); ++i) {
            if (display_rows_[i].autoplay_header) {
                header_display = static_cast<int>(i);
                break;
            }
        }
        const int visible = visible_rows();
        const int first_rec = header_display + 1;
        if (visible > 0 && header_display >= first_row_ &&
            header_display < first_row_ + visible && first_rec >= first_row_ + visible &&
            first_rec < static_cast<int>(display_rows_.size())) {
            first_row_ = first_rec - (visible - 1);
        }
    }
    first_row_ = std::clamp(first_row_, 0, max_first_row(n));
}

int PlaylistSidebar::total_rows(size_t count) const
{
    if (!display_rows_.empty())
        return static_cast<int>(display_rows_.size());
    return static_cast<int>(count);
}

int PlaylistSidebar::display_index_for_queue(int queue_row) const
{
    if (queue_row >= 0 && static_cast<size_t>(queue_row) < queue_to_display_.size()) {
        const int index = queue_to_display_[static_cast<size_t>(queue_row)];
        if (index >= 0)
            return index;
    }
    return queue_row;
}

int PlaylistSidebar::row_height_at(int display_row) const
{
    if (!display_rows_.empty() && display_row >= 0 &&
        display_row < static_cast<int>(display_rows_.size()) &&
        display_rows_[static_cast<size_t>(display_row)].autoplay_header)
        return autoplay_header_h_ > 0 ? autoplay_header_h_ : row_h_;
    return row_h_;
}

int PlaylistSidebar::row_top_at(int display_row) const
{
    const RECT rows = rows_rect();
    int y = static_cast<int>(rows.top);
    for (int i = first_row_; i < display_row; ++i)
        y += row_height_at(i);
    return y;
}

int PlaylistSidebar::display_row_at_y(int y, size_t count) const
{
    const RECT rows = rows_rect();
    if (y < rows.top || y >= rows.bottom || row_h_ <= 0)
        return -1;
    const int total = total_rows(count);
    int top = static_cast<int>(rows.top);
    for (int d = first_row_; d < total; ++d) {
        const int h = row_height_at(d);
        if (y < top + h)
            return d;
        top += h;
    }
    return -1;
}

int PlaylistSidebar::max_first_row(size_t count) const
{
    const RECT rows = rows_rect();
    const int view_h = std::max(1, static_cast<int>(rows.bottom - rows.top));
    const int total = total_rows(count);
    if (total <= 0)
        return 0;
    int first = total - 1;
    int sum = 0;
    for (int d = total - 1; d >= 0; --d) {
        const int h = row_height_at(d);
        if (sum > 0 && sum + h > view_h)
            break;
        sum += h;
        first = d;
    }
    return std::clamp(first, 0, std::max(0, total - 1));
}

bool PlaylistSidebar::row_fully_visible(int display_row) const
{
    const RECT rows = rows_rect();
    if (rows.bottom <= rows.top || display_row < first_row_)
        return false;
    const int top = row_top_at(display_row);
    const int h = row_height_at(display_row);
    return top >= rows.top && top + h <= rows.bottom;
}

int PlaylistSidebar::visible_rows() const
{
    const RECT rows = rows_rect();
    const int h = rows.bottom - rows.top;
    if (h <= 0 || row_h_ <= 0)
        return 0;
    return h / row_h_;
}

void PlaylistSidebar::set_selected(int row, size_t count, bool ensure_visible)
{
    const int n = static_cast<int>(count);
    if (n <= 0 || row < 0) {
        selected_ = -1;
        return;
    }
    selected_ = std::clamp(row, 0, n - 1);
    selected_autoplay_ = -1; // one selection across both zones
    if (ensure_visible)
        scroll_to_show(selected_, count);
}

void PlaylistSidebar::set_selected_autoplay(int index)
{
    selected_autoplay_ = index;
    if (index >= 0)
        selected_ = -1; // one selection across both zones
}

void PlaylistSidebar::set_hover(int row)
{
    hover_ = row;
}

void PlaylistSidebar::set_scroll_row(int row, size_t count)
{
    first_row_ = std::clamp(row, 0, max_first_row(count));
}

RECT PlaylistSidebar::autoplay_row_rect(int index) const
{
    if (index < 0 || display_rows_.empty())
        return RECT{};
    for (int i = 0; i < static_cast<int>(display_rows_.size()); ++i) {
        const DisplayRow& dr = display_rows_[static_cast<size_t>(i)];
        if (!dr.autoplay_header && dr.autoplay_index == index) {
            if (!row_fully_visible(i))
                return RECT{};
            const RECT rows = rows_rect();
            const int top = row_top_at(i);
            const int h = row_height_at(i);
            return RECT{ rows.left, top, rows.right, top + h };
        }
    }
    return RECT{};
}

void PlaylistSidebar::reveal_autoplay(size_t count, int current_queue_row)
{
    if (display_rows_.empty())
        return;
    int header = -1;
    int first_rec = -1;
    for (int i = 0; i < static_cast<int>(display_rows_.size()); ++i) {
        const DisplayRow& dr = display_rows_[static_cast<size_t>(i)];
        if (dr.autoplay_header) {
            header = i;
        } else if (header >= 0 && dr.autoplay_index >= 0) {
            first_rec = i;
            break;
        }
    }
    if (header < 0 || first_rec < 0)
        return;
    if (row_fully_visible(first_rec))
        return; // recommended row already visible: do not scroll
    const int current_disp =
        current_queue_row >= 0 ? display_index_for_queue(current_queue_row) : -1;
    if (current_disp >= 0 && current_disp < first_rec) {
        const RECT rows = rows_rect();
        const int view_h = rows.bottom - rows.top;
        int span = 0;
        for (int d = current_disp; d <= first_rec; ++d)
            span += row_height_at(d);
        if (span <= view_h) {
            set_scroll_row(current_disp, count); // current visible at top, recommended below
            return;
        }
    }
    set_scroll_row(header, count); // long queue: go to recommended header
}

void PlaylistSidebar::scroll_rows(int delta, size_t count)
{
    set_scroll_row(first_row_ + delta, count);
}

void PlaylistSidebar::scroll_to_show(int row, size_t count)
{
    const int display_row = display_index_for_queue(row);
    const RECT rows = rows_rect();
    const int view_h = rows.bottom - rows.top;
    if (view_h <= 0 || row_h_ <= 0)
        return;
    if (row_fully_visible(display_row))
        return;
    const int top = row_top_at(display_row);
    if (top < rows.top) {
        set_scroll_row(display_row, count);
        return;
    }
    const int h = row_height_at(display_row);
    int first = display_row;
    int sum = h;
    while (first > 0 && sum + row_height_at(first - 1) <= view_h) {
        sum += row_height_at(first - 1);
        --first;
    }
    set_scroll_row(first, count);
}

void PlaylistSidebar::reveal_queue_row(int queue_row, size_t count)
{
    if (queue_row < 0 || static_cast<size_t>(queue_row) >= count)
        return;
    const int display_row = display_index_for_queue(queue_row);
    int anchor = display_row;
    if (!display_rows_.empty() && display_row > 0 &&
        display_row < static_cast<int>(display_rows_.size()) &&
        display_rows_[static_cast<size_t>(display_row - 1)].header) {
        anchor = display_row - 1; // keep the album/folder section header in view
    }
    const RECT rows = rows_rect();
    if (rows.bottom <= rows.top) {
        first_row_ = 0;
        return;
    }
    if (row_fully_visible(display_row) && row_fully_visible(anchor))
        return;
    const int top = row_top_at(display_row);
    if (top < rows.top) {
        set_scroll_row(anchor, count);
        return;
    }
    const int view_h = rows.bottom - rows.top;
    const int h = row_height_at(display_row);
    int first = display_row;
    int sum = h;
    while (first > 0 && sum + row_height_at(first - 1) <= view_h) {
        sum += row_height_at(first - 1);
        --first;
    }
    set_scroll_row(std::min(first, anchor), count);
}

void PlaylistSidebar::clamp(size_t count, bool reset_scroll)
{
    const int n = static_cast<int>(count);
    if (reset_scroll)
        first_row_ = 0;
    first_row_ = std::clamp(first_row_, 0, max_first_row(count));
    if (n == 0)
        selected_ = -1;
    else if (selected_ >= n)
        selected_ = n - 1;
    if (hover_ >= n)
        hover_ = -1;
}

void PlaylistSidebar::reset()
{
    selected_ = -1;
    hover_ = -1;
    first_row_ = 0;
    scrollbar_hot_ = false;
    scrollbar_drag_ = false;
}

PlaylistHit PlaylistSidebar::hit_test(POINT pt, size_t count) const
{
    PlaylistHit hit;
    if (!point_in(bounds_, pt))
        return hit;
    if (full_mode_ && point_in(columns_rect_, pt)) {
        for (int i = 0; i < FCOL_COUNT; ++i) {
            if (full_cols_[i].right > full_cols_[i].left && point_in(full_cols_[i], pt)) {
                hit.kind = PlaylistHit::Header;
                hit.column = i;
                return hit;
            }
        }
        return hit;
    }
    const RECT rows = rows_rect();
    if (pt.y < rows.top) {
        if (point_in(clear_rect_, pt)) {
            hit.kind = PlaylistHit::Clear;
        }
        return hit;
    }
    const int gutter_left = bounds_.right - gutter_;
    if (pt.x >= gutter_left) {
        const scrollbar::Layout layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
        const scrollbar::Metrics metrics =
            scrollbar::row_metrics(total_rows(count), visible_rows(), first_row_);
        int grab_offset = 0;
        const scrollbar::Hit sb = scrollbar::hit_test(layout, metrics, pt, &grab_offset);
        if (sb == scrollbar::Hit::Thumb) {
            hit.kind = PlaylistHit::Scrollbar;
            hit.row = grab_offset;
        } else if (sb == scrollbar::Hit::Track) {
            hit.kind = PlaylistHit::ScrollTrack;
            hit.row = pt.y;
        }
        return hit;
    }
    if (autoplay_switch_rect_.right > autoplay_switch_rect_.left &&
        point_in(autoplay_switch_rect_, pt)) {
        hit.kind = PlaylistHit::AutoplaySwitch;
        return hit;
    }
    if (row_h_ <= 0)
        return hit;
    const int display_row = display_row_at_y(static_cast<int>(pt.y), count);
    const int total = total_rows(count);
    if (display_row >= 0 && display_row < total) {
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(display_row)];
            if (dr.autoplay_header) {
                hit.kind = PlaylistHit::AutoplayHeader;
            } else if (!dr.header && dr.autoplay_index >= 0) {
                hit.kind = PlaylistHit::AutoplayRow;
                hit.row = dr.autoplay_index;
            } else if (!dr.header && dr.queue_index >= 0) {
                hit.kind = PlaylistHit::Row;
                hit.row = dr.queue_index;
            }
        } else if (display_row < static_cast<int>(count)) {
            hit.kind = PlaylistHit::Row;
            hit.row = display_row;
        }
    }
    return hit;
}

bool PlaylistSidebar::need_scrollbar(size_t count) const
{
    return scrollbar::need_scrollbar(
        scrollbar::row_metrics(total_rows(count), visible_rows(), first_row_));
}

RECT PlaylistSidebar::scrollbar_thumb_rect(size_t count) const
{
    const RECT rows = rows_rect();
    const scrollbar::Layout layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
    const scrollbar::Metrics metrics =
        scrollbar::row_metrics(total_rows(count), visible_rows(), first_row_);
    return scrollbar::thumb_rect(layout, metrics);
}

int PlaylistSidebar::scroll_from_thumb_top(int thumb_top, size_t count) const
{
    const RECT rows = rows_rect();
    const scrollbar::Layout layout = scrollbar::make_layout(dpi_, rows, kGutterLogical);
    const scrollbar::Metrics metrics =
        scrollbar::row_metrics(total_rows(count), visible_rows(), first_row_);
    return scrollbar::scroll_from_thumb_top(layout, metrics, thumb_top);
}

void PlaylistSidebar::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
}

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
    const int current = model.autoplay_playback_active() ? -1 : model.queue_current_index();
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
                              clear_rect_.bottom, S(ui_metrics::kRadiusHover), fill);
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
            canvas.round_fill(b.left, b.top, b.right, b.bottom, S(ui_metrics::kRadiusControl),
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
            RECT ir = mark;
            ir.top += canvas.s(1);
            canvas.text(fonts.icons_small, add_to_queue ? glyph::kAddTo : glyph::kAdd, ir,
                        DT_CENTER, add_to_queue && hovered ? theme.text : theme.text2);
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
        int queue_number = d + 1;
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
                    const std::wstring seed = model.autoplay_seed_title();
                    const std::wstring sub =
                        on ? (seed.empty() ? L"Plays when your queue ends"
                                           : L"Based on " + seed)
                           : L"Autoplay is off";
                    canvas.text(fonts.body_strong, L"Recommended for you", tr,
                                DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text);
                    canvas.text(fonts.small, sub, sr,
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
            queue_number = dr.queue_number;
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
        const bool is_current =
            autoplay_row ? model.autoplay_row_is_current(static_cast<size_t>(autoplay_index))
                         : (!pending_row && (r == current));
        const bool is_hover = autoplay_row ? (autoplay_index == hover_autoplay_)
                                           : (!pending_row && (r == hover_));
        // Pending rows continue the numbering after the live queue;
        // autoplay rows carry the infinity marker instead of a number.
        const int display_number =
            autoplay_row
                ? -1
                : pending_row ? static_cast<int>(model.queue_size()) + pending_index + 1
                              : queue_number;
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
            if (col_visible(FCOL_NUMBER)) {
                RECT nr = col_rect(FCOL_NUMBER);
                if (autoplay_row) {
                    if (is_current) {
                        RECT bar_area{ nr.left + S(6), y0, nr.left + S(24), y1 };
                        paint_queue_bars(canvas, theme, bar_area, playing_phase);
                    }
                } else {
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
            // Narrow queue: no title/artist/duration; a playing recommendation
            // shows the same animated bars as queue rows, others keep the icon.
            const int icon_right = action_col.right > action_col.left ? action_col.left
                                                                       : content_right;
            RECT gr{ content_left, y0, std::max<LONG>(content_left, icon_right), y1 };
            if (is_current) {
                RECT bar_area{ content_left, y0, content_left + S(28), y1 };
                paint_queue_bars(canvas, theme, bar_area, playing_phase);
            } else {
                canvas.text(fonts.icons_large, glyph::kMusicNote, gr, DT_CENTER,
                            is_hover ? theme.text : theme.text2);
            }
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
