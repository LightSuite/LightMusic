#include "app.h"
#include "app_internal.h"
#include "platform/action_log.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <unordered_set>

#include "decoder.h"
#include "youtube_ytdlp.h"

using lm_app::analyse_track_gain_db;
using lm_app::find_search_cache;
using lm_app::sanitize_search_query;
using lm_app::store_search_cache;
using lm_app::youtube_dead_error;

namespace {

void append_youtube_entry_tracks(std::vector<Track>& tracks, const std::vector<YouTubeEntry>& hits)
{
    tracks.reserve(hits.size());
    for (const YouTubeEntry& hit : hits)
        tracks.push_back(youtube_entry_to_track(hit, std::wstring()));
}

void append_youtube_playlist_hits(std::vector<Track>& tracks,
                                  const std::vector<YouTubeSearchResult>& hits)
{
    tracks.reserve(hits.size());
    for (const YouTubeSearchResult& hit : hits) {
        Track track;
        track.path = hit.url;
        track.title = hit.title;
        track.artist = hit.channel;
        tracks.push_back(std::move(track));
    }
}

} // namespace

namespace lm_app {

const std::vector<Track>* find_search_cache(const SearchResultCache& cache,
                                            const std::wstring& query)
{
    for (const auto& entry : cache) {
        if (entry.first == query)
            return &entry.second;
    }
    return nullptr;
}

void store_search_cache(SearchResultCache& cache, const std::wstring& query,
                        const std::vector<Track>& results)
{
    for (size_t i = 0; i < cache.size(); ++i) {
        if (cache[i].first == query) {
            cache[i].second = results;
            return;
        }
    }
    cache.insert(cache.begin(), { query, results });
    if (cache.size() > kLastSearchLimit)
        cache.resize(kLastSearchLimit);
}

// yt-dlp/YouTube wording for permanently dead ids (vs transient errors).
bool youtube_dead_error(const std::wstring& error)
{
    return error.find(L"unavailable") != std::wstring::npos ||
           error.find(L"not available") != std::wstring::npos ||
           error.find(L"Private video") != std::wstring::npos ||
           error.find(L"Deleted video") != std::wstring::npos;
}

} // namespace lm_app

void App::queue_youtube_playlist(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= youtube_playlists_.size())
        return;
    const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    std::vector<Track> tracks;
    tracks.reserve(playlist.entries.size());
    for (const YouTubeEntry& entry : playlist.entries)
        tracks.push_back(youtube_entry_to_track(entry, playlist.title));
    add_to_queue_tracks(tracks);
}

void App::queue_youtube_search_playlist(int row)
{
    if (view_mode_ != ViewMode::YouTubeSearch ||
        youtube_search_kind_ == YouTubeSearchKind::Songs)
        return;
    if (row < 0 || static_cast<size_t>(row) >= visible_.size())
        return;
    const uint32_t index = visible_[static_cast<size_t>(row)];
    if (index >= youtube_search_tracks_.size())
        return;
    const YouTubeUrlInfo info = parse_youtube_url(youtube_search_tracks_[index].path);
    if (!info.valid)
        return;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == info.playlist_id) {
            queue_youtube_playlist(static_cast<int>(i));
            return;
        }
    }
    // Unsaved: import as preview in the background and queue its tracks
    // when it lands (drain_youtube_imports), without opening or saving.
    youtube_pending_play_ = false;
    youtube_pending_play_url_.clear();
    youtube_pending_queue_ = true;
    youtube_pending_queue_url_ = info.canonical_url;
    youtube_pending_generation_ = user_play_generation_;
    launch_youtube_import(info.canonical_url, info.playlist_id, -1, false);
}

void App::ensure_youtube_library(int index)
{
    std::vector<Track> tracks;
    const YouTubePlaylist* playlist = nullptr;
    if (youtube_preview_)
        playlist = &youtube_preview_playlist_;
    else if (index >= 0 && static_cast<size_t>(index) < youtube_playlists_.size())
        playlist = &youtube_playlists_[static_cast<size_t>(index)];
    if (playlist) {
        tracks.reserve(playlist->entries.size());
        for (const YouTubeEntry& entry : playlist->entries)
            tracks.push_back(youtube_entry_to_track(entry, playlist->title));
    }
    youtube_library_.set_tracks(std::move(tracks));
}

bool App::launch_youtube_import(const std::wstring& url, const std::wstring& playlist_id,
                                int replace_index, bool save, bool open_after, bool autoplay,
                                int playlist_limit)
{
    auto state = std::make_shared<YouTubePendingImport>();
    state->id = playlist_id;
    state->url = url;
    state->replace_index = replace_index;
    state->save = save;
    state->open_after = open_after;
    state->autoplay = autoplay;
    // Autoplay playlist ids are the mix id itself: RD<videoId>.
    state->autoplay_for =
        autoplay && playlist_id.size() > 2 ? playlist_id.substr(2) : std::wstring();
    state->autoplay_seed_title = autoplay ? autoplay_pending_title_ : std::wstring();
    youtube_imports_.push_back(state);
    if (!autoplay) {
        status_error_.clear();
        if (find_ytdlp_path().empty())
            status_note_ = L"Setting up YouTube support...";
        else
            status_note_ = replace_index >= 0 ? L"Refreshing YouTube playlist..."
                                              : L"Loading YouTube playlist...";
        main_window_.invalidate_transport();
    }
    std::thread([state, url, playlist_id, playlist_limit]() {
        std::wstring title;
        std::vector<YouTubeEntry> entries;
        std::wstring error;
        const bool ok = fetch_youtube_listing(url, title, entries, error, playlist_limit);
        std::lock_guard<std::mutex> lock(state->mutex);
        if (ok) {
            state->playlist.id = playlist_id;
            state->playlist.url = url;
            state->playlist.title = title.empty() ? L"YouTube" : title;
            state->playlist.entries = std::move(entries);
        } else {
            state->error = error;
        }
        state->ok = ok;
        state->done = true;
    }).detach();
    return true;
}

bool App::add_youtube_playlist(const std::wstring& url, std::wstring* error_out,
                               bool open_after)
{
    const YouTubeUrlInfo info = parse_youtube_url(url);
    if (!info.valid) {
        if (error_out)
            *error_out = L"Paste a YouTube playlist or video link.";
        return false;
    }
    for (const YouTubePlaylist& playlist : youtube_playlists_) {
        if (playlist.id == info.playlist_id) {
            if (error_out)
                *error_out = L"This playlist is already in YouTube.";
            return false;
        }
    }
    for (const auto& pending : youtube_imports_) {
        if (pending->replace_index < 0 && pending->id == info.playlist_id) {
            if (error_out)
                *error_out = L"This playlist is already loading.";
            return false;
        }
    }
    return launch_youtube_import(info.canonical_url, info.playlist_id, -1, true, open_after);
}

