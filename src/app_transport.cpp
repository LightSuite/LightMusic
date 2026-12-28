#include "app.h"
#include "app_internal.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "session_store.h"

#include <algorithm>

#include "format.h"
#include "youtube_ytdlp.h"

using lm_app::radio_category_for_flat_index;
using lm_app::track_indices_under_folder;
using lm_app::volume_gain_from_percent;

namespace {

QueueSessionOrigin to_session_origin(const TabViewMemory& memory,
                                     const std::wstring& title)
{
    QueueSessionOrigin origin;
    origin.kind = static_cast<int>(memory.kind);
    origin.root_id = memory.root_id;
    origin.index = memory.playlist_index;
    origin.smart_kind = memory.smart_kind;
    origin.search_kind = memory.search_kind;
    origin.coll_kind = memory.collection_kind;
    origin.coll_param = memory.collection_param;
    origin.query = memory.query;
    origin.title = title;
    switch (memory.kind) {
    case TabViewKind::Folder:
        origin.name = memory.folder_prefix;
        break;
    case TabViewKind::SmartGroup:
        origin.name = memory.smart_name;
        origin.artist = memory.smart_artist;
        break;
    case TabViewKind::RadioGroup:
        origin.name = memory.radio_group_id;
        break;
    default:
        break;
    }
    return origin;
}

TabViewMemory from_session_origin(const QueueSessionOrigin& origin)
{
    TabViewMemory memory;
    memory.kind = static_cast<TabViewKind>(origin.kind);
    memory.root_id = origin.root_id;
    memory.playlist_index = origin.index;
    memory.smart_kind = origin.smart_kind;
    memory.search_kind = origin.search_kind;
    memory.query = origin.query;
    memory.title = origin.title;
    memory.collection_kind = origin.coll_kind;
    memory.collection_param = origin.coll_param;
    switch (memory.kind) {
    case TabViewKind::Folder:
        memory.folder_prefix = origin.name;
        break;
    case TabViewKind::SmartGroup:
        memory.smart_name = origin.name;
        memory.smart_artist = origin.artist;
        break;
    case TabViewKind::RadioGroup:
        memory.radio_group_id = origin.name;
        break;
    case TabViewKind::YTPreview:
        // Preview playlists are not persisted; restore as the search
        // that produced the preview instead.
        memory.kind = origin.search_kind == static_cast<int>(YouTubeSearchKind::Playlists)
                          ? TabViewKind::YTPlaylistsSearch
                          : TabViewKind::YTSongsSearch;
        break;
    default:
        break;
    }
    return memory;
}

} // namespace

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

App::NextDecision App::decide_next_playback(bool natural_end) const
{
    NextDecision decision;
    const Track* current = queue_.current();
    NextInput input;
    input.radio_active = radio_active_;
    input.has_current = current != nullptr;
    input.autoplay_enabled = settings_.autoplay_youtube;
    input.has_recommendations = !recommended_.empty();
    input.count = static_cast<int>(queue_.size());
    input.current_index = queue_.current_index();
    input.repeat = queue_.repeat();
    const std::vector<int>& order = queue_.order();
    input.order = &order;
    if (current) {
        input.current_is_youtube = is_youtube_track_path(current->path);
        if (input.current_is_youtube) {
            const std::wstring id = youtube_video_id_from_path(current->path);
            input.current_youtube_id_empty = id.empty();
            input.autoplay_fetch_failed_for_current = (id == autoplay_failed_for_);
        }
    }
    const ::NextDecision outcome = resolve_next(input, natural_end);
    switch (outcome.kind) {
    case NextKind::None:
        break;
    case NextKind::QueueTrack:
        decision.kind = NextDecision::QueueTrack;
        decision.replay_current = outcome.replay_current;
        if (outcome.replay_current) {
            decision.track = current;
        } else if (outcome.queue_row >= 0 && outcome.queue_row < input.count) {
            decision.track = queue_.track_at(static_cast<size_t>(outcome.queue_row));
            if (!decision.track)
                decision.kind = NextDecision::None;
        }
        break;
    case NextKind::Recommendation:
        decision.kind = NextDecision::Recommendation;
        decision.track = &recommended_.front();
        break;
    case NextKind::LoadingRecommendations:
        decision.kind = NextDecision::LoadingRecommendations;
        break;
    }
    return decision;
}

const Track* App::next_queue_track() const
{
    const int current = queue_.current_index();
    const auto& order = queue_.order();
    if (current < 0 || order.empty() || queue_.empty())
        return nullptr;
    const int next = resolve_queue_next_row(order, current, queue_.repeat(), false);
    if (next < 0 || static_cast<size_t>(next) >= queue_.size())
        return nullptr;
    return queue_.track_at(static_cast<size_t>(next));
}

void App::preload_next()
{
    const Track* next = next_queue_track();
    if (!next) {
        player_.set_next_file(std::wstring());
        return;
    }
    if (is_youtube_track_path(next->path)) {
        player_.set_next_file(std::wstring());
        const std::wstring id = youtube_video_id_from_path(next->path);
        // One download job at a time: starting another cancels the current one.
        if (!id.empty() && find_cached_youtube_file(id).empty() && youtube_downloads_.empty())
            start_youtube_download(id);
        return;
    }
    player_.set_next_file(next->path);
}

std::wstring App::resolved_play_path(const Track& track) const
{
    if (!is_youtube_track_path(track.path))
        return cue_real_path(track.path);
    const std::wstring cached = find_cached_youtube_file(youtube_video_id_from_path(track.path));
    return cached.empty() ? track.path : cached;
}

