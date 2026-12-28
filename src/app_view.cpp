#include "app.h"
#include "app_internal.h"
#include <algorithm>

#include "text_fold.h"

using lm_app::toggle_sort_state;

namespace lm_app {

// Same column flips sort direction; a new column starts ascending.
void toggle_sort_state(int& column, bool& descending, int next_column)
{
    if (column == next_column) {
        descending = !descending;
    } else {
        column = next_column;
        descending = false;
    }
}

} // namespace lm_app

namespace {

bool apply_column_mask(uint32_t& target, uint32_t mask, uint32_t allowed)
{
    mask &= allowed;
    if (mask == 0 || mask == target)
        return false;
    target = mask;
    return true;
}

} // namespace

// ---------------------------------------------------------------------------
// View, filter, sort
// ---------------------------------------------------------------------------

TabViewMemory App::capture_current_view() const
{
    TabViewMemory memory;
    memory.explorer_root = explorer_root_;
    memory.explorer_folder = explorer_folder_;
    switch (view_mode_) {
    case ViewMode::AllTracks:
        memory.kind = TabViewKind::AllTracks;
        break;
    case ViewMode::Folder:
        memory.kind = TabViewKind::Folder;
        memory.root_id = source_root_id_;
        memory.folder_prefix = source_folder_prefix_;
        break;
    case ViewMode::SavedPlaylist:
        memory.kind = TabViewKind::SavedPlaylist;
        memory.playlist_index = saved_playlist_index_;
        break;
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre:
        memory.kind = TabViewKind::SmartGroup;
        memory.smart_kind = static_cast<int>(smart_kind_);
        memory.smart_name = smart_name_;
        memory.smart_artist = smart_artist_;
        break;
    case ViewMode::SmartList:
        memory.kind = TabViewKind::SmartList;
        memory.smart_kind = static_cast<int>(smart_kind_);
        break;
    case ViewMode::CollectionList:
        memory.kind = TabViewKind::CollectionList;
        memory.collection_kind = static_cast<int>(collection_kind_);
        memory.collection_param = collection_param_;
        break;
    case ViewMode::Radio:
        memory.kind = radio_view_user_             ? TabViewKind::RadioUser
                      : !radio_view_group_id_.empty() ? TabViewKind::RadioGroup
                                                       : TabViewKind::RadioCatalog;
        memory.radio_group_id = radio_view_group_id_;
        break;
    case ViewMode::RadioSearch:
        memory.kind = TabViewKind::RadioSearch;
        memory.query = radio_query_;
        break;
    case ViewMode::YouTubePlaylist:
        if (youtube_preview_) {
            memory.kind = TabViewKind::YTPreview;
            memory.preview_playlist = youtube_preview_playlist_;
            memory.query = youtube_query_;
            memory.search_kind = static_cast<int>(youtube_search_kind_);
        } else {
            memory.kind = TabViewKind::YTPlaylist;
            memory.playlist_index = youtube_playlist_index_;
        }
        break;
    case ViewMode::YouTubeSearch:
        memory.kind = youtube_search_kind_ == YouTubeSearchKind::Songs
                          ? TabViewKind::YTSongsSearch
                          : TabViewKind::YTPlaylistsSearch;
        memory.query = youtube_query_;
        memory.search_kind = static_cast<int>(youtube_search_kind_);
        break;
    case ViewMode::Recommended:
        memory.kind = TabViewKind::Recommended;
        break;
    }
    // Display name of the collection (queue header "Queue · <name>").
    switch (memory.kind) {
    case TabViewKind::AllTracks:
        memory.title = L"All Tracks";
        break;
    case TabViewKind::Folder: {
        const std::wstring leaf = path_display_name(memory.folder_prefix);
        memory.title = leaf.empty() ? memory.folder_prefix : leaf;
        break;
    }
    case TabViewKind::SavedPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < saved_playlists_.size())
            memory.title = saved_playlists_[static_cast<size_t>(memory.playlist_index)].name;
        break;
    case TabViewKind::SmartGroup:
        memory.title = memory.smart_kind == static_cast<int>(SmartGroupKind::Album) &&
                               !memory.smart_artist.empty()
                           ? memory.smart_name + L" · " + memory.smart_artist
                           : memory.smart_name;
        break;
    case TabViewKind::SmartList:
        memory.title = memory.smart_kind == static_cast<int>(SmartGroupKind::Artist)
                           ? L"Artists"
                           : memory.smart_kind == static_cast<int>(SmartGroupKind::Album)
                                 ? L"Albums"
                                 : L"Genres";
        break;
    case TabViewKind::CollectionList:
        memory.title = list_header();
        break;
    case TabViewKind::RadioCatalog:
        memory.title = L"LightMusic Radios";
        break;
    case TabViewKind::RadioUser:
        memory.title = L"Liked Radios";
        break;
    case TabViewKind::RadioGroup:
        memory.title = radio_view_group_name_;
        break;
    case TabViewKind::RadioSearch:
        memory.title = memory.query.empty() ? L"Radio" : L"Radio: " + memory.query;
        break;
    case TabViewKind::YTPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < youtube_playlists_.size())
            memory.title =
                youtube_playlists_[static_cast<size_t>(memory.playlist_index)].title;
        break;
    case TabViewKind::YTPreview:
        memory.title = memory.preview_playlist.title;
        break;
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        memory.title = memory.query.empty()
                           ? (memory.kind == TabViewKind::YTSongsSearch
                                  ? L"YouTube Songs"
                                  : L"YouTube Playlists")
                           : L"YouTube: " + memory.query;
        break;
    case TabViewKind::Recommended:
        memory.title = L"Recommended for you";
        break;
    case TabViewKind::None:
        break;
    }
    return memory;
}