void App::refresh_youtube_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return;
    const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    if (is_youtube_local_playlist_id(playlist.id)) {
        status_note_.clear();
        status_error_ = L"This playlist is stored locally and has no YouTube link to refresh.";
        youtube_playlist_error_index_ = index;
        youtube_playlist_error_ = status_error_;
        main_window_.invalidate_all();
        main_window_.on_playback_changed();
        return;
    }
    for (const auto& pending : youtube_imports_) {
        if (pending->id == playlist.id) {
            status_error_.clear();
            status_note_ = L"This playlist is already loading.";
            main_window_.invalidate_transport();
            return;
        }
    }
    if (youtube_playlist_error_index_ == index) {
        youtube_playlist_error_index_ = -1;
        youtube_playlist_error_.clear();
    }
    launch_youtube_import(playlist.url, playlist.id, index);
    main_window_.invalidate_all();
}

void App::set_youtube_search_kind(YouTubeSearchKind kind)
{
    if (kind == youtube_search_kind_)
        return;
    youtube_search_kind_ = kind;
    if (view_mode_ != ViewMode::YouTubeSearch)
        return;
    const std::wstring query = youtube_query_;
    // Seed the per-kind single cache from the per-query result cache when
    // this query was fetched for the target kind earlier (history clicks
    // and previous switches), so the switch below stays instant.
    {
        std::vector<Track>& mutable_cache =
            kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                             : youtube_playlist_search_cache_;
        std::wstring& mutable_query = kind == YouTubeSearchKind::Songs
                                          ? youtube_song_search_cache_query_
                                          : youtube_playlist_search_cache_query_;
        const SearchResultCache& result_cache =
            kind == YouTubeSearchKind::Songs ? youtube_song_result_cache_
                                             : youtube_playlist_result_cache_;
        if (mutable_query != query) {
            if (const std::vector<Track>* hit = find_search_cache(result_cache, query)) {
                mutable_cache = *hit;
                mutable_query = query;
            }
        }
    }
    // Instant switch when this query was already fetched for the target
    // kind (searches run for both kinds in parallel, see start_youtube_search).
    const std::vector<Track>& cache =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                         : youtube_playlist_search_cache_;
    const std::wstring& cache_query =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_query_
                                         : youtube_playlist_search_cache_query_;
    if (!query.empty() && cache_query == query && !cache.empty()) {
        youtube_search_tracks_ = cache;
        youtube_search_shown_ = std::min<size_t>(25, cache.size());
        youtube_search_title_ = query;
        ViewStateSpec spec;
        spec.mode = ViewMode::YouTubeSearch;
        spec.title = L"YouTube: " + query;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
        recompute_view();
        main_window_.on_view_changed(false, true);
        main_window_.on_playback_changed();
        return;
    }
    youtube_search_tracks_.clear();
    youtube_search_title_.clear();
    recompute_view();
    main_window_.on_view_changed(false, true);
    if (!query.empty()) {
        start_youtube_search(query);
        return;
    }
    main_window_.on_playback_changed();
}

bool App::start_youtube_search(const std::wstring& query)
{
    std::wstring trimmed = sanitize_search_query(query);
    if (trimmed.empty())
        return false;
    cancel_pending_sidebar_play();
    // One view switch + one history entry for the row open; results landing
    // later keep the same snapshot and never duplicate history.
    {
        ViewStateSpec spec;
        spec.mode = ViewMode::YouTubeSearch;
        spec.title = L"YouTube: " + trimmed;
        spec.reset_explorer_view = true;
        switch_view(std::move(spec));
    }
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_query_ = trimmed;
    youtube_search_title_.clear();
    youtube_search_tracks_.clear();
    youtube_search_error_.clear();
    lm_log(L"search", L"start kind=" +
                          std::wstring(youtube_search_kind_ == YouTubeSearchKind::Songs
                                           ? L"Songs"
                                           : L"Playlists") +
                          L" q=" + trimmed);
    youtube_search_shown_ = 25;
    youtube_has_more_[static_cast<int>(youtube_search_kind_)] = true;
    youtube_continuation_[static_cast<int>(youtube_search_kind_)].clear();
    // Fetch only the visible kind; the other kind is fetched when the user
    // switches (and cached per query), so a search never queues behind the
    // other kind's run.
    launch_youtube_search_kind(youtube_search_kind_, trimmed);
    const YouTubeSearchKind kind = youtube_search_kind_;
    status_error_.clear();
    status_note_ = find_ytdlp_path().empty()
                       ? L"Setting up YouTube support..."
                       : (kind == YouTubeSearchKind::Songs ? L"Searching YouTube songs..."
                                                           : L"Searching YouTube playlists...");
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.invalidate_transport();
    main_window_.invalidate_all();
    return true;
}