bool App::play_current(bool from_error_skip)
{
    if (!from_error_skip)
        error_skip_streak_ = 0;
    const Track* track = queue_.current();
    if (!track) {
        cancel_pending_playback();
        player_.stop();
        status_error_.clear();
        status_note_.clear();
        update_current_row();
        return false;
    }
    status_error_.clear();
    last_player_error_.clear();
    if (is_youtube_track_path(track->path))
        record_autoplay_played(youtube_video_id_from_path(track->path));
    if (is_youtube_track_path(track->path)) {
        const std::wstring id = youtube_video_id_from_path(track->path);
        if (dead_youtube_ids_.count(id) && find_cached_youtube_file(id).empty()) {
            lm_log(L"app", L"skip known-dead youtube id " + id);
            skip_after_error(L"YouTube: this video is unavailable.");
            return true;
        }
        if (find_cached_youtube_file(id).empty()) {
            if (track->duration_sec > 0.0 && track->duration_sec <= 900.0) {
                // Short tracks download-to-cache first: streaming them
                // through the egress proxy dies mid-song when decoder
                // backpressure idles the upstream connection, while a
                // <=15 min file lands in seconds and plays from disk.
                // Long tracks keep progressive streaming below.
                lm_log(L"app", L"short track download-first id=" + id);
                status_note_ = find_ytdlp_path().empty() ? L"Setting up YouTube support..."
                                                         : L"Loading YouTube audio...";
                session_ = PlaySession{};
                session_.active = true;
                session_.is_youtube = true;
                session_.video_id = id;
                session_.expect_path = track->path;
                player_.stop();
                player_.set_next_file(std::wstring());
                youtube_cancel_resolve();
                start_youtube_download(id);
                update_current_row();
                main_window_.on_playback_changed();
                return true;
            }
            status_note_ = find_ytdlp_path().empty() ? L"Setting up YouTube support..."
                                                     : L"Loading YouTube audio...";
            session_ = PlaySession{}; // fresh request: no stale flags/counters
            session_.active = true;
            session_.is_radio = false;
            session_.is_youtube = true;
            session_.video_id = id;
            session_.expect_path = track->path;
            session_.restore_path.clear();
            session_.restore_sec = 0.0;
            player_.stop();
            player_.set_next_file(std::wstring());
            // Progressive playback first: resolve the direct stream URL and
            // start buffering/playing right away (essential for hours-long
            // tracks). The cache download starts only once the stream is
            // playing, and a new track cancels the previous download.
            youtube_cancel_download();
            youtube_cancel_resolve();
            session_.resolve_retries = 0;
            start_youtube_stream(id);
            update_current_row();
            main_window_.on_playback_changed();
            return true;
        }
    }
    status_note_.clear();
    const std::wstring play_path = resolved_play_path(*track);
    session_ = PlaySession{};
    session_.active = true;
    session_.is_radio = false;
    session_.is_youtube = false;
    session_.is_stream = false;
    session_.video_id.clear();
    session_.expect_path = play_path;
    session_.restore_path = restore_position_path_;
    session_.restore_sec = restore_position_sec_;
    apply_audio_settings();
    player_.play_file_async(play_path);
    // Cue segment: seek to the segment start once the open lands (the
    // session-restore path below applies it). A pending session restore
    // for this same track wins (mid-segment resume).
    if (track->cue_start_sec >= 0.0 && restore_position_path_ != track->path) {
        session_.restore_path = play_path;
        session_.restore_sec = track->cue_start_sec;
    }
    update_current_row();
    main_window_.on_playback_changed();
    return true;
}

void App::skip_after_error(const std::wstring& error)
{
    const std::wstring message =
        error.empty() ? L"Unable to play this track." : error;
    const size_t count = queue_.size();
    if (should_skip_after_error(error_skip_streak_, count) && queue_.advance(false)) {
        ++error_skip_streak_;
        status_error_ = message;
        status_note_.clear();
        play_current(true);
        return;
    }
    error_skip_streak_ = 0;
    cancel_pending_playback();
    player_.stop();
    player_.set_next_file(std::wstring());
    status_note_.clear();
    status_error_ = message;
    was_active_ = false;
    update_current_row();
    main_window_.on_playback_changed();
    save_session_now();
}

void App::cancel_pending_playback()
{
    // One in-flight request at a time: cancelling drops the whole session
    // (flags, paths, counters, stream transport) so nothing stale can be
    // attributed to the next play.
    session_ = PlaySession{};
}

 // namespace

void App::apply_restored_origin(const QueueSession& session)
{
    if (!session.has_origin)
        return;
    queue_origin_view_ = from_session_origin(session.origin);
    queue_origin_selection_ = derive_origin_selection(queue_origin_view_);
    has_queue_origin_ = true;
    if (!session.origin.title.empty())
        queue_title_ = session.origin.title;
}

void App::save_session_now()
{
    if (!initialized_ || !main_window_.hwnd())
        return;
    // Do not overwrite the persisted session while the async restore is still
    // pending and the queue has not been populated yet.
    if (queue_.empty() && session_restore_state_)
        return;
    const int current = queue_.current_index();
    double position = 0.0;
    if (const Track* current_track = queue_.current()) {
        const PlayerInfo info = player_.info();
        const std::wstring play_path = resolved_play_path(*current_track);
        if (info.state != PlayerState::Stopped && !info.path.empty() &&
            (info.path == current_track->path || info.path == play_path)) {
            position = info.position_sec;
        }
    }
    // Compact session stores only paths; library metadata is already cached.
    std::vector<std::wstring> paths;
    paths.reserve(queue_.size());
    for (size_t i = 0; i < queue_.size(); ++i) {
        if (const Track* track = queue_.track_at(i))
            paths.push_back(track->path);
    }
    QueueSessionOrigin origin;
    const QueueSessionOrigin* origin_ptr = nullptr;
    if (has_queue_origin_ && !queue_.empty()) {
        origin = to_session_origin(queue_origin_view_, queue_origin_view_.title);
        if (origin.kind != 0)
            origin_ptr = &origin;
    }
    save_queue_session(paths, current, position, origin_ptr);
}

