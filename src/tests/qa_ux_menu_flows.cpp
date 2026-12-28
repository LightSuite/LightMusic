#include "qa_ux_common.h"

namespace qaux {

void run_b_chrome()
{
    // ---- B7: Options gear moved out of the caption into the header row (F4)
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto overlap = [](const RECT& a, const RECT& b) {
            return a.right > a.left && a.bottom > a.top && b.right > b.left && b.bottom > b.top &&
                   a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
        };
        auto describe = [&](const RECT& r) {
            return "(" + std::to_string(r.left) + "," + std::to_string(r.top) + "," +
                   std::to_string(r.right) + "," + std::to_string(r.bottom) + ")";
        };
        const int W = mw.client_w_;
        const int H = mw.client_h_;
        mw.layout();
        const RECT lib_gear = mw.rc_options_;
        const bool lib_in_toolbar =
            lib_gear.right > lib_gear.left &&
            lib_gear.left >= mw.rc_toolbar_.left && lib_gear.right <= mw.rc_toolbar_.right &&
            lib_gear.top >= mw.rc_toolbar_.top && lib_gear.bottom <= mw.rc_toolbar_.bottom;
        const bool lib_at_right =
            lib_gear.right <= W - mw.s(16) + 1 && lib_gear.right >= W - mw.s(24);
        const bool lib_not_caption = !overlap(lib_gear, mw.rc_caption_);
        const bool lib_no_search_overlap = !overlap(lib_gear, mw.rc_search_);
        const bool lib_no_controls =
            !overlap(lib_gear, mw.rc_caption_min_) && !overlap(lib_gear, mw.rc_caption_max_) &&
            !overlap(lib_gear, mw.rc_caption_close_) &&
            !overlap(lib_gear, mw.rc_caption_mode_) && !overlap(lib_gear, mw.rc_chip_);
        const POINT gc = rect_center(lib_gear);
        const bool lib_control = mw.control_at(gc) == MainWindow::ID_OPTIONS &&
                                 mw.cursor_for_point(gc) == IDC_HAND &&
                                 mw.caption_button_at(gc) == 0;
        qc("B.gear_library_toolbar_far_right",
           lib_in_toolbar && lib_at_right && lib_not_caption && lib_no_search_overlap &&
               lib_no_controls && lib_control,
           "gear=" + describe(lib_gear) + " toolbar=" + describe(mw.rc_toolbar_) +
               " search=" + describe(mw.rc_search_));
        mw.update_hover(gc);
        const bool hover_on = mw.hover_id_ == MainWindow::ID_OPTIONS;
        mw.update_hover(POINT{ mw.rc_search_.left + mw.s(20), gc.y });
        const bool hover_off = mw.hover_id_ != MainWindow::ID_OPTIONS;
        qc("B.gear_hover_hit_rect", hover_on && hover_off,
           "hover_on=" + std::to_string(hover_on) + " hover_off=" +
               std::to_string(hover_off));
        f.paint("B.gear_library_png", L"b_gear_library.png");

        // Minimum Library size 960x520: inside the toolbar, clear of the
        // search field and caption/window controls.
        mw.client_w_ = mw.s(960);
        mw.client_h_ = mw.s(520);
        mw.layout();
        const RECT min_gear = mw.rc_options_;
        qc("B.gear_library_min_size",
           min_gear.right > min_gear.left && min_gear.right <= mw.rc_toolbar_.right &&
               min_gear.left >= mw.rc_toolbar_.left &&
               min_gear.top >= mw.rc_toolbar_.top && min_gear.bottom <= mw.rc_toolbar_.bottom &&
               !overlap(min_gear, mw.rc_search_) && !overlap(min_gear, mw.rc_caption_) &&
               !overlap(min_gear, mw.rc_caption_min_) && mw.rc_search_.right > mw.rc_search_.left &&
               mw.control_at(rect_center(min_gear)) == MainWindow::ID_OPTIONS,
           "gear=" + describe(min_gear) + " search=" + describe(mw.rc_search_));
        f.paint("B.gear_library_min_png", L"b_gear_library_min.png");
        mw.client_w_ = W;
        mw.client_h_ = H;
        mw.layout();
        qc("B.gear_restored_default_after_min",
           mw.rc_options_.left == lib_gear.left && mw.rc_options_.top == lib_gear.top &&
               mw.rc_options_.right == lib_gear.right && mw.rc_options_.bottom == lib_gear.bottom,
           "gear=" + describe(mw.rc_options_));

        // Player mode: toolbar strip stays gone; the gear sits at the far
        // right of the queue panel header row; Clear shifts left; never in
        // the caption. One queued track so Clear is active/hit-testable.
        app.queue_.set_items({ f.lib[0] }, 0);
        app.update_current_row();
        mw.on_queue_changed();
        app.set_player_mode(true);
        mw.layout();
        const RECT pl_gear = mw.rc_options_;
        const RECT pl_clear = mw.playlist_.clear_rect();
        const RECT pl_header{ mw.rc_playlist_.left, mw.rc_playlist_.top, mw.rc_playlist_.right,
                              mw.rc_playlist_.top + mw.playlist_.header_height() };
        const bool pl_in_header = pl_gear.right > pl_gear.left &&
                                  pl_gear.left >= pl_header.left &&
                                  pl_gear.right <= pl_header.right &&
                                  pl_gear.top >= pl_header.top &&
                                  pl_gear.bottom <= pl_header.bottom;
        const bool pl_at_right = pl_gear.right <= mw.rc_playlist_.right - mw.s(16) + 1 &&
                                 pl_gear.right >= mw.rc_playlist_.right - mw.s(24);
        const bool pl_clear_left =
            pl_clear.right > pl_clear.left && pl_clear.right <= pl_gear.left - mw.s(4);
        const bool pl_not_caption = !overlap(pl_gear, mw.rc_caption_);
        const POINT pc = rect_center(pl_gear);
        const bool pl_control =
            mw.control_at(pc) == MainWindow::ID_OPTIONS &&
            mw.control_at(rect_center(pl_clear)) == MainWindow::ID_CLEAR_PLAYLIST &&
            mw.cursor_for_point(pc) == IDC_HAND;
        f.paint("B.gear_player_png", L"b_gear_player.png");
        qc("B.gear_player_queue_header_far_right",
           app.player_mode() && mw.rc_toolbar_.bottom == mw.rc_toolbar_.top && pl_in_header &&
               pl_at_right && pl_clear_left && pl_not_caption && pl_control,
           "gear=" + describe(pl_gear) + " header=" + describe(pl_header) +
               " clear=" + describe(pl_clear) + " crumb_title=" +
               describe(mw.playlist_.title_rect()));
        // Clear rect never overlaps the gear (title/count stop at Clear).
        qc("B.gear_player_queue_title_clear_clear_of_gear",
           mw.playlist_.title_rect().right <= pl_clear.left + 1 &&
               mw.playlist_.title_rect().right <= pl_gear.left,
           "title=" + describe(mw.playlist_.title_rect()) + " clear=" + describe(pl_clear));

        // Minimum Player size 640x420 (logical): gear/clear still fit.
        mw.client_w_ = mw.s(640);
        mw.client_h_ = mw.s(420);
        mw.layout();
        const RECT pl_min_gear = mw.rc_options_;
        const RECT pl_min_clear = mw.playlist_.clear_rect();
        qc("B.gear_player_min_size",
           pl_min_gear.right > pl_min_gear.left && pl_min_clear.right > pl_min_clear.left &&
               pl_min_gear.right <= mw.rc_playlist_.right - mw.s(16) + 1 &&
               pl_min_gear.left >= mw.rc_playlist_.left &&
               !overlap(pl_min_gear, pl_min_clear) && !overlap(pl_min_gear, mw.rc_caption_) &&
               mw.control_at(rect_center(pl_min_gear)) == MainWindow::ID_OPTIONS &&
               mw.control_at(rect_center(pl_min_clear)) == MainWindow::ID_CLEAR_PLAYLIST,
           "gear=" + describe(pl_min_gear) + " clear=" + describe(pl_min_clear));
        f.paint("B.gear_player_min_png", L"b_gear_player_min.png");
        app.set_player_mode(false);
        mw.client_w_ = W;
        mw.client_h_ = H;
        mw.layout();
        qc("B.gear_library_after_player_roundtrip",
           app.player_mode() == false && mw.rc_options_.left == lib_gear.left &&
               mw.rc_options_.top == lib_gear.top && mw.rc_options_.right == lib_gear.right &&
               !overlap(mw.rc_options_, mw.rc_caption_),
           "gear=" + describe(mw.rc_options_));
    }

    // ---- B8: segmented buttons use standard button corners (F6) -----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        mw.layout();
        auto dist = [](COLORREF a, COLORREF b) {
            return std::abs(static_cast<int>(a & 0xFF) - static_cast<int>(b & 0xFF)) +
                   std::abs(static_cast<int>((a >> 8) & 0xFF) -
                            static_cast<int>((b >> 8) & 0xFF)) +
                   std::abs(static_cast<int>((a >> 16) & 0xFF) -
                            static_cast<int>((b >> 16) & 0xFF));
        };
        const Theme& th = app.theme_;
        // Local | Radio | YouTube: 8px track corner and 6px selected-segment
        // corner. Probe pixels sit inside the r8/r6 corner (track fill /
        // accent) but outside the old capsule (bg / track) at (corner+3,+3).
        const RECT outer = mw.sidebar_.rc_tabs_outer_;
        const RECT t0 = mw.sidebar_.rc_tabs_[0];
        const COLORREF c_outer_corner = qa_pixel_at(mw, POINT{ outer.left + 3, outer.top + 3 });
        const COLORREF c_outer_mid =
            qa_pixel_at(mw, POINT{ outer.left + 2, (outer.top + outer.bottom) / 2 });
        const COLORREF c_tab_corner = qa_pixel_at(mw, POINT{ t0.left + 3, t0.top + 3 });
        // Corner probe is an anti-aliased border blend (non-bg); a capsule
        // corner at the same offset is plain bg (distance 0).
        const bool tabs_ok = dist(c_outer_corner, th.bg) > 6 &&
                             dist(c_outer_mid, th.bg) > 20 &&
                             dist(c_tab_corner, th.accent) < 40;
        qc("B.segment_tabs_standard_radius",
           ui_metrics::kSegmentRadius == ui_metrics::kRadiusControl &&
               ui_metrics::kSegmentInnerRadius == ui_metrics::kRadiusSmall && tabs_ok,
           "corner_dist_bg=" + std::to_string(dist(c_outer_corner, th.bg)) +
               " mid_dist_bg=" + std::to_string(dist(c_outer_mid, th.bg)) +
               " tab_corner_dist_accent=" + std::to_string(dist(c_tab_corner, th.accent)));

