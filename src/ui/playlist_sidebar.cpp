#include "playlist_sidebar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>

#include "format.h"

namespace {

bool point_in(const RECT& r, POINT pt)
{
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

void format_duration_buf(double seconds, wchar_t* out, size_t size)
{
    long total = static_cast<long>(std::llround(seconds > 0.0 ? seconds : 0.0));
    const long h = total / 3600;
    const long m = (total % 3600) / 60;
    const long s = total % 60;
    if (h > 0)
        swprintf(out, size, L"%ld:%02ld:%02ld", h, m, s);
    else
        swprintf(out, size, L"%ld:%02ld", m, s);
}

void format_ext_buf(const Track& track, wchar_t* out, size_t size)
{
    std::wstring ext = track.format_ext;
    if (ext.empty()) {
        const size_t slash = track.path.find_last_of(L"\\/");
        const size_t dot = track.path.find_last_of(L'.');
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash))
            ext = track.path.substr(dot + 1);
    }
    size_t n = std::min(ext.size(), size - 1);
    for (size_t i = 0; i < n; ++i) {
        wchar_t ch = ext[i];
        if (ch >= L'a' && ch <= L'z')
            ch = static_cast<wchar_t>(ch - L'a' + L'A');
        out[i] = ch;
    }
    out[n] = L'\0';
}

void fill_fallback_title(const Track& track, std::wstring& scratch)
{
    const size_t slash = track.path.find_last_of(L"\\/");
    const size_t start = slash == std::wstring::npos ? 0 : slash + 1;
    const size_t dot = track.path.find_last_of(L'.');
    size_t end = track.path.size();
    if (dot != std::wstring::npos && dot > start)
        end = dot;
    scratch.assign(track.path, start, end - start);
}

std::wstring fold_key(const std::wstring& value)
{
    std::wstring out = value;
    for (wchar_t& c : out)
        c = static_cast<wchar_t>(std::towlower(c));
    return out;
}

std::wstring parent_folder(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return std::wstring();
    return path.substr(0, slash);
}

std::wstring folder_leaf(const std::wstring& folder)
{
    const size_t slash = folder.find_last_of(L"\\/");
    return slash == std::wstring::npos ? folder : folder.substr(slash + 1);
}

std::wstring album_group_key(const Track& track)
{
    const std::wstring folder = parent_folder(track.path);
    if (!folder.empty())
        return L"f:" + fold_key(folder);
    return L"a:" + fold_key(track.artist) + L"\x1f" + fold_key(track.album);
}

std::wstring album_group_label(const Track& track)
{
    if (!track.album.empty()) {
        if (!track.artist.empty())
            return track.artist + L" - " + track.album;
        return track.album;
    }
    const std::wstring leaf = folder_leaf(parent_folder(track.path));
    if (!leaf.empty())
        return leaf;
    std::wstring title;
    fill_fallback_title(track, title);
    return title.empty() ? L"Unknown album" : title;
}

} // namespace

