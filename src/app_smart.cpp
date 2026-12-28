#include "app.h"
#include "app_internal.h"
#include "format.h"

using lm_app::fav_group_contains;
using lm_app::fav_group_label;
using lm_app::normalize_root;
using lm_app::youtube_favs_group_name;

namespace lm_app {

const wchar_t* fav_group_label(int group)
{
    static const wchar_t* const kLabels[6] = { L"MTV",     L"TATW",  L"NU METAL",
                                               L"POP",     L"DRUM AND BASS",
                                               L"LIQUID DRUM AND BASS" };
    return group >= 0 && group < 6 ? kLabels[group] : L"";
}

bool fav_group_contains(int group, const std::wstring& playlist_id)
{
    switch (group) {
    case 0: return is_default_youtube_playlist_id(playlist_id);
    case 1: return is_tatw_playlist_id(playlist_id);
    case 2: return is_numetal_playlist_id(playlist_id);
    case 3: return is_pop_playlist_id(playlist_id);
    case 4: return is_dnb_playlist_id(playlist_id);
    case 5: return is_liquid_playlist_id(playlist_id);
    default: return false;
    }
}

// FAVS subgroup name for a curated default playlist id (empty when the
// playlist is not one of the shipped FAVS entries).
std::wstring youtube_favs_group_name(const std::wstring& playlist_id)
{
    if (is_default_youtube_playlist_id(playlist_id))
        return L"MTV";
    if (is_tatw_playlist_id(playlist_id))
        return L"TATW";
    if (is_numetal_playlist_id(playlist_id))
        return L"NU METAL";
    if (is_pop_playlist_id(playlist_id))
        return L"POP";
    if (is_dnb_playlist_id(playlist_id))
        return L"DRUM AND BASS";
    if (is_liquid_playlist_id(playlist_id))
        return L"LIQUID DRUM AND BASS";
    return std::wstring();
}

} // namespace lm_app

// ---------------------------------------------------------------------------
// Smart views (Artists / Albums / Genres)
// ---------------------------------------------------------------------------

void App::invalidate_smart_groups()
{
    smart_groups_dirty_ = true;
}

void App::ensure_smart_groups()
{
    if (!smart_groups_dirty_)
        return;
    const std::vector<Track>& tracks = library_.tracks();
    const SmartViewOptions options{ &settings_.library_roots, true };
    smart_artists_ = build_smart_groups(tracks, SmartGroupKind::Artist, options);
    smart_albums_ = build_smart_groups(tracks, SmartGroupKind::Album, options);
    smart_genres_ = build_smart_groups(tracks, SmartGroupKind::Genre, options);
    smart_groups_dirty_ = false;
}

const std::vector<SmartGroup>& App::smart_groups(SmartGroupKind kind)
{
    ensure_smart_groups();
    switch (kind) {
    case SmartGroupKind::Artist:
        return smart_artists_;
    case SmartGroupKind::Album:
        return smart_albums_;
    case SmartGroupKind::Genre:
        return smart_genres_;
    }
    return smart_artists_;
}

std::vector<Track> App::smart_group_tracks(SmartGroupKind kind, const std::wstring& name,
                                           const std::wstring& artist) const
{
    const std::vector<Track>& tracks = library_.tracks();
    if (tracks.empty())
        return std::vector<Track>();
    const SmartViewOptions options{ &settings_.library_roots, true };
    std::vector<uint32_t> indices;
    switch (kind) {
    case SmartGroupKind::Artist:
        indices = tracks_for_artist(tracks, name, options);
        break;
    case SmartGroupKind::Album:
        indices = tracks_for_album(tracks, name, artist, options);
        break;
    case SmartGroupKind::Genre:
        indices = tracks_for_genre(tracks, name, options);
        break;
    }
    std::vector<Track> out;
    out.reserve(indices.size());
    for (uint32_t index : indices) {
        if (index < tracks.size())
            out.push_back(tracks[index]);
    }
    return out;
}

std::wstring App::smart_view_title() const
{
    if (smart_kind_ == SmartGroupKind::Album && !smart_artist_.empty())
        return smart_name_ + L" \u00B7 " + smart_artist_;
    return smart_name_;
}