bool App::launch_youtube_search_kind(YouTubeSearchKind kind, const std::wstring& query)
{
    std::shared_ptr<YouTubePendingSearch>& slot =
        kind == YouTubeSearchKind::Songs ? youtube_search_state_
                                         : youtube_playlist_search_state_;
    if (slot && slot->query == query)
        return true; // already fetching this kind for this query
    auto state = std::make_shared<YouTubePendingSearch>();
    state->kind = kind;
    state->query = query;
    slot = state;
    const std::wstring trimmed = query;
    std::thread([state, trimmed, kind]() {
        std::vector<Track> tracks;
        std::wstring error;
        std::wstring continuation;
        bool ok = false;
        if (kind == YouTubeSearchKind::Songs) {
            std::vector<YouTubeEntry> hits;
            ok = search_youtube_songs(trimmed, hits, error, 25, &continuation);
            append_youtube_entry_tracks(tracks, hits);
        } else {
            std::vector<YouTubeSearchResult> hits;
            ok = search_youtube_playlists(trimmed, hits, error, 25, &continuation);
            append_youtube_playlist_hits(tracks, hits);
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->results = std::move(tracks);
        state->error = std::move(error);
        state->continuation = std::move(continuation);
        state->ok = ok;
        state->done = true;
    }).detach();
    return true;
}

void App::open_youtube_search()
{
    youtube_pending_play_ = false;
    youtube_pending_play_url_.clear();
    youtube_pending_queue_ = false;
    youtube_pending_queue_url_.clear();
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    youtube_preview_ = false;
    youtube_pending_play_ = false;
    youtube_pending_queue_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_query_.clear();
    youtube_search_kind_ = YouTubeSearchKind::Songs;
    youtube_search_title_.clear();
    youtube_search_tracks_.clear();
    youtube_search_state_.reset();
    youtube_playlist_search_state_.reset();
    youtube_search_error_.clear();
    youtube_song_search_cache_.clear();
    youtube_playlist_search_cache_.clear();
    youtube_song_search_cache_query_.clear();
    youtube_playlist_search_cache_query_.clear();
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubeSearch;
    spec.title = L"YouTube Songs";
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

void App::restore_youtube_search()
{
    // Breadcrumb back from a playlist preview: the search query/kind/results
    // are preserved (preview opening no longer clears them), so return to
    // the exact results the user came from instead of an empty search.
    youtube_search_error_.clear();
    youtube_preview_ = false;
    youtube_pending_play_ = false;
    youtube_pending_queue_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_search_error_.clear();
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubeSearch;
    spec.title = !youtube_search_title_.empty()
                     ? youtube_search_title_
                     : (youtube_search_kind_ == YouTubeSearchKind::Playlists
                            ? L"YouTube Playlists"
                            : L"YouTube Songs");
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

void App::open_last_search(int source, size_t index)
{
    if (source == 2) {
        if (index >= settings_.radio_last_searches.size())
            return;
        const std::wstring query =
            last_search_query_of(settings_.radio_last_searches[index]);
        // Already open (including loading / empty / error): never reload.
        if (view_mode_ == ViewMode::RadioSearch && radio_query_ == query)
            return;
        if (query == radio_query_ && !radio_search_title_.empty() &&
            !radio_search_tracks_.empty()) {
            restore_radio_search();
            return;
        }
        // Cached results reopen instantly; only a freshly typed search
        // (start_radio_search from the search box) bypasses this cache.
        if (const std::vector<Track>* hit = find_search_cache(radio_result_cache_, query)) {
            radio_query_ = query;
            radio_search_tracks_ = *hit;
            radio_search_title_ = query;
            radio_search_shown_ = std::min<size_t>(25, hit->size());
            radio_has_more_ = hit->size() >= 25;
            radio_search_error_.clear();
            restore_radio_search();
            return;
        }
        start_radio_search(query);
        return;
    }
    const YouTubeSearchKind kind =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    const std::vector<std::wstring>& history =
        kind == YouTubeSearchKind::Songs ? settings_.youtube_last_song_searches
                                         : settings_.youtube_last_playlist_searches;
    if (index >= history.size())
        return;
    const std::wstring query = last_search_query_of(history[index]);
    // Already open (including loading / empty / error): never reload.
    if (view_mode_ == ViewMode::YouTubeSearch && youtube_search_kind_ == kind &&
        youtube_query_ == query)
        return;
    if (query == youtube_query_ && youtube_search_kind_ == kind &&
        !youtube_search_title_.empty() && !youtube_search_tracks_.empty()) {
        restore_youtube_search();
        return;
    }
    // Cached results reopen instantly (sidebar history click); a freshly
    // typed search in the search box always runs a new network search.
    const SearchResultCache& result_cache =
        kind == YouTubeSearchKind::Songs ? youtube_song_result_cache_
                                         : youtube_playlist_result_cache_;
    if (const std::vector<Track>* hit = find_search_cache(result_cache, query)) {
        youtube_search_kind_ = kind;
        youtube_query_ = query;
        youtube_search_tracks_ = *hit;
        youtube_search_title_ = query;
        youtube_search_shown_ = std::min<size_t>(25, hit->size());
        youtube_has_more_[static_cast<int>(kind)] = hit->size() >= 25;
        std::vector<Track>& single_cache =
            kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                             : youtube_playlist_search_cache_;
        std::wstring& single_query = kind == YouTubeSearchKind::Songs
                                         ? youtube_song_search_cache_query_
                                         : youtube_playlist_search_cache_query_;
        single_cache = *hit;
        single_query = query;
        youtube_search_error_.clear();
        restore_youtube_search();
        return;
    }
    // Assign the kind directly: set_youtube_search_kind() would switch or
    // re-run for the old query first. start_youtube_search then performs
    // the view switch for the new query/kind.
    youtube_search_kind_ = kind;
    start_youtube_search(query);
}

int App::active_last_search_index() const
{
    if (view_mode_ == ViewMode::YouTubeSearch && !youtube_search_title_.empty()) {
        return find_last_search(youtube_search_kind_ == YouTubeSearchKind::Songs
                                    ? settings_.youtube_last_song_searches
                                    : settings_.youtube_last_playlist_searches,
                                youtube_search_title_);
    }
    if (view_mode_ == ViewMode::RadioSearch && !radio_search_title_.empty())
        return find_last_search(settings_.radio_last_searches, radio_search_title_);
    return -1;
}

void App::play_youtube_search_playlist(int row)
{
    if (view_mode_ != ViewMode::YouTubeSearch ||
        youtube_search_kind_ == YouTubeSearchKind::Songs)
        return;
    if (row < 0 || static_cast<size_t>(row) >= visible_.size())
        return;
    const uint32_t index = visible_[static_cast<size_t>(row)];
    if (index >= youtube_search_tracks_.size())
        return;
    const YouTubeUrlInfo info = parse_youtube_url(youtube_search_tracks_[index].path);
    if (!info.valid)
        return;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == info.playlist_id) {
            open_youtube_playlist(static_cast<int>(i));
            if (!visible_.empty())
                play_visible_rows({ 0 }, 0);
            return;
        }
    }
    // Unsaved playlist: import as preview, then play from the top when the
    // import lands (see drain_youtube_imports).
    youtube_pending_play_ = true;
    youtube_pending_play_url_ = info.canonical_url;
    youtube_pending_queue_ = false;
    youtube_pending_queue_url_.clear();
    youtube_pending_generation_ = user_play_generation_;
    launch_youtube_import(info.canonical_url, info.playlist_id, -1, false);
}

void App::open_youtube_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (youtube_playlist_error_index_ == index) {
        youtube_playlist_error_index_ = -1;
        youtube_playlist_error_.clear();
    }
    youtube_query_.clear();
    youtube_search_state_.reset();
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubePlaylist;
    spec.title = youtube_playlists_[static_cast<size_t>(index)].title;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    youtube_playlist_index_ = index;
    youtube_sort_column_ = -1;
    youtube_sort_desc_ = false;
    ensure_youtube_library(index);
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

void App::open_youtube_preview_view()
{
    if (!youtube_preview_)
        return;
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    // Keep youtube_query_/kind/tracks/title: breadcrumb back from the
    // preview restores this exact search (restore_youtube_search).
    youtube_search_state_.reset();
    YouTubePlaylist preview = youtube_preview_playlist_;
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubePlaylist;
    spec.title = preview.title;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    youtube_preview_ = true;
    youtube_preview_playlist_ = std::move(preview);
    youtube_sort_column_ = -1;
    youtube_sort_desc_ = false;
    ensure_youtube_library(-1);
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

bool App::save_youtube_preview()
{
    if (!youtube_preview_)
        return false;
    for (const YouTubePlaylist& existing : youtube_playlists_) {
        if (existing.id == youtube_preview_playlist_.id) {
            status_error_ = L"This playlist is already in YouTube.";
            main_window_.on_playback_changed();
            return false;
        }
    }
    youtube_playlists_.push_back(youtube_preview_playlist_);
    youtube_playlist_index_ = static_cast<int>(youtube_playlists_.size()) - 1;
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    save_youtube_playlists(youtube_playlists_);
    ensure_youtube_library(youtube_playlist_index_);
    recompute_view();
    status_error_.clear();
    main_window_.on_view_changed(false, false);
    main_window_.on_saved_playlists_changed();
    main_window_.on_playback_changed();
    return true;
}

bool App::rename_youtube_playlist(int index, const std::wstring& name)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return false;
    if (youtube_playlists_[static_cast<size_t>(index)].id == kYouTubeLikedPlaylistId)
        return false;
    std::wstring title;
    for (wchar_t ch : name) {
        if (ch != L'\t' && ch != L'\r' && ch != '\n')
            title.push_back(ch);
    }
    const size_t first = title.find_first_not_of(L" ");
    if (first == std::wstring::npos)
        return false;
    const size_t last = title.find_last_not_of(L" ");
    title = title.substr(first, last - first + 1);
    if (title.empty())
        return false;
    youtube_playlists_[static_cast<size_t>(index)].title = title;
    save_youtube_playlists(youtube_playlists_);
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index) {
        ensure_youtube_library(index);
        recompute_view();
        main_window_.on_view_changed(true, false);
    }
    main_window_.on_saved_playlists_changed();
    return true;
}