SidebarSelection App::derive_origin_selection(const TabViewMemory& memory) const
{
    OriginData data;
    data.saved_playlist_count = saved_playlists_.size();
    data.youtube_playlist_count = youtube_playlists_.size();
    if (memory.kind == TabViewKind::RadioGroup) {
        size_t flat = 0;
        for (const RadioCategory& category : radio_catalog()) {
            if (category.id == memory.radio_group_id) {
                data.radio_group_flat = flat;
                break;
            }
            flat += category.stations.size();
        }
    } else if (memory.kind == TabViewKind::RadioSearch) {
        data.radio_search_last_index =
            find_last_search(settings_.radio_last_searches, memory.query);
    } else if (memory.kind == TabViewKind::YTSongsSearch) {
        data.yt_song_last_index =
            find_last_search(settings_.youtube_last_song_searches, memory.query);
    } else if (memory.kind == TabViewKind::YTPlaylistsSearch) {
        data.yt_playlist_last_index =
            find_last_search(settings_.youtube_last_playlist_searches, memory.query);
    }
    return resolve_origin_selection(memory, data);
}

void App::capture_queue_origin(const TabViewMemory* origin_override)
{
    queue_origin_view_ = origin_override ? *origin_override : capture_current_view();
    queue_origin_selection_ = derive_origin_selection(queue_origin_view_);
    has_queue_origin_ = true;
}

void App::clear_pending_theme_queue()
{
    pending_theme_queue_.clear();
    pending_origin_view_ = TabViewMemory{};
}

