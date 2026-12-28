#include "qa_ux_common.h"

namespace qaux {

void run_a_local()
{
    // ---- A1: local library rows ------------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const size_t count = app.row_count();

        const POINT p2 = row_point(mw, 2);
        const bool geom2 = hit_is_row(mw, p2, 2, count);
        const std::wstring row2_path = app.visible_track(2) ? app.visible_track(2)->path : L"";
        qa_click(mw, p2, false, false);
        qc("A.local_click_selects_only", geom2 &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               app.queue_.empty() && app.view_mode() == ViewMode::AllTracks &&
               app.player_state() == PlayerState::Stopped,
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()) +
               " queue=" + std::to_string(app.queue_.size()));
        f.paint("A.local_click_png", L"a_local_click.png");

        // Double-click row 2 -> queue only that track.
        qa_dblclick(mw, p2);
        qc("A.local_dblclick_single_track",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == row2_path &&
               app.view_mode() == ViewMode::AllTracks &&
               app.queue_origin_title() == L"All Tracks" &&
               app.queue_header_title() == L"Queue \u00B7 All Tracks",
           "queue=" + std::to_string(app.queue_.size()) +
               " cur_path=" + (app.queue_.current() ? to_utf8(app.queue_.current()->path) : "null") +
               " origin=" + to_utf8(app.queue_header_title()));
        f.paint("A.local_dblclick_png", L"a_local_dblclick.png");

