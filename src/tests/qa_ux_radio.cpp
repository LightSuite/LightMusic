#include "qa_ux_common.h"

namespace qaux {

void run_a_radio()
{
    // ---- A2: radio rows / groups -----------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;

        // First visit to the Radio tab shows the tab default (Liked Radios),
        // never a blank main pane.
        const POINT tab_radio_f = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabRadio;
        });
        if (tab_radio_f.x >= 0)
            qa_click(mw, tab_radio_f, false, false);
        qc("A.radio_tab_first_visit_default",
           tab_radio_f.x >= 0 && mw.sidebar_.tab() == SidebarTab::Radio &&
               app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
               app.row_count() == 2 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));

        // Liked Radios sidebar row: click opens the view, double-click plays
        // the collection, right-click menu is Play only.
        qc("A.radio_sidebar_liked_radios_click",
           click_sidebar(mw, [](const SidebarHit& h) { return h.kind == SidebarHit::RadioUser; }) &&
               app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
               app.row_count() == 2 && app.queue_.empty(),
           "rows=" + std::to_string(app.row_count()));
        f.paint("A.radio_liked_view_png", L"a_radio_liked_view.png");

        // Row inside Liked Radios view: single click selects only; double-click
        // queues ONLY that station (UI 3 table: Radio search / Liked Radios).
        const size_t user_rows = app.row_count();
        const std::wstring user_row1_path =
            app.visible_track(1) ? app.visible_track(1)->path : L"";
        qa_click(mw, row_point(mw, 1), false, false);
        qc("A.radio_liked_click_selects_only",
           mw.track_list_.selected_rows() == std::vector<int>{ 1 } && app.queue_.empty(),
           "rows=" + std::to_string(user_rows));
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.radio_liked_dblclick_single_station",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == user_row1_path &&
               app.radio_active() && !app.radio_group_queue() &&
               app.queue_header_title() == L"Queue \u00B7 Liked Radios",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " group=" +
               std::to_string(app.radio_group_queue()) + " header=" +
               to_utf8(app.queue_header_title()));
        f.paint("A.radio_liked_dblclick_png", L"a_radio_liked_dblclick.png");

        // Sidebar Liked Radios double-click plays the whole liked list context.
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        {
            const POINT tab_r2 = find_sidebar(mw2, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabRadio;
            });
            if (tab_r2.x >= 0)
                qa_click(mw2, tab_r2, false, false);
            const POINT rp = find_sidebar(mw2, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioUser;
            });
            if (rp.x >= 0) {
                mw2.mouse_button_state_ = MK_LBUTTON;
                mw2.on_mouse_down(rp);
                mw2.on_mouse_up(rp);
                mw2.mouse_button_state_ = 0;
                mw2.mouse_button_state_ = MK_LBUTTON;
                mw2.on_mouse_dblclk(rp);
                mw2.mouse_button_state_ = 0;
            }
            qc("A.radio_sidebar_liked_radios_dblclick_flow",
               rp.x >= 0 && app2.view_mode() == ViewMode::Radio && app2.radio_user_view() &&
                   app2.queue_.size() == 2 && app2.queue_.current_index() == 0 &&
                   app2.radio_active() && app2.radio_group_queue() &&
                   app2.queue_header_title() == L"Queue \u00B7 Liked Radios",
               "queue=" + std::to_string(app2.queue_.size()) + " cur=" +
                   std::to_string(app2.queue_.current_index()) + " header=" +
                   to_utf8(app2.queue_header_title()));
            f2.paint("A.radio_liked_collection_png", L"a_radio_liked_collection.png");
        }

        // Expand COUNTRIES then first group to reach RadioDefault rows.
        qc("A.radio_sidebar_countries_expand",
           click_sidebar(mw, [](const SidebarHit& h) {
               return h.kind == SidebarHit::CountriesHeader;
           }) && mw.sidebar_.is_section_expanded(SidebarSection::Countries),
           "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Countries)));
        const POINT gh = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RadioGroupHeader && h.fav_group == 0;
        });
        const bool gh_ok = gh.x >= 0;
        if (gh_ok)
            qa_click(mw, gh, false, false);
        const SidebarHit gh_hit = gh_ok ? mw.sidebar_.hit_test(gh) : SidebarHit{};
        qc("A.radio_sidebar_group_expand",
           gh_ok && gh_hit.kind == SidebarHit::RadioGroupHeader && gh_hit.fav_group == 0 &&
               app.view_mode() == ViewMode::Radio && app.radio_group_view() &&
               app.radio_view_group_name() == L"Argentina" &&
               app.queue_.size() == 1, // queue untouched by sidebar group click
           "hit=" + std::to_string(static_cast<int>(gh_hit.kind)) + " group=" +
               to_utf8(app.radio_view_group_name()));

        // Chevron still expands/collapses the inline station list.
        const POINT gh2 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RadioGroupHeader && h.fav_group == 0;
        });
        const SidebarHit gh2_hit = gh2.x >= 0 ? mw.sidebar_.hit_test(gh2) : SidebarHit{};
        if (gh2.x >= 0) {
            const POINT chevron{ gh2_hit.rect.left + 10, (gh2_hit.rect.top + gh2_hit.rect.bottom) / 2 };
            qa_click(mw, chevron, false, false);
            mw.layout();
        }
        const POINT station_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RadioDefault;
        });
        const SidebarHit station_hit = station_pt.x >= 0 ? mw.sidebar_.hit_test(station_pt) : SidebarHit{};
        const int station_flat = static_cast<int>(station_hit.root);
        qc("A.radio_sidebar_station_found",
           station_pt.x >= 0 && station_flat >= 0 &&
               station_flat < static_cast<int>(app.radio_default_count()),
           "flat=" + std::to_string(station_flat) + " title=" +
               (station_flat >= 0 && station_flat < static_cast<int>(app.radio_default_count())
                    ? to_utf8(app.radio_default_tracks()[static_cast<size_t>(station_flat)].title)
                    : std::string()));
        if (station_pt.x >= 0) {
            // Left click selects only: main view/scroll/selection/queue stay
            // untouched.
            app.open_user_radios();
            mw.layout();
            const POINT sp_click = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioDefault;
            });
            const size_t q_before = app.queue_.size();
            const int scroll_before = mw.track_list_.scroll_row();
            const std::vector<int> sel_before = mw.track_list_.selected_rows();
            if (sp_click.x >= 0)
                qa_click(mw, sp_click, false, false);
            qc("A.radio_sidebar_station_click_selects_only",
               sp_click.x >= 0 && app.view_mode() == ViewMode::Radio &&
                   app.radio_user_view() && app.queue_.size() == q_before &&
                   mw.sidebar_.selection_.kind == SidebarSelection::RadioDefault &&
                   mw.sidebar_.selection_.root == static_cast<size_t>(station_flat) &&
                   mw.track_list_.scroll_row() == scroll_before &&
                   mw.track_list_.selected_rows() == sel_before,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
                   std::to_string(static_cast<int>(mw.sidebar_.selection_.kind)) +
                   " queue=" + std::to_string(app.queue_.size()));

            // Back on sidebar station row: right-click menu, no navigation.
            const POINT sp2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioDefault;
            });
            qa_rclick(mw, sp2);
            const std::string sd = describe_menu(g_menu);
            qc("A.radio_sidebar_station_rclick_menu",
               sp2.x >= 0 && sd == radio_row_menu_expected(false) && menu_no_grey(g_menu),
               "menu=" + sd);

            // Double-click plays the station with its group context without
            // changing the main view.
            const RadioCategory* cat = nullptr;
            const int pos = category_for_flat(station_flat, cat);
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(sp2);
            mw.on_mouse_up(sp2);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(sp2);
            mw.mouse_button_state_ = 0;
            const size_t expected_group = cat ? cat->stations.size() : 0;
            qc("A.radio_sidebar_station_dblclick_group_context",
               sp2.x >= 0 && pos >= 0 && cat != nullptr &&
                   app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
                   app.queue_.size() == expected_group && app.radio_active() &&
                   app.radio_group_queue() &&
                   app.queue_.current_index() == pos &&
                   app.queue_.current() && app.queue_.current()->path == cat->stations[pos].url &&
                   app.queue_.track_at(0) &&
                   app.queue_.track_at(0)->path == cat->stations[0].url &&
                   app.queue_origin_title() == cat->name,
               "queue=" + std::to_string(app.queue_.size()) + " expected=" +
                   std::to_string(expected_group) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " expected_cur=" +
                   std::to_string(pos) + " origin=" + to_utf8(app.queue_origin_title()));
            f.paint("A.radio_group_play_png", L"a_radio_group_play.png");
        } else {
            qc("A.radio_sidebar_station_flows", false, "no RadioDefault row found");
        }

        // Sidebar radio group row (type B): double-click opens the group in
        // main only; never downloads or touches the queue.
        {
            const POINT gh_play = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioGroupHeader && h.fav_group == 0;
            });
            const bool gh_play_ok = gh_play.x >= 0;
            const std::vector<std::wstring> q_before_group_row = f.queue_paths();
            const int cur_before_group_row = app.queue_.current_index();
            if (gh_play_ok) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(gh_play);
                mw.on_mouse_up(gh_play);
                mw.mouse_button_state_ = 0;
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_dblclk(gh_play);
                mw.mouse_button_state_ = 0;
            }
            qc("A.radio_sidebar_group_dblclick_no_play",
               gh_play_ok && app.view_mode() == ViewMode::Radio &&
                   app.radio_group_view() && app.radio_view_group_name() == L"Argentina" &&
                   f.queue_paths() == q_before_group_row &&
                   app.queue_.current_index() == cur_before_group_row,
               "group=" + to_utf8(app.radio_view_group_name()) + " queue=" +
                   std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()));
        }

        // Catalog group view: double-click a station row queues the visible
        // group list, current = clicked; menu Play/Add-Liked/Share.
        app.open_radio_group(L"80s");
        const size_t group_rows = app.row_count();
        mw.layout();
        const std::wstring grp_row2_path =
            (group_rows > 2 && app.visible_track(2)) ? app.visible_track(2)->path : L"";
        qc("A.radio_group_view_open",
           app.view_mode() == ViewMode::Radio && app.radio_group_view() && group_rows == 11,
           "rows=" + std::to_string(group_rows));
        if (group_rows > 2) {
            qa_click(mw, row_point(mw, 2), false, false);
            const size_t q_pre = app.queue_.size();
            qc("A.radio_group_click_selects_only",
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
                   app.queue_.size() == q_pre,
               "sel_rows=" + std::to_string(mw.track_list_.selected_rows().size()));
            qa_rclick(mw, row_point(mw, 2));
            const std::string rmenu = describe_menu(g_menu);
            const std::vector<std::wstring> q_before_group = f.queue_paths();
            qc("A.radio_group_station_rclick_menu",
               rmenu == radio_row_menu_expected(false) && f.queue_paths() == q_before_group,
               "menu=" + rmenu);
            qa_dblclick(mw, row_point(mw, 2));
            const auto qp = f.queue_paths();
            qc("A.radio_group_dblclick_visible_group",
               app.queue_.size() == group_rows && app.queue_.current_index() == 2 &&
                   qp.size() == group_rows && qp[2] == grp_row2_path &&
                   app.radio_active() && app.radio_group_queue() &&
                   app.queue_origin_title() == L"80s",
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " origin=" +
                   to_utf8(app.queue_origin_title()));
            f.paint("A.radio_group_view_png", L"a_radio_group_view.png");
        } else {
            qc("A.radio_group_flows", false, "group rows too small");
        }

        // Radio catalog view: visible list is the whole catalog.
        app.open_radio_all();
        const size_t cat_rows = app.row_count();
        mw.layout();
        if (cat_rows > 3) {
            const std::wstring cat_row3_path =
                app.visible_track(3) ? app.visible_track(3)->path : L"";
            qa_dblclick(mw, row_point(mw, 3));
            qc("A.radio_catalog_dblclick_visible_catalog",
               app.queue_.size() == cat_rows && app.queue_.current_index() == 3 &&
                   app.queue_.current() && app.queue_.current()->path == cat_row3_path &&
                   app.radio_active() && app.radio_group_queue() &&
                   app.queue_origin_title() == L"LightMusic Radios",
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " origin=" +
                   to_utf8(app.queue_origin_title()));
        } else {
            qc("A.radio_catalog_dblclick_visible_catalog", false, "catalog too small");
        }

        // Radio search view: play replaces queue with that one station.
        f.setup_radio_search();
        const size_t sr_rows = app.row_count();
        mw.layout();
        const std::wstring sr_row1_path =
            (sr_rows > 1 && app.visible_track(1)) ? app.visible_track(1)->path : L"";
        qa_click(mw, row_point(mw, 1), false, false);
        const size_t q_before_sr = app.queue_.size();
        qc("A.radio_search_click_selects_only",
           mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               app.queue_.size() == q_before_sr,
           "rows=" + std::to_string(sr_rows));
        qa_rclick(mw, row_point(mw, 1));
        const std::string sr_menu = describe_menu(g_menu);
        qc("A.radio_search_rclick_menu",
           sr_menu == radio_row_menu_expected(false), "menu=" + sr_menu);
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.radio_search_dblclick_single_station",
           sr_rows == 2 && app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == sr_row1_path &&
               app.radio_active() && !app.radio_group_queue() &&
               app.queue_header_title() == L"Queue \u00B7 Radio: jazz fm",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " header=" +
               to_utf8(app.queue_header_title()));
        f.paint("A.radio_search_play_png", L"a_radio_search_play.png");

        // Radio collection list (breadcrumb section children): single click
        // opens the group, double-click plays the group context.
        app.open_collection_list(CollectionKind::RadioCountries);
        const size_t cl_rows = app.row_count();
        mw.layout();
        qc("A.radio_collection_list_rows",
           app.view_mode() == ViewMode::CollectionList && cl_rows > 0,
           "rows=" + std::to_string(cl_rows));
        if (cl_rows > 0) {
            qa_click(mw, row_point(mw, 0), false, false);
            const bool opened = app.view_mode() == ViewMode::Radio && app.radio_group_view();
            const std::wstring opened_group = app.radio_view_group_id_;
            const size_t opened_rows = app.row_count();
            // On the collection list the double-click handler (play_list_row)
            // is the play trigger; exercise the handler directly on the list
            // view (a real first click already activated the child row).
            app.open_collection_list(CollectionKind::RadioCountries);
            mw.layout();
            {
                const POINT pt = row_point(mw, 0);
                const TrackListHit hit = mw.track_list_.hit_test(pt, app.row_count());
                mw.on_mouse_dblclk(pt);
                qc("A.radio_collection_row_dblclk_play_list_row",
                   opened && hit.kind == TrackListHit::Row && hit.row == 0 &&
                       app.view_mode() == ViewMode::Radio && app.radio_group_view() &&
                       app.queue_.size() > 1 && app.radio_active() && app.radio_group_queue() &&
                       app.queue_.current_index() == 0,
                   "opened=" + std::to_string(opened) + " group=" + to_utf8(opened_group) +
                       " opened_rows=" + std::to_string(opened_rows) + " view=" +
                       std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
                       std::to_string(app.queue_.size()) + " active=" +
                       std::to_string(app.radio_active()) + " gq=" +
                       std::to_string(app.radio_group_queue()) + " cur=" +
                       std::to_string(app.queue_.current_index()));
            }
        }
    }
}