bool App::restore_view_memory(const TabViewMemory& memory)
{
    switch (memory.kind) {
    case TabViewKind::None:
        return false;
    case TabViewKind::AllTracks:
        set_view_all();
        break;
    case TabViewKind::Folder: {
        const std::wstring title = path_display_name(memory.folder_prefix);
        set_view_folder(memory.root_id, memory.folder_prefix,
                        title.empty() ? memory.folder_prefix : title);
        break;
    }
    case TabViewKind::SavedPlaylist:
        if (memory.playlist_index < 0 ||
            static_cast<size_t>(memory.playlist_index) >= saved_playlists_.size())
            return false;
        open_saved_playlist(memory.playlist_index);
        break;
    case TabViewKind::SmartGroup: {
        const SmartGroupKind kind = static_cast<SmartGroupKind>(memory.smart_kind);
        if (smart_group_tracks(kind, memory.smart_name, memory.smart_artist).empty())
            return false;
        open_smart_group(kind, memory.smart_name, memory.smart_artist);
        break;
    }
    case TabViewKind::SmartList:
        open_smart_list(static_cast<SmartGroupKind>(memory.smart_kind));
        break;
    case TabViewKind::CollectionList:
        open_collection_list(static_cast<CollectionKind>(memory.collection_kind),
                             memory.collection_param);
        break;
    case TabViewKind::RadioCatalog:
        open_radio_all();
        break;
    case TabViewKind::RadioUser:
        open_user_radios();
        break;
    case TabViewKind::RadioGroup: {
        bool found = false;
        for (const RadioCategory& category : radio_catalog()) {
            if (category.id == memory.radio_group_id)
                found = true;
        }
        if (!found)
            return false;
        open_radio_group(memory.radio_group_id);
        break;
    }
    case TabViewKind::RadioSearch:
        if (memory.query.empty())
            return false;
        if (radio_query_ == memory.query)
            restore_radio_search();
        else if (!start_radio_search(memory.query))
            return false;
        break;
    case TabViewKind::YTPlaylist:
        if (memory.playlist_index < 0 ||
            static_cast<size_t>(memory.playlist_index) >= youtube_playlists_.size())
            return false;
        open_youtube_playlist(memory.playlist_index);
        break;
    case TabViewKind::Recommended:
        open_recommended_view();
        break;
    case TabViewKind::YTPreview:
        youtube_preview_playlist_ = memory.preview_playlist;
        youtube_preview_ = true;
        open_youtube_preview_view();
        break;
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        youtube_search_kind_ =
            memory.kind == TabViewKind::YTSongsSearch ? YouTubeSearchKind::Songs
                                                      : YouTubeSearchKind::Playlists;
        if (memory.query.empty()) {
            open_youtube_search();
        } else if (youtube_query_ == memory.query) {
            restore_youtube_search();
        } else if (!start_youtube_search(memory.query)) {
            open_youtube_search();
        }
        break;
    }
    if (!memory.explorer_root.empty() && settings_.explorer_view &&
        view_mode_allows_explorer(view_mode_)) {
        explorer_root_ = memory.explorer_root;
        explorer_folder_ = memory.explorer_folder;
        recompute_view();
        main_window_.on_view_changed(false, false);
    }
    return true;
}

bool App::restore_tab_view(int tab)
{
    if (tab < 0 || tab >= 3 || !tab_memory_valid_[tab])
        return false;
    return restore_view_memory(tab_memory_[tab]);
}

std::wstring App::queue_header_title() const
{
    return resolve_queue_header_title(queue_.empty(), has_queue_origin_,
                                      queue_origin_view_.title);
}

bool App::origin_view_resolvable(const TabViewMemory& memory) const
{
    switch (memory.kind) {
    case TabViewKind::None:
        return false;
    case TabViewKind::SavedPlaylist:
        return memory.playlist_index >= 0 &&
               static_cast<size_t>(memory.playlist_index) < saved_playlists_.size();
    case TabViewKind::YTPlaylist:
        return memory.playlist_index >= 0 &&
               static_cast<size_t>(memory.playlist_index) < youtube_playlists_.size();
    case TabViewKind::SmartGroup:
        return !smart_group_tracks(static_cast<SmartGroupKind>(memory.smart_kind),
                                   memory.smart_name, memory.smart_artist)
                    .empty();
    case TabViewKind::RadioGroup: {
        for (const RadioCategory& category : radio_catalog()) {
            if (category.id == memory.radio_group_id)
                return true;
        }
        return false;
    }
    case TabViewKind::RadioSearch:
        // Only the cached search still active: never trigger a fresh fetch.
        return radio_query_ == memory.query && !memory.query.empty();
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        // Only the cached in-memory results of the same query/kind.
        return youtube_query_ == memory.query && !memory.query.empty() &&
               static_cast<int>(youtube_search_kind_) == memory.search_kind;
    case TabViewKind::Recommended:
        return !recommended_view_tracks_.empty();
    case TabViewKind::AllTracks:
    case TabViewKind::Folder:
    case TabViewKind::SmartList:
    case TabViewKind::RadioCatalog:
    case TabViewKind::RadioUser:
    case TabViewKind::YTPreview:
    case TabViewKind::CollectionList:
        return true;
    }
    return false;
}

bool App::can_go_to_playing_origin() const
{
    if (!has_queue_origin_ || !origin_view_resolvable(queue_origin_view_))
        return false;
    if (radio_active_)
        return !radio_track_.path.empty();
    return !queue_.empty() && queue_.current_index() >= 0;
}

const wchar_t* App::go_to_playing_origin_label() const
{
    // F5: one label for every source/view kind; hidden without a resolvable origin.
    return can_go_to_playing_origin() ? L"Go to song" : nullptr;
}