int App::remove_youtube_playlists(const std::vector<int>& indices)
{
    const int count = static_cast<int>(youtube_playlists_.size());
    std::vector<size_t> remove;
    for (int index : indices) {
        if (index < 0 || index >= count)
            continue;
        const size_t pos = static_cast<size_t>(index);
        if (youtube_playlists_[pos].id == kYouTubeLikedPlaylistId)
            continue;
        if (std::find(remove.begin(), remove.end(), pos) == remove.end())
            remove.push_back(pos);
    }
    if (remove.empty())
        return 0;
    std::sort(remove.begin(), remove.end());
    std::vector<std::wstring> removed_ids;
    removed_ids.reserve(remove.size());
    for (size_t pos : remove)
        removed_ids.push_back(youtube_playlists_[pos].id);
    std::wstring active_id;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ >= 0 && youtube_playlist_index_ < count) {
        active_id = youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id;
    }

    for (auto it = youtube_imports_.begin(); it != youtube_imports_.end();) {
        const std::shared_ptr<YouTubePendingImport>& pending = *it;
        const bool removed_id =
            std::find(removed_ids.begin(), removed_ids.end(), pending->id) != removed_ids.end();
        const bool removed_index =
            pending->replace_index >= 0 &&
            std::binary_search(remove.begin(), remove.end(),
                               static_cast<size_t>(pending->replace_index));
        if (removed_id || removed_index) {
            it = youtube_imports_.erase(it);
            continue;
        }
        if (pending->replace_index >= 0) {
            int shift = 0;
            for (size_t pos : remove) {
                if (static_cast<int>(pos) < pending->replace_index)
                    ++shift;
            }
            pending->replace_index -= shift;
        }
        ++it;
    }

    // Keep the queue-origin view pointing at the same playlist (or drop it
    // when that playlist itself was removed) so "Go to song" can never
    // resolve to a different playlist after index shifts.
    bool origin_removed = false;
    int origin_shift = 0;
    if (queue_origin_view_.kind == TabViewKind::YTPlaylist) {
        for (size_t pos : remove) {
            if (static_cast<int>(pos) == queue_origin_view_.playlist_index)
                origin_removed = true;
            else if (static_cast<int>(pos) < queue_origin_view_.playlist_index)
                ++origin_shift;
        }
    }
    for (auto it = remove.rbegin(); it != remove.rend(); ++it) {
        youtube_playlists_.erase(
            youtube_playlists_.begin() +
            static_cast<std::vector<YouTubePlaylist>::difference_type>(*it));
    }
    if (origin_removed) {
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
    } else if (origin_shift > 0) {
        queue_origin_view_.playlist_index -= origin_shift;
    }
    save_youtube_playlists(youtube_playlists_);
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_) {
        int active_index = -1;
        if (!active_id.empty()) {
            for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                if (youtube_playlists_[i].id == active_id) {
                    active_index = static_cast<int>(i);
                    break;
                }
            }
        }
        if (!active_id.empty() && active_index < 0) {
            youtube_playlist_index_ = -1;
            ViewStateSpec spec;
            spec.reset_explorer_view = !settings_.explorer_view;
            switch_view(std::move(spec));
            recompute_view();
            main_window_.on_view_changed(false, true);
        } else if (active_index >= 0) {
            youtube_playlist_index_ = active_index;
        }
    }
    main_window_.on_saved_playlists_changed();
    return static_cast<int>(remove.size());
}

int App::create_youtube_playlist(const std::wstring& name)
{
    std::vector<std::wstring> existing;
    existing.reserve(youtube_playlists_.size());
    for (const YouTubePlaylist& playlist : youtube_playlists_)
        existing.push_back(playlist.title);
    YouTubePlaylist playlist;
    playlist.title = make_unique_playlist_name(existing, name);
    playlist.id = next_local_youtube_playlist_id(youtube_playlists_);
    playlist.url = kYouTubeLocalPlaylistUrl;
    youtube_playlists_.push_back(std::move(playlist));
    save_youtube_playlists(youtube_playlists_);
    status_note_.clear();
    status_error_.clear();
    main_window_.on_saved_playlists_changed();
    return static_cast<int>(youtube_playlists_.size()) - 1;
}

int App::ensure_youtube_liked_playlist()
{
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == kYouTubeLikedPlaylistId)
            return static_cast<int>(i);
    }
    YouTubePlaylist playlist;
    playlist.id = kYouTubeLikedPlaylistId;
    playlist.url = kYouTubeLocalPlaylistUrl;
    playlist.title = kLikedSongsName;
    youtube_playlists_.insert(youtube_playlists_.begin(), std::move(playlist));
    save_youtube_playlists(youtube_playlists_);
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ >= 0) {
        ++youtube_playlist_index_;
    }
    main_window_.on_saved_playlists_changed();
    return 0;
}

