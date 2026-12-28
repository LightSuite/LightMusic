#include "app.h"
#include "app_internal.h"
#include "format.h"
#include "radio_search.h"

namespace {

// Allocation-free case-insensitive http(s) prefix check (called per visible
// row per repaint; the previous to_lower_ascii copy allocated per row).
bool starts_with_http_ci(const std::wstring& s)
{
    auto eq = [](const wchar_t* p, const wchar_t* lit, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            wchar_t a = p[i];
            if (a >= L'A' && a <= L'Z')
                a = static_cast<wchar_t>(a - L'A' + L'a');
            if (a != lit[i])
                return false;
        }
        return true;
    };
    return (s.size() >= 7 && eq(s.data(), L"http://", 7)) ||
           (s.size() >= 8 && eq(s.data(), L"https://", 8));
}

} // namespace

// ---------------------------------------------------------------------------
// TrackRowModel
// ---------------------------------------------------------------------------

size_t App::row_count() const
{
    if (view_mode_ == ViewMode::CollectionList)
        return list_entries_.size();
    if (view_mode_ == ViewMode::SmartList)
        return smart_list_groups_.size();
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_))
        return explorer_entries_.size();
    return visible_.size();
}

const Track& App::row_track(size_t row) const
{
    static const Track empty;
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        const Track* track = explorer_track_at(row);
        return track ? *track : empty;
    }
    if (row >= visible_.size())
        return empty;
    const uint32_t index = visible_[row];
    const std::vector<Track>& tracks = active_tracks();
    if (index >= tracks.size())
        return empty;
    return tracks[index];
}

const std::vector<Track>& App::active_tracks() const
{
    if (view_mode_ == ViewMode::SavedPlaylist)
        return playlist_library_.tracks();
    if (view_mode_is_smart(view_mode_))
        return smart_library_.tracks();
    if (view_mode_ == ViewMode::Radio) {
        if (radio_view_user_)
            return radio_user_tracks_;
        if (!radio_view_group_id_.empty())
            return radio_group_tracks_;
        return radio_default_tracks_;
    }
    if (view_mode_ == ViewMode::RadioSearch)
        return radio_search_tracks_;
    if (view_mode_ == ViewMode::YouTubePlaylist)
        return youtube_library_.tracks();
    if (view_mode_ == ViewMode::YouTubeSearch)
        return youtube_search_tracks_;
    if (view_mode_ == ViewMode::Recommended)
        return recommended_view_tracks_;
    return library_.tracks();
}

std::shared_ptr<const std::vector<Track>> App::active_snapshot() const
{
    if (view_mode_ == ViewMode::SavedPlaylist)
        return playlist_library_.snapshot();
    if (view_mode_is_smart(view_mode_))
        return smart_library_.snapshot();
    if (view_mode_ == ViewMode::YouTubePlaylist)
        return youtube_library_.snapshot();
    if (view_mode_ == ViewMode::YouTubeSearch || view_mode_ == ViewMode::RadioSearch ||
        view_mode_ == ViewMode::Recommended)
        return nullptr;
    return library_.snapshot();
}

bool App::row_is_current(size_t row) const
{
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_))
        return explorer_row_is_current(row);
    return static_cast<int>(row) == current_row_;
}

const ExplorerEntry& App::explorer_entry(size_t row) const
{
    static const ExplorerEntry empty;
    if (row >= explorer_entries_.size())
        return empty;
    return explorer_entries_[row];
}

const Track* App::explorer_track_at(size_t row) const
{
    if (row >= explorer_entries_.size())
        return nullptr;
    const ExplorerEntry& entry = explorer_entries_[row];
    if (entry.is_folder)
        return nullptr;
    const std::vector<Track>& tracks = library_.tracks();
    if (entry.track_index >= tracks.size())
        return nullptr;
    return &tracks[entry.track_index];
}

bool App::explorer_row_is_current(size_t row) const
{
    if (row >= explorer_entries_.size())
        return false;
    const ExplorerEntry& entry = explorer_entries_[row];
    if (entry.is_folder)
        return false;
    const Track* current = queue_.current();
    return current && current->path == entry.full_path;
}

bool App::explorer_top_level() const
{
    return explorer_root_.empty();
}

bool App::row_is_queue() const
{
    return false;
}

