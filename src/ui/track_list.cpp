#include "track_list.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>

namespace {

const std::wstring kColumnLabels[COL_COUNT] = {
    L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format", L"Bitrate", L"Size", L"Path"
};

const std::wstring kExplorerLabels[kExplorerColumnCount] = {
    L"Name", L"Title", L"Artist", L"Album", L"Duration", L"Format", L"Bitrate", L"Size"
};

const bool kColumnRight[COL_COUNT] = {
    true, false, false, false, true, false, true, true, false
};

const bool kExplorerRight[kExplorerColumnCount] = {
    false, false, false, false, true, false, true, true
};

bool equal_ci(const std::wstring& a, const std::wstring& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::towlower(a[i]) != std::towlower(b[i]))
            return false;
    }
    return true;
}

// Fixed logical widths for the non-flexible columns; #, Duration, Format,
// Bitrate and Size stay readable while Title/Artist/Album/Path share the rest.
const int kFixedLogical[COL_COUNT] = { 40, 0, 0, 0, 58, 56, 72, 72, 0 };
const int kFlexWeight[COL_COUNT] = { 0, 30, 22, 20, 0, 0, 0, 0, 28 };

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

void format_bitrate_buf(uint32_t kbps, wchar_t* out, size_t size)
{
    if (kbps == 0) {
        if (size)
            out[0] = L'\0';
        return;
    }
    swprintf(out, size, L"%u kbps", static_cast<unsigned>(kbps));
}