void App::after_queue_changed()
{
    update_current_row();
    main_window_.on_queue_changed();
    save_session_now();
}

void App::play_visible_row(int row)
{
    if (view_mode_ == ViewMode::Recommended) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        if (index >= recommended_view_tracks_.size())
            return;
        const std::wstring& path = recommended_view_tracks_[index].path;
        if (const Track* current = queue_.current(); current && current->path == path) {
            if (queue_.current_index() >= 0)
                play_queue_row(queue_.current_index());
            return;
        }
        for (size_t i = 0; i < recommended_.size(); ++i) {
            if (recommended_[i].path == path) {
                play_autoplay_row(static_cast<int>(i));
                return;
            }
        }
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        if (index >= youtube_search_tracks_.size())
            return;
        if (youtube_search_kind_ == YouTubeSearchKind::Songs) {
            // A song search result plays on its own; it must not replace the
            // queue with every search hit.
            play_tracks(std::vector<Track>{ youtube_search_tracks_[index] }, 0);
            return;
        }
        const YouTubeUrlInfo info = parse_youtube_url(youtube_search_tracks_[index].path);
        if (!info.valid)
            return;
        for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
            if (youtube_playlists_[i].id == info.playlist_id) {
                open_youtube_playlist(static_cast<int>(i));
                return;
            }
        }
        // Open the playlist as a temporary preview: playing/searching does not
        // save it to the sidebar until the user clicks Save Playlist.
        launch_youtube_import(info.canonical_url, info.playlist_id, -1, false);
        return;
    }
    if (view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        const std::vector<Track>& tracks = active_tracks();
        if (index >= tracks.size())
            return;
        if (view_mode_ == ViewMode::RadioSearch || radio_view_user_) {
            play_radio_station(tracks[index]);
            return;
        }
        // Catalog/liked play loads the whole visible list as the queue
        // context (the filtered group when a group view is active), so
        // Next/Prev walk the stations the user is looking at.
        std::vector<Track> context;
        context.reserve(visible_.size());
        int current = -1;
        std::vector<char> seen(tracks.size(), 0);
        for (size_t vi = 0; vi < visible_.size(); ++vi) {
            const uint32_t idx = visible_[vi];
            if (idx >= tracks.size() || seen[idx])
                continue;
            seen[idx] = 1;
            if (static_cast<int>(vi) == row)
                current = static_cast<int>(context.size());
            Track item = tracks[idx];
            // Album = section name in the queue (group pages show one
            // header; the full catalog sections by category).
            if (!radio_view_group_id_.empty()) {
                item.album = radio_view_group_name_;
            } else if (radio_view_user_) {
                item.album = L"Liked Radios";
            } else {
                const RadioCategory* category = nullptr;
                if (radio_category_for_flat_index(static_cast<int>(idx), category) >= 0 &&
                    category)
                    item.album = category->name;
            }
            context.push_back(std::move(item));
        }
        if (current < 0) {
            play_radio_station(tracks[index]);
            return;
        }
        play_radio_context(context, current, true,
                           !radio_view_group_id_.empty() ? radio_view_group_name_
                           : radio_view_user_              ? std::wstring(L"Liked Radios")
                                                           : std::wstring(L"LightMusic Radios"));
        return;
    }
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        explorer_play_row(row);
        return;
    }
    if (row < 0 || static_cast<size_t>(row) >= visible_.size())
        return;
    const std::shared_ptr<const std::vector<Track>> snapshot = active_snapshot();
    if (!snapshot || snapshot->empty())
        return;
    play_snapshot_tracks(snapshot, visible_, row);
}

void App::play_visible_rows(const std::vector<int>& rows, int current_row)
{
    if (rows.empty())
        return;
    if (view_mode_ == ViewMode::Recommended) {
        play_visible_row(current_row);
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        if (youtube_search_kind_ != YouTubeSearchKind::Songs) {
            play_visible_row(current_row); // playlist result: open/preview it
            return;
        }
        if (current_row < 0 || static_cast<size_t>(current_row) >= visible_.size())
            return;
        std::vector<Track> picked;
        int current = -1;
        auto append = [&](int row) {
            if (row < 0 || static_cast<size_t>(row) >= visible_.size())
                return;
            const uint32_t index = visible_[static_cast<size_t>(row)];
            if (index >= youtube_search_tracks_.size())
                return;
            if (row == current_row)
                current = static_cast<int>(picked.size());
            picked.push_back(youtube_search_tracks_[index]);
        };
        if (rows.size() > 1) {
            for (int row : rows)
                append(row);
        }
        if (picked.empty() || current < 0) {
            picked.clear();
            current = -1;
            append(current_row);
        }
        if (picked.empty() || current < 0)
            return;
        play_tracks(std::move(picked), current);
        return;
    }
    if (view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch) {
        play_visible_row(current_row);
        return;
    }
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        if (current_row < 0 || static_cast<size_t>(current_row) >= explorer_entries_.size())
            return;
        if (explorer_entries_[static_cast<size_t>(current_row)].is_folder) {
            play_visible_row(current_row);
            return;
        }
        const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
        if (!snapshot)
            return;
        std::vector<uint32_t> indices;
        indices.reserve(rows.size());
        int current = -1;
        auto append = [&](int row) {
            if (row < 0 || static_cast<size_t>(row) >= explorer_entries_.size())
                return;
            const ExplorerEntry& entry = explorer_entries_[static_cast<size_t>(row)];
            if (entry.is_folder || entry.track_index >= snapshot->size())
                return;
            if (row == current_row)
                current = static_cast<int>(indices.size());
            indices.push_back(entry.track_index);
        };
        if (rows.size() > 1) {
            for (int row : rows)
                append(row);
        }
        if (indices.empty() || current < 0) {
            indices.clear();
            current = -1;
            append(current_row);
        }
        if (indices.empty() || current < 0)
            return;
        play_snapshot_tracks(snapshot, indices, current);
        return;
    }
    if (current_row < 0 || static_cast<size_t>(current_row) >= visible_.size())
        return;
    const std::shared_ptr<const std::vector<Track>> snapshot = active_snapshot();
    if (!snapshot || snapshot->empty())
        return;
    // Playing a track inside a saved/local or YouTube playlist loads that
    // playlist into the queue (starting at the chosen track); ctrl/shift
    // multi-selection still queues just the selected rows.
    if (rows.size() <= 1 &&
        (view_mode_ == ViewMode::SavedPlaylist || view_mode_ == ViewMode::YouTubePlaylist)) {
        play_snapshot_tracks(snapshot, visible_, current_row);
        return;
    }
    std::vector<uint32_t> indices;
    indices.reserve(rows.size());
    int current = -1;
    auto append = [&](int row) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        if (index >= snapshot->size())
            return;
        if (row == current_row)
            current = static_cast<int>(indices.size());
        indices.push_back(index);
    };
    if (rows.size() > 1) {
        for (int row : rows)
            append(row);
    }
    if (indices.empty() || current < 0) {
        indices.clear();
        current = -1;
        append(current_row);
    }
    if (indices.empty() || current < 0)
        return;
    play_snapshot_tracks(snapshot, indices, current);
}