void PlaylistSidebar::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void PlaylistSidebar::set_fonts(const UiFonts& fonts)
{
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

void PlaylistSidebar::relayout()
{
    const double fs = font_scale_;
    auto sy = [this, fs](int logical) {
        return std::max(1, static_cast<int>(std::lround(logical * fs * dpi_ / 96.0)));
    };
    row_h_ = sy(full_mode_ ? kFullRowLogical : kRowLogical);
    header_h_ = sy(kHeaderLogical);
    columns_h_ = full_mode_ ? sy(kColumnsLogical) : 0;
    gutter_ = MulDiv(kGutterLogical, dpi_, 96);
    clear_rect_ = RECT{};
    columns_rect_ = RECT{};
    for (RECT& r : full_cols_)
        r = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    const int margin = MulDiv(full_mode_ ? 16 : 12, dpi_, 96);
    const int cy = bounds_.top + header_h_ / 2;
    const int bw = std::max(MulDiv(54, dpi_, 96), sy(54));
    const int bh = sy(26);
    clear_rect_ = { bounds_.right - margin - bw, cy - bh / 2,
                    bounds_.right - margin, cy + bh / 2 };
    if (!full_mode_)
        return;

    columns_rect_ = { bounds_.left, bounds_.top + header_h_, bounds_.right,
                      bounds_.top + header_h_ + columns_h_ };
    const int left = bounds_.left + MulDiv(12, dpi_, 96);
    const int right = bounds_.right - gutter_ - MulDiv(4, dpi_, 96);
    const int avail = right - left;
    if (avail <= 0)
        return;

    static const int kFixedFull[FCOL_COUNT] = { 40, 0, 0, 0, 58, 56 };
    static const int kCompactFull[FCOL_COUNT] = { 34, 0, 0, 0, 52, 48 };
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
            int x = left;
            for (int i = 0; i < FCOL_COUNT; ++i) {
                if ((columns_mask_ & (1u << i)) == 0)
                    continue;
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
    const int display = first_row_ + (y - rows.top) / row_h_;
    const int offset = (y - rows.top) % row_h_;
    const bool after = offset > row_h_ / 2;
    if (display_rows_.empty())
        return std::clamp(display + (after ? 1 : 0), 0, n);
    const int total = static_cast<int>(display_rows_.size());
    if (display >= total)
        return n;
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
    const int right = bounds_.right - gutter_ - MulDiv(4, dpi_, 96);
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
        std::wstring title = track->title;
        if (title.empty())
            fill_fallback_title(*track, title);
        grow_text(FCOL_TITLE, fonts_.body_strong, title, 0);
        grow_text(FCOL_ARTIST, fonts_.small, track->artist, 0);
        grow_text(FCOL_ALBUM, fonts_.small, track->album, 0);
        format_duration_buf(track->duration_sec, buf, 64);
        grow_text(FCOL_DURATION, fonts_.small, buf, 0);
        format_ext_buf(*track, buf, 64);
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

void PlaylistSidebar::sync_rows(const QueueRowModel& model, uint64_t revision)
{
    const size_t n = model.queue_size();
    if (synced_ && revision == synced_revision_ && n == synced_count_)
        return;
    synced_ = true;
    synced_revision_ = revision;
    synced_count_ = n;
    display_rows_.clear();
    queue_to_display_.assign(n, -1);
    if (n == 0) {
        first_row_ = 0;
        return;
    }

    struct Group {
        std::wstring key;
        std::wstring label;
        int start = 0;
        int count = 0;
    };
    std::vector<Group> groups;
    for (int i = 0; i < static_cast<int>(n); ++i) {
        const Track* track = model.queue_track(static_cast<size_t>(i));
        if (!track)
            continue;
        const std::wstring key = album_group_key(*track);
        if (groups.empty() || groups.back().key != key) {
            Group g;
            g.key = key;
            g.label = album_group_label(*track);
            g.start = i;
            g.count = 1;
            groups.push_back(std::move(g));
        } else {
            groups.back().count++;
        }
    }
    // Show section headers for album/folder-like queues (dragging folders, saved
    // albums) but not for a mixed "all tracks by title" queue where nearly every
    // track would start a new section.
    const bool show_headers =
        groups.size() == 1 ||
        (groups.size() >= 2 && (groups.size() * 2 <= n || groups.size() <= 8));
    display_rows_.reserve(n + (show_headers ? groups.size() : 0));
    size_t next_group = 0;
    for (int i = 0; i < static_cast<int>(n); ++i) {
        if (show_headers && next_group < groups.size() && groups[next_group].start == i) {
            DisplayRow header;
            header.header = true;
            header.label = groups[next_group].label;
            display_rows_.push_back(std::move(header));
            ++next_group;
        }
        DisplayRow row;
        row.queue_index = i;
        queue_to_display_[static_cast<size_t>(i)] = static_cast<int>(display_rows_.size());
        display_rows_.push_back(std::move(row));
    }
    const int total = static_cast<int>(display_rows_.size());
    const int max_first = std::max(0, total - visible_rows());
    first_row_ = std::clamp(first_row_, 0, max_first);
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
    if (ensure_visible)
        scroll_to_show(selected_, count);
}

void PlaylistSidebar::set_hover(int row)
{
    hover_ = row;
}

void PlaylistSidebar::set_scroll_row(int row, size_t count)
{
    const int total = total_rows(count);
    const int max_first = std::max(0, total - visible_rows());
    first_row_ = std::clamp(row, 0, max_first);
}

void PlaylistSidebar::scroll_rows(int delta, size_t count)
{
    set_scroll_row(first_row_ + delta, count);
}

void PlaylistSidebar::scroll_to_show(int row, size_t count)
{
    const int display_row = display_index_for_queue(row);
    const int vis = visible_rows();
    if (vis <= 0)
        return;
    if (display_row < first_row_)
        first_row_ = display_row;
    else if (display_row >= first_row_ + vis)
        first_row_ = display_row - vis + 1;
    set_scroll_row(first_row_, count);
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
    const int vis = visible_rows();
    if (vis <= 0) {
        first_row_ = 0;
        return;
    }
    if (anchor < first_row_)
        first_row_ = anchor;
    else if (display_row >= first_row_ + vis)
        first_row_ = display_row - vis + 1;
    set_scroll_row(first_row_, count);
}

void PlaylistSidebar::clamp(size_t count, bool reset_scroll)
{
    const int n = static_cast<int>(count);
    const int total = total_rows(count);
    if (reset_scroll)
        first_row_ = 0;
    const int max_first = std::max(0, total - visible_rows());
    first_row_ = std::clamp(first_row_, 0, max_first);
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
        if (!need_scrollbar(count))
            return hit;
        const RECT thumb = scrollbar_thumb_rect(count);
        if (pt.y >= thumb.top && pt.y < thumb.bottom) {
            hit.kind = PlaylistHit::Scrollbar;
            hit.row = pt.y - thumb.top;
        } else if (pt.y >= rows.top && pt.y < rows.bottom) {
            hit.kind = PlaylistHit::ScrollTrack;
            hit.row = pt.y;
        }
        return hit;
    }
    if (row_h_ <= 0)
        return hit;
    const int display_row = first_row_ + (pt.y - rows.top) / row_h_;
    const int total = total_rows(count);
    if (display_row >= 0 && display_row < total) {
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(display_row)];
            if (!dr.header && dr.queue_index >= 0) {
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
    return total_rows(count) > visible_rows();
}

RECT PlaylistSidebar::scrollbar_thumb_rect(size_t count) const
{
    const RECT rows = rows_rect();
    const int view_h = std::max<int>(0, rows.bottom - rows.top);
    const int total = std::max(1, total_rows(count));
    const int vis = visible_rows();
    const int min_h = MulDiv(kMinThumbLogical, dpi_, 96);
    int thumb_h = std::max(min_h, static_cast<int>(static_cast<long long>(view_h) *
                                                   std::min(vis, total) / total));
    thumb_h = std::min(thumb_h, view_h);
    const int max_first = std::max(0, total - vis);
    int top = rows.top;
    if (max_first > 0 && view_h > thumb_h) {
        const int first = std::clamp(first_row_, 0, max_first);
        top += static_cast<int>(static_cast<long long>(view_h - thumb_h) * first / max_first);
    }
    const int width = MulDiv(4, dpi_, 96);
    const int right = bounds_.right - MulDiv(4, dpi_, 96);
    return RECT{ right - width, top, right, top + thumb_h };
}

int PlaylistSidebar::scroll_from_thumb_top(int thumb_top, size_t count) const
{
    const RECT rows = rows_rect();
    const RECT thumb = scrollbar_thumb_rect(count);
    const int travel = (rows.bottom - rows.top) - (thumb.bottom - thumb.top);
    const int total = total_rows(count);
    const int max_first = std::max(0, total - visible_rows());
    if (travel <= 0 || max_first <= 0)
        return 0;
    const double frac = std::clamp(static_cast<double>(thumb_top - rows.top) / travel, 0.0, 1.0);
    return static_cast<int>(std::lround(frac * max_first));
}

void PlaylistSidebar::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
}

void PlaylistSidebar::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                            const QueueRowModel& model, bool clear_hover, bool clear_pressed) const
{
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    auto S = [&canvas](int v) { return canvas.s(v); };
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
                    tr.right -= S(10);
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
    const int current = model.queue_current_index();

    // Header: small uppercase title, count, Clear text button.
    {
        const int left = header.left + S(full_mode_ ? 16 : 14);
        const SIZE title_sz = canvas.text_size(fonts.section, L"PLAYLIST");
        RECT tr{ left, header.top, left + title_sz.cx + S(4), header.bottom };
        canvas.text(fonts.section, L"PLAYLIST", tr, DT_LEFT, theme.text2);

        const std::wstring count_text =
            format_number(static_cast<uint64_t>(count)) + (count == 1 ? L" track" : L" tracks");
        const int count_left = left + title_sz.cx + S(10);
        const int count_right = clear_rect_.left - S(8);
        if (count_right - count_left > S(28)) {
            RECT cr{ count_left, header.top, count_right, header.bottom };
            canvas.text(fonts.small, count_text, cr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        }

        const bool enabled = count > 0;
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

    if (count == 0) {
        if (full_mode_) {
            const int cx = (rows.left + rows.right) / 2;
            const int cy = (rows.top + rows.bottom) / 2;
            const int half = std::max<int>(0, (rows.right - rows.left) / 2 - S(24));
            RECT tr{ cx - half, cy - S(48), cx + half, cy - S(20) };
            canvas.text(fonts.title, L"Playlist is empty", tr, DT_CENTER | DT_END_ELLIPSIS,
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
        RECT h1{ cx - half, cy - S(10), cx + half, cy + S(10) };
        canvas.text(fonts.small, L"Double-click a track or right-click >", h1,
                    DT_CENTER | DT_END_ELLIPSIS, theme.text2);
        RECT h2{ cx - half, cy + S(10), cx + half, cy + S(30) };
        canvas.text(fonts.small, L"Add to Queue", h2, DT_CENTER | DT_END_ELLIPSIS, theme.text2);
        return;
    }

    const int vis = visible_rows();
    const int total = total_rows(static_cast<size_t>(count));
    const int first = std::clamp(first_row_, 0, std::max(0, total - vis));
    const int content_left = rows.left + S(full_mode_ ? 12 : 6);
    const int content_right = rows.right - gutter_ - S(4);
    const int pad = S(8);

    std::wstring scratch_title;
    wchar_t buf_duration[32];
    wchar_t buf_number[24];
    wchar_t buf_ext[16];

    for (int d = first; d < total && d - first < vis; ++d) {
        const int y0 = rows.top + (d - first) * row_h_;
        const int y1 = y0 + row_h_;
        int r = d;
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(d)];
            if (dr.header) {
                canvas.fill_rect(content_left, y0 + S(1), content_right, y1 - S(1),
                                 style_header_bg(theme));
                canvas.fill_rect(content_left, y0 + S(1), content_right, y0 + S(2), theme.border);
                canvas.fill_rect(content_left + S(6), y0 + S(7), content_left + S(8), y1 - S(7),
                                 theme.accent);
                RECT lr{ content_left + S(14), y0, content_right - S(8), y1 };
                canvas.text(fonts.small_strong, dr.label, lr, DT_LEFT | DT_END_ELLIPSIS,
                            theme.text);
                continue;
            }
            r = dr.queue_index;
        }
        const Track* track = model.queue_track(static_cast<size_t>(r));
        if (!track)
            continue;
        const bool is_sel = (r == selected_);
        const bool is_current = (r == current);
        const bool is_hover = (r == hover_);

        COLORREF fill = theme.card;
        bool has_fill = false;
        if (is_sel) {
            fill = style_selected_card(theme);
            has_fill = true;
        } else if (is_current) {
            fill = style_current_row(theme);
            has_fill = true;
        } else if (is_hover) {
            fill = style_hover_card(theme);
            has_fill = true;
        } else if ((r & 1) != 0) {
            fill = style_alt_row(theme);
            has_fill = true;
        }
        if (full_mode_ || has_fill) {
            canvas.round_fill(content_left, y0 + S(1), content_right, y1 - S(1), S(6),
                              full_mode_ && !has_fill ? theme.card : fill);
        }
        if (is_current) {
            canvas.fill_rect(content_left + S(3), y0 + S(6),
                             content_left + S(3) + S(2), y1 - S(6), theme.accent);
        }

        const std::wstring* title = &track->title;
        if (title->empty()) {
            fill_fallback_title(*track, scratch_title);
            title = &scratch_title;
        }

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
                swprintf(buf_number, 24, L"%d", r + 1);
                RECT nr = col_rect(FCOL_NUMBER);
                nr.right -= S(10);
                canvas.text(fonts.small, buf_number, nr, DT_RIGHT,
                            is_current ? theme.accent : theme.text2);
            }
            if (col_visible(FCOL_TITLE)) {
                RECT tr = col_rect(FCOL_TITLE);
                tr.left += S(8);
                canvas.text(is_current ? fonts.body_strong : fonts.body, *title, tr,
                            DT_LEFT | DT_END_ELLIPSIS, theme.text);
            }
            if (col_visible(FCOL_ARTIST)) {
                RECT ar = col_rect(FCOL_ARTIST);
                ar.left += S(8);
                canvas.text(fonts.small, track->artist, ar, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
            }
            if (col_visible(FCOL_ALBUM)) {
                RECT alr = col_rect(FCOL_ALBUM);
                alr.left += S(8);
                canvas.text(fonts.small, track->album, alr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
            }
            if (col_visible(FCOL_FORMAT)) {
                format_ext_buf(*track, buf_ext, 16);
                RECT fr = col_rect(FCOL_FORMAT);
                fr.left += S(8);
                canvas.text(fonts.small, buf_ext, fr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
            }
            if (col_visible(FCOL_DURATION)) {
                format_duration_buf(track->duration_sec, buf_duration, 32);
                RECT dr = col_rect(FCOL_DURATION);
                dr.right -= S(8);
                canvas.text(fonts.small, buf_duration, dr, DT_RIGHT, theme.text2);
            }
            continue;
        }

        // Narrow sidebar: position, title + artist, duration.
        const int num_left = content_left + pad;
        const int num_w = S(24);
        swprintf(buf_number, 24, L"%d", r + 1);
        RECT nr{ num_left, y0, num_left + num_w, y1 };
        canvas.text(fonts.small, buf_number, nr, DT_RIGHT,
                    is_current ? theme.accent : theme.text2);

        const int dur_w = S(40);
        const int dur_right = content_right - pad;
        RECT dr{ dur_right - dur_w, y0, dur_right, y1 };
        format_duration_buf(track->duration_sec, buf_duration, 32);
        canvas.text(fonts.small, buf_duration, dr, DT_RIGHT, theme.text2);

        const int mid_left = num_left + num_w + S(6);
        const int mid_right = dr.left - S(6);
        const int mid_w = mid_right - mid_left;
        if (mid_w < S(24))
            continue;

        const bool show_artist = mid_w >= S(132) && !track->artist.empty();
        int title_right = mid_right;
        if (show_artist) {
            const int title_w = std::max(S(36), mid_w * 58 / 100);
            title_right = mid_left + title_w;
        }
        RECT title_rect{ mid_left, y0, title_right, y1 };
        canvas.text(is_current ? fonts.body_strong : fonts.body, *title, title_rect,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text);

        if (show_artist && mid_right - (title_right + S(6)) > S(20)) {
            RECT artist_rect{ title_right + S(6), y0, mid_right, y1 };
            canvas.text(fonts.small, track->artist, artist_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text2);
        }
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
        const int line_y = rows.top + (display_pos - first) * row_h_;
        if (line_y >= rows.top && line_y <= rows.bottom) {
            const int lo = static_cast<int>(rows.top) + 1;
            const int hi = std::max(lo, static_cast<int>(rows.bottom) - 1);
            const int ly = std::clamp(line_y, lo, hi);
            const int half = std::max(1, S(1));
            canvas.fill_rect(content_left, ly - half, content_right, ly + half, theme.accent);
        }
    }

    // Scrollbar thumb.
    if (need_scrollbar(model.queue_size())) {
        const RECT thumb = scrollbar_thumb_rect(model.queue_size());
        COLORREF thumb_color = theme.track;
        if (scrollbar_drag_)
            thumb_color = theme.accent;
        else if (scrollbar_hot_)
            thumb_color = blend_color(theme.track, theme.text, 0.35);
        canvas.round_fill(thumb.left, thumb.top, thumb.right, thumb.bottom, S(2), thumb_color);
    }
}
