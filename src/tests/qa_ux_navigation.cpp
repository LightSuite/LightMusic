#include "qa_ux_common.h"

namespace qaux {

void run_a_sidebar()
{
    // ---- A4: sidebar rows (playlists/folders/radio/recent) ----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;

        // Right-click sidebar saved playlist: never navigates; menu matches.
        const int road = f.playlist_index(L"Road Trip 2025");
        const POINT rp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
        });
        qa_rclick(mw, rp);
        const std::string d = describe_menu(g_menu);
        qc("A.sidebar_playlist_rclick_no_nav_menu",
           rp.x >= 0 && app.view_mode() == ViewMode::AllTracks && app.queue_.empty() &&
               d == saved_playlist_menu_expected(false) && menu_no_grey(g_menu),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " menu=" + d);

        // Liked Songs system row: Play/Add to Queue only.
        const int liked = f.playlist_index(kLikedSongsName);
        const POINT lp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == liked;
        });
        qa_rclick(mw, lp);
        const std::string dl = describe_menu(g_menu);
        qc("A.sidebar_liked_rclick_menu",
           lp.x >= 0 && dl == saved_playlist_menu_expected(true), "menu=" + dl);

        // Left click opens the playlist view; queue untouched.
        const POINT lp2 = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
        });
        qa_click(mw, lp2, false, false);
        qc("A.sidebar_playlist_left_click_opens",
           app.view_mode() == ViewMode::SavedPlaylist && app.active_saved_playlist() == road &&
               app.row_count() == 3 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));

        // Sidebar folder: right-click menu, no navigation; left click opens.
        const POINT fp = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        qa_rclick(mw, fp);
        const std::string df = describe_menu(g_menu);
        qc("A.sidebar_folder_rclick_no_nav_menu",
           fp.x >= 0 && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road &&
               df == folder_menu_expected(true) && menu_no_grey(g_menu),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " menu=" + df);
        const POINT fp2 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        qa_click(mw, fp2, false, false);
        qc("A.sidebar_folder_left_click_opens",
           app.view_mode() == ViewMode::Folder && app.folder_root_id() == 0 &&
               app.row_count() == 14 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("A.sidebar_folder_view_png", L"a_sidebar_folder_view.png");

        // Folder chevron (type C): double-click toggles once; main view,
        // scroll and selection stay untouched.
        {
            const POINT rf = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
            });
            const SidebarHit rh = rf.x >= 0 ? mw.sidebar_.hit_test(rf) : SidebarHit{};
            const POINT chev{ rh.rect.left + 10, (rh.rect.top + rh.rect.bottom) / 2 };
            const bool chev_hit = rh.rect.right > rh.rect.left &&
                                  mw.sidebar_.hit_test(chev).kind == SidebarHit::Root &&
                                  mw.sidebar_.hit_test(chev).chevron;
            const bool expanded_before = mw.sidebar_.is_expanded(0);
            const int scroll_before = mw.track_list_.scroll_row();
            const std::vector<int> sel_before = mw.track_list_.selected_rows();
            if (chev_hit) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(chev);
                mw.on_mouse_up(chev);
                mw.mouse_button_state_ = 0;
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_dblclk(chev);
                mw.mouse_button_state_ = 0;
            }
            qc("A.sidebar_chevron_dblclick_toggles_once",
               chev_hit && mw.sidebar_.is_expanded(0) != expanded_before &&
                   app.view_mode() == ViewMode::Folder && app.folder_root_id() == 0 &&
                   mw.track_list_.scroll_row() == scroll_before &&
                   mw.track_list_.selected_rows() == sel_before,
               "expanded=" + std::to_string(mw.sidebar_.is_expanded(0)) +
                   " view=" + std::to_string(static_cast<int>(app.view_mode())));
            mw.sidebar_.set_expanded(0, expanded_before);
            mw.layout();
        }

        // Section header (type C): click toggles only the sidebar; main view,
        // scroll and selection are unchanged and pending sidebar play cancels.
        {
            const POINT ph = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::PlaylistsHeader;
            });
            const bool exp_before = mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            const int scroll_before = mw.track_list_.scroll_row();
            const std::vector<int> sel_before = mw.track_list_.selected_rows();
            app.pending_search_action_ = App::PendingSearchAction::Play;
            app.pending_search_query_ = L"pending-row";
            if (ph.x >= 0)
                qa_click(mw, ph, false, false);
            qc("A.sidebar_section_click_main_unchanged",
               ph.x >= 0 &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Playlists) != exp_before &&
                   app.view_mode() == ViewMode::Folder && app.folder_root_id() == 0 &&
                   mw.track_list_.scroll_row() == scroll_before &&
                   mw.track_list_.selected_rows() == sel_before &&
                   app.pending_search_action_ == App::PendingSearchAction::None,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) + " pending=" +
                   std::to_string(static_cast<int>(app.pending_search_action_)));
            if (mw.sidebar_.is_section_expanded(SidebarSection::Playlists) != exp_before)
                mw.sidebar_.toggle_section(SidebarSection::Playlists);
            mw.layout();
        }

        // Sidebar All Tracks menu: Play plays whole library; origin = All Tracks
        // even when another view is open. No navigation.
        app.open_saved_playlist(road);
        mw.layout();
        const POINT ap = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        qa_rclick(mw, ap);
        const std::string da = describe_menu(g_menu);
        qc("A.sidebar_all_tracks_rclick_menu_no_nav",
           ap.x >= 0 && da == "Play | Add to Queue" &&
               app.view_mode() == ViewMode::SavedPlaylist && app.queue_.empty(),
           "menu=" + da);
        const POINT ap2 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        qa_rclick(mw, ap2, L"Play");
        qc("A.sidebar_all_tracks_context_play_whole_library_origin",
           app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_origin_title() == L"All Tracks" &&
               app.queue_header_title() == L"Queue \u00B7 All Tracks" &&
               app.has_queue_origin() &&
               app.queue_origin_selection().kind == SidebarSelection::AllTracks,
           "queue=" + std::to_string(app.queue_.size()) + " origin=" +
               to_utf8(app.queue_header_title()));

        // Sidebar All Tracks double-click: plays whole library from row 0.
        app.open_saved_playlist(road);
        mw.layout();
        const POINT ap3 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        if (ap3.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(ap3);
            mw.on_mouse_up(ap3);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(ap3);
            mw.mouse_button_state_ = 0;
        }
        qc("A.sidebar_all_tracks_dblclick_whole_library",
           ap3.x >= 0 && app.view_mode() == ViewMode::AllTracks &&
               app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_origin_title() == L"All Tracks",
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " origin=" +
               to_utf8(app.queue_origin_title()));

        // Sidebar folder double-click: plays folder, origin = folder leaf.
        app.open_saved_playlist(road);
        mw.layout();
        const POINT fp3 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        if (fp3.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(fp3);
            mw.on_mouse_up(fp3);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(fp3);
            mw.mouse_button_state_ = 0;
        }
        const std::wstring folder_leaf = path_display_name(L"C:\\__lm_render__\\music");
        qc("A.sidebar_folder_dblclick_plays_folder_origin",
           fp3.x >= 0 && app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_origin_title() == folder_leaf &&
               app.queue_header_title() == L"Queue \u00B7 " + folder_leaf &&
               app.queue_origin_selection().kind == SidebarSelection::Root,
           "queue=" + std::to_string(app.queue_.size()) + " origin=" +
               to_utf8(app.queue_origin_title()) + " expected=" + to_utf8(folder_leaf));

        // Sidebar saved playlist double-click (including the name label):
        // opens + plays whole playlist from the start.
        const POINT rp3 = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road &&
                   h.on_name;
        });
        if (rp3.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(rp3);
            mw.on_mouse_up(rp3);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(rp3);
            mw.mouse_button_state_ = 0;
        }
        qc("A.sidebar_playlist_dblclick_whole_from_start",
           rp3.x >= 0 && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.queue_.size() == 3 &&
               app.queue_.current_index() == 0 &&
               app.queue_origin_title() == L"Road Trip 2025",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " origin=" +
               to_utf8(app.queue_origin_title()));

        // Shuffle on: double-clicking a playlist starts from a random track
        // (not always the first one), while the queue still holds the whole
        // playlist.
        {
            app.settings_.shuffle = true;
            const POINT sp_shuf = find_sidebar(mw, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::Playlist &&
                       static_cast<int>(h.playlist) == road && h.on_name;
            });
            std::unordered_set<int> starts;
            bool queue_ok = true;
            for (int i = 0; i < 24; ++i) {
                if (sp_shuf.x >= 0)
                    qa_dblclick(mw, sp_shuf);
                starts.insert(app.queue_.current_index());
                if (app.queue_.size() != 3 || app.queue_.current_index() < 0 ||
                    app.queue_.current_index() >= 3)
                    queue_ok = false;
            }
            qc("A.sidebar_playlist_shuffle_random_start",
               sp_shuf.x >= 0 && queue_ok && starts.size() >= 2 &&
                   app.view_mode() == ViewMode::SavedPlaylist &&
                   app.active_saved_playlist() == road,
               "starts=" + std::to_string(starts.size()) + " queue=" +
                   std::to_string(app.queue_.size()));
            app.settings_.shuffle = false;
        }

        // Sidebar smart list double-click (type B): opens list only; never
        // plays or touches the queue.
        const POINT sp = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::SmartList &&
                   h.smart_kind == SmartGroupKind::Artist;
        });
        const std::vector<std::wstring> q_before_smart = f.queue_paths();
        const int cur_before_smart = app.queue_.current_index();
        if (sp.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(sp);
            mw.on_mouse_up(sp);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(sp);
            mw.mouse_button_state_ = 0;
        }
        qc("A.sidebar_smart_list_dblclick_no_play",
           sp.x >= 0 && app.view_mode() == ViewMode::SmartList &&
               f.queue_paths() == q_before_smart &&
               app.queue_.current_index() == cur_before_smart,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // Sidebar RECENT rows (YouTube songs + radio): click reopens cached
        // results, right-click menu matches contract, never touches queue.
        const POINT tab_yt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabYouTube;
        });
        qa_click(mw, tab_yt, false, false);
        // Inject cached song result for the recent entry.
        app.youtube_song_result_cache_ = { { L"synthwave",
            { yt_track(kYtS1, L"Search Song One", L"Search Chan", 150.0),
              yt_track(kYtS2, L"Search Song Two", L"Search Chan", 160.0) } } };
        mw.layout();
        expand_recent_section(mw);
        const POINT yr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::LastSearch && h.last_source == 0 && h.last_index == 0;
        });
        const std::vector<std::wstring> q_before_recent = f.queue_paths();
        qa_rclick(mw, yr);
        const std::string dry = describe_menu(g_menu);
        qc("A.sidebar_recent_yt_rclick_menu",
           yr.x >= 0 && dry == recent_menu_expected(false) && menu_no_grey(g_menu) &&
               f.queue_paths() == q_before_recent &&
               app.view_mode() != ViewMode::YouTubeSearch,
           "menu=" + dry);
        qa_click(mw, yr, false, false);
        qc("A.sidebar_recent_yt_click_reopens_cached",
           yr.x >= 0 && app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_search_songs() && app.row_count() == 2 &&
               app.youtube_query() == L"synthwave" && !app.youtube_search_running() &&
               f.queue_paths() == q_before_recent && mw.search_focused_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " query=" + to_utf8(app.youtube_query()));

        const POINT tab_radio = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabRadio;
        });
        qa_click(mw, tab_radio, false, false);
        app.radio_result_cache_ = { { L"jazz fm", f.fake_radio_search_tracks() } };
        mw.layout();
        expand_recent_section(mw);
        const POINT rr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::LastSearch && h.last_source == 2 && h.last_index == 0;
        });
        const std::vector<std::wstring> q_before_rr = f.queue_paths();
        qa_rclick(mw, rr);
        const std::string drr = describe_menu(g_menu);
        qc("A.sidebar_recent_radio_rclick_menu",
           rr.x >= 0 && drr == recent_menu_expected(true) && menu_no_grey(g_menu) &&
               f.queue_paths() == q_before_rr &&
               app.view_mode() != ViewMode::RadioSearch,
           "menu=" + drr);
        qa_click(mw, rr, false, false);
        qc("A.sidebar_recent_radio_click_reopens_cached",
           rr.x >= 0 && app.view_mode() == ViewMode::RadioSearch &&
               app.row_count() == 2 && app.radio_query() == L"jazz fm" &&
               !app.radio_search_running() && f.queue_paths() == q_before_rr &&
               mw.search_focused_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));

        // YouTube playlist-search recent row is type B: click shows results;
        // double-click does not open the first playlist, change view or touch
        // the queue. Song-search recent rows stay A.
        {
            const POINT tab_yt2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabYouTube;
            });
            qa_click(mw, tab_yt2, false, false);
            Track mix;
            mix.path = L"https://www.youtube.com/playlist?list=PLsaved0001";
            mix.title = L"Synth Mix 2025";
            mix.artist = L"Channel Saved";
            app.youtube_playlist_result_cache_ = { { L"mixes", { mix } } };
            mw.layout();
            const POINT ypr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::LastSearch && h.last_source == 1 &&
                       h.last_index == 0;
            });
            const std::vector<std::wstring> q_before_ypr = f.queue_paths();
            qa_click(mw, ypr, false, false);
            const bool open_ok = ypr.x >= 0 && app.view_mode() == ViewMode::YouTubeSearch &&
                                 !app.youtube_search_songs() &&
                                 app.youtube_query() == L"mixes" && app.row_count() == 1;
            qa_dblclick(mw, ypr);
            qc("A.sidebar_recent_yt_playlist_dblclick_no_play",
               open_ok && app.view_mode() == ViewMode::YouTubeSearch &&
                   !app.youtube_search_songs() && app.youtube_query() == L"mixes" &&
                   f.queue_paths() == q_before_ypr,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) +
                   " queue=" + std::to_string(app.queue_.size()) +
                   " query=" + to_utf8(app.youtube_query()));
            const POINT tab_radio_back = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabRadio;
            });
            qa_click(mw, tab_radio_back, false, false);
            mw.layout();
        }

        // Headers: only the four tree headers have Collapse/Expand All; the
        // other section headers and tabs have no menu and never fold/play.
        {
            // Radio tab: MY RADIOS header / RECENT header no menu.
            const POINT my_radio = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::None;
            });
            // Use direct header rects via rows to probe coordinates when the
            // hit kind deliberately maps to None.
            auto row_header_point = [&](int row_type_int) -> POINT {
                for (const auto& row : mw.sidebar_.visible_rows_) {
                    if (static_cast<int>(row.type) == row_type_int) {
                        const POINT pt{ row.rect.left + 80,
                                        (row.rect.top + row.rect.bottom) / 2 };
                        if (pt.y >= mw.sidebar_.bounds_.top &&
                            pt.y < mw.sidebar_.bounds_.bottom)
                            return pt;
                    }
                }
                return POINT{ -1, -1 };
            };
            (void)my_radio;
            const POINT myrad_hdr = row_header_point(9); // SectionMyRadios
            if (myrad_hdr.x >= 0) {
                qa_rclick(mw, myrad_hdr);
                qc("A.sidebar_my_radios_header_no_menu", g_menu.empty(),
                   "menu_items=" + std::to_string(g_menu.size()) + " message=" +
                       describe_menu(g_menu));
            } else {
                qc("A.sidebar_my_radios_header_no_menu", false, "header not found");
            }
            const POINT rec_hdr = row_header_point(11); // SectionRecent
            if (rec_hdr.x >= 0) {
                qa_rclick(mw, rec_hdr);
                qc("A.sidebar_recent_header_no_menu", g_menu.empty(),
                   "menu_items=" + std::to_string(g_menu.size()) + " message=" +
                       describe_menu(g_menu));
            } else {
                qc("A.sidebar_recent_header_no_menu", false, "header not found");
            }
            // COUNTRIES/CATEGORIES headers: only Collapse All / Expand All.
            const POINT countries = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::CountriesHeader;
            });
            const bool exp_before = mw.sidebar_.is_section_expanded(SidebarSection::Countries);
            qa_rclick(mw, countries);
            const std::string dtree = describe_menu(g_menu);
            qc("A.sidebar_countries_header_menu",
               countries.x >= 0 && dtree == "Collapse All | Expand All" && menu_no_grey(g_menu) &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Countries) == exp_before,
               "menu=" + dtree);
            const POINT countries2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::CountriesHeader;
            });
            qa_rclick(mw, countries2, L"Expand All");
            qc("A.sidebar_countries_expand_all_action",
               mw.sidebar_.is_section_expanded(SidebarSection::Countries),
               "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Countries)));
            const POINT categories = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::CategoriesHeader;
            });
            qa_rclick(mw, categories);
            qc("A.sidebar_categories_header_menu",
               categories.x >= 0 && describe_menu(g_menu) == "Collapse All | Expand All",
               "menu=" + describe_menu(g_menu));
            // Tabs have no menu.
            const POINT t_yt = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabYouTube;
            });
            qa_rclick(mw, t_yt);
            qc("A.sidebar_tabs_no_menu", t_yt.x >= 0 && g_menu.empty(),
               "menu_items=" + std::to_string(g_menu.size()));
            // YouTube tab headers.
            qa_click(mw, t_yt, false, false);
            const POINT yt_hdr = row_header_point(17); // SectionYouTube
            if (yt_hdr.x >= 0) {
                qa_rclick(mw, yt_hdr);
                qc("A.sidebar_youtube_header_no_menu", g_menu.empty(),
                   "menu=" + describe_menu(g_menu));
            } else {
                qc("A.sidebar_youtube_header_no_menu", false, "header not found");
            }
            const POINT favs_hdr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FavsHeader;
            });
            const bool favs_before = mw.sidebar_.is_section_expanded(SidebarSection::Favs);
            qa_rclick(mw, favs_hdr);
            const std::string dfav = describe_menu(g_menu);
            qc("A.sidebar_favs_header_menu",
               favs_hdr.x >= 0 && dfav == "Collapse All | Expand All" &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Favs) == favs_before,
               "menu=" + dfav);
        }
        // Local tab: PLAYLISTS header has no menu; FOLDERS header has the
        // Collapse/Expand menu.
        {
            const POINT tab_local = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabLocal;
            });
            qa_click(mw, tab_local, false, false);
            mw.layout();
            auto local_header_point = [&](int row_type_int) -> POINT {
                for (const auto& row : mw.sidebar_.visible_rows_) {
                    if (static_cast<int>(row.type) == row_type_int) {
                        const POINT pt{ row.rect.left + 80,
                                        (row.rect.top + row.rect.bottom) / 2 };
                        if (pt.y >= mw.sidebar_.bounds_.top &&
                            pt.y < mw.sidebar_.bounds_.bottom)
                            return pt;
                    }
                }
                return POINT{ -1, -1 };
            };
            const POINT lib_hdr = local_header_point(0); // SectionLibrary
            const bool pl_expanded_before =
                mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            qa_rclick(mw, lib_hdr);
            qc("A.sidebar_library_header_no_menu",
               lib_hdr.x >= 0 && g_menu.empty() &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Playlists) ==
                       pl_expanded_before,
               "menu=" + describe_menu(g_menu));
            const POINT pl_hdr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::PlaylistsHeader;
            });
            const bool expanded_before = mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            qa_rclick(mw, pl_hdr);
            qc("A.sidebar_playlists_header_no_menu",
               pl_hdr.x >= 0 && g_menu.empty() &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Playlists) == expanded_before,
               "menu=" + describe_menu(g_menu));
            const POINT folders_hdr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FoldersHeader;
            });
            qa_rclick(mw, folders_hdr);
            const std::string dfold = describe_menu(g_menu);
            qc("A.sidebar_folders_header_menu",
               folders_hdr.x >= 0 && dfold == "Collapse All | Expand All",
               "menu=" + dfold);
            const POINT folders_hdr2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FoldersHeader;
            });
            qa_rclick(mw, folders_hdr2, L"Collapse All");
            qc("A.sidebar_folders_collapse_all_action",
               !mw.sidebar_.is_section_expanded(SidebarSection::Folders),
               "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Folders)));
        }
    }
}