void App::rebuild_smart_library()
{
    smart_library_.set_tracks(smart_group_tracks(smart_kind_, smart_name_, smart_artist_));
}

void App::open_smart_group(SmartGroupKind kind, const std::wstring& name,
                           const std::wstring& artist)
{
    if (name.empty())
        return;
    const ViewMode next_mode = kind == SmartGroupKind::Artist  ? ViewMode::SmartArtist
                               : kind == SmartGroupKind::Album ? ViewMode::SmartAlbum
                                                               : ViewMode::SmartGenre;
    if (view_mode_ == next_mode && smart_kind_ == kind && smart_name_ == name &&
        (kind != SmartGroupKind::Album || smart_artist_ == artist) &&
        !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    switch (kind) {
    case SmartGroupKind::Artist:
        spec.mode = ViewMode::SmartArtist;
        break;
    case SmartGroupKind::Album:
        spec.mode = ViewMode::SmartAlbum;
        break;
    case SmartGroupKind::Genre:
        spec.mode = ViewMode::SmartGenre;
        break;
    }
    spec.smart_kind = kind;
    spec.smart_name = name;
    spec.smart_artist = kind == SmartGroupKind::Album ? artist : std::wstring();
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::open_smart_list(SmartGroupKind kind)
{
    if (view_mode_ == ViewMode::SmartList && smart_kind_ == kind &&
        !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::SmartList;
    spec.smart_kind = kind;
    spec.title = kind == SmartGroupKind::Artist  ? L"Artists"
                 : kind == SmartGroupKind::Album ? L"Albums"
                                                  : L"Genres";
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

const SmartGroup& App::smart_list_group(size_t row) const
{
    static const SmartGroup empty;
    return row < smart_list_groups_.size() ? smart_list_groups_[row] : empty;
}

 // namespace

std::wstring App::list_header() const
{
    if (view_mode_ == ViewMode::SmartList) {
        return smart_kind_ == SmartGroupKind::Artist  ? L"Artists"
               : smart_kind_ == SmartGroupKind::Album ? L"Albums"
                                                       : L"Genres";
    }
    if (view_mode_ != ViewMode::CollectionList)
        return std::wstring();
    switch (collection_kind_) {
    case CollectionKind::FavGroups: return L"LIGHTMUSIC FAVS";
    case CollectionKind::FavGroupPlaylists: return fav_group_label(collection_param_);
    case CollectionKind::YTSavedPlaylists: return L"My YouTube";
    case CollectionKind::LocalSavedPlaylists: return L"Playlists";
    case CollectionKind::RadioCountries: return L"Countries";
    case CollectionKind::RadioCategories: return L"Categories";
    case CollectionKind::RecentYT:
    case CollectionKind::RecentRadio: return L"Recent";
    }
    return std::wstring();
}

const CollectionEntry& App::list_entry(size_t row) const
{
    static const CollectionEntry empty;
    return row < list_entries_.size() ? list_entries_[row] : empty;
}

void App::build_collection_entries()
{
    list_entries_.clear();
    const auto fav_indices = [this](int group) {
        std::vector<int> out;
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(i)];
            if (playlist.id == kYouTubeLegacyFavsPlaylistId)
                continue;
            if (fav_group_contains(group, playlist.id))
                out.push_back(i);
        }
        return out;
    };
    const auto yt_entry = [this](int idx) {
        const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(idx)];
        CollectionEntry entry;
        entry.title = playlist.title;
        entry.glyph = glyph::kQueue;
        if (!playlist.entries.empty())
            entry.art_path = youtube_track_path(playlist.entries.front().id);
        entry.count = playlist.entries.size();
        entry.show_count = true;
        entry.action_id = idx;
        return entry;
    };
    switch (collection_kind_) {
    case CollectionKind::FavGroups:
        for (int g = 0; g < 6; ++g) {
            const std::vector<int> indices = fav_indices(g);
            if (indices.empty())
                continue;
            CollectionEntry entry;
            entry.title = fav_group_label(g);
            entry.glyph = glyph::kQueue;
            entry.count = indices.size();
            entry.show_count = true;
            entry.action_id = g;
            list_entries_.push_back(std::move(entry));
        }
        break;
    case CollectionKind::FavGroupPlaylists:
        for (const int idx : fav_indices(collection_param_))
            list_entries_.push_back(yt_entry(idx));
        break;
    case CollectionKind::YTSavedPlaylists: {
        int liked = -1;
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            if (youtube_playlists_[static_cast<size_t>(i)].id == kYouTubeLikedPlaylistId)
                liked = i;
        }
        const auto push_one = [&](int idx) {
            const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(idx)];
            if (playlist.id == kYouTubeLegacyFavsPlaylistId)
                return;
            for (int g = 0; g < 6; ++g) {
                if (fav_group_contains(g, playlist.id))
                    return;
            }
            list_entries_.push_back(yt_entry(idx));
        };
        if (liked >= 0)
            list_entries_.push_back(yt_entry(liked));
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            if (i != liked)
                push_one(i);
        }
        break;
    }
    case CollectionKind::LocalSavedPlaylists: {
        const int liked = find_saved_playlist(kLikedSongsName);
        const auto push_saved = [&](int idx) {
            const SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(idx)];
            CollectionEntry entry;
            entry.title = playlist.name;
            entry.glyph = glyph::kQueue;
            entry.art_path =
                playlist.tracks.empty() ? std::wstring() : playlist.tracks.front().path;
            entry.count = playlist.tracks.size();
            entry.show_count = true;
            entry.action_id = idx;
            list_entries_.push_back(std::move(entry));
        };
        if (liked >= 0)
            push_saved(liked);
        for (int i = 0; i < static_cast<int>(saved_playlists_.size()); ++i) {
            if (i != liked)
                push_saved(i);
        }
        break;
    }
    case CollectionKind::RadioCountries:
    case CollectionKind::RadioCategories: {
        static const wchar_t* const kCountryIds[] = { L"ar", L"us", L"de", L"nl", L"ru", L"uk" };
        const std::vector<RadioCategory>& catalog = radio_catalog();
        const auto is_country = [&](const std::wstring& id) {
            for (const wchar_t* cid : kCountryIds) {
                if (id == cid)
                    return true;
            }
            return false;
        };
        const bool want_countries = collection_kind_ == CollectionKind::RadioCountries;
        const auto push_category = [&](int catalog_index) {
            const RadioCategory& category = catalog[static_cast<size_t>(catalog_index)];
            CollectionEntry entry;
            entry.title = category.name;
            entry.glyph = glyph::kMusicNote;
            entry.count = category.stations.size();
            entry.show_count = true;
            entry.action_id = catalog_index;
            list_entries_.push_back(std::move(entry));
        };
        if (want_countries) {
            for (const wchar_t* cid : kCountryIds) {
                for (int i = 0; i < static_cast<int>(catalog.size()); ++i) {
                    if (catalog[static_cast<size_t>(i)].id == cid)
                        push_category(i);
                }
            }
        } else {
            for (int i = 0; i < static_cast<int>(catalog.size()); ++i) {
                if (!is_country(catalog[static_cast<size_t>(i)].id))
                    push_category(i);
            }
        }
        break;
    }
    case CollectionKind::RecentYT: {
        const std::vector<RecentSearchItem> merged = merge_recent_searches(
            settings_.youtube_last_song_searches, 0,
            settings_.youtube_last_playlist_searches, 1, 10);
        for (const RecentSearchItem& item : merged) {
            CollectionEntry entry;
            entry.title = last_search_label(item.source, item.index);
            entry.subtitle = item.source == 1 ? L"YouTube playlists" : L"YouTube songs";
            entry.glyph = item.source == 1 ? glyph::kQueue : glyph::kMusicNote;
            entry.action_id = item.source;
            entry.action_index = static_cast<int>(item.index);
            list_entries_.push_back(std::move(entry));
        }
        break;
    }
    case CollectionKind::RecentRadio: {
        const std::vector<RecentSearchItem> merged =
            merge_recent_searches(settings_.radio_last_searches, 2, {}, 2, 10);
        for (const RecentSearchItem& item : merged) {
            CollectionEntry entry;
            entry.title = last_search_label(2, item.index);
            entry.subtitle = L"Radio";
            entry.glyph = glyph::kSearch;
            entry.action_id = 2;
            entry.action_index = static_cast<int>(item.index);
            list_entries_.push_back(std::move(entry));
        }
        break;
    }
    }
}

