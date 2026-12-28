#include "qa_ux_common.h"

namespace qaux {

void run_a_youtube()
{
    // ---- A3: YouTube song search / playlist search / saved playlist ------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;

        // YouTube song search rows.
        f.setup_youtube_song_search();
        const size_t yt_rows = app.row_count();
        const size_t saved_before = app.youtube_playlists().size();
        mw.layout();
        const std::wstring ys1 =
            app.visible_track(1) ? app.visible_track(1)->path : L"";
        qa_click(mw, row_point(mw, 1), false, false);
        qc("A.yt_song_click_selects_only",
           yt_rows == 3 && mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               app.queue_.empty() && app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_search_songs(),
           "rows=" + std::to_string(yt_rows));
        f.paint("A.yt_song_search_png", L"a_yt_song_search.png");
        qa_rclick(mw, row_point(mw, 1));
        const std::string ys_menu = describe_menu(g_menu);
        qc("A.yt_song_rclick_menu",
           ys_menu == yt_song_menu_expected(false, false, false) && menu_no_grey(g_menu),
           "menu=" + ys_menu);
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.yt_song_dblclick_queues_only_that_song",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == ys1 &&
               app.youtube_playlists().size() == saved_before &&
               app.queue_header_title() == L"Queue \u00B7 YouTube: synthwave",
           "queue=" + std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));

        // Multi-selection in YouTube song search queues selected only.
        qa_click(mw, row_point(mw, 0), false, false);
        qa_click(mw, row_point(mw, 2), true, false);
        const std::wstring ys0 = app.visible_track(0) ? app.visible_track(0)->path : L"";
        const std::wstring ys2 = app.visible_track(2) ? app.visible_track(2)->path : L"";
        qa_dblclick(mw, row_point(mw, 2));
        qc("A.yt_song_multi_queues_selected_only",
           f.queue_paths() == std::vector<std::wstring>({ ys0, ys2 }) &&
               app.queue_.current_index() == 1 &&
               app.youtube_playlists().size() == saved_before &&
               mw.track_list_.selected_rows() == std::vector<int>({ 0, 2 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        qa_rclick(mw, row_point(mw, 2), L"Play");
        qc("A.yt_song_context_play_selection",
           f.queue_paths() == std::vector<std::wstring>({ ys0, ys2 }) &&
               app.queue_.current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // YouTube playlist search rows.
        f.setup_youtube_playlist_search();
        const size_t ytp_rows = app.row_count();
        mw.layout();
        const size_t pls_before = app.youtube_playlists().size();
        const std::vector<std::wstring> q_pls_before = f.queue_paths();
        const int q_pls_cur_before = app.queue_.current_index();
        qc("A.yt_playlist_search_view",
           ytp_rows == 2 && app.view_mode() == ViewMode::YouTubeSearch &&
               !app.youtube_search_songs(),
           "rows=" + std::to_string(ytp_rows));
        f.paint("A.yt_playlist_search_png", L"a_yt_playlist_search.png");
        qa_click(mw, row_point(mw, 1), false, false);
        qc("A.yt_playlist_search_click_selects_only",
           mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.view_mode() == ViewMode::YouTubeSearch,
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()) + " queue=" +
               std::to_string(app.queue_.size()));
        qa_rclick(mw, row_point(mw, 1));
        const std::string pls_menu = describe_menu(g_menu);
        qc("A.yt_playlist_search_unsaved_rclick_menu",
           pls_menu == "Play | Add to Queue | Save Playlist / Share > (Copy Link)" &&
               menu_no_grey(g_menu) && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_playlists().size() == pls_before,
           "menu=" + pls_menu + " view=" + std::to_string(static_cast<int>(app.view_mode())));
        qa_rclick(mw, row_point(mw, 0));
        const std::string pls_saved_menu = describe_menu(g_menu);
        qc("A.yt_playlist_search_saved_rclick_menu_no_save",
           pls_saved_menu == "Play | Add to Queue / Share > (Copy Link)" &&
               !menu_has(g_menu, L"Save Playlist") && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.view_mode() == ViewMode::YouTubeSearch,
           "menu=" + pls_saved_menu + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()));

        // Double-click on the saved playlist result opens the saved playlist
        // view (no preview, nothing saved, nothing played).
        qa_dblclick(mw, row_point(mw, 0));
        qc("A.yt_playlist_search_saved_dblclick_opens_saved",
           app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == f.yt_index(L"PLsaved0001") &&
               !app.youtube_preview_active() && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.youtube_playlists().size() == pls_before,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " preview=" +
               std::to_string(app.youtube_preview_active()) + " queue_paths_same=" +
               std::to_string(f.queue_paths() == q_pls_before) + " queue=" +
               std::to_string(app.queue_.size()) + " pls=" +
               std::to_string(app.youtube_playlists().size()));

        // Unsaved playlist result: simulated import completion opens the
        // temporary preview, never saves, never queues/plays.
        f.setup_youtube_playlist_search();
        mw.layout();
        f.simulate_unsaved_playlist_preview();
        mw.layout();
        f.paint("A.yt_preview_png", L"a_yt_preview.png");
        qc("A.yt_playlist_search_unsaved_preview",
           app.view_mode() == ViewMode::YouTubePlaylist && app.youtube_preview_active() &&
               app.active_youtube_playlist() < 0 &&
               app.youtube_preview_playlist().title == L"Unsaveable Mix" &&
               app.row_count() == 2 && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.youtube_playlists().size() == pls_before &&
               mw.playlist_.header_action_label_ == L"Save Playlist" &&
               mw.playlist_.header_action_rect().right > mw.playlist_.header_action_rect().left,
           "preview=" + std::to_string(app.youtube_preview_active()) + " rows=" +
               std::to_string(app.row_count()) + " saved=" +
               std::to_string(app.youtube_playlists().size()) + " queue_paths_same=" +
               std::to_string(f.queue_paths() == q_pls_before) + " save_label=" +
               to_utf8(mw.playlist_.header_action_label_) + " save_rect=" +
               std::to_string(mw.playlist_.header_action_rect().right >
                              mw.playlist_.header_action_rect().left));

        // Saved YouTube playlist view (via sidebar click).
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        const int synth_idx = f2.yt_index(L"PLsaved0001");
        // Switch to the YouTube tab first.
        const POINT tab_yt = find_sidebar(mw2, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabYouTube;
        });
        if (tab_yt.x >= 0)
            qa_click(mw2, tab_yt, false, false);
        const int liked_idx = f2.yt_index(kYouTubeLikedPlaylistId);
        qc("A.yt_sidebar_tab_first_visit",
           mw2.sidebar_.tab() == SidebarTab::YouTube &&
               app2.view_mode() == ViewMode::YouTubePlaylist &&
               app2.active_youtube_playlist() == liked_idx && app2.row_count() == 2 &&
               app2.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app2.view_mode())) + " active=" +
               std::to_string(app2.active_youtube_playlist()) + " rows=" +
               std::to_string(app2.row_count()));
        f2.paint("A.yt_tab_default_png", L"a_yt_tab_default.png");

        const POINT ytrow2 = find_sidebar(mw2, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth_idx;
        });
        qc("A.yt_sidebar_playlist_click_opens",
           ytrow2.x >= 0 && (qa_click(mw2, ytrow2, false, false), true) &&
               app2.view_mode() == ViewMode::YouTubePlaylist &&
               app2.active_youtube_playlist() == synth_idx && app2.row_count() == 3 &&
               !app2.youtube_preview_active() && app2.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app2.view_mode())) + " rows=" +
               std::to_string(app2.row_count()));
        f2.paint("A.yt_saved_playlist_png", L"a_yt_saved_playlist.png");

        const std::wstring yt_e0 =
            app2.visible_track(0) ? app2.visible_track(0)->path : L"";
        const std::wstring yt_e1 =
            app2.visible_track(1) ? app2.visible_track(1)->path : L"";
        const std::wstring yt_e2 =
            app2.visible_track(2) ? app2.visible_track(2)->path : L"";
        qa_click(mw2, row_point(mw2, 1), false, false);
        qc("A.yt_saved_playlist_click_selects_only",
           mw2.track_list_.selected_rows() == std::vector<int>{ 1 } && app2.queue_.empty(),
           "sel=" + std::to_string(mw2.track_list_.selected_rows().size()));
        qa_dblclick(mw2, row_point(mw2, 1));
        qc("A.yt_saved_playlist_dblclick_whole_playlist",
           app2.queue_.size() == 3 &&
               f2.queue_paths() == std::vector<std::wstring>({ yt_e0, yt_e1, yt_e2 }) &&
               app2.queue_.current_index() == 1 &&
               app2.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
           "queue=" + std::to_string(app2.queue_.size()) + " cur=" +
               std::to_string(app2.queue_.current_index()) + " header=" +
               to_utf8(app2.queue_header_title()));
        f2.paint("A.yt_saved_playlist_playing_png", L"a_yt_saved_playing.png");
        qa_click(mw2, row_point(mw2, 0), false, false);
        qa_click(mw2, row_point(mw2, 2), true, false);
        qa_dblclick(mw2, row_point(mw2, 2));
        qc("A.yt_saved_playlist_multi_selected_only",
           f2.queue_paths() == std::vector<std::wstring>({ yt_e0, yt_e2 }) &&
               app2.queue_.current_index() == 1 &&
               mw2.track_list_.selected_rows() == std::vector<int>({ 0, 2 }),
           "queue=" + std::to_string(app2.queue_.size()) + " cur=" +
               std::to_string(app2.queue_.current_index()));
        qa_rclick(mw2, row_point(mw2, 1));
        const std::string yt_pl_row_menu = describe_menu(g_menu);
        qc("A.yt_saved_playlist_row_rclick_menu",
           yt_pl_row_menu == yt_song_menu_expected(false, true, true) && menu_no_grey(g_menu),
           "menu=" + yt_pl_row_menu);

        // Sidebar YouTube playlist rows: right-click menus + double-click play.
        Fixture f3;
        App& app3 = f3.app;
        MainWindow& mw3 = f3.mw;
        const POINT tab_yt3 = find_sidebar(mw3, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabYouTube;
        });
        if (tab_yt3.x >= 0)
            qa_click(mw3, tab_yt3, false, false);
        const int synth3 = f3.yt_index(L"PLsaved0001");
        const int local3 = f3.yt_index(L"local_qa1");
        const int liked3 = f3.yt_index(kYouTubeLikedPlaylistId);
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == synth3;
            });
            qa_rclick(mw3, p);
            const std::string d = describe_menu(g_menu);
            qc("A.yt_sidebar_saved_rclick_menu",
               p.x >= 0 && d == yt_playlist_menu_expected(0) && menu_no_grey(g_menu) &&
                   app3.queue_.empty(),
               "menu=" + d);
        }
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == local3;
            });
            qa_rclick(mw3, p);
            const std::string d = describe_menu(g_menu);
            qc("A.yt_sidebar_local_rclick_menu",
               p.x >= 0 && d == yt_playlist_menu_expected(1), "menu=" + d);
        }
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == liked3;
            });
            qa_rclick(mw3, p);
            const std::string d = describe_menu(g_menu);
            qc("A.yt_sidebar_liked_rclick_menu",
               p.x >= 0 && d == yt_playlist_menu_expected(2), "menu=" + d);
        }
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == synth3;
            });
            const bool ok = p.x >= 0;
            if (ok) {
                mw3.mouse_button_state_ = MK_LBUTTON;
                mw3.on_mouse_down(p);
                mw3.on_mouse_up(p);
                mw3.mouse_button_state_ = 0;
                mw3.mouse_button_state_ = MK_LBUTTON;
                mw3.on_mouse_dblclk(p);
                mw3.mouse_button_state_ = 0;
            }
            qc("A.yt_sidebar_playlist_dblclick_plays_from_start",
               ok && app3.queue_.size() == 3 && app3.queue_.current_index() == 0 &&
                   app3.view_mode() == ViewMode::YouTubePlaylist &&
                   app3.active_youtube_playlist() == synth3 &&
                   app3.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
               "queue=" + std::to_string(app3.queue_.size()) + " header=" +
                   to_utf8(app3.queue_header_title()));
        }
    }
}

