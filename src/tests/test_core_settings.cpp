#include "test_core_common.h"

namespace core_tests {

void test_settings()
{
    AppSettings def;
    CHECK(def.close_to_tray);
    CHECK_EQ(def.volume, 80);
    CHECK(!def.shuffle);
    CHECK_EQ(def.repeat_mode, 0);
    CHECK_EQ(def.sort_column, 0);
    CHECK(!def.sort_descending);
    CHECK_EQ(def.window_x, -32000);
    CHECK_EQ(def.window_y, -32000);
    CHECK_EQ(def.window_w, 1120);
    CHECK_EQ(def.window_h, 720);
    CHECK_EQ(def.library_roots.size(), static_cast<size_t>(0));

    AppSettings s;
    s.close_to_tray = false;
    s.volume = 55;
    s.shuffle = true;
    s.repeat_mode = 2;
    s.sort_column = 4;
    s.sort_descending = true;
    s.window_x = 120;
    s.window_y = 80;
    s.window_w = 1400;
    s.window_h = 900;
    s.library_roots = {L"C:\\M\u00FAsica\\\u00DCn\u00EFcode \u97F3\u697D", L"D:\\Library\\Rock & Roll"};
    s.zoom_percent = 105;
    s.shortcut_desktop = false;
    s.tray_quick_panel = false;
    s.library_column_widths = {40, 260, 180, 170, 60, 58, 74, 72, 250};
    s.explorer_column_widths = {220, 200, 180, 170, 60, 58, 74, 72};
    s.playlist_column_widths = {40, 260, 180, 170, 60, 60};
    s.sidebar_width = 300;
    s.playlist_sidebar_width = 350;
    s.sort_numbered_first = false;
    s.youtube_song_search_visible_columns = 0x7u;
    s.youtube_song_search_column_widths = {40, 240, 150, 60, 58, 56, 72, 72, 200};
    s.saved_playlist_order = {L"Road Trip", L"Liked Songs", L"Jazz"};
    s.saved_playlist_sorts = { { L"Road Trip", 2, true }, { L"Jazz", 4, false } };
    const std::wstring ini = settings_to_ini(s);
    CHECK(ini.find(L"root=C:\\M\u00FAsica") != std::wstring::npos);
    const AppSettings back = settings_from_ini(ini);
    CHECK_EQ(back.close_to_tray, s.close_to_tray);
    CHECK_EQ(back.volume, s.volume);
    CHECK_EQ(back.shuffle, s.shuffle);
    CHECK_EQ(back.repeat_mode, s.repeat_mode);
    CHECK_EQ(back.sort_column, s.sort_column);
    CHECK_EQ(back.sort_descending, s.sort_descending);
    CHECK_EQ(back.window_x, s.window_x);
    CHECK_EQ(back.window_y, s.window_y);
    CHECK_EQ(back.window_w, s.window_w);
    CHECK_EQ(back.window_h, s.window_h);
    CHECK_EQ(back.zoom_percent, 105);
    CHECK(back.shortcut_start_menu);
    CHECK(!back.shortcut_desktop);
    CHECK(!back.tray_quick_panel);
    CHECK(AppSettings{}.tray_quick_panel);
    CHECK(!settings_from_ini(L"tray_quick_panel=0\n").tray_quick_panel);
    CHECK(settings_from_ini(L"tray_quick_panel=junk\n").tray_quick_panel);
    CHECK(back.library_column_widths == s.library_column_widths);
    CHECK(back.explorer_column_widths == s.explorer_column_widths);
    CHECK(back.playlist_column_widths == s.playlist_column_widths);
    CHECK_EQ(back.youtube_song_search_visible_columns, uint32_t{0x7});
    CHECK(back.youtube_song_search_column_widths == s.youtube_song_search_column_widths);
    CHECK(back.saved_playlist_order == s.saved_playlist_order);
    CHECK_EQ(back.saved_playlist_sorts.size(), static_cast<size_t>(2));
    CHECK(back.saved_playlist_sorts.size() == 2 &&
          back.saved_playlist_sorts[0].name == L"Road Trip" &&
          back.saved_playlist_sorts[0].column == 2 &&
          back.saved_playlist_sorts[0].descending &&
          back.saved_playlist_sorts[1].name == L"Jazz" &&
          back.saved_playlist_sorts[1].column == 4 &&
          !back.saved_playlist_sorts[1].descending);
    CHECK_EQ(AppSettings{}.youtube_song_search_visible_columns, kYouTubeSongSearchColumnsDefault);
    CHECK_EQ(settings_from_ini(L"youtube_song_search_visible_columns=256\n")
                 .youtube_song_search_visible_columns,
             kYouTubeSongSearchColumnsDefault);
    CHECK_EQ(back.sidebar_width, 300);
    CHECK_EQ(back.playlist_sidebar_width, 350);
    CHECK(!back.sort_numbered_first);
    CHECK(AppSettings{}.sort_numbered_first);
    CHECK(!settings_from_ini(L"sort_numbered_first=0\n").sort_numbered_first);
    CHECK(settings_from_ini(L"sort_numbered_first=junk\n").sort_numbered_first);
    CHECK(back.library_roots == s.library_roots);
    CHECK_EQ(AppSettings{}.sidebar_width, kSidebarWidthDefault);
    CHECK_EQ(AppSettings{}.playlist_sidebar_width, kPlaylistWidthDefault);
    CHECK_EQ(settings_from_ini(L"sidebar_width=50\n").sidebar_width, kSidebarWidthMin);
    CHECK_EQ(settings_from_ini(L"sidebar_width=900\n").sidebar_width, kSidebarWidthMax);
    CHECK_EQ(settings_from_ini(L"sidebar_width=abc\n").sidebar_width, kSidebarWidthDefault);
    CHECK_EQ(settings_from_ini(L"playlist_sidebar_width=50\n").playlist_sidebar_width,
             kPlaylistWidthMin);
    CHECK_EQ(settings_from_ini(L"playlist_sidebar_width=900\n").playlist_sidebar_width,
             kPlaylistWidthMax);
    CHECK_EQ(settings_from_ini(L"playlist_sidebar_width=abc\n").playlist_sidebar_width,
             kPlaylistWidthDefault);
    CHECK(settings_from_ini(L"library_column_widths=40, 260, 180\n").library_column_widths.size() ==
          static_cast<size_t>(3));
    CHECK(settings_from_ini(L"library_column_widths=40,abc\n").library_column_widths.empty());
    CHECK(settings_from_ini(L"playlist_column_widths=5,5000\n").playlist_column_widths[0] == 20);
    CHECK(settings_from_ini(L"playlist_column_widths=5,5000\n").playlist_column_widths[1] == 2000);
    CHECK(AppSettings{}.library_column_widths.empty());

    const std::wstring text = L"\uFEFFvolume = 150\r\n"
                              L"repeat_mode=9\r\n"
                              L"sort_column=99\r\n"
                              L"window_w=100\r\n"
                              L"window_h=50\r\n"
                              L"unknown_key=foo\r\n"
                              L"shuffle=maybe\r\n"
                              L"window_x=abc\r\n"
                              L"window_y=12\r\n"
                              L"  root = \r\n"
                              L"root= C:\\Music \r\n"
                              L"# comment\r\n"
                              L"; comment\r\n"
                              L"close_to_tray=0\r\n";
    const AppSettings c = settings_from_ini(text);
    CHECK_EQ(c.volume, 100);
    CHECK_EQ(c.repeat_mode, 2);
    CHECK_EQ(c.sort_column, 5);
    CHECK_EQ(c.window_w, 640);
    CHECK_EQ(c.window_h, 480);
    CHECK_EQ(c.shuffle, false);
    CHECK_EQ(c.window_x, -32000);
    CHECK_EQ(c.window_y, 12);
    CHECK_EQ(c.close_to_tray, false);
    CHECK_EQ(c.sort_descending, false);
    CHECK_EQ(c.library_roots.size(), static_cast<size_t>(1));
    CHECK_EQ(c.library_roots[0], std::wstring(L"C:\\Music"));

    const std::wstring text2 = L"volume=-4\nvolume=abc\nrepeat_mode=-1\nsort_column=-2\nwindow_w=5000\n";
    const AppSettings c2 = settings_from_ini(text2);
    CHECK_EQ(c2.volume, 80);
    CHECK_EQ(c2.repeat_mode, 0);
    CHECK_EQ(c2.sort_column, 0);
    CHECK_EQ(c2.window_w, 5000);
    CHECK_EQ(c2.window_h, 720);

    const AppSettings c3 = settings_from_ini(L"volume=-4\n");
    CHECK_EQ(c3.volume, 0);
    const AppSettings c4 = settings_from_ini(L"");
    CHECK_EQ(c4.volume, 80);
    CHECK_EQ(c4.window_w, 1120);
    CHECK_EQ(volume_after_wheel_delta(50, 120), 55);
    CHECK_EQ(volume_after_wheel_delta(50, -120), 45);
    CHECK_EQ(volume_after_wheel_delta(50, 1), 55);
    CHECK_EQ(volume_after_wheel_delta(98, 120), 100);
    CHECK_EQ(volume_after_wheel_delta(2, -120), 0);
    CHECK_EQ(volume_after_wheel_delta(50, 0), 50);

    CHECK(def.shortcut_start_menu);
    CHECK(def.shortcut_desktop);
    CHECK(settings_from_ini(L"").shortcut_start_menu);
    CHECK(settings_from_ini(L"").shortcut_desktop);
    CHECK(!settings_from_ini(L"shortcut_start_menu=0\nshortcut_desktop=0\n").shortcut_start_menu);
    CHECK(!settings_from_ini(L"shortcut_start_menu=0\nshortcut_desktop=0\n").shortcut_desktop);
    CHECK_EQ(settings_from_ini(L"zoom_percent=200\n").zoom_percent, 110);
    CHECK_EQ(settings_from_ini(L"zoom_percent=10\n").zoom_percent, 90);
    CHECK_EQ(settings_from_ini(L"zoom_percent=110\n").zoom_percent, 110);
    CHECK_EQ(settings_from_ini(L"font_scale=0\n").zoom_percent, 95);
    CHECK_EQ(settings_from_ini(L"font_scale=1\n").zoom_percent, 100);
    CHECK_EQ(settings_from_ini(L"font_scale=2\n").zoom_percent, 105);
    CHECK_EQ(settings_from_ini(L"font_scale=2\nzoom_percent=105\n").zoom_percent, 105);
    CHECK_EQ(AppSettings{}.zoom_percent, 100);
    CHECK(!AppSettings{}.autoplay_youtube);
    CHECK(settings_from_ini(L"autoplay_youtube=1\n").autoplay_youtube);
    CHECK(!settings_from_ini(L"autoplay_youtube=0\n").autoplay_youtube);
    CHECK(!settings_from_ini(L"autoplay_youtube=junk\n").autoplay_youtube);
    CHECK(!AppSettings{}.autoplay_collapsed);
    CHECK(settings_from_ini(L"autoplay_collapsed=1\n").autoplay_collapsed);
    CHECK(!settings_from_ini(L"autoplay_collapsed=0\n").autoplay_collapsed);

    // Search history: push order, dedupe, cap and INI round-trip.
    {
        std::vector<std::wstring> history;
        push_last_search(history, L"papa roach");
        push_last_search(history, L"linkin park");
        CHECK_EQ(history.size(), size_t{2});
        CHECK_EQ(history[0], std::wstring(L"linkin park"));
        // Re-searching moves to front and keeps the latest casing.
        push_last_search(history, L"Papa Roach");
        CHECK_EQ(history.size(), size_t{2});
        CHECK_EQ(history[0], std::wstring(L"Papa Roach"));
        CHECK_EQ(find_last_search(history, L"LINKIN PARK"), 1);
        CHECK_EQ(find_last_search(history, L"absent"), -1);
        push_last_search(history, L"  \t ");
        CHECK_EQ(history.size(), size_t{2});
        for (int i = 0; i < 12; ++i)
            push_last_search(history, L"q" + std::to_wstring(i));
        CHECK_EQ(history.size(), kLastSearchLimit);
        CHECK_EQ(history[0], std::wstring(L"q11"));
        CHECK_EQ(find_last_search(history, L"papa roach"), -1); // evicted

        AppSettings with_history;
        with_history.youtube_last_song_searches = { L"papa roach", L"linkin park" };
        with_history.youtube_last_playlist_searches = { L"papa roach" };
        with_history.radio_last_searches = { L"jazz" };
        const AppSettings round = settings_from_ini(settings_to_ini(with_history));
        CHECK(round.youtube_last_song_searches == with_history.youtube_last_song_searches);
        CHECK(round.youtube_last_playlist_searches ==
              with_history.youtube_last_playlist_searches);
        CHECK(round.radio_last_searches == with_history.radio_last_searches);
        AppSettings with_radio;
        with_radio.user_radios = {
            UserRadio{ L"Jazz FM", L"https://stream.example/jazz", L"mp3",
                       L"https://img.example/jazz.png", L"https://jazz.example/" },
            UserRadio{ L"Old FM", L"https://stream.example/old", L"aac", L"" },
        };
        const AppSettings radio_round = settings_from_ini(settings_to_ini(with_radio));
        CHECK_EQ(radio_round.user_radios.size(), size_t{2});
        CHECK_EQ(radio_round.user_radios[0].favicon,
                 std::wstring(L"https://img.example/jazz.png"));
        CHECK_EQ(radio_round.user_radios[0].homepage, std::wstring(L"https://jazz.example/"));
        CHECK(radio_round.user_radios[1].favicon.empty());
        CHECK(radio_round.user_radios[1].homepage.empty());
        CHECK_EQ(radio_round.user_radios[1].format, std::wstring(L"aac"));
        CHECK_EQ(settings_from_ini(L"radio=mp3\tLegacy FM\thttps://stream.example/legacy\n")
                     .user_radios.size(),
                 size_t{1});
        // Renamed entries: label<tab>query storage, legacy plain entries,
        // query-based find/push, INI round-trip, removal.
        {
            std::vector<std::wstring> entries;
            push_last_search(entries, L"papa roach");
            CHECK(rename_last_search_entry(entries, 0, L"PRS!"));
            CHECK_EQ(entries[0], std::wstring(L"PRS!\tpapa roach"));
            CHECK_EQ(last_search_label_of(entries[0]), std::wstring(L"PRS!"));
            CHECK_EQ(last_search_query_of(entries[0]), std::wstring(L"papa roach"));
            CHECK_EQ(find_last_search(entries, L"PAPA ROACH"), 0);
            // Renaming back to the query stores the plain legacy form.
            CHECK(rename_last_search_entry(entries, 0, L"Papa Roach"));
            CHECK_EQ(entries[0], std::wstring(L"papa roach"));
            // A fresh search keeps a custom label.
            CHECK(rename_last_search_entry(entries, 0, L"PRS!"));
            push_last_search(entries, L"linkin park");
            push_last_search(entries, L"PAPA ROACH");
            CHECK_EQ(entries[0], std::wstring(L"PRS!\tPAPA ROACH"));
            CHECK_EQ(last_search_label_of(L"plain"), std::wstring(L"plain"));
            CHECK_EQ(last_search_query_of(L"plain"), std::wstring(L"plain"));
            CHECK(!rename_last_search_entry(entries, 9, L"x"));
            CHECK(!rename_last_search_entry(entries, 0, L"  \t "));
            CHECK(remove_last_search_entry(entries, 0));
            CHECK(!remove_last_search_entry(entries, 9));
            AppSettings renamed;
            renamed.radio_last_searches = { L"Jazz FM\tjazz", L"rock" };
            const AppSettings renamed_round =
                settings_from_ini(settings_to_ini(renamed));
            CHECK(renamed_round.radio_last_searches == renamed.radio_last_searches);
        }
        // Timestamped entries: parse, stamp on push, rename keeps the
        // stamp, merged order newest-first with the legacy tail last.
        {
            std::vector<std::wstring> stamped;
            push_last_search(stamped, L"alpha", 1700000000LL);
            push_last_search(stamped, L"beta", 1700000100LL);
            CHECK_EQ(stamped[0], std::wstring(L"beta\t1700000100"));
            CHECK_EQ(last_search_ts_of(stamped[0]), 1700000100LL);
            CHECK_EQ(last_search_query_of(stamped[0]), std::wstring(L"beta"));
            CHECK(rename_last_search_entry(stamped, 0, L"B!"));
            CHECK_EQ(stamped[0], std::wstring(L"B!\tbeta\t1700000100"));
            CHECK_EQ(last_search_label_of(stamped[0]), std::wstring(L"B!"));
            // Re-push restamps and keeps the label; unstamped push keeps ts.
            push_last_search(stamped, L"BETA", 1700000200LL);
            CHECK_EQ(stamped[0], std::wstring(L"B!\tBETA\t1700000200"));
            push_last_search(stamped, L"gamma");
            CHECK_EQ(last_search_ts_of(stamped[0]), 0LL);
            CHECK_EQ(find_last_search(stamped, L"beta"), 1);
            // Short digit runs are query text, never timestamps.
            CHECK_EQ(last_search_ts_of(L"label\t12345"), 0LL);
            CHECK_EQ(last_search_query_of(L"label\t12345"), std::wstring(L"12345"));

            const std::vector<std::wstring> songs = {
                L"old song 1", L"new song\t1700000300", L"old song 2",
            };
            const std::vector<std::wstring> playlists = {
                L"mid list\t1700000200", L"old list",
            };
            const std::vector<RecentSearchItem> merged =
                merge_recent_searches(songs, 0, playlists, 1, 5);
            CHECK_EQ(merged.size(), size_t{5});
            CHECK_EQ(merged[0].source, 0);
            CHECK_EQ(merged[0].index, size_t{1}); // newest stamped first
            CHECK_EQ(merged[1].source, 1);
            CHECK_EQ(merged[1].index, size_t{0});
            CHECK_EQ(merged[2].source, 0); // legacy tail: songs in order
            CHECK_EQ(merged[2].index, size_t{0});
            CHECK_EQ(merged[3].index, size_t{2});
            CHECK_EQ(merged[4].source, 1);
            CHECK_EQ(merged[4].index, size_t{1});
            CHECK_EQ(merge_recent_searches(songs, 0, playlists, 1, 2).size(),
                     size_t{2});
            // Stamped entries round-trip through INI untouched.
            AppSettings with_ts;
            with_ts.youtube_last_song_searches = stamped;
            CHECK(settings_from_ini(settings_to_ini(with_ts))
                      .youtube_last_song_searches == stamped);
        }
        // Parse caps each list at the limit.
        std::wstring many;
        for (int i = 0; i < 15; ++i)
            many += L"radio_last_search=q" + std::to_wstring(i) + L"\n";
        CHECK_EQ(settings_from_ini(many).radio_last_searches.size(), kLastSearchLimit);
        // Tab memory: kind -> owning tab, and the restore decision for
        // every transition shape (remembered view wins, then a queue
        // whose origin is this tab, else the tab default).
        CHECK_EQ(tab_index_for_kind(TabViewKind::AllTracks), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::Folder), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::SavedPlaylist), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::SmartGroup), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::SmartList), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioCatalog), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioUser), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioGroup), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioSearch), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTPlaylist), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTPreview), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTSongsSearch), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTPlaylistsSearch), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::Recommended), 2);
        CHECK(decide_tab_restore(true, true, 2, 2) == TabRestoreAction::RestoreMemory);
        CHECK(decide_tab_restore(true, false, 0, 1) == TabRestoreAction::RestoreMemory);
        CHECK(decide_tab_restore(false, true, 2, 2) ==
              TabRestoreAction::OpenQueueOrigin);
        CHECK(decide_tab_restore(false, true, 2, 0) == TabRestoreAction::DefaultView);
        CHECK(decide_tab_restore(false, true, 1, 2) == TabRestoreAction::DefaultView);
        CHECK(decide_tab_restore(false, false, 0, 0) == TabRestoreAction::DefaultView);
        // History equality: kind+key fields, explorer location counts,
        // collection lists keyed by kind+param.
        {
            TabViewMemory a;
            a.kind = TabViewKind::YTPlaylist;
            a.playlist_index = 3;
            TabViewMemory b = a;
            CHECK(tab_view_equal(a, b));
            b.playlist_index = 4;
            CHECK(!tab_view_equal(a, b));
            b = a;
            b.explorer_folder = L"C:\\music\\sub";
            CHECK(!tab_view_equal(a, b));
            TabViewMemory list_a;
            list_a.kind = TabViewKind::CollectionList;
            list_a.collection_kind = static_cast<int>(CollectionKind::FavGroupPlaylists);
            list_a.collection_param = 3;
            TabViewMemory list_b = list_a;
            CHECK(tab_view_equal(list_a, list_b));
            list_b.collection_param = 4;
            CHECK(!tab_view_equal(list_a, list_b));
            CHECK_EQ(tab_index_for_kind(TabViewKind::CollectionList,
                                         static_cast<int>(CollectionKind::RadioCountries)),
                     1);
            CHECK_EQ(tab_index_for_kind(TabViewKind::CollectionList,
                                         static_cast<int>(CollectionKind::LocalSavedPlaylists)),
                     0);
            CHECK_EQ(tab_index_for_kind(TabViewKind::CollectionList,
                                         static_cast<int>(CollectionKind::RecentYT)),
                     2);
            TabViewMemory preview_a;
            preview_a.kind = TabViewKind::YTPreview;
            preview_a.preview_playlist.title = L"Mix";
            preview_a.preview_playlist.entries.push_back(
                YouTubeEntry{ L"vid1", L"", L"", 0.0 });
            TabViewMemory preview_b = preview_a;
            CHECK(tab_view_equal(preview_a, preview_b));
            preview_b.preview_playlist.entries.front().id = L"other";
            CHECK(!tab_view_equal(preview_a, preview_b));
        }
        CHECK_EQ(AppSettings{}.cue_import_mode, 1);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=0\n").cue_import_mode, 0);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=2\n").cue_import_mode, 2);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=9\n").cue_import_mode, 2);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=junk\n").cue_import_mode, 1);
    }
}

} // namespace core_tests
