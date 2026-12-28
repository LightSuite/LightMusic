#include "playlist_sidebar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "format.h"
#include "scrollbar.h"
#include "text.h"

namespace {

int like_anchor_for_mask(uint32_t mask)
{
    return (mask & (1u << PlaylistSidebar::FCOL_DURATION)) != 0 ? PlaylistSidebar::FCOL_DURATION
           : (mask & (1u << PlaylistSidebar::FCOL_FORMAT)) != 0 ? PlaylistSidebar::FCOL_FORMAT
                                                                 : -1;
}

int like_spacer_for_mask(uint32_t mask, int dpi)
{
    return like_anchor_for_mask(mask) >= 0
               ? MulDiv(PlaylistSidebar::kActionColumnLogical, dpi, 96)
               : 0;
}

} // namespace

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
    const int like_anchor = like_anchor_for_mask(columns_mask_);
    const int like_spacer = like_spacer_for_mask(columns_mask_, dpi_);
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
    const int like_spacer = like_spacer_for_mask(columns_mask_, dpi_);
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
        const int anchor = like_anchor_for_mask(columns_mask_);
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