void format_size_buf(uint64_t bytes, wchar_t* out, size_t size)
{
    if (bytes < 1024) {
        swprintf(out, size, L"%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ull * 1024ull) {
        swprintf(out, size, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else if (bytes < 1024ull * 1024ull * 1024ull) {
        swprintf(out, size, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    } else {
        swprintf(out, size, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
    }
}

void format_ext_buf(const Track& track, wchar_t* out, size_t size)
{
    std::wstring_view ext(track.format_ext);
    if (ext.empty()) {
        const size_t slash = track.path.find_last_of(L"\\/");
        const size_t dot = track.path.find_last_of(L'.');
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash))
            ext = std::wstring_view(track.path).substr(dot + 1);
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

} // namespace

int track_sort_column_for_ui(int ui_column)
{
    switch (ui_column) {
    case COL_TITLE: return 0;
    case COL_ARTIST: return 1;
    case COL_ALBUM: return 2;
    case COL_DURATION: return 3;
    case COL_FORMAT: return 4;
    case COL_PATH: return 5;
    default: return -1;
    }
}

int track_ui_column_for_sort(int sort_column)
{
    switch (sort_column) {
    case 0: return COL_TITLE;
    case 1: return COL_ARTIST;
    case 2: return COL_ALBUM;
    case 3: return COL_DURATION;
    case 4: return COL_FORMAT;
    case 5: return COL_PATH;
    default: return -1;
    }
}

const wchar_t* track_list_column_label(int column)
{
    if (column < 0 || column >= COL_COUNT)
        return L"";
    return kColumnLabels[column].c_str();
}

const wchar_t* explorer_column_label(int column)
{
    if (column < 0 || column >= kExplorerColumnCount)
        return L"";
    return kExplorerLabels[column].c_str();
}

uint32_t track_list_column_bit(int column)
{
    if (column < 0 || column >= COL_COUNT)
        return 0;
    return 1u << static_cast<unsigned>(column);
}

void TrackList::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void TrackList::set_fonts(const UiFonts& fonts)
{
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
        custom_widths_.push_back(std::clamp(value, 20, 2000));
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
    const int ncols = explorer_mode_ ? kExplorerColumnCount : COL_COUNT;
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
                std::clamp(static_cast<int>(std::lround((r.right - r.left) / scale)), 20, 2000);
        } else {
            const int base = explorer_mode_
                                 ? (i == 0 ? 220 : (i >= 4 ? 60 : 140))
                                 : (kFixedLogical[i] > 0 ? kFixedLogical[i] : 140);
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
    const int left = bounds_.left + MulDiv(12, dpi_, 96);
    const int right = bounds_.right - gutter_ - MulDiv(12, dpi_, 96);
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
            std::clamp(static_cast<int>(std::lround(next_new_px / scale)), min_logical, 2000);
    } else {
        long long other_px = 0;
        for (int i = 0; i < ncols; ++i) {
            if (i == column || !column_visible(i))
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

std::vector<int> TrackList::auto_fit_widths(const TrackRowModel& model,
                                            const ExplorerRowModel* explorer) const
{
    const bool exp = explorer_mode_;
    const int ncols = exp ? kExplorerColumnCount : COL_COUNT;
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
        const wchar_t* label = exp ? kExplorerLabels[c].c_str() : kColumnLabels[c].c_str();
        const bool sortable = exp || track_sort_column_for_ui(c) >= 0;
        grow_text(c, fonts_.column, label, header_extra + (sortable ? MulDiv(12, dpi_, 96) : 0));
    }
    const int icon_extra = MulDiv(24, dpi_, 96);
    const size_t count = model.row_count();
    const size_t max_samples = 600;
    const size_t step = count > max_samples ? (count + max_samples - 1) / max_samples : 1;
    size_t sampled = 0;
    wchar_t buf[64];
    for (size_t r = 0; r < count && sampled < max_samples; r += step, ++sampled) {
        if (exp && explorer) {
            const ExplorerEntry& entry = explorer->explorer_entry(r);
            if (entry.is_folder) {
                grow_text(0, fonts_.body, entry.name, icon_extra);
                if (explorer->explorer_top_level())
                    grow_text(1, fonts_.small, entry.full_path, 0);
                continue;
            }
            const Track* track = explorer->explorer_track_at(r);
            if (!track)
                continue;
            grow_text(0, fonts_.body_strong, entry.name, 0);
            std::wstring fallback;
            fill_fallback_title(*track, fallback);
            if (!track->title.empty() && !equal_ci(track->title, fallback))
                grow_text(1, fonts_.body, track->title, 0);
            grow_text(2, fonts_.body, track->artist, 0);
            grow_text(3, fonts_.body, track->album, 0);
            format_duration_buf(track->duration_sec, buf, 64);
            grow_text(4, fonts_.time, buf, 0);
            format_ext_buf(*track, buf, 64);
            grow_text(5, fonts_.small_strong, buf, 0);
            format_bitrate_buf(track->bitrate_kbps, buf, 64);
            grow_text(6, fonts_.small, buf, 0);
            format_size_buf(track->file_size, buf, 64);
            grow_text(7, fonts_.small, buf, 0);
            continue;
        }
        const Track& track = model.row_track(r);
        swprintf(buf, 64, L"%d", model.row_number(r));
        grow_text(COL_NUMBER, fonts_.small, buf, 0);
        std::wstring title = track.title;
        if (title.empty())
            fill_fallback_title(track, title);
        grow_text(COL_TITLE, fonts_.body_strong, title, 0);
        grow_text(COL_ARTIST, fonts_.body,
                  track.artist.empty() ? std::wstring(L"Unknown Artist") : track.artist, 0);
        grow_text(COL_ALBUM, fonts_.body,
                  track.album.empty() ? std::wstring(L"Unknown Album") : track.album, 0);
        format_duration_buf(track.duration_sec, buf, 64);
        grow_text(COL_DURATION, fonts_.time, buf, 0);
        format_ext_buf(track, buf, 64);
        grow_text(COL_FORMAT, fonts_.small_strong, buf, 0);
        format_bitrate_buf(track.bitrate_kbps, buf, 64);
        grow_text(COL_BITRATE, fonts_.small, buf, 0);
        format_size_buf(track.file_size, buf, 64);
        grow_text(COL_SIZE, fonts_.small, buf, 0);
        grow_text(COL_PATH, fonts_.small, track.path, 0);
    }

    std::vector<int> widths(static_cast<size_t>(ncols), 80);
    for (int c = 0; c < ncols; ++c) {
        const int px = std::max(need[c], MulDiv(32, dpi_, 96));
        const int logical = scale > 0.0
                                ? static_cast<int>(std::ceil(static_cast<double>(px) / scale))
                                : px;
        widths[static_cast<size_t>(c)] =
            std::clamp(logical, 28, (c == COL_PATH || (exp && c == 1 && explorer &&
                                                       explorer->explorer_top_level()))
                                        ? 420
                                        : 600);
    }
    return widths;
}

void TrackList::set_sections(const std::vector<TrackListSection>& sections, size_t row_count)
{
    if (sections.size() == sections_.size() && row_count == mapped_rows_) {
        bool same = true;
        for (size_t i = 0; i < sections.size(); ++i) {
            if (sections[i].row_start != sections_[i].row_start ||
                sections[i].label != sections_[i].label) {
                same = false;
                break;
            }
        }
        if (same)
            return;
    }
    sections_ = sections;
    rebuild_display_rows(row_count);
}

void TrackList::rebuild_display_rows(size_t row_count)
{
    mapped_rows_ = row_count;
    display_rows_.clear();
    row_to_display_.clear();
    if (sections_.empty() || row_count == 0)
        return;
    row_to_display_.assign(row_count, -1);
    size_t next_section = 0;
    for (int row = 0; row < static_cast<int>(row_count); ++row) {
        while (next_section < sections_.size() && sections_[next_section].row_start < row)
            ++next_section;
        if (next_section < sections_.size() && sections_[next_section].row_start == row) {
            DisplayRow header;
            header.header = true;
            header.label = sections_[next_section].label;
            display_rows_.push_back(std::move(header));
            ++next_section;
        }
        DisplayRow display_row;
        display_row.row = row;
        row_to_display_[static_cast<size_t>(row)] = static_cast<int>(display_rows_.size());
        display_rows_.push_back(std::move(display_row));
    }
    const int total = static_cast<int>(display_rows_.size());
    const int max_first = std::max(0, total - visible_rows());
    first_row_ = std::clamp(first_row_, 0, max_first);
}

int TrackList::display_index_for_row(int row) const
{
    if (display_rows_.empty())
        return row;
    if (row >= 0 && static_cast<size_t>(row) < row_to_display_.size())
        return row_to_display_[static_cast<size_t>(row)];
    return -1;
}

int TrackList::total_rows(size_t row_count) const
{
    if (!display_rows_.empty())
        return static_cast<int>(display_rows_.size());
    return static_cast<int>(row_count);
}

void TrackList::set_explorer_mode(bool on)
{
    if (explorer_mode_ == on)
        return;
    explorer_mode_ = on;
    sections_.clear();
    display_rows_.clear();
    row_to_display_.clear();
    mapped_rows_ = 0;
    relayout();
}

bool TrackList::column_visible(int column) const
{
    if (explorer_mode_) {
        if (column < 0 || column >= kExplorerColumnCount)
            return false;
        if ((visible_mask_ & kExplorerColumnsMask) == 0)
            return column == 0; // never hide every explorer column
        return (visible_mask_ & (1u << static_cast<unsigned>(column))) != 0;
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

    const int left = bounds_.left + MulDiv(12, dpi_, 96);
    const int right = bounds_.right - gutter_ - MulDiv(12, dpi_, 96);
    const int avail = right - left;
    if (avail <= 0)
        return;

    const bool exp = explorer_mode_;
    const int ncols = exp ? kExplorerColumnCount : COL_COUNT;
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
        if (total > avail) {
            int remaining = avail;
            for (int i = 0; i < ncols; ++i) {
                if (!column_visible(i))
                    continue;
                const int next = static_cast<int>((static_cast<long long>(widths[i]) * avail) / total);
                widths[i] = std::max(1, std::min(remaining, next));
                remaining -= widths[i];
            }
        }
        int x = left;
        for (int i = 0; i < ncols; ++i) {
            if (!column_visible(i))
                continue;
            columns_[i] = { x, bounds_.top, x + widths[i], bounds_.top + header_h_ };
            x += widths[i];
        }
        return;
    }

    // Compact fixed widths when the pane is narrow (minimum window size) so
    // the flexible columns keep a readable share of the row.
    const bool compact = avail < static_cast<int>(640.0 * fs * dpi_ / 96.0);
    static const int kCompactFixed[COL_COUNT] = { 34, 0, 0, 0, 60, 48, 62, 60, 0 };
    static const int kExpFixed[kExplorerColumnCount] = { 0, 0, 0, 0, 58, 56, 72, 72 };
    static const int kExpCompactFixed[kExplorerColumnCount] = { 0, 0, 0, 0, 52, 46, 60, 58 };
    static const int kExpWeight[kExplorerColumnCount] = { 36, 26, 20, 20, 0, 0, 0, 0 };

    auto base_fixed_for = [&](int i) -> int {
        if (exp)
            return compact ? kExpCompactFixed[i] : kExpFixed[i];
        return compact ? kCompactFixed[i] : kFixedLogical[i];
    };
    auto sample_for = [&](int i) -> const wchar_t* {
        if (exp) {
            switch (i) {
            case 4: return L"1:29:45";
            case 5: return L"FLAC";
            case 6: return L"1024 kbps";
            case 7: return L"32.2 MB";
            default: return nullptr;
            }
        }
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
        int need = 0;
        const wchar_t* label = exp ? kExplorerLabels[i].c_str() : kColumnLabels[i].c_str();
        need = static_cast<int>(text_measure(fonts_.column, label).cx);
        if (const wchar_t* sample = sample_for(i)) {
            need = std::max(need, static_cast<int>(text_measure(fonts_.body, sample).cx));
        }
        // column_text_rect pads 6 px per side; keep 2 extra px of air.
        const int pad = MulDiv(14, dpi_, 96);
        return std::max(scaled, need + pad);
    };
    auto weight_for = [&](int i) -> int { return exp ? kExpWeight[i] : kFlexWeight[i]; };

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

    int x = left;
    for (int i = 0; i < ncols; ++i) {
        if (!column_visible(i))
            continue;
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

void TrackList::normalize_size(size_t row_count)
{
    const int count = static_cast<int>(row_count);
    if (count <= 0) {
        selected_.clear();
        focus_ = -1;
        anchor_ = -1;
        return;
    }
    selected_.resize(row_count, 0);
    if (focus_ >= count)
        focus_ = count - 1;
    if (anchor_ >= count)
        anchor_ = count - 1;
}

bool TrackList::is_selected(int row) const
{
    return row >= 0 && static_cast<size_t>(row) < selected_.size() && selected_[static_cast<size_t>(row)] != 0;
}

int TrackList::selected_count() const
{
    int total = 0;
    for (uint8_t value : selected_) {
        if (value)
            ++total;
    }
    return total;
}

int TrackList::first_selected_row() const
{
    const int count = static_cast<int>(selected_.size());
    for (int r = 0; r < count; ++r) {
        if (selected_[static_cast<size_t>(r)])
            return r;
    }
    return -1;
}

std::vector<int> TrackList::selected_rows() const
{
    std::vector<int> rows;
    const int count = static_cast<int>(selected_.size());
    for (int r = 0; r < count; ++r) {
        if (selected_[static_cast<size_t>(r)])
            rows.push_back(r);
    }
    return rows;
}

void TrackList::select_single(int row, size_t row_count, bool ensure_visible)
{
    normalize_size(row_count);
    const int count = static_cast<int>(row_count);
    if (count <= 0 || row < 0) {
        clear_selection();
        return;
    }
    row = std::clamp(row, 0, count - 1);
    std::fill(selected_.begin(), selected_.end(), static_cast<uint8_t>(0));
    selected_[static_cast<size_t>(row)] = 1;
    focus_ = row;
    anchor_ = row;
    if (ensure_visible)
        scroll_to_show(focus_, row_count);
}

void TrackList::set_selection(const std::vector<int>& rows, int focus, int anchor, size_t row_count)
{
    normalize_size(row_count);
    const int count = static_cast<int>(row_count);
    std::fill(selected_.begin(), selected_.end(), static_cast<uint8_t>(0));
    for (int r : rows) {
        if (r >= 0 && r < count)
            selected_[static_cast<size_t>(r)] = 1;
    }
    focus_ = (focus >= 0 && focus < count) ? focus : -1;
    anchor_ = (anchor >= 0 && anchor < count) ? anchor : focus_;
    if (focus_ < 0)
        focus_ = first_selected_row();
    if (anchor_ < 0)
        anchor_ = focus_;
}

void TrackList::select_range(int anchor, int row, bool additive, size_t row_count)
{
    normalize_size(row_count);
    const int count = static_cast<int>(row_count);
    if (count <= 0 || row < 0 || row >= count)
        return;
    row = std::clamp(row, 0, count - 1);
    if (!additive)
        std::fill(selected_.begin(), selected_.end(), static_cast<uint8_t>(0));
    if (anchor < 0 || anchor >= count)
        anchor = row;
    const int lo = std::min(anchor, row);
    const int hi = std::max(anchor, row);
    for (int r = lo; r <= hi; ++r)
        selected_[static_cast<size_t>(r)] = 1;
    focus_ = row;
    anchor_ = anchor;
    scroll_to_show(focus_, row_count);
}

void TrackList::toggle_row(int row, size_t row_count)
{
    normalize_size(row_count);
    const int count = static_cast<int>(row_count);
    if (row < 0 || row >= count)
        return;
    selected_[static_cast<size_t>(row)] = selected_[static_cast<size_t>(row)] ? 0 : 1;
    focus_ = row;
    anchor_ = row;
}

void TrackList::select_all(size_t row_count)
{
    normalize_size(row_count);
    if (selected_.empty())
        return;
    std::fill(selected_.begin(), selected_.end(), static_cast<uint8_t>(1));
    if (focus_ < 0)
        focus_ = 0;
    if (anchor_ < 0)
        anchor_ = 0;
}

void TrackList::clear_selection()
{
    std::fill(selected_.begin(), selected_.end(), static_cast<uint8_t>(0));
    focus_ = -1;
    anchor_ = -1;
}

void TrackList::set_marquee(bool active, const RECT& rect)
{
    marquee_active_ = active;
    marquee_rect_ = active ? rect : RECT{};
}

void TrackList::set_hover(int row)
{
    hover_ = row;
}

void TrackList::set_scroll_row(int row, size_t row_count)
{
    const int total = total_rows(row_count);
    const int max_first = std::max(0, total - visible_rows());
    first_row_ = std::clamp(row, 0, max_first);
}

void TrackList::scroll_rows(int delta, size_t row_count)
{
    set_scroll_row(first_row_ + delta, row_count);
}

void TrackList::scroll_to_show(int row, size_t row_count)
{
    const int vis = visible_rows();
    if (vis <= 0)
        return;
    const int display_row = display_index_for_row(row);
    if (display_row < 0)
        return;
    if (display_row < first_row_)
        first_row_ = display_row;
    else if (display_row >= first_row_ + vis)
        first_row_ = display_row - vis + 1;
    set_scroll_row(first_row_, row_count);
}

void TrackList::clamp(size_t row_count, bool reset_scroll)
{
    if (row_count != mapped_rows_ && !sections_.empty())
        rebuild_display_rows(row_count);
    const int count = static_cast<int>(row_count);
    if (reset_scroll)
        first_row_ = 0;
    const int total = total_rows(row_count);
    const int max_first = std::max(0, total - visible_rows());
    first_row_ = std::clamp(first_row_, 0, max_first);
    if (count == 0) {
        selected_.clear();
        focus_ = -1;
        anchor_ = -1;
    } else {
        normalize_size(row_count);
    }
    if (hover_ >= count)
        hover_ = -1;
}

void TrackList::reset()
{
    selected_.clear();
    focus_ = -1;
    anchor_ = -1;
    hover_ = -1;
    first_row_ = 0;
    scrollbar_hot_ = false;
    scrollbar_drag_ = false;
    marquee_active_ = false;
    marquee_rect_ = RECT{};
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

RECT TrackList::column_text_rect(int column) const
{
    if (column < 0 || column >= COL_COUNT)
        return RECT{};
    const int pad = MulDiv(6, dpi_, 96);
    RECT r = columns_[column];
    r.left += pad;
    r.right -= pad;
    return r;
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
        if (!need_scrollbar(row_count))
            return hit;
        const RECT thumb = scrollbar_thumb_rect(row_count);
        if (pt.y >= thumb.top && pt.y < thumb.bottom) {
            hit.kind = TrackListHit::Scrollbar;
            hit.row = pt.y - thumb.top;
        } else if (pt.y >= rows.top && pt.y < rows.bottom) {
            hit.kind = TrackListHit::ScrollTrack;
            hit.row = pt.y;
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
    return total_rows(row_count) > visible_rows();
}

RECT TrackList::scrollbar_thumb_rect(size_t row_count) const
{
    const RECT rows = rows_rect();
    const int view_h = std::max<int>(0, rows.bottom - rows.top);
    const int count = std::max(1, total_rows(row_count));
    const int vis = visible_rows();
    const int min_h = MulDiv(kMinThumbLogical, dpi_, 96);
    int thumb_h = std::max(min_h, static_cast<int>(static_cast<long long>(view_h) *
                                                   std::min(vis, count) / count));
    thumb_h = std::min(thumb_h, view_h);
    const int max_first = std::max(0, count - vis);
    int top = rows.top;
    if (max_first > 0 && view_h > thumb_h) {
        const int first = std::clamp(first_row_, 0, max_first);
        top += static_cast<int>(static_cast<long long>(view_h - thumb_h) * first / max_first);
    }
    const int width = MulDiv(4, dpi_, 96);
    const int right = bounds_.right - MulDiv(4, dpi_, 96);
    return RECT{ right - width, top, right, top + thumb_h };
}

int TrackList::scroll_from_thumb_top(int thumb_top, size_t row_count) const
{
    const RECT rows = rows_rect();
    const RECT thumb = scrollbar_thumb_rect(row_count);
    const int travel = (rows.bottom - rows.top) - (thumb.bottom - thumb.top);
    const int count = total_rows(row_count);
    const int max_first = std::max(0, count - visible_rows());
    if (travel <= 0 || max_first <= 0)
        return 0;
    const double frac = std::clamp(static_cast<double>(thumb_top - rows.top) / travel, 0.0, 1.0);
    return static_cast<int>(std::lround(frac * max_first));
}

void TrackList::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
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

void TrackList::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                      const TrackRowModel& model, int sort_column, bool sort_desc,
                      int hover_column, bool playing, const TrackListEmptyState& empty,
                      const ExplorerRowModel* explorer) const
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

    const int sorted_ui =
        exp ? ((sort_column >= 0 && sort_column < kExplorerColumnCount) ? sort_column : -1)
            : track_ui_column_for_sort(sort_column);
    for (int c = 0; c < ncols; ++c) {
        if (!column_visible(c))
            continue;
        const RECT col = columns_[c];
        if (col.right <= col.left)
            continue;
        const bool sortable = exp || track_sort_column_for_ui(c) >= 0;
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
        const std::wstring& label = exp ? kExplorerLabels[c] : kColumnLabels[c];
        const bool right_aligned = exp ? kExplorerRight[c] : kColumnRight[c];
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
    canvas.fill_rect(rows.left, rows.top, rows.right, rows.bottom, theme.card);

    const int count = static_cast<int>(model.row_count());
    if (count == 0) {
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
    const int content_left = rows.left + canvas.s(4);
    const int content_right = rows.right - gutter_ - canvas.s(4);

    auto paint_section_header = [&](int y0, int y1, const std::wstring& label) {
        canvas.fill_rect(content_left, y0 + canvas.s(1), content_right, y1 - canvas.s(1),
                         style_header_bg(theme));
        canvas.fill_rect(content_left, y0 + canvas.s(1), content_right, y0 + canvas.s(2),
                         theme.border);
        canvas.fill_rect(content_left + canvas.s(6), y0 + canvas.s(7),
                         content_left + canvas.s(8), y1 - canvas.s(7), theme.accent);
        RECT lr{ content_left + canvas.s(14), y0, content_right - canvas.s(8), y1 };
        canvas.text(fonts.small_strong, label, lr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
    };

    auto paint_row_bg = [&](int r, int y0, int y1, bool is_sel, bool is_focused,
                            bool is_current, bool is_hover) {
        COLORREF fill = theme.card;
        bool has_fill = false;
        if (is_sel) {
            fill = is_focused ? style_selected_focus_card(theme) : style_selected_card(theme);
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
        if (has_fill) {
            canvas.round_fill(content_left, y0 + canvas.s(1), content_right, y1 - canvas.s(1),
                              canvas.s(6), fill);
        }
        if (is_current) {
            canvas.fill_rect(content_left + canvas.s(3), y0 + canvas.s(6),
                             content_left + canvas.s(3) + canvas.s(2), y1 - canvas.s(6),
                             theme.accent);
        }
    };

    if (exp && explorer) {
        // Explorer rows: folders first (Name + folder glyph), then audio files
        // with name-first columns.
        std::wstring scratch_title;
        wchar_t buf_duration[32];
        wchar_t buf_bitrate[32];
        wchar_t buf_size[32];
        wchar_t buf_ext[16];
        const bool top_level = explorer->explorer_top_level();

        for (int d = first; d < total && d - first < vis; ++d) {
            const int y0 = rows.top + (d - first) * row_h_;
            const int y1 = y0 + row_h_;
            int r = d;
            if (!display_rows_.empty()) {
                const DisplayRow& dr = display_rows_[static_cast<size_t>(d)];
                if (dr.header) {
                    paint_section_header(y0, y1, dr.label);
                    continue;
                }
                r = dr.row;
            }
            const bool is_sel = is_selected(r);
            const bool is_focused = is_sel && r == focus_;
            const bool is_current = explorer->explorer_row_is_current(static_cast<size_t>(r));
            const bool is_hover = (r == hover_) && !marquee_active_;
            paint_row_bg(r, y0, y1, is_sel, is_focused, is_current, is_hover);

            const ExplorerEntry& entry = explorer->explorer_entry(static_cast<size_t>(r));
            if (entry.is_folder) {
                for (int c = 0; c < kExplorerColumnCount; ++c) {
                    if (!column_visible(c))
                        continue;
                    const RECT col = columns_[c];
                    if (col.right - col.left < canvas.s(10))
                        continue;
                    RECT tr{ col.left + pad, y0, col.right - pad, y1 };
                    if (c == 0) {
                        const int icon_w = canvas.s(20);
                        const int icon_right = std::min(tr.left + icon_w, tr.right);
                        RECT gr{ tr.left, y0, icon_right, y1 };
                        canvas.text(fonts.icons, glyph::kFolder, gr, DT_CENTER, theme.accent);
                        RECT nr{ std::min<int>(icon_right + canvas.s(4), static_cast<int>(tr.right)),
                                 y0, tr.right, y1 };
                        if (nr.right > nr.left)
                            canvas.text(fonts.body, entry.name, nr, DT_LEFT | DT_END_ELLIPSIS,
                                        theme.text);
                    } else if (c == 1 && top_level) {
                        canvas.text(fonts.small, entry.full_path, tr, DT_LEFT | DT_END_ELLIPSIS,
                                    theme.text2);
                    }
                }
                continue;
            }

            const Track* track = explorer->explorer_track_at(static_cast<size_t>(r));
            if (!track)
                continue;
            for (int c = 0; c < kExplorerColumnCount; ++c) {
                if (!column_visible(c))
                    continue;
                const RECT col = columns_[c];
                if (col.right - col.left < canvas.s(10))
                    continue;
                RECT tr{ col.left + pad, y0, col.right - pad, y1 };
                switch (c) {
                case 0:
                    canvas.text(is_current ? fonts.body_strong : fonts.body, entry.name, tr,
                                DT_LEFT | DT_END_ELLIPSIS, theme.text);
                    break;
                case 1:
                    if (!track->title.empty()) {
                        fill_fallback_title(*track, scratch_title);
                        if (!equal_ci(track->title, scratch_title))
                            canvas.text(fonts.body, track->title, tr, DT_LEFT | DT_END_ELLIPSIS,
                                        theme.text2);
                    }
                    break;
                case 2:
                    if (!track->artist.empty())
                        canvas.text(fonts.body, track->artist, tr, DT_LEFT | DT_END_ELLIPSIS,
                                    theme.text2);
                    break;
                case 3:
                    if (!track->album.empty())
                        canvas.text(fonts.body, track->album, tr, DT_LEFT | DT_END_ELLIPSIS,
                                    theme.text2);
                    break;
                case 4:
                    format_duration_buf(track->duration_sec, buf_duration, 32);
                    canvas.text(fonts.time, buf_duration, tr, DT_RIGHT, theme.text2);
                    break;
                case 5:
                    format_ext_buf(*track, buf_ext, 16);
                    canvas.text(fonts.small_strong, buf_ext, tr, DT_LEFT, theme.text2);
                    break;
                case 6:
                    format_bitrate_buf(track->bitrate_kbps, buf_bitrate, 32);
                    canvas.text(fonts.small, buf_bitrate, tr, DT_RIGHT, theme.text2);
                    break;
                case 7:
                    format_size_buf(track->file_size, buf_size, 32);
                    canvas.text(fonts.small, buf_size, tr, DT_RIGHT, theme.text2);
                    break;
                default:
                    break;
                }
            }
        }
    } else {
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
        int r = d;
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(d)];
            if (dr.header) {
                paint_section_header(y0, y1, dr.label);
                continue;
            }
            r = dr.row;
        }
        const bool is_sel = is_selected(r);
        const bool is_focused = is_sel && r == focus_;
        const bool is_current = model.row_is_current(static_cast<size_t>(r));
        const bool is_hover = (r == hover_) && !marquee_active_;
        paint_row_bg(r, y0, y1, is_sel, is_focused, is_current, is_hover);

        const Track& track = model.row_track(static_cast<size_t>(r));

        for (int c = 0; c < COL_COUNT; ++c) {
            if (!column_visible(c))
                continue;
            const RECT col = columns_[c];
            if (col.right - col.left < canvas.s(10))
                continue;
            RECT tr{ col.left + pad, y0, col.right - pad, y1 };

            switch (c) {
            case COL_NUMBER: {
                if (is_current) {
                    const int cx = (col.left + col.right) / 2;
                    const int cy = (y0 + y1) / 2;
                    if (playing) {
                        const int bar = canvas.s(2);
                        const int gap = canvas.s(2);
                        const int total = bar * 3 + gap * 2;
                        const int x0 = cx - total / 2;
                        const int bottom = cy + canvas.s(6);
                        const int h[3] = { canvas.s(7), canvas.s(12), canvas.s(5) };
                        for (int i = 0; i < 3; ++i) {
                            canvas.round_fill(x0 + i * (bar + gap), bottom - h[i],
                                              x0 + i * (bar + gap) + bar, bottom, canvas.s(1),
                                              theme.accent);
                        }
                    } else {
                        RECT gr{ col.left, y0, col.right, y1 };
                        canvas.text(fonts.icons, glyph::kPlay, gr, DT_CENTER, theme.accent);
                    }
                } else {
                    swprintf(buf_number, 24, L"%d", model.row_number(static_cast<size_t>(r)));
                    canvas.text(fonts.small, buf_number, tr, DT_RIGHT, theme.text2);
                }
                break;
            }
            case COL_TITLE: {
                const std::wstring* title = &track.title;
                if (title->empty()) {
                    fill_fallback_title(track, scratch_title);
                    title = &scratch_title;
                }
                canvas.text(is_current ? fonts.body_strong : fonts.body, *title, tr,
                            DT_LEFT | DT_END_ELLIPSIS, theme.text);
                break;
            }
            case COL_ARTIST: {
                if (track.artist.empty())
                    canvas.text(fonts.body, L"Unknown Artist", tr, DT_LEFT | DT_END_ELLIPSIS,
                                theme.text2);
                else
                    canvas.text(fonts.body, track.artist, tr, DT_LEFT | DT_END_ELLIPSIS,
                                is_current ? theme.text : blend_color(theme.text, theme.text2, 0.35));
                break;
            }
            case COL_ALBUM: {
                if (track.album.empty())
                    canvas.text(fonts.body, L"Unknown Album", tr, DT_LEFT | DT_END_ELLIPSIS,
                                theme.text2);
                else
                    canvas.text(fonts.body, track.album, tr, DT_LEFT | DT_END_ELLIPSIS,
                                theme.text2);
                break;
            }
            case COL_DURATION: {
                format_duration_buf(track.duration_sec, buf_duration, 32);
                canvas.text(fonts.time, buf_duration, tr, DT_RIGHT, theme.text2);
                break;
            }
            case COL_FORMAT: {
                format_ext_buf(track, buf_ext, 16);
                canvas.text(fonts.small_strong, buf_ext, tr, DT_LEFT, theme.text2);
                break;
            }
            case COL_BITRATE: {
                format_bitrate_buf(track.bitrate_kbps, buf_bitrate, 32);
                canvas.text(fonts.small, buf_bitrate, tr, DT_RIGHT, theme.text2);
                break;
            }
            case COL_SIZE: {
                format_size_buf(track.file_size, buf_size, 32);
                canvas.text(fonts.small, buf_size, tr, DT_RIGHT, theme.text2);
                break;
            }
            case COL_PATH: {
                canvas.text(fonts.small, track.path, tr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
                break;
            }
            default:
                break;
            }
        }
    }
    }

    // Scrollbar thumb.
    if (need_scrollbar(model.row_count())) {
        const RECT thumb = scrollbar_thumb_rect(model.row_count());
        COLORREF thumb_color = theme.track;
        if (scrollbar_drag_)
            thumb_color = theme.accent;
        else if (scrollbar_hot_)
            thumb_color = blend_color(theme.track, theme.text, 0.35);
        canvas.round_fill(thumb.left, thumb.top, thumb.right, thumb.bottom, canvas.s(2),
                          thumb_color);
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