void App::open_collection_list(CollectionKind kind, int param)
{
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    collection_kind_ = kind;
    collection_param_ = param;
    ViewStateSpec spec;
    spec.mode = ViewMode::CollectionList;
    spec.collection_kind = static_cast<int>(kind);
    spec.collection_param = param;
    spec.title = list_header();
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::activate_list_row(size_t row)
{
    if (row >= list_entries_.size())
        return;
    const CollectionEntry entry = list_entries_[row];
    if (view_mode_ == ViewMode::SmartList) {
        const SmartGroup& group = smart_list_group(row);
        open_smart_group(smart_kind_, group.name, group.artist);
        return;
    }
    if (view_mode_ != ViewMode::CollectionList)
        return;
    switch (collection_kind_) {
    case CollectionKind::FavGroups:
        open_collection_list(CollectionKind::FavGroupPlaylists, entry.action_id);
        break;
    case CollectionKind::FavGroupPlaylists:
    case CollectionKind::YTSavedPlaylists:
        open_youtube_playlist(entry.action_id);
        break;
    case CollectionKind::LocalSavedPlaylists:
        open_saved_playlist(entry.action_id);
        break;
    case CollectionKind::RadioCountries:
    case CollectionKind::RadioCategories:
        if (entry.action_id >= 0 &&
            static_cast<size_t>(entry.action_id) < radio_catalog().size())
            open_radio_group(
                radio_catalog()[static_cast<size_t>(entry.action_id)].id);
        break;
    case CollectionKind::RecentYT:
        open_last_search(entry.action_id, static_cast<size_t>(entry.action_index));
        break;
    case CollectionKind::RecentRadio:
        open_last_search(2, static_cast<size_t>(entry.action_index));
        break;
    }
}

void App::play_list_row(size_t row)
{
    if (row >= list_entries_.size())
        return;
    const CollectionEntry entry = list_entries_[row];
    if (view_mode_ == ViewMode::SmartList) {
        const SmartGroup& group = smart_list_group(row);
        play_smart_group(smart_kind_, group.name, group.artist);
        return;
    }
    if (view_mode_ != ViewMode::CollectionList)
        return;
    switch (collection_kind_) {
    case CollectionKind::FavGroups: {
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            if (fav_group_contains(entry.action_id,
                                   youtube_playlists_[static_cast<size_t>(i)].id)) {
                play_youtube_playlist_from_start(i);
                break;
            }
        }
        break;
    }
    case CollectionKind::FavGroupPlaylists:
    case CollectionKind::YTSavedPlaylists:
        play_youtube_playlist_from_start(entry.action_id);
        break;
    case CollectionKind::LocalSavedPlaylists:
        play_saved_playlist(entry.action_id);
        break;
    case CollectionKind::RadioCountries:
    case CollectionKind::RadioCategories: {
        int flat = 0;
        const std::vector<RadioCategory>& catalog = radio_catalog();
        for (int i = 0; i < entry.action_id && i < static_cast<int>(catalog.size()); ++i)
            flat += static_cast<int>(catalog[static_cast<size_t>(i)].stations.size());
        play_radio_station_group(flat);
        break;
    }
    case CollectionKind::RecentYT:
        play_last_search(entry.action_id, static_cast<size_t>(entry.action_index));
        break;
    case CollectionKind::RecentRadio:
        play_last_search(2, static_cast<size_t>(entry.action_index));
        break;
    }
}

