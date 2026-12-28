#include "playback_rules.h"

#include <algorithm>

NextDecision resolve_next(const NextInput& input, bool natural_end)
{
    NextDecision decision;
    if (input.radio_active || !input.has_current)
        return decision;
    if (input.count <= 0 || !input.order || input.order->empty() || input.current_index < 0)
        return decision;
    const std::vector<int>& order = *input.order;
    if (natural_end && input.repeat == RepeatMode::One) {
        decision.kind = NextKind::QueueTrack;
        decision.queue_row = input.current_index;
        decision.replay_current = true;
        return decision;
    }
    int pos = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == input.current_index) {
            pos = static_cast<int>(i);
            break;
        }
    }
    if (pos >= 0 && pos + 1 < static_cast<int>(order.size())) {
        const int next = order[static_cast<size_t>(pos) + 1];
        if (next >= 0 && next < input.count) {
            decision.kind = NextKind::QueueTrack;
            decision.queue_row = next;
            return decision;
        }
    }
    if (input.repeat == RepeatMode::All) {
        const int next = order[0];
        if (next >= 0 && next < input.count) {
            decision.kind = NextKind::QueueTrack;
            decision.queue_row = next;
            return decision;
        }
    }
    if (input.autoplay_enabled) {
        if (input.has_recommendations) {
            decision.kind = NextKind::Recommendation;
            return decision;
        }
        if (input.current_is_youtube &&
            (input.current_youtube_id_empty || !input.autoplay_fetch_failed_for_current))
            decision.kind = NextKind::LoadingRecommendations;
    }
    return decision;
}

int resolve_queue_next_row(const std::vector<int>& order, int current_index, RepeatMode repeat,
                           bool natural_end)
{
    if (order.empty() || current_index < 0)
        return -1;
    int pos = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == current_index) {
            pos = static_cast<int>(i);
            break;
        }
    }
    if (pos < 0)
        return -1;
    if (natural_end && repeat == RepeatMode::One)
        return current_index;
    if (pos + 1 < static_cast<int>(order.size()))
        return order[static_cast<size_t>(pos) + 1];
    if (repeat == RepeatMode::All)
        return order[0];
    return -1;
}

int resolve_queue_prev_row(const std::vector<int>& order, int current_index, RepeatMode repeat)
{
    if (order.empty() || current_index < 0)
        return -1;
    int pos = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == current_index) {
            pos = static_cast<int>(i);
            break;
        }
    }
    if (pos < 0)
        return -1;
    if (pos > 0)
        return order[static_cast<size_t>(pos) - 1];
    if (repeat == RepeatMode::All)
        return order.back();
    return -1;
}

NextPressAction resolve_next_press(bool radio_active, bool radio_group_queue,
                                   bool has_pending_theme, bool radio_group_can_advance)
{
    if (radio_active && has_pending_theme)
        return NextPressAction::PendingThemeStart;
    if (radio_active && radio_group_queue)
        return radio_group_can_advance ? NextPressAction::RadioGroupAdvance
                                       : NextPressAction::RadioGroupStopKeepQueue;
    if (radio_active)
        return NextPressAction::RadioSingleStopClearQueue;
    return NextPressAction::Advance;
}

PrevPressAction resolve_prev_press(bool radio_active, bool radio_group_queue,
                                   bool player_stopped, double position_sec,
                                   bool queue_has_current)
{
    if (radio_active && radio_group_queue)
        return PrevPressAction::RadioGroupPrevious;
    if (radio_active)
        return PrevPressAction::RadioSingleStopClearQueue;
    if (!player_stopped && position_sec > 3.0 && queue_has_current)
        return PrevPressAction::SeekRestart;
    return PrevPressAction::QueuePrevious;
}

size_t clamp_radio_current(int current, size_t count)
{
    if (count == 0 || current < 0)
        return 0;
    if (static_cast<size_t>(current) >= count)
        return count - 1;
    return static_cast<size_t>(current);
}

Track normalize_radio_queue_item(const Track& station, bool group_queue)
{
    Track queued = station;
    queued.artist.clear();
    if (!group_queue)
        queued.album.clear();
    return queued;
}