        // Multi-selection preserved; double-click plays selection only.
        qa_click(mw, row_point(mw, 1), false, false);
        qa_click(mw, row_point(mw, 4), true, false);
        const std::vector<int> pre = mw.track_list_.selected_rows();
        const bool sel_ok = pre == std::vector<int>({ 1, 4 });
        const std::wstring p1 = app.visible_track(1) ? app.visible_track(1)->path : L"";
        const std::wstring p4 = app.visible_track(4) ? app.visible_track(4)->path : L"";
        qa_dblclick(mw, row_point(mw, 4));
        const auto qp = f.queue_paths();
        const bool ok = sel_ok && app.queue_.size() == 2 && qp.size() == 2 &&
                        qp[0] == p1 && qp[1] == p4 &&
                        app.queue_.current_index() == 1 &&
                        mw.track_list_.selected_rows() == pre;
        qc("A.local_dblclick_multi_preserves_selection", ok,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()));
        f.paint("A.local_multi_png", L"a_local_multi.png");

        // Enter agrees with double-click for the same selection.
        qa_click(mw, row_point(mw, 1), false, false);
        qa_click(mw, row_point(mw, 4), true, false);
        mw.playlist_active_ = false;
        mw.search_focused_ = false;
        mw.on_key_down(VK_RETURN);
        const auto qp_enter = f.queue_paths();
        qc("A.local_enter_matches_dblclick",
           qp_enter == qp && app.queue_.current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()));

        // Right-click outside the selection selects only that row, never
        // navigates/plays; menu items == local track row contract.
        const std::vector<std::wstring> before_q = f.queue_paths();
        const int before_cur = app.queue_.current_index();
        qa_rclick(mw, row_point(mw, 6));
        const std::string desc = describe_menu(g_menu);
        const bool row6_liked =
            app.visible_track(6) && app.is_track_liked(*app.visible_track(6));
        qc("A.local_rclick_outside_selects_row_and_menu",
           mw.track_list_.selected_rows() == std::vector<int>{ 6 } &&
               f.queue_paths() == before_q && app.queue_.current_index() == before_cur &&
               app.view_mode() == ViewMode::AllTracks && menu_no_grey(g_menu) &&
               desc == local_track_menu_expected(row6_liked, true, false),
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()) + " menu=" + desc);
        f.paint("A.local_rclick_png", L"a_local_rclick.png");

        // Right-click inside the selection keeps it; context Play plays the
        // selection only (same helper as double-click/Enter).
        qa_click(mw, row_point(mw, 1), false, false);
        qa_click(mw, row_point(mw, 4), true, false);
        qa_rclick(mw, row_point(mw, 4), L"Play");
        const auto qp_ctx = f.queue_paths();
        qc("A.local_rclick_selection_context_play",
           qp_ctx.size() == 2 && qp_ctx == qp && app.queue_.current_index() == 1 &&
               mw.track_list_.selected_rows() == std::vector<int>({ 1, 4 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // Liked labels derive from live state.
        const int liked_row = app.find_visible_row_by_path(app.saved_playlists()[0].tracks[0].path);
        if (liked_row >= 0) {
            qa_rclick(mw, row_point(mw, liked_row));
            const std::string liked_desc = describe_menu(g_menu);
            qc("A.local_menu_liked_label_dynamic",
               liked_desc == local_track_menu_expected(true, true, false),
               "menu=" + liked_desc);
        } else {
            qc("A.local_menu_liked_label_dynamic", false, "liked row not visible");
        }
        // Row 1 is unliked; right-click with empty queue + not radio hides Play Next.
        app.clear_queue();
        mw.layout();
        qa_rclick(mw, row_point(mw, 1));
        const std::string no_next_desc = describe_menu(g_menu);
        qc("A.local_menu_play_next_hidden_no_queue",
           no_next_desc == local_track_menu_expected(false, false, false) &&
               !menu_has(g_menu, L"Play Next"),
           "menu=" + no_next_desc);

        // Local saved playlist view: whole playlist current = clicked.
        const int road = f.playlist_index(L"Road Trip 2025");
        qc("A.local_playlist_open_sidebar",
           click_sidebar(mw, [](const SidebarHit& h) {
               return h.kind == SidebarHit::Playlist && h.playlist == 1; // Road Trip 2025
           }) && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("A.local_playlist_png", L"a_local_playlist.png");

        const std::wstring pl0 = app.visible_track(0) ? app.visible_track(0)->path : L"";
        const std::wstring pl1 = app.visible_track(1) ? app.visible_track(1)->path : L"";
        const std::wstring pl2 = app.visible_track(2) ? app.visible_track(2)->path : L"";
        qc("A.local_playlist_click_selects_only",
           (qa_click(mw, row_point(mw, 1), false, false),
            mw.track_list_.selected_rows() == std::vector<int>{ 1 } && app.queue_.empty()),
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()));
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.local_playlist_dblclick_whole_playlist",
           app.queue_.size() == 3 && f.queue_paths() == std::vector<std::wstring>({ pl0, pl1, pl2 }) &&
               app.queue_.current_index() == 1 &&
               app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               app.queue_origin_title() == L"Road Trip 2025",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " header=" +
               to_utf8(app.queue_header_title()));
        f.paint("A.local_playlist_playing_png", L"a_local_playlist_playing.png");

        // Multi-selection inside playlist -> selected only.
        qa_click(mw, row_point(mw, 0), false, false);
        qa_click(mw, row_point(mw, 2), true, false);
        qa_dblclick(mw, row_point(mw, 2));
        const auto qp_pl_multi = f.queue_paths();
        qc("A.local_playlist_multi_queues_selected_only",
           qp_pl_multi == std::vector<std::wstring>({ pl0, pl2 }) &&
               app.queue_.current_index() == 1 &&
               mw.track_list_.selected_rows() == std::vector<int>({ 0, 2 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // Single row context Play / Enter also queue the whole playlist.
        qa_click(mw, row_point(mw, 1), false, false);
        qa_rclick(mw, row_point(mw, 1), L"Play");
        qc("A.local_playlist_context_play_whole",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
               f.queue_paths() == std::vector<std::wstring>({ pl0, pl1, pl2 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Menu inside editable saved playlist has Remove from Playlist last.
        qa_rclick(mw, row_point(mw, 1));
        const std::string pl_desc = describe_menu(g_menu);
        qc("A.local_playlist_menu_remove_last",
           pl_desc == local_track_menu_expected(false, true, true),
           "menu=" + pl_desc);
        mw.playlist_active_ = false;
        mw.search_focused_ = false;
        qa_click(mw, row_point(mw, 0), false, false);
        mw.on_key_down(VK_RETURN);
        qc("A.local_playlist_enter_whole",
           app.queue_.size() == 3 && app.queue_.current_index() == 0,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
    }
}

void run_b_local()
{
    // ---- B1: local saved playlist playback --------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        if (!click_sidebar(mw, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
            })) {
            qc("B.local_open_playlist", false, "sidebar playlist row not found");
            return;
        }
        mw.layout();
        const Track expected =
            (app.row_count() > 1 && app.visible_track(1)) ? *app.visible_track(1) : Track{};
        f.set_player_state(PlayerState::Playing, 30.0, expected.duration_sec);
        qa_dblclick(mw, row_point(mw, 1));

        const TransportState st = app.transport_state();
        const TrayPanelState tp = app.tray_panel_state();
        const bool current_ok = app.queue_.current() &&
                                app.queue_.current()->path == expected.path;
        qc("B.local_queue_state",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 && current_ok &&
               app.queue_count() == 3 && app.queue_current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        qc("B.local_playing_row_model",
           app.view_mode() == ViewMode::SavedPlaylist && app.current_row() == 1 &&
               app.row_is_current(1) && !app.row_is_current(0) &&
               mw.painted_current_row_ == 1 && mw.painted_playing_,
           "current_row=" + std::to_string(app.current_row()) +
               " painted=" + std::to_string(mw.painted_current_row_) + " playing=" +
               std::to_string(mw.painted_playing_));
        qc("B.local_transport_now_playing",
           st.has_track && st.has_queue && st.player_state == PlayerState::Playing &&
               st.now_title == expected.title && st.now_artist == expected.artist &&
               st.now_album == expected.album && !st.live && !st.now_liked,
           "title=" + to_utf8(st.now_title) + " artist=" + to_utf8(st.now_artist) +
               " album=" + to_utf8(st.now_album));
        qc("B.local_tray_snapshot_playing",
           tp.has_track && tp.title == expected.title && tp.artist == expected.artist &&
               tp.player_state == PlayerState::Playing && tp.status_label == L"Playing" &&
               tp.status_kind == 1 && tp.has_origin &&
               tp.origin_text == L"From: Road Trip 2025" && !tp.live && !tp.liked &&
               tp.can_play && tp.can_prev && tp.can_next && tp.duration_sec > 0.0,
           "tray_title=" + to_utf8(tp.title) + " tray_artist=" + to_utf8(tp.artist) +
               " origin=" + to_utf8(tp.origin_text) + " status=" + to_utf8(tp.status_label));
        qc("B.local_queue_header_origin",
           app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               mw.playlist_.queue_title_ == L"Queue \u00B7 Road Trip 2025",
           "header=" + to_utf8(app.queue_header_title()) + " sidebar_title=" +
               to_utf8(mw.playlist_.queue_title_));
        // UI §2 (F1'): the sidebar marker is the LEFT EQ bars (3 accent bars
        // in the row's leading tile/glyph slot) for the playing source and
        // the queue origin; nothing is painted at the old right-edge speaker
        // zone. Positive control: the row's label still has ink.
        const COLORREF accent = app.theme_.accent;
        const int origin_row =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe origin_probe =
            sidebar_marker_probe(mw, origin_row, accent);
        const RECT row_rect = origin_row >= 0
            ? mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].rect : RECT{};
        const int dpi = mw.dpi_;
        const RECT label_probe{ row_rect.left + MulDiv(62, dpi, 96),
                                row_rect.top + MulDiv(8, dpi, 96),
                                row_rect.right - MulDiv(66, dpi, 96),
                                row_rect.bottom - MulDiv(8, dpi, 96) };
        const int label_ink = label_probe.right > label_probe.left
                                  ? qa_ink_in_rect(mw, label_probe) : -1;
        qc("B.local_origin_left_bars_row",
           origin_row >= 0 && mw.sidebar_.has_queue_origin_ &&
               mw.sidebar_.queue_origin_.kind == SidebarSelection::Playlist &&
               mw.sidebar_.queue_origin_.playlist == static_cast<size_t>(road) &&
               origin_probe.present && label_ink > 0,
           "origin_row=" + std::to_string(origin_row) + " slot_accent=" +
               std::to_string(origin_probe.slot_accent) + " right_accent=" +
               std::to_string(origin_probe.right_accent) + " label_ink=" +
               std::to_string(label_ink));
        // Playing-source row (folder root holding the current track) carries
        // the same left bars; a non-marked row (All Tracks) shows no bars.
        // The root row sits below the fold at 1120x720, so scroll it into
        // the viewport first and restore the top afterwards.
        const int saved_first_row = mw.sidebar_.first_row_;
        mw.sidebar_.scroll_rows(100);
        const int root_row = sidebar_row_of_type(mw, SR_RootRow);
        const SidebarMarkerProbe root_probe = sidebar_marker_probe(mw, root_row, accent);
        mw.sidebar_.scroll_rows(-100);
        mw.sidebar_.scroll_rows(saved_first_row - mw.sidebar_.first_row_);
        const int all_row = sidebar_row_of_type(mw, SR_AllTracks);
        qc("B.local_playing_source_marker",
           mw.sidebar_.playing_source_.kind == SidebarSelection::Root &&
               mw.sidebar_.playing_source_.root == 0 && root_row >= 0 && root_probe.present,
           "playing_source_kind=" +
               std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)) +
               " root_row=" + std::to_string(root_row) + " root_slot_accent=" +
               std::to_string(root_probe.slot_accent) + " root_right_accent=" +
               std::to_string(root_probe.right_accent));
        qc("B.local_non_marked_row_no_bars",
           all_row >= 0 && sidebar_marker_absent(mw, all_row, accent),
           "all_row=" + std::to_string(all_row));
        std::printf("QA_NOTE B sidebar marker: LEFT EQ bars on the playing-source "
                    "and queue-origin rows; the right-edge speaker glyph is removed "
                    "(UI §2)\n");
        f.paint("B.local_playing_png", L"b_local_playing.png");

        // Sidebar at its current minimum (300 logical): left bars stay in the
        // leading slot, the label still rasterizes and the right-edge zone
        // stays free of accent ink (no overlap, nothing clipped).
        {
            const int saved_sidebar_w = mw.sidebar_w_logical_;
            mw.sidebar_w_logical_ = 300;
            mw.layout();
            const int narrow_origin =
                sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
            const SidebarMarkerProbe np = sidebar_marker_probe(mw, narrow_origin, accent);
            const RECT nr = narrow_origin >= 0
                ? mw.sidebar_.visible_rows_[static_cast<size_t>(narrow_origin)].rect : RECT{};
            const RECT nlabel{ nr.left + MulDiv(62, dpi, 96), nr.top + MulDiv(8, dpi, 96),
                               nr.right - MulDiv(66, dpi, 96),
                               nr.bottom - MulDiv(8, dpi, 96) };
            const int nlabel_ink = nlabel.right > nlabel.left ? qa_ink_in_rect(mw, nlabel) : -1;
            const int narrow_width = static_cast<int>(mw.rc_sidebar_.right - mw.rc_sidebar_.left);
            f.paint("B.local_narrow_sidebar_png", L"b_local_playing_narrow_sidebar.png");
            qc("B.local_narrow_sidebar_left_bars_no_overlap",
               narrow_width == mw.s(300) && narrow_origin >= 0 && np.present &&
                   nlabel_ink > 0 && np.right_accent == 0,
               "sidebar_w=" + std::to_string(narrow_width) + " slot_accent=" +
                   std::to_string(np.slot_accent) + " right_accent=" +
                   std::to_string(np.right_accent) + " label_ink=" +
                   std::to_string(nlabel_ink));
            // Animation: a different playing phase changes the bars' pixels
            // (heights), same slot; still no right-edge accent ink.
            const int before_accent = np.slot_accent;
            const int saved_phase = mw.playing_phase_;
            mw.playing_phase_ = saved_phase + 2;
            const SidebarMarkerProbe np2 = sidebar_marker_probe(mw, narrow_origin, accent);
            qc("B.local_marker_static_phase",
               np2.present && np2.slot_accent == before_accent,
               "phase0_accent=" + std::to_string(before_accent) + " phase2_accent=" +
                   std::to_string(np2.slot_accent));
            mw.playing_phase_ = saved_phase;
            mw.sidebar_w_logical_ = saved_sidebar_w;
            mw.layout();
        }

        // Paused: bars stay (frozen phase = same pixels across repaints),
        // header/origin model and playing-source marker survive.
        f.set_player_state(PlayerState::Paused, 30.0, expected.duration_sec);
        mw.on_playback_changed();
        const TransportState stp = app.transport_state();
        const TrayPanelState tpp = app.tray_panel_state();
        const int paused_origin =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe pp1 = sidebar_marker_probe(mw, paused_origin, accent);
        const SidebarMarkerProbe pp2 = sidebar_marker_probe(mw, paused_origin, accent);
        qc("B.local_paused_markers_survive",
           app.queue_.current_index() == 1 && stp.player_state == PlayerState::Paused &&
               app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               paused_origin >= 0 && pp1.present && pp2.slot_accent == pp1.slot_accent &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::Root &&
               tpp.status_label == L"Paused" && tpp.status_kind == 0 &&
               tpp.player_state == PlayerState::Paused,
           "tray_status=" + to_utf8(tpp.status_label) + " header=" +
               to_utf8(app.queue_header_title()) + " paused_slot_accent=" +
               std::to_string(pp1.slot_accent) + " right_accent=" +
               std::to_string(pp1.right_accent));
        f.paint("B.local_paused_png", L"b_local_paused.png");

        // Collapsed PLAYLISTS section: origin model resolves to the section
        // header, which carries the same left bars (+28..+46) with the label
        // shifted to +48; nothing at the right edge.
        if (click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::PlaylistsHeader;
            })) {
            const bool collapsed = !mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            const int hdr = sidebar_origin_click_row(mw, SR_SectionPlaylists);
            const RECT hdr_rect = hdr >= 0
                ? mw.sidebar_.visible_rows_[static_cast<size_t>(hdr)].rect : RECT{};
            const RECT hlabel{ hdr_rect.left + MulDiv(48, dpi, 96),
                               hdr_rect.top + MulDiv(8, dpi, 96),
                               hdr_rect.left + MulDiv(130, dpi, 96),
                               hdr_rect.bottom - MulDiv(8, dpi, 96) };
            const int hlabel_ink = hlabel.right > hlabel.left ? qa_ink_in_rect(mw, hlabel) : -1;
            const SidebarMarkerProbe hp = sidebar_marker_probe(mw, hdr, accent);
            qc("B.origin_left_bars_collapsed_section_header",
               collapsed && hdr >= 0 && app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
                   hp.present && hlabel_ink > 0,
               "collapsed=" + std::to_string(collapsed) + " hdr_row=" + std::to_string(hdr) +
                   " slot_accent=" + std::to_string(hp.slot_accent) + " right_accent=" +
                   std::to_string(hp.right_accent) + " label_ink=" + std::to_string(hlabel_ink));
        } else {
            qc("B.origin_left_bars_collapsed_section_header", false, "header click failed");
        }
        // Expand back: origin row model restored with the left bars again.
        click_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::PlaylistsHeader;
        });
        const int restored_origin =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe rp = sidebar_marker_probe(mw, restored_origin, accent);
        qc("B.origin_left_bars_row_after_expand",
           restored_origin >= 0 && rp.present,
           "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Playlists)) +
               " slot_accent=" + std::to_string(rp.slot_accent) + " right_accent=" +
               std::to_string(rp.right_accent));

        // Tab switch (paused): header/origin survive; Local restores view.
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        click_tab(f, 2);
        const bool yt_ok = mw.sidebar_.tab() == SidebarTab::YouTube &&
                           app.view_mode() == ViewMode::YouTubePlaylist;
        const std::wstring header_on_yt = app.queue_header_title();
        const PlayerState state_on_yt = app.player_state();
        click_tab(f, 0);
        const bool local_back = mw.sidebar_.tab() == SidebarTab::Local &&
                                app.view_mode() == ViewMode::SavedPlaylist &&
                                app.active_saved_playlist() == road;
        qc("B.tab_switch_keeps_origin_queue_paused_state",
           yt_ok && local_back &&
               header_on_yt == L"Queue \u00B7 Road Trip 2025" &&
               header_on_yt == app.queue_header_title() && f.queue_paths() == q_before &&
               app.queue_.current_index() == cur_before &&
               player_state_is(app, PlayerState::Paused) && state_on_yt == PlayerState::Paused &&
               sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true) >= 0,
           "yt=" + std::to_string(yt_ok) + " local_back=" + std::to_string(local_back) +
               " header=" + to_utf8(header_on_yt));
        f.paint("B.local_tab_back_png", L"b_local_tab_back.png");
    }

    // ---- B2: folder origin + collapsed MUSIC FOLDERS header ---------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        f.set_player_state(PlayerState::Playing, 0.0, 100.0);
        const POINT root_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        bool ok = root_pt.x >= 0;
        if (ok) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(root_pt);
            mw.on_mouse_up(root_pt);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(root_pt);
            mw.mouse_button_state_ = 0;
        }
        const std::wstring leaf = path_display_name(L"C:\\__lm_render__\\music");
        qc("B.folder_origin_header_and_row",
           ok && app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_header_title() == L"Queue \u00B7 " + leaf &&
               sidebar_origin_click_row(mw, SR_RootRow) >= 0 &&
               mw.sidebar_.queue_origin_.kind == SidebarSelection::Root,
           "header=" + to_utf8(app.queue_header_title()) + " rows=" +
               std::to_string(app.queue_.size()));
        if (click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FoldersHeader;
            })) {
            qc("B.folder_origin_collapsed_section_header",
               !mw.sidebar_.is_section_expanded(SidebarSection::Folders) &&
                   sidebar_origin_click_row(mw, SR_SectionFolders) >= 0 &&
                   app.queue_header_title() == L"Queue \u00B7 " + leaf,
               "origin_row=" + std::to_string(mw.sidebar_.queue_origin_row()));
        } else {
            qc("B.folder_origin_collapsed_section_header", false, "folders header click failed");
        }
    }
}

} // namespace qaux