void App::open_track_album(const Track& track)
{
    if (track.path.empty())
        return;
    const SmartViewOptions options{ &settings_.library_roots, true };
    const SmartEffectiveFields eff = smart_effective_fields(track, options);
    const std::wstring album_key = smart_view_album_key(eff.album);
    const std::wstring artist_key = smart_view_artist_key(eff.album_artist);
    const std::vector<SmartGroup>& albums = smart_groups(SmartGroupKind::Album);
    for (const SmartGroup& group : albums) {
        if (smart_view_album_key(group.name) == album_key &&
            smart_view_artist_key(group.artist) == artist_key) {
            const std::wstring name = group.name;
            const std::wstring artist = group.artist;
            open_smart_group(SmartGroupKind::Album, name, artist);
            return;
        }
    }
    open_smart_group(SmartGroupKind::Album,
                     eff.album.empty() ? std::wstring(kUnknownAlbum) : eff.album,
                     eff.album_artist.empty() ? std::wstring(kUnknownArtist) : eff.album_artist);
}

void App::open_track_artist(const Track& track)
{
    if (track.path.empty())
        return;
    const SmartViewOptions options{ &settings_.library_roots, true };
    const SmartEffectiveFields eff = smart_effective_fields(track, options);
    const std::wstring artist_key = smart_view_artist_key(eff.artist);
    const std::vector<SmartGroup>& artists = smart_groups(SmartGroupKind::Artist);
    for (const SmartGroup& group : artists) {
        if (smart_view_artist_key(group.name) == artist_key) {
            open_smart_group(SmartGroupKind::Artist, group.name, std::wstring());
            return;
        }
    }
    open_smart_group(SmartGroupKind::Artist,
                     eff.artist.empty() ? std::wstring(kUnknownArtist) : eff.artist,
                     std::wstring());
}