void run_b_restored()
{
    // ---- B6: restored origin survives restart (no player, no view) -------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        // Simulate a fresh process: queue loaded, player stopped, origin
        // restored from session.dat metadata.
        app.queue_.set_items({ f.lib[1], f.lib[3], f.lib[5] }, 1);
        app.radio_active_ = false;
        app.radio_group_queue_ = false;
        app.view_mode_ = ViewMode::AllTracks;
        app.recompute_view();
        f.set_player_state(PlayerState::Stopped, 0.0, 0.0);
        QueueSession session;
        session.has_origin = true;
        session.origin.kind = static_cast<int>(TabViewKind::SavedPlaylist);
        session.origin.index = road;
        session.origin.title = L"Road Trip 2025";
        app.apply_restored_origin(session);
        mw.layout();
        mw.sync_sidebar();
        const TrayPanelState tp = app.tray_panel_state();
        const int restored_row =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe restored_probe =
            sidebar_marker_probe(mw, restored_row, app.theme_.accent);
        qc("B.restored_origin_header_even_stopped",
           app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               mw.playlist_.queue_title_ == L"Queue \u00B7 Road Trip 2025" &&
               restored_row >= 0 && restored_probe.present &&
               app.queue_origin_selection().kind == SidebarSelection::Playlist &&
               app.has_queue_origin(),
           "header=" + to_utf8(app.queue_header_title()) + " origin_row=" +
               std::to_string(restored_row) + " slot_accent=" +
               std::to_string(restored_probe.slot_accent) + " right_accent=" +
               std::to_string(restored_probe.right_accent));
        qc("B.restored_origin_tray_stopped_fallback",
           tp.has_track && tp.has_origin && tp.origin_text == L"From: Road Trip 2025" &&
               tp.status_label.empty() && tp.player_state == PlayerState::Stopped &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::None,
           "tray_title=" + to_utf8(tp.title) + " origin=" + to_utf8(tp.origin_text) +
               " status=" + to_utf8(tp.status_label));
        f.paint("B.restored_origin_png", L"b_restored_origin.png");
    }
}