bool should_start_autoplay_prefetch(bool enabled, bool radio_active, bool fetch_in_flight,
                                    bool stopped, bool force, RepeatMode repeat,
                                    size_t rec_count, bool has_current, bool current_is_youtube,
                                    bool failed_for_current)
{
    if (!enabled || radio_active || fetch_in_flight)
        return false;
    if (repeat != RepeatMode::Off)
        return false;
    if (stopped && !force)
        return false;
    if (rec_count > 5)
        return false;
    if (!has_current || !current_is_youtube)
        return false;
    if (failed_for_current)
        return false;
    return true;
}

bool should_skip_after_error(size_t error_skip_streak, size_t queue_count)
{
    return error_skip_streak + 1 < queue_count;
}

SidebarSelection resolve_playing_marker(const MarkerData& data)
{
    SidebarSelection sel;
    sel.kind = SidebarSelection::None;
    if (data.stopped)
        return sel;
    if (data.radio_active) {
        if (data.has_radio) {
            if (data.radio_user_match) {
                sel.kind = SidebarSelection::RadioUser;
                return sel;
            }
            if (!data.radio_default_url && data.radio_search_match) {
                if (data.queue_origin.kind == SidebarSelection::LastSearch &&
                    data.queue_origin.last_source == 2)
                    return data.queue_origin;
                sel.kind = SidebarSelection::RadioSearch;
                return sel;
            }
        }
        sel.kind = SidebarSelection::RadioDefault;
        if (data.has_radio && data.radio_default_index >= 0)
            sel.root = static_cast<size_t>(data.radio_default_index);
        return sel;
    }
    if (!data.has_current)
        return sel;
    if (data.youtube_current) {
        const SidebarSelection& origin = data.queue_origin;
        if (origin.kind == SidebarSelection::LastSearch &&
            (origin.last_source == 0 || origin.last_source == 1))
            return origin;
        if (origin.kind == SidebarSelection::YouTubePlaylist ||
            origin.kind == SidebarSelection::YouTubeSearch)
            return origin;
        if (data.youtube_playlist_match >= 0) {
            sel.kind = SidebarSelection::YouTubePlaylist;
            sel.youtube = static_cast<size_t>(data.youtube_playlist_match);
            return sel;
        }
        if (data.youtube_preview_match) {
            sel.kind = SidebarSelection::YouTubeSearch;
            return sel;
        }
        return sel;
    }
    if (data.local_root_valid) {
        if (data.local_child_match >= 0) {
            sel.kind = SidebarSelection::Child;
            sel.root = data.local_root;
            sel.child = static_cast<size_t>(data.local_child_match);
            return sel;
        }
        sel.kind = SidebarSelection::Root;
        sel.root = data.local_root;
        return sel;
    }
    return sel;
}

bool recent_search_matches(int source_a, size_t index_a, int source_b, size_t index_b)
{
    return source_a == source_b && index_a == index_b;
}

bool should_show_queue_origin(bool has_origin, size_t queue_count)
{
    return has_origin && queue_count > 0;
}

std::wstring resolve_queue_header_title(bool queue_empty, bool has_origin,
                                        const std::wstring& origin_title)
{
    if (queue_empty || !has_origin || origin_title.empty())
        return L"Queue";
    return L"Queue \u00B7 " + origin_title;
}

