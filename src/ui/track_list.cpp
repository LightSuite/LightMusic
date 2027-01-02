#include "track_list.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>

#include "format.h"
#include "row_paint.h"
#include "scrollbar.h"
#include "text_fold.h"

#include <functional>

namespace {

const std::wstring kColumnLabels[COL_COUNT] = {
    L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format", L"Bitrate", L"Size", L"Path"
};

const std::wstring kRadioLabels[COL_COUNT] = {
    L"#", L"Station", L"Tags", L"Country", L"", L"Format", L"", L"", L""
};

const std::wstring kYouTubePlaylistLabels[COL_COUNT] = {
    L"#", L"Title", L"Channel", L"Playlist", L"Duration", L"", L"", L"", L""
};

const std::wstring kYouTubeSearchLabels[COL_COUNT] = {
    L"#", L"Playlist", L"Channel", L"", L"", L"", L"", L"", L"Link"
};

const std::wstring kYouTubeSongSearchLabels[COL_COUNT] = {
    L"#", L"Title", L"Channel", L"", L"Duration", L"", L"", L"", L""
};

static const std::wstring& track_list_column_label_w(int column, bool explorer, bool radio,
                                                     int youtube_mode)
{
    (void)explorer; // Explorer shares the Library labels and column order.
    static const std::wstring empty;
    if (youtube_mode == 1) {
        if (column < 0 || column >= COL_COUNT)
            return empty;
        return kYouTubePlaylistLabels[column];
    }
    if (youtube_mode == 2) {
        if (column < 0 || column >= COL_COUNT)
            return empty;
        return kYouTubeSearchLabels[column];
    }
    if (youtube_mode == 3) {
        if (column < 0 || column >= COL_COUNT)
            return empty;
        return kYouTubeSongSearchLabels[column];
    }
    if (column < 0 || column >= COL_COUNT)
        return empty;
    return radio ? kRadioLabels[column] : kColumnLabels[column];
}

const bool kColumnRight[COL_COUNT] = {
    true, false, false, false, true, false, true, true, false
};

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
    if (column < 0 || column >= COL_COUNT)
        return L"";
    return kColumnLabels[column].c_str();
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
            track_list_column_label_w(c, exp, radio_mode_, youtube_mode_).c_str();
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

void TrackList::set_autoplay_section(bool visible, bool enabled, bool collapsed,
                                     const std::wstring& subtitle, size_t count,
                                     size_t row_count)
{
    const bool same = autoplay_visible_ == visible && autoplay_enabled_ == enabled &&
                      autoplay_collapsed_ == collapsed && autoplay_subtitle_ == subtitle &&
                      autoplay_count_ == count;
    if (same && row_count == mapped_rows_)
        return;
    autoplay_visible_ = visible;
    autoplay_enabled_ = enabled;
    autoplay_collapsed_ = collapsed;
    autoplay_subtitle_ = subtitle;
    autoplay_count_ = count;
    rebuild_display_rows(row_count);
}

void TrackList::rebuild_display_rows(size_t row_count)
{
    mapped_rows_ = row_count;
    display_rows_.clear();
    row_to_display_.clear();
    shown_autoplay_ = 0;
    autoplay_header_display_ = -1;
    autoplay_first_display_ = -1;
    const bool show_autoplay = autoplay_visible_ && row_count > 0;
    if (sections_.empty() && !show_autoplay) {
        if (hover_autoplay_ != -1)
            hover_autoplay_ = -1;
        return;
    }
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
    if (show_autoplay) {
        DisplayRow header;
        header.autoplay_header = true;
        autoplay_header_display_ = static_cast<int>(display_rows_.size());
        display_rows_.push_back(std::move(header));
        if (!autoplay_collapsed_) {
            autoplay_first_display_ = static_cast<int>(display_rows_.size());
            shown_autoplay_ = static_cast<int>(autoplay_count_);
            for (int i = 0; i < shown_autoplay_; ++i) {
                DisplayRow ar;
                ar.autoplay = true;
                ar.autoplay_index = i;
                display_rows_.push_back(std::move(ar));
            }
        }
    }
    if (hover_autoplay_ >= shown_autoplay_)
        hover_autoplay_ = -1;
    if (!show_autoplay)
        hover_autoplay_header_ = false;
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
    shown_autoplay_ = 0;
    autoplay_header_display_ = -1;
    autoplay_first_display_ = -1;
    relayout();
}

void TrackList::set_artwork_ready_callback(std::function<void()> callback)
{
    artwork_.set_on_ready(std::move(callback));
}

void TrackList::release_caches()
{
    artwork_.clear();
}

void TrackList::set_radio_mode(bool on)
{
    if (radio_mode_ == on)
        return;
    radio_mode_ = on;
    relayout();
}

void TrackList::set_youtube_mode(int mode)
{
    if (youtube_mode_ == mode)
        return;
    youtube_mode_ = mode;
    relayout();
}

void TrackList::set_list_mode(bool on)
{
    if (list_mode_ == on)
        return;
    list_mode_ = on;
    sections_.clear();
    display_rows_.clear();
    row_to_display_.clear();
    mapped_rows_ = 0;
    shown_autoplay_ = 0;
    autoplay_header_display_ = -1;
    autoplay_first_display_ = -1;
    relayout();
}

void TrackList::set_explorer_folders_only(bool on)
{
    if (explorer_folders_only_ == on)
        return;
    explorer_folders_only_ = on;
    relayout();
}

void TrackList::set_hide_playlist_column(bool hide)
{
    if (hide_playlist_column_ == hide)
        return;
    hide_playlist_column_ = hide;
    relayout();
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
            track_list_column_label_w(i, false, radio_mode_, youtube_mode_).c_str();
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

void TrackList::set_hover_autoplay(int index)
{
    hover_autoplay_ = index;
}

void TrackList::set_hover_autoplay_header(bool hover)
{
    hover_autoplay_header_ = hover;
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
    if (row_count != mapped_rows_ && (!sections_.empty() || autoplay_visible_))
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
    if (hover_autoplay_ >= shown_autoplay_)
        hover_autoplay_ = -1;
}

void TrackList::reset()
{
    selected_.clear();
    focus_ = -1;
    anchor_ = -1;
    hover_ = -1;
    hover_autoplay_ = -1;
    hover_autoplay_header_ = false;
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

int TrackList::display_row_at_y(int y) const
{
    const RECT rows = rows_rect();
    if (y < rows.top || y >= rows.bottom || row_h_ <= 0)
        return -1;
    const int display = first_row_ + (y - rows.top) / row_h_;
    if (display_rows_.empty())
        return display;
    if (display < 0 || display >= static_cast<int>(display_rows_.size()))
        return -1;
    return display;
}

int TrackList::row_at_y(int y) const
{
    const int display = display_row_at_y(y);
    if (display < 0)
        return -1;
    if (display_rows_.empty())
        return display;
    const DisplayRow& row = display_rows_[static_cast<size_t>(display)];
    if (row.header || row.autoplay || row.autoplay_header)
        return -1;
    return row.row;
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

RECT TrackList::display_row_rect(int display) const
{
    const RECT rows = rows_rect();
    if (display < 0 || display < first_row_ || display >= first_row_ + visible_rows() ||
        (!display_rows_.empty() && display >= static_cast<int>(display_rows_.size())))
        return RECT{};
    const int y0 = rows.top + (display - first_row_) * row_h_;
    return RECT{ bounds_.left, y0, bounds_.right, y0 + row_h_ };
}

RECT TrackList::like_rect_for_display(int display) const
{
    const RECT rr = display_row_rect(display);
    if (rr.right <= rr.left)
        return RECT{};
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
    const int top = rr.top + (row_h_ - size) / 2;
    return RECT{ left, top, right, top + size };
}

RECT TrackList::like_button_rect(int row) const
{
    return like_rect_for_display(display_index_for_row(row));
}

RECT TrackList::autoplay_header_rect() const
{
    return display_row_rect(autoplay_header_display_);
}

RECT TrackList::autoplay_switch_rect_for_display(int display) const
{
    const RECT rr = display_row_rect(display);
    if (rr.right <= rr.left)
        return RECT{};
    const int sw_w = MulDiv(40, dpi_, 96);
    const int sw_h = MulDiv(20, dpi_, 96);
    const int content_right = bounds_.right - gutter_ - MulDiv(4, dpi_, 96);
    const int sw_right = content_right - MulDiv(8, dpi_, 96);
    const int cy = (rr.top + rr.bottom) / 2;
    return RECT{ sw_right - sw_w, cy - sw_h / 2, sw_right, cy + sw_h / 2 };
}

RECT TrackList::autoplay_switch_rect() const
{
    return autoplay_switch_rect_for_display(autoplay_header_display_);
}

RECT TrackList::autoplay_row_rect(int index) const
{
    if (index < 0 || index >= shown_autoplay_ || autoplay_first_display_ < 0)
        return RECT{};
    return display_row_rect(autoplay_first_display_ + index);
}

RECT TrackList::autoplay_like_rect(int index) const
{
    if (index < 0 || index >= shown_autoplay_ || autoplay_first_display_ < 0)
        return RECT{};
    return like_rect_for_display(autoplay_first_display_ + index);
}

int TrackList::autoplay_like_button_at(POINT pt) const
{
    for (int i = 0; i < shown_autoplay_; ++i) {
        const RECT b = autoplay_like_rect(i);
        if (b.right <= b.left)
            continue;
        if (pt.x >= b.left && pt.x < b.right && pt.y >= b.top && pt.y < b.bottom)
            return i;
    }
    return -1;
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

    const int display = display_row_at_y(pt.y);
    if (display < 0)
        return hit;
    if (display_rows_.empty()) {
        if (display >= 0 && display < static_cast<int>(row_count)) {
            hit.kind = TrackListHit::Row;
            hit.row = display;
        }
        return hit;
    }
    if (display >= static_cast<int>(display_rows_.size()))
        return hit;
    const DisplayRow& dr = display_rows_[static_cast<size_t>(display)];
    if (dr.autoplay_header) {
        const RECT sw = autoplay_switch_rect();
        if (sw.right > sw.left && pt.x >= sw.left && pt.x < sw.right && pt.y >= sw.top &&
            pt.y < sw.bottom) {
            hit.kind = TrackListHit::AutoplayToggle;
            hit.row = 0;
        } else {
            hit.kind = TrackListHit::AutoplayHeader;
            hit.row = 0;
        }
        return hit;
    }
    if (dr.autoplay) {
        hit.kind = TrackListHit::AutoplayRow;
        hit.row = dr.autoplay_index;
        return hit;
    }
    if (!dr.header && dr.row >= 0 && dr.row < static_cast<int>(row_count)) {
        hit.kind = TrackListHit::Row;
        hit.row = dr.row;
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

RECT TrackList::hscroll_view_rect() const
{
    // Horizontal bar track inset from the pane edges so the thumb keeps air
    // from the border/sidebar and the bottom edge.
    const RECT rows = rows_rect();
    const int inset = MulDiv(8, dpi_, 96);
    const int left = static_cast<int>(rows.left) + inset;
    const int right = std::max(left, static_cast<int>(rows.right) - gutter_ - inset);
    return RECT{ left, rows.top, right, rows.bottom };
}

RECT TrackList::hscroll_thumb_rect() const
{
    const int max_x = max_scroll_x();
    if (max_x <= 0)
        return RECT{};
    const RECT view = hscroll_view_rect();
    const int view_w = std::max<int>(0, view.right - view.left);
    if (view_w <= 0)
        return RECT{};
    const int total = std::max(1, content_width_);
    const int vis = std::max(1, std::min(view_w, total));
    const int min_thumb = MulDiv(28, dpi_, 96);
    int thumb_w = std::max(min_thumb,
                           static_cast<int>(static_cast<long long>(view_w) * vis / total));
    thumb_w = std::min(thumb_w, view_w);
    const int travel = view_w - thumb_w;
    const int left = view.left +
                     (travel > 0 ? static_cast<int>(static_cast<long long>(travel) *
                                                    std::clamp(scroll_x_, 0, max_x) / max_x)
                                 : 0);
    const int thumb_h = std::max(1, MulDiv(4, dpi_, 96));
    const int bottom = view.bottom - MulDiv(8, dpi_, 96);
    return RECT{ left, bottom - thumb_h, left + thumb_w, bottom };
}

int TrackList::scroll_x_from_drag(int start_scroll, int delta_px) const
{
    const int max_x = max_scroll_x();
    if (max_x <= 0)
        return 0;
    const RECT view = hscroll_view_rect();
    const RECT th = hscroll_thumb_rect();
    const int view_w = std::max<int>(0, view.right - view.left);
    const int travel = view_w - (th.right - th.left);
    if (travel <= 0)
        return std::clamp(start_scroll, 0, max_x);
    const int next = start_scroll +
                     static_cast<int>(std::lround(static_cast<double>(delta_px) * max_x / travel));
    return std::clamp(next, 0, max_x);
}

int TrackList::hscroll_from_thumb_left(int thumb_left) const
{
    const int max_x = max_scroll_x();
    if (max_x <= 0)
        return 0;
    const RECT view = hscroll_view_rect();
    const RECT th = hscroll_thumb_rect();
    const int view_w = std::max<int>(0, view.right - view.left);
    const int travel = view_w - (th.right - th.left);
    if (travel <= 0)
        return 0;
    const double frac =
        std::clamp(static_cast<double>(thumb_left - view.left) / travel, 0.0, 1.0);
    return static_cast<int>(std::lround(frac * max_x));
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
                : track_list_column_label_w(c, exp, radio_mode_, youtube_mode_);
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

    auto paint_like_at = [&](const RECT& b, bool liked, bool row_hover) {
        if (b.right <= b.left || b.bottom <= b.top)
            return;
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
    auto paint_like_button = [&](int r, bool row_hover) {
        paint_like_at(like_button_rect(r), model.row_is_liked(static_cast<size_t>(r)),
                      row_hover);
    };
    auto paint_autoplay_header = [&](int y0, int y1) {
        const bool on = autoplay_enabled_;
        const bool hovered = hover_autoplay_header_;
        canvas.fill_rect(content_left, y0 + canvas.s(1), content_right, y1 - canvas.s(1),
                         style_header_bg(theme));
        if (hovered) {
            canvas.round_fill(content_left, y0 + canvas.s(1), content_right, y1 - canvas.s(1),
                              canvas.s(4),
                              blend_color(style_header_bg(theme), theme.text, 0.05));
        }
        canvas.fill_rect(content_left, y0 + canvas.s(1), content_right, y0 + canvas.s(2),
                         theme.border);
        const RECT sw = autoplay_switch_rect();
        // 32x32 accent-soft tile with a large accent infinity; gray when off.
        const int box_sz = canvas.s(32);
        const int box_left = content_left + canvas.s(6);
        const int box_top = y0 + ((y1 - y0) - box_sz) / 2;
        const RECT box{ box_left, box_top, box_left + box_sz, box_top + box_sz };
        canvas.round_fill(box.left, box.top, box.right, box.bottom, canvas.s(8),
                          on ? style_chip_bg(theme) : style_selected_card(theme));
        canvas.text(fonts.hero, L"\u221E", box, DT_CENTER, on ? theme.accent : theme.text2);
        const int mid = (y0 + y1) / 2;
        const RECT chev{ sw.left - canvas.s(17), mid - canvas.s(9), sw.left - canvas.s(5),
                         mid + canvas.s(9) };
        canvas.text(fonts.icons_small,
                    autoplay_collapsed_ ? glyph::kChevronRight : glyph::kChevronDown, chev,
                    DT_CENTER, theme.text2);
        const int text_left = box.right + canvas.s(6);
        const int text_right = chev.left - canvas.s(2);
        RECT tr{ text_left, y0 + canvas.s(8), text_right, mid + canvas.s(3) };
        RECT sr{ text_left, mid - canvas.s(1), text_right, y1 - canvas.s(7) };
        if (tr.right > tr.left) {
            canvas.text(fonts.body_strong, L"Recommended for you", tr,
                        DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text);
            canvas.text(fonts.small, autoplay_subtitle_, sr,
                        DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text2);
        }
        paint_switch(canvas, theme, sw, on, true);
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
        bool is_autoplay = false;
        int autoplay_index = -1;
        const Track* autoplay_track = nullptr;
        if (!display_rows_.empty()) {
            const DisplayRow& dr = display_rows_[static_cast<size_t>(d)];
            if (dr.autoplay_header) {
                canvas.set_clip_rect(content_clip);
                paint_autoplay_header(y0, y1);
                continue;
            }
            if (dr.header) {
                paint_section_header(canvas, theme, fonts, content_left, y0, content_right, y1,
                                     dr.label);
                continue;
            }
            if (dr.autoplay) {
                is_autoplay = true;
                autoplay_index = dr.autoplay_index;
                autoplay_track = model.autoplay_row_track(static_cast<size_t>(autoplay_index));
                if (!autoplay_track)
                    continue;
            } else {
                r = dr.row;
            }
        }
        const bool is_sel = !is_autoplay && is_selected(r);
        const bool is_focused = is_sel && r == focus_;
        const bool is_current = is_autoplay
                                    ? model.autoplay_row_is_current(
                                          static_cast<size_t>(autoplay_index))
                                    : model.row_is_current(static_cast<size_t>(r));
        const bool is_hover = is_autoplay
                                  ? (autoplay_index == hover_autoplay_ && !marquee_active_)
                                  : ((r == hover_) && !marquee_active_);
        const bool dimmed = is_autoplay ? false : model.row_is_dimmed(static_cast<size_t>(r));
        canvas.set_clip_rect(content_clip);
        paint_row_bg(is_autoplay ? d : r, y0, y1, is_sel, is_focused, is_current, is_hover);

        // Explorer folders share the Library row layout: the same rounded tile
        // sits in the Title column with the folder name and a small subtitle,
        // keeping folder rows visually part of the Spotify-style list.
        if (!is_autoplay && exp && explorer) {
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
        if (!is_autoplay && list_mode_ && collection_list) {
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

        const Track& track = is_autoplay ? *autoplay_track
                                         : model.row_track(static_cast<size_t>(r));
        auto row_color = [&](COLORREF color) {
            return dimmed ? style_disabled(theme) : color;
        };
        auto artwork_path_for = [](const Track& t) -> std::wstring {
            if (t.path.empty())
                return std::wstring();
            if (t.path.size() >= 7 && _wcsnicmp(t.path.c_str(), L"http://", 7) == 0)
                return std::wstring();
            if (t.path.size() >= 8 && _wcsnicmp(t.path.c_str(), L"https://", 8) == 0)
                return std::wstring();
            return t.path;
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
                if (is_autoplay)
                    swprintf(buf_number, 24, L"\u221E");
                else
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
                const std::wstring art_path =
                    is_autoplay ? artwork_path_for(track)
                                : model.row_artwork_path(static_cast<size_t>(r));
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
        if (is_autoplay) {
            paint_like_at(autoplay_like_rect(autoplay_index),
                          model.autoplay_row_is_liked(static_cast<size_t>(autoplay_index)),
                          is_hover);
        } else {
            paint_like_button(r, is_hover);
        }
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
            const RECT hv = hscroll_view_rect();
            canvas.round_fill(hv.left, th.top, std::max<int>(hv.left, hv.right), th.bottom,
                              canvas.s(2), blend_color(theme.card, theme.track, 0.55));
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