        // Library | Explorer: soft-gray selected segment, corner pixel is the
        // selected fill (r6), not the track control fill (old capsule inner).
        const RECT tog_lib = mw.rc_toggle_library_;
        const int pad = 3;
        const POINT inner_corner{ tog_lib.left + pad + 2, tog_lib.top + pad + 2 };
        const COLORREF px_inner = qa_pixel_at(mw, inner_corner);
        const COLORREF sel_fill = style_selected_card(th);
        const COLORREF ctrl_fill = th.control;
        const COLORREF px_mid = qa_pixel_at(
            mw, POINT{ tog_lib.left + pad + 5, (tog_lib.top + tog_lib.bottom) / 2 });
        const bool toggle_ok =
            mw.rc_toggle_.right > mw.rc_toggle_.left &&
            dist(px_inner, sel_fill) < dist(px_inner, ctrl_fill) &&
            dist(px_mid, sel_fill) < 20;
        qc("B.segment_view_toggle_standard_radius", toggle_ok,
           "inner_dist_fill=" + std::to_string(dist(px_inner, sel_fill)) +
               " inner_dist_ctrl=" + std::to_string(dist(px_inner, ctrl_fill)) +
               " mid_dist_fill=" + std::to_string(dist(px_mid, sel_fill)));
        // Geometry/hit rects unchanged: tabs and toggle still hit and activate
        // through the same stored rects.
        const POINT tabs_rp = rect_center(mw.sidebar_.rc_tabs_[1]);
        const POINT tabs_yt = rect_center(mw.sidebar_.rc_tabs_[2]);
        qc("B.segment_hit_rects_unchanged",
           mw.sidebar_.hit_test(tabs_rp).kind == SidebarHit::TabRadio &&
               mw.sidebar_.hit_test(tabs_yt).kind == SidebarHit::TabYouTube &&
               mw.control_at(rect_center(tog_lib)) == MainWindow::ID_TOGGLE_LIBRARY &&
               mw.control_at(rect_center(mw.rc_toggle_explorer_)) == MainWindow::ID_TOGGLE_EXPLORER,
           "tab_h=" + std::to_string(mw.sidebar_.rc_tabs_[1].bottom -
                                     mw.sidebar_.rc_tabs_[1].top) +
               " toggle_h=" + std::to_string(mw.rc_toggle_.bottom - mw.rc_toggle_.top));
        f.paint("B.segment_buttons_png", L"b_segment_buttons.png");
    }
}

void run_d_menus()
{
    // ---- D1: now-playing (transport / Player) menus -----------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        f.paint("D.now_playing_local_png", L"d_now_playing_local.png");
        const RECT npr = mw.transport_.now_playing_rect();
        const POINT np_pt = rect_center(npr);
        qa_rclick(mw, np_pt);
        const std::string d = describe_menu(g_menu);
        qc("D.now_playing_local_menu",
           npr.right > npr.left &&
               d == now_playing_local_expected(false, true) && menu_no_grey(g_menu),
           "menu=" + d);
        // Player workspace right-click on the now-playing block -> same menu.
        app.set_player_mode(true);
        mw.layout();
        const bool player_layout = app.player_mode() && mw.rc_now_playing_.right > mw.rc_now_playing_.left;
        const POINT pp = rect_center(mw.rc_now_playing_);
        qa_rclick(mw, pp);
        const std::string dp = describe_menu(g_menu);
        qc("D.now_playing_player_mode_same_menu",
           player_layout && dp == now_playing_local_expected(false, true) &&
               menu_no_grey(g_menu),
           "layout=" + std::to_string(player_layout) + " menu=" + dp);
        f.paint("D.player_mode_png", L"d_player_mode.png");
        app.set_player_mode(false);
        mw.layout();

        // Liked current track -> dynamic label.
        const int liked_idx = f.playlist_index(kLikedSongsName);
        app.open_saved_playlist(liked_idx);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string dl = describe_menu(g_menu);
        qc("D.now_playing_liked_label_dynamic",
           dl == now_playing_local_expected(true, true), "menu=" + dl);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        if (ytrow.x >= 0)
            qa_click(mw, ytrow, false, false);
        f.set_player_state(PlayerState::Playing, 0.0, 200.0);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string d = describe_menu(g_menu);
        qc("D.now_playing_youtube_menu",
           ytrow.x >= 0 && d == now_playing_yt_expected(false) && menu_no_grey(g_menu),
           "menu=" + d);
        // Liked YouTube current track -> Remove.
        const int liked_yt = f.yt_index(kYouTubeLikedPlaylistId);
        app.open_youtube_playlist(liked_yt);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string dl = describe_menu(g_menu);
        qc("D.now_playing_youtube_liked_label_dynamic",
           dl == now_playing_yt_expected(true), "menu=" + dl);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string d = describe_menu(g_menu);
        qc("D.now_playing_radio_menu",
           d == "Play / Add to Liked Radios / Go to song / Share > (Copy Stream URL)" &&
               menu_no_grey(g_menu),
           "menu=" + d);

        // Radio row / station menu and liked label (Liked Radios view rows are
        // liked by definition).
        app.open_user_radios();
        mw.layout();
        qa_rclick(mw, row_point(mw, 0));
        const std::string dl = describe_menu(g_menu);
        qc("D.radio_row_menu_liked_dynamic",
           dl == radio_row_menu_expected(true) && menu_no_grey(g_menu),
           "menu=" + dl);
    }

    // ---- D2: queue row menus ----------------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1)); // queue 3, current 1
        mw.layout();
        f.paint("D.queue_local_png", L"d_queue_local.png");
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        const POINT q0 = find_queue_point(app, mw, 0);
        qa_rclick(mw, q0);
        const std::string d = describe_menu(g_menu);
        qc("D.queue_row_local_menu",
           q0.x >= 0 && mw.playlist_.selected() == 0 && f.queue_paths() == q_before &&
               app.queue_.current_index() == cur_before && menu_no_grey(g_menu) &&
               d == queue_local_expected(false),
           "sel=" + std::to_string(mw.playlist_.selected()) + " menu=" + d);
        // Right-click on the selected row keeps the single selection and the
        // Play action on it plays that queue row.
        qa_rclick(mw, find_queue_point(app, mw, 2), L"Play");
        qc("D.queue_row_rclick_play_action",
           mw.playlist_.selected() == 2 && app.queue_.current_index() == 2 &&
               f.queue_paths() == q_before,
           "cur=" + std::to_string(app.queue_.current_index()));
        // Liked queue rows (Liked Songs playlist): dynamic label.
        const int liked_idx = f.playlist_index(kLikedSongsName);
        app.open_saved_playlist(liked_idx);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, find_queue_point(app, mw, 1));
        const std::string dl = describe_menu(g_menu);
        qc("D.queue_row_local_liked_label_dynamic",
           dl == queue_local_expected(true), "menu=" + dl);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        if (ytrow.x >= 0)
            qa_click(mw, ytrow, false, false);
        f.set_player_state(PlayerState::Playing, 0.0, 200.0);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        f.paint("D.queue_yt_png", L"d_queue_yt.png");
        const POINT q0 = find_queue_point(app, mw, 0);
        qa_rclick(mw, q0);
        const std::string d = describe_menu(g_menu);
        qc("D.queue_row_youtube_menu",
           q0.x >= 0 && mw.playlist_.selected() == 0 && menu_no_grey(g_menu) &&
               d == queue_yt_expected(false),
           "menu=" + d);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        f.paint("D.queue_radio_png", L"d_queue_radio.png");
        const POINT q0 = find_queue_point(app, mw, 0);
        qa_rclick(mw, q0);
        const std::string d = describe_menu(g_menu);
        qc("D.queue_row_radio_menu",
           q0.x >= 0 && mw.playlist_.selected() == 0 && menu_no_grey(g_menu) &&
               d == queue_radio_expected(false),
           "menu=" + d);
    }

    // ---- D3: sidebar menus not covered by area A --------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        // Local PLAYLISTS "+" button menu.
        const POINT padd = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::PlaylistsAdd;
        });
        qa_rclick(mw, padd);
        const std::string dp = describe_menu(g_menu);
        qc("D.sidebar_playlists_add_menu",
           padd.x >= 0 && dp == "New Playlist... | Import M3U8..." && menu_no_grey(g_menu) &&
               app.queue_.empty(),
           "menu=" + dp);
        // Sidebar folder root menu + action check: Play Next hidden? no, folder
        // menu Play/Add to Queue as designed.
        const POINT root_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        qa_rclick(mw, root_pt);
        const std::string df = describe_menu(g_menu);
        qc("D.sidebar_folder_root_menu",
           root_pt.x >= 0 && df == folder_menu_expected(true) && menu_no_grey(g_menu) &&
               app.queue_.empty(),
           "menu=" + df);
        // Sidebar saved playlist "Add to Queue" action appends tracks.
        const int road = f.playlist_index(L"Road Trip 2025");
        const POINT rp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
        });
        qa_rclick(mw, rp, L"Add to Queue");
        qc("D.sidebar_playlist_add_to_queue_action",
           rp.x >= 0 && app.queue_.size() == 3 && app.view_mode() == ViewMode::AllTracks,
           "queue=" + std::to_string(app.queue_.size()) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
        // YouTube "+" add menu.
        click_tab(f, 2);
        mw.layout();
        const POINT yadd = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubeAdd;
        });
        qa_rclick(mw, yadd);
        const std::string dy = describe_menu(g_menu);
        qc("D.sidebar_youtube_add_menu",
           yadd.x >= 0 && dy == "New Playlist... / Add Playlist by URL..." &&
               menu_no_grey(g_menu),
           "menu=" + dy);
    }
}