void App::play_tracks(std::vector<Track> items, int current,
                      const TabViewMemory* origin_override)
{
    if (items.empty())
        return;
    cancel_pending_sidebar_play(); // explicit playback cancels deferred rows
    ++user_play_generation_;
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue(); // playing themes replaces the radio context
    clear_autoplay_recommendations(); // a fresh user queue drops the old mix
    capture_queue_origin(origin_override);
    queue_title_.clear();
    clear_playlist_order_backup();
    current = std::clamp(current, 0, static_cast<int>(items.size()) - 1);
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_items(std::move(items), current);
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    main_window_.reveal_playlist_track(current);
}

void App::play_snapshot_tracks(std::shared_ptr<const std::vector<Track>> snapshot,
                               const std::vector<uint32_t>& indices, int current,
                               const TabViewMemory* origin_override)
{
    if (!snapshot || snapshot->empty() || indices.empty())
        return;
    bool has_valid = false;
    for (uint32_t index : indices) {
        if (index < snapshot->size()) {
            has_valid = true;
            break;
        }
    }
    if (!has_valid)
        return;
    cancel_pending_sidebar_play(); // explicit playback cancels deferred rows
    ++user_play_generation_;
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue(); // playing themes replaces the radio context
    clear_autoplay_recommendations(); // a fresh user queue drops the old mix
    capture_queue_origin(origin_override);
    // The queue header names its context (playlist/group/view title).
    queue_title_.clear();
    switch (view_mode_) {
    case ViewMode::SavedPlaylist:
        if (saved_playlist_index_ >= 0 &&
            saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
            queue_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        break;
    case ViewMode::YouTubePlaylist:
        if (youtube_preview_) {
            queue_title_ = youtube_preview_playlist_.title;
        } else if (youtube_playlist_index_ >= 0 &&
                   youtube_playlist_index_ <
                       static_cast<int>(youtube_playlists_.size())) {
            queue_title_ =
                youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].title;
        }
        break;
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre:
    case ViewMode::Folder:
    case ViewMode::AllTracks:
        queue_title_ = view_title_;
        break;
    default:
        break;
    }
    clear_playlist_order_backup();
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_snapshot_items(std::move(snapshot), indices, current);
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    main_window_.reveal_playlist_track(current);
}

void App::play_queue_row(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= queue_.size())
        return;
    cancel_pending_sidebar_play(); // explicit queue playback cancels deferred rows
    ++user_play_generation_;
    if (radio_group_queue_ && radio_active_) {
        // Station-list context: jumping to a queue row plays that station
        // and keeps the group queue/radio state intact.
        queue_.set_current(row);
        play_radio_queue_current();
        main_window_.on_queue_changed();
        save_session_now();
        return;
    }
    if (!radio_active_ && row == queue_.current_index()) {
        const PlayerFastInfo info = player_.info_fast();
        if (info.state != PlayerState::Stopped) {
            if (info.state == PlayerState::Paused) {
                player_.resume();
                main_window_.on_playback_changed();
            }
            return;
        }
    }
    // Jump within the existing playlist: keep every queue item, rebuild the
    // playback order around the chosen row and play it.
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue();
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_current(row);
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    save_session_now();
}

void App::play_next_tracks(const std::vector<Track>& tracks)
{
    if (tracks.empty())
        return;
    ++user_play_generation_;
    clear_playlist_order_backup();
    if (radio_active_) {
        // Play Next during radio: the block goes to the head of the
        // pending theme queue, order preserved, radio untouched.
        if (pending_theme_queue_.empty())
            pending_origin_view_ = capture_current_view();
        pending_theme_queue_.insert(pending_theme_queue_.begin(), tracks.begin(),
                                    tracks.end());
        main_window_.invalidate_transport();
        return;
    }
    if (queue_.empty()) {
        radio_active_ = false;
        capture_queue_origin();
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_items(tracks, 0);
        update_current_row();
        play_current();
        main_window_.on_queue_changed();
        return;
    }
    // insert_next places each track right after the current one, so insert in
    // reverse to keep the caller's selection order.
    if (queue_.has_current()) {
        for (auto it = tracks.rbegin(); it != tracks.rend(); ++it)
            queue_.insert_next(*it);
    } else {
        for (const Track& track : tracks)
            queue_.append(track);
    }
    after_queue_changed();
    main_window_.invalidate_transport();
}

