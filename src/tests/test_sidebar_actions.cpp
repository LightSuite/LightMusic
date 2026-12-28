#include "sidebar_actions.h"

#include "test_util.h"

namespace {

SidebarRow make_row(SidebarRowKind kind, int last_source = 0, int fav_group = 0,
                    bool chevron = false)
{
    SidebarRow row;
    row.kind = kind;
    row.last_source = last_source;
    row.fav_group = fav_group;
    row.chevron = chevron;
    return row;
}

SidebarActionState base_state()
{
    SidebarActionState state;
    state.tab = SidebarTab::Local;
    state.shuffle = false;
    state.explorer_mode = false;
    state.empty = false;
    state.recent = RecentSearchState::Cached;
    return state;
}

bool is_tab_kind(SidebarRowKind kind)
{
    return kind == SidebarRowKind::TabLocal || kind == SidebarRowKind::TabRadio ||
           kind == SidebarRowKind::TabYouTube;
}

bool is_button_kind(SidebarRowKind kind)
{
    return kind == SidebarRowKind::AddFolder || kind == SidebarRowKind::RadioAdd ||
           kind == SidebarRowKind::PlaylistsAdd || kind == SidebarRowKind::YouTubeAdd ||
           kind == SidebarRowKind::LastSearchClear;
}

// Rows that support Click/Enter activation (old classify != None).
bool is_activatable(SidebarRowKind kind)
{
    return kind != SidebarRowKind::None && !is_tab_kind(kind) && !is_button_kind(kind);
}

bool expected_cancel(SidebarRowKind kind, SidebarEvent event)
{
    if (event == SidebarEvent::Click)
        return is_activatable(kind) || is_tab_kind(kind);
    if (event == SidebarEvent::DoubleClick || event == SidebarEvent::Enter)
        return is_activatable(kind);
    return false;
}

bool expected_focus(SidebarRowKind kind, SidebarEvent event)
{
    if (event == SidebarEvent::Click &&
        (kind == SidebarRowKind::TabRadio || kind == SidebarRowKind::TabYouTube))
        return true;
    if ((event == SidebarEvent::Click || event == SidebarEvent::DoubleClick ||
         event == SidebarEvent::Enter) &&
        kind == SidebarRowKind::LastSearch)
        return true;
    return false;
}

struct RowCase {
    SidebarRowKind kind;
    SidebarActionKind click_kind;
    SidebarActionKind dbl_kind;
    SidebarOpen dbl_open;
    SidebarPlay dbl_play;
    SidebarActionKind enter_kind;
    SidebarActionKind left_kind;
    SidebarActionKind right_kind;
    SidebarSection section;
    SidebarMenuKind right_menu;
    SidebarPlay menu_play;
    SidebarQueue menu_queue;
    SidebarOpen menu_open;
};

void check_row_event_invariants()
{
    const SidebarRowKind kinds[] = {
        SidebarRowKind::None, SidebarRowKind::TabLocal, SidebarRowKind::TabRadio,
        SidebarRowKind::TabYouTube, SidebarRowKind::AllTracks, SidebarRowKind::AddFolder,
        SidebarRowKind::LibraryHeader, SidebarRowKind::PlaylistsHeader,
        SidebarRowKind::FoldersHeader, SidebarRowKind::MyRadiosHeader,
        SidebarRowKind::RecentHeader, SidebarRowKind::CountriesHeader,
        SidebarRowKind::CategoriesHeader, SidebarRowKind::FavsHeader,
        SidebarRowKind::FavsGroupHeader, SidebarRowKind::YouTubeHeader,
        SidebarRowKind::PlaylistsAdd, SidebarRowKind::RadioAdd,
        SidebarRowKind::YouTubeAdd, SidebarRowKind::LastSearchClear,
        SidebarRowKind::Root, SidebarRowKind::Child, SidebarRowKind::Playlist,
        SidebarRowKind::SmartList, SidebarRowKind::RadioDefault,
        SidebarRowKind::RadioUser, SidebarRowKind::RadioGroupHeader,
        SidebarRowKind::LastSearch, SidebarRowKind::YouTubePlaylist
    };
    const SidebarEvent events[] = {
        SidebarEvent::Click, SidebarEvent::DoubleClick, SidebarEvent::Enter,
        SidebarEvent::RightClick, SidebarEvent::KeyLeft, SidebarEvent::KeyRight,
        SidebarEvent::MenuPlay, SidebarEvent::MenuAddToQueue
    };
    for (SidebarRowKind kind : kinds) {
        for (SidebarEvent event : events) {
            const SidebarAction action =
                resolve_sidebar_action(make_row(kind, 2, 0, false), event, base_state());
            CHECK_EQ(action.cancel_pending, expected_cancel(kind, event));
            CHECK_EQ(action.focus_search, expected_focus(kind, event));
            if (event == SidebarEvent::RightClick ||
                event == SidebarEvent::KeyLeft || event == SidebarEvent::KeyRight) {
                CHECK_EQ(action.play, SidebarPlay::None);
                CHECK_EQ(action.queue, SidebarQueue::None);
                CHECK_EQ(action.open, SidebarOpen::None);
            }
            if (event == SidebarEvent::MenuPlay)
                CHECK_EQ(action.queue, SidebarQueue::None);
            if (event == SidebarEvent::MenuAddToQueue) {
                CHECK_EQ(action.play, SidebarPlay::None);
                CHECK_EQ(action.open, SidebarOpen::None);
            }
        }
    }
}

void test_row_table()
{
    const RowCase cases[] = {
        { SidebarRowKind::None, SidebarActionKind::None, SidebarActionKind::None,
          SidebarOpen::None, SidebarPlay::None, SidebarActionKind::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::TabLocal, SidebarActionKind::SwitchTab, SidebarActionKind::None,
          SidebarOpen::None, SidebarPlay::None, SidebarActionKind::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::TabRadio, SidebarActionKind::SwitchTab, SidebarActionKind::None,
          SidebarOpen::None, SidebarPlay::None, SidebarActionKind::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::TabYouTube, SidebarActionKind::SwitchTab, SidebarActionKind::None,
          SidebarOpen::None, SidebarPlay::None, SidebarActionKind::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::AllTracks, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::AllTracks, SidebarPlay::AllTracksStart,
          SidebarActionKind::ActivateRow, SidebarActionKind::None,
          SidebarActionKind::None, SidebarSection::Library, SidebarMenuKind::AllTracks,
          SidebarPlay::AllTracksMenuStartZero, SidebarQueue::AllTracks,
          SidebarOpen::None },
        { SidebarRowKind::AddFolder, SidebarActionKind::AddFolderDialog,
          SidebarActionKind::None, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarActionKind::None,
          SidebarSection::Library, SidebarMenuKind::None, SidebarPlay::None,
          SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::LibraryHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::Library,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::PlaylistsHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::Playlists,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::FoldersHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::Folders,
          SidebarMenuKind::TreeFolders, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::MyRadiosHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::MyRadios,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::RecentHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::RecentRadio,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::CountriesHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::Countries,
          SidebarMenuKind::TreeCountries, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::CategoriesHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::Categories,
          SidebarMenuKind::TreeCategories, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::FavsHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::Favs,
          SidebarMenuKind::TreeFavs, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::FavsGroupHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::FavsMtv,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::YouTubeHeader, SidebarActionKind::ToggleSection,
          SidebarActionKind::Consume, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::ToggleSection, SidebarActionKind::CollapseSection,
          SidebarActionKind::ExpandSection, SidebarSection::MyYouTube,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::PlaylistsAdd, SidebarActionKind::PlaylistsAddMenu,
          SidebarActionKind::None, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarActionKind::None,
          SidebarSection::Library, SidebarMenuKind::PlaylistsAdd, SidebarPlay::None,
          SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::RadioAdd, SidebarActionKind::AddRadioDialog,
          SidebarActionKind::None, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarActionKind::None,
          SidebarSection::Library, SidebarMenuKind::None, SidebarPlay::None,
          SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::YouTubeAdd, SidebarActionKind::YouTubeAddMenu,
          SidebarActionKind::None, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarActionKind::None,
          SidebarSection::Library, SidebarMenuKind::YouTubeAdd, SidebarPlay::None,
          SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::LastSearchClear, SidebarActionKind::ClearRecentSearches,
          SidebarActionKind::None, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::None, SidebarActionKind::None, SidebarActionKind::None,
          SidebarSection::Library, SidebarMenuKind::None, SidebarPlay::None,
          SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::Root, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::FolderView,
          SidebarPlay::FolderRecursive, SidebarActionKind::ActivateRow,
          SidebarActionKind::CollapseFolder, SidebarActionKind::ExpandFolder,
          SidebarSection::Library, SidebarMenuKind::Folder,
          SidebarPlay::FolderRecursive, SidebarQueue::Folder, SidebarOpen::None },
        { SidebarRowKind::Child, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::FolderView,
          SidebarPlay::FolderRecursive, SidebarActionKind::ActivateRow,
          SidebarActionKind::CollapseParentFolder, SidebarActionKind::None,
          SidebarSection::Library, SidebarMenuKind::Folder,
          SidebarPlay::FolderRecursive, SidebarQueue::Folder, SidebarOpen::None },
        { SidebarRowKind::Playlist, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::SavedPlaylist,
          SidebarPlay::SavedPlaylistStart, SidebarActionKind::ActivateRow,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::SavedPlaylist, SidebarPlay::SavedPlaylistMenuStartZero,
          SidebarQueue::SavedPlaylist, SidebarOpen::None },
        { SidebarRowKind::SmartList, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::SmartList, SidebarPlay::None,
          SidebarActionKind::ActivateRow, SidebarActionKind::None,
          SidebarActionKind::None, SidebarSection::Library, SidebarMenuKind::None,
          SidebarPlay::None, SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::RadioDefault, SidebarActionKind::SelectStation,
          SidebarActionKind::SelectAndPlayStation, SidebarOpen::None, SidebarPlay::None,
          SidebarActionKind::SelectStation, SidebarActionKind::None,
          SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::RadioStation, SidebarPlay::StationGroupCurrentClicked,
          SidebarQueue::None, SidebarOpen::None },
        { SidebarRowKind::RadioUser, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::RadioUser,
          SidebarPlay::LikedRadios, SidebarActionKind::ActivateRow,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::RadioUser, SidebarPlay::LikedRadios, SidebarQueue::None,
          SidebarOpen::RadioUser },
        { SidebarRowKind::RadioGroupHeader, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::RadioGroup, SidebarPlay::None,
          SidebarActionKind::ActivateRow, SidebarActionKind::CollapseRadioGroup,
          SidebarActionKind::ExpandRadioGroup, SidebarSection::Library,
          SidebarMenuKind::None, SidebarPlay::None, SidebarQueue::None,
          SidebarOpen::None },
        { SidebarRowKind::LastSearch, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::LastSearchFocus,
          SidebarPlay::RecentPlay, SidebarActionKind::ActivateRow,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::Recent, SidebarPlay::RecentPlay, SidebarQueue::Recent,
          SidebarOpen::None },
        { SidebarRowKind::YouTubePlaylist, SidebarActionKind::ActivateRow,
          SidebarActionKind::ActivateRow, SidebarOpen::YouTubePlaylist,
          SidebarPlay::YouTubePlaylistStart, SidebarActionKind::ActivateRow,
          SidebarActionKind::None, SidebarActionKind::None, SidebarSection::Library,
          SidebarMenuKind::YouTubePlaylist,
          SidebarPlay::YouTubePlaylistMenuStartZero, SidebarQueue::YouTubePlaylist,
          SidebarOpen::YouTubePlaylist }
    };
    const SidebarActionState state = base_state();
    for (const RowCase& c : cases) {
        const int last_source = c.kind == SidebarRowKind::RecentHeader ? 2 : 0;
        const SidebarRow row = make_row(c.kind, last_source, 0, false);
        const SidebarAction click = resolve_sidebar_action(row, SidebarEvent::Click, state);
        CHECK_EQ(click.kind, c.click_kind);
        CHECK_EQ(click.open, (c.kind == SidebarRowKind::AllTracks)
                                 ? SidebarOpen::AllTracks
                                 : (c.kind == SidebarRowKind::Playlist)
                                       ? SidebarOpen::SavedPlaylist
                                       : (c.kind == SidebarRowKind::SmartList)
                                             ? SidebarOpen::SmartList
                                             : (c.kind == SidebarRowKind::RadioUser)
                                                   ? SidebarOpen::RadioUser
                                                   : (c.kind == SidebarRowKind::RadioGroupHeader)
                                                         ? SidebarOpen::RadioGroup
                                                         : (c.kind == SidebarRowKind::LastSearch)
                                                               ? SidebarOpen::LastSearchFocus
                                                               : (c.kind == SidebarRowKind::YouTubePlaylist)
                                                                     ? SidebarOpen::YouTubePlaylist
                                                                     : (c.kind == SidebarRowKind::Root ||
                                                                        c.kind == SidebarRowKind::Child)
                                                                           ? SidebarOpen::FolderView
                                                                           : SidebarOpen::None);
        CHECK_EQ(click.play, SidebarPlay::None);
        CHECK_EQ(click.queue, SidebarQueue::None);
        CHECK_EQ(click.section, c.section);

        const SidebarAction dbl =
            resolve_sidebar_action(row, SidebarEvent::DoubleClick, state);
        CHECK_EQ(dbl.kind, c.dbl_kind);
        CHECK_EQ(dbl.open, c.dbl_open);
        CHECK_EQ(dbl.play, c.dbl_play);
        CHECK_EQ(dbl.queue, SidebarQueue::None);
        CHECK_EQ(dbl.section, c.section);

        const SidebarAction enter = resolve_sidebar_action(row, SidebarEvent::Enter, state);
        CHECK_EQ(enter.kind, c.enter_kind);
        CHECK_EQ(enter.play, SidebarPlay::None);
        CHECK_EQ(enter.queue, SidebarQueue::None);

        const SidebarAction left =
            resolve_sidebar_action(row, SidebarEvent::KeyLeft, state);
        CHECK_EQ(left.kind, c.left_kind);
        CHECK_EQ(left.section, c.section);
        const SidebarAction right_key =
            resolve_sidebar_action(row, SidebarEvent::KeyRight, state);
        CHECK_EQ(right_key.kind, c.right_kind);
        CHECK_EQ(right_key.section, c.section);

        const SidebarAction right =
            resolve_sidebar_action(row, SidebarEvent::RightClick, state);
        CHECK_EQ(right.menu, c.right_menu);
        CHECK_EQ(right.kind, c.right_menu == SidebarMenuKind::None
                                 ? SidebarActionKind::None
                                 : SidebarActionKind::ShowContextMenu);

        const SidebarAction menu_play =
            resolve_sidebar_action(row, SidebarEvent::MenuPlay, state);
        CHECK_EQ(menu_play.play, c.menu_play);
        CHECK_EQ(menu_play.open, c.menu_open);

        const SidebarAction menu_queue =
            resolve_sidebar_action(row, SidebarEvent::MenuAddToQueue, state);
        CHECK_EQ(menu_queue.queue, c.menu_queue);
    }
}

void test_tabs()
{
    struct TabCase {
        SidebarRowKind kind;
        SidebarTab tab;
        bool focus;
    };
    const TabCase cases[] = {
        { SidebarRowKind::TabLocal, SidebarTab::Local, false },
        { SidebarRowKind::TabRadio, SidebarTab::Radio, true },
        { SidebarRowKind::TabYouTube, SidebarTab::YouTube, true }
    };
    const SidebarActionState state = base_state();
    for (const TabCase& c : cases) {
        const SidebarRow row = make_row(c.kind);
        const SidebarAction click = resolve_sidebar_action(row, SidebarEvent::Click, state);
        CHECK_EQ(click.kind, SidebarActionKind::SwitchTab);
        CHECK_EQ(click.tab, c.tab);
        CHECK_EQ(click.focus_search, c.focus);
        CHECK_EQ(click.cancel_pending, true);
        CHECK_EQ(click.open, SidebarOpen::None);
        CHECK_EQ(click.play, SidebarPlay::None);
        CHECK_EQ(click.queue, SidebarQueue::None);

        const SidebarAction dbl =
            resolve_sidebar_action(row, SidebarEvent::DoubleClick, state);
        CHECK_EQ(dbl.kind, SidebarActionKind::None);
        CHECK_EQ(dbl.tab, state.tab);
        CHECK_EQ(dbl.cancel_pending, false);
        CHECK_EQ(dbl.focus_search, false);
        const SidebarAction enter = resolve_sidebar_action(row, SidebarEvent::Enter, state);
        CHECK_EQ(enter.kind, SidebarActionKind::None);
        CHECK_EQ(enter.focus_search, false);
        const SidebarAction right =
            resolve_sidebar_action(row, SidebarEvent::RightClick, state);
        CHECK_EQ(right.menu, SidebarMenuKind::None);
        CHECK_EQ(right.right_clear_playlist_multi, true);
        CHECK_EQ(right.right_clear_folder_multi, true);
        CHECK_EQ(right.kind, SidebarActionKind::None);
        for (SidebarEvent event : { SidebarEvent::KeyLeft, SidebarEvent::KeyRight,
                                    SidebarEvent::MenuPlay, SidebarEvent::MenuAddToQueue }) {
            const SidebarAction a = resolve_sidebar_action(row, event, state);
            CHECK_EQ(a.kind, SidebarActionKind::None);
            CHECK_EQ(a.cancel_pending, false);
            CHECK_EQ(a.focus_search, false);
        }
    }
}

void test_chevrons()
{
    const SidebarActionState state = base_state();
    const SidebarRow root = make_row(SidebarRowKind::Root, 0, 0, true);
    const SidebarAction root_click = resolve_sidebar_action(root, SidebarEvent::Click, state);
    CHECK_EQ(root_click.kind, SidebarActionKind::ToggleFolder);
    CHECK_EQ(root_click.cancel_pending, true);
    CHECK_EQ(root_click.open, SidebarOpen::None);
    CHECK_EQ(root_click.play, SidebarPlay::None);
    const SidebarAction root_dbl =
        resolve_sidebar_action(root, SidebarEvent::DoubleClick, state);
    CHECK_EQ(root_dbl.kind, SidebarActionKind::Consume);
    CHECK_EQ(root_dbl.cancel_pending, true);
    CHECK_EQ(root_dbl.open, SidebarOpen::None);
    CHECK_EQ(root_dbl.play, SidebarPlay::None);
    const SidebarAction root_enter = resolve_sidebar_action(root, SidebarEvent::Enter, state);
    CHECK_EQ(root_enter.kind, SidebarActionKind::ToggleFolder);
    CHECK_EQ(root_enter.cancel_pending, true);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::KeyLeft, state).kind,
             SidebarActionKind::CollapseFolder);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::KeyRight, state).kind,
             SidebarActionKind::ExpandFolder);
    const SidebarAction root_right =
        resolve_sidebar_action(root, SidebarEvent::RightClick, state);
    CHECK_EQ(root_right.menu, SidebarMenuKind::Folder);
    CHECK_EQ(root_right.right_clear_playlist_multi, true);
    CHECK_EQ(root_right.right_clear_folder_multi, false);
    CHECK_EQ(root_right.right_set_folder_single, true);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::MenuPlay, state).play,
             SidebarPlay::FolderRecursive);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::MenuAddToQueue, state).queue,
             SidebarQueue::Folder);

    for (SidebarRowKind kind :
         { SidebarRowKind::RadioGroupHeader }) {
        const SidebarRow group = make_row(kind, 0, 7, true);
        const SidebarAction click = resolve_sidebar_action(group, SidebarEvent::Click, state);
        CHECK_EQ(click.kind, SidebarActionKind::ToggleRadioGroup);
        CHECK_EQ(click.cancel_pending, true);
        const SidebarAction dbl =
            resolve_sidebar_action(group, SidebarEvent::DoubleClick, state);
        CHECK_EQ(dbl.kind, SidebarActionKind::Consume);
        CHECK_EQ(dbl.cancel_pending, true);
        CHECK_EQ(resolve_sidebar_action(group, SidebarEvent::Enter, state).kind,
                 SidebarActionKind::ToggleRadioGroup);
        CHECK_EQ(resolve_sidebar_action(group, SidebarEvent::KeyLeft, state).kind,
                 SidebarActionKind::CollapseRadioGroup);
        CHECK_EQ(resolve_sidebar_action(group, SidebarEvent::KeyRight, state).kind,
                 SidebarActionKind::ExpandRadioGroup);
        const SidebarAction right =
            resolve_sidebar_action(group, SidebarEvent::RightClick, state);
        CHECK_EQ(right.menu, SidebarMenuKind::None);
        CHECK_EQ(right.right_clear_playlist_multi, true);
        CHECK_EQ(right.right_clear_folder_multi, true);
        CHECK_EQ(resolve_sidebar_action(group, SidebarEvent::MenuPlay, state).play,
                 SidebarPlay::None);
    }
}