bool App::queue_origin_view_is_current() const
{
    return has_queue_origin_ &&
           tab_view_equal(capture_current_view(), queue_origin_view_);
}

bool App::restore_queue_origin_view()
{
    if (!has_queue_origin_ || !origin_view_resolvable(queue_origin_view_))
        return false;
    return restore_view_memory(queue_origin_view_);
}

bool App::current_belongs_to_recommendations() const
{
    const Track* current = queue_.current();
    return current && !autoplay_current_path_.empty() &&
           current->path == autoplay_current_path_;
}

void App::switch_view(ViewStateSpec spec)
{
    if (spec.reset_library_view) {
        TabViewMemory outgoing = capture_current_view();
        const int tab = tab_index_for_kind(outgoing.kind);
        tab_memory_[tab] = std::move(outgoing);
        tab_memory_valid_[tab] = true;
    }
    if (spec.reset_library_view) {
        view_mode_ = spec.mode;
        saved_playlist_index_ = -1;
        playlist_library_.clear();
        youtube_playlist_index_ = -1;
        youtube_preview_ = false;
        youtube_preview_playlist_ = YouTubePlaylist{};
        youtube_library_.clear();
        smart_library_.clear();
        smart_kind_ = SmartGroupKind::Artist;
        smart_name_.clear();
        smart_artist_.clear();
        source_root_id_ = -1;
        source_folder_prefix_.clear();
        view_title_ = spec.title;
        switch (spec.mode) {
        case ViewMode::Folder:
            source_root_id_ = spec.source_root_id;
            source_folder_prefix_ = std::move(spec.source_folder_prefix);
            if (view_title_.empty())
                view_title_ = L"Folder";
            break;
        case ViewMode::SavedPlaylist:
            saved_playlist_index_ = spec.saved_playlist_index;
            if (spec.load_playlist_tracks)
                playlist_library_.set_tracks(std::move(spec.playlist_tracks));
            break;
        case ViewMode::SmartArtist:
        case ViewMode::SmartAlbum:
        case ViewMode::SmartGenre:
            smart_kind_ = spec.smart_kind;
            smart_name_ = std::move(spec.smart_name);
            smart_artist_ = std::move(spec.smart_artist);
            if (view_title_.empty())
                view_title_ = smart_view_title();
            break;
        case ViewMode::SmartList:
            smart_kind_ = spec.smart_kind;
            smart_name_.clear();
            smart_artist_.clear();
            break;
        case ViewMode::CollectionList:
            collection_kind_ = static_cast<CollectionKind>(spec.collection_kind);
            collection_param_ = spec.collection_param;
            break;
        default:
            break;
        }
        if (view_title_.empty())
            view_title_ = L"All Tracks";
    }
    if (spec.reset_explorer_view) {
        explorer_root_.clear();
        explorer_folder_.clear();
        explorer_root_name_.clear();
        explorer_sort_column_ = 1; // Title, matching Library default
        explorer_sort_desc_ = false;
        explorer_entries_.clear();
    }
}

