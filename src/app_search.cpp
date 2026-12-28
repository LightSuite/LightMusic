#include "app.h"
#include "app_internal.h"
#include <algorithm>

using lm_app::find_search_cache;

namespace {

std::vector<std::wstring>* last_search_list(AppSettings& settings, int source)
{
    if (source == 0)
        return &settings.youtube_last_song_searches;
    if (source == 1)
        return &settings.youtube_last_playlist_searches;
    if (source == 2)
        return &settings.radio_last_searches;
    return nullptr;
}

} // namespace

void App::clear_last_searches(int source)
{
    if (source == 0)
        settings_.youtube_last_song_searches.clear();
    else if (source == 1)
        settings_.youtube_last_playlist_searches.clear();
    else if (source == 2)
        settings_.radio_last_searches.clear();
    else
        return;
    save_settings_now();
    main_window_.on_saved_playlists_changed();
}

 // namespace

std::wstring App::last_search_label(int source, size_t index) const
{
    const std::vector<std::wstring>* list =
        source == 0   ? &settings_.youtube_last_song_searches
        : source == 1 ? &settings_.youtube_last_playlist_searches
        : source == 2 ? &settings_.radio_last_searches
                      : nullptr;
    if (!list || index >= list->size())
        return std::wstring();
    return last_search_label_of((*list)[index]);
}

std::wstring App::last_search_query(int source, size_t index) const
{
    const std::vector<std::wstring>* list =
        source == 0   ? &settings_.youtube_last_song_searches
        : source == 1 ? &settings_.youtube_last_playlist_searches
        : source == 2 ? &settings_.radio_last_searches
                      : nullptr;
    if (!list || index >= list->size())
        return std::wstring();
    return last_search_query_of((*list)[index]);
}

RecentSearchState App::recent_search_state(int source, size_t index) const
{
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return RecentSearchState::Unknown;
    if (source == 2) {
        if (view_mode_ == ViewMode::RadioSearch && radio_query_ == query) {
            if (current_radio_search_pending())
                return RecentSearchState::Loading;
            if (!radio_search_error_.empty())
                return RecentSearchState::Error;
            return row_count() == 0 ? RecentSearchState::Empty
                                    : RecentSearchState::Cached;
        }
        if (radio_search_state_ && radio_query_ == query)
            return RecentSearchState::Loading;
        if (const std::vector<Track>* hit = find_search_cache(radio_result_cache_, query))
            return hit->empty() ? RecentSearchState::Empty : RecentSearchState::Cached;
        return RecentSearchState::Unknown;
    }
    if (source != 0 && source != 1)
        return RecentSearchState::Unknown;
    const YouTubeSearchKind kind =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    if (view_mode_ == ViewMode::YouTubeSearch && youtube_search_kind_ == kind &&
        youtube_query_ == query) {
        if (current_youtube_search_pending())
            return RecentSearchState::Loading;
        if (!youtube_search_error_.empty())
            return RecentSearchState::Error;
        return row_count() == 0 ? RecentSearchState::Empty : RecentSearchState::Cached;
    }
    const std::shared_ptr<YouTubePendingSearch>& slot =
        kind == YouTubeSearchKind::Songs ? youtube_search_state_
                                         : youtube_playlist_search_state_;
    if (slot && slot->query == query && youtube_query_ == query)
        return RecentSearchState::Loading;
    const SearchResultCache& cache = kind == YouTubeSearchKind::Songs
                                         ? youtube_song_result_cache_
                                         : youtube_playlist_result_cache_;
    if (const std::vector<Track>* hit = find_search_cache(cache, query))
        return hit->empty() ? RecentSearchState::Empty : RecentSearchState::Cached;
    return RecentSearchState::Unknown;
}

bool App::rename_last_search(int source, size_t index, const std::wstring& label)
{
    std::vector<std::wstring>* list = last_search_list(settings_, source);
    if (!list || !rename_last_search_entry(*list, index, label))
        return false;
    save_settings_now();
    main_window_.on_saved_playlists_changed();
    return true;
}

bool App::remove_last_search(int source, size_t index)
{
    std::vector<std::wstring>* list = last_search_list(settings_, source);
    if (!list || !remove_last_search_entry(*list, index))
        return false;
    save_settings_now();
    main_window_.on_saved_playlists_changed();
    return true;
}

void App::refresh_last_search(int source, size_t index)
{
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return;
    if (source == 2) {
        start_radio_search(query);
        return;
    }
    youtube_search_kind_ =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    start_youtube_search(query);
}

bool App::current_youtube_search_pending() const
{
    if (youtube_query_.empty())
        return false;
    const std::shared_ptr<YouTubePendingSearch>& slot =
        youtube_search_kind_ == YouTubeSearchKind::Songs ? youtube_search_state_
                                                         : youtube_playlist_search_state_;
    return slot && slot->query == youtube_query_;
}

bool App::current_radio_search_pending() const
{
    return radio_search_state_ && !radio_query_.empty() &&
           radio_search_state_->query == radio_query_;
}

bool App::main_view_loading() const
{
    if (view_mode_ == ViewMode::YouTubeSearch)
        return current_youtube_search_pending();
    if (view_mode_ == ViewMode::RadioSearch)
        return current_radio_search_pending();
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_) {
        const int active = active_youtube_playlist();
        if (active >= 0) {
            for (const auto& imp : youtube_imports_) {
                if (imp && !imp->autoplay && imp->replace_index == active)
                    return true;
            }
        }
    }
    return false;
}