void App::add_to_queue_tracks(const std::vector<Track>& tracks)
{
    if (tracks.empty())
        return;
    clear_playlist_order_backup();
    if (radio_active_) {
        // Enqueue during radio: themes wait in the pending queue and
        // the radio keeps sounding (never mixed into the station list).
        if (pending_theme_queue_.empty())
            pending_origin_view_ = capture_current_view();
        pending_theme_queue_.insert(pending_theme_queue_.end(), tracks.begin(),
                                    tracks.end());
        main_window_.invalidate_transport();
        return;
    }
    const int first_added = static_cast<int>(queue_.size());
    for (const Track& track : tracks)
        queue_.append(track);
    after_queue_changed();
    main_window_.reveal_playlist_track(first_added);
    main_window_.invalidate_transport();
}

std::vector<Track> App::tracks_under_folder(const std::wstring& folder) const
{
    std::vector<Track> out;
    const std::vector<Track>& tracks = library_.tracks();
    const std::vector<uint32_t> indices = track_indices_under_folder(tracks, folder);
    out.reserve(indices.size());
    for (uint32_t index : indices) {
        if (index < tracks.size())
            out.push_back(tracks[index]);
    }
    return out;
}

void App::add_folder_to_queue(const std::wstring& folder)
{
    add_to_queue_tracks(tracks_under_folder(folder));
}

void App::move_queue_row(int from, int to)
{
    if (from < 0 || to < 0 || from >= static_cast<int>(queue_.size()) ||
        to >= static_cast<int>(queue_.size()) || from == to) {
        return;
    }
    clear_playlist_order_backup();
    queue_.move_item(static_cast<size_t>(from), static_cast<size_t>(to));
    update_current_row();
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    save_session_now();
}

void App::remove_queue_row(int row)
{
    if (row < 0 || row >= static_cast<int>(queue_.size()))
        return;
    clear_playlist_order_backup();
    const bool was_current = row == queue_.current_index();
    const bool was_active =
        !radio_active_ && player_.info_fast().state != PlayerState::Stopped;
    queue_.remove_at(static_cast<size_t>(row));
    if (queue_.empty()) {
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
    }
    update_current_row();
    if (was_current && was_active) {
        if (queue_.has_current())
            play_current();
        else
            stop_playback();
    }
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    save_session_now();
}

void App::clear_queue()
{
    cancel_pending_sidebar_play();
    clear_playlist_order_backup();
    const bool was_radio = radio_active_;
    radio_group_queue_ = false;
    clear_pending_theme_queue();
    queue_title_.clear();
    queue_.clear();
    // The queue origin lasts exactly as long as the queue itself.
    has_queue_origin_ = false;
    queue_origin_view_ = TabViewMemory{};
    queue_origin_selection_ = SidebarSelection{};
    clear_autoplay_recommendations(); // Clear drops the autoplay section too
    restore_position_path_.clear();
    restore_position_sec_ = 0.0;
    if (!was_radio) {
        const bool had_pending = session_.active;
        cancel_pending_playback();
        status_error_.clear();
        if (had_pending || player_.info_fast().state != PlayerState::Stopped)
            stop_playback();
    }
    update_current_row();
    main_window_.on_queue_changed();
    save_session_now();
}

bool App::autoplay_row_is_liked(size_t index) const
{
    const Track* track = autoplay_track_at(index);
    return track && is_track_liked(*track);
}

void App::clear_autoplay_recommendations()
{
    recommended_.clear();
    autoplay_seed_title_.clear();
    autoplay_failed_for_.clear();
    autoplay_waiting_ = false;
    ++recommended_revision_;
}

void App::record_autoplay_played(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    const auto it = std::find(autoplay_played_.begin(), autoplay_played_.end(), video_id);
    if (it != autoplay_played_.end())
        autoplay_played_.erase(it);
    autoplay_played_.push_back(video_id);
    while (autoplay_played_.size() > 50)
        autoplay_played_.pop_front();
}

int App::promote_autoplay_row(int index, bool play_now)
{
    if (radio_active_ || index < 0 || static_cast<size_t>(index) >= recommended_.size())
        return -1;
    const Track track = recommended_[static_cast<size_t>(index)]; // copy before mutating
    recommended_.erase(recommended_.begin() + index);
    ++recommended_revision_;
    clear_playlist_order_backup();
    queue_.append(track);
    const int queue_row = static_cast<int>(queue_.size()) - 1;
    if (play_now) {
        ++user_play_generation_;
        autoplay_current_path_ = track.path;
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_current(queue_row);
        update_current_row();
        play_current();
    }
    after_queue_changed();
    refresh_recommended_view();
    return queue_row;
}

void App::play_autoplay_row(int index)
{
    cancel_pending_sidebar_play();
    promote_autoplay_row(index, true);
}

void App::discard_autoplay_row(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= recommended_.size())
        return;
    const std::wstring id =
        youtube_video_id_from_path(recommended_[static_cast<size_t>(index)].path);
    if (!id.empty()) {
        const auto it = std::find(autoplay_discarded_.begin(), autoplay_discarded_.end(), id);
        if (it != autoplay_discarded_.end())
            autoplay_discarded_.erase(it);
        autoplay_discarded_.push_back(id);
        while (autoplay_discarded_.size() > 200)
            autoplay_discarded_.pop_front();
    }
    recommended_.erase(recommended_.begin() + index);
    ++recommended_revision_;
    main_window_.on_queue_changed();
    refresh_recommended_view();
}

void App::set_autoplay_enabled(bool on)
{
    settings_.autoplay_youtube = on;
    save_settings_now();
    if (!on)
        clear_autoplay_recommendations(); // OFF drops pending recommendations only
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    refresh_recommended_view();
}

void App::set_autoplay_collapsed(bool collapsed)
{
    if (settings_.autoplay_collapsed == collapsed)
        return;
    settings_.autoplay_collapsed = collapsed;
    save_settings_now();
    main_window_.on_queue_changed();
}