void App::recompute_view()
{
    ++view_revision_;
    displayed_duration_ = 0.0;
    visible_.clear();
    if (view_mode_ == ViewMode::YouTubeSearch) {
        const bool songs = youtube_search_kind_ == YouTubeSearchKind::Songs;
        view_title_ = youtube_search_title_.empty()
                          ? (songs ? L"YouTube Songs" : L"YouTube Playlists")
                          : L"YouTube: " + youtube_search_title_;
        const size_t shown =
            std::min(youtube_search_shown_, youtube_search_tracks_.size());
        visible_.reserve(shown);
        for (uint32_t i = 0; i < shown; ++i)
            visible_.push_back(i);
        displayed_count_ = visible_.size();
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::Recommended) {
        recommended_view_tracks_.clear();
        if (const Track* current = queue_.current())
            recommended_view_tracks_.push_back(*current);
        for (const Track& rec : recommended_) {
            if (!recommended_view_tracks_.empty() &&
                recommended_view_tracks_.front().path == rec.path)
                continue;
            recommended_view_tracks_.push_back(rec);
        }
        view_title_ = L"Recommended for you";
        const std::wstring needle = text_fold_key(filter_text_);
        visible_.reserve(recommended_view_tracks_.size());
        for (uint32_t i = 0; i < recommended_view_tracks_.size(); ++i) {
            const Track& track = recommended_view_tracks_[i];
            if (!needle.empty()) {
                const bool match =
                    text_fold_key(track.title).find(needle) != std::wstring::npos ||
                    text_fold_key(track.artist).find(needle) != std::wstring::npos ||
                    text_fold_key(track.album).find(needle) != std::wstring::npos ||
                    text_fold_key(track.path).find(needle) != std::wstring::npos;
                if (!match)
                    continue;
            }
            visible_.push_back(i);
            displayed_duration_ += track.duration_sec;
        }
        displayed_count_ = visible_.size();
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::RadioSearch) {
        view_title_ = radio_search_title_.empty() ? L"Radio Stations"
                                                  : L"Radio: " + radio_search_title_;
        const size_t shown =
            std::min(radio_search_shown_, radio_search_tracks_.size());
        visible_.reserve(shown);
        for (uint32_t i = 0; i < shown; ++i)
            visible_.push_back(i);
        displayed_count_ = visible_.size();
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::Radio) {
        view_title_ = radio_view_user_ ? L"Liked Radios" : L"LightMusic Radios";
        const std::vector<Track>& tracks = active_tracks();
        std::vector<TrackSortFields> fields;
        fields.reserve(tracks.size());
        for (const Track& track : tracks)
            fields.push_back(make_track_sort_fields(track, false));
        const int sort_column =
            radio_sort_column_ == 4 ? 4 : 0;
        const TrackSortKey key = track_sort_key_from_column(sort_column);
        const std::vector<uint32_t> order =
            sort_track_indices(fields, key, radio_sort_desc_);
        for (uint32_t index : order) {
            if (index < tracks.size())
                visible_.push_back(index);
        }
        displayed_count_ = visible_.size();
        displayed_duration_ = 0.0;
        update_current_row();
        if (settings_.explorer_view)
            recompute_explorer_entries();
        return;
    }
    if (view_mode_ == ViewMode::SmartList) {
        view_title_ = smart_kind_ == SmartGroupKind::Artist  ? L"Artists"
                      : smart_kind_ == SmartGroupKind::Album ? L"Albums"
                                                             : L"Genres";
        smart_list_groups_ = smart_groups(smart_kind_);
        list_entries_.clear();
        list_entries_.reserve(smart_list_groups_.size());
        for (const SmartGroup& group : smart_list_groups_) {
            CollectionEntry entry;
            entry.title = smart_kind_ == SmartGroupKind::Genre
                              ? genre_display_name(group.name)
                              : group.name;
            entry.subtitle =
                smart_kind_ == SmartGroupKind::Album ? group.artist : std::wstring();
            entry.glyph = smart_kind_ == SmartGroupKind::Artist  ? glyph::kArtist
                            : smart_kind_ == SmartGroupKind::Album ? glyph::kAlbum
                                                                    : glyph::kGenre;
            entry.art_path =
                smart_kind_ == SmartGroupKind::Album ? group.sample_path : std::wstring();
            entry.count = group.track_count;
            entry.show_count = true;
            list_entries_.push_back(std::move(entry));
        }
        displayed_count_ = smart_list_groups_.size();
        displayed_duration_ = 0.0;
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::CollectionList) {
        view_title_ = list_header();
        build_collection_entries();
        displayed_count_ = list_entries_.size();
        displayed_duration_ = 0.0;
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::SavedPlaylist &&
        (saved_playlist_index_ < 0 ||
         saved_playlist_index_ >= static_cast<int>(saved_playlists_.size()))) {
        ViewStateSpec spec;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
    }
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        (youtube_playlist_index_ < 0 ||
         youtube_playlist_index_ >= static_cast<int>(youtube_playlists_.size()))) {
        ViewStateSpec spec;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
    }
    // Same reconciliation for smart views: a group whose tracks all left
    // the library (rescan/root removal) must not linger as an empty view
    // with a stale title.
    if (view_mode_is_smart(view_mode_) &&
        smart_group_tracks(smart_kind_, smart_name_, smart_artist_).empty()) {
        ViewStateSpec spec;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
    }
    TrackQuery query;
    query.filter = filter_text_;
    query.sort_column = settings_.sort_column;
    query.sort_descending = settings_.sort_descending;
    const std::vector<Track>* tracks = &library_.tracks();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        query.sort_column = saved_playlist_sort_column(saved_playlist_index_);
        query.sort_descending = saved_playlist_sort_descending(saved_playlist_index_);
        playlist_library_.query(query, visible_);
        tracks = &playlist_library_.tracks();
    } else if (view_mode_ == ViewMode::YouTubePlaylist) {
        if (youtube_preview_) {
            view_title_ = youtube_preview_playlist_.title;
        } else {
            view_title_ = youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].title;
        }
        tracks = &youtube_library_.tracks();
        if (youtube_sort_column_ < 0) {
            // Playlist order: keep the imported sequence until a column is clicked.
            visible_.reserve(tracks->size());
            for (uint32_t i = 0; i < tracks->size(); ++i)
                visible_.push_back(i);
        } else {
            query.filter.clear();
            query.sort_column = youtube_sort_column_;
            query.sort_descending = youtube_sort_desc_;
            youtube_library_.query(query, visible_);
        }
    } else if (view_mode_is_smart(view_mode_)) {
        rebuild_smart_library();
        smart_library_.query(query, visible_);
        tracks = &smart_library_.tracks();
        view_title_ = smart_view_title();
    } else {
        if (view_mode_ == ViewMode::Folder) {
            query.root_id = source_root_id_;
            query.folder_prefix = source_folder_prefix_;
        }
        library_.query(query, visible_);
        if (view_mode_ == ViewMode::Folder && visible_.size() > 1) {
            // Folder view is filesystem-ordered: folders group in natural
            // order (Vol 2 before Vol 10, Vol.(121) after Vol (120), special
            // mixes before numbered volumes) and tracks inside each folder
            // follow natural file-name order so album/mix sequences stay in
            // their original track order.
            const std::vector<Track>& lib = library_.tracks();
            std::stable_sort(visible_.begin(), visible_.end(), [&](uint32_t ia, uint32_t ib) {
                if (ia >= lib.size() || ib >= lib.size())
                    return ia < ib;
                const Track& ta = lib[ia];
                const Track& tb = lib[ib];
                const int folder_cmp =
                    text_path_compare(parent_folder_path(ta.path), parent_folder_path(tb.path));
                if (folder_cmp != 0)
                    return folder_cmp < 0;
                const int name_cmp =
                    text_name_compare(path_display_name(ta.path), path_display_name(tb.path));
                if (name_cmp != 0)
                    return name_cmp < 0;
                return text_path_compare(ta.path, tb.path) < 0;
            });
        }
    }
    displayed_count_ = visible_.size();
    for (uint32_t idx : visible_) {
        if (idx < tracks->size())
            displayed_duration_ += (*tracks)[idx].duration_sec;
    }
    update_current_row();
    if (settings_.explorer_view)
        recompute_explorer_entries();
}