void test_radio_group_and_station_dblclick()
{
    // Current behavior: Radio group header double-click opens the group view
    // only (ContentOnly). The RESTORE play-all double-click rule is NOT
    // implemented; this test pins the current no-play behavior.
    SidebarActionState state = base_state();
    state.shuffle = true;
    const SidebarRow group = make_row(SidebarRowKind::RadioGroupHeader, 0, 3, false);
    const SidebarAction group_dbl =
        resolve_sidebar_action(group, SidebarEvent::DoubleClick, state);
    CHECK_EQ(group_dbl.kind, SidebarActionKind::ActivateRow);
    CHECK_EQ(group_dbl.open, SidebarOpen::RadioGroup);
    CHECK_EQ(group_dbl.play, SidebarPlay::None);
    CHECK_EQ(group_dbl.cancel_pending, true);

    // Radio station double-click: select + play group queue current=clicked
    // through the sidebar-specific path; menu Play uses the group-view path.
    const SidebarRow station = make_row(SidebarRowKind::RadioDefault, 0, 0, false);
    const SidebarAction station_click =
        resolve_sidebar_action(station, SidebarEvent::Click, state);
    CHECK_EQ(station_click.kind, SidebarActionKind::SelectStation);
    CHECK_EQ(station_click.open, SidebarOpen::None);
    CHECK_EQ(station_click.play, SidebarPlay::None);
    const SidebarAction station_dbl =
        resolve_sidebar_action(station, SidebarEvent::DoubleClick, state);
    CHECK_EQ(station_dbl.kind, SidebarActionKind::SelectAndPlayStation);
    CHECK_EQ(station_dbl.open, SidebarOpen::None);
    CHECK_EQ(station_dbl.play, SidebarPlay::None);
    CHECK_EQ(station_dbl.cancel_pending, true);
    const SidebarAction station_menu =
        resolve_sidebar_action(station, SidebarEvent::MenuPlay, state);
    CHECK_EQ(station_menu.kind, SidebarActionKind::None);
    CHECK_EQ(station_menu.open, SidebarOpen::None);
    CHECK_EQ(station_menu.play, SidebarPlay::StationGroupCurrentClicked);
    CHECK_EQ(station_menu.shuffle_random_start, false);
    CHECK_EQ(station_menu.play_requires_ready, false);
    CHECK_EQ(resolve_sidebar_action(station, SidebarEvent::MenuAddToQueue, state).queue,
             SidebarQueue::None);
    const SidebarAction station_right =
        resolve_sidebar_action(station, SidebarEvent::RightClick, state);
    CHECK_EQ(station_right.menu, SidebarMenuKind::RadioStation);
    CHECK_EQ(station_right.right_clear_playlist_multi, true);
    CHECK_EQ(station_right.right_clear_folder_multi, true);
    CHECK_EQ(station_right.right_set_active_station, true);
    CHECK_EQ(station_right.right_set_playlist_anchor, false);
}