void run_d_like_shortcut()
{
    // ---- D4: Ctrl+Shift+L like/unlike current track across views ----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 30.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        const std::wstring current_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        const bool initially_unliked = !app.is_track_liked(*app.queue_.current()) &&
                                       !app.row_is_liked(1) &&
                                       !app.transport_state().now_liked &&
                                       !app.tray_panel_state().liked;
        key_with_ctrl_shift(mw, 'L');
        mw.layout();
        const bool liked_ok =
            app.is_track_liked(*app.queue_.current()) && app.row_is_liked(1) &&
            app.queue_row_is_liked(static_cast<size_t>(app.queue_current_index())) &&
            app.transport_state().now_liked &&
            app.tray_panel_state().liked && app.player_state() == PlayerState::Playing &&
            app.queue_.current() && app.queue_.current()->path == current_path;
        qa_rclick(mw, row_point(mw, 1));
        const bool row_menu_remove = menu_has(g_menu, L"Remove from Liked Songs");
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const bool now_menu_remove = menu_has(g_menu, L"Remove from Liked Songs");
        app.set_player_mode(true);
        mw.layout();
        key_with_ctrl_shift(mw, 'L');
        mw.layout();
        const bool unliked_ok =
            !app.is_track_liked(*app.queue_.current()) && !app.row_is_liked(1) &&
            !app.queue_row_is_liked(static_cast<size_t>(app.queue_current_index())) &&
            !app.transport_state().now_liked &&
            !app.tray_panel_state().liked && app.player_state() == PlayerState::Playing &&
            app.queue_.current() && app.queue_.current()->path == current_path;
        qa_rclick(mw, rect_center(mw.rc_now_playing_));
        const bool player_menu_add = menu_has(g_menu, L"Add to Liked Songs") &&
                                     !menu_has(g_menu, L"Remove from Liked Songs");
        app.set_player_mode(false);
        mw.layout();
        qa_rclick(mw, row_point(mw, 1));
        const bool row_menu_add = menu_has(g_menu, L"Add to Liked Songs") &&
                                  !menu_has(g_menu, L"Remove from Liked Songs");
        qc("D.like_shortcut_local_toggles_ui_without_stopping",
           initially_unliked && liked_ok && unliked_ok && row_menu_remove &&
               now_menu_remove && player_menu_add && row_menu_add,
           "liked=" + std::to_string(liked_ok) + " unliked=" +
               std::to_string(unliked_ok) + " menus=" + std::to_string(row_menu_remove) +
               "/" + std::to_string(now_menu_remove) + "/" +
               std::to_string(player_menu_add) + "/" + std::to_string(row_menu_add));

        Fixture fr;
        App& appr = fr.app;
        MainWindow& mwr = fr.mw;
        click_tab(fr, 1);
        fr.setup_radio_search();
        mwr.layout();
        fr.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mwr, row_point(mwr, 0));
        mwr.layout();
        const std::wstring station_path =
            appr.queue_.current() ? appr.queue_.current()->path : L"";
        const bool radio_started = appr.radio_active() && !appr.transport_state().now_liked &&
                                   !appr.row_is_liked(0);
        key_with_ctrl_shift(mwr, 'L');
        const bool radio_liked = appr.is_track_liked(*appr.queue_.current()) &&
                                 appr.row_is_liked(0) && appr.transport_state().now_liked &&
                                 appr.tray_panel_state().liked && appr.radio_active() &&
                                 appr.player_state() == PlayerState::Playing;
        qa_rclick(mwr, rect_center(mwr.transport_.now_playing_rect()));
        const bool radio_now_remove = menu_has(g_menu, L"Remove from Liked Radios");
        qa_rclick(mwr, row_point(mwr, 0));
        const bool radio_row_remove = menu_has(g_menu, L"Remove from Liked Radios");
        key_with_ctrl_shift(mwr, 'L');
        const bool radio_unliked_ok =
            !appr.is_track_liked(*appr.queue_.current()) && !appr.row_is_liked(0) &&
            !appr.transport_state().now_liked && !appr.tray_panel_state().liked &&
            appr.radio_active() && appr.player_state() == PlayerState::Playing &&
            appr.queue_.size() == 1 && appr.queue_.current() &&
            appr.queue_.current()->path == station_path;
        qa_rclick(mwr, rect_center(mwr.transport_.now_playing_rect()));
        const bool radio_now_add = menu_has(g_menu, L"Add to Liked Radios") &&
                                   !menu_has(g_menu, L"Remove from Liked Radios");
        qa_rclick(mwr, row_point(mwr, 0));
        const bool radio_row_add = menu_has(g_menu, L"Add to Liked Radios") &&
                                   !menu_has(g_menu, L"Remove from Liked Radios");
        qc("D.like_shortcut_radio_unlike_keeps_playback",
           radio_started && radio_liked && radio_unliked_ok && radio_now_remove &&
               radio_row_remove && radio_now_add && radio_row_add,
           "liked=" + std::to_string(radio_liked) + " unliked=" +
               std::to_string(radio_unliked_ok) + " menus=" +
               std::to_string(radio_now_remove) + "/" + std::to_string(radio_row_remove) +
               "/" + std::to_string(radio_now_add) + "/" +
               std::to_string(radio_row_add));
    }
}

void run_d_saved_playlists()
{
    // ---- D5: saved playlist rename/duplicate/header/sort/delete ------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        mw.layout();
        const int road = f.playlist_index(L"Road Trip 2025");
        const int temp = f.playlist_index(L"Temp Mix");
        const std::wstring empty_err = app.saved_playlist_rename_error(road, L"   ");
        const std::wstring dup_err = app.saved_playlist_rename_error(road, L"temp mix");
        const bool dup_rejected = !app.rename_saved_playlist(road, L"Temp Mix") &&
                                  f.playlist_index(L"Temp Mix") == temp &&
                                  f.playlist_index(L"Road Trip 2025") == road;
        app.open_saved_playlist(road);
        mw.layout();
        set_prompt_text_test_hook(&prompt_text_test_hook);
        g_prompt_title.clear();
        g_prompt_initial.clear();
        g_prompt_empty_error.clear();
        g_prompt_duplicate_error.clear();
        g_prompt_accept = true;
        g_prompt_result = L"Road Trip 2026";
        mw.on_key_down(VK_F2);
        const int renamed = f.playlist_index(L"Road Trip 2026");
        const bool f2_ok = renamed >= 0 && f.playlist_index(L"Road Trip 2025") < 0 &&
                           g_prompt_title == L"Rename Playlist" &&
                           g_prompt_initial == L"Road Trip 2025" && !empty_err.empty() &&
                           !dup_err.empty() &&
                           g_prompt_duplicate_error.find(L"already exists") !=
                               std::wstring::npos &&
                           dup_rejected && app.view_mode() == ViewMode::SavedPlaylist &&
                           app.active_saved_playlist() == renamed;
        // Double-click on the sidebar name plays the playlist (rename is F2
        // or the row context menu only); it never opens the rename prompt.
        mw.layout();
        mw.sync_sidebar();
        const POINT name_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == renamed &&
                   h.on_name;
        });
        if (name_pt.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(name_pt);
            mw.on_mouse_up(name_pt);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(name_pt);
            mw.mouse_button_state_ = 0;
        }
        const bool dbl_ok = name_pt.x >= 0 && f.playlist_index(L"Road Trip 2026") >= 0 &&
                            app.queue_.size() == 3 && app.queue_.current_index() == 0 &&
                            app.queue_origin_title() == L"Road Trip 2026" &&
                            app.view_mode() == ViewMode::SavedPlaylist &&
                            app.active_saved_playlist() == renamed &&
                            g_prompt_initial == L"Road Trip 2025";
        // Restore the original name via F2 for the follow-up checks.
        if (dbl_ok) {
            g_prompt_result = L"Road Trip 2025";
            mw.on_key_down(VK_F2);
        }
        set_prompt_text_test_hook(nullptr);
        qc("D.saved_playlist_rename_f2_dblclick_validates",
           f2_ok && dbl_ok && !empty_err.empty() && !dup_err.empty() && dup_rejected,
           "f2=" + std::to_string(f2_ok) + " dbl=" + std::to_string(dbl_ok) +
               " queue=" + std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));

        // Context menu Duplicate copies tracks into "Copy of <name>".
        mw.layout();
        mw.sync_sidebar();
        const int road_now = f.playlist_index(L"Road Trip 2025");
        const std::vector<Track> source_tracks =
            app.saved_playlists()[static_cast<size_t>(road_now)].tracks;
        const POINT road_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road_now;
        });
        qa_rclick(mw, road_pt, L"Duplicate");
        const int copy_idx = f.playlist_index(L"Copy of Road Trip 2025");
        bool copy_tracks_equal = copy_idx >= 0;
        if (copy_idx >= 0) {
            const std::vector<Track>& copied = app.saved_playlists()[copy_idx].tracks;
            copy_tracks_equal = copied.size() == source_tracks.size();
            for (size_t i = 0; copy_tracks_equal && i < copied.size(); ++i)
                copy_tracks_equal = copied[i].path == source_tracks[i].path;
        }
        qc("D.saved_playlist_duplicate_copies_tracks",
           copy_idx >= 0 && copy_tracks_equal &&
               app.saved_playlists()[copy_idx].name == L"Copy of Road Trip 2025",
           "copy=" + std::to_string(copy_idx) + " road=" + std::to_string(road_now) +
               " equal=" + std::to_string(copy_tracks_equal) + " tracks=" +
               std::to_string(copy_idx >= 0
                                  ? app.saved_playlists()[copy_idx].tracks.size()
                                  : 0) +
               " name=" + (copy_idx >= 0 ? to_utf8(app.saved_playlists()[copy_idx].name)
                                         : std::string()));

        // Header subtitle: main pane count + total duration, and the queue
        // header (saved-playlist view) count + total duration.
        const int road_after_copy = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road_after_copy);
        mw.layout();
        app.play_saved_playlist(road_after_copy);
        mw.layout();
        f.paint("D.saved_playlist_header_subtitle_png", L"d_playlist_header.png");
        const std::wstring expected_meta = L"3 tracks \u00B7 9m 23s";
        qc("D.saved_playlist_header_subtitle_count_duration",
           mw.header_count_text_ == expected_meta &&
               mw.playlist_.subtitle_text() == expected_meta &&
               mw.playlist_.queue_title_ == L"Queue \u00B7 Road Trip 2025",
           "main=" + to_utf8(mw.header_count_text_) + " queue=" +
               to_utf8(mw.playlist_.subtitle_text()));

        // Sort column/direction is stored per saved playlist, not shared.
        const int liked_idx = f.playlist_index(kLikedSongsName);
        const int global_col_before = app.settings_.sort_column;
        app.open_saved_playlist(road_after_copy);
        mw.layout();
        app.toggle_sort(COL_ARTIST);
        const bool road_sorted = app.active_saved_playlist_sort_column() == 1 &&
                                 !app.active_saved_playlist_sort_descending() &&
                                 app.settings_.sort_column == global_col_before;
        app.open_saved_playlist(liked_idx);
        mw.layout();
        const bool liked_independent = app.active_saved_playlist_sort_column() == 0 &&
                                       !app.active_saved_playlist_sort_descending();
        app.toggle_sort(COL_TITLE);
        const bool liked_desc = app.active_saved_playlist_sort_column() == 0 &&
                                app.active_saved_playlist_sort_descending() &&
                                app.saved_playlist_sort_column(road_after_copy) == 1 &&
                                !app.saved_playlist_sort_descending(road_after_copy);
        app.open_saved_playlist(road_after_copy);
        mw.layout();
        const bool road_persisted = app.active_saved_playlist_sort_column() == 1 &&
                                    !app.active_saved_playlist_sort_descending() &&
                                    app.settings_.sort_column == global_col_before;
        qc("D.saved_playlist_sort_per_playlist",
           road_sorted && liked_independent && liked_desc && road_persisted,
           "road=" + std::to_string(road_sorted) + " liked=" +
               std::to_string(liked_independent) + " desc=" +
               std::to_string(liked_desc) + " reopen=" + std::to_string(road_persisted));

        // Deleting the saved playlist that plays/originates the queue keeps
        // the queue and playback, and updates the header title.
        Fixture fd;
        App& appd = fd.app;
        MainWindow& mwd = fd.mw;
        const int droad = fd.playlist_index(L"Road Trip 2025");
        appd.open_saved_playlist(droad);
        mwd.layout();
        fd.set_player_state(PlayerState::Playing, 10.0, 214.0);
        qa_dblclick(mwd, row_point(mwd, 0));
        fd.set_player_state(PlayerState::Playing, 42.0, 199.0);
        const auto qpaths = fd.queue_paths();
        const int qcur = appd.queue_.current_index();
        const bool origin_before =
            appd.queue_header_title() == L"Queue \u00B7 Road Trip 2025";
        const bool deleted = appd.delete_saved_playlist(droad) > 0;
        mwd.layout();
        mwd.sync_sidebar();
        qc("D.saved_playlist_delete_origin_keeps_playback_queue",
           origin_before && deleted && appd.queue_.size() == 3 &&
               fd.queue_paths() == qpaths && appd.queue_.current_index() == qcur &&
               appd.queue_.current() && appd.queue_.current()->path == qpaths[qcur] &&
               appd.player_state() == PlayerState::Playing && !appd.radio_active() &&
               !appd.has_queue_origin() && appd.queue_header_title() == L"Queue" &&
               mwd.playlist_.queue_title_ == L"Queue",
           "deleted=" + std::to_string(deleted) + " queue=" +
               std::to_string(appd.queue_.size()) + " cur=" +
               std::to_string(appd.queue_.current_index()) + " state=" +
               std::to_string(static_cast<int>(appd.player_state())) + " title=" +
               to_utf8(appd.queue_header_title()));
    }
}

