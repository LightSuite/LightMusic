#include "sidebar_actions.h"
#include "test_util.h"
namespace {
using RK = SidebarRowKind; using AK = SidebarActionKind; using OP = SidebarOpen; using PL = SidebarPlay; using SEC = SidebarSection;
using MK = SidebarMenuKind; using QU = SidebarQueue; using EV = SidebarEvent; using RS = RecentSearchState;
SidebarRow make_row(RK kind, int last_source = 0, int fav_group = 0, bool chevron = false) {
    SidebarRow row; row.kind = kind; row.last_source = last_source; row.fav_group = fav_group; row.chevron = chevron; return row;
}
SidebarActionState base_state() {
    SidebarActionState state; state.tab = SidebarTab::Local; state.shuffle = false; state.explorer_mode = false; state.empty = false;
    state.recent = RS::Cached; return state;
}
bool is_tab_kind(RK kind) { return kind == RK::TabLocal || kind == RK::TabRadio || kind == RK::TabYouTube; }
bool is_button_kind(RK kind) {
    return kind == RK::AddFolder || kind == RK::RadioAdd || kind == RK::PlaylistsAdd || kind == RK::YouTubeAdd ||
           kind == RK::LastSearchClear;
}
/* Rows that support Click/Enter activation (old classify != None). */ bool is_activatable(RK kind) {
    return kind != RK::None && !is_tab_kind(kind) && !is_button_kind(kind);
}
bool expected_cancel(RK kind, EV event) {
    if (event == EV::Click) return is_activatable(kind) || is_tab_kind(kind);
    if (event == EV::DoubleClick || event == EV::Enter) return is_activatable(kind);
    return false;
}
bool expected_focus(RK kind, EV event) {
    if (event == EV::Click && (kind == RK::TabRadio || kind == RK::TabYouTube)) return true;
    if ((event == EV::Click || event == EV::DoubleClick || event == EV::Enter) && kind == RK::LastSearch) return true;
    return false;
}
struct RowCase {
    RK kind; AK click_kind; AK dbl_kind; OP dbl_open; PL dbl_play; AK enter_kind; AK left_kind; AK right_kind; SEC section; MK right_menu;
    PL menu_play; QU menu_queue; OP menu_open;
};
void check_row_event_invariants() {
    const RK kinds[] = {
        RK::None, RK::TabLocal, RK::TabRadio, RK::TabYouTube, RK::AllTracks, RK::AddFolder, RK::LibraryHeader, RK::PlaylistsHeader,
        RK::FoldersHeader, RK::MyRadiosHeader, RK::RecentHeader, RK::CountriesHeader, RK::CategoriesHeader, RK::FavsHeader,
        RK::FavsGroupHeader, RK::YouTubeHeader, RK::PlaylistsAdd, RK::RadioAdd, RK::YouTubeAdd, RK::LastSearchClear,
        RK::Root, RK::Child, RK::Playlist, RK::SmartList, RK::RadioDefault, RK::RadioUser, RK::RadioGroupHeader,
        RK::LastSearch, RK::YouTubePlaylist};
    const EV events[] = {
        EV::Click, EV::DoubleClick, EV::Enter, EV::RightClick, EV::KeyLeft, EV::KeyRight, EV::MenuPlay, EV::MenuAddToQueue};
    for (RK kind : kinds) {
        for (EV event : events) {
            const SidebarAction action = resolve_sidebar_action(make_row(kind, 2, 0, false), event, base_state());
            CHECK_EQ(action.cancel_pending, expected_cancel(kind, event)); CHECK_EQ(action.focus_search, expected_focus(kind, event));
            if (event == EV::RightClick || event == EV::KeyLeft || event == EV::KeyRight) {
                CHECK_EQ(action.play, PL::None); CHECK_EQ(action.queue, QU::None); CHECK_EQ(action.open, OP::None);
            }
            if (event == EV::MenuPlay) CHECK_EQ(action.queue, QU::None);
            if (event == EV::MenuAddToQueue) { CHECK_EQ(action.play, PL::None); CHECK_EQ(action.open, OP::None); }
        }
    }
}
void test_row_table() {
    const RowCase cases[] = {
        { RK::None, AK::None, AK::None, OP::None, PL::None, AK::None, AK::None, AK::None, SEC::Library, MK::None, PL::None, QU::None,
          OP::None }, { RK::TabLocal, AK::SwitchTab, AK::None, OP::None, PL::None, AK::None, AK::None, AK::None, SEC::Library,
          MK::None, PL::None, QU::None, OP::None }, { RK::TabRadio, AK::SwitchTab, AK::None, OP::None, PL::None, AK::None,
          AK::None, AK::None, SEC::Library, MK::None, PL::None, QU::None, OP::None }, { RK::TabYouTube, AK::SwitchTab, AK::None,
          OP::None, PL::None, AK::None, AK::None, AK::None, SEC::Library, MK::None, PL::None, QU::None, OP::None },
        { RK::AllTracks, AK::ActivateRow, AK::ActivateRow, OP::AllTracks, PL::AllTracksStart, AK::ActivateRow, AK::None,
          AK::None, SEC::Library, MK::AllTracks, PL::AllTracksMenuStartZero, QU::AllTracks, OP::None },
        { RK::AddFolder, AK::AddFolderDialog, AK::None, OP::None, PL::None, AK::None, AK::None, AK::None, SEC::Library, MK::None, PL::None,
          QU::None, OP::None }, { RK::LibraryHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None,
          AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::Library, MK::None, PL::None, QU::None, OP::None },
        { RK::PlaylistsHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None, AK::ToggleSection, AK::CollapseSection,
          AK::ExpandSection, SEC::Playlists, MK::None, PL::None, QU::None, OP::None }, { RK::FoldersHeader, AK::ToggleSection,
          AK::Consume, OP::None, PL::None, AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::Folders,
          MK::TreeFolders, PL::None, QU::None, OP::None }, { RK::MyRadiosHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None,
          AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::MyRadios, MK::None, PL::None, QU::None, OP::None },
        { RK::RecentHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None, AK::ToggleSection, AK::CollapseSection,
          AK::ExpandSection, SEC::RecentRadio, MK::None, PL::None, QU::None, OP::None }, { RK::CountriesHeader, AK::ToggleSection,
          AK::Consume, OP::None, PL::None, AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::Countries,
          MK::TreeCountries, PL::None, QU::None, OP::None }, { RK::CategoriesHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None,
          AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::Categories, MK::TreeCategories, PL::None, QU::None, OP::None },
        { RK::FavsHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None, AK::ToggleSection, AK::CollapseSection,
          AK::ExpandSection, SEC::Favs, MK::TreeFavs, PL::None, QU::None, OP::None }, { RK::FavsGroupHeader, AK::ToggleSection,
          AK::Consume, OP::None, PL::None, AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::FavsMtv,
          MK::None, PL::None, QU::None, OP::None }, { RK::YouTubeHeader, AK::ToggleSection, AK::Consume, OP::None, PL::None,
          AK::ToggleSection, AK::CollapseSection, AK::ExpandSection, SEC::MyYouTube, MK::None, PL::None, QU::None, OP::None },
        { RK::PlaylistsAdd, AK::PlaylistsAddMenu, AK::None, OP::None, PL::None, AK::None, AK::None, AK::None,
          SEC::Library, MK::PlaylistsAdd, PL::None, QU::None, OP::None }, { RK::RadioAdd, AK::AddRadioDialog, AK::None, OP::None, PL::None,
          AK::None, AK::None, AK::None, SEC::Library, MK::None, PL::None, QU::None, OP::None }, { RK::YouTubeAdd, AK::YouTubeAddMenu,
          AK::None, OP::None, PL::None, AK::None, AK::None, AK::None, SEC::Library, MK::YouTubeAdd, PL::None, QU::None, OP::None },
        { RK::LastSearchClear, AK::ClearRecentSearches, AK::None, OP::None, PL::None, AK::None, AK::None, AK::None,
          SEC::Library, MK::None, PL::None, QU::None, OP::None }, { RK::Root, AK::ActivateRow, AK::ActivateRow, OP::FolderView,
          PL::FolderRecursive, AK::ActivateRow, AK::CollapseFolder, AK::ExpandFolder, SEC::Library, MK::Folder,
          PL::FolderRecursive, QU::Folder, OP::None }, { RK::Child, AK::ActivateRow, AK::ActivateRow, OP::FolderView,
          PL::FolderRecursive, AK::ActivateRow, AK::CollapseParentFolder, AK::None, SEC::Library, MK::Folder,
          PL::FolderRecursive, QU::Folder, OP::None }, { RK::Playlist, AK::ActivateRow, AK::ActivateRow, OP::SavedPlaylist,
          PL::SavedPlaylistStart, AK::ActivateRow, AK::None, AK::None, SEC::Library, MK::SavedPlaylist, PL::SavedPlaylistMenuStartZero,
          QU::SavedPlaylist, OP::None }, { RK::SmartList, AK::ActivateRow, AK::ActivateRow, OP::SmartList, PL::None,
          AK::ActivateRow, AK::None, AK::None, SEC::Library, MK::None, PL::None, QU::None, OP::None },
        { RK::RadioDefault, AK::SelectStation, AK::SelectAndPlayStation, OP::None, PL::None, AK::SelectStation, AK::None,
          AK::None, SEC::Library, MK::RadioStation, PL::StationGroupCurrentClicked, QU::None, OP::None }, { RK::RadioUser, AK::ActivateRow,
          AK::ActivateRow, OP::RadioUser, PL::LikedRadios, AK::ActivateRow, AK::None, AK::None, SEC::Library,
          MK::RadioUser, PL::LikedRadios, QU::None, OP::RadioUser }, { RK::RadioGroupHeader, AK::ActivateRow,
          AK::ActivateRow, OP::RadioGroup, PL::None, AK::ActivateRow, AK::CollapseRadioGroup, AK::ExpandRadioGroup, SEC::Library,
          MK::None, PL::None, QU::None, OP::None }, { RK::LastSearch, AK::ActivateRow, AK::ActivateRow, OP::LastSearchFocus,
          PL::RecentPlay, AK::ActivateRow, AK::None, AK::None, SEC::Library, MK::Recent, PL::RecentPlay, QU::Recent, OP::None },
        { RK::YouTubePlaylist, AK::ActivateRow, AK::ActivateRow, OP::YouTubePlaylist, PL::YouTubePlaylistStart, AK::ActivateRow,
          AK::None, AK::None, SEC::Library, MK::YouTubePlaylist, PL::YouTubePlaylistMenuStartZero, QU::YouTubePlaylist,
          OP::YouTubePlaylist }
    };
    const SidebarActionState state = base_state();
    for (const RowCase& c : cases) {
        const int last_source = c.kind == RK::RecentHeader ? 2 : 0; const SidebarRow row = make_row(c.kind, last_source, 0, false);
        const SidebarAction click = resolve_sidebar_action(row, EV::Click, state); CHECK_EQ(click.kind, c.click_kind);
        CHECK_EQ(click.open, c.dbl_open); CHECK_EQ(click.play, PL::None); CHECK_EQ(click.queue, QU::None);
        CHECK_EQ(click.section, c.section); const SidebarAction dbl = resolve_sidebar_action(row, EV::DoubleClick, state);
        CHECK_EQ(dbl.kind, c.dbl_kind); CHECK_EQ(dbl.open, c.dbl_open); CHECK_EQ(dbl.play, c.dbl_play); CHECK_EQ(dbl.queue, QU::None);
        CHECK_EQ(dbl.section, c.section); const SidebarAction enter = resolve_sidebar_action(row, EV::Enter, state);
        CHECK_EQ(enter.kind, c.enter_kind); CHECK_EQ(enter.play, PL::None); CHECK_EQ(enter.queue, QU::None); const SidebarAction left =
            resolve_sidebar_action(row, EV::KeyLeft, state);
        CHECK_EQ(left.kind, c.left_kind); CHECK_EQ(left.section, c.section); const SidebarAction right_key =
            resolve_sidebar_action(row, EV::KeyRight, state);
        CHECK_EQ(right_key.kind, c.right_kind); CHECK_EQ(right_key.section, c.section); const SidebarAction right =
            resolve_sidebar_action(row, EV::RightClick, state);
        CHECK_EQ(right.menu, c.right_menu); CHECK_EQ(right.kind, c.right_menu == MK::None ? AK::None : AK::ShowContextMenu);
        const SidebarAction menu_play = resolve_sidebar_action(row, EV::MenuPlay, state); CHECK_EQ(menu_play.play, c.menu_play);
        CHECK_EQ(menu_play.open, c.menu_open); const SidebarAction menu_queue = resolve_sidebar_action(row, EV::MenuAddToQueue, state);
        CHECK_EQ(menu_queue.queue, c.menu_queue);
    }
}
void test_tabs() {
    struct TabCase { RK kind; SidebarTab tab; bool focus; };
    const TabCase cases[] = {
        { RK::TabLocal, SidebarTab::Local, false }, { RK::TabRadio, SidebarTab::Radio, true }, { RK::TabYouTube, SidebarTab::YouTube, true }
    };
    const SidebarActionState state = base_state();
    for (const TabCase& c : cases) {
        const SidebarRow row = make_row(c.kind); const SidebarAction click = resolve_sidebar_action(row, EV::Click, state);
        CHECK_EQ(click.kind, AK::SwitchTab); CHECK_EQ(click.tab, c.tab); CHECK_EQ(click.focus_search, c.focus);
        CHECK_EQ(click.cancel_pending, true); CHECK_EQ(click.open, OP::None); CHECK_EQ(click.play, PL::None);
        CHECK_EQ(click.queue, QU::None); const SidebarAction dbl = resolve_sidebar_action(row, EV::DoubleClick, state);
        CHECK_EQ(dbl.kind, AK::None); CHECK_EQ(dbl.tab, state.tab); CHECK_EQ(dbl.cancel_pending, false); CHECK_EQ(dbl.focus_search, false);
        const SidebarAction enter = resolve_sidebar_action(row, EV::Enter, state); CHECK_EQ(enter.kind, AK::None);
        CHECK_EQ(enter.focus_search, false); const SidebarAction right = resolve_sidebar_action(row, EV::RightClick, state);
        CHECK_EQ(right.menu, MK::None); CHECK_EQ(right.right_clear_playlist_multi, true); CHECK_EQ(right.right_clear_folder_multi, true);
        CHECK_EQ(right.kind, AK::None);
        for (EV event : { EV::KeyLeft, EV::KeyRight, EV::MenuPlay, EV::MenuAddToQueue }) {
            const SidebarAction a = resolve_sidebar_action(row, event, state); CHECK_EQ(a.kind, AK::None);
            CHECK_EQ(a.cancel_pending, false); CHECK_EQ(a.focus_search, false);
        }
    }
}
void test_chevrons() {
    const SidebarActionState state = base_state(); const SidebarRow root = make_row(RK::Root, 0, 0, true);
    const SidebarAction root_click = resolve_sidebar_action(root, EV::Click, state); CHECK_EQ(root_click.kind, AK::ToggleFolder);
    CHECK_EQ(root_click.cancel_pending, true); CHECK_EQ(root_click.open, OP::None); CHECK_EQ(root_click.play, PL::None);
    const SidebarAction root_dbl = resolve_sidebar_action(root, EV::DoubleClick, state); CHECK_EQ(root_dbl.kind, AK::Consume);
    CHECK_EQ(root_dbl.cancel_pending, true); CHECK_EQ(root_dbl.open, OP::None); CHECK_EQ(root_dbl.play, PL::None);
    const SidebarAction root_enter = resolve_sidebar_action(root, EV::Enter, state); CHECK_EQ(root_enter.kind, AK::ToggleFolder);
    CHECK_EQ(root_enter.cancel_pending, true); CHECK_EQ(resolve_sidebar_action(root, EV::KeyLeft, state).kind, AK::CollapseFolder);
    CHECK_EQ(resolve_sidebar_action(root, EV::KeyRight, state).kind, AK::ExpandFolder); const SidebarAction root_right =
        resolve_sidebar_action(root, EV::RightClick, state);
    CHECK_EQ(root_right.menu, MK::Folder); CHECK_EQ(root_right.right_clear_playlist_multi, true);
    CHECK_EQ(root_right.right_clear_folder_multi, false); CHECK_EQ(root_right.right_set_folder_single, true);
    CHECK_EQ(resolve_sidebar_action(root, EV::MenuPlay, state).play, PL::FolderRecursive);
    CHECK_EQ(resolve_sidebar_action(root, EV::MenuAddToQueue, state).queue, QU::Folder);
    for (RK kind : { RK::RadioGroupHeader }) {
        const SidebarRow group = make_row(kind, 0, 7, true); const SidebarAction click = resolve_sidebar_action(group, EV::Click, state);
        CHECK_EQ(click.kind, AK::ToggleRadioGroup); CHECK_EQ(click.cancel_pending, true); const SidebarAction dbl =
            resolve_sidebar_action(group, EV::DoubleClick, state);
        CHECK_EQ(dbl.kind, AK::Consume); CHECK_EQ(dbl.cancel_pending, true); CHECK_EQ(resolve_sidebar_action(group, EV::Enter, state).kind,
                 AK::ToggleRadioGroup);
        CHECK_EQ(resolve_sidebar_action(group, EV::KeyLeft, state).kind, AK::CollapseRadioGroup);
        CHECK_EQ(resolve_sidebar_action(group, EV::KeyRight, state).kind, AK::ExpandRadioGroup); const SidebarAction right =
            resolve_sidebar_action(group, EV::RightClick, state);
        CHECK_EQ(right.menu, MK::None); CHECK_EQ(right.right_clear_playlist_multi, true); CHECK_EQ(right.right_clear_folder_multi, true);
        CHECK_EQ(resolve_sidebar_action(group, EV::MenuPlay, state).play, PL::None);
    }
}
void test_radio_group_and_station_dblclick() {
    // Current behavior: Radio group header double-click opens the group view
    // only (ContentOnly). The RESTORE play-all double-click rule is NOT implemented; this test pins the current no-play behavior.
    SidebarActionState state = base_state(); state.shuffle = true; const SidebarRow group = make_row(RK::RadioGroupHeader, 0, 3, false);
    const SidebarAction group_dbl = resolve_sidebar_action(group, EV::DoubleClick, state); CHECK_EQ(group_dbl.kind, AK::ActivateRow);
    CHECK_EQ(group_dbl.open, OP::RadioGroup); CHECK_EQ(group_dbl.play, PL::None); CHECK_EQ(group_dbl.cancel_pending, true);
    // Radio station double-click: select + play group queue current=clicked
    // through the sidebar-specific path; menu Play uses the group-view path.
    const SidebarRow station = make_row(RK::RadioDefault, 0, 0, false); const SidebarAction station_click =
        resolve_sidebar_action(station, EV::Click, state);
    CHECK_EQ(station_click.kind, AK::SelectStation); CHECK_EQ(station_click.open, OP::None); CHECK_EQ(station_click.play, PL::None);
    const SidebarAction station_dbl = resolve_sidebar_action(station, EV::DoubleClick, state);
    CHECK_EQ(station_dbl.kind, AK::SelectAndPlayStation); CHECK_EQ(station_dbl.open, OP::None); CHECK_EQ(station_dbl.play, PL::None);
    CHECK_EQ(station_dbl.cancel_pending, true); const SidebarAction station_menu = resolve_sidebar_action(station, EV::MenuPlay, state);
    CHECK_EQ(station_menu.kind, AK::None); CHECK_EQ(station_menu.open, OP::None);
    CHECK_EQ(station_menu.play, PL::StationGroupCurrentClicked); CHECK_EQ(station_menu.shuffle_random_start, false);
    CHECK_EQ(station_menu.play_requires_ready, false); CHECK_EQ(resolve_sidebar_action(station, EV::MenuAddToQueue, state).queue, QU::None);
    const SidebarAction station_right = resolve_sidebar_action(station, EV::RightClick, state);
    CHECK_EQ(station_right.menu, MK::RadioStation); CHECK_EQ(station_right.right_clear_playlist_multi, true);
    CHECK_EQ(station_right.right_clear_folder_multi, true); CHECK_EQ(station_right.right_set_active_station, true);
    CHECK_EQ(station_right.right_set_playlist_anchor, false);
}
void test_sections_and_headers() {
    struct HeaderCase { RK kind; SEC section; MK menu; };
    const HeaderCase headers[] = {
        { RK::LibraryHeader, SEC::Library, MK::None }, { RK::PlaylistsHeader, SEC::Playlists, MK::None },
        { RK::FoldersHeader, SEC::Folders, MK::TreeFolders }, { RK::MyRadiosHeader, SEC::MyRadios, MK::None },
        { RK::CountriesHeader, SEC::Countries, MK::TreeCountries }, { RK::CategoriesHeader, SEC::Categories, MK::TreeCategories },
        { RK::FavsHeader, SEC::Favs, MK::TreeFavs }, { RK::YouTubeHeader, SEC::MyYouTube, MK::None }
    };
    const SidebarActionState state = base_state();
    for (const HeaderCase& h : headers) {
        const SidebarRow row = make_row(h.kind); const SidebarAction click = resolve_sidebar_action(row, EV::Click, state);
        CHECK_EQ(click.kind, AK::ToggleSection); CHECK_EQ(click.section, h.section); CHECK_EQ(click.cancel_pending, true);
        const SidebarAction dbl = resolve_sidebar_action(row, EV::DoubleClick, state); CHECK_EQ(dbl.kind, AK::Consume);
        CHECK_EQ(dbl.section, h.section); CHECK_EQ(dbl.cancel_pending, true);
        const SidebarAction enter = resolve_sidebar_action(row, EV::Enter, state); CHECK_EQ(enter.kind, AK::ToggleSection);
        CHECK_EQ(enter.section, h.section); CHECK_EQ(resolve_sidebar_action(row, EV::KeyLeft, state).kind, AK::CollapseSection);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyLeft, state).section, h.section);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyRight, state).kind, AK::ExpandSection);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyRight, state).section, h.section); const SidebarAction right =
            resolve_sidebar_action(row, EV::RightClick, state);
        CHECK_EQ(right.menu, h.menu); CHECK_EQ(right.right_clear_playlist_multi, true); CHECK_EQ(right.right_clear_folder_multi, true);
        CHECK_EQ(right.kind, h.menu == MK::None ? AK::None : AK::ShowContextMenu);
    }
    /* Recent header: source 2 = radio RECENT, anything else = YouTube RECENT. */ for (int source : { 0, 1, 2, 3 }) {
        const SidebarRow row = make_row(RK::RecentHeader, source);
        const SidebarAction click = resolve_sidebar_action(row, EV::Click, state); CHECK_EQ(click.kind, AK::ToggleSection);
        CHECK_EQ(click.section, source == 2 ? SEC::RecentRadio : SEC::RecentYouTube);
        CHECK_EQ(resolve_sidebar_action(row, EV::RightClick, state).menu, MK::None);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyLeft, state).section, source == 2 ? SEC::RecentRadio : SEC::RecentYouTube);
    }
    /* FAVS group mapping 0..5 plus out-of-range -> Liquid. */ const SEC favs_sections[] = {
        SEC::FavsMtv, SEC::FavsTatw, SEC::FavsNumetal, SEC::FavsPop, SEC::FavsDnb, SEC::FavsLiquid};
    for (int g = 0; g <= 6; ++g) {
        const SidebarRow row = make_row(RK::FavsGroupHeader, 0, g); const SEC expected = favs_sections[g < 6 ? g : 5];
        const SidebarAction click = resolve_sidebar_action(row, EV::Click, state); CHECK_EQ(click.kind, AK::ToggleSection);
        CHECK_EQ(click.section, expected); const SidebarAction dbl = resolve_sidebar_action(row, EV::DoubleClick, state);
        CHECK_EQ(dbl.kind, AK::Consume); CHECK_EQ(dbl.section, expected);
        CHECK_EQ(resolve_sidebar_action(row, EV::Enter, state).section, expected);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyLeft, state).kind, AK::CollapseSection);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyLeft, state).section, expected);
        CHECK_EQ(resolve_sidebar_action(row, EV::KeyRight, state).section, expected); const SidebarAction right =
            resolve_sidebar_action(row, EV::RightClick, state);
        CHECK_EQ(right.menu, MK::None); CHECK_EQ(right.right_clear_playlist_multi, true); CHECK_EQ(right.right_clear_folder_multi, true);
    }
}
void test_right_click_menus_and_flags() {
    SidebarActionState state = base_state(); const SidebarRow playlist = make_row(RK::Playlist); state = base_state();
    SidebarAction a = resolve_sidebar_action(playlist, EV::RightClick, state); CHECK_EQ(a.menu, MK::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_clear_folder_multi, false); CHECK_EQ(a.right_set_playlist_anchor, true);
    CHECK_EQ(a.right_set_folder_single, false); CHECK_EQ(a.menu_liked, false); CHECK_EQ(a.menu_local_youtube, false); state = base_state();
    state.playlist_clicked_selected = true; state.playlist_multi_count = 1; a = resolve_sidebar_action(playlist, EV::RightClick, state);
    CHECK_EQ(a.menu, MK::SavedPlaylist); CHECK_EQ(a.right_clear_playlist_multi, false); CHECK_EQ(a.right_set_playlist_anchor, true);
    state = base_state(); state.playlist_clicked_selected = true; state.playlist_multi_count = 3;
    a = resolve_sidebar_action(playlist, EV::RightClick, state); CHECK_EQ(a.menu, MK::SavedPlaylistMulti);
    CHECK_EQ(a.right_clear_playlist_multi, false); CHECK_EQ(a.right_set_playlist_anchor, true); state = base_state();
    state.playlist_clicked_selected = false; state.playlist_multi_count = 3; a = resolve_sidebar_action(playlist, EV::RightClick, state);
    CHECK_EQ(a.menu, MK::SavedPlaylist); CHECK_EQ(a.right_clear_playlist_multi, true); state = base_state(); state.protected_row = true;
    a = resolve_sidebar_action(playlist, EV::RightClick, state); CHECK_EQ(a.menu, MK::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_set_playlist_anchor, false); state = base_state();
    state.protected_row = true; state.playlist_clicked_selected = true; state.playlist_multi_count = 3;
    a = resolve_sidebar_action(playlist, EV::RightClick, state); CHECK_EQ(a.menu, MK::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_set_playlist_anchor, false); state = base_state(); state.is_liked = true;
    a = resolve_sidebar_action(playlist, EV::RightClick, state); CHECK_EQ(a.menu_liked, true); CHECK_EQ(a.menu_local_youtube, false);
    const SidebarRow youtube = make_row(RK::YouTubePlaylist); state = base_state(); state.is_liked = true; state.local_youtube = true;
    a = resolve_sidebar_action(youtube, EV::RightClick, state); CHECK_EQ(a.menu, MK::YouTubePlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_clear_folder_multi, false); CHECK_EQ(a.right_set_playlist_anchor, true);
    CHECK_EQ(a.menu_liked, true); CHECK_EQ(a.menu_local_youtube, true); state = base_state(); state.local_youtube = true;
    state.playlist_clicked_selected = true; state.playlist_multi_count = 2; a = resolve_sidebar_action(youtube, EV::RightClick, state);
    CHECK_EQ(a.menu, MK::YouTubePlaylistMulti); CHECK_EQ(a.right_clear_playlist_multi, false); CHECK_EQ(a.right_set_playlist_anchor, true);
    CHECK_EQ(a.menu_local_youtube, true); state = base_state(); state.protected_row = true; state.local_youtube = false;
    a = resolve_sidebar_action(youtube, EV::RightClick, state); CHECK_EQ(a.menu, MK::YouTubePlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_set_playlist_anchor, false);
    /* Folders: keep multi when clicked row is part of it, else singleton. */ for (RK folder_kind : { RK::Root, RK::Child }) {
        const SidebarRow folder = make_row(folder_kind); state = base_state(); a = resolve_sidebar_action(folder, EV::RightClick, state);
        CHECK_EQ(a.menu, MK::Folder); CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_clear_folder_multi, false);
        CHECK_EQ(a.right_set_folder_single, true); CHECK_EQ(a.right_set_playlist_anchor, false);
        CHECK_EQ(a.right_set_active_station, false); state = base_state(); state.folder_clicked_selected = false;
        state.folder_multi_count = 3; a = resolve_sidebar_action(folder, EV::RightClick, state); CHECK_EQ(a.menu, MK::Folder);
        CHECK_EQ(a.right_set_folder_single, true); state = base_state(); state.folder_clicked_selected = true; state.folder_multi_count = 1;
        a = resolve_sidebar_action(folder, EV::RightClick, state); CHECK_EQ(a.menu, MK::Folder);
        CHECK_EQ(a.right_clear_folder_multi, false); CHECK_EQ(a.right_set_folder_single, false); state = base_state();
        state.folder_clicked_selected = true; state.folder_multi_count = 3; a = resolve_sidebar_action(folder, EV::RightClick, state);
        CHECK_EQ(a.menu, MK::FolderMulti); CHECK_EQ(a.right_clear_folder_multi, false); CHECK_EQ(a.right_set_folder_single, false);
    } /* Every other row clears both selections and never sets folder/anchor flags (RadioDefault sets active station only). */
    const RK other_kinds[] = {
        RK::None, RK::TabLocal, RK::TabRadio, RK::TabYouTube, RK::AllTracks, RK::AddFolder, RK::LibraryHeader, RK::PlaylistsHeader,
        RK::FoldersHeader, RK::MyRadiosHeader, RK::RecentHeader, RK::CountriesHeader, RK::CategoriesHeader, RK::FavsHeader,
        RK::FavsGroupHeader, RK::YouTubeHeader, RK::PlaylistsAdd, RK::RadioAdd, RK::YouTubeAdd, RK::LastSearchClear,
        RK::SmartList, RK::RadioDefault, RK::RadioUser, RK::RadioGroupHeader, RK::LastSearch};
    for (RK kind : other_kinds) {
        state = base_state(); a = resolve_sidebar_action(make_row(kind, 2), EV::RightClick, state);
        CHECK_EQ(a.right_clear_playlist_multi, true); CHECK_EQ(a.right_clear_folder_multi, true);
        CHECK_EQ(a.right_set_folder_single, false); CHECK_EQ(a.right_set_playlist_anchor, false);
        CHECK_EQ(a.right_set_active_station, kind == RK::RadioDefault);
    }
    /* Menu kind matrix for the single-menu rows. */ const MK expected_menus[] = {
        MK::None, // None
        MK::None, // TabLocal
        MK::None, // TabRadio
        MK::None, // TabYouTube
        MK::AllTracks, MK::None, // AddFolder
        MK::None, // LibraryHeader
        MK::None, // PlaylistsHeader
        MK::TreeFolders, MK::None, // MyRadiosHeader
        MK::None, // RecentHeader
        MK::TreeCountries, MK::TreeCategories, MK::TreeFavs, MK::None, // FavsGroupHeader
        MK::None, // YouTubeHeader
        MK::PlaylistsAdd, MK::None, // RadioAdd
        MK::YouTubeAdd, MK::None, // LastSearchClear
        MK::None, // SmartList
        MK::RadioStation, MK::RadioUser, MK::None, // RadioGroupHeader
        MK::Recent};
    CHECK_EQ(sizeof(other_kinds) / sizeof(other_kinds[0]), sizeof(expected_menus) / sizeof(expected_menus[0]));
    for (size_t i = 0; i < sizeof(other_kinds) / sizeof(other_kinds[0]); ++i) {
        state = base_state(); a = resolve_sidebar_action(make_row(other_kinds[i], 3), EV::RightClick, state);
        CHECK_EQ(a.menu, expected_menus[i]); CHECK_EQ(a.kind, expected_menus[i] == MK::None ? AK::None : AK::ShowContextMenu);
    } /* AllTracks menu disappears when the library is empty. */
    state = base_state(); state.empty = true; a = resolve_sidebar_action(make_row(RK::AllTracks), EV::RightClick, state);
    CHECK_EQ(a.menu, MK::None); CHECK_EQ(a.kind, AK::None); CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_clear_folder_multi, true);
}
void test_menu_actions() {
    SidebarActionState state = base_state(); state.shuffle = true; SidebarAction a;
    // AllTracks: menu Play starts row 0 ignoring shuffle; Add to Queue.
    a = resolve_sidebar_action(make_row(RK::AllTracks), EV::MenuPlay, state); CHECK_EQ(a.play, PL::AllTracksMenuStartZero);
    CHECK_EQ(a.shuffle_random_start, false); CHECK_EQ(a.open, OP::None); CHECK_EQ(a.play_requires_ready, true);
    a = resolve_sidebar_action(make_row(RK::AllTracks), EV::MenuAddToQueue, state); CHECK_EQ(a.queue, QU::AllTracks); state.empty = true;
    a = resolve_sidebar_action(make_row(RK::AllTracks), EV::MenuPlay, state); CHECK_EQ(a.play, PL::None);
    a = resolve_sidebar_action(make_row(RK::AllTracks), EV::MenuAddToQueue, state); CHECK_EQ(a.queue, QU::None);
    // Saved playlist single: menu Play starts row 0 ignoring shuffle.
    state = base_state(); state.shuffle = true; a = resolve_sidebar_action(make_row(RK::Playlist), EV::MenuPlay, state);
    CHECK_EQ(a.play, PL::SavedPlaylistMenuStartZero); CHECK_EQ(a.shuffle_random_start, false); CHECK_EQ(a.open, OP::None);
    CHECK_EQ(a.play_requires_ready, true); a = resolve_sidebar_action(make_row(RK::Playlist), EV::MenuAddToQueue, state);
    CHECK_EQ(a.queue, QU::SavedPlaylist); state.empty = true; a = resolve_sidebar_action(make_row(RK::Playlist), EV::MenuPlay, state);
    CHECK_EQ(a.play, PL::SavedPlaylistMenuStartZero); a = resolve_sidebar_action(make_row(RK::Playlist), EV::MenuAddToQueue, state);
    CHECK_EQ(a.queue, QU::SavedPlaylist); state = base_state(); state.playlist_clicked_selected = true; state.playlist_multi_count = 2;
    a = resolve_sidebar_action(make_row(RK::Playlist), EV::MenuPlay, state); CHECK_EQ(a.play, PL::None);
    a = resolve_sidebar_action(make_row(RK::Playlist), EV::MenuAddToQueue, state); CHECK_EQ(a.queue, QU::None);
    // YouTube playlist single: menu Play opens view then plays row 0 (shuffle ignored); multi menu has no Play/Add.
    state = base_state(); state.shuffle = true; a = resolve_sidebar_action(make_row(RK::YouTubePlaylist), EV::MenuPlay, state);
    CHECK_EQ(a.open, OP::YouTubePlaylist); CHECK_EQ(a.play, PL::YouTubePlaylistMenuStartZero); CHECK_EQ(a.shuffle_random_start, false);
    CHECK_EQ(a.play_requires_ready, true); a = resolve_sidebar_action(make_row(RK::YouTubePlaylist), EV::MenuAddToQueue, state);
    CHECK_EQ(a.queue, QU::YouTubePlaylist); state = base_state(); state.playlist_clicked_selected = true; state.playlist_multi_count = 2;
    a = resolve_sidebar_action(make_row(RK::YouTubePlaylist), EV::MenuPlay, state); CHECK_EQ(a.play, PL::None); CHECK_EQ(a.open, OP::None);
    a = resolve_sidebar_action(make_row(RK::YouTubePlaylist), EV::MenuAddToQueue, state); CHECK_EQ(a.queue, QU::None);
    // RadioUser: menu Play opens the view and plays liked radios (shuffle-aware inside App).
    state = base_state(); state.shuffle = true; a = resolve_sidebar_action(make_row(RK::RadioUser), EV::MenuPlay, state);
    CHECK_EQ(a.open, OP::RadioUser); CHECK_EQ(a.play, PL::LikedRadios); CHECK_EQ(a.shuffle_random_start, true);
    CHECK_EQ(resolve_sidebar_action(make_row(RK::RadioUser), EV::MenuAddToQueue, state).queue, QU::None); state.shuffle = false;
    a = resolve_sidebar_action(make_row(RK::RadioUser), EV::MenuPlay, state); CHECK_EQ(a.shuffle_random_start, false);
    // Folder menu Play = recursive folder play (shuffle-aware) without opening; multi folder Play starts row 0 ignoring shuffle.
    for (RK kind : { RK::Root, RK::Child }) {
        state = base_state(); state.shuffle = true; a = resolve_sidebar_action(make_row(kind), EV::MenuPlay, state);
        CHECK_EQ(a.play, PL::FolderRecursive); CHECK_EQ(a.open, OP::None); CHECK_EQ(a.shuffle_random_start, true);
        a = resolve_sidebar_action(make_row(kind), EV::MenuAddToQueue, state); CHECK_EQ(a.queue, QU::Folder);
        state.folder_clicked_selected = true; state.folder_multi_count = 2; a = resolve_sidebar_action(make_row(kind), EV::MenuPlay, state);
        CHECK_EQ(a.play, PL::FolderMultiMenuStartZero); CHECK_EQ(a.open, OP::None); CHECK_EQ(a.shuffle_random_start, false);
        CHECK_EQ(a.play_requires_ready, true); a = resolve_sidebar_action(make_row(kind), EV::MenuAddToQueue, state);
        CHECK_EQ(a.queue, QU::FolderMulti);
    } /* Tree headers / other rows have no menu play/queue actions. */
    for (RK kind : { RK::FoldersHeader, RK::CountriesHeader, RK::CategoriesHeader, RK::FavsHeader, RK::LibraryHeader, RK::PlaylistsHeader,
           RK::SmartList, RK::RadioGroupHeader, RK::LastSearchClear }) {
        state = base_state(); a = resolve_sidebar_action(make_row(kind), EV::MenuPlay, state); CHECK_EQ(a.play, PL::None);
        CHECK_EQ(a.queue, QU::None);
    }
}
void test_recent_states() {
    const RS states[] = {
        RS::Unknown, RS::Cached, RS::Loading, RS::Error, RS::Empty};
    for (int source : { 0, 1, 2 }) {
        for (RS recent : states) {
            SidebarActionState state = base_state(); state.recent = recent; state.shuffle = true;
            const SidebarRow row = make_row(RK::LastSearch, source); const SidebarAction click =
                resolve_sidebar_action(row, EV::Click, state);
            CHECK_EQ(click.kind, AK::ActivateRow); CHECK_EQ(click.open, OP::LastSearchFocus); CHECK_EQ(click.focus_search, true);
            CHECK_EQ(click.cancel_pending, true); CHECK_EQ(click.play, PL::None); const SidebarAction enter =
                resolve_sidebar_action(row, EV::Enter, state);
            CHECK_EQ(enter.kind, AK::ActivateRow); CHECK_EQ(enter.open, OP::LastSearchFocus); CHECK_EQ(enter.focus_search, true);
            CHECK_EQ(enter.play, PL::None); const SidebarAction dbl = resolve_sidebar_action(row, EV::DoubleClick, state);
            CHECK_EQ(dbl.kind, AK::ActivateRow); CHECK_EQ(dbl.open, OP::LastSearchFocus); CHECK_EQ(dbl.focus_search, true);
            CHECK_EQ(dbl.cancel_pending, true);
            if (source == 1) { /* YouTube playlist-search recent rows are content-only. */
                CHECK_EQ(dbl.play, PL::None); CHECK_EQ(dbl.defer_recent_play, false);
            } else if (recent == RS::Error || recent == RS::Empty) {
                CHECK_EQ(dbl.play, PL::None); CHECK_EQ(dbl.defer_recent_play, false);
            } else {
                CHECK_EQ(dbl.play, PL::RecentPlay); CHECK_EQ(dbl.defer_recent_play, recent == RS::Unknown || recent == RS::Loading);
                CHECK_EQ(dbl.shuffle_random_start, true); CHECK_EQ(dbl.play_requires_ready, true);
            }
            const SidebarAction menu_play = resolve_sidebar_action(row, EV::MenuPlay, state); CHECK_EQ(menu_play.open, OP::None);
            CHECK_EQ(menu_play.focus_search, false);
            if (recent == RS::Error || recent == RS::Empty) {
                CHECK_EQ(menu_play.play, PL::None);
            } else { /* Menu Play plays for every source, including YouTube playlist-search recent rows. */
                CHECK_EQ(menu_play.play, PL::RecentPlay); CHECK_EQ(menu_play.defer_recent_play, recent == RS::Unknown ||
                             recent == RS::Loading);
                CHECK_EQ(menu_play.shuffle_random_start, true);
            }
            const SidebarAction menu_queue = resolve_sidebar_action(row, EV::MenuAddToQueue, state);
            if (source == 2) { CHECK_EQ(menu_queue.queue, QU::None); } else { CHECK_EQ(menu_queue.queue, QU::Recent); }
            const SidebarAction right = resolve_sidebar_action(row, EV::RightClick, state); CHECK_EQ(right.menu, MK::Recent);
            CHECK_EQ(right.right_clear_playlist_multi, true); CHECK_EQ(right.right_clear_folder_multi, true);
        }
    }
}
void test_play_ready_and_flags() {
    const SidebarActionState base = base_state(); SidebarActionState post;
    /* None is never ready. */ SidebarAction none; post = base_state(); CHECK_EQ(sidebar_play_ready(none, post), false);
    // Activation play actions derived from the resolver.
    const SidebarAction all_tracks = resolve_sidebar_action(make_row(RK::AllTracks), EV::DoubleClick, base);
    CHECK_EQ(all_tracks.play, PL::AllTracksStart); CHECK_EQ(all_tracks.play_requires_ready, true); post = base_state(); post.empty = false;
    CHECK_EQ(sidebar_play_ready(all_tracks, post), true); post.empty = true; CHECK_EQ(sidebar_play_ready(all_tracks, post), false);
    post = base_state(); post.loading = true; post.error = true; CHECK_EQ(sidebar_play_ready(all_tracks, post), true);
    const SidebarAction saved_playlist = resolve_sidebar_action(make_row(RK::Playlist), EV::DoubleClick, base);
    CHECK_EQ(saved_playlist.play, PL::SavedPlaylistStart); CHECK_EQ(saved_playlist.play_requires_ready, true); post = base_state();
    post.empty = false; CHECK_EQ(sidebar_play_ready(saved_playlist, post), true); post.empty = true;
    CHECK_EQ(sidebar_play_ready(saved_playlist, post), false);
    // YouTube playlist: resolver still emits the play intent in empty/loading/error states; the post-open gate decides.
    for (int mask = 0; mask < 8; ++mask) {
        SidebarActionState pre = base_state(); pre.empty = (mask & 1) != 0; pre.loading = (mask & 2) != 0; pre.error = (mask & 4) != 0;
        const SidebarAction yt = resolve_sidebar_action(make_row(RK::YouTubePlaylist), EV::DoubleClick, pre);
        CHECK_EQ(yt.kind, AK::ActivateRow); CHECK_EQ(yt.open, OP::YouTubePlaylist); CHECK_EQ(yt.play, PL::YouTubePlaylistStart);
        CHECK_EQ(yt.play_requires_ready, true); post = base_state(); post.empty = pre.empty; post.loading = pre.loading;
        post.error = pre.error; CHECK_EQ(sidebar_play_ready(yt, post), mask == 0);
    }
    const SidebarAction recent = resolve_sidebar_action(make_row(RK::LastSearch, 0), EV::DoubleClick, base);
    CHECK_EQ(recent.play, PL::RecentPlay); CHECK_EQ(recent.play_requires_ready, true);
    for (RS st : { RS::Unknown, RS::Cached, RS::Loading, RS::Error, RS::Empty }) {
        post = base_state(); post.recent = st; CHECK_EQ(sidebar_play_ready(recent, post), st != RS::Error && st != RS::Empty);
    } /* App-handled plays are ready unconditionally. */
    const SidebarAction folder = resolve_sidebar_action(make_row(RK::Root), EV::DoubleClick, base);
    CHECK_EQ(folder.play, PL::FolderRecursive); CHECK_EQ(folder.play_requires_ready, false); post = base_state(); post.empty = true;
    post.loading = true; post.error = true; CHECK_EQ(sidebar_play_ready(folder, post), true);
    const SidebarAction liked = resolve_sidebar_action(make_row(RK::RadioUser), EV::DoubleClick, base);
    CHECK_EQ(liked.play, PL::LikedRadios); CHECK_EQ(liked.play_requires_ready, false); CHECK_EQ(sidebar_play_ready(liked, post), true);
    const SidebarAction station = resolve_sidebar_action(make_row(RK::RadioDefault), EV::MenuPlay, base);
    CHECK_EQ(station.play, PL::StationGroupCurrentClicked); CHECK_EQ(station.play_requires_ready, false);
    CHECK_EQ(sidebar_play_ready(station, post), true);
    // Menu start-zero plays only gate on emptiness; YouTube playlist menu Play ignores loading/error (row count gate only).
    const SidebarAction menu_all = resolve_sidebar_action(make_row(RK::AllTracks), EV::MenuPlay, base);
    CHECK_EQ(menu_all.play, PL::AllTracksMenuStartZero); CHECK_EQ(menu_all.play_requires_ready, true); post = base_state();
    post.empty = false; CHECK_EQ(sidebar_play_ready(menu_all, post), true); post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_all, post), false); const SidebarAction menu_saved = resolve_sidebar_action(
        make_row(RK::Playlist), EV::MenuPlay, base);
    CHECK_EQ(menu_saved.play, PL::SavedPlaylistMenuStartZero); CHECK_EQ(menu_saved.play_requires_ready, true); post = base_state();
    post.empty = false; CHECK_EQ(sidebar_play_ready(menu_saved, post), true); post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_saved, post), false); const SidebarAction menu_yt = resolve_sidebar_action(
        make_row(RK::YouTubePlaylist), EV::MenuPlay, base);
    CHECK_EQ(menu_yt.play, PL::YouTubePlaylistMenuStartZero); CHECK_EQ(menu_yt.play_requires_ready, true); post = base_state();
    post.loading = true; post.error = true; CHECK_EQ(sidebar_play_ready(menu_yt, post), true); post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_yt, post), false); SidebarActionState multi = base_state(); multi.folder_clicked_selected = true;
    multi.folder_multi_count = 2; const SidebarAction menu_multi = resolve_sidebar_action(make_row(RK::Root), EV::MenuPlay, multi);
    CHECK_EQ(menu_multi.play, PL::FolderMultiMenuStartZero); CHECK_EQ(menu_multi.play_requires_ready, true); post = base_state();
    post.empty = false; CHECK_EQ(sidebar_play_ready(menu_multi, post), true); post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_multi, post), false);
}
void test_shuffle_explorer_and_empty() {
    /* Shuffle on/off on activation plays. */ for (bool shuffle : { false, true }) {
        SidebarActionState state = base_state(); state.shuffle = shuffle; struct DblPlay { SidebarRow row; PL play; };
        const DblPlay plays[] = {
            { make_row(RK::AllTracks), PL::AllTracksStart }, { make_row(RK::Playlist), PL::SavedPlaylistStart },
            { make_row(RK::Root), PL::FolderRecursive }, { make_row(RK::Child), PL::FolderRecursive },
            { make_row(RK::RadioUser), PL::LikedRadios }, { make_row(RK::YouTubePlaylist), PL::YouTubePlaylistStart },
            { make_row(RK::LastSearch, 0), PL::RecentPlay }
        };
        for (const DblPlay& p : plays) {
            const SidebarAction a = resolve_sidebar_action(p.row, EV::DoubleClick, state); CHECK_EQ(a.play, p.play);
            CHECK_EQ(a.shuffle_random_start, shuffle);
        }
        const SidebarAction station = resolve_sidebar_action(make_row(RK::RadioDefault), EV::DoubleClick, state);
        CHECK_EQ(station.kind, AK::SelectAndPlayStation); CHECK_EQ(station.shuffle_random_start, false);
    } /* Empty/loading/error handling. */
    SidebarActionState state = base_state(); state.empty = true; SidebarAction a = resolve_sidebar_action(
        make_row(RK::AllTracks), EV::DoubleClick, state);
    CHECK_EQ(a.kind, AK::ActivateRow); CHECK_EQ(a.open, OP::AllTracks); CHECK_EQ(a.play, PL::None);
    a = resolve_sidebar_action(make_row(RK::Playlist), EV::DoubleClick, state); CHECK_EQ(a.open, OP::SavedPlaylist);
    CHECK_EQ(a.play, PL::None); a = resolve_sidebar_action(make_row(RK::YouTubePlaylist), EV::DoubleClick, state);
    CHECK_EQ(a.open, OP::YouTubePlaylist); CHECK_EQ(a.play, PL::YouTubePlaylistStart); a = resolve_sidebar_action(make_row(RK::RadioUser),
                               EV::DoubleClick, state);
    CHECK_EQ(a.play, PL::LikedRadios); a = resolve_sidebar_action(make_row(RK::Root), EV::DoubleClick, state);
    CHECK_EQ(a.play, PL::FolderRecursive); /* Explorer mode changes folder open variants only. */
    state = base_state(); state.explorer_mode = true; const SidebarRow root = make_row(RK::Root);
    const SidebarRow child = make_row(RK::Child); CHECK_EQ(resolve_sidebar_action(root, EV::Click, state).open, OP::ExplorerOpenRoot);
    CHECK_EQ(resolve_sidebar_action(root, EV::DoubleClick, state).open, OP::ExplorerOpenRoot);
    CHECK_EQ(resolve_sidebar_action(root, EV::DoubleClick, state).play, PL::FolderRecursive);
    CHECK_EQ(resolve_sidebar_action(child, EV::Click, state).open, OP::ExplorerEnterChild);
    CHECK_EQ(resolve_sidebar_action(child, EV::DoubleClick, state).open, OP::ExplorerEnterChild);
    CHECK_EQ(resolve_sidebar_action(child, EV::DoubleClick, state).play, PL::FolderRecursive);
    // Root chevron stays a toggle even in explorer mode.
    const SidebarRow root_chevron = make_row(RK::Root, 0, 0, true); CHECK_EQ(resolve_sidebar_action(root_chevron, EV::Click, state).kind,
             AK::ToggleFolder);
    state.explorer_mode = false; CHECK_EQ(resolve_sidebar_action(root, EV::Click, state).open, OP::FolderView);
    CHECK_EQ(resolve_sidebar_action(child, EV::Click, state).open, OP::FolderView);
}
} // namespace
void run_sidebar_actions_tests() {
    check_row_event_invariants(); test_row_table(); test_tabs(); test_chevrons(); test_radio_group_and_station_dblclick();
    test_sections_and_headers(); test_right_click_menus_and_flags(); test_menu_actions(); test_recent_states(); test_play_ready_and_flags();
    test_shuffle_explorer_and_empty();
}