void test_sections_and_headers()
{
    struct HeaderCase {
        SidebarRowKind kind;
        SidebarSection section;
        SidebarMenuKind menu;
    };
    const HeaderCase headers[] = {
        { SidebarRowKind::LibraryHeader, SidebarSection::Library, SidebarMenuKind::None },
        { SidebarRowKind::PlaylistsHeader, SidebarSection::Playlists, SidebarMenuKind::None },
        { SidebarRowKind::FoldersHeader, SidebarSection::Folders, SidebarMenuKind::TreeFolders },
        { SidebarRowKind::MyRadiosHeader, SidebarSection::MyRadios, SidebarMenuKind::None },
        { SidebarRowKind::CountriesHeader, SidebarSection::Countries, SidebarMenuKind::TreeCountries },
        { SidebarRowKind::CategoriesHeader, SidebarSection::Categories, SidebarMenuKind::TreeCategories },
        { SidebarRowKind::FavsHeader, SidebarSection::Favs, SidebarMenuKind::TreeFavs },
        { SidebarRowKind::YouTubeHeader, SidebarSection::MyYouTube, SidebarMenuKind::None }
    };
    const SidebarActionState state = base_state();
    for (const HeaderCase& h : headers) {
        const SidebarRow row = make_row(h.kind);
        const SidebarAction click = resolve_sidebar_action(row, SidebarEvent::Click, state);
        CHECK_EQ(click.kind, SidebarActionKind::ToggleSection);
        CHECK_EQ(click.section, h.section);
        CHECK_EQ(click.cancel_pending, true);
        const SidebarAction dbl =
            resolve_sidebar_action(row, SidebarEvent::DoubleClick, state);
        CHECK_EQ(dbl.kind, SidebarActionKind::Consume);
        CHECK_EQ(dbl.section, h.section);
        CHECK_EQ(dbl.cancel_pending, true);
        const SidebarAction enter = resolve_sidebar_action(row, SidebarEvent::Enter, state);
        CHECK_EQ(enter.kind, SidebarActionKind::ToggleSection);
        CHECK_EQ(enter.section, h.section);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyLeft, state).kind,
                 SidebarActionKind::CollapseSection);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyLeft, state).section, h.section);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyRight, state).kind,
                 SidebarActionKind::ExpandSection);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyRight, state).section, h.section);
        const SidebarAction right =
            resolve_sidebar_action(row, SidebarEvent::RightClick, state);
        CHECK_EQ(right.menu, h.menu);
        CHECK_EQ(right.right_clear_playlist_multi, true);
        CHECK_EQ(right.right_clear_folder_multi, true);
        CHECK_EQ(right.kind, h.menu == SidebarMenuKind::None
                                 ? SidebarActionKind::None
                                 : SidebarActionKind::ShowContextMenu);
    }
    // Recent header: source 2 = radio RECENT, anything else = YouTube RECENT.
    for (int source : { 0, 1, 2, 3 }) {
        const SidebarRow row = make_row(SidebarRowKind::RecentHeader, source);
        const SidebarAction click = resolve_sidebar_action(row, SidebarEvent::Click, state);
        CHECK_EQ(click.kind, SidebarActionKind::ToggleSection);
        CHECK_EQ(click.section, source == 2 ? SidebarSection::RecentRadio
                                            : SidebarSection::RecentYouTube);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::RightClick, state).menu,
                 SidebarMenuKind::None);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyLeft, state).section,
                 source == 2 ? SidebarSection::RecentRadio
                             : SidebarSection::RecentYouTube);
    }
    // FAVS group mapping 0..5 plus out-of-range -> Liquid.
    const SidebarSection favs_sections[] = {
        SidebarSection::FavsMtv, SidebarSection::FavsTatw,
        SidebarSection::FavsNumetal, SidebarSection::FavsPop,
        SidebarSection::FavsDnb, SidebarSection::FavsLiquid
    };
    for (int g = 0; g <= 6; ++g) {
        const SidebarRow row = make_row(SidebarRowKind::FavsGroupHeader, 0, g);
        const SidebarSection expected = favs_sections[g < 6 ? g : 5];
        const SidebarAction click = resolve_sidebar_action(row, SidebarEvent::Click, state);
        CHECK_EQ(click.kind, SidebarActionKind::ToggleSection);
        CHECK_EQ(click.section, expected);
        const SidebarAction dbl =
            resolve_sidebar_action(row, SidebarEvent::DoubleClick, state);
        CHECK_EQ(dbl.kind, SidebarActionKind::Consume);
        CHECK_EQ(dbl.section, expected);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::Enter, state).section, expected);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyLeft, state).kind,
                 SidebarActionKind::CollapseSection);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyLeft, state).section, expected);
        CHECK_EQ(resolve_sidebar_action(row, SidebarEvent::KeyRight, state).section, expected);
        const SidebarAction right =
            resolve_sidebar_action(row, SidebarEvent::RightClick, state);
        CHECK_EQ(right.menu, SidebarMenuKind::None);
        CHECK_EQ(right.right_clear_playlist_multi, true);
        CHECK_EQ(right.right_clear_folder_multi, true);
    }
}