int App::add_tracks_to_youtube_playlist(int index, const std::vector<Track>& tracks)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()) || tracks.empty())
        return 0;
    YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    std::vector<YouTubeEntry> incoming;
    incoming.reserve(tracks.size());
    for (const Track& track : tracks) {
        if (!is_youtube_track_path(track.path))
            continue;
        YouTubeEntry entry;
        entry.id = youtube_video_id_from_path(track.path);
        if (entry.id.empty())
            continue;
        entry.title = track.title.empty() ? entry.id : track.title;
        entry.channel = track.artist;
        entry.duration_sec = track.duration_sec;
        incoming.push_back(std::move(entry));
    }
    const int added = add_youtube_entries(playlist, incoming);
    status_error_.clear();
    if (added <= 0) {
        status_note_ = L"Already in \"" + playlist.title + L"\".";
        main_window_.on_playback_changed();
        return 0;
    }
    save_youtube_playlists(youtube_playlists_);
    const int skipped = static_cast<int>(incoming.size()) - added;
    status_note_ = L"Added " + std::to_wstring(added) + (added == 1 ? L" track to \"" : L" tracks to \"") +
                   playlist.title + L"\"" +
                   (skipped > 0 ? L" (" + std::to_wstring(skipped) + L" duplicates skipped)." : L".");
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index) {
        ensure_youtube_library(index);
        recompute_view();
        main_window_.on_view_changed(true, false);
        main_window_.on_saved_playlists_changed();
    } else {
        main_window_.on_saved_playlists_changed();
    }
    main_window_.on_playback_changed();
    return added;
}

int App::remove_tracks_from_youtube_playlist(int index,
                                             const std::vector<std::wstring>& paths)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()) || paths.empty())
        return 0;
    std::unordered_set<std::wstring> remove_ids;
    for (const std::wstring& path : paths) {
        const std::wstring id = youtube_video_id_from_path(path);
        if (!id.empty())
            remove_ids.insert(id);
    }
    if (remove_ids.empty())
        return 0;
    YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    const size_t old_size = playlist.entries.size();
    playlist.entries.erase(
        std::remove_if(playlist.entries.begin(), playlist.entries.end(),
                       [&remove_ids](const YouTubeEntry& entry) {
                           return remove_ids.count(entry.id) != 0;
                       }),
        playlist.entries.end());
    const int removed = static_cast<int>(old_size - playlist.entries.size());
    if (removed <= 0)
        return 0;
    save_youtube_playlists(youtube_playlists_);
    status_error_.clear();
    status_note_ = L"Removed " + std::to_wstring(removed) +
                   (removed == 1 ? L" track from \"" : L" tracks from \"") + playlist.title + L"\".";
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index) {
        ensure_youtube_library(index);
        recompute_view();
        main_window_.on_view_changed(true, false);
        main_window_.on_saved_playlists_changed();
    } else {
        main_window_.on_saved_playlists_changed();
    }
    main_window_.on_playback_changed();
    return removed;
}

void App::play_youtube_playlist_from_start(int index)
{
    open_youtube_playlist(index);
    if (row_count() > 0)
        play_visible_rows({ 0 }, 0);
}

void App::start_youtube_download(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    if (!find_cached_youtube_file(video_id).empty())
        return;
    if (youtube_downloads_.find(video_id) != youtube_downloads_.end())
        return;
    auto state = std::make_shared<YouTubeDownloadState>();
    state->id = video_id;
    youtube_downloads_.emplace(video_id, state);
    std::thread([state]() {
        std::wstring file;
        std::wstring error;
        const bool ok = download_youtube_audio(state->id, file, error);
        double gain_db = 0.0;
        bool has_gain = false;
        if (ok && !file.empty()) {
            // Pre-analyse so ReplayGain is already applied on the first sample.
            const double analysed = analyse_track_gain_db(file);
            if (!std::isnan(analysed)) {
                gain_db = analysed;
                has_gain = true;
            }
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->ok = ok;
        state->has_gain = has_gain;
        state->gain_db = gain_db;
        state->file_path = std::move(file);
        state->error = std::move(error);
        state->done = true;
    }).detach();
}

void App::start_youtube_stream(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    if (!find_cached_youtube_file(video_id).empty())
        return;
    if (auto it = youtube_streams_.find(video_id); it != youtube_streams_.end()) {
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(it->second->mutex);
            done = it->second->done;
        }
        if (!done)
            return; // resolve still running for this id
        // A finished (e.g. cancelled by a newer track's resolve) entry must
        // not block a fresh resolve when the user comes back to this track
        // (A -> B -> A): drop it and resolve again below.
        youtube_streams_.erase(it);
    }
    auto state = std::make_shared<YouTubeStreamState>();
    state->id = video_id;
    youtube_streams_.emplace(video_id, state);
    std::thread([state]() {
        YoutubeStreamInfo info;
        std::wstring error;
        const bool ok = resolve_youtube_stream_info(state->id, info, error);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->ok = ok;
        state->info = std::move(info);
        state->error = std::move(error);
        state->done = true;
    }).detach();
}

void App::drain_youtube_streams()
{
    struct FinishedStream {
        std::wstring id;
        bool ok = false;
        YoutubeStreamInfo info;
    };
    std::vector<FinishedStream> finished;
    for (auto it = youtube_streams_.begin(); it != youtube_streams_.end();) {
        const std::shared_ptr<YouTubeStreamState> state = it->second;
        FinishedStream done;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            done.id = state->id;
            done.ok = state->ok;
            done.info = std::move(state->info);
        }
        it = youtube_streams_.erase(it);
        finished.push_back(std::move(done));
    }
    for (const FinishedStream& done : finished) {
        const Track* current = queue_.current();
        const bool waiting = session_.active && session_.is_youtube &&
                             session_.video_id == done.id && current &&
                             current->path == session_.expect_path;
        if (!done.ok || done.info.url.empty()) {
            // Stream unavailable: fall back to the cache download (started
            // only now, so no concurrent extractions compete).
            if (waiting)
                start_youtube_download(done.id);
            continue;
        }
        if (!waiting)
            continue;
        session_.is_youtube = false;
        session_.is_stream = true;
        session_.expect_path = done.info.url;
        // Mid-stream-error resume: seek the fresh stream to the position
        // where the old one died (restore-seek runs on open completion).
        // session_.restart_count intentionally survives so resumes stay
        // bounded; fresh plays (resume sec 0) reset it below.
        session_.restore_path = session_.resume_sec > 0.0 ? done.info.url : std::wstring();
        session_.restore_sec = session_.resume_sec;
        const bool resumed = session_.resume_sec > 0.0;
        session_.resume_sec = 0.0;
        session_.stream_url = done.info.url;
        session_.stream_ua = done.info.user_agent;
        session_.stream_duration = done.info.duration_sec;
        session_.stream_source_address = done.info.source_address;
        session_.stream_proxy_url = done.info.proxy_url;
        session_.video_id = done.id;
        session_.download_retries = 0;
        if (!resumed)
            session_.restart_count = 0;
        status_error_.clear();
        status_note_.clear();
        apply_audio_settings();
        player_.play_file_async(
            done.info.url,
            DecoderOpenInfo{ done.info.user_agent, done.info.duration_sec,
                             done.info.source_address, done.info.proxy_url });
        update_current_row();
        main_window_.on_playback_changed();
    }
}