void App::update_current_row()
{
    current_row_ = -1;
    const Track* current = radio_active_ ? &radio_track_ : queue_.current();
    if (!current)
        return;
    const std::vector<Track>& tracks = active_tracks();
    for (size_t r = 0; r < visible_.size(); ++r) {
        const uint32_t idx = visible_[r];
        if (idx < tracks.size() && tracks[idx].path == current->path) {
            current_row_ = static_cast<int>(r);
            break;
        }
    }
}

void App::set_view_all()
{
    if (view_mode_ == ViewMode::AllTracks && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    ViewStateSpec spec;
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::set_player_mode(bool on)
{
    if (settings_.player_mode == on)
        return;
    settings_.player_mode = on;
    save_settings_now();
    main_window_.on_player_mode_changed();
    if (!on && !scan_active_ && library_.tracks().empty() &&
        (!settings_.library_roots.empty() || !settings_.imported_files.empty())) {
        rescan();
    }
}

void App::toggle_playlist_sidebar()
{
    if (settings_.player_mode)
        return; // the queue is always visible in the Player workspace
    settings_.playlist_sidebar = !settings_.playlist_sidebar;
    save_settings_now();
    main_window_.on_playlist_sidebar_changed();
}

void App::set_visible_columns(uint32_t mask)
{
    if (!apply_column_mask(settings_.visible_columns, mask, kVisibleColumnsAllowed))
        return;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_visible_columns(uint32_t mask)
{
    if (!apply_column_mask(settings_.youtube_visible_columns, mask, kYouTubeColumnsAllowed))
        return;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_search_visible_columns(uint32_t mask)
{
    if (!apply_column_mask(settings_.youtube_search_visible_columns, mask,
                           kYouTubeSearchColumnsAllowed))
        return;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_song_search_visible_columns(uint32_t mask)
{
    if (!apply_column_mask(settings_.youtube_song_search_visible_columns, mask,
                           kYouTubeSongSearchColumnsAllowed))
        return;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_library_column_widths(std::vector<int> widths)
{
    if (widths == settings_.library_column_widths)
        return;
    settings_.library_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_explorer_column_widths(std::vector<int> widths)
{
    if (widths == settings_.explorer_column_widths)
        return;
    settings_.explorer_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_playlist_column_widths(std::vector<int> widths)
{
    if (widths == settings_.playlist_column_widths)
        return;
    settings_.playlist_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_column_widths(std::vector<int> widths)
{
    if (widths == settings_.youtube_column_widths)
        return;
    settings_.youtube_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_search_column_widths(std::vector<int> widths)
{
    if (widths == settings_.youtube_search_column_widths)
        return;
    settings_.youtube_search_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_song_search_column_widths(std::vector<int> widths)
{
    if (widths == settings_.youtube_song_search_column_widths)
        return;
    settings_.youtube_song_search_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_radio_visible_columns(uint32_t mask)
{
    if (!apply_column_mask(settings_.radio_visible_columns, mask, kRadioColumnsAllowed))
        return;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_radio_column_widths(std::vector<int> widths)
{
    if (widths == settings_.radio_column_widths)
        return;
    settings_.radio_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_sidebar_width(int width)
{
    width = std::clamp(width, kSidebarWidthMin, kSidebarWidthMax);
    if (width == settings_.sidebar_width)
        return;
    settings_.sidebar_width = width;
    save_settings_now();
}

void App::set_playlist_sidebar_width(int width)
{
    width = std::clamp(width, kPlaylistWidthMin, kPlaylistWidthMax);
    if (width == settings_.playlist_sidebar_width)
        return;
    settings_.playlist_sidebar_width = width;
    save_settings_now();
}

void App::set_view_folder(int64_t root_id, const std::wstring& prefix, const std::wstring& title)
{
    if (view_mode_ == ViewMode::Folder && source_root_id_ == root_id &&
        path_equals(source_folder_prefix_, prefix) && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    ViewStateSpec spec;
    spec.mode = ViewMode::Folder;
    spec.source_root_id = root_id;
    spec.source_folder_prefix = prefix;
    spec.title = title;
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::set_filter(const std::wstring& text)
{
    if (text == filter_text_)
        return;
    filter_text_ = text;
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::clear_filter()
{
    set_filter(std::wstring());
}

void App::toggle_sort(int ui_column)
{
    const int sort_column = track_sort_column_for_ui(ui_column);
    if (sort_column < 0)
        return;
    if (view_mode_ == ViewMode::RadioSearch)
        return;
    if (view_mode_ == ViewMode::Recommended)
        return;
    if (view_mode_ == ViewMode::Radio) {
        if (sort_column != 0 && sort_column != 4)
            return;
        toggle_sort_state(radio_sort_column_, radio_sort_desc_, sort_column);
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch)
        return;
    if (view_mode_ == ViewMode::YouTubePlaylist) {
        toggle_sort_state(youtube_sort_column_, youtube_sort_desc_, sort_column);
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
        saved_playlist_index_ < static_cast<int>(saved_playlists_.size())) {
        int column = saved_playlist_sort_column(saved_playlist_index_);
        bool descending = saved_playlist_sort_descending(saved_playlist_index_);
        toggle_sort_state(column, descending, sort_column);
        const std::wstring name =
            saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        bool updated = false;
        for (SavedPlaylistSort& entry : settings_.saved_playlist_sorts) {
            if (text_fold_equals(entry.name, name)) {
                entry.column = column;
                entry.descending = descending;
                updated = true;
                break;
            }
        }
        if (!updated) {
            SavedPlaylistSort entry;
            entry.name = name;
            entry.column = column;
            entry.descending = descending;
            settings_.saved_playlist_sorts.push_back(std::move(entry));
        }
        save_settings_now();
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    toggle_sort_state(settings_.sort_column, settings_.sort_descending, sort_column);
    save_settings_now();
    recompute_view();
    main_window_.on_view_changed(true, false);
}