// ===========================================================================
// Area C: tab jumps, history, breadcrumbs
// ===========================================================================

void test_area_c()
{
    // ---- C1: tab jumps with/without playback -----------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        const int synth = f.yt_index(L"PLsaved0001");
        const int liked_yt = f.yt_index(kYouTubeLikedPlaylistId);
        // Local view: Road Trip playing/paused.
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Paused, 20.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        const PlayerState pstate = app.player_state();
        qc("C.local_start_view",
           app.view_mode() == ViewMode::SavedPlaylist && app.active_saved_playlist() == road &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               app.queue_.size() == 3 && app.queue_.current_index() == 1,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()));

        // YouTube tab first visit: tab default (Liked Songs playlist), never
        // blank; playback/queue untouched.
        const bool yt_click = click_tab(f, 2);
        qc("C.tab_youtube_first_visit_default",
           yt_click && mw.sidebar_.tab() == SidebarTab::YouTube &&
               app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && app.row_count() == 2 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate) &&
               app.queue_header_title() == L"Queue \u00B7 Road Trip 2025",
           "tab=" + to_utf8(tab_name(mw.sidebar_.tab())) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " active=" +
               std::to_string(app.active_youtube_playlist()) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("C.tab_youtube_first_png", L"c_tab_youtube_first.png");

        // Radio tab first visit: tab default (Liked Radios view).
        const bool radio_click = click_tab(f, 1);
        qc("C.tab_radio_first_visit_default",
           radio_click && mw.sidebar_.tab() == SidebarTab::Radio &&
               app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
               app.row_count() == 2 && f.queue_paths() == q_before &&
               app.queue_.current_index() == cur_before && player_state_is(app, pstate),
           "tab=" + to_utf8(tab_name(mw.sidebar_.tab())) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("C.tab_radio_first_png", L"c_tab_radio_first.png");

        // Back to YouTube restores its remembered view (Liked Songs playlist),
        // then change the YouTube view to Synth Mix 2025.
        const bool yt_back = click_tab(f, 2);
        qc("C.tab_youtube_restores_last_view",
           yt_back && app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && app.row_count() == 2 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_youtube_playlist()) + " rows=" +
               std::to_string(app.row_count()));
        const POINT synth_row = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        const bool synth_ok = synth_row.x >= 0;
        if (synth_ok) {
            qa_click(mw, synth_row, false, false);
            qa_click(mw, row_point(mw, 2), false, false);
        }
        qc("C.tab_youtube_view_changed",
           synth_ok && app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == synth && app.row_count() == 3 &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 },
           "rows=" + std::to_string(app.row_count()));

        // Radio remembered view is still Liked Radios; change it to "80s".
        const bool radio_back = click_tab(f, 1);
        const bool radio_restored =
            radio_back && app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
            app.row_count() == 2 && f.queue_paths() == q_before;
        app.open_radio_group(L"80s");
        mw.layout();
        qc("C.tab_radio_restores_then_changes_view",
           radio_restored && app.view_mode() == ViewMode::Radio &&
               app.radio_group_view() && app.row_count() == 11 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "restored=" + std::to_string(radio_restored) + " rows=" +
               std::to_string(app.row_count()));

        // Local returns to Road Trip with breadcrumb, selection and queue.
        const bool local_back = click_tab(f, 0);
        qc("C.tab_local_restores_view_breadcrumb_selection",
           local_back && mw.sidebar_.tab() == SidebarTab::Local &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3 &&
               crumbs_are(mw, { L"Playlists", L"Road Trip 2025" }) &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()) + " crumbs=" +
               std::to_string(mw.crumbs_.size()));
        f.paint("C.tab_local_back_png", L"c_tab_local_back.png");

        // Returning to YouTube restores Synth Mix + selection row 2.
        const bool yt_back2 = click_tab(f, 2);
        qc("C.tab_youtube_restores_changed_view",
           yt_back2 && app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == synth && app.row_count() == 3 &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_youtube_playlist()) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()));
        // Radio restores "80s".
        const bool radio_back2 = click_tab(f, 1);
        qc("C.tab_radio_restores_changed_view",
           radio_back2 && app.view_mode() == ViewMode::Radio &&
               app.radio_group_view() && app.row_count() == 11 &&
               crumbs_are(mw, { L"Categories", L"80s" }) &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "rows=" + std::to_string(app.row_count()) + " crumbs=" +
               std::to_string(mw.crumbs_.size()));

        // Rapid tab switching: no crash, final view restored, queue intact.
        bool rapid_ok = true;
        const int seq[] = { 2, 1, 0, 2, 1, 0, 2, 1, 0 };
        for (int tab : seq) {
            if (!click_tab(f, tab)) {
                rapid_ok = false;
                break;
            }
        }
        qc("C.rapid_tab_switch",
           rapid_ok && mw.sidebar_.tab() == SidebarTab::Local &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "ok=" + std::to_string(rapid_ok) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
    }

    // ---- C2: history buttons / Alt+arrows / side buttons ------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        const int temp = f.playlist_index(L"Temp Mix");
        // Seed playback + paused state; history navigation must never touch it.
        app.play_saved_playlist(road);
        f.set_player_state(PlayerState::Paused, 12.0, 199.0);
        mw.on_playback_changed();
        mw.layout();
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        const PlayerState pstate = app.player_state();

        // All Tracks: select row 3 and scroll to row 3.
        qa_click(mw, row_point(mw, 3), false, false);
        mw.track_list_.set_scroll_row(3, app.row_count());
        const int scroll_all = mw.track_list_.scroll_row();
        const bool sel_all = mw.track_list_.selected_rows() == std::vector<int>{ 3 };
        // Open Temp Mix via sidebar, select row 1.
        const POINT temp_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == temp;
        });
        qc("C.history_setup",
           sel_all && scroll_all == 3 && temp_pt.x >= 0,
           "scroll=" + std::to_string(scroll_all));
        if (temp_pt.x < 0)
            return;
        qa_click(mw, temp_pt, false, false);
        mw.layout();
        qa_click(mw, row_point(mw, 1), false, false);
        qc("C.history_view_temp",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 },
           "active=" + std::to_string(app.active_saved_playlist()) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " hit=" +
               std::to_string(static_cast<int>(mw.sidebar_.hit_test(temp_pt).kind)) +
               " pt=" + std::to_string(temp_pt.x) + "," + std::to_string(temp_pt.y) +
               " sidebar_tab=" + std::to_string(static_cast<int>(mw.sidebar_.tab())));
        // Open Road Trip via sidebar, select row 2.
        const POINT road_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road;
        });
        qa_click(mw, road_pt, false, false);
        mw.layout();
        qa_click(mw, row_point(mw, 2), false, false);
        qc("C.history_view_road",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               mw.can_go_back(),
           "active=" + std::to_string(app.active_saved_playlist()));

        // Back button: Road Trip -> Temp Mix, selection restored.
        mw.layout();
        const POINT back_pt = rect_center(mw.rc_back_);
        const int back_ctrl = mw.control_at(back_pt);
        qa_click(mw, back_pt, false, false);
        qc("C.history_back_button_restores_selection",
           back_ctrl == static_cast<int>(MainWindow::ID_BACK) &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "ctrl=" + std::to_string(back_ctrl) + " active=" +
               std::to_string(app.active_saved_playlist()) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()));

        // Alt+Left: Temp Mix -> All Tracks, selection + scroll restored.
        key_with_alt(mw, VK_LEFT);
        qc("C.history_alt_left_restores_scroll_selection",
           app.view_mode() == ViewMode::AllTracks &&
               mw.track_list_.selected_rows() == std::vector<int>{ 3 } &&
               mw.track_list_.scroll_row() == 3 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().empty()
                                  ? -1
                                  : mw.track_list_.selected_rows()[0]) +
               " scroll=" + std::to_string(mw.track_list_.scroll_row()));

        // Alt+Right: forward to Temp Mix.
        key_with_alt(mw, VK_RIGHT);
        qc("C.history_alt_right_forward",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_saved_playlist()));

        // Mouse side button XBUTTON2: forward to Road Trip.
        mw.handle(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2), 0);
        qc("C.history_side_button_forward",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_saved_playlist()));
        // Mouse side button XBUTTON1: back to Temp Mix.
        mw.handle(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON1), 0);
        qc("C.history_side_button_back",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 },
           "active=" + std::to_string(app.active_saved_playlist()));
        // Back button to All Tracks, forward button back to Temp Mix.
        mw.layout();
        qa_click(mw, rect_center(mw.rc_back_), false, false);
        const bool at_all = app.view_mode() == ViewMode::AllTracks &&
                            mw.track_list_.selected_rows() == std::vector<int>{ 3 } &&
                            mw.track_list_.scroll_row() == 3;
        mw.layout();
        const POINT fwd_pt = rect_center(mw.rc_forward_);
        const int fwd_ctrl = mw.control_at(fwd_pt);
        qa_click(mw, fwd_pt, false, false);
        qc("C.history_forward_button",
           at_all && fwd_ctrl == static_cast<int>(MainWindow::ID_FORWARD) &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "at_all=" + std::to_string(at_all) + " fwd_ctrl=" + std::to_string(fwd_ctrl));
        // A new view after going back truncates the forward stack.
        mw.layout();
        qa_click(mw, rect_center(mw.rc_back_), false, false);
        const bool back_ok = app.view_mode() == ViewMode::AllTracks;
        const POINT road_pt2 = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road;
        });
        if (road_pt2.x >= 0)
            qa_click(mw, road_pt2, false, false);
        qc("C.history_new_view_truncates_forward",
           back_ok && road_pt2.x >= 0 &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && !mw.can_go_forward() &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "forward=" + std::to_string(mw.can_go_forward()));
    }

    // ---- C3: history skips dead views ------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_smart_group(SmartGroupKind::Artist, L"Aurora Lane", L"");
        const bool group_ok = app.view_mode() == ViewMode::SmartArtist &&
                              app.row_count() == 1;
        app.open_saved_playlist(road);
        mw.layout();
        const size_t history_size_before = mw.history_.size();
        // Remove the only track of the smart group -> the view is dead.
        std::vector<Track> reduced;
        for (const Track& t : f.lib) {
            if (t.artist != L"Aurora Lane")
                reduced.push_back(t);
        }
        app.library_.set_tracks(std::move(reduced));
        app.invalidate_smart_groups();
        const bool back = mw.go_history(-1);
        qc("C.history_skips_dead_view",
           group_ok && back && app.view_mode() == ViewMode::AllTracks &&
               mw.history_.size() == history_size_before - 1 && mw.history_index_ == 0,
           "back=" + std::to_string(back) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " hist=" +
               std::to_string(mw.history_.size()) + " idx=" +
               std::to_string(mw.history_index_));
        const bool fwd = mw.go_history(1);
        qc("C.history_forward_after_dead_skip",
           fwd && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road,
           "fwd=" + std::to_string(fwd) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
    }

    // ---- C4: breadcrumb segments list children in main ------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        const int synth = f.yt_index(L"PLsaved0001");
        const int fav = f.yt_index(L"local_mtv2000");

        // Local saved playlist -> Playlists list.
        app.open_saved_playlist(road);
        const bool saved_crumbs = crumbs_are(mw, { L"Playlists", L"Road Trip 2025" });
        const bool saved_click = click_crumb(f, 0, L"Playlists");
        qc("C.crumb_saved_playlist_lists_children",
           saved_crumbs && saved_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::LocalSavedPlaylists &&
               app.row_count() == 4 && app.list_header() == L"Playlists",
           "crumbs=" + to_utf8(crumbs_are(mw, { L"Playlists" }) ? L"ok" : L"bad") +
               " view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("C.crumb_local_playlists_png", L"c_crumb_local_playlists.png");
        // Single click on a list row opens the child playlist.
        qa_click(mw, row_point(mw, 1), false, false);
        qc("C.collection_list_row_click_opens_child",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3,
           "active=" + std::to_string(app.active_saved_playlist()));

        // Smart list / smart group.
        app.open_smart_list(SmartGroupKind::Artist);
        const bool sl_crumbs = crumbs_are(mw, { L"Library", L"Artists" });
        const bool sl_click = click_crumb(f, 0, L"Library");
        qc("C.crumb_smart_list_library_to_all_tracks",
           sl_crumbs && sl_click && app.view_mode() == ViewMode::AllTracks,
           "crumbs=" + std::to_string(sl_crumbs) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
        app.open_smart_group(SmartGroupKind::Artist, L"Aurora Lane", L"");
        const bool sg_crumbs = crumbs_are(mw, { L"Library", L"Artists", L"Aurora Lane" });
        const bool sg_click1 = click_crumb(f, 1, L"Artists");
        qc("C.crumb_smart_group_kind_lists_groups",
           sg_crumbs && sg_click1 && app.view_mode() == ViewMode::SmartList &&
               app.smart_view_kind() == SmartGroupKind::Artist && app.row_count() >= 1,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        app.open_smart_group(SmartGroupKind::Artist, L"Aurora Lane", L"");
        const bool sg_click0 = click_crumb(f, 0, L"Library");
        qc("C.crumb_smart_group_library_to_all_tracks",
           sg_click0 && app.view_mode() == ViewMode::AllTracks,
           "view=" + std::to_string(static_cast<int>(app.view_mode())));

        // Radio group -> section collection list of its children.
        app.open_radio_group(L"ar");
        const bool rg_crumbs = crumbs_are(mw, { L"Countries", L"Argentina" });
        const bool rg_click = click_crumb(f, 0, L"Countries");
        qc("C.crumb_radio_group_lists_countries",
           rg_crumbs && rg_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RadioCountries &&
               app.row_count() == 6,
           "crumbs=" + std::to_string(rg_crumbs) + " rows=" +
               std::to_string(app.row_count()));
        app.open_radio_group(L"80s");
        const bool rc_crumbs = crumbs_are(mw, { L"Categories", L"80s" });
        const bool rc_click = click_crumb(f, 0, L"Categories");
        qc("C.crumb_radio_group_lists_categories",
           rc_crumbs && rc_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RadioCategories &&
               app.row_count() > 0,
           "crumbs=" + std::to_string(rc_crumbs) + " rows=" +
               std::to_string(app.row_count()));
        app.open_radio_all();
        qc("C.crumb_radio_catalog_single_segment",
           crumbs_are(mw, { L"LightMusic Radios" }),
           "crumbs=" + std::to_string(mw.crumbs_.size()));

        // YouTube saved playlist -> My YouTube list.
        app.open_youtube_playlist(synth);
        const bool yt_crumbs = crumbs_are(mw, { L"My YouTube", L"Synth Mix 2025" });
        const bool yt_click = click_crumb(f, 0, L"My YouTube");
        qc("C.crumb_yt_playlist_lists_saved_playlists",
           yt_crumbs && yt_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::YTSavedPlaylists &&
               app.row_count() == 3 && app.list_header() == L"My YouTube",
           "crumbs=" + std::to_string(yt_crumbs) + " rows=" +
               std::to_string(app.row_count()));
        // YouTube FAVS playlist -> LIGHTMUSIC FAVS > group > playlist.
        app.open_youtube_playlist(fav);
        const bool fav_crumbs = crumbs_are(mw, { L"LIGHTMUSIC FAVS", L"MTV", L"MTV 2000 Hits" });
        const bool fav_click0 = click_crumb(f, 0, L"LIGHTMUSIC FAVS");
        const bool fav_groups = app.view_mode() == ViewMode::CollectionList &&
                                app.collection_kind() == CollectionKind::FavGroups &&
                                app.row_count() >= 1;
        app.open_youtube_playlist(fav);
        const bool fav_click1 = click_crumb(f, 1, L"MTV");
        qc("C.crumb_yt_favs_playlists_and_groups",
           fav_crumbs && fav_click0 && fav_groups && fav_click1 &&
               app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::FavGroupPlaylists &&
               app.row_count() == 1,
           "crumbs=" + std::to_string(fav_crumbs) + " groups=" + std::to_string(fav_groups) +
               " list=" + std::to_string(static_cast<int>(app.collection_kind())) +
               " rows=" + std::to_string(app.row_count()));

        // YouTube preview -> Recent > query > title.
        f.setup_youtube_playlist_search();
        f.simulate_unsaved_playlist_preview();
        const bool pv_crumbs = crumbs_are(mw, { L"Recent", L"mixes", L"Unsaveable Mix" });
        const bool pv_click = click_crumb(f, 1, L"mixes");
        qc("C.crumb_yt_preview_query_restores_search",
           pv_crumbs && pv_click && app.view_mode() == ViewMode::YouTubeSearch &&
               !app.youtube_search_songs() && app.youtube_query() == L"mixes" &&
               app.row_count() == 2 && !app.youtube_search_running(),
           "crumbs=" + std::to_string(pv_crumbs) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.setup_youtube_playlist_search();
        f.simulate_unsaved_playlist_preview();
        const bool pv_recent_click = click_crumb(f, 0, L"Recent");
        qc("C.crumb_yt_preview_recent_lists_recent_searches",
           pv_recent_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RecentYT && app.row_count() >= 2,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        // YouTube search -> Recent list.
        f.setup_youtube_song_search();
        const bool ys_crumbs = crumbs_are(mw, { L"Recent", L"synthwave" });
        const bool ys_click = click_crumb(f, 0, L"Recent");
        qc("C.crumb_yt_search_lists_recent",
           ys_crumbs && ys_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RecentYT &&
               app.row_count() >= 2,
           "crumbs=" + std::to_string(ys_crumbs) + " rows=" +
               std::to_string(app.row_count()));

        // Radio user + radio search -> Recent.
        app.open_user_radios();
        const bool ru_crumbs = crumbs_are(mw, { L"My Radios", L"Liked Radios" });
        const bool ru_click = click_crumb(f, 0, L"My Radios");
        qc("C.crumb_radio_user_my_radios_stays_children_view",
           ru_crumbs && ru_click && app.view_mode() == ViewMode::Radio &&
               app.radio_user_view() && app.row_count() == 2,
           "crumbs=" + std::to_string(ru_crumbs) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
        f.setup_radio_search();
        const bool rs_crumbs = crumbs_are(mw, { L"Recent", L"jazz fm" });
        const bool rs_click = click_crumb(f, 0, L"Recent");
        qc("C.crumb_radio_search_lists_recent",
           rs_crumbs && rs_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RecentRadio &&
               app.row_count() == 1,
           "crumbs=" + std::to_string(rs_crumbs) + " rows=" +
               std::to_string(app.row_count()));
    }

    // ---- C5: tab switch preserves search results (no new fetch) ----------
    {
        Fixture f;
        App& app = f.app;
        f.setup_youtube_song_search();
        const bool yt_before = app.view_mode() == ViewMode::YouTubeSearch &&
                               app.row_count() == 3;
        click_tab(f, 0);
        const bool local_ok = app.view_mode() == ViewMode::AllTracks;
        click_tab(f, 2);
        qc("C.tab_restores_youtube_search_results_no_fetch",
           yt_before && local_ok && app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_search_songs() && app.youtube_query() == L"synthwave" &&
               app.row_count() == 3 && !app.youtube_search_running() &&
               !app.youtube_search_state_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " running=" +
               std::to_string(app.youtube_search_running()));
        f.setup_radio_search();
        const bool radio_before = app.view_mode() == ViewMode::RadioSearch &&
                                  app.row_count() == 2;
        click_tab(f, 0);
        click_tab(f, 1);
        qc("C.tab_restores_radio_search_results_no_fetch",
           radio_before && app.view_mode() == ViewMode::RadioSearch &&
               app.radio_query() == L"jazz fm" && app.row_count() == 2 &&
               !app.radio_search_running() && !app.radio_search_state_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " running=" +
               std::to_string(app.radio_search_running()));
    }
}

void run_d_goto_song()
{
    // ---- D5: "Go to song" (UI §5) single-label menu model + navigation -----
    // One literal label "Go to song" in every menu/source. It takes the user
    // TO THE CURRENTLY PLAYING SONG: restores the queue origin view
    // (Local/Radio/YouTube), marks + centers the origin row in the sidebar
    // (when the origin has a sidebar row) and selects + scrolls the song row.
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto row_selected_and_visible = [&](int row) {
            mw.layout();
            const size_t count = app.row_count();
            if (row < 0 || static_cast<size_t>(row) >= count)
                return false;
            if (mw.track_list_.selected_rows() != std::vector<int>{ row } ||
                mw.track_list_.focus_row() != row)
                return false;
            const RECT rr = mw.track_list_.row_rect(row);
            const RECT rows = mw.track_list_.rows_rect();
            return rr.bottom > rr.top && rr.top >= rows.top && rr.bottom <= rows.bottom;
        };
        const int road = f.playlist_index(L"Road Trip 2025");

        // (a)+(local playlist): Player workspace art right-click while another
        // view is shown -> back to the playlist view, playing row selected.
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 30.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1)); // queue 3, current 1 (Road Trip)
        const std::wstring playing_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        app.set_player_mode(true);
        mw.layout();
        qa_rclick(mw, rect_center(mw.rc_now_playing_));
        const std::string np_player_menu = describe_menu(g_menu);
        qa_rclick(mw, rect_center(mw.rc_now_playing_), L"Go to song");
        const int playing_row = app.find_visible_row_by_path(playing_path);
        const SidebarMark mark_road =
            sidebar_mark_state(mw, SidebarSelection::Playlist, static_cast<size_t>(road));
        qc("D.go_origin_local_playlist_now_playing",
           np_player_menu == now_playing_local_expected(false, true) &&
               menu_no_grey(g_menu) && !app.player_mode() &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && mw.sidebar_.tab() == SidebarTab::Local &&
               mark_road.selected && mark_road.visible && mark_road.centered &&
               playing_row == 1 && row_selected_and_visible(playing_row) &&
               app.queue_.size() == 3 && app.queue_.current_index() == 1,
           "menu=" + np_player_menu + " row=" + std::to_string(playing_row) +
               " mark=" + std::to_string(mark_road.selected) + "/" +
               std::to_string(mark_road.visible) + "/" + std::to_string(mark_road.centered) +
               " delta=" + std::to_string(mark_road.center_delta));

        // (b) playlist view row menu while playing FROM that playlist: label
        // "Go to song"; reveals the playing row (current = 1) even though
        // row 0 is selected/clicked.
        mw.layout();
        qa_click(mw, row_point(mw, 0), false, false);
        qa_rclick(mw, row_point(mw, 0));
        const std::string same_view_menu = describe_menu(g_menu);
        qa_rclick(mw, row_point(mw, 0), L"Go to song");
        const int road_row = app.find_visible_row_by_path(playing_path);
        qc("D.go_origin_playlist_row_same_view",
           same_view_menu == local_track_menu_expected(false, true, true) &&
               menu_no_grey(g_menu) && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && road_row == 1 &&
               row_selected_and_visible(road_row) && app.queue_.current_index() == 1,
           "menu=" + same_view_menu + " row=" + std::to_string(road_row));

        // Local Liked Songs playlist (SavedPlaylist named Liked Songs).
        const int liked_idx = f.playlist_index(kLikedSongsName);
        app.open_saved_playlist(liked_idx);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        const std::wstring liked_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
        const int liked_row_after = app.find_visible_row_by_path(liked_path);
        const SidebarMark mark_liked =
            sidebar_mark_state(mw, SidebarSelection::Playlist, static_cast<size_t>(liked_idx));
        qc("D.go_origin_local_liked_songs",
           menu_has(g_menu, L"Go to song") &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == liked_idx && liked_row_after == 0 &&
               row_selected_and_visible(liked_row_after) && mark_liked.selected &&
               mark_liked.visible && mark_liked.centered,
           "menu=" + describe_menu(g_menu) + " row=" + std::to_string(liked_row_after) +
               " mark=" + std::to_string(mark_liked.selected) + "/" +
               std::to_string(mark_liked.visible) + "/" + std::to_string(mark_liked.centered));

        // Single song from All Tracks -> label "Go to song" (never
        // "Go to song") and selects that track's row in All Tracks.
        app.set_view_all();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 10.0, 243.0);
        qa_dblclick(mw, row_point(mw, 4));
        const std::wstring single_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.open_saved_playlist(road);
        mw.layout();
        app.set_player_mode(true);
        mw.layout();
        qa_rclick(mw, rect_center(mw.rc_now_playing_), L"Go to song");
        const int single_row = app.find_visible_row_by_path(single_path);
        const SidebarMark mark_all = sidebar_mark_state(mw, SidebarSelection::AllTracks);
        qc("D.go_origin_all_tracks_single",
           app.queue_.size() == 1 && app.queue_header_title() == L"Queue \u00B7 All Tracks" &&
               menu_has(g_menu, L"Go to song") &&
               !menu_has(g_menu, L"Go to playlist") && !menu_has(g_menu, L"Go to station") &&
               !menu_has(g_menu, L"Go to collection") &&
               menu_no_grey(g_menu) && !app.player_mode() &&
               app.view_mode() == ViewMode::AllTracks && single_row == 4 &&
               row_selected_and_visible(single_row) && mark_all.selected && mark_all.visible &&
               app.queue_.current_index() == 0,
           "menu=" + describe_menu(g_menu) + " row=" + std::to_string(single_row));

        // (b) inside a playlist view while the queue origin is a DIFFERENT
        // view (All Tracks): item follows the origin ("Go to song") and
        // leaves the open playlist for the origin view.
        app.open_saved_playlist(road);
        mw.layout();
        qa_rclick(mw, row_point(mw, 0));
        const std::string diff_menu = describe_menu(g_menu);
        qa_rclick(mw, row_point(mw, 0), L"Go to song");
        const int single_row2 = app.find_visible_row_by_path(single_path);
        qc("D.go_origin_playlist_row_diff_origin",
           diff_menu.find("Go to > (Artist, Album, Folder) | Go to song") !=
                   std::string::npos &&
               diff_menu.find("Go to playlist") == std::string::npos &&
               diff_menu.find("Go to station") == std::string::npos &&
               diff_menu.find("Go to collection") == std::string::npos &&
               menu_no_grey(g_menu) && app.view_mode() == ViewMode::AllTracks &&
               single_row2 == 4 && row_selected_and_visible(single_row2),
           "menu=" + diff_menu + " row=" + std::to_string(single_row2));

        // Queue row context menu carries the same shared item.
        qa_dblclick(mw, row_point(mw, 1));
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 30.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        const std::wstring road_playing =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        const POINT qp = find_queue_point(app, mw, 2);
        qa_rclick(mw, qp);
        const std::string qmenu = describe_menu(g_menu);
        qa_rclick(mw, qp, L"Go to song");
        const int q_road_row = app.find_visible_row_by_path(road_playing);
        qc("D.go_origin_queue_row_menu",
           qp.x >= 0 && qmenu.find("Go to > (Artist, Album, Folder) | Go to song") !=
                            std::string::npos &&
               menu_no_grey(g_menu) && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && q_road_row == 1 &&
               row_selected_and_visible(q_road_row) && app.queue_.current_index() == 1,
           "menu=" + qmenu + " row=" + std::to_string(q_road_row));

        // Folder origin (sidebar root double-click plays the folder).
        {
            const POINT root_pt = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
            });
            bool played = false;
            if (root_pt.x >= 0) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(root_pt);
                mw.on_mouse_up(root_pt);
                mw.mouse_button_state_ = 0;
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_dblclk(root_pt);
                mw.mouse_button_state_ = 0;
                played = app.queue_.size() == 14 && app.has_queue_origin();
            }
            app.set_view_all();
            mw.layout();
            f.set_player_state(PlayerState::Playing, 20.0, 214.0);
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            mw.layout();
            const Track* cur = app.queue_.current();
            const int frow = cur ? app.find_visible_row_by_path(cur->path) : -1;
            const SidebarMark mark_folder =
                sidebar_mark_state(mw, SidebarSelection::Root, 0, 0, 0);
            qc("D.go_origin_folder",
               played && app.view_mode() == ViewMode::Folder && app.queue_.size() == 14 &&
                   frow >= 0 && row_selected_and_visible(frow) && mark_folder.selected &&
                   mark_folder.visible && mark_folder.centered,
               "played=" + std::to_string(played) + " view=" +
                   std::to_string(static_cast<int>(app.view_mode())) + " row=" +
                   std::to_string(frow) + " mark=" + std::to_string(mark_folder.selected) + "/" +
                   std::to_string(mark_folder.visible) + "/" +
                   std::to_string(mark_folder.centered) + " delta=" +
                   std::to_string(mark_folder.center_delta));
        }

        // Smart group (artist) origin: single song from the group view.
        {
            const std::wstring artist = L"Aurora Lane";
            app.open_smart_group(SmartGroupKind::Artist, artist, L"");
            mw.layout();
            const bool group_rows = app.view_mode() == ViewMode::SmartArtist &&
                                    app.row_count() > 0;
            f.set_player_state(PlayerState::Playing, 10.0, 199.0);
            qa_dblclick(mw, row_point(mw, 0));
            const std::wstring artist_path =
                app.queue_.current() ? app.queue_.current()->path : L"";
            app.set_view_all();
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
            const std::string amenu = describe_menu(g_menu);
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            const int arow = app.find_visible_row_by_path(artist_path);
            qc("D.go_origin_smart_group",
               group_rows && menu_has(g_menu, L"Go to song") &&
                   amenu.find("Go to playlist") == std::string::npos &&
                   amenu.find("Go to station") == std::string::npos &&
                   amenu.find("Go to collection") == std::string::npos &&
                   menu_no_grey(g_menu) && app.view_mode() == ViewMode::SmartArtist &&
                   app.smart_view_name() == artist && arow == 0 &&
                   row_selected_and_visible(arow),
               "menu=" + amenu + " row=" + std::to_string(arow));
        }

        // Deleted origin playlist: index remap keeps the same playlist, and
        // deleting the origin itself drops the origin (item hidden).
        {
            const int temp_idx = f.playlist_index(L"Temp Mix");
            const int empty_idx = f.playlist_index(L"Empty List");
            app.open_saved_playlist(temp_idx);
            mw.layout();
            qa_dblclick(mw, row_point(mw, 0));
            const std::wstring temp_path =
                app.queue_.current() ? app.queue_.current()->path : L"";
            const bool deleted_earlier =
                app.delete_saved_playlist(empty_idx) > 0 &&
                app.has_queue_origin() && app.can_go_to_playing_origin();
            const int temp_now = f.playlist_index(L"Temp Mix");
            app.set_view_all();
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            const int temp_row = app.find_visible_row_by_path(temp_path);
            qc("D.go_origin_deleted_earlier_playlist_remaps",
               deleted_earlier && temp_now >= 0 && app.view_mode() == ViewMode::SavedPlaylist &&
                   app.active_saved_playlist() == temp_now && temp_row == 0 &&
                   row_selected_and_visible(temp_row),
               "deleted=" + std::to_string(deleted_earlier) + " temp_now=" +
                   std::to_string(temp_now) + " active=" +
                   std::to_string(app.active_saved_playlist()));

            const bool deleted_origin = app.delete_saved_playlist(temp_now) > 0;
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
            const std::string dmenu = describe_menu(g_menu);
            qc("D.go_origin_deleted_origin_playlist_hidden",
               deleted_origin && !app.has_queue_origin() && !app.can_go_to_playing_origin() &&
                   app.queue_header_title() == L"Queue" &&
                   !menu_has(g_menu, L"Go to song") &&
                   !menu_has(g_menu, L"Go to playlist") &&
                   !menu_has(g_menu, L"Go to station") &&
                   !menu_has(g_menu, L"Go to collection") && menu_no_grey(g_menu),
               "menu=" + dmenu + " header=" + to_utf8(app.queue_header_title()));
        }

        // Playing track removed from its origin playlist: the view still
        // navigates (origin resolvable), no row can be selected for the gone
        // track; queue/current untouched.
        {
            const int road2 = f.playlist_index(L"Road Trip 2025");
            app.open_saved_playlist(road2);
            mw.layout();
            f.set_player_state(PlayerState::Playing, 40.0, 199.0);
            qa_dblclick(mw, row_point(mw, 1));
            const std::wstring gone =
                app.queue_.current() ? app.queue_.current()->path : L"";
            const auto q_before = f.queue_paths();
            app.remove_tracks_from_current_playlist({ gone });
            app.set_view_all();
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            qc("D.go_origin_track_removed_from_origin_playlist",
               app.view_mode() == ViewMode::SavedPlaylist &&
                   app.active_saved_playlist() == road2 && app.view_title() == L"Road Trip 2025" &&
                   app.find_visible_row_by_path(gone) < 0 &&
                   mw.track_list_.selected_rows().empty() && f.queue_paths() == q_before &&
                   app.queue_.current_index() == 1,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
                   std::to_string(mw.track_list_.selected_rows().size()));
        }

        // Empty queue inside a playlist view: no origin, item hidden (not
        // greyed) in the playlist row menu.
        {
            app.clear_queue();
            app.open_saved_playlist(f.playlist_index(kLikedSongsName));
            mw.layout();
            qa_rclick(mw, row_point(mw, 0));
            const std::string empty_menu = describe_menu(g_menu);
            qc("D.go_origin_hidden_without_queue",
               app.queue_.size() == 0 && !menu_has(g_menu, L"Go to song") &&
                   !menu_has(g_menu, L"Go to playlist") &&
                   !menu_has(g_menu, L"Go to station") &&
                   !menu_has(g_menu, L"Go to collection") && menu_no_grey(g_menu),
               "menu=" + empty_menu);
        }
    }

    // Radio origins: search single station, group view, Liked Radios.
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto row_selected_and_visible = [](MainWindow& w, App& a, int row) {
            w.layout();
            const size_t count = a.row_count();
            if (row < 0 || static_cast<size_t>(row) >= count)
                return false;
            const RECT rr = w.track_list_.row_rect(row);
            const RECT rows = w.track_list_.rows_rect();
            return w.track_list_.selected_rows() == std::vector<int>{ row } &&
                   w.track_list_.focus_row() == row && rr.bottom > rr.top &&
                   rr.top >= rows.top && rr.bottom <= rows.bottom;
        };
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0)); // single station from search
        const std::wstring station_path =
            app.radio_active() && app.current_radio_track() ? app.current_radio_track()->path
                                                             : L"";
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string rmenu = describe_menu(g_menu);
        click_tab(f, 0); // Local view: queue keeps playing, origin still RadioSearch
        mw.layout();
        const POINT qp = find_queue_point(app, mw, 0);
        qa_rclick(mw, qp);
        const std::string rq_menu = describe_menu(g_menu);
        qa_rclick(mw, qp, L"Go to song");
        mw.layout();
        const int rrow = app.find_visible_row_by_path(station_path);
        qc("D.go_origin_radio_search_single",
           rmenu == "Play / Add to Liked Radios / Go to song / Share > (Copy Stream URL)" &&
               rq_menu == queue_radio_expected(false) && menu_no_grey(g_menu) &&
               app.radio_active() && app.queue_.size() == 1 &&
               app.view_mode() == ViewMode::RadioSearch && app.radio_query() == L"jazz fm" &&
               mw.sidebar_.tab() == SidebarTab::Radio && rrow == 0 &&
               row_selected_and_visible(mw, app, rrow) &&
               app.queue_.current() && app.queue_.current()->path == station_path,
           "rnow=" + rmenu + " rqueue=" + rq_menu + " row=" + std::to_string(rrow));

        // Query edited after the search -> cached results no longer resolve
        // (no network fetch): item hidden until the search is shown again.
        app.set_view_all();
        app.set_radio_query(L"other query");
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string rhidden = describe_menu(g_menu);
        qc("D.go_origin_radio_search_stale_query_hidden",
           !menu_has(g_menu, L"Go to song") && menu_no_grey(g_menu) &&
               rhidden == "Play / Add to Liked Radios / Share > (Copy Stream URL)",
           "menu=" + rhidden);
        qc("D.go_origin_radio_queue_stale_query_hidden",
           app.go_to_playing_origin_label() == nullptr, "label=null expected");

        // Radio group origin (group view played as a group).
        Fixture fg;
        App& appg = fg.app;
        MainWindow& mwg = fg.mw;
        click_tab(fg, 1);
        appg.open_radio_group(L"80s");
        mwg.layout();
        fg.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mwg, row_point(mwg, 2));
        const Track* group_station = appg.queue_.current();
        const std::wstring group_path = group_station ? group_station->path : L"";
        const auto group_q = fg.queue_paths();
        click_tab(fg, 0);
        mwg.layout();
        qa_rclick(mwg, rect_center(mwg.transport_.now_playing_rect()), L"Go to song");
        const int grow = appg.find_visible_row_by_path(group_path);
        qc("D.go_origin_radio_group",
           appg.radio_active() && appg.radio_group_queue() && appg.queue_.size() == 11 &&
               appg.view_mode() == ViewMode::Radio && appg.radio_group_view() &&
               appg.radio_view_group_name() == L"80s" && mwg.sidebar_.tab() == SidebarTab::Radio &&
               grow == 2 && fg.queue_paths() == group_q && appg.queue_.current_index() == 2 &&
               row_selected_and_visible(mwg, appg, grow),
           "menu=" + describe_menu(g_menu) + " row=" + std::to_string(grow));

        // Liked Radios origin.
        Fixture fl;
        App& appl = fl.app;
        MainWindow& mwl = fl.mw;
        click_tab(fl, 1);
        appl.open_user_radios();
        mwl.layout();
        fl.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mwl, row_point(mwl, 1));
        const Track* liked_station = appl.queue_.current();
        const std::wstring liked_station_path = liked_station ? liked_station->path : L"";
        const bool station_liked =
            appl.current_radio_track() && appl.is_track_liked(*appl.current_radio_track());
        const std::string liked_menu_expected =
            std::string("Play / ") +
            (station_liked ? "Remove from Liked Radios" : "Add to Liked Radios") +
            " / Go to song / Share > (Copy Stream URL)";
        click_tab(fl, 0);
        mwl.layout();
        qa_rclick(mwl, rect_center(mwl.transport_.now_playing_rect()));
        const std::string lmenu = describe_menu(g_menu);
        qa_rclick(mwl, rect_center(mwl.transport_.now_playing_rect()), L"Go to song");
        const int lrow = appl.find_visible_row_by_path(liked_station_path);
        qc("D.go_origin_liked_radios",
           lmenu == liked_menu_expected && menu_no_grey(g_menu) &&
               appl.view_mode() == ViewMode::Radio && appl.radio_user_view() &&
               appl.queue_.size() == 1 && lrow == 1 &&
               row_selected_and_visible(mwl, appl, lrow),
           "menu=" + lmenu + " row=" + std::to_string(lrow));
    }

    // YouTube origins: saved playlist, Liked Songs, playlist row menu, song
    // search (single song).
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto row_selected_and_visible = [&](int row) {
            mw.layout();
            const size_t count = app.row_count();
            if (row < 0 || static_cast<size_t>(row) >= count)
                return false;
            const RECT rr = mw.track_list_.row_rect(row);
            const RECT rows = mw.track_list_.rows_rect();
            return mw.track_list_.selected_rows() == std::vector<int>{ row } &&
                   mw.track_list_.focus_row() == row && rr.bottom > rr.top &&
                   rr.top >= rows.top && rr.bottom <= rows.bottom;
        };
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        if (ytrow.x >= 0)
            qa_click(mw, ytrow, false, false);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 200.0);
        qa_dblclick(mw, row_point(mw, 1));
        const std::wstring yt_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        click_tab(f, 0);
        mw.layout();
        app.set_player_mode(true);
        mw.layout();
        qa_rclick(mw, rect_center(mw.rc_now_playing_));
        const std::string yt_np_menu = describe_menu(g_menu);
        qa_rclick(mw, rect_center(mw.rc_now_playing_), L"Go to song");
        const int yrow = app.find_visible_row_by_path(yt_path);
        const SidebarMark mark_yt =
            sidebar_mark_state(mw, SidebarSelection::YouTubePlaylist, 0, 0, 0,
                               static_cast<size_t>(synth));
        qc("D.go_origin_youtube_playlist_now_playing",
           yt_np_menu == now_playing_yt_expected(false) && menu_no_grey(g_menu) &&
               !app.player_mode() && app.view_mode() == ViewMode::YouTubePlaylist &&
               !app.youtube_preview_active() && app.active_youtube_playlist() == synth &&
               mw.sidebar_.tab() == SidebarTab::YouTube && mark_yt.selected &&
               mark_yt.visible && mark_yt.centered && yrow == 1 &&
               row_selected_and_visible(yrow) && app.queue_.size() == 3 &&
               app.queue_.current_index() == 1,
           "menu=" + yt_np_menu + " row=" + std::to_string(yrow) + " mode=" +
               std::to_string(app.player_mode()) + " mark=" +
               std::to_string(mark_yt.selected) + "/" + std::to_string(mark_yt.visible) + "/" +
               std::to_string(mark_yt.centered));

        // YouTube Liked Songs playlist: "Go to song" + playlist row menu
        // inside it (same view) reveals the playing row.
        const int liked_yt = f.yt_index(kYouTubeLikedPlaylistId);
        app.open_youtube_playlist(liked_yt);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 5.0, 120.0);
        qa_dblclick(mw, row_point(mw, 0)); // whole Liked Songs (yt), current 0
        const std::wstring yt_liked_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
        const int ylrow = app.find_visible_row_by_path(yt_liked_path);
        const SidebarMark mark_yt_liked =
            sidebar_mark_state(mw, SidebarSelection::YouTubePlaylist, 0, 0, 0,
                               static_cast<size_t>(liked_yt));
        qc("D.go_origin_youtube_liked_songs",
           app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && mw.sidebar_.tab() == SidebarTab::YouTube &&
               ylrow == 0 && row_selected_and_visible(ylrow) && app.queue_.size() == 2 &&
               mark_yt_liked.selected && mark_yt_liked.visible && mark_yt_liked.centered,
           "row=" + std::to_string(ylrow) + " menu=" + describe_menu(g_menu) +
               " mark=" + std::to_string(mark_yt_liked.selected) + "/" +
               std::to_string(mark_yt_liked.visible) + "/" +
               std::to_string(mark_yt_liked.centered));
        mw.layout();
        qa_click(mw, row_point(mw, 1), false, false);
        qa_rclick(mw, row_point(mw, 1));
        const std::string yt_row_menu = describe_menu(g_menu);
        qa_rclick(mw, row_point(mw, 1), L"Go to song");
        const int ylrow2 = app.find_visible_row_by_path(yt_liked_path);
        qc("D.go_origin_youtube_playlist_row_same_view",
           menu_has(g_menu, L"Go to song") && menu_no_grey(g_menu) &&
               yt_row_menu.find(" / Go to song / Share > (Copy Link) / Remove from Playlist") !=
                   std::string::npos &&
               app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && ylrow2 == 0 &&
               row_selected_and_visible(ylrow2),
           "menu=" + yt_row_menu + " row=" + std::to_string(ylrow2));

        // Single song from YouTube song search -> label "Go to song"; query
        // edited afterwards hides the item (cached results no longer apply).
        Fixture fy;
        App& appy = fy.app;
        MainWindow& mwy = fy.mw;
        fy.setup_youtube_song_search();
        mwy.layout();
        fy.set_player_state(PlayerState::Playing, 0.0, 160.0);
        qa_dblclick(mwy, row_point(mwy, 1));
        const std::wstring ys_path =
            appy.queue_.current() ? appy.queue_.current()->path : L"";
        click_tab(fy, 0);
        mwy.layout();
        qa_rclick(mwy, rect_center(mwy.transport_.now_playing_rect()));
        const std::string ys_menu = describe_menu(g_menu);
        qa_rclick(mwy, rect_center(mwy.transport_.now_playing_rect()), L"Go to song");
        int ys_row = -1;
        {
            mwy.layout();
            ys_row = appy.find_visible_row_by_path(ys_path);
            const RECT rr = ys_row >= 0 ? mwy.track_list_.row_rect(ys_row) : RECT{};
            const RECT rows = mwy.track_list_.rows_rect();
            qc("D.go_origin_youtube_song_search_single",
               appy.queue_.size() == 1 && appy.queue_header_title() == L"Queue \u00B7 YouTube: synthwave" &&
                   ys_menu.find(" / Go to song / Share > (Copy Link)") != std::string::npos &&
                   menu_no_grey(g_menu) && appy.view_mode() == ViewMode::YouTubeSearch &&
                   appy.youtube_search_songs() && appy.youtube_query() == L"synthwave" &&
                   mwy.sidebar_.tab() == SidebarTab::YouTube && ys_row == 1 &&
                   mwy.track_list_.selected_rows() == std::vector<int>{ 1 } &&
                   rr.bottom > rr.top && rr.top >= rows.top && rr.bottom <= rows.bottom,
               "menu=" + ys_menu + " row=" + std::to_string(ys_row));
        }
        appy.set_view_all();
        appy.set_youtube_query(L"other");
        mwy.layout();
        qa_rclick(mwy, rect_center(mwy.transport_.now_playing_rect()));
        const std::string ys_hidden = describe_menu(g_menu);
        qc("D.go_origin_youtube_search_stale_query_hidden",
           !menu_has(g_menu, L"Go to song") && menu_no_grey(g_menu) &&
               ys_hidden.find("Go to") == std::string::npos,
           "menu=" + ys_hidden);
    }
}

} // namespace qaux