void test_right_click_menus_and_flags()
{
    SidebarActionState state = base_state();
    const SidebarRow playlist = make_row(SidebarRowKind::Playlist);

    state = base_state();
    SidebarAction a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_clear_folder_multi, false);
    CHECK_EQ(a.right_set_playlist_anchor, true);
    CHECK_EQ(a.right_set_folder_single, false);
    CHECK_EQ(a.menu_liked, false);
    CHECK_EQ(a.menu_local_youtube, false);

    state = base_state();
    state.playlist_clicked_selected = true;
    state.playlist_multi_count = 1;
    a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, false);
    CHECK_EQ(a.right_set_playlist_anchor, true);

    state = base_state();
    state.playlist_clicked_selected = true;
    state.playlist_multi_count = 3;
    a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::SavedPlaylistMulti);
    CHECK_EQ(a.right_clear_playlist_multi, false);
    CHECK_EQ(a.right_set_playlist_anchor, true);

    state = base_state();
    state.playlist_clicked_selected = false;
    state.playlist_multi_count = 3;
    a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true);

    state = base_state();
    state.protected_row = true;
    a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_set_playlist_anchor, false);

    state = base_state();
    state.protected_row = true;
    state.playlist_clicked_selected = true;
    state.playlist_multi_count = 3;
    a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::SavedPlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_set_playlist_anchor, false);

    state = base_state();
    state.is_liked = true;
    a = resolve_sidebar_action(playlist, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu_liked, true);
    CHECK_EQ(a.menu_local_youtube, false);

    const SidebarRow youtube = make_row(SidebarRowKind::YouTubePlaylist);
    state = base_state();
    state.is_liked = true;
    state.local_youtube = true;
    a = resolve_sidebar_action(youtube, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::YouTubePlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_clear_folder_multi, false);
    CHECK_EQ(a.right_set_playlist_anchor, true);
    CHECK_EQ(a.menu_liked, true);
    CHECK_EQ(a.menu_local_youtube, true);

    state = base_state();
    state.local_youtube = true;
    state.playlist_clicked_selected = true;
    state.playlist_multi_count = 2;
    a = resolve_sidebar_action(youtube, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::YouTubePlaylistMulti);
    CHECK_EQ(a.right_clear_playlist_multi, false);
    CHECK_EQ(a.right_set_playlist_anchor, true);
    CHECK_EQ(a.menu_local_youtube, true);

    state = base_state();
    state.protected_row = true;
    state.local_youtube = false;
    a = resolve_sidebar_action(youtube, SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::YouTubePlaylist);
    CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_set_playlist_anchor, false);

    // Folders: keep multi when clicked row is part of it, else singleton.
    for (SidebarRowKind folder_kind : { SidebarRowKind::Root, SidebarRowKind::Child }) {
        const SidebarRow folder = make_row(folder_kind);
        state = base_state();
        a = resolve_sidebar_action(folder, SidebarEvent::RightClick, state);
        CHECK_EQ(a.menu, SidebarMenuKind::Folder);
        CHECK_EQ(a.right_clear_playlist_multi, true);
        CHECK_EQ(a.right_clear_folder_multi, false);
        CHECK_EQ(a.right_set_folder_single, true);
        CHECK_EQ(a.right_set_playlist_anchor, false);
        CHECK_EQ(a.right_set_active_station, false);

        state = base_state();
        state.folder_clicked_selected = false;
        state.folder_multi_count = 3;
        a = resolve_sidebar_action(folder, SidebarEvent::RightClick, state);
        CHECK_EQ(a.menu, SidebarMenuKind::Folder);
        CHECK_EQ(a.right_set_folder_single, true);

        state = base_state();
        state.folder_clicked_selected = true;
        state.folder_multi_count = 1;
        a = resolve_sidebar_action(folder, SidebarEvent::RightClick, state);
        CHECK_EQ(a.menu, SidebarMenuKind::Folder);
        CHECK_EQ(a.right_clear_folder_multi, false);
        CHECK_EQ(a.right_set_folder_single, false);

        state = base_state();
        state.folder_clicked_selected = true;
        state.folder_multi_count = 3;
        a = resolve_sidebar_action(folder, SidebarEvent::RightClick, state);
        CHECK_EQ(a.menu, SidebarMenuKind::FolderMulti);
        CHECK_EQ(a.right_clear_folder_multi, false);
        CHECK_EQ(a.right_set_folder_single, false);
    }

    // Every other row clears both selections and never sets folder/anchor
    // flags (RadioDefault sets active station only).
    const SidebarRowKind other_kinds[] = {
        SidebarRowKind::None, SidebarRowKind::TabLocal, SidebarRowKind::TabRadio,
        SidebarRowKind::TabYouTube, SidebarRowKind::AllTracks, SidebarRowKind::AddFolder,
        SidebarRowKind::LibraryHeader, SidebarRowKind::PlaylistsHeader,
        SidebarRowKind::FoldersHeader, SidebarRowKind::MyRadiosHeader,
        SidebarRowKind::RecentHeader, SidebarRowKind::CountriesHeader,
        SidebarRowKind::CategoriesHeader, SidebarRowKind::FavsHeader,
        SidebarRowKind::FavsGroupHeader, SidebarRowKind::YouTubeHeader,
        SidebarRowKind::PlaylistsAdd, SidebarRowKind::RadioAdd,
        SidebarRowKind::YouTubeAdd, SidebarRowKind::LastSearchClear,
        SidebarRowKind::SmartList, SidebarRowKind::RadioDefault,
        SidebarRowKind::RadioUser, SidebarRowKind::RadioGroupHeader,
        SidebarRowKind::LastSearch
    };
    for (SidebarRowKind kind : other_kinds) {
        state = base_state();
        a = resolve_sidebar_action(make_row(kind, 2), SidebarEvent::RightClick, state);
        CHECK_EQ(a.right_clear_playlist_multi, true);
        CHECK_EQ(a.right_clear_folder_multi, true);
        CHECK_EQ(a.right_set_folder_single, false);
        CHECK_EQ(a.right_set_playlist_anchor, false);
        CHECK_EQ(a.right_set_active_station, kind == SidebarRowKind::RadioDefault);
    }

    // Menu kind matrix for the single-menu rows.
    const SidebarMenuKind expected_menus[] = {
        SidebarMenuKind::None, // None
        SidebarMenuKind::None, // TabLocal
        SidebarMenuKind::None, // TabRadio
        SidebarMenuKind::None, // TabYouTube
        SidebarMenuKind::AllTracks,
        SidebarMenuKind::None, // AddFolder
        SidebarMenuKind::None, // LibraryHeader
        SidebarMenuKind::None, // PlaylistsHeader
        SidebarMenuKind::TreeFolders,
        SidebarMenuKind::None, // MyRadiosHeader
        SidebarMenuKind::None, // RecentHeader
        SidebarMenuKind::TreeCountries,
        SidebarMenuKind::TreeCategories,
        SidebarMenuKind::TreeFavs,
        SidebarMenuKind::None, // FavsGroupHeader
        SidebarMenuKind::None, // YouTubeHeader
        SidebarMenuKind::PlaylistsAdd,
        SidebarMenuKind::None, // RadioAdd
        SidebarMenuKind::YouTubeAdd,
        SidebarMenuKind::None, // LastSearchClear
        SidebarMenuKind::None, // SmartList
        SidebarMenuKind::RadioStation,
        SidebarMenuKind::RadioUser,
        SidebarMenuKind::None, // RadioGroupHeader
        SidebarMenuKind::Recent
    };
    CHECK_EQ(sizeof(other_kinds) / sizeof(other_kinds[0]),
             sizeof(expected_menus) / sizeof(expected_menus[0]));
    for (size_t i = 0; i < sizeof(other_kinds) / sizeof(other_kinds[0]); ++i) {
        state = base_state();
        a = resolve_sidebar_action(make_row(other_kinds[i], 3), SidebarEvent::RightClick, state);
        CHECK_EQ(a.menu, expected_menus[i]);
        CHECK_EQ(a.kind, expected_menus[i] == SidebarMenuKind::None
                             ? SidebarActionKind::None
                             : SidebarActionKind::ShowContextMenu);
    }
    // AllTracks menu disappears when the library is empty.
    state = base_state();
    state.empty = true;
    a = resolve_sidebar_action(make_row(SidebarRowKind::AllTracks),
                               SidebarEvent::RightClick, state);
    CHECK_EQ(a.menu, SidebarMenuKind::None);
    CHECK_EQ(a.kind, SidebarActionKind::None);
    CHECK_EQ(a.right_clear_playlist_multi, true);
    CHECK_EQ(a.right_clear_folder_multi, true);
}

