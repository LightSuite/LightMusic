#include "app.h"
#include "app_internal.h"
#include <algorithm>

#include "text_fold.h"

using lm_app::fav_group_contains;
using lm_app::fav_group_label;
using lm_app::normalize_root;
using lm_app::toggle_sort_state;
using lm_app::track_indices_under_folder;
using lm_app::youtube_favs_group_name;

namespace {

TrackSortKey explorer_sort_key(int column)
{
    // Explorer now shares the Library column order (# Title Artist Album
    // Duration Format Bitrate Size Path).
    switch (column) {
    case 1: return TrackSortKey::Title;
    case 2: return TrackSortKey::Artist;
    case 3: return TrackSortKey::Album;
    case 4: return TrackSortKey::Duration;
    case 5: return TrackSortKey::Format;
    case 6: return TrackSortKey::Bitrate;
    case 7: return TrackSortKey::Size;
    case 8: return TrackSortKey::Path;
    case 0:
    default:
        return TrackSortKey::Title;
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Explorer (folder) view
// ---------------------------------------------------------------------------

void App::reset_explorer_location()
{
    if (settings_.library_roots.size() == 1) {
        explorer_root_ = normalize_root(settings_.library_roots[0]);
        explorer_folder_ = explorer_root_;
        explorer_root_name_ = path_display_name(explorer_root_);
    } else {
        explorer_root_.clear();
        explorer_folder_.clear();
        explorer_root_name_.clear();
    }
}

void App::set_explorer_view(bool on)
{
    if (on && (view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch)) {
        open_radio_all();
        return;
    }
    if (on && (view_mode_ == ViewMode::YouTubePlaylist || view_mode_ == ViewMode::YouTubeSearch))
        set_view_all();
    if (settings_.explorer_view == on)
        return;
    settings_.explorer_view = on;
    save_settings_now();
    if (on) {
        // Smart views belong to Library mode; entering Explorer falls back to
        // All Tracks so leaving Explorer never lands on a stale smart view.
        const bool left_smart = view_mode_is_smart(view_mode_);
        ViewStateSpec spec;
        spec.reset_library_view = left_smart;
        switch_view(std::move(spec));
        reset_explorer_location();
        if (left_smart)
            recompute_view();
        else
            recompute_explorer_entries();
    } else {
        ViewStateSpec spec;
        spec.reset_library_view = false;
        switch_view(std::move(spec));
        update_current_row();
    }
    main_window_.on_view_changed(false, true);
}

void App::explorer_enter_folder(const std::wstring& full_path)
{
    if (full_path.empty())
        return;
    const std::wstring path = normalize_root(full_path);
    if (path.empty())
        return;
    if (settings_.explorer_view && path_equals(explorer_folder_, path))
        return; // already open: never reload or reset scroll
    const std::vector<std::wstring>& roots = settings_.library_roots;
    int root = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < roots.size(); ++i) {
        const std::wstring candidate = normalize_root(roots[i]);
        if (candidate.empty() || !path_is_within_folder(path, candidate))
            continue;
        if (candidate.size() >= best_len) {
            best_len = candidate.size();
            root = static_cast<int>(i);
        }
    }
    if (root < 0)
        return;
    explorer_root_ = normalize_root(roots[static_cast<size_t>(root)]);
    explorer_root_name_ = path_display_name(explorer_root_);
    explorer_folder_ = path;
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

void App::explorer_open_root(size_t root_index)
{
    if (root_index >= settings_.library_roots.size())
        return;
    const std::wstring root = normalize_root(settings_.library_roots[root_index]);
    if (root.empty())
        return;
    if (settings_.explorer_view && path_equals(explorer_root_, root) &&
        path_equals(explorer_folder_, root))
        return; // already open: never reload or reset scroll
    explorer_root_ = root;
    explorer_root_name_ = path_display_name(root);
    explorer_folder_ = root;
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

bool App::explorer_can_go_up() const
{
    if (explorer_root_.empty())
        return false;
    if (path_equals(explorer_folder_, explorer_root_))
        return settings_.library_roots.size() > 1;
    return true;
}

void App::explorer_go_up()
{
    if (!explorer_can_go_up())
        return;
    if (path_equals(explorer_folder_, explorer_root_)) {
        explorer_root_.clear();
        explorer_folder_.clear();
        explorer_root_name_.clear();
    } else {
        const std::wstring parent = parent_folder_path(explorer_folder_);
        if (!parent.empty() && path_is_within_folder(parent, explorer_root_))
            explorer_folder_ = parent;
        else
            explorer_folder_ = explorer_root_;
    }
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

std::vector<std::wstring> App::explorer_breadcrumb_segments() const
{
    std::vector<std::wstring> segments;
    if (explorer_root_.empty())
        return segments;
    segments.push_back(explorer_root_name_.empty() ? path_display_name(explorer_root_)
                                                   : explorer_root_name_);
    const std::vector<std::wstring> rel = relative_path_segments(explorer_root_, explorer_folder_);
    segments.insert(segments.end(), rel.begin(), rel.end());
    return segments;
}

std::wstring App::explorer_breadcrumb_target(size_t index) const
{
    if (explorer_root_.empty())
        return std::wstring();
    if (index == 0)
        return explorer_root_;
    const std::vector<std::wstring> rel = relative_path_segments(explorer_root_, explorer_folder_);
    if (index > rel.size())
        return explorer_root_;
    std::wstring path = explorer_root_;
    for (size_t i = 0; i < index; ++i) {
        if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
            path.push_back(L'\\');
        path += rel[i];
    }
    return path;
}

void App::explorer_open_breadcrumb_segment(size_t index)
{
    if (explorer_root_.empty())
        return;
    if (index == 0) {
        explorer_folder_ = explorer_root_;
    } else {
        const std::wstring target = explorer_breadcrumb_target(index);
        if (target.empty())
            return;
        explorer_folder_ = target;
    }
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

std::wstring App::folder_view_root_path() const
{
    if (source_root_id_ < 0 ||
        source_root_id_ >= static_cast<int64_t>(settings_.library_roots.size()))
        return std::wstring();
    return normalize_root(settings_.library_roots[static_cast<size_t>(source_root_id_)]);
}

std::wstring App::folder_breadcrumb_target(size_t index) const
{
    const std::wstring root = folder_view_root_path();
    if (root.empty())
        return std::wstring();
    if (index == 0)
        return root;
    const std::vector<std::wstring> rel =
        relative_path_segments(root, path_trimmed_dir(source_folder_prefix_));
    if (index > rel.size())
        return root;
    std::wstring path = root;
    for (size_t i = 0; i < index; ++i) {
        if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
            path.push_back(L'\\');
        path += rel[i];
    }
    return path;
}

 // namespace

std::vector<std::wstring> App::breadcrumb_segments() const
{
    if (settings_.explorer_view)
        return explorer_breadcrumb_segments();
    std::vector<std::wstring> segments;
    switch (view_mode_) {
    case ViewMode::Folder: {
        const std::wstring root = folder_view_root_path();
        const std::wstring folder = path_trimmed_dir(source_folder_prefix_);
        if (!root.empty() && !folder.empty() && path_is_within_folder(folder, root)) {
            const std::wstring root_name = path_display_name(root);
            segments.push_back(root_name.empty() ? root : root_name);
            const std::vector<std::wstring> rel = relative_path_segments(root, folder);
            segments.insert(segments.end(), rel.begin(), rel.end());
        } else if (!folder.empty()) {
            const std::wstring name = path_display_name(folder);
            segments.push_back(name.empty() ? folder : name);
        } else {
            segments.push_back(view_title_.empty() ? L"Folder" : view_title_);
        }
        break;
    }
    case ViewMode::SavedPlaylist: {
        segments.push_back(L"Playlists");
        std::wstring name = view_title_;
        if (saved_playlist_index_ >= 0 &&
            saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
            name = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        if (!name.empty())
            segments.push_back(name);
        break;
    }
    case ViewMode::SmartList: {
        segments.push_back(L"Library");
        segments.push_back(smart_kind_ == SmartGroupKind::Artist  ? L"Artists"
                           : smart_kind_ == SmartGroupKind::Album ? L"Albums"
                                                                  : L"Genres");
        break;
    }
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre: {
        segments.push_back(L"Library");
        segments.push_back(view_mode_ == ViewMode::SmartArtist  ? L"Artists"
                           : view_mode_ == ViewMode::SmartAlbum ? L"Albums"
                                                                : L"Genres");
        std::wstring current = smart_view_title();
        if (current.empty())
            current = smart_name_;
        if (current.empty())
            current = view_title_;
        if (smart_kind_ == SmartGroupKind::Genre)
            current = genre_display_name(current);
        if (!current.empty() && current != segments.front())
            segments.push_back(current);
        break;
    }
    case ViewMode::CollectionList:
        if (collection_kind_ == CollectionKind::FavGroupPlaylists) {
            segments.push_back(L"LIGHTMUSIC FAVS");
            segments.push_back(fav_group_label(collection_param_));
        } else {
            segments.push_back(list_header());
        }
        break;
    case ViewMode::Radio:
        if (radio_view_user_) {
            segments.push_back(L"My Radios");
            segments.push_back(L"Liked Radios");
        } else if (!radio_view_group_id_.empty()) {
            static const wchar_t* const kCountryIds[] = { L"ar", L"us", L"de",
                                                          L"nl", L"ru", L"uk" };
            bool is_country = false;
            for (const wchar_t* cid : kCountryIds) {
                if (radio_view_group_id_ == cid)
                    is_country = true;
            }
            segments.push_back(is_country ? L"Countries" : L"Categories");
            segments.push_back(radio_view_group_name_);
        } else {
            segments.push_back(L"LightMusic Radios");
        }
        break;
    case ViewMode::RadioSearch:
        segments.push_back(L"Recent");
        if (!radio_query_.empty())
            segments.push_back(radio_query_);
        break;
    case ViewMode::Recommended:
        segments.push_back(L"Recommended for you");
        break;
    case ViewMode::YouTubePlaylist: {
        // No source prefix (the tab says it): the chain starts at the
        // sidebar section and ends at the playlist.
        std::wstring title = view_title_;
        std::wstring favs_group;
        if (youtube_preview_) {
            title = youtube_preview_playlist_.title;
        } else if (youtube_playlist_index_ >= 0 &&
                   youtube_playlist_index_ < static_cast<int>(youtube_playlists_.size())) {
            const YouTubePlaylist& playlist =
                youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)];
            title = playlist.title;
            favs_group = youtube_favs_group_name(playlist.id);
        }
        if (!favs_group.empty()) {
            segments.push_back(L"LIGHTMUSIC FAVS");
            segments.push_back(favs_group);
        } else if (youtube_preview_) {
            segments.push_back(L"Recent");
            if (!youtube_query_.empty())
                segments.push_back(youtube_query_);
        } else {
            segments.push_back(L"My YouTube");
        }
        if (!title.empty())
            segments.push_back(title);
        break;
    }
    case ViewMode::YouTubeSearch: {
        segments.push_back(L"Recent");
        if (!youtube_query_.empty())
            segments.push_back(youtube_query_);
        break;
    }
    case ViewMode::AllTracks:
    default:
        segments.push_back(view_title_.empty() ? L"All Tracks" : view_title_);
        break;
    }
    return segments;
}

void App::open_breadcrumb_segment(size_t index)
{
    if (settings_.explorer_view) {
        explorer_open_breadcrumb_segment(index);
        return;
    }
    const std::vector<std::wstring> segments = breadcrumb_segments();
    if (segments.empty() || index >= segments.size())
        return;
    // Section segments open their collection list in main; the last
    // segment is the current view.
    if (view_mode_ == ViewMode::CollectionList) {
        if (collection_kind_ == CollectionKind::FavGroupPlaylists && index == 0)
            open_collection_list(CollectionKind::FavGroups);
        return;
    }
    if (view_mode_ == ViewMode::SavedPlaylist) {
        if (index == 0)
            open_collection_list(CollectionKind::LocalSavedPlaylists);
        return;
    }
    if (view_mode_ == ViewMode::YouTubePlaylist) {
        if (!youtube_preview_ && youtube_playlist_index_ >= 0 &&
            youtube_playlist_index_ < static_cast<int>(youtube_playlists_.size()) &&
            !youtube_favs_group_name(
                 youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id)
                 .empty()) {
            // LIGHTMUSIC FAVS > Group > Playlist: section segment lists
            // the groups, group segment lists its playlists.
            if (index == 0) {
                open_collection_list(CollectionKind::FavGroups);
            } else if (index == 1) {
                const std::wstring& pid =
                    youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id;
                for (int g = 0; g < 6; ++g) {
                    if (fav_group_contains(g, pid)) {
                        open_collection_list(CollectionKind::FavGroupPlaylists, g);
                        break;
                    }
                }
            }
            return;
        }
        if (youtube_preview_) {
            if (index == 0) {
                open_collection_list(CollectionKind::RecentYT);
            } else if (index == 1 && segments.size() > 2) {
                // Query segment: back to that playlist search.
                youtube_search_kind_ = YouTubeSearchKind::Playlists;
                if (youtube_query_ == segments[1])
                    restore_youtube_search();
                else
                    start_youtube_search(segments[1]);
            }
            return;
        }
        if (index == 0)
            open_collection_list(CollectionKind::YTSavedPlaylists);
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        if (index == 0)
            open_collection_list(CollectionKind::RecentYT);
        return;
    }
    if (view_mode_ == ViewMode::Radio) {
        if (radio_view_user_)
            return; // [My Radios, Liked Radios]: section click = this view
        if (!radio_view_group_id_.empty()) {
            if (index == 0) {
                static const wchar_t* const kCountryIds[] = { L"ar", L"us", L"de",
                                                              L"nl", L"ru", L"uk" };
                bool is_country = false;
                for (const wchar_t* cid : kCountryIds) {
                    if (radio_view_group_id_ == cid)
                        is_country = true;
                }
                open_collection_list(is_country ? CollectionKind::RadioCountries
                                                : CollectionKind::RadioCategories);
            }
            return;
        }
        return; // catalog: single current segment
    }
    if (view_mode_ == ViewMode::RadioSearch) {
        if (index == 0)
            open_collection_list(CollectionKind::RecentRadio);
        return;
    }
    if (view_mode_ == ViewMode::SmartList) {
        // Library > Artists|Albums|Genres: Library goes to All Tracks.
        if (index == 0)
            set_view_all();
        return;
    }
    if (view_mode_is_smart(view_mode_)) {
        // Library > Artists|Albums|Genres > <group>: Library goes to
        // All Tracks, the kind segment to its group list, the group
        // segment is the current view.
        if (index == 0)
            set_view_all();
        else if (index == 1)
            open_smart_list(smart_kind_);
        return;
    }
    if (index + 1 == segments.size())
        return;
    switch (view_mode_) {
    case ViewMode::Folder: {
        const std::wstring target = folder_breadcrumb_target(index);
        if (target.empty())
            return;
        std::wstring prefix = target;
        if (!prefix.empty() && prefix.back() != L'\\' && prefix.back() != L'/')
            prefix.push_back(L'\\');
        const std::wstring title = path_display_name(target);
        set_view_folder(source_root_id_, prefix, title.empty() ? view_title_ : title);
        break;
    }
    case ViewMode::SavedPlaylist:
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre:
    case ViewMode::Recommended:
        set_view_all();
        break;
    case ViewMode::Radio:
    case ViewMode::RadioSearch:
        open_radio_all();
        break;
    default:
        break;
    }
}

size_t App::explorer_folder_count() const
{
    size_t count = 0;
    for (const ExplorerEntry& entry : explorer_entries_) {
        if (entry.is_folder)
            ++count;
    }
    return count;
}

size_t App::explorer_file_count() const
{
    size_t count = 0;
    for (const ExplorerEntry& entry : explorer_entries_) {
        if (!entry.is_folder)
            ++count;
    }
    return count;
}

void App::explorer_toggle_sort(int column)
{
    if (column <= COL_NUMBER || column >= COL_COUNT)
        return;
    toggle_sort_state(explorer_sort_column_, explorer_sort_desc_, column);
    recompute_explorer_entries();
    main_window_.on_view_changed(true, false);
}

void App::recompute_explorer_entries()
{
    explorer_entries_.clear();
    if (!settings_.explorer_view)
        return;

    const std::vector<Track>& tracks = library_.tracks();

    if (!filter_text_.empty()) {
        // Recursive search under the current folder (or all roots at top level).
        TrackQuery query;
        query.filter = filter_text_;
        query.sort_column = 0;
        query.sort_descending = false;
        if (!explorer_root_.empty()) {
            const int root = find_root_for_path(explorer_root_);
            query.root_id = root >= 0 ? static_cast<int64_t>(root) : -1;
            query.folder_prefix = explorer_folder_;
        }
        std::vector<uint32_t> matches;
        library_.query(query, matches);
        explorer_entries_.reserve(matches.size());
        for (uint32_t idx : matches) {
            if (idx >= tracks.size())
                continue;
            const Track& track = tracks[idx];
            ExplorerEntry entry;
            entry.is_folder = false;
            entry.name = path_display_name(track.path);
            entry.full_path = track.path;
            entry.track_index = idx;
            explorer_entries_.push_back(std::move(entry));
        }
        sort_explorer_entries();
        return;
    }

    if (!explorer_root_.empty()) {
        // Keep the location valid after root removal or a rescan.
        if (find_root_for_path(explorer_root_) < 0) {
            reset_explorer_location();
        } else if (explorer_folder_.empty() ||
                   !path_is_within_folder(explorer_folder_, explorer_root_)) {
            explorer_folder_ = explorer_root_;
        }
    }

    if (explorer_root_.empty()) {
        for (const std::wstring& raw : settings_.library_roots) {
            const std::wstring path = normalize_root(raw);
            if (path.empty())
                continue;
            ExplorerEntry entry;
            entry.is_folder = true;
            entry.name = path_display_name(path);
            entry.full_path = path;
            explorer_entries_.push_back(std::move(entry));
        }
    } else {
        explorer_entries_ = list_folder_entries(tracks, explorer_folder_);
    }
    sort_explorer_entries();
}

void App::sort_explorer_entries()
{
    if (explorer_entries_.size() < 2)
        return;
    const std::vector<Track>& tracks = library_.tracks();
    const int column = explorer_sort_column_;
    const bool desc = explorer_sort_desc_;

    std::vector<uint32_t> folder_indices;
    std::vector<uint32_t> file_indices;
    std::vector<TrackSortFields> file_fields;
    for (size_t i = 0; i < explorer_entries_.size(); ++i) {
        const ExplorerEntry& entry = explorer_entries_[i];
        if (entry.is_folder) {
            folder_indices.push_back(static_cast<uint32_t>(i));
            continue;
        }
        TrackSortFields fields;
        if (entry.track_index >= tracks.size()) {
            fields.name = text_fold_key(entry.name);
            fields.path = path_fold_key(entry.full_path);
            fields.exact_path = entry.full_path;
        } else {
            fields = make_track_sort_fields(tracks[entry.track_index]);
        }
        file_fields.push_back(std::move(fields));
        file_indices.push_back(static_cast<uint32_t>(i));
    }

    // Folders always stay before files, regardless of column or direction.
    std::stable_sort(folder_indices.begin(), folder_indices.end(),
                     [&](uint32_t a, uint32_t b) {
                         const ExplorerEntry& ea = explorer_entries_[a];
                         const ExplorerEntry& eb = explorer_entries_[b];
                         int c = text_name_compare(ea.name, eb.name);
                         if (desc)
                             c = -c;
                         if (c != 0)
                             return c < 0;
                         return ea.full_path < eb.full_path;
                     });
    const std::vector<uint32_t> file_order =
        sort_track_indices(file_fields, explorer_sort_key(column), desc);

    std::vector<ExplorerEntry> sorted;
    sorted.reserve(explorer_entries_.size());
    for (uint32_t index : folder_indices)
        sorted.push_back(std::move(explorer_entries_[index]));
    for (uint32_t local : file_order)
        sorted.push_back(std::move(explorer_entries_[file_indices[local]]));
    explorer_entries_ = std::move(sorted);
}

void App::explorer_play_row(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= explorer_entries_.size())
        return;
    if (explorer_entries_[static_cast<size_t>(row)].is_folder) {
        explorer_enter_folder(explorer_entries_[static_cast<size_t>(row)].full_path);
        return;
    }
    const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
    if (!snapshot)
        return;
    std::vector<uint32_t> indices;
    indices.reserve(explorer_entries_.size());
    int current = -1;
    for (size_t i = 0; i < explorer_entries_.size(); ++i) {
        const ExplorerEntry& entry = explorer_entries_[i];
        if (entry.is_folder || entry.track_index >= snapshot->size())
            continue;
        if (static_cast<int>(i) == row)
            current = static_cast<int>(indices.size());
        indices.push_back(entry.track_index);
    }
    if (indices.empty() || current < 0)
        return;
    play_snapshot_tracks(snapshot, indices, current);
}

void App::explorer_play_all(const std::wstring& folder_path)
{
    if (folder_path.empty())
        return;
    const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
    if (!snapshot || snapshot->empty())
        return;
    const std::vector<uint32_t> indices = track_indices_under_folder(*snapshot, folder_path);
    if (indices.empty())
        return;
    const std::wstring normalized = normalize_root(folder_path);
    if (normalized.empty())
        return;
    TabViewMemory origin;
    origin.kind = TabViewKind::Folder;
    origin.root_id = find_root_for_path(normalized);
    origin.folder_prefix = normalized;
    if (origin.folder_prefix.back() != L'\\' && origin.folder_prefix.back() != L'/')
        origin.folder_prefix.push_back(L'\\');
    origin.title = path_display_name(normalized);
    if (origin.title.empty())
        origin.title = origin.folder_prefix;
    const int start = settings_.shuffle && indices.size() > 1
                          ? random_start_index(static_cast<int>(indices.size()))
                          : 0;
    play_snapshot_tracks(snapshot, indices, start, &origin);
}