void App::show_queue_sidebar()
{
    if (!settings_.playlist_sidebar && !settings_.player_mode) {
        settings_.playlist_sidebar = true;
        save_settings_now();
    }
    main_window_.on_queue_changed();
    if (queue_.has_current())
        main_window_.reveal_playlist_track(queue_.current_index());
}

void App::toggle_play_pause()
{
    const PlayerFastInfo info = player_.info_fast();
    if (info.state == PlayerState::Playing) {
        player_.pause();
        main_window_.on_playback_changed();
        if (!radio_active_)
            save_session_now();
        return;
    }
    if (info.state == PlayerState::Paused) {
        player_.resume();
        main_window_.on_playback_changed();
        if (!radio_active_)
            save_session_now();
        return;
    }
    if (radio_active_) {
        if (radio_group_queue_)
            play_radio_queue_current();
        else
            play_radio_station(radio_track_);
        return;
    }
    if (queue_.has_current()) {
        play_current();
        return;
    }
    if (!queue_.empty()) {
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_current(0);
        play_current();
        main_window_.on_queue_changed();
    }
}

// Generates/replenishes YouTube autoplay recommendations (a list separate
// from the user's queue) while a YouTube track plays. Polled from on_timer;
// idempotent via autoplay_pending_for_. One fetch per seed track: a failed
// or empty fetch is not retried until the seed (playing track) changes.
void App::maybe_start_autoplay_prefetch(bool force)
{
    const Track* track = queue_.current();
    const bool has_current = track != nullptr;
    const bool youtube_current = has_current && is_youtube_track_path(track->path);
    std::wstring id;
    bool failed_for_current = false;
    if (youtube_current) {
        id = youtube_video_id_from_path(track->path);
        failed_for_current = (id == autoplay_failed_for_);
    }
    const bool stopped = player_.info_fast().state == PlayerState::Stopped;
    if (!should_start_autoplay_prefetch(
            settings_.autoplay_youtube, radio_active_, !autoplay_pending_for_.empty(), stopped,
            force, queue_.repeat(), recommended_.size(), has_current, youtube_current,
            failed_for_current))
        return;
    if (!autoplay_failed_for_.empty())
        autoplay_failed_for_.clear();
    const std::wstring url = youtube_mix_url(id);
    if (url.empty())
        return;
    autoplay_pending_for_ = id;
    autoplay_pending_title_ = track_display_title(*track);
    // One batch: fetch 21 mix entries (the first is usually the seed track
    // itself, filtered out later) instead of enumerating the whole mix.
    launch_youtube_import(url, L"RD" + id, -1, false, false, true, 21);
    main_window_.invalidate_transport();
}

// Advances the queue (natural track end or manual Next) and plays the new
// current track, or stops cleanly at the end of the queue.
void App::advance_and_play(bool natural_end)
{
    const NextDecision next = decide_next_playback(natural_end);
    if (next.kind == NextDecision::QueueTrack) {
        if (next.replay_current) {
            play_current();
            return;
        }
        if (queue_.advance(natural_end)) {
            play_current();
            return;
        }
    }
    if (next.kind == NextDecision::Recommendation) {
        promote_autoplay_row(0, true);
        return;
    }
    if (next.kind == NextDecision::LoadingRecommendations) {
        maybe_start_autoplay_prefetch(true);
        if (!autoplay_pending_for_.empty()) {
            cancel_pending_playback();
            player_.stop();
            player_.set_next_file(std::wstring());
            was_active_ = false;
            autoplay_waiting_ = true;
            autoplay_generation_ = user_play_generation_;
            status_error_.clear();
            status_note_.clear(); // up_next shows "Finding recommendations..."
            update_current_row();
            main_window_.on_playback_changed();
            save_session_now();
            return;
        }
    }
    cancel_pending_playback();
    player_.stop();
    player_.set_next_file(std::wstring());
    status_error_.clear();
    status_note_.clear();
    was_active_ = false;
    main_window_.on_playback_changed();
    save_session_now();
}

bool App::start_pending_theme_queue()
{
    if (pending_theme_queue_.empty())
        return false;
    // The pending themes keep the origin captured at first enqueue.
    if (pending_origin_view_.kind != TabViewKind::None) {
        queue_origin_view_ = pending_origin_view_;
        queue_origin_selection_ = derive_origin_selection(queue_origin_view_);
        has_queue_origin_ = true;
    } else {
        capture_queue_origin();
    }
    radio_active_ = false;
    radio_group_queue_ = false;
    queue_title_.clear();
    clear_playlist_order_backup();
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_items(std::move(pending_theme_queue_), 0);
    clear_pending_theme_queue();
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    main_window_.on_playback_changed();
    main_window_.reveal_playlist_track(0);
    save_session_now();
    return true;
}

void App::next_track()
{
    cancel_pending_sidebar_play();
    ++user_play_generation_;
    // Themes enqueued during radio take over on Next: the
    // pending queue starts instead of walking/stopping the station.
    const bool radio_group_can_advance =
        resolve_queue_next_row(queue_.order(), queue_.current_index(), queue_.repeat(), false) != -1;
    const NextPressAction action =
        resolve_next_press(radio_active_, radio_group_queue_, !pending_theme_queue_.empty(),
                           radio_group_can_advance);
    switch (action) {
    case NextPressAction::PendingThemeStart:
        if (start_pending_theme_queue())
            return;
        break;
    case NextPressAction::RadioGroupAdvance:
    case NextPressAction::RadioGroupStopKeepQueue:
        if (action == NextPressAction::RadioGroupAdvance && queue_.advance(false)) {
            play_radio_queue_current();
            main_window_.on_queue_changed();
            save_session_now();
        } else {
            // End of the station list: stop, keep the queue displayed.
            cancel_pending_playback();
            player_.stop();
            player_.set_next_file(std::wstring());
            radio_active_ = false;
            radio_group_queue_ = false;
            status_error_.clear();
            status_note_.clear();
            update_current_row();
            main_window_.on_queue_changed();
            main_window_.on_playback_changed();
            save_session_now();
        }
        return;
    case NextPressAction::RadioSingleStopClearQueue:
        cancel_pending_playback();
        player_.stop();
        player_.set_next_file(std::wstring());
        radio_active_ = false;
        radio_group_queue_ = false;
        queue_.clear();
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        status_error_.clear();
        status_note_.clear();
        update_current_row();
        main_window_.on_queue_changed();
        main_window_.on_playback_changed();
        save_session_now();
        return;
    case NextPressAction::Advance:
        break;
    }
    advance_and_play(false);
}