void test_menu_actions()
{
    SidebarActionState state = base_state();
    state.shuffle = true;
    SidebarAction a;

    // AllTracks: menu Play starts row 0 ignoring shuffle; Add to Queue.
    a = resolve_sidebar_action(make_row(SidebarRowKind::AllTracks),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.play, SidebarPlay::AllTracksMenuStartZero);
    CHECK_EQ(a.shuffle_random_start, false);
    CHECK_EQ(a.open, SidebarOpen::None);
    CHECK_EQ(a.play_requires_ready, true);
    a = resolve_sidebar_action(make_row(SidebarRowKind::AllTracks),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::AllTracks);
    state.empty = true;
    a = resolve_sidebar_action(make_row(SidebarRowKind::AllTracks),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.play, SidebarPlay::None);
    a = resolve_sidebar_action(make_row(SidebarRowKind::AllTracks),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::None);

    // Saved playlist single: menu Play starts row 0 ignoring shuffle.
    state = base_state();
    state.shuffle = true;
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.play, SidebarPlay::SavedPlaylistMenuStartZero);
    CHECK_EQ(a.shuffle_random_start, false);
    CHECK_EQ(a.open, SidebarOpen::None);
    CHECK_EQ(a.play_requires_ready, true);
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::SavedPlaylist);
    state.empty = true;
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.play, SidebarPlay::SavedPlaylistMenuStartZero);
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::SavedPlaylist);
    state = base_state();
    state.playlist_clicked_selected = true;
    state.playlist_multi_count = 2;
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.play, SidebarPlay::None);
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::None);

    // YouTube playlist single: menu Play opens view then plays row 0
    // (shuffle ignored); multi menu has no Play/Add.
    state = base_state();
    state.shuffle = true;
    a = resolve_sidebar_action(make_row(SidebarRowKind::YouTubePlaylist),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.open, SidebarOpen::YouTubePlaylist);
    CHECK_EQ(a.play, SidebarPlay::YouTubePlaylistMenuStartZero);
    CHECK_EQ(a.shuffle_random_start, false);
    CHECK_EQ(a.play_requires_ready, true);
    a = resolve_sidebar_action(make_row(SidebarRowKind::YouTubePlaylist),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::YouTubePlaylist);
    state = base_state();
    state.playlist_clicked_selected = true;
    state.playlist_multi_count = 2;
    a = resolve_sidebar_action(make_row(SidebarRowKind::YouTubePlaylist),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.play, SidebarPlay::None);
    CHECK_EQ(a.open, SidebarOpen::None);
    a = resolve_sidebar_action(make_row(SidebarRowKind::YouTubePlaylist),
                               SidebarEvent::MenuAddToQueue, state);
    CHECK_EQ(a.queue, SidebarQueue::None);

    // RadioUser: menu Play opens the view and plays liked radios
    // (shuffle-aware inside App).
    state = base_state();
    state.shuffle = true;
    a = resolve_sidebar_action(make_row(SidebarRowKind::RadioUser),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.open, SidebarOpen::RadioUser);
    CHECK_EQ(a.play, SidebarPlay::LikedRadios);
    CHECK_EQ(a.shuffle_random_start, true);
    CHECK_EQ(resolve_sidebar_action(make_row(SidebarRowKind::RadioUser),
                                    SidebarEvent::MenuAddToQueue, state).queue,
             SidebarQueue::None);
    state.shuffle = false;
    a = resolve_sidebar_action(make_row(SidebarRowKind::RadioUser),
                               SidebarEvent::MenuPlay, state);
    CHECK_EQ(a.shuffle_random_start, false);

    // Folder menu Play = recursive folder play (shuffle-aware) without
    // opening; multi folder Play starts row 0 ignoring shuffle.
    for (SidebarRowKind kind : { SidebarRowKind::Root, SidebarRowKind::Child }) {
        state = base_state();
        state.shuffle = true;
        a = resolve_sidebar_action(make_row(kind), SidebarEvent::MenuPlay, state);
        CHECK_EQ(a.play, SidebarPlay::FolderRecursive);
        CHECK_EQ(a.open, SidebarOpen::None);
        CHECK_EQ(a.shuffle_random_start, true);
        a = resolve_sidebar_action(make_row(kind), SidebarEvent::MenuAddToQueue, state);
        CHECK_EQ(a.queue, SidebarQueue::Folder);
        state.folder_clicked_selected = true;
        state.folder_multi_count = 2;
        a = resolve_sidebar_action(make_row(kind), SidebarEvent::MenuPlay, state);
        CHECK_EQ(a.play, SidebarPlay::FolderMultiMenuStartZero);
        CHECK_EQ(a.open, SidebarOpen::None);
        CHECK_EQ(a.shuffle_random_start, false);
        CHECK_EQ(a.play_requires_ready, true);
        a = resolve_sidebar_action(make_row(kind), SidebarEvent::MenuAddToQueue, state);
        CHECK_EQ(a.queue, SidebarQueue::FolderMulti);
    }

    // Tree headers / other rows have no menu play/queue actions.
    for (SidebarRowKind kind :
         { SidebarRowKind::FoldersHeader, SidebarRowKind::CountriesHeader,
           SidebarRowKind::CategoriesHeader, SidebarRowKind::FavsHeader,
           SidebarRowKind::LibraryHeader, SidebarRowKind::PlaylistsHeader,
           SidebarRowKind::SmartList, SidebarRowKind::RadioGroupHeader,
           SidebarRowKind::LastSearchClear }) {
        state = base_state();
        a = resolve_sidebar_action(make_row(kind), SidebarEvent::MenuPlay, state);
        CHECK_EQ(a.play, SidebarPlay::None);
        CHECK_EQ(a.queue, SidebarQueue::None);
    }
}