bool App::row_is_dimmed(size_t row) const
{
    if ((view_mode_ != ViewMode::Radio && view_mode_ != ViewMode::RadioSearch) ||
        row >= visible_.size())
        return false;
    const uint32_t index = visible_[row];
    const std::vector<Track>& tracks = active_tracks();
    if (index >= tracks.size())
        return false;
    return radio_failed_urls_.find(tracks[index].path) != radio_failed_urls_.end();
}

bool App::row_is_liked(size_t row) const
{
    const Track& track = row_track(row);
    if (track.path.empty())
        return false;
    // In YouTube playlist search, the row action is Save Playlist: the check
    // means the playlist already lives in the YouTube sidebar, not liked songs.
    if (view_mode_ == ViewMode::YouTubeSearch &&
        youtube_search_kind_ == YouTubeSearchKind::Playlists) {
        return youtube_playlist_index_for_url(track.path) >= 0;
    }
    return is_track_liked(track);
}

int App::youtube_playlist_index_for_url(const std::wstring& url) const
{
    if (url.empty())
        return -1;
    const YouTubeUrlInfo info = parse_youtube_url(url);
    if (!info.valid || info.playlist_id.empty())
        return -1;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == info.playlist_id)
            return static_cast<int>(i);
    }
    return -1;
}

 // namespace

std::wstring App::radio_artwork_key(const Track& track) const
{
    if (starts_with_http_ci(track.path)) {
        if (track.title.empty() && track.radio_homepage.empty() && track.artwork_url.empty())
            return std::wstring();
        return radio_station_artwork_path(track.title, track.path, track.radio_homepage,
                                          track.artwork_url);
    }
    if (track.artwork_url.empty())
        return std::wstring();
    return radio_logo_artwork_path(track.artwork_url);
}

std::wstring App::track_artwork_path(const Track& track) const
{
    if (const std::wstring logo = radio_artwork_key(track); !logo.empty())
        return logo;
    if (track.path.empty())
        return std::wstring();
    // YouTube tracks keep their synthetic "youtube:<videoId>" path: the
    // artwork cache resolves it to the downloaded thumbnail on a worker.
    if (starts_with_http_ci(track.path))
        return std::wstring();
    return track.path;
}

std::wstring App::row_artwork_path(size_t row) const
{
    return track_artwork_path(row_track(row));
}

bool App::is_track_liked(const Track& track) const
{
    if (track.path.empty())
        return false;

    // Liked membership is queried for every visible row on every repaint.
    // The previous implementation rescanned all liked tracks (recomputing
    // path_fold_key with allocations) per row. Cache folded keys in sets,
    // keyed by a stamp over the liked collections (sizes + path hashes);
    // any mutation of those collections changes the stamp and rebuilds.
    const auto mix = [](uint64_t h, uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    };
    const std::hash<std::wstring> hash_str;
    uint64_t stamp = 1469598103934665603ULL;
    const int liked_index = find_saved_playlist(kLikedSongsName);
    const bool has_liked = liked_index >= 0 &&
                           static_cast<size_t>(liked_index) < saved_playlists_.size();
    if (has_liked) {
        const auto& tracks = saved_playlists_[static_cast<size_t>(liked_index)].tracks;
        stamp = mix(stamp, tracks.size());
        for (const Track& liked : tracks)
            stamp = mix(stamp, hash_str(liked.path));
    }
    stamp = mix(stamp, settings_.user_radios.size());
    for (const UserRadio& radio : settings_.user_radios)
        stamp = mix(stamp, hash_str(radio.url));
    const YouTubePlaylist* yt_liked = nullptr;
    for (const YouTubePlaylist& playlist : youtube_playlists_) {
        if (playlist.id == kYouTubeLikedPlaylistId) {
            yt_liked = &playlist;
            break;
        }
    }
    if (yt_liked) {
        stamp = mix(stamp, yt_liked->entries.size());
        for (const YouTubeEntry& entry : yt_liked->entries)
            stamp = mix(stamp, hash_str(entry.id));
    }
    if (!liked_cache_built_ || stamp != liked_cache_stamp_) {
        liked_cache_stamp_ = stamp;
        liked_cache_built_ = true;
        liked_path_keys_.clear();
        liked_radio_keys_.clear();
        liked_youtube_ids_.clear();
        if (has_liked) {
            for (const Track& liked : saved_playlists_[static_cast<size_t>(liked_index)].tracks)
                liked_path_keys_.insert(path_fold_key(liked.path));
        }
        for (const UserRadio& radio : settings_.user_radios)
            liked_radio_keys_.insert(path_fold_key(radio.url));
        if (yt_liked) {
            for (const YouTubeEntry& entry : yt_liked->entries)
                liked_youtube_ids_.insert(entry.id);
        }
    }

    if (is_youtube_track_path(track.path)) {
        const std::wstring id = youtube_video_id_from_path(track.path);
        return liked_youtube_ids_.find(id) != liked_youtube_ids_.end();
    }
    const std::wstring key = path_fold_key(track.path);
    if (starts_with_http_ci(track.path))
        return liked_radio_keys_.find(key) != liked_radio_keys_.end();
    return liked_path_keys_.find(key) != liked_path_keys_.end();
}