void App::prev_track()
{
    cancel_pending_sidebar_play();
    ++user_play_generation_;
    // Prev never starts the pending theme queue: it keeps walking
    // stations (only Next takes over the pending themes).
    const PlayerFastInfo info = player_.info_fast();
    const PrevPressAction action =
        resolve_prev_press(radio_active_, radio_group_queue_, info.state == PlayerState::Stopped,
                           info.position_sec, queue_.has_current());
    switch (action) {
    case PrevPressAction::RadioGroupPrevious:
        // Previous station in the group (restart the current one at the
        // start of the list).
        queue_.previous();
        play_radio_queue_current();
        main_window_.on_queue_changed();
        save_session_now();
        return;
    case PrevPressAction::RadioSingleStopClearQueue:
        cancel_pending_playback();
        player_.stop();
        player_.set_next_file(std::wstring());
        radio_active_ = false;
        radio_group_queue_ = false;
        queue_.clear();
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        status_error_.clear();
        status_note_.clear();
        update_current_row();
        main_window_.on_queue_changed();
        main_window_.on_playback_changed();
        save_session_now();
        return;
    case PrevPressAction::SeekRestart:
        player_.seek(0.0);
        main_window_.invalidate_transport();
        save_session_now();
        return;
    case PrevPressAction::QueuePrevious:
        if (queue_.previous())
            play_current();
        return;
    }
}

void App::stop_playback()
{
    cancel_pending_sidebar_play();
    const bool was_radio = radio_active_;
    const bool was_group_queue = radio_group_queue_;
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue(); // explicit Stop discards the pending themes
    youtube_cancel_download();
    youtube_cancel_resolve();
    cancel_pending_playback();
    player_.stop();
    player_.set_next_file(std::wstring());
    status_error_.clear();
    status_note_.clear();
    last_player_error_.clear();
    was_active_ = false;
    if (was_radio && !was_group_queue) {
        queue_.clear();
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        main_window_.on_queue_changed();
    }
    update_current_row();
    main_window_.on_playback_changed();
    save_session_now();
}

void App::seek_to(double seconds)
{
    if (radio_active_)
        return;
    if (player_.info_fast().state == PlayerState::Stopped)
        return;
    // The decoder owns seeking: local files seek in place, YouTube streams
    // kill + relaunch ffmpeg at the target (bounded, cancellable). This
    // call only posts the request; it never waits on the worker.
    // Dragging the seek bar calls this many times per second: never rewrite the
    // session file here; MainWindow flushes it once on mouse up.
    // Cue segments seek inside their physical file (UI seconds are
    // segment-relative; the player thinks in absolute file position).
    double target = seconds > 0.0 ? seconds : 0.0;
    const Track* current = queue_.current();
    if (current != nullptr && current->cue_start_sec >= 0.0)
        target += current->cue_start_sec;
    player_.seek(target);
    main_window_.invalidate_transport();
}

void App::persist_session()
{
    save_session_now();
}

void App::set_volume(int volume, bool save)
{
    volume = std::clamp(volume, 0, 100);
    // DEV sandbox: volume is hard-capped at 1 no matter which surface
    // (slider, wheel, mute restore, keyboard) asks for more.
    if (lm_dev_mode())
        volume = std::min(volume, 1);
    settings_.volume = volume;
    if (volume > 0)
        volume_before_mute_ = volume;
    player_.set_volume(volume_gain_from_percent(volume, settings_.log_volume));
    if (save)
        save_settings_now();
    main_window_.invalidate_transport();
}

void App::adjust_volume_by_wheel_delta(int wheel_delta)
{
    const int old = settings_.volume;
    const int next = volume_after_wheel_delta(old, wheel_delta);
    if (next == old)
        return;
    set_volume(next, true);
    main_window_.show_volume_indicator();
}

void App::toggle_mute()
{
    if (settings_.volume > 0) {
        volume_before_mute_ = settings_.volume;
        set_volume(0, true);
    } else {
        set_volume(volume_before_mute_ > 0 ? volume_before_mute_ : kVolumeDefault, true);
    }
}

void App::toggle_log_volume()
{
    settings_.log_volume = !settings_.log_volume;
    save_settings_now();
    apply_audio_settings();
}

void App::toggle_replaygain()
{
    settings_.replaygain_enabled = !settings_.replaygain_enabled;
    save_settings_now();
    apply_audio_settings();
}

void App::toggle_shuffle()
{
    settings_.shuffle = !settings_.shuffle;
    queue_.set_shuffle(settings_.shuffle);
    preload_next();
    save_settings_now();
    main_window_.invalidate_transport();
}

void App::cycle_repeat()
{
    settings_.repeat_mode = (settings_.repeat_mode + 1) % 3;
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    preload_next();
    save_settings_now();
    main_window_.invalidate_transport();
}