void test_recent_states()
{
    const RecentSearchState states[] = {
        RecentSearchState::Unknown, RecentSearchState::Cached,
        RecentSearchState::Loading, RecentSearchState::Error,
        RecentSearchState::Empty
    };
    for (int source : { 0, 1, 2 }) {
        for (RecentSearchState recent : states) {
            SidebarActionState state = base_state();
            state.recent = recent;
            state.shuffle = true;
            const SidebarRow row = make_row(SidebarRowKind::LastSearch, source);
            const SidebarAction click =
                resolve_sidebar_action(row, SidebarEvent::Click, state);
            CHECK_EQ(click.kind, SidebarActionKind::ActivateRow);
            CHECK_EQ(click.open, SidebarOpen::LastSearchFocus);
            CHECK_EQ(click.focus_search, true);
            CHECK_EQ(click.cancel_pending, true);
            CHECK_EQ(click.play, SidebarPlay::None);
            const SidebarAction enter =
                resolve_sidebar_action(row, SidebarEvent::Enter, state);
            CHECK_EQ(enter.kind, SidebarActionKind::ActivateRow);
            CHECK_EQ(enter.open, SidebarOpen::LastSearchFocus);
            CHECK_EQ(enter.focus_search, true);
            CHECK_EQ(enter.play, SidebarPlay::None);

            const SidebarAction dbl =
                resolve_sidebar_action(row, SidebarEvent::DoubleClick, state);
            CHECK_EQ(dbl.kind, SidebarActionKind::ActivateRow);
            CHECK_EQ(dbl.open, SidebarOpen::LastSearchFocus);
            CHECK_EQ(dbl.focus_search, true);
            CHECK_EQ(dbl.cancel_pending, true);
            if (source == 1) {
                // YouTube playlist-search recent rows are content-only.
                CHECK_EQ(dbl.play, SidebarPlay::None);
                CHECK_EQ(dbl.defer_recent_play, false);
            } else if (recent == RecentSearchState::Error ||
                       recent == RecentSearchState::Empty) {
                CHECK_EQ(dbl.play, SidebarPlay::None);
                CHECK_EQ(dbl.defer_recent_play, false);
            } else {
                CHECK_EQ(dbl.play, SidebarPlay::RecentPlay);
                CHECK_EQ(dbl.defer_recent_play,
                         recent == RecentSearchState::Unknown ||
                             recent == RecentSearchState::Loading);
                CHECK_EQ(dbl.shuffle_random_start, true);
                CHECK_EQ(dbl.play_requires_ready, true);
            }

            const SidebarAction menu_play =
                resolve_sidebar_action(row, SidebarEvent::MenuPlay, state);
            CHECK_EQ(menu_play.open, SidebarOpen::None);
            CHECK_EQ(menu_play.focus_search, false);
            if (recent == RecentSearchState::Error ||
                recent == RecentSearchState::Empty) {
                CHECK_EQ(menu_play.play, SidebarPlay::None);
            } else {
                // Menu Play plays for every source, including YouTube
                // playlist-search recent rows.
                CHECK_EQ(menu_play.play, SidebarPlay::RecentPlay);
                CHECK_EQ(menu_play.defer_recent_play,
                         recent == RecentSearchState::Unknown ||
                             recent == RecentSearchState::Loading);
                CHECK_EQ(menu_play.shuffle_random_start, true);
            }
            const SidebarAction menu_queue =
                resolve_sidebar_action(row, SidebarEvent::MenuAddToQueue, state);
            if (source == 2) {
                CHECK_EQ(menu_queue.queue, SidebarQueue::None);
            } else {
                CHECK_EQ(menu_queue.queue, SidebarQueue::Recent);
            }
            const SidebarAction right =
                resolve_sidebar_action(row, SidebarEvent::RightClick, state);
            CHECK_EQ(right.menu, SidebarMenuKind::Recent);
            CHECK_EQ(right.right_clear_playlist_multi, true);
            CHECK_EQ(right.right_clear_folder_multi, true);
        }
    }
}