void App::drain_youtube_downloads()
{
    struct FinishedDownload {
        std::wstring id;
        bool ok = false;
        bool has_gain = false;
        double gain_db = 0.0;
        std::wstring file;
        std::wstring error;
    };
    std::vector<FinishedDownload> finished;
    for (auto it = youtube_downloads_.begin(); it != youtube_downloads_.end();) {
        const std::shared_ptr<YouTubeDownloadState> state = it->second;
        FinishedDownload done;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            done.id = state->id;
            done.ok = state->ok;
            done.has_gain = state->has_gain;
            done.gain_db = state->gain_db;
            done.file = std::move(state->file_path);
            done.error = std::move(state->error);
        }
        it = youtube_downloads_.erase(it);
        finished.push_back(std::move(done));
    }
    for (const FinishedDownload& done : finished) {
        // Cache the pre-analysed gain even when playback already started from
        // the stream (the download then only serves as a fallback/next play).
        if (done.ok && done.has_gain)
            rg_analysis_cache_[youtube_track_path(done.id)] = done.gain_db;
        // A failed background download while streaming gets a few retries
        // (transient throttle or the search-priority kill must not lose the
        // cache fallback; yt-dlp resumes from the .part file).
        if (!done.ok && !session_.is_youtube && done.id == session_.video_id &&
            session_.download_retries < 4) {
            ++session_.download_retries;
            start_youtube_download(done.id);
            continue;
        }
        const Track* current = queue_.current();
        const bool waiting = session_.active && session_.is_youtube &&
                             session_.video_id == done.id && current &&
                             current->path == session_.expect_path;
        if (!waiting) {
            if (session_.active && session_.is_youtube && session_.video_id == done.id) {
                session_.active = false;
                session_.is_youtube = false;
                session_.video_id.clear();
                session_.expect_path.clear();
                status_note_.clear();
                update_current_row();
                main_window_.on_playback_changed();
            }
            continue;
        }
        if (done.ok && !done.file.empty()) {
            if (done.has_gain)
                rg_analysis_cache_[youtube_track_path(done.id)] = done.gain_db;
            session_.is_youtube = false;
            session_.video_id.clear();
            session_.expect_path = done.file;
            // Keep a mid-stream resume position when falling back to cache.
            session_.restore_path = session_.resume_sec > 0.0 ? done.file : std::wstring();
            session_.restore_sec = session_.resume_sec;
            session_.resume_sec = 0.0;
            status_error_.clear();
            status_note_.clear();
            apply_audio_settings();
            player_.play_file_async(done.file);
        } else {
            session_.active = false;
            session_.is_youtube = false;
            session_.video_id.clear();
            session_.expect_path.clear();
            status_note_.clear();
            player_.stop();
            player_.set_next_file(std::wstring());
            last_player_error_ = done.error;
            last_player_error_seq_ = player_.info_fast().error_seq;
            if (youtube_dead_error(done.error))
                dead_youtube_ids_.insert(done.id);
            skip_after_error(done.error.empty() ? L"Unable to play this YouTube track."
                                                : done.error);
            continue;
        }
        update_current_row();
        main_window_.on_playback_changed();
    }
}

