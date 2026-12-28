#include "source_sidebar.h"

#include <algorithm>

#include "explorer.h"
#include "util.h"

void SourceSidebar::set_counts(size_t all_tracks)
{
    all_count_ = all_tracks;
}

void SourceSidebar::set_selection(const SidebarSelection& selection)
{
    selection_ = selection;
    if (selection_.kind == SidebarSelection::Child)
        selection_.root = std::min(selection_.root, roots_.empty() ? 0 : roots_.size() - 1);
}

void SourceSidebar::set_playlist_multi_selection(bool youtube,
                                                 const std::vector<size_t>& indices)
{
    std::vector<size_t> next;
    next.reserve(indices.size());
    const size_t limit = youtube ? youtube_playlists_.size() : playlists_.size();
    for (size_t index : indices) {
        if (index >= limit)
            continue;
        if (std::find(next.begin(), next.end(), index) == next.end())
            next.push_back(index);
    }
    std::sort(next.begin(), next.end());
    std::vector<size_t>& target = youtube ? youtube_multi_ : playlist_multi_;
    if (target == next)
        return;
    target = std::move(next);
}

const std::vector<size_t>& SourceSidebar::playlist_multi_selection(bool youtube) const
{
    return youtube ? youtube_multi_ : playlist_multi_;
}

int SourceSidebar::consume_playlist_lists_changed()
{
    const int changed = playlist_lists_changed_;
    playlist_lists_changed_ = 0;
    return changed;
}

bool SourceSidebar::is_playlist_multi_selected(bool youtube, size_t index) const
{
    const std::vector<size_t>& list = youtube ? youtube_multi_ : playlist_multi_;
    return std::binary_search(list.begin(), list.end(), index);
}

void SourceSidebar::set_folder_multi_selection(const std::vector<std::wstring>& paths)
{
    std::vector<std::wstring> next;
    next.reserve(paths.size());
    for (const std::wstring& path : paths) {
        if (path.empty())
            continue;
        bool seen = false;
        for (const std::wstring& kept : next) {
            if (path_equals(kept, path)) {
                seen = true;
                break;
            }
        }
        if (!seen)
            next.push_back(path);
    }
    if (next == folder_multi_)
        return;
    folder_multi_ = std::move(next);
}

const std::vector<std::wstring>& SourceSidebar::folder_multi_selection() const
{
    return folder_multi_;
}

bool SourceSidebar::is_folder_multi_selected(const std::wstring& path) const
{
    for (const std::wstring& kept : folder_multi_) {
        if (path_equals(kept, path))
            return true;
    }
    return false;
}

void SourceSidebar::set_artwork_ready_callback(std::function<void()> callback)
{
    artwork_.set_on_ready(std::move(callback));
}

void SourceSidebar::set_tab(SidebarTab tab)
{
    if (tab_ == tab)
        return;
    tab_ = tab;
    playlist_multi_.clear();
    youtube_multi_.clear();
    folder_multi_.clear();
    first_row_ = 0;
    rebuild();
}

void SourceSidebar::set_queue_origin(const SidebarSelection& origin, bool active)
{
    queue_origin_ = origin;
    has_queue_origin_ = active;
}

bool SourceSidebar::set_playing_source(const SidebarSelection& playing)
{
    if (playing == playing_source_)
        return false;
    playing_source_ = playing;
    return true;
}

bool SourceSidebar::is_section_expanded(SidebarSection section) const
{
    switch (section) {
    case SidebarSection::Library: return library_expanded_;
    case SidebarSection::MyRadios: return my_radios_expanded_;
    case SidebarSection::RecentRadio: return recent_radio_expanded_;
    case SidebarSection::RecentYouTube: return recent_youtube_expanded_;
    case SidebarSection::MyYouTube: return youtube_expanded_;
    case SidebarSection::Countries: return countries_expanded_;
    case SidebarSection::Categories: return categories_expanded_;
    case SidebarSection::Favs: return favs_expanded_;
    case SidebarSection::FavsMtv: return favs_mtv_expanded_;
    case SidebarSection::FavsTatw: return favs_tatw_expanded_;
    case SidebarSection::FavsNumetal: return favs_numetal_expanded_;
    case SidebarSection::FavsPop: return favs_pop_expanded_;
    case SidebarSection::FavsDnb: return favs_dnb_expanded_;
    case SidebarSection::FavsLiquid: return favs_liquid_expanded_;
    case SidebarSection::Playlists: return playlists_expanded_;
    case SidebarSection::Folders: return folders_expanded_;
    }
    return false;
}

void SourceSidebar::set_playlist_drag(bool active, bool youtube, int from_index, int drop_index)
{
    playlist_drag_active_ = active;
    playlist_drag_youtube_ = youtube;
    playlist_drag_from_ = from_index;
    playlist_drag_drop_ = drop_index;
}

void SourceSidebar::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
}