void test_play_ready_and_flags()
{
    const SidebarActionState base = base_state();
    SidebarActionState post;

    // None is never ready.
    SidebarAction none;
    post = base_state();
    CHECK_EQ(sidebar_play_ready(none, post), false);

    // Activation play actions derived from the resolver.
    const SidebarAction all_tracks = resolve_sidebar_action(
        make_row(SidebarRowKind::AllTracks), SidebarEvent::DoubleClick, base);
    CHECK_EQ(all_tracks.play, SidebarPlay::AllTracksStart);
    CHECK_EQ(all_tracks.play_requires_ready, true);
    post = base_state();
    post.empty = false;
    CHECK_EQ(sidebar_play_ready(all_tracks, post), true);
    post.empty = true;
    CHECK_EQ(sidebar_play_ready(all_tracks, post), false);
    post = base_state();
    post.loading = true;
    post.error = true;
    CHECK_EQ(sidebar_play_ready(all_tracks, post), true);

    const SidebarAction saved_playlist = resolve_sidebar_action(
        make_row(SidebarRowKind::Playlist), SidebarEvent::DoubleClick, base);
    CHECK_EQ(saved_playlist.play, SidebarPlay::SavedPlaylistStart);
    CHECK_EQ(saved_playlist.play_requires_ready, true);
    post = base_state();
    post.empty = false;
    CHECK_EQ(sidebar_play_ready(saved_playlist, post), true);
    post.empty = true;
    CHECK_EQ(sidebar_play_ready(saved_playlist, post), false);

    // YouTube playlist: resolver still emits the play intent in
    // empty/loading/error states; the post-open gate decides.
    for (int mask = 0; mask < 8; ++mask) {
        SidebarActionState pre = base_state();
        pre.empty = (mask & 1) != 0;
        pre.loading = (mask & 2) != 0;
        pre.error = (mask & 4) != 0;
        const SidebarAction yt = resolve_sidebar_action(
            make_row(SidebarRowKind::YouTubePlaylist), SidebarEvent::DoubleClick, pre);
        CHECK_EQ(yt.kind, SidebarActionKind::ActivateRow);
        CHECK_EQ(yt.open, SidebarOpen::YouTubePlaylist);
        CHECK_EQ(yt.play, SidebarPlay::YouTubePlaylistStart);
        CHECK_EQ(yt.play_requires_ready, true);
        post = base_state();
        post.empty = pre.empty;
        post.loading = pre.loading;
        post.error = pre.error;
        CHECK_EQ(sidebar_play_ready(yt, post), mask == 0);
    }

    const SidebarAction recent = resolve_sidebar_action(
        make_row(SidebarRowKind::LastSearch, 0), SidebarEvent::DoubleClick, base);
    CHECK_EQ(recent.play, SidebarPlay::RecentPlay);
    CHECK_EQ(recent.play_requires_ready, true);
    for (RecentSearchState st :
         { RecentSearchState::Unknown, RecentSearchState::Cached,
           RecentSearchState::Loading, RecentSearchState::Error,
           RecentSearchState::Empty }) {
        post = base_state();
        post.recent = st;
        CHECK_EQ(sidebar_play_ready(recent, post),
                 st != RecentSearchState::Error && st != RecentSearchState::Empty);
    }

    // App-handled plays are ready unconditionally.
    const SidebarAction folder = resolve_sidebar_action(
        make_row(SidebarRowKind::Root), SidebarEvent::DoubleClick, base);
    CHECK_EQ(folder.play, SidebarPlay::FolderRecursive);
    CHECK_EQ(folder.play_requires_ready, false);
    post = base_state();
    post.empty = true;
    post.loading = true;
    post.error = true;
    CHECK_EQ(sidebar_play_ready(folder, post), true);

    const SidebarAction liked = resolve_sidebar_action(
        make_row(SidebarRowKind::RadioUser), SidebarEvent::DoubleClick, base);
    CHECK_EQ(liked.play, SidebarPlay::LikedRadios);
    CHECK_EQ(liked.play_requires_ready, false);
    CHECK_EQ(sidebar_play_ready(liked, post), true);

    const SidebarAction station = resolve_sidebar_action(
        make_row(SidebarRowKind::RadioDefault), SidebarEvent::MenuPlay, base);
    CHECK_EQ(station.play, SidebarPlay::StationGroupCurrentClicked);
    CHECK_EQ(station.play_requires_ready, false);
    CHECK_EQ(sidebar_play_ready(station, post), true);

    // Menu start-zero plays only gate on emptiness; YouTube playlist menu
    // Play ignores loading/error (row count gate only).
    const SidebarAction menu_all = resolve_sidebar_action(
        make_row(SidebarRowKind::AllTracks), SidebarEvent::MenuPlay, base);
    CHECK_EQ(menu_all.play, SidebarPlay::AllTracksMenuStartZero);
    CHECK_EQ(menu_all.play_requires_ready, true);
    post = base_state();
    post.empty = false;
    CHECK_EQ(sidebar_play_ready(menu_all, post), true);
    post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_all, post), false);

    const SidebarAction menu_saved = resolve_sidebar_action(
        make_row(SidebarRowKind::Playlist), SidebarEvent::MenuPlay, base);
    CHECK_EQ(menu_saved.play, SidebarPlay::SavedPlaylistMenuStartZero);
    CHECK_EQ(menu_saved.play_requires_ready, true);
    post = base_state();
    post.empty = false;
    CHECK_EQ(sidebar_play_ready(menu_saved, post), true);
    post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_saved, post), false);

    const SidebarAction menu_yt = resolve_sidebar_action(
        make_row(SidebarRowKind::YouTubePlaylist), SidebarEvent::MenuPlay, base);
    CHECK_EQ(menu_yt.play, SidebarPlay::YouTubePlaylistMenuStartZero);
    CHECK_EQ(menu_yt.play_requires_ready, true);
    post = base_state();
    post.loading = true;
    post.error = true;
    CHECK_EQ(sidebar_play_ready(menu_yt, post), true);
    post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_yt, post), false);

    SidebarActionState multi = base_state();
    multi.folder_clicked_selected = true;
    multi.folder_multi_count = 2;
    const SidebarAction menu_multi = resolve_sidebar_action(
        make_row(SidebarRowKind::Root), SidebarEvent::MenuPlay, multi);
    CHECK_EQ(menu_multi.play, SidebarPlay::FolderMultiMenuStartZero);
    CHECK_EQ(menu_multi.play_requires_ready, true);
    post = base_state();
    post.empty = false;
    CHECK_EQ(sidebar_play_ready(menu_multi, post), true);
    post.empty = true;
    CHECK_EQ(sidebar_play_ready(menu_multi, post), false);
}