// ===========================================================================
// Area E: edge cases
// ===========================================================================

void test_area_e()
{
    // ---- E1: empty lists / empty queue / empty sidebar --------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.saved_playlists_.clear();
        app.youtube_playlists_.clear();
        app.settings_.user_radios.clear();
        app.settings_.library_roots.clear();
        app.settings_.youtube_last_song_searches.clear();
        app.settings_.youtube_last_playlist_searches.clear();
        app.settings_.radio_last_searches.clear();
        app.library_.set_tracks({});
        app.radio_default_tracks_.clear();
        app.radio_user_tracks_.clear();
        app.radio_search_tracks_.clear();
        app.youtube_search_tracks_.clear();
        app.queue_.clear();
        app.clear_pending_theme_queue();
        app.clear_autoplay_recommendations();
        app.has_queue_origin_ = false;
        app.queue_origin_view_ = TabViewMemory{};
        app.queue_origin_selection_ = SidebarSelection{};
        app.radio_active_ = false;
        app.radio_group_queue_ = false;
        app.set_view_all();
        app.recompute_view();
        mw.on_roots_changed();
        mw.layout();
        mw.sync_sidebar();
        const TrackListEmptyState empty = mw.compute_empty_state();
        qc("E.empty_library_state",
           app.row_count() == 0 && empty.title == L"No music folders yet" &&
               app.queue_.size() == 0 && app.queue_header_title() == L"Queue" &&
               !app.has_queue_origin(),
           "rows=" + std::to_string(app.row_count()) + " title=" + to_utf8(empty.title));
        f.paint("E.empty_library_png", L"e_empty_library.png");
        // Empty playback/queue controls do nothing and crash nothing.
        mw.on_key_down(VK_RETURN);
        mw.on_key_down(VK_SPACE);
        app.toggle_play_pause();
        app.next_track();
        app.prev_track();
        app.stop_playback();
        app.clear_queue();
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        const TrayPanelState tp = app.tray_panel_state();
        qc("E.empty_queue_controls_safe",
           app.queue_.size() == 0 && app.queue_.current_index() == -1 &&
               !tp.has_track && tp.title == L"Nothing playing" && !tp.can_play &&
               !tp.can_next && !tp.can_prev && tp.status_label.empty() &&
               app.queue_header_title() == L"Queue" &&
               mw.sidebar_.queue_origin_row() < 0,
           "tray_title=" + to_utf8(tp.title) + " can_play=" + std::to_string(tp.can_play));
        f.paint("E.empty_queue_png", L"e_empty_queue.png");

        // Empty saved playlist view.
        SavedPlaylist empty_pl;
        empty_pl.name = L"Empty Playlist";
        app.saved_playlists_.push_back(empty_pl);
        app.open_saved_playlist(0);
        mw.layout();
        const TrackListEmptyState pe = mw.compute_empty_state();
        app.play_saved_playlist(0);
        qc("E.empty_playlist_view_and_play_noop",
           app.row_count() == 0 && pe.title == L"This playlist is empty" &&
               app.queue_.size() == 0 && app.queue_header_title() == L"Queue",
           "title=" + to_utf8(pe.title) + " queue=" + std::to_string(app.queue_.size()));
        f.paint("E.empty_playlist_png", L"e_empty_playlist.png");
        mw.on_key_down(VK_RETURN);
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        qc("E.empty_playlist_interaction_safe", app.queue_.size() == 0,
           "queue=" + std::to_string(app.queue_.size()));
    }

    // ---- E2: search empty / running / error states (no network) ----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        // Empty radio search results.
        const std::wstring q = L"zzz no station";
        app.radio_query_ = q;
        app.radio_search_title_ = q;
        app.radio_search_tracks_.clear();
        app.radio_search_state_.reset();
        app.radio_page_state_.reset();
        app.restore_radio_search();
        mw.layout();
        const TrackListEmptyState re = mw.compute_empty_state();
        qc("E.radio_search_empty_state",
           app.view_mode() == ViewMode::RadioSearch && app.row_count() == 0 &&
               !app.radio_search_running() && re.title == L"No stations found",
           "title=" + to_utf8(re.title) + " rows=" + std::to_string(app.row_count()));
        f.paint("E.radio_search_empty_png", L"e_radio_search_empty.png");
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        mw.on_key_down(VK_RETURN);
        qc("E.radio_search_empty_interaction_safe",
           app.row_count() == 0 && app.queue_.size() == 0,
           "queue=" + std::to_string(app.queue_.size()));
        // Running indicator state (injected, no worker/network).
        auto rstate = std::make_shared<App::RadioPendingSearch>();
        rstate->query = q;
        rstate->done = false;
        app.radio_search_state_ = rstate;
        const TrackListEmptyState rr = mw.compute_empty_state();
        qc("E.radio_search_running_state",
           app.radio_search_running() && rr.title == L"Radio: " + q &&
               rr.hint == L"Loading\u2026" && rr.hide_rows,
           "title=" + to_utf8(rr.title) + " hint=" + to_utf8(rr.hint));
        f.paint("E.radio_search_running_png", L"e_radio_search_running.png");
        app.radio_search_state_.reset();

        // YouTube song search empty + running.
        click_tab(f, 2);
        app.youtube_search_kind_ = YouTubeSearchKind::Songs;
        app.youtube_query_ = L"none";
        app.youtube_search_title_ = L"none";
        app.youtube_search_tracks_.clear();
        app.youtube_search_state_.reset();
        app.youtube_playlist_search_state_.reset();
        app.youtube_page_state_.reset();
        app.restore_youtube_search();
        mw.layout();
        const TrackListEmptyState ye = mw.compute_empty_state();
        qc("E.youtube_songs_empty_state",
           app.view_mode() == ViewMode::YouTubeSearch && app.youtube_search_songs() &&
               app.row_count() == 0 && !app.youtube_search_running() &&
               ye.title == L"No songs found",
           "title=" + to_utf8(ye.title) + " rows=" + std::to_string(app.row_count()));
        f.paint("E.yt_songs_empty_png", L"e_yt_songs_empty.png");
        auto ystate = std::make_shared<App::YouTubePendingSearch>();
        ystate->kind = YouTubeSearchKind::Songs;
        ystate->query = L"none";
        ystate->done = false;
        app.youtube_search_state_ = ystate;
        const TrackListEmptyState yr = mw.compute_empty_state();
        qc("E.youtube_songs_running_state",
           app.youtube_search_running() && yr.title == L"YouTube: none" &&
               yr.hint == L"Loading\u2026" && yr.hide_rows,
           "title=" + to_utf8(yr.title) + " hint=" + to_utf8(yr.hint));
        f.paint("E.yt_songs_running_png", L"e_yt_songs_running.png");
        app.youtube_search_state_.reset();
        // YouTube playlist search empty state.
        app.youtube_search_kind_ = YouTubeSearchKind::Playlists;
        app.youtube_query_ = L"none";
        app.youtube_search_title_ = L"none";
        app.youtube_search_tracks_.clear();
        app.restore_youtube_search();
        mw.layout();
        const TrackListEmptyState ype = mw.compute_empty_state();
        qc("E.youtube_playlists_empty_state",
           app.view_mode() == ViewMode::YouTubeSearch && !app.youtube_search_songs() &&
               app.row_count() == 0 && ype.title == L"No playlists found",
           "title=" + to_utf8(ype.title));
        f.paint("E.yt_playlists_empty_png", L"e_yt_playlists_empty.png");
        // Search error status reaches transport state, no crash.
        app.report_status_error(L"YouTube: offline (fake)");
        const TransportState st = app.transport_state();
        qc("E.search_error_status_visible",
           st.error == L"YouTube: offline (fake)", "error=" + to_utf8(st.error));
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        mw.on_key_down(VK_RETURN);
        qc("E.search_empty_interaction_safe", app.queue_.size() == 0,
           "queue=" + std::to_string(app.queue_.size()));

        // Search error state in main: message + Retry action (clicking the
        // action calls retry_current_view; no network needed to verify UI).
        app.youtube_query_ = L"offline query";
        app.youtube_search_title_.clear();
        app.youtube_search_tracks_.clear();
        app.youtube_search_state_.reset();
        app.youtube_playlist_search_state_.reset();
        app.youtube_search_error_ = L"YouTube: offline (fake)";
        app.recompute_view();
        mw.layout();
        const TrackListEmptyState er = mw.compute_empty_state();
        mw.hover_id_ = MainWindow::ID_NONE;
        const POINT act{ (mw.rc_empty_action_.left + mw.rc_empty_action_.right) / 2,
                         (mw.rc_empty_action_.top + mw.rc_empty_action_.bottom) / 2 };
        qc("E.search_error_message_and_retry",
           er.title == L"YouTube: offline (fake)" && er.hide_rows &&
               mw.show_empty_action() &&
               mw.control_at(act) == MainWindow::ID_EMPTY_ACTION,
           "title=" + to_utf8(er.title) + " action=" +
               std::to_string(mw.control_at(act)));
        f.paint("E.search_error_retry_png", L"e_search_error_retry.png");
        app.youtube_search_error_.clear();

        // Stale response from an older row/search is discarded and never
        // starts playback or overwrites the newer view.
        app.radio_query_ = L"new query";
        app.radio_search_title_.clear();
        app.radio_search_tracks_.clear();
        app.radio_search_error_.clear();
        app.restore_radio_search();
        auto stale = std::make_shared<App::RadioPendingSearch>();
        stale->query = L"old query";
        stale->ok = true;
        stale->done = true;
        stale->results.push_back(yt_track(kYtS1, L"Old Station", L"Old", 120.0));
        app.radio_search_state_ = stale;
        app.pending_search_action_ = App::PendingSearchAction::Play;
        app.pending_search_source_ = 2;
        app.pending_search_query_ = L"old query";
        const auto q_before_stale = f.queue_paths();
        app.drain_radio_search();
        qc("E.stale_search_response_discarded",
           app.view_mode() == ViewMode::RadioSearch && app.radio_query() == L"new query" &&
               app.radio_search_tracks_.empty() && f.queue_paths() == q_before_stale &&
               app.pending_search_action_ == App::PendingSearchAction::None,
           "query=" + to_utf8(app.radio_query()) + " rows=" +
               std::to_string(app.row_count()) + " pending=" +
               std::to_string(static_cast<int>(app.pending_search_action_)));

        // Playing something explicit from main or the queue cancels any
        // pending sidebar search/preview playback.
        {
            const Track main_track = yt_track(kYtS3, L"Main Pick", L"Artist", 123.0);
            app.play_tracks(std::vector<Track>{ main_track }, 0);
            app.pending_search_action_ = App::PendingSearchAction::Play;
            app.pending_search_source_ = 0;
            app.pending_search_query_ = L"pending";
            app.pending_search_generation_ = app.user_play_generation_;
            auto imp = std::make_shared<App::YouTubePendingImport>();
            imp->id = L"PLpending";
            imp->url = L"https://www.youtube.com/playlist?list=PLpending";
            imp->save = false;
            imp->autoplay = false;
            app.youtube_imports_ = { imp };
            app.youtube_pending_play_ = true;
            app.youtube_pending_play_url_ = imp->url;
            app.youtube_pending_generation_ = app.user_play_generation_;
            app.play_tracks(std::vector<Track>{ main_track }, 0);
            const bool main_ok =
                app.pending_search_action_ == App::PendingSearchAction::None &&
                !app.youtube_pending_play_ && app.youtube_imports_.empty() &&
                app.queue_.size() == 1 && app.queue_.current() &&
                app.queue_.current()->path == main_track.path;
            app.pending_search_action_ = App::PendingSearchAction::Play;
            app.pending_search_query_ = L"pending";
            app.pending_search_generation_ = app.user_play_generation_;
            app.play_queue_row(0);
            const bool queue_ok =
                app.pending_search_action_ == App::PendingSearchAction::None &&
                app.pending_search_query_.empty();
            qc("E.explicit_playback_cancels_pending_sidebar_play",
               main_ok && queue_ok,
               "main=" + std::to_string(main_ok) + " queue=" + std::to_string(queue_ok));
        }
    }

    // ---- E3: very long texts ---------------------------------------------
    {
        Fixture f(true);
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(kLongPlaylistName);
        const POINT rp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road;
        });
        const bool open = rp.x >= 0;
        if (open)
            qa_click(mw, rp, false, false);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 312.0);
        int long_row = -1;
        for (size_t i = 0; i < app.row_count(); ++i) {
            const Track* t = app.visible_track(static_cast<int>(i));
            if (t && t->title == f.lib[1].title)
                long_row = static_cast<int>(i);
        }
        if (open && long_row >= 0)
            qa_dblclick(mw, row_point(mw, long_row));
        const Track& cur = f.lib[1];
        const TransportState st = app.transport_state();
        const TrayPanelState tp = app.tray_panel_state();
        qc("E.long_texts_state_preserved",
           open && long_row >= 0 && app.queue_.size() == 3 &&
               app.queue_.current_index() == long_row &&
               app.queue_header_title() == std::wstring(L"Queue \u00B7 ") + kLongPlaylistName &&
               st.now_title == cur.title &&
               tp.title == cur.title && tp.artist == cur.artist &&
               tp.origin_text == std::wstring(L"From: ") + kLongPlaylistName,
           "row=" + std::to_string(long_row) + " cur=" +
               std::to_string(app.queue_.current_index()) + " title_len=" +
               std::to_string(st.now_title.size()) + " origin_len=" +
               std::to_string(app.queue_header_title().size()));
        f.paint("E.long_library_playing_png", L"e_long_library_playing.png");
        app.set_player_mode(true);
        mw.layout();
        qc("E.long_player_layout",
           app.player_mode() && mw.rc_now_playing_.right > mw.rc_now_playing_.left,
           "player=" + std::to_string(app.player_mode()));
        f.paint("E.long_player_png", L"e_long_player.png");
        app.set_player_mode(false);
        mw.layout();
        // Track row menu "Add to Playlist" submenu lists the full long name.
        app.set_view_all();
        mw.layout();
        qa_rclick(mw, row_point(mw, 0));
        const std::string dm = describe_menu(g_menu);
        qc("E.long_text_playlist_menu",
           dm.find(to_utf8(kLongPlaylistName)) != std::string::npos &&
               menu_no_grey(g_menu),
           "menu_has_long=" +
               std::to_string(dm.find(to_utf8(kLongPlaylistName)) != std::string::npos));
        // Long YouTube playlist title in header while viewed.
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        app.open_youtube_playlist(synth);
        mw.layout();
        qc("E.long_youtube_playlist_title",
           app.view_title() == app.youtube_playlists()[static_cast<size_t>(synth)].title &&
               app.view_title().size() > 40,
           "len=" + std::to_string(app.view_title().size()));
        f.paint("E.long_youtube_png", L"e_long_youtube.png");
        // Long radio station name in Liked Radios view.
        app.open_user_radios();
        mw.layout();
        size_t long_radio_len = 0;
        for (size_t i = 0; i < app.row_count(); ++i) {
            const Track* t = app.visible_track(static_cast<int>(i));
            if (t && t->title.size() > long_radio_len)
                long_radio_len = t->title.size();
        }
        qc("E.long_radio_station_name",
           app.row_count() == 2 && long_radio_len > 40,
           "len=" + std::to_string(long_radio_len));
        f.paint("E.long_radio_png", L"e_long_radio.png");
    }

    // ---- E4: skip-after-error (deleted/missing current file) -------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.queue_.set_items({ f.lib[0], f.lib[1], f.lib[2] }, 0);
        app.update_current_row();
        mw.on_queue_changed();
        app.error_skip_streak_ = 0;
        app.skip_after_error(L"File not found (deleted while playing)");
        const TransportState st = app.transport_state();
        std::printf("QA_NOTE E skip_after_error advances to the next row; the "
                    "error text set before play_current(true) is cleared by "
                    "play_current (status_error='%s')\n",
                    to_utf8(st.error).c_str());
        qc("E.skip_after_error_advances_next",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
               app.error_skip_streak_ == 1 && app.status_note_.empty(),
           "cur=" + std::to_string(app.queue_.current_index()) + " streak=" +
               std::to_string(app.error_skip_streak_) + " status_error=" +
               to_utf8(app.status_error_));
        // All tracks failing: queue-length guard stops instead of looping.
        app.queue_.set_items({ f.lib[0], f.lib[1] }, 0);
        app.error_skip_streak_ = 0;
        app.skip_after_error(L"err");
        const int after_first = app.queue_.current_index();
        app.skip_after_error(L"err");
        qc("E.skip_after_error_all_failing_stops",
           after_first == 1 && app.queue_.current_index() == 1 &&
               app.error_skip_streak_ == 0 && app.queue_.size() == 2 &&
               app.status_error_ == L"err",
           "after_first=" + std::to_string(after_first) + " cur=" +
               std::to_string(app.queue_.current_index()) + " streak=" +
               std::to_string(app.error_skip_streak_));
        // Single-row queue.
        app.queue_.set_items({ f.lib[0] }, 0);
        app.error_skip_streak_ = 0;
        app.skip_after_error(L"only");
        qc("E.skip_after_error_single_row",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.error_skip_streak_ == 0 && app.status_error_ == L"only",
           "cur=" + std::to_string(app.queue_.current_index()));
    }

    // ---- E5: empty queue, end of queue, stop, clear, stale origin --------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1)); // queue 3 current 1
        mw.layout();
        // Clear button empties the queue AND ends its origin.
        const RECT cr = mw.playlist_.clear_rect();
        const POINT cp = rect_center(cr);
        const bool clear_geom = cr.right > cr.left &&
                                mw.control_at(cp) ==
                                    static_cast<int>(MainWindow::ID_CLEAR_PLAYLIST);
        if (clear_geom)
            qa_click(mw, cp, false, false);
        qc("E.clear_queue_resets_origin",
           clear_geom && app.queue_.size() == 0 && !app.has_queue_origin() &&
               app.queue_header_title() == L"Queue" &&
               mw.sidebar_.queue_origin_row() < 0 &&
               mw.playlist_.queue_title_ == L"Queue",
           "geom=" + std::to_string(clear_geom) + " queue=" +
               std::to_string(app.queue_.size()) + " origin=" +
               to_utf8(app.queue_header_title()) + " has_origin=" +
               std::to_string(app.has_queue_origin()));
        // Add to Queue into the empty queue must not resurrect the old origin.
        app.add_to_queue_tracks({ f.lib[0] });
        mw.layout();
        mw.sync_sidebar();
        qc("E.add_to_queue_after_clear_no_stale_origin",
           app.queue_.size() == 1 && app.queue_header_title() == L"Queue" &&
               mw.sidebar_.queue_origin_row() < 0 && !app.has_queue_origin(),
           "queue=" + std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));
        // End of queue: next on the last row stops cleanly, keeps the queue.
        app.queue_.set_items({ f.lib[0], f.lib[1] }, 1);
        app.update_current_row();
        app.settings_.autoplay_youtube = false;
        app.next_track();
        qc("E.end_of_queue_next_stops",
           app.queue_.size() == 2 && app.queue_.current_index() == 1 &&
               !app.radio_active() && app.status_error_.empty(),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // prev at position 0 from last row moves to row 0; prev mid-track
        // (>3s) restarts the current track instead.
        app.error_skip_streak_ = 0;
        app.prev_track();
        qc("E.prev_track_moves_previous", app.queue_.current_index() == 0,
           "cur=" + std::to_string(app.queue_.current_index()));
        app.queue_.set_current(1);
        f.set_player_state(PlayerState::Playing, 5.0, 100.0);
        // Player worker threads already exited on quit_; allow the in-memory
        // seek request path only for this call (no worker consumes it).
        {
            std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
            app.player_.impl_->quit_ = false;
        }
        app.prev_track();
        {
            std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
            app.player_.impl_->quit_ = true;
        }
        qc("E.prev_track_restarts_when_gt3s",
           app.queue_.current_index() == 1 &&
               app.player_.info_fast().position_sec == 0.0,
           "cur=" + std::to_string(app.queue_.current_index()) + " pos=" +
               std::to_string(app.player_.info_fast().position_sec));
        // toggle_play_pause paused/resume toggles player state.
        f.set_player_state(PlayerState::Playing, 10.0, 100.0);
        app.toggle_play_pause();
        const bool paused = app.player_state() == PlayerState::Paused;
        app.toggle_play_pause();
        const bool resumed = app.player_state() == PlayerState::Playing;
        qc("E.toggle_play_pause_pause_resume", paused && resumed,
           "paused=" + std::to_string(paused) + " resumed=" + std::to_string(resumed));
        // Radio single-station Stop clears the queue and origin.
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        const bool radio_playing = app.radio_active() && app.queue_.size() == 1 &&
                                   app.has_queue_origin();
        app.stop_playback();
        qc("E.radio_stop_clears_queue_and_origin",
           radio_playing && !app.radio_active() && app.queue_.size() == 0 &&
               !app.has_queue_origin() && app.queue_header_title() == L"Queue",
           "playing=" + std::to_string(radio_playing) + " queue=" +
               std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));
    }

    // ---- E6: autoplay section semantics -----------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.settings_.autoplay_youtube = true;
        const Track y1 = yt_track(kYtB1, L"Neon Synth One", L"Synth Wave", 180.0,
                                  L"Synth Mix 2025");
        const Track y2 = yt_track(kYtB2, L"Neon Synth Two", L"Synth Wave", 200.0,
                                  L"Synth Mix 2025");
        const Track r1 = yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix");
        const Track r2 = yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix");
        const Track r3 = yt_track(kYtR3, L"Rec Three", L"Rec Chan", 170.0, L"Mix");
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.recommended_ = { r1, r2 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        f.set_player_state(PlayerState::Playing, 0.0, 180.0);
        mw.on_queue_changed();
        mw.on_playback_changed();
        mw.layout();
        const TransportState st = app.transport_state();
        const bool order_user_only = app.queue_.order().size() == 2;
        qc("E.autoplay_separate_from_user_queue",
           app.queue_.size() == 2 && app.queue_.order().size() == 2 &&
               order_user_only && app.autoplay_size() == 2 &&
               app.autoplay_track(0) && app.autoplay_track(0)->path == r1.path &&
               app.autoplay_seed_title() == L"Neon Synth One" &&
               st.up_next == std::wstring(L"\u221E Next: Rec One \u203A"),
           "queue=" + std::to_string(app.queue_.size()) + " autoplay=" +
               std::to_string(app.autoplay_size()) + " up_next=" + to_utf8(st.up_next));
        // Sidebar displays the autoplay section below my queue (own header).
        int auto_headers = 0;
        int auto_rows = 0;
        bool seed_label_ok = false;
        for (const auto& dr : mw.playlist_.display_rows_) {
            if (dr.autoplay_header) {
                ++auto_headers;
                seed_label_ok = dr.label == L"Neon Synth One";
            }
            if (!dr.header && dr.autoplay_index >= 0)
                ++auto_rows;
        }
        qc("E.autoplay_section_rows_and_header",
           auto_headers == 1 && auto_rows == 2 && seed_label_ok &&
               app.queue_.size() == 2,
           "headers=" + std::to_string(auto_headers) + " rows=" +
               std::to_string(auto_rows));
        f.paint("E.autoplay_section_png", L"e_autoplay_section.png");
        // Header click collapses to header-only; persisted, switch still works,
        // and clicking again expands the recommendation rows back.
        const POINT hdr_pt = find_playlist_point(app, mw, PlaylistHit::AutoplayHeader, -1);
        qc("E.autoplay_header_hit", hdr_pt.x >= 0, "hdr_pt=" + std::to_string(hdr_pt.x));
        if (hdr_pt.x >= 0) {
            qa_click(mw, hdr_pt, false, false);
            mw.layout();
            const AppSettings restored = settings_from_ini(settings_to_ini(app.settings_));
            int collapsed_rows = 0;
            int collapsed_headers = 0;
            for (const auto& dr : mw.playlist_.display_rows_) {
                if (dr.autoplay_header)
                    ++collapsed_headers;
                if (!dr.header && dr.autoplay_index >= 0)
                    ++collapsed_rows;
            }
            qc("E.autoplay_collapse_header_only_persisted",
               app.autoplay_collapsed() && app.settings_.autoplay_collapsed &&
                   restored.autoplay_collapsed && collapsed_headers == 1 &&
                   collapsed_rows == 0 && app.autoplay_size() == 2 &&
                   mw.playlist_.selected_autoplay() == -1,
               "collapsed=" + std::to_string(app.autoplay_collapsed()) + " headers=" +
                   std::to_string(collapsed_headers) + " rows=" +
                   std::to_string(collapsed_rows));
            f.paint("E.autoplay_collapsed_png", L"e_autoplay_collapsed.png");
            // Switch in the collapsed header still toggles autoplay off (and
            // does not expand the section).
            const POINT sw_pt = rect_center(mw.playlist_.autoplay_switch_rect());
            const bool sw_hit = mw.playlist_.hit_test(sw_pt, app.queue_count()).kind ==
                                PlaylistHit::AutoplaySwitch;
            qa_click(mw, sw_pt, false, false);
            qc("E.autoplay_collapsed_switch_toggles",
               sw_hit && !app.settings_.autoplay_youtube && app.autoplay_size() == 0 &&
                   app.autoplay_collapsed(),
               "hit=" + std::to_string(sw_hit) + " on=" +
                   std::to_string(app.settings_.autoplay_youtube) + " auto=" +
                   std::to_string(app.autoplay_size()));
            // Restore enabled + recommendations, then click header to expand.
            app.set_autoplay_enabled(true);
            app.recommended_ = { r1, r2 };
            app.autoplay_seed_title_ = L"Neon Synth One";
            ++app.recommended_revision_;
            mw.on_queue_changed();
            f.paint("E.autoplay_collapsed_restored_png", L"e_autoplay_collapsed_restored.png");
            const POINT hdr_pt2 =
                find_playlist_point(app, mw, PlaylistHit::AutoplayHeader, -1);
            if (hdr_pt2.x >= 0)
                qa_click(mw, hdr_pt2, false, false);
            mw.layout();
            int expanded_rows = 0;
            for (const auto& dr : mw.playlist_.display_rows_)
                if (!dr.header && dr.autoplay_index >= 0)
                    ++expanded_rows;
            // Transport single click while collapsed expands + reveals/flashes;
            // transport double click plays the first recommendation directly.
            app.set_autoplay_collapsed(true);
            mw.layout();
            const POINT up_pt = rect_center(mw.transport_.rc_info_);
            mw.on_mouse_down(up_pt);
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_up(up_pt);
            mw.mouse_button_state_ = 0;
            const ULONGLONG deadline = mw.upnext_click_deadline_ms_;
            const bool single_ok = deadline != 0 &&
                                   mw.consume_upnext_pending_click(deadline + 1) &&
                                   mw.autoplay_flash_index_ == 0 &&
                                   !app.autoplay_collapsed() && app.queue_.current() &&
                                   app.queue_.current()->path == y2.path &&
                                   app.autoplay_size() == 2;
            app.set_autoplay_collapsed(true);
            mw.layout();
            qa_dblclick(mw, up_pt);
            qc("E.autoplay_collapsed_transport_controls",
               hdr_pt2.x >= 0 && expanded_rows == 2 && single_ok &&
                   app.queue_.current() && app.queue_.current()->path == r1.path &&
                   app.queue_.size() == 3 && app.autoplay_size() == 1 &&
                   mw.upnext_click_deadline_ms_ == 0,
               "hdr2=" + std::to_string(hdr_pt2.x) + " rows=" +
                   std::to_string(expanded_rows) + " single=" +
                   std::to_string(single_ok) + " cur=" +
                   to_utf8(app.queue_.current() ? app.queue_.current()->path : L""));
            // Restore the shared fixture for the checks that follow.
            app.set_autoplay_collapsed(false);
            app.queue_.set_items({ y1, y2 }, 1);
            app.update_current_row();
            app.recommended_ = { r1, r2 };
            app.autoplay_seed_title_ = L"Neon Synth One";
            ++app.recommended_revision_;
            mw.on_queue_changed();
            mw.on_playback_changed();
            mw.layout();
        }
        {
            const RECT hdr = mw.playlist_.header_rect();
            const RECT title = mw.playlist_.title_rect();
            const RECT sub = mw.playlist_.subtitle_rect();
            qc("E.queue_header_counts_subtitle_second_line",
               sub.left == title.left && sub.top >= (hdr.top + hdr.bottom) / 2 - 1 &&
                   sub.bottom <= hdr.bottom && sub.right <= hdr.right &&
                   hdr.bottom - hdr.top > 40,
               "hdr=" + std::to_string(hdr.top) + ".." + std::to_string(hdr.bottom) +
                   " title=" + std::to_string(title.left) + "," + std::to_string(title.top) +
                   " sub=" + std::to_string(sub.left) + "," + std::to_string(sub.top) + ".." +
                   std::to_string(sub.bottom));
        }
        // Double-click an autoplay row promotes it to my queue and plays it.
        const POINT auto_pt = find_playlist_point(app, mw, PlaylistHit::AutoplayRow, 0);
        qc("E.autoplay_row_hit", auto_pt.x >= 0, "pt=" + std::to_string(auto_pt.x));
        if (auto_pt.x >= 0) {
            mw.on_mouse_dblclk(auto_pt);
            qc("E.autoplay_dblclick_promotes_and_plays",
               app.queue_.size() == 3 && app.queue_.current_index() == 2 &&
                   app.queue_.current() && app.queue_.current()->path == r1.path &&
                   app.autoplay_size() == 1 &&
                   app.autoplay_track(0) && app.autoplay_track(0)->path == r2.path,
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " auto=" +
                   std::to_string(app.autoplay_size()));
        }
        // Hover Add-to-Queue icon / promote one row.
        const int promoted = app.promote_autoplay_row(0);
        qc("E.autoplay_promote_to_queue",
           promoted == 3 && app.queue_.size() == 4 && app.autoplay_size() == 0 &&
               app.queue_.current_index() == 2,
           "promoted=" + std::to_string(promoted) + " queue=" +
               std::to_string(app.queue_.size()));
        // Discard removes it and records the id for this session.
        app.recommended_ = { r2, r3 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        app.discard_autoplay_row(0);
        qc("E.autoplay_discard_row",
           app.autoplay_size() == 1 && app.autoplay_track(0) &&
               app.autoplay_track(0)->path == r3.path &&
               app.autoplay_discarded_.size() == 1 &&
               app.autoplay_discarded_.front() == kYtR2,
           "auto=" + std::to_string(app.autoplay_size()));
        // OFF drops pending recommendations without interrupting playback.
        app.recommended_ = { r2, r3 };
        ++app.recommended_revision_;
        mw.on_queue_changed();
        f.set_player_state(PlayerState::Playing, 20.0, 180.0);
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        app.set_autoplay_enabled(false);
        mw.layout();
        int auto_headers_off = 0;
        for (const auto& dr : mw.playlist_.display_rows_)
            if (dr.autoplay_header)
                ++auto_headers_off;
        const POINT off_hdr = find_playlist_point(app, mw, PlaylistHit::AutoplayHeader, -1);
        qc("E.autoplay_off_drops_pending_keeps_playback",
           !app.settings_.autoplay_youtube && app.autoplay_size() == 0 &&
               app.recommended_.empty() && auto_headers_off == 1 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, PlayerState::Playing) &&
               app.transport_state().up_next ==
                   std::wstring(L"\u221E Next: Rec Two \u203A") &&
               app.youtube_imports_.empty() && app.youtube_downloads_.empty() &&
               app.youtube_streams_.empty(),
           "auto=" + std::to_string(app.autoplay_size()) + " headers=" +
               std::to_string(auto_headers_off) + " state=" +
               std::to_string(static_cast<int>(app.player_state())) +
               " hdr_pt=" + std::to_string(off_hdr.x) + " up=" +
                to_utf8(app.transport_state().up_next) + " q=" +
                std::to_string(app.queue_.size()) + " cur=" +
                std::to_string(app.queue_.current_index()) + " imp=" +
                std::to_string(app.youtube_imports_.size()) + " dl=" +
                std::to_string(app.youtube_downloads_.size()) + " st=" +
                std::to_string(app.youtube_streams_.size()));
        qc("E.autoplay_header_stays_without_recs",
           auto_headers_off == 1 && off_hdr.x >= 0 && app.queue_.size() > 0,
           "headers=" + std::to_string(auto_headers_off) + " hdr_pt=" +
               std::to_string(off_hdr.x));
        // Natural end with autoplay ON and recommendations promotes first.
        app.settings_.autoplay_youtube = true;
        app.autoplay_failed_for_.clear();
        app.recommended_ = { r1, r2 };
        app.autoplay_seed_title_ = L"Neon Synth Two";
        ++app.recommended_revision_;
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.advance_and_play(true);
        qc("E.autoplay_natural_end_promotes_first",
           app.queue_.size() == 3 && app.queue_.current_index() == 2 &&
               app.queue_.current() && app.queue_.current()->path == r1.path &&
               app.autoplay_size() == 1 && app.youtube_imports_.empty(),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " auto=" +
               std::to_string(app.autoplay_size()));
        // Natural end with autoplay OFF stops (no fetch).
        app.set_autoplay_enabled(false);
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.advance_and_play(true);
        qc("E.autoplay_off_natural_end_stops_no_fetch",
           app.queue_.size() == 2 && app.queue_.current_index() == 1 &&
               app.autoplay_size() == 0 && app.youtube_imports_.empty() &&
               app.status_error_.empty() && app.status_note_.empty(),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " imports=" +
               std::to_string(app.youtube_imports_.size()));
        // Radio never shows autoplay rows.
        app.radio_active_ = true;
        app.recommended_ = { r1 };
        qc("E.autoplay_hidden_during_radio", app.autoplay_size() == 0,
           "auto=" + std::to_string(app.autoplay_size()));
        app.radio_active_ = false;
    }

    // ---- E8: recommended go-to-song + transport line click ----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.settings_.autoplay_youtube = true;
        const Track y1 = yt_track(kYtB1, L"Neon Synth One", L"Synth Wave", 180.0,
                                  L"Synth Mix 2025");
        const Track r1 = yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix");
        const Track r2 = yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix");
        const Track r3 = yt_track(kYtR3, L"Rec Three", L"Rec Chan", 170.0, L"Mix");
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 10.0, 199.0);
        app.queue_.set_items({ y1 }, 0);
        app.update_current_row();
        app.capture_queue_origin();
        app.recommended_ = { r1, r2, r3 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        app.promote_autoplay_row(0, true); // r1 current; r2/r3 remain pending
        mw.layout();
        qc("E.recommended_transport_line_after_promote",
           app.queue_.current() && app.queue_.current()->path == r1.path &&
               app.autoplay_size() == 2 &&
               app.transport_state().up_next ==
                   std::wstring(L"\u221E Next: Rec Two \u203A"),
           "cur=" + std::to_string(app.queue_.current_index()) + " auto=" +
               std::to_string(app.autoplay_size()) + " up_next=" +
               to_utf8(app.transport_state().up_next));

        // Single click: deferred reveal/flash, does not start playback.
        const POINT up_pt = rect_center(mw.transport_.rc_info_);
        const bool up_hit =
            mw.transport_.hit_test(up_pt, app.transport_state()) == TransportControl::UpNext;
        mw.on_mouse_down(up_pt);
        mw.mouse_button_state_ = MK_LBUTTON;
        mw.on_mouse_up(up_pt);
        mw.mouse_button_state_ = 0;
        const ULONGLONG deadline = mw.upnext_click_deadline_ms_;
        const bool deferred = deadline != 0 && mw.autoplay_flash_index_ == -1 &&
                              app.queue_.current() && app.queue_.current()->path == r1.path;
        const bool consumed =
            mw.consume_upnext_pending_click(deadline + 1) && mw.autoplay_flash_index_ == 0;
        qc("E.upnext_single_click_defers_ping_no_play",
           up_hit && deferred && consumed && mw.upnext_click_deadline_ms_ == 0 &&
               mw.autoplay_flash_index_ == 0 &&
               app.autoplay_size() == 2 && app.queue_.current() &&
               app.queue_.current()->path == r1.path,
           "hit=" + std::to_string(up_hit) + " deadline=" + std::to_string(deadline) +
               " flash=" + std::to_string(mw.autoplay_flash_index_));

        // Double click: plays Rec Two without flashing; Rec Three stays pending.
        qa_dblclick(mw, up_pt);
        qc("E.upnext_double_click_plays_recommendation_no_flash",
           app.queue_.current() && app.queue_.current()->path == r2.path &&
               app.autoplay_size() == 1 && app.autoplay_track_at(0) &&
               app.autoplay_track_at(0)->path == r3.path &&
               mw.upnext_click_deadline_ms_ == 0 && mw.autoplay_flash_index_ == -1 &&
               mw.autoplay_flash_until_ms_ == 0,
           "cur=" + std::to_string(app.queue_.current_index()) + " auto=" +
               std::to_string(app.autoplay_size()) + " flash=" +
               std::to_string(mw.autoplay_flash_index_));

        // Go to song on the promoted recommendation opens the main-pane
        // recommended view with that song + following recommendations.
        const bool went = mw.go_to_playing_origin();
        mw.layout();
        qc("E.go_to_song_recommended_opens_main_view",
           went && app.view_mode() == ViewMode::Recommended && app.row_count() == 2 &&
               app.visible_track(0) && app.visible_track(0)->path == r2.path &&
               app.visible_track(1) && app.visible_track(1)->path == r3.path &&
               mw.track_list_.selected_rows() == std::vector<int>{ 0 } &&
               app.queue_.current() && app.queue_.current()->path == r2.path &&
               mw.sidebar_.tab() == SidebarTab::YouTube && app.youtube_view_active() &&
               app.breadcrumb_segments() == std::vector<std::wstring>{ L"Recommended for you" },
           "went=" + std::to_string(went) + " mode=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " tab=" +
               std::to_string(static_cast<int>(mw.sidebar_.tab())));
        f.paint("E.recommended_main_view_png", L"e_recommended_main_view.png");

        // Double-click the following recommendation in that view promotes/plays it.
        const POINT rec_pt = row_point(mw, 1);
        qa_dblclick(mw, rec_pt);
        mw.layout();
        qc("E.recommended_view_plays_next_recommendation",
           app.queue_.current() && app.queue_.current()->path == r3.path &&
               app.autoplay_size() == 0 && app.view_mode() == ViewMode::Recommended &&
               app.row_count() == 1 && app.visible_track(0) &&
               app.visible_track(0)->path == r3.path,
           "cur=" + std::to_string(app.queue_.current_index()) + " rows=" +
               std::to_string(app.row_count()) + " auto=" +
               std::to_string(app.autoplay_size()));

        // Unified next resolver: single loose YouTube song, loading text, and
        // recommendations arriving while paused update the same line.
        {
            Fixture g;
            App& ga = g.app;
            ga.settings_.autoplay_youtube = true;
            const Track lone = yt_track(kYtB1, L"Lone Song", L"Artist", 180.0);
            ga.queue_.set_shuffle(false);
            ga.queue_.set_repeat(RepeatMode::Off);
            ga.queue_.set_items({ lone }, 0);
            ga.recommended_.clear();
            ga.autoplay_failed_for_.clear();
            ga.autoplay_pending_for_.clear();
            g.set_player_state(PlayerState::Paused, 30.0, 180.0);
            const std::wstring loading = ga.transport_state().up_next;
            const bool loading_kind =
                ga.decide_next_playback(false).kind ==
                App::NextDecision::LoadingRecommendations;
            auto state = std::make_shared<App::YouTubePendingImport>();
            state->id = std::wstring(L"RD") + kYtB1;
            state->url = L"https://www.youtube.com/playlist?list=RD" + std::wstring(kYtB1);
            state->save = false;
            state->open_after = false;
            state->autoplay = true;
            state->autoplay_for = kYtB1;
            state->autoplay_seed_title = L"Lone Song";
            state->playlist.id = state->id;
            state->playlist.url = state->url;
            state->playlist.title = L"Lone Mix";
            state->playlist.entries = {
                yt_entry(kYtR2, L"Paused Rec", L"Rec Chan", 160.0)
            };
            state->ok = true;
            state->done = true;
            ga.youtube_imports_.push_back(state);
            ga.drain_youtube_imports();
            const std::wstring arrived = ga.transport_state().up_next;
            const bool paused_still =
                g.app.player_state() == PlayerState::Paused;
            qc("E.next_line_single_loading_and_paused_arrival",
               loading_kind && loading == L"\u221E Finding recommendations\u2026" &&
                   arrived == L"\u221E Next: Paused Rec \u203A" && paused_still,
               "loading=" + to_utf8(loading) + " arrived=" + to_utf8(arrived));
        }

        // Shuffle active at the last track of the play order: Next line and
        // Next action agree (recommendation), and Next promotes that same rec.
        {
            Fixture g;
            App& ga = g.app;
            ga.settings_.autoplay_youtube = true;
            ga.settings_.shuffle = true;
            const Track a = yt_track(kYtB1, L"Shuffle A", L"Artist", 180.0);
            const Track b = yt_track(kYtB2, L"Shuffle B", L"Artist", 181.0);
            const Track c = yt_track(kYtB3, L"Shuffle C", L"Artist", 182.0);
            ga.queue_.set_shuffle(true);
            ga.queue_.set_repeat(RepeatMode::Off);
            ga.queue_.set_items({ a, b, c }, 0);
            for (int guard = 0; guard < 10 && ga.queue_.advance(false); ++guard) {
            }
            ga.autoplay_failed_for_.clear();
            ga.recommended_ = { yt_track(kYtR3, L"Shuffle Rec", L"Rec", 170.0) };
            ga.autoplay_seed_title_ = L"Shuffle Seed";
            ++ga.recommended_revision_;
            const std::wstring line = ga.transport_state().up_next;
            const App::NextDecision decision = ga.decide_next_playback(false);
            const bool decision_ok =
                decision.kind == App::NextDecision::Recommendation &&
                decision.track && decision.track->path ==
                    yt_track(kYtR3, L"Shuffle Rec", L"Rec", 170.0).path;
            ga.next_track();
            qc("E.next_line_shuffle_last_matches_next",
               line == L"\u221E Next: Shuffle Rec \u203A" && decision_ok &&
                   ga.queue_.current() && ga.queue_.current()->title == L"Shuffle Rec",
               "line=" + to_utf8(line) + " cur=" +
                   (ga.queue_.current() ? to_utf8(ga.queue_.current()->title)
                                        : std::string("none")));
        }
    }

    // ---- E8b: queue row action buttons ------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.queue_.set_items({ f.lib[0], f.lib[1], f.lib[2], f.lib[3] }, 1);
        app.update_current_row();
        app.settings_.autoplay_youtube = true;
        app.recommended_ = {
            yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix"),
            yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix")
        };
        app.autoplay_seed_title_ = L"Seed";
        ++app.recommended_revision_;
        mw.on_queue_changed();
        mw.layout();
        const size_t count = app.queue_.size();
        const RECT save_q = mw.playlist_.like_rect(0, app);
        const RECT save_rec = mw.playlist_.autoplay_like_rect(0, app);
        const RECT add_rec = mw.playlist_.autoplay_add_rect(0, app);
        const RECT col_rec = mw.playlist_.display_action_column_rect(
            mw.playlist_.display_index_for_autoplay(0), app);
        const bool geometry_ok =
            save_q.right - save_q.left == 32 && save_q.bottom - save_q.top == 32 &&
            save_rec.left == save_q.left && save_rec.right == save_q.right &&
            add_rec.right - add_rec.left == 32 && save_rec.left - add_rec.right == 8 &&
            col_rec.right - col_rec.left == 88;
        qc("E.queue_action_buttons_geometry",
           geometry_ok,
           "save=" + std::to_string(save_q.right - save_q.left) + "x" +
               std::to_string(save_q.bottom - save_q.top) + " gap=" +
               std::to_string(save_rec.left - add_rec.right) + " col=" +
               std::to_string(col_rec.right - col_rec.left));

        mw.playlist_.set_selected(0, count, false);
        const int cur_before = app.queue_.current_index();
        const std::wstring cur_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        const POINT add_pt = rect_center(add_rec);
        qa_click(mw, add_pt, false, false);
        const bool add_click_ok =
            app.autoplay_size() == 1 && app.autoplay_track(0) &&
            app.autoplay_track(0)->path ==
                yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix").path &&
            app.queue_.size() == count + 1 &&
            mw.playlist_.selected() == 0 && app.queue_.current_index() == cur_before &&
            app.queue_.current() && app.queue_.current()->path == cur_path;
        mw.playlist_.set_hover_action(PlaylistSidebar::ActionButton::AddToQueue, 0, true);
        const std::wstring tip_add = mw.playlist_.hover_action_tooltip(app);
        int unsaved_row = -1;
        for (size_t r = 0; r < count; ++r) {
            const Track* t = app.queue_track(r);
            if (t && !app.is_track_liked(*t)) {
                unsaved_row = static_cast<int>(r);
                break;
            }
        }
        mw.playlist_.set_hover_action(PlaylistSidebar::ActionButton::Save,
                                      unsaved_row, false);
        const std::wstring tip_save = mw.playlist_.hover_action_tooltip(app);
        bool save_click_ok = false;
        if (unsaved_row >= 0) {
            const RECT save_b = mw.playlist_.like_rect(unsaved_row, app);
            mw.playlist_.set_selected(0, count, false);
            qa_click(mw, rect_center(save_b), false, false);
            save_click_ok = app.queue_row_is_liked(static_cast<size_t>(unsaved_row)) &&
                            mw.playlist_.selected() == 0 &&
                            app.queue_.current_index() == cur_before &&
                            app.queue_.current() && app.queue_.current()->path == cur_path;
        }
        qc("E.queue_action_buttons_click_and_tooltips",
           add_click_ok && save_click_ok && tip_add == L"Add to queue" &&
               tip_save == L"Save to Liked Songs",
           "add=" + std::to_string(add_click_ok) + " save=" +
               std::to_string(save_click_ok) + " tip=" + to_utf8(tip_add) + "/" +
               to_utf8(tip_save) + " auto=" + std::to_string(app.autoplay_size()) +
               " q=" + std::to_string(app.queue_.size()) + " cnt=" +
               std::to_string(count) + " sel=" + std::to_string(mw.playlist_.selected()) +
               " cur=" + std::to_string(app.queue_.current_index()) + "/" +
               std::to_string(cur_before) + " addhit=" +
               std::to_string(mw.playlist_.autoplay_add_button_at(add_pt, app)));
    }

    // ---- E7: double rapid actions ----------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        // Double-click library row twice quickly -> one track, not duplicated.
        qa_dblclick(mw, row_point(mw, 2));
        qa_dblclick(mw, row_point(mw, 2));
        qc("E.rapid_dblclick_library_no_duplicate",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.view_mode() == ViewMode::AllTracks,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Double-click playlist row twice -> whole playlist once.
        app.open_saved_playlist(road);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1));
        qa_dblclick(mw, row_point(mw, 1));
        qc("E.rapid_dblclick_playlist_no_duplicate",
           app.queue_.size() == 3 && app.queue_.current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Double-click queue row twice quickly -> plays once, no duplicates.
        const auto q_before = f.queue_paths();
        const POINT qp = find_queue_point(app, mw, 2);
        if (qp.x >= 0) {
            qa_dblclick(mw, qp);
            qa_dblclick(mw, qp);
        }
        qc("E.rapid_dblclick_queue_row_no_duplicate",
           qp.x >= 0 && app.queue_.size() == 3 && f.queue_paths() == q_before &&
               app.queue_.current_index() == 2,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Two quick Play triggers (Enter twice) -> single-track queue.
        app.set_view_all();
        mw.layout();
        qa_click(mw, row_point(mw, 1), false, false);
        mw.playlist_active_ = false;
        mw.search_focused_ = false;
        mw.on_key_down(VK_RETURN);
        mw.on_key_down(VK_RETURN);
        qc("E.rapid_two_play_actions_no_duplicate",
           app.queue_.size() == 1 && app.view_mode() == ViewMode::AllTracks,
           "queue=" + std::to_string(app.queue_.size()));
        // Two quick Play actions on playlist context menu -> replaced, not
        // appended.
        app.open_saved_playlist(road);
        mw.layout();
        qa_rclick(mw, row_point(mw, 0), L"Play");
        const auto first = f.queue_paths();
        qa_rclick(mw, row_point(mw, 1), L"Play");
        qc("E.rapid_two_context_play_replaces",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
               first.size() == 3,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Rapid double-click on radio station row -> group queue stable.
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        click_tab(f2, 1);
        f2.setup_radio_search();
        mw2.layout();
        qa_dblclick(mw2, row_point(mw2, 0));
        const int first_cur = app2.queue_.current_index();
        qa_dblclick(mw2, row_point(mw2, 0));
        qc("E.rapid_radio_dblclick_no_duplicate",
           app2.queue_.size() == 1 && app2.queue_.current_index() == first_cur &&
               app2.radio_active(),
           "queue=" + std::to_string(app2.queue_.size()));
    }

    // ---- E7: clicking the last visible sidebar row must not scroll -------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 2);
        for (int i = 0; i < 18; ++i) {
            YouTubePlaylist extra;
            extra.id = L"PLextra" + std::to_wstring(i);
            extra.url = L"https://www.youtube.com/playlist?list=PLextra";
            extra.title = L"Extra Playlist " + std::to_wstring(i);
            app.youtube_playlists_.push_back(std::move(extra));
        }
        bool found = false;
        int first_before = -1;
        POINT last_pt{ -1, -1 };
        int slack = -1;
        for (int h = 460; h <= 900 && !found; h += 4) {
            mw.client_h_ = h;
            mw.layout();
            mw.sync_sidebar();
            mw.sidebar_.scroll_rows(-10000);
            for (int step = 0; step < 200; ++step) {
                mw.sidebar_.scroll_rows(0);
                if (!mw.sidebar_.visible_rows_.empty()) {
                    const auto& last = mw.sidebar_.visible_rows_.back();
                    if (static_cast<int>(last.type) == SR_YouTubePlaylistRow) {
                        const int row_slack = static_cast<int>(mw.sidebar_.bounds_.bottom) -
                                              static_cast<int>(last.rect.bottom);
                        if (row_slack >= 0 && row_slack < 6) {
                            first_before = mw.sidebar_.first_row_;
                            last_pt = rect_center(last.rect);
                            slack = row_slack;
                            found = mw.sidebar_.hit_test(last_pt).kind ==
                                        SidebarHit::YouTubePlaylist;
                            break;
                        }
                    }
                }
                const int before = mw.sidebar_.first_row_;
                mw.sidebar_.scroll_rows(1);
                if (mw.sidebar_.first_row_ == before)
                    break;
            }
        }
        if (found)
            qa_click(mw, last_pt, false, false);
        qc("E.sidebar_last_visible_click_keeps_scroll",
           found && mw.sidebar_.first_row_ == first_before,
           "found=" + std::to_string(found) + " before=" + std::to_string(first_before) +
               " after=" + std::to_string(mw.sidebar_.first_row_) + " slack=" +
               std::to_string(slack) + " pt=" + std::to_string(last_pt.x) + "," +
               std::to_string(last_pt.y));
    }
}

} // namespace qaux