bool App::can_open_track_folder(const std::wstring& file_path) const
{
    if (file_path.empty())
        return false;
    const std::wstring lower = to_lower_ascii(file_path);
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0)
        return false;
    const std::wstring folder = normalize_root(parent_folder_path(file_path));
    if (folder.empty())
        return false;
    return find_root_for_path(folder) >= 0;
}

void App::open_track_folder(const std::wstring& file_path)
{
    if (!can_open_track_folder(file_path))
        return;
    const std::wstring folder = normalize_root(parent_folder_path(file_path));
    if (settings_.explorer_view) {
        explorer_enter_folder(folder);
        return;
    }
    const int root = find_root_for_path(folder);
    if (root < 0)
        return;
    std::wstring prefix = folder;
    if (!prefix.empty() && prefix.back() != L'\\' && prefix.back() != L'/')
        prefix.push_back(L'\\');
    set_view_folder(static_cast<int64_t>(root), prefix, path_display_name(folder));
}

void App::play_smart_group(SmartGroupKind kind, const std::wstring& name,
                           const std::wstring& artist)
{
    const std::vector<Track>& tracks = library_.tracks();
    if (tracks.empty())
        return;
    const SmartViewOptions options{ &settings_.library_roots, true };
    std::vector<uint32_t> indices;
    switch (kind) {
    case SmartGroupKind::Artist:
        indices = tracks_for_artist(tracks, name, options);
        break;
    case SmartGroupKind::Album:
        indices = tracks_for_album(tracks, name, artist, options);
        break;
    case SmartGroupKind::Genre:
        indices = tracks_for_genre(tracks, name, options);
        break;
    }
    if (indices.empty())
        return;
    TabViewMemory origin;
    origin.kind = TabViewKind::SmartGroup;
    origin.smart_kind = static_cast<int>(kind);
    origin.smart_name = name;
    origin.smart_artist = kind == SmartGroupKind::Album ? artist : std::wstring();
    origin.title = kind == SmartGroupKind::Album && !artist.empty()
                       ? name + L" \u00B7 " + artist
                       : name;
    play_snapshot_tracks(library_.snapshot(), indices, 0, &origin);
}

void App::add_smart_group_to_queue(SmartGroupKind kind, const std::wstring& name,
                                   const std::wstring& artist)
{
    const std::vector<Track> items = smart_group_tracks(kind, name, artist);
    if (items.empty())
        return;
    add_to_queue_tracks(items);
}

void App::open_recommended_view()
{
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    filter_text_.clear();
    ViewStateSpec spec;
    spec.mode = ViewMode::Recommended;
    spec.title = L"Recommended for you";
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::refresh_recommended_view()
{
    if (view_mode_ != ViewMode::Recommended)
        return;
    recompute_view();
    main_window_.on_view_changed(true, false);
}