void App::append_tracks_to_queue(std::vector<Track> tracks)
{
    if (tracks.empty())
        return;
    if (radio_active_) {
        add_to_queue_tracks(tracks);
        return;
    }
    if (queue_.empty() && player_.info_fast().state == PlayerState::Stopped) {
        play_tracks(std::move(tracks), 0);
        return;
    }
    clear_playlist_order_backup();
    const int first_added = static_cast<int>(queue_.size());
    for (const Track& track : tracks)
        queue_.append(track);
    after_queue_changed();
    main_window_.reveal_playlist_track(first_added);
    main_window_.invalidate_transport();
}

// ---------------------------------------------------------------------------
// Timer, tray, transport state
// ---------------------------------------------------------------------------

void App::rebuild_transport_strings(const Track& track, const PlayerFastInfo& fast) const
{
    // Track changes / format changes are infrequent: copy the full player info
    // once here instead of on every transport paint.
    const PlayerInfo info = player_.info();
    cached_transport_.now_title = track_display_title(track);
    // Queue-style strings: no invented "Unknown Artist/Album" in the
    // transport bar or Player mode. Radio uses its stream format (or
    // "Radio") as the artist slot; missing tags stay empty.
    cached_transport_.now_artist = track_queue_subtitle(track);
    cached_transport_.now_album = track_queue_album(track);
    cached_transport_.now_path = track.path;
    cached_transport_.now_art_path = track_artwork_path(track);
    const std::wstring play_path = resolved_play_path(track);
    const bool same_track = !info.path.empty() && (info.path == track.path || info.path == play_path);
    const uint32_t sample_rate = (same_track && info.sample_rate > 0) ? info.sample_rate
                                                                     : track.sample_rate;
    const uint32_t channels = (same_track && info.channels > 0) ? info.channels : track.channels;
    const std::wstring ext = format_extension_upper(
        (same_track && !info.format_ext.empty()) ? info.format_ext : track.format_ext,
        track.path);
    const std::wstring audio = format_audio_info(sample_rate, channels, track.bits_per_sample);
    // Format/frequency detail is for local files only; YouTube tracks leave
    // the info line to the "Recommended for you" label computed in
    // transport_state() when no queued track follows.
    if (is_youtube_track_path(track.path))
        cached_transport_.info_line.clear();
    else if (!ext.empty() && !audio.empty())
        cached_transport_.info_line = ext + L" \u00B7 " + audio;
    else if (!ext.empty())
        cached_transport_.info_line = ext;
    else
        cached_transport_.info_line = audio;
    cached_transport_track_ = &track;
    cached_transport_has_strings_ = true;
    cached_transport_revision_ = queue_.revision();
    cached_transport_media_seq_ = fast.media_seq;
}

const TransportState& App::transport_state() const
{
    const PlayerFastInfo fast = player_.info_fast();
    TransportState& state = cached_transport_;
    state.player_state = fast.state;
    state.position_sec = fast.position_sec;
    state.live = radio_active_;
    const Track* current = radio_active_ ? &radio_track_ : queue_.current();
    state.duration_sec = radio_active_
                             ? 0.0
                             : (fast.duration_sec > 0.0 ? fast.duration_sec
                                                        : (current ? current->duration_sec : 0.0));
    if (!radio_active_ && current != nullptr && current->cue_start_sec >= 0.0) {
        // Segment-relative position/duration for cue tracks (the player
        // reports absolute positions inside the physical file).
        const double rel = fast.position_sec - current->cue_start_sec;
        state.position_sec = rel > 0.0 ? rel : 0.0;
        if (current->duration_sec > 0.0)
            state.duration_sec = current->duration_sec;
    }
    state.has_track = current != nullptr;
    state.now_liked = current != nullptr && is_track_liked(*current);
    state.has_queue = !queue_.empty() || radio_active_;
    state.shuffle = settings_.shuffle;
    state.repeat = static_cast<RepeatMode>(settings_.repeat_mode);
    state.queue_view = settings_.playlist_sidebar || settings_.player_mode;
    state.player_mode = settings_.player_mode;
    state.volume = settings_.volume;
    state.error = status_error_;
    state.status = status_note_;
    // Up-next line comes from the same resolver that decides what Next /
    // natural end will play (queue next, recommendation or loading).
    state.up_next.clear();
    if (!radio_active_ && current) {
        const NextDecision next = decide_next_playback(false);
        const bool youtube_current = is_youtube_track_path(current->path);
        NextKind kind = NextKind::None;
        std::wstring queue_title;
        std::wstring rec_title;
        if (next.kind == NextDecision::QueueTrack && next.track) {
            kind = NextKind::QueueTrack;
            queue_title = track_display_title(*next.track);
        } else if (next.kind == NextDecision::Recommendation && next.track) {
            kind = NextKind::Recommendation;
            rec_title = track_display_title(*next.track);
        } else if (next.kind == NextDecision::LoadingRecommendations) {
            kind = NextKind::LoadingRecommendations;
        }
        state.up_next = format_up_next_label(radio_active_, true, youtube_current, kind,
                                             queue_title, rec_title);
    }
    const uint64_t revision = queue_.revision();
    if (!current) {
        if (cached_transport_has_strings_) {
            state.now_title.clear();
            state.now_artist.clear();
            state.now_album.clear();
            state.now_path.clear();
            state.now_art_path.clear();
            state.info_line.clear();
            cached_transport_track_ = nullptr;
            cached_transport_has_strings_ = false;
            cached_transport_revision_ = revision;
            cached_transport_media_seq_ = fast.media_seq;
        }
    } else if (!cached_transport_has_strings_ || cached_transport_revision_ != revision ||
               cached_transport_media_seq_ != fast.media_seq || cached_transport_track_ != current ||
               (radio_active_ &&
                (cached_transport_.now_title != radio_track_.title ||
                 cached_transport_.now_path != radio_track_.path))) {
        rebuild_transport_strings(*current, fast);
        if (radio_active_) {
            // The stream format already rides in now_artist (the subtitle
            // slot); duplicating it in the info line would show it twice.
            cached_transport_.info_line.clear();
        }
    }
    return state;
}