void App::drain_youtube_imports()
{
    for (auto it = youtube_imports_.begin(); it != youtube_imports_.end();) {
        const std::shared_ptr<YouTubePendingImport> state = *it;
        bool ok = false;
        bool save = true;
        bool open_after = true;
        bool autoplay = false;
        std::wstring autoplay_for;
        std::wstring autoplay_seed_title;
        std::wstring import_url;
        int replace_index = -1;
        YouTubePlaylist playlist;
        std::wstring error;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            ok = state->ok;
            save = state->save;
            open_after = state->open_after;
            autoplay = state->autoplay;
            autoplay_for = state->autoplay_for;
            autoplay_seed_title = state->autoplay_seed_title;
            import_url = state->url;
            replace_index = state->replace_index;
            playlist = std::move(state->playlist);
            error = std::move(state->error);
        }
        it = youtube_imports_.erase(it);
        if (autoplay) {
            const bool waiting = autoplay_waiting_;
            const uint64_t generation = autoplay_generation_;
            autoplay_waiting_ = false;
            if (autoplay_pending_for_ == autoplay_for) {
                autoplay_pending_for_.clear();
                autoplay_pending_title_.clear();
            }
            status_note_.clear();
            main_window_.invalidate_transport();
            const bool generation_ok = !waiting || generation == user_play_generation_;
            // Stale continuations (user moved on, autoplay off, radio) are
            // dropped instead of hijacking the current queue.
            const bool context_ok =
                generation_ok && settings_.autoplay_youtube && !radio_active_;
            auto stop_clean = [this]() {
                cancel_pending_playback();
                player_.stop();
                player_.set_next_file(std::wstring());
                was_active_ = false;
                update_current_row();
                main_window_.on_playback_changed();
                save_session_now();
            };
            if (!ok || playlist.entries.empty()) {
                autoplay_failed_for_ = autoplay_for;
                if (waiting && generation_ok)
                    stop_clean();
                continue;
            }
            if (!context_ok) {
                if (waiting && !generation_ok)
                    autoplay_failed_for_ = autoplay_for;
                continue;
            }
            std::unordered_set<std::wstring> excluded;
            excluded.insert(autoplay_for);
            for (const Track& queued : queue_.materialize()) {
                if (is_youtube_track_path(queued.path))
                    excluded.insert(youtube_video_id_from_path(queued.path));
            }
            for (const Track& pending : recommended_) {
                if (is_youtube_track_path(pending.path))
                    excluded.insert(youtube_video_id_from_path(pending.path));
            }
            for (const std::wstring& played : autoplay_played_)
                excluded.insert(played);
            for (const std::wstring& dropped : autoplay_discarded_)
                excluded.insert(dropped);
            const std::vector<YouTubeEntry> additions =
                autoplay_continuation_entries(playlist.entries, excluded);
            if (additions.empty())
                autoplay_failed_for_ = autoplay_for;
            const size_t room = recommended_.size() < 20 ? 20 - recommended_.size() : 0;
            size_t added = 0;
            for (const YouTubeEntry& entry : additions) {
                if (added >= room)
                    break;
                recommended_.push_back(youtube_entry_to_track(entry, playlist.title));
                ++added;
            }
            if (added > 0) {
                autoplay_seed_title_ = autoplay_seed_title;
                ++recommended_revision_;
                main_window_.on_queue_changed();
            }
            if (waiting && player_.info_fast().state != PlayerState::Playing) {
                if (!recommended_.empty())
                    promote_autoplay_row(0, true);
                else
                    stop_clean();
            }
            continue;
        }
        bool pending_play_for_import = false;
        bool pending_queue_for_import = false;
        const bool preview_import = !save && !autoplay;
        if (preview_import) {
            const bool any_pending = youtube_pending_play_ || youtube_pending_queue_;
            const bool url_play = youtube_pending_play_ &&
                                  import_url == youtube_pending_play_url_;
            const bool url_queue = youtube_pending_queue_ &&
                                   import_url == youtube_pending_queue_url_;
            const bool generation_ok = user_play_generation_ == youtube_pending_generation_;
            if ((url_play || url_queue) && !generation_ok) {
                if (url_play) {
                    youtube_pending_play_ = false;
                    youtube_pending_play_url_.clear();
                }
                if (url_queue) {
                    youtube_pending_queue_ = false;
                    youtube_pending_queue_url_.clear();
                }
            }
            pending_play_for_import = url_play && generation_ok;
            pending_queue_for_import = url_queue && generation_ok;
            if (any_pending && !pending_play_for_import && !pending_queue_for_import) {
                // Superseded by a newer pending row/import or explicit playback:
                // drop the stale preview without opening or touching the queue.
                status_note_.clear();
                continue;
            }
        }
        if (!ok || playlist.entries.empty()) {
            if (preview_import) {
                if (pending_play_for_import) {
                    youtube_pending_play_ = false;
                    youtube_pending_play_url_.clear();
                }
                if (pending_queue_for_import) {
                    youtube_pending_queue_ = false;
                    youtube_pending_queue_url_.clear();
                }
            } else {
                youtube_pending_play_ = false;
                youtube_pending_queue_ = false;
                youtube_pending_play_url_.clear();
                youtube_pending_queue_url_.clear();
            }
            status_note_.clear();
            status_error_ =
                !error.empty() ? error : L"YouTube: no playable tracks found.";
            if (replace_index >= 0) {
                youtube_playlist_error_index_ = replace_index;
                youtube_playlist_error_ = status_error_;
                if (view_mode_ == ViewMode::YouTubePlaylist &&
                    youtube_playlist_index_ == replace_index)
                    main_window_.invalidate_all();
            }
            main_window_.on_playback_changed();
            continue;
        }
        if (!save) {
            status_note_.clear();
            status_error_.clear();
            if (pending_queue_for_import) {
                // Add to Queue from search results: queue the imported
                // tracks without opening (or saving) the preview.
                youtube_pending_queue_ = false;
                youtube_pending_queue_url_.clear();
                std::vector<Track> tracks;
                tracks.reserve(playlist.entries.size());
                for (const YouTubeEntry& entry : playlist.entries)
                    tracks.push_back(youtube_entry_to_track(entry, playlist.title));
                add_to_queue_tracks(tracks);
                continue;
            }
            if (pending_play_for_import) {
                youtube_pending_play_ = false;
                youtube_pending_play_url_.clear();
            }
            youtube_preview_playlist_ = std::move(playlist);
            youtube_preview_ = true;
            open_youtube_preview_view();
            main_window_.on_playback_changed();
            if (pending_play_for_import) {
                if (!visible_.empty())
                    play_visible_rows({ 0 }, 0);
            }
            continue;
        }
        if (replace_index >= 0) {
            int target = -1;
            if (replace_index < static_cast<int>(youtube_playlists_.size()) &&
                youtube_playlists_[static_cast<size_t>(replace_index)].id == playlist.id) {
                target = replace_index;
            } else {
                for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                    if (youtube_playlists_[i].id == playlist.id) {
                        target = static_cast<int>(i);
                        break;
                    }
                }
            }
            if (target < 0) {
                // The playlist was removed while its refresh was in flight.
                continue;
            }
            replace_index = target;
            youtube_playlists_[static_cast<size_t>(replace_index)] = std::move(playlist);
            if (youtube_playlist_error_index_ == replace_index) {
                youtube_playlist_error_index_ = -1;
                youtube_playlist_error_.clear();
            }
        } else {
            replace_index = -1;
            bool exists = false;
            for (const YouTubePlaylist& existing : youtube_playlists_) {
                if (existing.id == playlist.id) {
                    exists = true;
                    break;
                }
            }
            if (exists) {
                status_note_.clear();
                continue;
            }
            youtube_playlists_.push_back(std::move(playlist));
        }
        save_youtube_playlists(youtube_playlists_);
        const int open_index = replace_index >= 0 ? replace_index
                                                  : static_cast<int>(youtube_playlists_.size()) - 1;
        status_note_.clear();
        status_error_.clear();
        main_window_.on_saved_playlists_changed();
        if (view_mode_ == ViewMode::YouTubePlaylist && youtube_playlist_index_ == open_index) {
            ensure_youtube_library(open_index);
            recompute_view();
            main_window_.on_view_changed(false, true);
        } else if (replace_index < 0 && open_index >= 0 && open_after) {
            open_youtube_playlist(open_index);
        }
        main_window_.on_playback_changed();
    }
}

void App::drain_one_youtube_search(std::shared_ptr<YouTubePendingSearch>& slot)
{
    if (!slot)
        return;
    const std::shared_ptr<YouTubePendingSearch> state = slot;
    bool ok = false;
    YouTubeSearchKind kind = YouTubeSearchKind::Songs;
    std::wstring query;
    std::vector<Track> results;
    std::wstring error;
    std::wstring continuation;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        kind = state->kind;
        query = state->query;
        continuation = state->continuation;
        results = std::move(state->results);
        error = std::move(state->error);
    }
    slot.reset();
    youtube_continuation_[static_cast<int>(kind)] = continuation;
    lm_log(L"search", L"done kind=" +
                          std::wstring(kind == YouTubeSearchKind::Songs ? L"Songs" : L"Playlists") +
                          L" q=" + query + (ok ? L" ok n=" : L" FAIL err=") +
                          (ok ? std::to_wstring(results.size()) : error));
    const bool active_kind = kind == youtube_search_kind_ && query == youtube_query_ &&
                             view_mode_ == ViewMode::YouTubeSearch;
    if (!active_kind) {
        // The user moved to another row/search while this was in flight:
        // discard the stale response completely (no cache, history or play).
        if (!current_youtube_search_pending())
            status_note_.clear();
        return;
    }
    std::vector<Track>& cache =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                         : youtube_playlist_search_cache_;
    std::wstring& cache_query =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_query_
                                         : youtube_playlist_search_cache_query_;
    status_note_.clear();
    if (!ok || results.empty()) {
        cache.clear();
        cache_query.clear();
        youtube_search_tracks_.clear();
        youtube_search_title_.clear();
        if (!ok) {
            const std::wstring message =
                error.empty() ? (kind == YouTubeSearchKind::Songs
                                     ? L"YouTube: unable to search songs."
                                     : L"YouTube: unable to search playlists.")
                              : error;
            youtube_search_error_ = message;
            status_error_ = message;
        } else {
            youtube_search_error_.clear();
            status_error_.clear();
        }
        recompute_view();
        main_window_.on_view_changed(false, false);
        main_window_.on_playback_changed();
        return;
    }
    // Completed searches enter their kind's history (songs/playlists are
    // independent lists); the sidebar last-searches section and tab-switch
    // restore read from here.
    push_last_search(kind == YouTubeSearchKind::Songs
                         ? settings_.youtube_last_song_searches
                         : settings_.youtube_last_playlist_searches,
                     query, static_cast<long long>(std::time(nullptr)));
    save_settings_now();
    store_search_cache(kind == YouTubeSearchKind::Songs ? youtube_song_result_cache_
                                                        : youtube_playlist_result_cache_,
                       query, results);
    cache = results;
    cache_query = query;
    status_error_.clear();
    youtube_search_error_.clear();
    youtube_search_tracks_ = std::move(results);
    youtube_search_title_ = query;
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_playback_changed();
}