void run_b_youtube()
{
    // ---- B3: YouTube playlist origin + collapsed parents -----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        // Open YouTube tab first (default = Liked Songs playlist).
        click_tab(f, 2);
        const int synth_idx = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth_idx;
        });
        if (ytrow.x < 0)
            qc("B.yt_open_playlist", false, "sidebar yt row not found");
        if (ytrow.x >= 0) {
            qa_click(mw, ytrow, false, false);
            f.set_player_state(PlayerState::Playing, 10.0, 200.0);
            qa_dblclick(mw, row_point(mw, 1));
            const Track expected = yt_track(kYtB2, L"Neon Synth Two", L"Synth Wave", 200.0,
                                            L"Synth Mix 2025");
            const TransportState st = app.transport_state();
            const TrayPanelState tp = app.tray_panel_state();
            qc("B.yt_queue_and_header_origin",
               app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
                   app.queue_.current() &&
                   app.queue_.current()->path == expected.path &&
                   app.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " header=" +
                   to_utf8(app.queue_header_title()));
            const int yt_origin_row = mw.sidebar_.queue_origin_row();
            const bool yt_origin_model =
                yt_origin_row >= 0 &&
                static_cast<int>(
                    mw.sidebar_.visible_rows_[static_cast<size_t>(yt_origin_row)].type) ==
                    SR_YouTubePlaylistRow &&
                mw.sidebar_.visible_rows_[static_cast<size_t>(yt_origin_row)].youtube ==
                    static_cast<size_t>(synth_idx);
            const SidebarMarkerProbe yp =
                sidebar_marker_probe(mw, yt_origin_row, app.theme_.accent);
            qc("B.yt_origin_left_bars_row",
               yt_origin_model && yp.present,
               "origin_row=" + std::to_string(yt_origin_row) +
                   " kind=" + std::to_string(static_cast<int>(mw.sidebar_.queue_origin_.kind)) +
                   " slot_accent=" + std::to_string(yp.slot_accent) + " right_accent=" +
                   std::to_string(yp.right_accent));
            qc("B.yt_playing_source_sidebar_marker",
               mw.sidebar_.playing_source_.kind == SidebarSelection::YouTubePlaylist &&
                   mw.sidebar_.playing_source_.youtube == static_cast<size_t>(synth_idx),
               "src_kind=" +
                   std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)));
            qc("B.yt_transport_and_tray_strings",
               st.has_track && st.now_title == L"Neon Synth Two" &&
                   st.now_artist == L"Synth Wave" && st.info_line.empty() && !st.live &&
                   tp.title == L"Neon Synth Two" && tp.artist == L"Synth Wave" &&
                   tp.origin_text == L"From: Synth Mix 2025" && tp.status_label == L"Playing",
               "title=" + to_utf8(st.now_title) + " artist=" + to_utf8(st.now_artist) +
                   " info=" + to_utf8(st.info_line) + " tray_origin=" +
                   to_utf8(tp.origin_text));
            qc("B.yt_queue_hides_format_and_album_columns",
               mw.queue_all_youtube_ &&
                   (mw.playlist_.columns_mask() &
                    ((1u << PlaylistSidebar::FCOL_FORMAT) | (1u << PlaylistSidebar::FCOL_ALBUM))) == 0,
               "all_yt=" + std::to_string(mw.queue_all_youtube_) +
                   " mask=" + std::to_string(mw.playlist_.columns_mask()));
            f.paint("B.yt_playing_png", L"b_yt_playing.png");

            // Collapse MY YOUTUBE -> origin marks the section header.
            click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubeHeader;
            });
            const int ythdr = sidebar_origin_click_row(mw, SR_SectionYouTube);
            const SidebarMarkerProbe yhp =
                sidebar_marker_probe(mw, ythdr, app.theme_.accent);
            qc("B.yt_origin_collapsed_my_youtube_header",
               !mw.sidebar_.is_section_expanded(SidebarSection::MyYouTube) && ythdr >= 0 &&
                   yhp.present && app.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
               "origin_row=" + std::to_string(mw.sidebar_.queue_origin_row()) +
                   " slot_accent=" + std::to_string(yhp.slot_accent) + " right_accent=" +
                   std::to_string(yhp.right_accent));
            click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubeHeader;
            });
        }

        // FAVS playlist origin inside collapsed LIGHTMUSIC FAVS (collapsed by
        // default): the origin model resolves to the section header while the
        // row is hidden, and no speaker glyph is painted there (UI §2).
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        click_tab(f2, 2);
        const int fav_idx = f2.yt_index(L"local_mtv2000");
        app2.open_youtube_playlist(fav_idx);
        mw2.layout();
        f2.set_player_state(PlayerState::Playing, 0.0, 190.0);
        qa_dblclick(mw2, row_point(mw2, 1));
        const bool fav_collapsed = !mw2.sidebar_.is_section_expanded(SidebarSection::Favs);
        const int hdr_row = sidebar_origin_click_row(mw2, SR_SectionFavs);
        const SidebarMarkerProbe fhp =
            sidebar_marker_probe(mw2, hdr_row, app2.theme_.accent);
        qc("B.yt_favs_origin_collapsed_section_header",
           fav_collapsed && app2.queue_.size() == 2 && app2.queue_.current_index() == 1 &&
               mw2.sidebar_.has_queue_origin_ && hdr_row >= 0 && fhp.present &&
               app2.queue_header_title() == L"Queue \u00B7 MTV 2000 Hits",
           "collapsed=" + std::to_string(fav_collapsed) + " origin_row=" +
               std::to_string(mw2.sidebar_.queue_origin_row()) + " slot_accent=" +
               std::to_string(fhp.slot_accent) + " right_accent=" +
               std::to_string(fhp.right_accent) + " header=" +
               to_utf8(app2.queue_header_title()));
        // Expand All via the FAVS header menu -> origin row becomes the row,
        // carrying the same left bars (never at the right edge).
        const POINT favs_hdr = find_sidebar(mw2, [](const SidebarHit& h) {
            return h.kind == SidebarHit::FavsHeader;
        });
        qa_rclick(mw2, favs_hdr, L"Expand All");
        const int direct_row = mw2.sidebar_.queue_origin_row();
        const SidebarMarkerProbe frp =
            sidebar_marker_probe(mw2, direct_row, app2.theme_.accent);
        qc("B.yt_favs_origin_expanded_row",
           direct_row >= 0 &&
               static_cast<int>(
                   mw2.sidebar_.visible_rows_[static_cast<size_t>(direct_row)].type) ==
                   SR_YouTubePlaylistRow &&
               mw2.sidebar_.visible_rows_[static_cast<size_t>(direct_row)].youtube ==
                   static_cast<size_t>(fav_idx) &&
               frp.present,
           "origin_row=" + std::to_string(direct_row) + " slot_accent=" +
               std::to_string(frp.slot_accent) + " right_accent=" +
               std::to_string(frp.right_accent));
    }
}

} // namespace qaux