SidebarSelection resolve_origin_selection(const TabViewMemory& memory, const OriginData& data)
{
    SidebarSelection sel;
    sel.kind = SidebarSelection::None;
    switch (memory.kind) {
    case TabViewKind::AllTracks:
        sel.kind = SidebarSelection::AllTracks;
        break;
    case TabViewKind::Folder:
        if (memory.root_id >= 0) {
            sel.kind = SidebarSelection::Root;
            sel.root = static_cast<size_t>(memory.root_id);
        }
        break;
    case TabViewKind::SavedPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < data.saved_playlist_count) {
            sel.kind = SidebarSelection::Playlist;
            sel.playlist = static_cast<size_t>(memory.playlist_index);
        }
        break;
    case TabViewKind::SmartGroup:
        sel.kind = SidebarSelection::SmartGroup;
        sel.smart_kind = static_cast<SmartGroupKind>(memory.smart_kind);
        sel.smart_name = memory.smart_name;
        sel.smart_artist = memory.smart_artist;
        break;
    case TabViewKind::SmartList:
        sel.kind = SidebarSelection::SmartList;
        sel.smart_kind = static_cast<SmartGroupKind>(memory.smart_kind);
        break;
    case TabViewKind::CollectionList:
        break;
    case TabViewKind::Recommended:
        break;
    case TabViewKind::RadioCatalog:
        sel.kind = SidebarSelection::RadioDefault;
        sel.root = 0;
        break;
    case TabViewKind::RadioUser:
        sel.kind = SidebarSelection::RadioUser;
        break;
    case TabViewKind::RadioGroup:
        sel.kind = SidebarSelection::RadioDefault;
        sel.root = data.radio_group_flat;
        break;
    case TabViewKind::RadioSearch:
        if (data.radio_search_last_index >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = 2;
            sel.last_index = static_cast<size_t>(data.radio_search_last_index);
        } else {
            sel.kind = SidebarSelection::RadioSearch;
        }
        break;
    case TabViewKind::YTPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < data.youtube_playlist_count) {
            sel.kind = SidebarSelection::YouTubePlaylist;
            sel.youtube = static_cast<size_t>(memory.playlist_index);
        }
        break;
    case TabViewKind::YTPreview:
        sel.kind = SidebarSelection::YouTubeSearch;
        break;
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch: {
        const bool songs = memory.kind == TabViewKind::YTSongsSearch;
        const int idx = songs ? data.yt_song_last_index : data.yt_playlist_last_index;
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = songs ? 0 : 1;
            sel.last_index = static_cast<size_t>(idx);
        } else {
            sel.kind = SidebarSelection::YouTubeSearch;
        }
        break;
    }
    case TabViewKind::None:
        break;
    }
    return sel;
}

TransportInfoSlot resolve_transport_info_slot(bool has_error, bool has_up_next, bool has_status,
                                              bool live, bool has_info)
{
    if (has_error)
        return TransportInfoSlot::Error;
    if (has_up_next)
        return TransportInfoSlot::UpNext;
    if (has_status)
        return TransportInfoSlot::StatusNote;
    if (live)
        return TransportInfoSlot::LiveBadge;
    (void)has_info;
    return TransportInfoSlot::InfoLine;
}

bool up_next_clickable(bool has_up_next, bool has_error)
{
    return has_up_next && !has_error;
}

std::wstring format_up_next_label(bool radio_active, bool has_current, bool youtube_current,
                                  NextKind kind, const std::wstring& queue_title,
                                  const std::wstring& rec_title)
{
    if (radio_active || !has_current)
        return std::wstring();
    if (kind == NextKind::QueueTrack && youtube_current)
        return L"\u221E Next: " + queue_title + L" \u203A";
    if (kind == NextKind::Recommendation)
        return L"\u221E Next: " + rec_title + L" \u203A";
    if (kind == NextKind::LoadingRecommendations)
        return L"\u221E Finding recommendations\u2026";
    return std::wstring();
}

std::wstring resolve_player_origin_line(bool youtube_current, const std::wstring& album,
                                        const std::wstring& origin_title)
{
    const bool synthetic_album =
        youtube_current && !album.empty() && !origin_title.empty() && album == origin_title;
    return synthetic_album ? L"From: " + origin_title : album;
}

TrayChip resolve_tray_chip(int player_state)
{
    if (player_state == 1)
        return TrayChip::Playing;
    if (player_state == 2)
        return TrayChip::Paused;
    return TrayChip::Hidden;
}

std::wstring resolve_tray_origin_text(bool live, bool has_origin,
                                      const std::wstring& origin_title,
                                      const std::wstring& album)
{
    if (live)
        return std::wstring();
    if (has_origin && !origin_title.empty())
        return L"From: " + origin_title;
    return album;
}
