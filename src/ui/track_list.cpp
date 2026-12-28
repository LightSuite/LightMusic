#include "track_list.h"
#include "track_list_internal.h"

#include <algorithm>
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

} // namespace

const std::wstring& track_list_internal_column_label(int column, bool explorer, bool radio,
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

uint32_t track_list_column_bit(int column)
{
    if (column < 0 || column >= COL_COUNT)
        return 0;
    return 1u << static_cast<unsigned>(column);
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

void TrackList::set_artwork_ready_callback(std::function<void()> callback)
{
    artwork_.set_on_ready(std::move(callback));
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
