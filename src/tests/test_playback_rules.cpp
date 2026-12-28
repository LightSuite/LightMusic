#include "playback_rules.h"

#include "test_util.h"

namespace {

NextInput base_next()
{
    static const std::vector<int> kOrder{ 0, 1, 2 };
    NextInput in;
    in.radio_active = false;
    in.has_current = true;
    in.autoplay_enabled = false;
    in.has_recommendations = false;
    in.current_is_youtube = false;
    in.current_youtube_id_empty = false;
    in.autoplay_fetch_failed_for_current = false;
    in.count = 3;
    in.current_index = 1;
    in.repeat = RepeatMode::Off;
    in.order = &kOrder;
    return in;
}

SidebarSelection none_selection()
{
    SidebarSelection sel;
    sel.kind = SidebarSelection::None;
    return sel;
}

} // namespace

void run_playback_rules_tests()
{
    // 1. resolve_next matrix.
    {
        const NextInput base = base_next();
        NextDecision d = resolve_next(base, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2 && !d.replay_current);
        d = resolve_next(base, true);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2 && !d.replay_current);

        NextInput in = base;
        in.radio_active = true;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::None && d.queue_row == -1 && !d.replay_current);

        in = base;
        in.has_current = false;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        CHECK(resolve_next(in, true).kind == NextKind::None);

        in = base;
        in.count = 0;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        in = base;
        in.current_index = -1;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        in = base;
        in.order = nullptr;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        static const std::vector<int> kEmpty;
        in = base;
        in.order = &kEmpty;
        CHECK(resolve_next(in, false).kind == NextKind::None);

        // End of queue, Repeat Off -> None.
        in = base;
        in.current_index = 2;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        CHECK(resolve_next(in, true).kind == NextKind::None);

        // Natural end + Repeat One replays current (no advance); manual Next advances.
        in = base;
        in.repeat = RepeatMode::One;
        d = resolve_next(in, true);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 1 && d.replay_current);
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2 && !d.replay_current);
        in.current_index = 2;
        d = resolve_next(in, true);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2 && d.replay_current);
        CHECK(resolve_next(in, false).kind == NextKind::None);

        // Repeat All wraps to order[0].
        in = base;
        in.current_index = 2;
        in.repeat = RepeatMode::All;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 0 && !d.replay_current);
        d = resolve_next(in, true);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 0 && !d.replay_current);

        // Shuffle order: next/prev follow order, not row indices.
        static const std::vector<int> kShuffled{ 2, 0, 1 };
        in = base;
        in.order = &kShuffled;
        in.current_index = 0;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 1);
        in.current_index = 1;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        in.repeat = RepeatMode::All;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2);

        // Bad order entry falls through to Repeat All/autoplay checks like the original.
        static const std::vector<int> kBadNext{ 0, 5, 2 };
        in = base;
        in.order = &kBadNext;
        in.current_index = 0;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        in.repeat = RepeatMode::All;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 0);
        // Current not in order: Repeat All still wraps to order[0].
        static const std::vector<int> kNoCurrent{ 0, 2 };
        in = base;
        in.order = &kNoCurrent;
        in.current_index = 1;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        in.repeat = RepeatMode::All;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 0);

        // End + autoplay recommendation (ignores current source/youtube).
        in = base;
        in.current_index = 2;
        in.autoplay_enabled = true;
        in.has_recommendations = true;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::Recommendation && d.queue_row == -1 && !d.replay_current);
        d = resolve_next(in, true);
        CHECK(d.kind == NextKind::Recommendation);
        // Manual Next with Repeat One can reach recommendations at the end.
        in.repeat = RepeatMode::One;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::Recommendation);
        d = resolve_next(in, true);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2 && d.replay_current);
        // Repeat All wrap takes priority over recommendations.
        in = base;
        in.current_index = 2;
        in.autoplay_enabled = true;
        in.has_recommendations = true;
        in.repeat = RepeatMode::All;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 0);
        // Recommendations are ignored while a queue-next entry exists.
        in = base;
        in.autoplay_enabled = true;
        in.has_recommendations = true;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::QueueTrack && d.queue_row == 2);

        // LoadingRecommendations edges.
        in = base;
        in.current_index = 2;
        in.autoplay_enabled = true;
        in.current_is_youtube = true;
        d = resolve_next(in, false);
        CHECK(d.kind == NextKind::LoadingRecommendations);
        in.autoplay_enabled = false;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        in = base;
        in.current_index = 2;
        in.autoplay_enabled = true;
        in.current_is_youtube = true;
        in.autoplay_fetch_failed_for_current = true;
        CHECK(resolve_next(in, false).kind == NextKind::None);
        // Current code condition is (id.empty() || id != failed): empty id still loads.
        in.current_youtube_id_empty = true;
        in.autoplay_fetch_failed_for_current = true;
        CHECK(resolve_next(in, false).kind == NextKind::LoadingRecommendations);
        in.autoplay_fetch_failed_for_current = false;
        CHECK(resolve_next(in, false).kind == NextKind::LoadingRecommendations);
        in.current_youtube_id_empty = false;
        CHECK(resolve_next(in, false).kind == NextKind::LoadingRecommendations);
        // Local current with autoplay but no recommendations -> None.
        in = base;
        in.current_index = 2;
        in.autoplay_enabled = true;
        in.current_is_youtube = false;
        CHECK(resolve_next(in, false).kind == NextKind::None);
    }

    // 2. Next press resolver.
    {
        CHECK(resolve_next_press(true, false, true, false) == NextPressAction::PendingThemeStart);
        CHECK(resolve_next_press(true, true, true, true) == NextPressAction::PendingThemeStart);
        CHECK(resolve_next_press(true, true, false, true) == NextPressAction::RadioGroupAdvance);
        CHECK(resolve_next_press(true, true, false, false) ==
              NextPressAction::RadioGroupStopKeepQueue);
        CHECK(resolve_next_press(true, false, false, true) ==
              NextPressAction::RadioSingleStopClearQueue);
        CHECK(resolve_next_press(false, true, true, true) == NextPressAction::Advance);
        CHECK(resolve_next_press(false, false, false, false) == NextPressAction::Advance);
    }

    // 3. Prev press resolver (never starts pending; >3s seek only non-radio).
    {
        CHECK(resolve_prev_press(true, true, false, 10.0, true) ==
              PrevPressAction::RadioGroupPrevious);
        CHECK(resolve_prev_press(true, true, true, 0.0, false) ==
              PrevPressAction::RadioGroupPrevious);
        CHECK(resolve_prev_press(true, false, false, 10.0, true) ==
              PrevPressAction::RadioSingleStopClearQueue);
        CHECK(resolve_prev_press(false, false, false, 3.1, true) == PrevPressAction::SeekRestart);
        CHECK(resolve_prev_press(false, false, false, 3.0, true) ==
              PrevPressAction::QueuePrevious);
        CHECK(resolve_prev_press(false, false, false, 0.0, true) ==
              PrevPressAction::QueuePrevious);
        CHECK(resolve_prev_press(false, false, true, 10.0, true) ==
              PrevPressAction::QueuePrevious);
        CHECK(resolve_prev_press(false, false, false, 10.0, false) ==
              PrevPressAction::QueuePrevious);
    }

    // 4. Queue row helpers, radio clamp, and normalization.
    {
        static const std::vector<int> kOrder{ 0, 1, 2 };
        static const std::vector<int> kShuffled{ 2, 0, 1 };
        static const std::vector<int> kEmpty;
        CHECK(resolve_queue_next_row(kEmpty, 0, RepeatMode::Off, false) == -1);
        CHECK(resolve_queue_next_row(kOrder, -1, RepeatMode::Off, false) == -1);
        CHECK(resolve_queue_next_row(kOrder, 0, RepeatMode::Off, false) == 1);
        CHECK(resolve_queue_next_row(kOrder, 0, RepeatMode::Off, true) == 1);
        CHECK(resolve_queue_next_row(kOrder, 2, RepeatMode::Off, false) == -1);
        CHECK(resolve_queue_next_row(kOrder, 2, RepeatMode::All, false) == 0);
        CHECK(resolve_queue_next_row(kOrder, 2, RepeatMode::One, false) == -1);
        CHECK(resolve_queue_next_row(kOrder, 1, RepeatMode::One, false) == 2);
        CHECK(resolve_queue_next_row(kOrder, 1, RepeatMode::One, true) == 1);
        CHECK(resolve_queue_next_row(kOrder, 2, RepeatMode::One, true) == 2);
        CHECK(resolve_queue_next_row(kShuffled, 2, RepeatMode::Off, false) == 0);
        CHECK(resolve_queue_next_row(kShuffled, 0, RepeatMode::Off, false) == 1);
        CHECK(resolve_queue_next_row(kShuffled, 1, RepeatMode::Off, false) == -1);
        static const std::vector<int> kMissing{ 0, 2 };
        CHECK(resolve_queue_next_row(kMissing, 1, RepeatMode::One, true) == -1);

        CHECK(resolve_queue_prev_row(kEmpty, 0, RepeatMode::All) == -1);
        CHECK(resolve_queue_prev_row(kOrder, -1, RepeatMode::All) == -1);
        CHECK(resolve_queue_prev_row(kOrder, 2, RepeatMode::Off) == 1);
        CHECK(resolve_queue_prev_row(kOrder, 0, RepeatMode::Off) == -1);
        CHECK(resolve_queue_prev_row(kOrder, 0, RepeatMode::One) == -1);
        CHECK(resolve_queue_prev_row(kOrder, 0, RepeatMode::All) == 2);
        CHECK(resolve_queue_prev_row(kShuffled, 0, RepeatMode::Off) == 2);
        CHECK(resolve_queue_prev_row(kShuffled, 2, RepeatMode::Off) == -1);
        CHECK(resolve_queue_prev_row(kShuffled, 2, RepeatMode::All) == 1);
        CHECK(resolve_queue_prev_row(kMissing, 1, RepeatMode::All) == -1);

        CHECK_EQ(clamp_radio_current(0, 0), static_cast<size_t>(0));
        CHECK_EQ(clamp_radio_current(-5, 3), static_cast<size_t>(0));
        CHECK_EQ(clamp_radio_current(0, 3), static_cast<size_t>(0));
        CHECK_EQ(clamp_radio_current(1, 3), static_cast<size_t>(1));
        CHECK_EQ(clamp_radio_current(2, 3), static_cast<size_t>(2));
        CHECK_EQ(clamp_radio_current(9, 3), static_cast<size_t>(2));
        CHECK_EQ(clamp_radio_current(0, 1), static_cast<size_t>(0));

        Track station;
        station.path = L"https://stream.example/radio";
        station.title = L"Station";
        station.artist = L"Format 128k";
        station.album = L"Group";
        station.duration_sec = 42.0;
        station.artwork_url = L"https://img.example/a.png";
        Track group_item = normalize_radio_queue_item(station, true);
        CHECK(group_item.path == station.path);
        CHECK(group_item.title == station.title);
        CHECK(group_item.artist.empty());
        CHECK(group_item.album == L"Group");
        CHECK(group_item.duration_sec == 42.0);
        CHECK(group_item.artwork_url == station.artwork_url);
        Track single_item = normalize_radio_queue_item(station, false);
        CHECK(single_item.artist.empty());
        CHECK(single_item.album.empty());
        CHECK(single_item.title == station.title);
    }

    // 5. Prefetch gate + error-skip streak boundary.
    {
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::Off, 0,
                                             true, true, false));
        CHECK(should_start_autoplay_prefetch(false, false, false, false, false, RepeatMode::Off, 0,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, true, false, false, false, RepeatMode::Off, 0,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, true, false, false, RepeatMode::Off, 0,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, true, false, RepeatMode::Off, 0,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, true, true, RepeatMode::Off, 0,
                                             true, true, false));
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::All, 0,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::One, 0,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::Off, 5,
                                             true, true, false));
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::Off, 6,
                                             true, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::Off, 0,
                                             false, true, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::Off, 0,
                                             true, false, false) == false);
        CHECK(should_start_autoplay_prefetch(true, false, false, false, false, RepeatMode::Off, 0,
                                             true, true, true) == false);

        CHECK(should_skip_after_error(0, 0) == false);
        CHECK(should_skip_after_error(0, 1) == false);
        CHECK(should_skip_after_error(0, 2));
        CHECK(should_skip_after_error(1, 2) == false);
        CHECK(should_skip_after_error(1, 3));
        CHECK(should_skip_after_error(2, 3) == false);
        CHECK(should_skip_after_error(4, 6));
        CHECK(should_skip_after_error(5, 6) == false);
    }

    // 6. Up-next label and clickability.
    {
        CHECK(format_up_next_label(true, true, true, NextKind::QueueTrack, L"Song", L"Rec").empty());
        CHECK(format_up_next_label(false, false, true, NextKind::LoadingRecommendations, L"Song",
                                   L"Rec")
                  .empty());
        CHECK(format_up_next_label(false, true, false, NextKind::QueueTrack, L"Song", L"Rec")
                  .empty());
        CHECK(format_up_next_label(false, true, true, NextKind::QueueTrack, L"Song", L"Rec") ==
              L"\u221E Next: Song \u203A");
        CHECK(format_up_next_label(false, true, false, NextKind::Recommendation, L"Song", L"Rec") ==
              L"\u221E Next: Rec \u203A");
        CHECK(format_up_next_label(false, true, true, NextKind::LoadingRecommendations, L"Song",
                                   L"Rec") == L"\u221E Finding recommendations\u2026");
        CHECK(format_up_next_label(false, true, true, NextKind::None, L"Song", L"Rec").empty());
        CHECK(up_next_clickable(false, false) == false);
        CHECK(up_next_clickable(false, true) == false);
        CHECK(up_next_clickable(true, true) == false);
        CHECK(up_next_clickable(true, false));
    }

    // 7. Transport info slot priority.
    {
        CHECK(resolve_transport_info_slot(true, true, true, true, true) ==
              TransportInfoSlot::Error);
        CHECK(resolve_transport_info_slot(true, false, false, true, false) ==
              TransportInfoSlot::Error);
        CHECK(resolve_transport_info_slot(false, true, true, true, true) ==
              TransportInfoSlot::UpNext);
        CHECK(resolve_transport_info_slot(false, true, false, false, false) ==
              TransportInfoSlot::UpNext);
        CHECK(resolve_transport_info_slot(false, false, true, true, true) ==
              TransportInfoSlot::StatusNote);
        CHECK(resolve_transport_info_slot(false, false, true, false, false) ==
              TransportInfoSlot::StatusNote);
        CHECK(resolve_transport_info_slot(false, false, false, true, true) ==
              TransportInfoSlot::LiveBadge);
        CHECK(resolve_transport_info_slot(false, false, false, true, false) ==
              TransportInfoSlot::LiveBadge);
        CHECK(resolve_transport_info_slot(false, false, false, false, true) ==
              TransportInfoSlot::InfoLine);
        CHECK(resolve_transport_info_slot(false, false, false, false, false) ==
              TransportInfoSlot::InfoLine);
    }

    // 8. Queue header title, origin marker, origin selection.
    {
        CHECK(should_show_queue_origin(true, 1));
        CHECK(should_show_queue_origin(true, 0) == false);
        CHECK(should_show_queue_origin(false, 1) == false);
        CHECK(should_show_queue_origin(false, 0) == false);

        CHECK(resolve_queue_header_title(true, true, L"90s") == L"Queue");
        CHECK(resolve_queue_header_title(false, false, L"90s") == L"Queue");
        CHECK(resolve_queue_header_title(false, true, L"") == L"Queue");
        CHECK(resolve_queue_header_title(false, true, L"90s") == L"Queue \u00B7 90s");

        TabViewMemory mem;
        OriginData data;
        data.saved_playlist_count = 3;
        data.youtube_playlist_count = 2;
        data.radio_group_flat = 7;
        data.radio_search_last_index = 2;
        data.yt_song_last_index = 1;
        data.yt_playlist_last_index = 0;

        mem.kind = TabViewKind::None;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem.kind = TabViewKind::AllTracks;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::AllTracks);
        mem.kind = TabViewKind::Folder;
        mem.root_id = 4;
        SidebarSelection sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::Root && sel.root == 4);
        mem.root_id = -1;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem = TabViewMemory{};
        mem.kind = TabViewKind::SavedPlaylist;
        mem.playlist_index = 1;
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::Playlist && sel.playlist == 1);
        mem.playlist_index = 3;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem.playlist_index = -1;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem = TabViewMemory{};
        mem.kind = TabViewKind::SmartGroup;
        mem.smart_kind = 1;
        mem.smart_name = L"Album";
        mem.smart_artist = L"Artist";
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::SmartGroup &&
              sel.smart_kind == SmartGroupKind::Album && sel.smart_name == L"Album" &&
              sel.smart_artist == L"Artist");
        mem.kind = TabViewKind::SmartList;
        mem.smart_kind = 2;
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::SmartList && sel.smart_kind == SmartGroupKind::Genre);
        mem.kind = TabViewKind::CollectionList;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem.kind = TabViewKind::Recommended;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem = TabViewMemory{};
        mem.kind = TabViewKind::RadioCatalog;
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 0);
        mem.kind = TabViewKind::RadioUser;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::RadioUser);
        mem.kind = TabViewKind::RadioGroup;
        mem.radio_group_id = L"80s";
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 7);
        data.radio_group_flat = 0;
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 0);
        data.radio_group_flat = 7;
        mem.kind = TabViewKind::RadioSearch;
        mem.query = L"jazz";
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::LastSearch && sel.last_source == 2 &&
              sel.last_index == 2);
        data.radio_search_last_index = -1;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::RadioSearch);
        data.radio_search_last_index = 2;
        mem = TabViewMemory{};
        mem.kind = TabViewKind::YTPlaylist;
        mem.playlist_index = 0;
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::YouTubePlaylist && sel.youtube == 0);
        mem.playlist_index = 2;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem.playlist_index = -1;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::None);
        mem = TabViewMemory{};
        mem.kind = TabViewKind::YTPreview;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::YouTubeSearch);
        mem.kind = TabViewKind::YTSongsSearch;
        mem.query = L"song";
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::LastSearch && sel.last_source == 0 &&
              sel.last_index == 1);
        data.yt_song_last_index = -1;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::YouTubeSearch);
        data.yt_song_last_index = 1;
        mem.kind = TabViewKind::YTPlaylistsSearch;
        sel = resolve_origin_selection(mem, data);
        CHECK(sel.kind == SidebarSelection::LastSearch && sel.last_source == 1 &&
              sel.last_index == 0);
        data.yt_playlist_last_index = -1;
        CHECK(resolve_origin_selection(mem, data).kind == SidebarSelection::YouTubeSearch);
    }

    // 9. Playing marker, origin precedence, exact recent-search pair matching.
    {
        MarkerData m;
        m.stopped = true;
        m.radio_active = true;
        m.has_radio = true;
        m.radio_user_match = true;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);

        m = MarkerData{};
        m.radio_active = true;
        SidebarSelection sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 0);
        m.has_radio = true;
        m.radio_default_index = 5;
        sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 5);
        m.radio_default_index = -1;
        CHECK(resolve_playing_marker(m).root == 0);
        m.radio_user_match = true;
        m.radio_default_url = true;
        m.radio_search_match = true;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::RadioUser);
        m.radio_user_match = false;
        m.radio_default_url = true;
        m.radio_search_match = true;
        sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 0);
        m.radio_default_url = false;
        m.queue_origin = none_selection();
        m.queue_origin.kind = SidebarSelection::LastSearch;
        m.queue_origin.last_source = 2;
        m.queue_origin.last_index = 1;
        sel = resolve_playing_marker(m);
        CHECK(sel == m.queue_origin);
        m.queue_origin.last_source = 0;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::RadioSearch);
        m.queue_origin.kind = SidebarSelection::Playlist;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::RadioSearch);
        m.radio_search_match = false;
        sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::RadioDefault && sel.root == 0);

        m = MarkerData{};
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);
        m.has_current = true;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);
        m.has_current = false;
        m.youtube_current = true;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);

        m = MarkerData{};
        m.has_current = true;
        m.youtube_current = true;
        m.queue_origin = none_selection();
        m.queue_origin.kind = SidebarSelection::LastSearch;
        m.queue_origin.last_source = 0;
        m.queue_origin.last_index = 4;
        CHECK(resolve_playing_marker(m) == m.queue_origin);
        m.queue_origin.last_source = 1;
        CHECK(resolve_playing_marker(m) == m.queue_origin);
        m.queue_origin.last_source = 2;
        m.queue_origin.last_index = 0;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);
        m.queue_origin.kind = SidebarSelection::YouTubePlaylist;
        m.queue_origin.youtube = 3;
        CHECK(resolve_playing_marker(m) == m.queue_origin);
        m.queue_origin.kind = SidebarSelection::YouTubeSearch;
        CHECK(resolve_playing_marker(m) == m.queue_origin);
        m.queue_origin.kind = SidebarSelection::Playlist;
        m.youtube_playlist_match = 2;
        sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::YouTubePlaylist && sel.youtube == 2);
        m.youtube_preview_match = true;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::YouTubePlaylist);
        m.youtube_playlist_match = -1;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::YouTubeSearch);
        m.youtube_preview_match = false;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);

        m = MarkerData{};
        m.has_current = true;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);
        m.local_root_valid = true;
        m.local_root = 3;
        m.local_child_match = 1;
        sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::Child && sel.root == 3 && sel.child == 1);
        m.local_child_match = -1;
        sel = resolve_playing_marker(m);
        CHECK(sel.kind == SidebarSelection::Root && sel.root == 3);
        m.local_root_valid = false;
        CHECK(resolve_playing_marker(m).kind == SidebarSelection::None);

        CHECK(recent_search_matches(2, 0, 2, 0));
        CHECK(recent_search_matches(0, 3, 0, 3));
        CHECK(recent_search_matches(2, 0, 2, 1) == false);
        CHECK(recent_search_matches(0, 0, 1, 0) == false);
        CHECK(recent_search_matches(2, 5, 0, 5) == false);
        CHECK(recent_search_matches(1, 2, 1, 1) == false);
    }

    // 10. Surface helpers: player origin line, tray chip and origin text.
    {
        CHECK(resolve_player_origin_line(true, L"Mix", L"Mix") == L"From: Mix");
        CHECK(resolve_player_origin_line(false, L"Mix", L"Mix") == L"Mix");
        CHECK(resolve_player_origin_line(true, L"Album", L"Mix") == L"Album");
        CHECK(resolve_player_origin_line(true, L"", L"Mix").empty());
        CHECK(resolve_player_origin_line(true, L"Mix", L"").empty() == false);
        CHECK(resolve_player_origin_line(true, L"Mix", L"") == L"Mix");
        CHECK(resolve_player_origin_line(false, L"", L"") .empty());
        CHECK(resolve_player_origin_line(true, L"", L"").empty());

        CHECK(resolve_tray_chip(0) == TrayChip::Hidden);
        CHECK(resolve_tray_chip(1) == TrayChip::Playing);
        CHECK(resolve_tray_chip(2) == TrayChip::Paused);
        CHECK(resolve_tray_chip(7) == TrayChip::Hidden);

        CHECK(resolve_tray_origin_text(true, true, L"Mix", L"Album").empty());
        CHECK(resolve_tray_origin_text(true, false, L"Mix", L"Album").empty());
        CHECK(resolve_tray_origin_text(false, true, L"Mix", L"Album") == L"From: Mix");
        CHECK(resolve_tray_origin_text(false, false, L"Mix", L"Album") == L"Album");
        CHECK(resolve_tray_origin_text(false, true, L"", L"Album") == L"Album");
        CHECK(resolve_tray_origin_text(false, true, L"Mix", L"").empty() == false);
        CHECK(resolve_tray_origin_text(false, true, L"Mix", L"") == L"From: Mix");
        CHECK(resolve_tray_origin_text(false, false, L"Mix", L"").empty());
        CHECK(resolve_tray_origin_text(false, true, L"", L"").empty());

        // Stopped-with-queue fallback uses the same helper with live=false.
        CHECK(resolve_tray_origin_text(false, true, L"80s", L"Album") == L"From: 80s");
        CHECK(resolve_tray_origin_text(false, false, L"80s", L"Album") == L"Album");
    }

    // 11. Current-contradiction pins (do not "fix" without a behavior change).
    {
        // Radio natural/stream end never advances the queue.
        NextInput in = base_next();
        in.radio_active = true;
        in.autoplay_enabled = true;
        in.has_recommendations = true;
        const NextDecision d = resolve_next(in, true);
        CHECK(d.kind == NextKind::None && d.queue_row == -1 && !d.replay_current);
        // Empty queue always wins over a known origin in the header title.
        CHECK(resolve_queue_header_title(true, true, L"Liked Radios") == L"Queue");
        // Tray chip has only Playing/Paused; stopped/error/unknown are hidden.
        CHECK(resolve_tray_chip(0) == TrayChip::Hidden);
        CHECK(resolve_tray_chip(-1) == TrayChip::Hidden);
        CHECK(resolve_tray_chip(99) == TrayChip::Hidden);
        // Tray/player helpers expose no error/status/up-next channel.
        CHECK(resolve_tray_origin_text(true, true, L"Origin", L"Album").empty());
        // Radio group Next at end keeps the queue (distinct action, not single-stop).
        CHECK(resolve_next_press(true, true, false, false) ==
              NextPressAction::RadioGroupStopKeepQueue);
        CHECK(resolve_next_press(true, false, false, false) ==
              NextPressAction::RadioSingleStopClearQueue);
    }
}