void run_b_radio()
{
    // ---- B4: radio origin + live transport/tray --------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        app.open_radio_group(L"80s");
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 2));
        const Track* current = app.queue_.current();
        const TransportState st = app.transport_state();
        const TrayPanelState tp = app.tray_panel_state();
        const int radio_hdr = sidebar_origin_click_row(mw, SR_SectionCategories);
        const SidebarMarkerProbe rhp =
            sidebar_marker_probe(mw, radio_hdr, app.theme_.accent);
        qc("B.radio_group_queue_header_origin",
           app.radio_active() && app.radio_group_queue() && app.queue_.size() == 11 &&
               app.queue_.current_index() == 2 &&
               app.queue_header_title() == L"Queue \u00B7 80s" && radio_hdr >= 0 && rhp.present,
           "header=" + to_utf8(app.queue_header_title()) + " origin_row=" +
               std::to_string(mw.sidebar_.queue_origin_row()) +
               " origin_row_type=" +
               (mw.sidebar_.queue_origin_row() >= 0
                    ? std::to_string(static_cast<int>(
                          mw.sidebar_.visible_rows_[static_cast<size_t>(
                              mw.sidebar_.queue_origin_row())]
                              .type))
                    : std::string("na")));
        const std::wstring radio_artist =
            current ? track_queue_subtitle(*current) : std::wstring();
        qc("B.radio_live_transport_and_tray",
           current && st.has_track && st.live &&
               st.now_title == current->title &&
               st.now_artist == radio_artist && st.info_line.empty() &&
               tp.live && tp.title == current->title &&
               tp.artist == radio_artist && tp.origin_text.empty() &&
               tp.status_label == L"Playing" && tp.status_kind == 1,
           "title=" + to_utf8(st.now_title) + " artist=" + to_utf8(st.now_artist) +
               " expected_artist=" + to_utf8(radio_artist) +
               " live=" + std::to_string(st.live) + " tray_live=" + std::to_string(tp.live));
        qc("B.radio_playing_source_marker",
           current &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::RadioDefault &&
               mw.sidebar_.playing_source_.root ==
                   static_cast<size_t>(std::max(
                       0, app.radio_default_index_for_url(current->path))),
           "src_kind=" +
               std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)));
        f.paint("B.radio_group_playing_png", L"b_radio_group_playing.png");
    }

    // ---- B5: radio search single station / liked radios markers ----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        app.settings_.radio_last_searches = { L"jazz fm", L"rock" };
        f.setup_radio_search();
        mw.layout();
        expand_recent_section(mw);
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        const int origin_row = mw.sidebar_.queue_origin_row();
        const bool origin_row_ok =
            origin_row >= 0 &&
            static_cast<int>(mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].type) ==
                SR_LastSearchRow &&
            mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].last_source == 2 &&
            mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].last_index == 0;
        const SidebarMarkerProbe rsp =
            sidebar_marker_probe(mw, origin_row, app.theme_.accent);
        qc("B.radio_search_origin_header_and_recent_row",
           app.queue_.size() == 1 && app.radio_active() && !app.radio_group_queue() &&
               app.queue_header_title() == L"Queue \u00B7 Radio: jazz fm" &&
               mw.sidebar_.has_queue_origin_ && origin_row_ok && rsp.present,
           "header=" + to_utf8(app.queue_header_title()) + " origin_row=" +
               std::to_string(origin_row) + " ok=" + std::to_string(origin_row_ok) +
               " slot_accent=" + std::to_string(rsp.slot_accent) + " right_accent=" +
               std::to_string(rsp.right_accent));
        int other_recent = -1;
        for (int i = 0; i < static_cast<int>(mw.sidebar_.visible_rows_.size()); ++i) {
            const auto& row = mw.sidebar_.visible_rows_[static_cast<size_t>(i)];
            if (static_cast<int>(row.type) == SR_LastSearchRow && row.last_source == 2 &&
                row.last_index != 0)
                other_recent = i;
        }
        qc("B.radio_recent_only_origin_marked",
           origin_row >= 0 && other_recent >= 0 &&
               sidebar_marker_absent(mw, other_recent, app.theme_.accent),
           "other_row=" + std::to_string(other_recent));
        app.open_user_radios();
        app.radio_active_ = true;
        app.radio_track_ = app.radio_user_tracks_.empty() ? Track{} : app.radio_user_tracks_[0];
        app.capture_queue_origin();
        mw.layout();
        mw.sync_sidebar();
        int recent_after = -1;
        for (int i = 0; i < static_cast<int>(mw.sidebar_.visible_rows_.size()); ++i) {
            const auto& row = mw.sidebar_.visible_rows_[static_cast<size_t>(i)];
            if (static_cast<int>(row.type) == SR_LastSearchRow && row.last_source == 2 &&
                row.last_index == 0)
                recent_after = i;
        }
        qc("B.radio_recent_mark_clears_on_other_source",
           recent_after >= 0 &&
               sidebar_marker_absent(mw, recent_after, app.theme_.accent) &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::RadioUser &&
               mw.sidebar_.queue_origin_.kind == SidebarSelection::RadioUser,
           "recent=" + std::to_string(recent_after) + " src=" +
               std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)) +
               " origin=" +
               std::to_string(static_cast<int>(mw.sidebar_.queue_origin_.kind)));
    }
}

} // namespace qaux