void test_shuffle_explorer_and_empty()
{
    // Shuffle on/off on activation plays.
    for (bool shuffle : { false, true }) {
        SidebarActionState state = base_state();
        state.shuffle = shuffle;
        struct DblPlay {
            SidebarRow row;
            SidebarPlay play;
        };
        const DblPlay plays[] = {
            { make_row(SidebarRowKind::AllTracks), SidebarPlay::AllTracksStart },
            { make_row(SidebarRowKind::Playlist), SidebarPlay::SavedPlaylistStart },
            { make_row(SidebarRowKind::Root), SidebarPlay::FolderRecursive },
            { make_row(SidebarRowKind::Child), SidebarPlay::FolderRecursive },
            { make_row(SidebarRowKind::RadioUser), SidebarPlay::LikedRadios },
            { make_row(SidebarRowKind::YouTubePlaylist), SidebarPlay::YouTubePlaylistStart },
            { make_row(SidebarRowKind::LastSearch, 0), SidebarPlay::RecentPlay }
        };
        for (const DblPlay& p : plays) {
            const SidebarAction a =
                resolve_sidebar_action(p.row, SidebarEvent::DoubleClick, state);
            CHECK_EQ(a.play, p.play);
            CHECK_EQ(a.shuffle_random_start, shuffle);
        }
        const SidebarAction station = resolve_sidebar_action(
            make_row(SidebarRowKind::RadioDefault), SidebarEvent::DoubleClick, state);
        CHECK_EQ(station.kind, SidebarActionKind::SelectAndPlayStation);
        CHECK_EQ(station.shuffle_random_start, false);
    }

    // Empty/loading/error handling.
    SidebarActionState state = base_state();
    state.empty = true;
    SidebarAction a = resolve_sidebar_action(
        make_row(SidebarRowKind::AllTracks), SidebarEvent::DoubleClick, state);
    CHECK_EQ(a.kind, SidebarActionKind::ActivateRow);
    CHECK_EQ(a.open, SidebarOpen::AllTracks);
    CHECK_EQ(a.play, SidebarPlay::None);
    a = resolve_sidebar_action(make_row(SidebarRowKind::Playlist),
                               SidebarEvent::DoubleClick, state);
    CHECK_EQ(a.open, SidebarOpen::SavedPlaylist);
    CHECK_EQ(a.play, SidebarPlay::None);
    a = resolve_sidebar_action(make_row(SidebarRowKind::YouTubePlaylist),
                               SidebarEvent::DoubleClick, state);
    CHECK_EQ(a.open, SidebarOpen::YouTubePlaylist);
    CHECK_EQ(a.play, SidebarPlay::YouTubePlaylistStart);
    a = resolve_sidebar_action(make_row(SidebarRowKind::RadioUser),
                               SidebarEvent::DoubleClick, state);
    CHECK_EQ(a.play, SidebarPlay::LikedRadios);
    a = resolve_sidebar_action(make_row(SidebarRowKind::Root),
                               SidebarEvent::DoubleClick, state);
    CHECK_EQ(a.play, SidebarPlay::FolderRecursive);

    // Explorer mode changes folder open variants only.
    state = base_state();
    state.explorer_mode = true;
    const SidebarRow root = make_row(SidebarRowKind::Root);
    const SidebarRow child = make_row(SidebarRowKind::Child);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::Click, state).open,
             SidebarOpen::ExplorerOpenRoot);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::DoubleClick, state).open,
             SidebarOpen::ExplorerOpenRoot);
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::DoubleClick, state).play,
             SidebarPlay::FolderRecursive);
    CHECK_EQ(resolve_sidebar_action(child, SidebarEvent::Click, state).open,
             SidebarOpen::ExplorerEnterChild);
    CHECK_EQ(resolve_sidebar_action(child, SidebarEvent::DoubleClick, state).open,
             SidebarOpen::ExplorerEnterChild);
    CHECK_EQ(resolve_sidebar_action(child, SidebarEvent::DoubleClick, state).play,
             SidebarPlay::FolderRecursive);
    // Root chevron stays a toggle even in explorer mode.
    const SidebarRow root_chevron = make_row(SidebarRowKind::Root, 0, 0, true);
    CHECK_EQ(resolve_sidebar_action(root_chevron, SidebarEvent::Click, state).kind,
             SidebarActionKind::ToggleFolder);
    state.explorer_mode = false;
    CHECK_EQ(resolve_sidebar_action(root, SidebarEvent::Click, state).open,
             SidebarOpen::FolderView);
    CHECK_EQ(resolve_sidebar_action(child, SidebarEvent::Click, state).open,
             SidebarOpen::FolderView);
}

} // namespace

void run_sidebar_actions_tests()
{
    check_row_event_invariants();
    test_row_table();
    test_tabs();
    test_chevrons();
    test_radio_group_and_station_dblclick();
    test_sections_and_headers();
    test_right_click_menus_and_flags();
    test_menu_actions();
    test_recent_states();
    test_play_ready_and_flags();
    test_shuffle_explorer_and_empty();
}