void App::launch_youtube_page(YouTubeSearchKind kind)
{
    if (youtube_page_state_)
        return;
    const int ki = static_cast<int>(kind);
    if (!youtube_has_more_[ki])
        return;
    const std::vector<Track>& cache = kind == YouTubeSearchKind::Songs
                                          ? youtube_song_search_cache_
                                          : youtube_playlist_search_cache_;
    const std::wstring& cache_query = kind == YouTubeSearchKind::Songs
                                          ? youtube_song_search_cache_query_
                                          : youtube_playlist_search_cache_query_;
    if (cache_query != youtube_query_ || cache.empty())
        return;
    const int end_index = static_cast<int>(cache.size()) + 25;
    if (end_index > 1000) {
        youtube_has_more_[ki] = false;
        return;
    }
    auto state = std::make_shared<YouTubePendingSearch>();
    state->kind = kind;
    state->query = youtube_query_;
    state->end_index = end_index;
    youtube_page_state_ = state;
    const std::wstring query = youtube_query_;
    lm_log(L"search", L"page start kind=" +
                          std::wstring(kind == YouTubeSearchKind::Songs ? L"Songs" : L"Playlists") +
                          L" end=" + std::to_wstring(end_index));
    std::wstring token = youtube_continuation_[ki];
    std::thread([state, query, kind, end_index, token]() mutable {
        std::vector<Track> tracks;
        std::wstring error;
        bool ok = false;
        if (kind == YouTubeSearchKind::Songs) {
            std::vector<YouTubeEntry> hits;
            ok = search_youtube_songs(query, hits, error, end_index, &token);
            append_youtube_entry_tracks(tracks, hits);
        } else {
            std::vector<YouTubeSearchResult> hits;
            ok = search_youtube_playlists(query, hits, error, end_index, &token);
            append_youtube_playlist_hits(tracks, hits);
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->results = std::move(tracks);
        state->error = std::move(error);
        state->continuation = std::move(token);
        state->ok = ok;
        state->done = true;
    }).detach();
}

void App::drain_youtube_page()
{
    if (!youtube_page_state_)
        return;
    const std::shared_ptr<YouTubePendingSearch> state = youtube_page_state_;
    bool ok = false;
    YouTubeSearchKind kind = YouTubeSearchKind::Songs;
    std::wstring query;
    std::wstring error;
    std::wstring continuation;
    std::vector<Track> results;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        kind = state->kind;
        query = state->query;
        error = std::move(state->error);
        continuation = state->continuation;
        results = std::move(state->results);
    }
    youtube_page_state_.reset();
    youtube_continuation_[static_cast<int>(kind)] = continuation;
    const int ki = static_cast<int>(kind);
    lm_log(L"search", L"page done kind=" +
                          std::wstring(kind == YouTubeSearchKind::Songs ? L"Songs" : L"Playlists") +
                          (ok ? L" ok n=" : L" FAIL err=") +
                          (ok ? std::to_wstring(results.size()) : error));
    if (!ok) {
        youtube_has_more_[ki] = false;
        return;
    }
    std::vector<Track>& cache = kind == YouTubeSearchKind::Songs
                                    ? youtube_song_search_cache_
                                    : youtube_playlist_search_cache_;
    std::wstring& cache_query = kind == YouTubeSearchKind::Songs
                                    ? youtube_song_search_cache_query_
                                    : youtube_playlist_search_cache_query_;
    if (cache_query != query)
        return; // superseded by a newer search
    std::unordered_set<std::wstring> have;
    have.reserve(cache.size() * 2 + 16);
    for (const Track& t : cache)
        have.insert(t.path);
    size_t appended = 0;
    for (Track& t : results) {
        if (have.insert(t.path).second) {
            cache.push_back(std::move(t));
            ++appended;
        }
    }
    // Direct pages continue while a token remains; prefix refetches
    // continue as long as a page appended new playable entries.
    youtube_has_more_[ki] = !continuation.empty() || appended > 0;
    const bool active = kind == youtube_search_kind_ && query == youtube_query_ &&
                        view_mode_ == ViewMode::YouTubeSearch;
    if (active && appended > 0) {
        youtube_search_tracks_ = cache;
        recompute_view();
        main_window_.on_view_changed(false, false); // keep scroll position
    }
}

void App::drain_youtube_search()
{
    drain_one_youtube_search(youtube_search_state_);
    drain_one_youtube_search(youtube_playlist_search_state_);
    drain_youtube_page();
    settle_pending_search_action();
}

void App::maybe_extend_search(int last_visible_row)
{
    if (last_visible_row < 0)
        return;
    if (view_mode_ == ViewMode::YouTubeSearch) {
        // Effective shown rows can be below the cap when flat results
        // contained filtered-out playlists; drive paging off that so the
        // view auto-fills to a full batch of playable songs.
        const size_t effective =
            std::min(youtube_search_shown_, youtube_search_tracks_.size());
        if (effective >= 6 &&
            last_visible_row < static_cast<int>(effective) - 6)
            return;
        if (youtube_search_shown_ < youtube_search_tracks_.size()) {
            youtube_search_shown_ =
                std::min(youtube_search_tracks_.size(), youtube_search_shown_ + 25);
            recompute_view();
            main_window_.on_view_changed(false, false); // keep scroll position
        }
        if (youtube_search_shown_ >= youtube_search_tracks_.size())
            launch_youtube_page(youtube_search_kind_);
        return;
    }
    if (view_mode_ == ViewMode::RadioSearch) {
        const size_t effective =
            std::min(radio_search_shown_, radio_search_tracks_.size());
        if (effective >= 6 &&
            last_visible_row < static_cast<int>(effective) - 6)
            return;
        if (radio_search_shown_ < radio_search_tracks_.size()) {
            radio_search_shown_ =
                std::min(radio_search_tracks_.size(), radio_search_shown_ + 25);
            recompute_view();
            main_window_.on_view_changed(false, false); // keep scroll position
        }
        if (radio_search_shown_ >= radio_search_tracks_.size())
            launch_radio_page();
    }
}