std::wstring App::main_view_error() const
{
    if (view_mode_ == ViewMode::YouTubeSearch)
        return youtube_search_error_;
    if (view_mode_ == ViewMode::RadioSearch)
        return radio_search_error_;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_error_index_ == active_youtube_playlist())
        return youtube_playlist_error_;
    return std::wstring();
}

void App::retry_current_view()
{
    if (view_mode_ == ViewMode::YouTubeSearch && !youtube_query_.empty()) {
        start_youtube_search(youtube_query_);
    } else if (view_mode_ == ViewMode::RadioSearch && !radio_query_.empty()) {
        start_radio_search(radio_query_);
    } else if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
               active_youtube_playlist() >= 0 &&
               youtube_playlist_error_index_ == active_youtube_playlist()) {
        refresh_youtube_playlist(active_youtube_playlist());
    }
}

void App::cancel_pending_sidebar_play()
{
    pending_search_action_ = PendingSearchAction::None;
    pending_search_source_ = -1;
    pending_search_query_.clear();
    youtube_pending_play_ = false;
    youtube_pending_queue_ = false;
    youtube_pending_play_url_.clear();
    youtube_pending_queue_url_.clear();
    // Unsaved preview imports exist only to open/play a previous row; a newer
    // sidebar navigation supersedes them. Playlist saves and autoplay mixes
    // are independent and keep running.
    youtube_imports_.erase(
        std::remove_if(youtube_imports_.begin(), youtube_imports_.end(),
                       [](const std::shared_ptr<YouTubePendingImport>& imp) {
                           return imp && !imp->save && !imp->autoplay;
                       }),
        youtube_imports_.end());
}

bool App::pending_search_settled(int source, const std::wstring& query) const
{
    if (row_count() == 0)
        return false;
    if (source == 2) {
        return view_mode_ == ViewMode::RadioSearch && radio_query_ == query &&
               !current_radio_search_pending() && radio_search_error_.empty();
    }
    const YouTubeSearchKind kind =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    return view_mode_ == ViewMode::YouTubeSearch && youtube_search_kind_ == kind &&
           youtube_query_ == query && !current_youtube_search_pending() &&
           youtube_search_error_.empty();
}

void App::play_settled_last_search(int source, const std::wstring& query)
{
    if (source == 1) {
        play_youtube_search_playlist(0);
        return;
    }
    if (source == 2) {
        if (radio_search_tracks_.empty())
            return;
        const int start = settings_.shuffle && radio_search_tracks_.size() > 1
                              ? random_start_index(static_cast<int>(radio_search_tracks_.size()))
                              : 0;
        play_radio_context(radio_search_tracks_, start, true, L"Radio: " + query);
        return;
    }
    if (!youtube_search_tracks_.empty()) {
        const int start = settings_.shuffle && youtube_search_tracks_.size() > 1
                              ? random_start_index(static_cast<int>(youtube_search_tracks_.size()))
                              : 0;
        play_tracks(youtube_search_tracks_, start);
    }
}

void App::play_last_search(int source, size_t index)
{
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return;
    open_last_search(source, index);
    if (pending_search_settled(source, query)) {
        play_settled_last_search(source, query);
        return;
    }
    const bool loading =
        source == 2
            ? (view_mode_ == ViewMode::RadioSearch && radio_query_ == query &&
               current_radio_search_pending())
            : (view_mode_ == ViewMode::YouTubeSearch && youtube_query_ == query &&
               youtube_search_kind_ ==
                   (source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs) &&
               current_youtube_search_pending());
    if (!loading)
        return; // empty or failed content never touches the queue
    // Still loading: play automatically when the results land, unless
    // the user chooses something else meanwhile (generation check).
    pending_search_action_ = PendingSearchAction::Play;
    pending_search_source_ = source;
    pending_search_query_ = query;
    pending_search_generation_ = user_play_generation_;
}

void App::queue_last_search(int source, size_t index)
{
    if (source == 2)
        return; // stations never enter a theme queue
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return;
    open_last_search(source, index);
    if (pending_search_settled(source, query)) {
        if (source == 1) {
            queue_youtube_search_playlist(0);
        } else {
            std::vector<Track> tracks;
            const int count = static_cast<int>(row_count());
            for (int r = 0; r < count; ++r) {
                const Track* visible = visible_track(r);
                if (visible)
                    tracks.push_back(*visible);
            }
            add_to_queue_tracks(tracks);
        }
        return;
    }
    pending_search_action_ = PendingSearchAction::Queue;
    pending_search_source_ = source;
    pending_search_query_ = query;
    pending_search_generation_ = user_play_generation_;
}

void App::settle_pending_search_action()
{
    if (pending_search_action_ == PendingSearchAction::None)
        return;
    const PendingSearchAction action = pending_search_action_;
    const int source = pending_search_source_;
    const std::wstring query = pending_search_query_;
    const uint64_t generation = pending_search_generation_;
    pending_search_action_ = PendingSearchAction::None;
    pending_search_source_ = -1;
    pending_search_query_.clear();
    if (generation != user_play_generation_)
        return; // the user chose something else while it loaded
    if (!pending_search_settled(source, query))
        return;
    if (action == PendingSearchAction::Play) {
        play_settled_last_search(source, query);
    } else {
        if (source == 1) {
            queue_youtube_search_playlist(0);
        } else {
            std::vector<Track> tracks;
            const int count = static_cast<int>(row_count());
            for (int r = 0; r < count; ++r) {
                const Track* visible = visible_track(r);
                if (visible)
                    tracks.push_back(*visible);
            }
            add_to_queue_tracks(tracks);
        }
    }
}