void App::build_radio_catalog_tracks()
{
    radio_default_tracks_.clear();
    const std::vector<RadioCategory>& catalog = radio_catalog();
    for (const RadioCategory& category : catalog) {
        for (const RadioStation& station : category.stations) {
            Track track;
            track.path = station.url;
            track.title = station.name;
            track.format_ext = station.format;
            track.artwork_url = station.favicon;
            radio_default_tracks_.push_back(std::move(track));
        }
    }
    rebuild_user_radio_tracks();
}

void App::rebuild_user_radio_tracks()
{
    radio_user_tracks_.clear();
    radio_user_tracks_.reserve(settings_.user_radios.size());
    for (const UserRadio& radio : settings_.user_radios) {
        if (radio.name.empty() || radio.url.empty())
            continue;
        Track track;
        track.path = radio.url;
        track.title = radio.name;
        track.format_ext = radio.format.empty() ? L"mp3" : radio.format;
        track.artwork_url = radio.favicon;
        track.radio_homepage = radio.homepage;
        radio_user_tracks_.push_back(std::move(track));
    }
}

void App::mark_radio_failed(const std::wstring& url)
{
    if (!url.empty())
        radio_failed_urls_.insert(url);
}

void App::clear_radio_failed(const std::wstring& url)
{
    if (!url.empty())
        radio_failed_urls_.erase(url);
}

int App::row_number(size_t row) const
{
    const Track* track = nullptr;
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        track = explorer_track_at(row);
    } else if (row < visible_.size()) {
        const uint32_t index = visible_[row];
        const std::vector<Track>& tracks = active_tracks();
        if (index < tracks.size())
            track = &tracks[index];
    }
    // The tag number only means something inside a single album;
    // everywhere else (All Tracks, mixed lists) # is list position.
    if (!track || track->track_no == 0 || view_mode_ != ViewMode::SmartAlbum)
        return static_cast<int>(row) + 1;
    return static_cast<int>(track->track_no);
}

size_t App::queue_size() const
{
    return queue_.size();
}

const Track* App::queue_track(size_t index) const
{
    return queue_.track_at(index);
}

int App::queue_current_index() const
{
    return queue_.current_index();
}

bool App::queue_row_is_liked(size_t index) const
{
    const Track* track = queue_.track_at(index);
    return track && is_track_liked(*track);
}

const Track* App::visible_track(int row) const
{
    if (view_mode_ == ViewMode::SmartList)
        return nullptr; // group rows are not tracks
    if (row < 0 || static_cast<size_t>(row) >= row_count())
        return nullptr;
    if (settings_.explorer_view)
        return explorer_track_at(static_cast<size_t>(row));
    return &row_track(static_cast<size_t>(row));
}

std::wstring App::visible_path(int row) const
{
    if (row < 0 || static_cast<size_t>(row) >= row_count())
        return std::wstring();
    if (settings_.explorer_view)
        return explorer_entries_[static_cast<size_t>(row)].full_path;
    const Track* t = visible_track(row);
    return t ? t->path : std::wstring();
}

int App::find_visible_row_by_path(const std::wstring& path) const
{
    if (path.empty())
        return -1;
    const size_t count = row_count();
    if (settings_.explorer_view) {
        for (size_t r = 0; r < count; ++r) {
            if (path_equals(explorer_entries_[r].full_path, path))
                return static_cast<int>(r);
        }
        return -1;
    }
    for (size_t r = 0; r < count; ++r) {
        if (row_track(r).path == path)
            return static_cast<int>(r);
    }
    return -1;
}
