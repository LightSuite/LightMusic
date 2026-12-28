#include "sidebar_actions.h"

namespace {

bool is_tab(SidebarRowKind kind)
{
    return kind == SidebarRowKind::TabLocal || kind == SidebarRowKind::TabRadio ||
           kind == SidebarRowKind::TabYouTube;
}

bool is_header(SidebarRowKind kind)
{
    switch (kind) {
    case SidebarRowKind::LibraryHeader:
    case SidebarRowKind::PlaylistsHeader:
    case SidebarRowKind::FoldersHeader:
    case SidebarRowKind::MyRadiosHeader:
    case SidebarRowKind::RecentHeader:
    case SidebarRowKind::CountriesHeader:
    case SidebarRowKind::CategoriesHeader:
    case SidebarRowKind::FavsHeader:
    case SidebarRowKind::FavsGroupHeader:
    case SidebarRowKind::YouTubeHeader:
        return true;
    default:
        return false;
    }
}

SidebarMenuKind tree_menu_for_kind(SidebarRowKind kind)
{
    switch (kind) {
    case SidebarRowKind::FoldersHeader: return SidebarMenuKind::TreeFolders;
    case SidebarRowKind::CountriesHeader: return SidebarMenuKind::TreeCountries;
    case SidebarRowKind::CategoriesHeader: return SidebarMenuKind::TreeCategories;
    case SidebarRowKind::FavsHeader: return SidebarMenuKind::TreeFavs;
    default: return SidebarMenuKind::None;
    }
}

bool playlist_multi_menu(const SidebarActionState& state)
{
    return !state.protected_row && state.playlist_multi_count > 1 &&
           state.playlist_clicked_selected;
}

bool folder_multi_menu(const SidebarActionState& state)
{
    return state.folder_multi_count > 1 && state.folder_clicked_selected;
}

SidebarAction resolve_right_click(const SidebarRow& row, const SidebarActionState& state)
{
    SidebarAction act;
    if (row.kind == SidebarRowKind::Playlist ||
        row.kind == SidebarRowKind::YouTubePlaylist) {
        const bool multi = playlist_multi_menu(state);
        // Current on_rbutton_up: playlist rows never touch the folder batch;
        // the playlist batch is cleared only when the clicked row is not an
        // unprotected member of it; the anchor follows the clicked row.
        act.right_clear_playlist_multi =
            state.protected_row || !state.playlist_clicked_selected;
        act.right_clear_folder_multi = false;
        act.right_set_playlist_anchor = !state.protected_row;
        if (row.kind == SidebarRowKind::Playlist) {
            act.menu = multi ? SidebarMenuKind::SavedPlaylistMulti
                             : SidebarMenuKind::SavedPlaylist;
            act.menu_liked = state.is_liked;
            act.menu_local_youtube = false;
        } else {
            act.menu = multi ? SidebarMenuKind::YouTubePlaylistMulti
                             : SidebarMenuKind::YouTubePlaylist;
            act.menu_liked = state.is_liked;
            act.menu_local_youtube = state.local_youtube;
        }
        act.kind = SidebarActionKind::ShowContextMenu;
        return act;
    }
    if (row.kind == SidebarRowKind::Root || row.kind == SidebarRowKind::Child) {
        // Keep an existing multi-selection when the clicked folder belongs to
        // it; otherwise right-click selects the clicked folder alone.
        act.right_clear_playlist_multi = true;
        act.right_clear_folder_multi = false;
        act.right_set_folder_single = !state.folder_clicked_selected;
        act.menu = folder_multi_menu(state) ? SidebarMenuKind::FolderMulti
                                            : SidebarMenuKind::Folder;
        act.kind = SidebarActionKind::ShowContextMenu;
        return act;
    }
    // Every other row clears both batch selections.
    act.right_clear_playlist_multi = true;
    act.right_clear_folder_multi = true;
    switch (row.kind) {
    case SidebarRowKind::FoldersHeader:
    case SidebarRowKind::CountriesHeader:
    case SidebarRowKind::CategoriesHeader:
    case SidebarRowKind::FavsHeader:
        act.menu = tree_menu_for_kind(row.kind);
        break;
    case SidebarRowKind::PlaylistsAdd:
        act.menu = SidebarMenuKind::PlaylistsAdd;
        break;
    case SidebarRowKind::YouTubeAdd:
        act.menu = SidebarMenuKind::YouTubeAdd;
        break;
    case SidebarRowKind::AllTracks:
        if (!state.empty)
            act.menu = SidebarMenuKind::AllTracks;
        break;
    case SidebarRowKind::RadioUser:
        act.menu = SidebarMenuKind::RadioUser;
        break;
    case SidebarRowKind::RadioDefault:
        act.menu = SidebarMenuKind::RadioStation;
        act.right_set_active_station = true;
        break;
    case SidebarRowKind::LastSearch:
        act.menu = SidebarMenuKind::Recent;
        break;
    default:
        break;
    }
    if (act.menu != SidebarMenuKind::None)
        act.kind = SidebarActionKind::ShowContextMenu;
    return act;
}

SidebarAction resolve_menu_play(const SidebarRow& row, const SidebarActionState& state)
{
    SidebarAction act;
    switch (row.kind) {
    case SidebarRowKind::AllTracks:
        if (!state.empty) {
            act.play = SidebarPlay::AllTracksMenuStartZero;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::Playlist:
        if (!playlist_multi_menu(state)) {
            act.play = SidebarPlay::SavedPlaylistMenuStartZero;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::YouTubePlaylist:
        if (!playlist_multi_menu(state)) {
            // Menu Play opens the playlist view before playing row 0.
            act.open = SidebarOpen::YouTubePlaylist;
            act.play = SidebarPlay::YouTubePlaylistMenuStartZero;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::RadioUser:
        act.open = SidebarOpen::RadioUser;
        act.play = SidebarPlay::LikedRadios;
        act.shuffle_random_start = state.shuffle;
        break;
    case SidebarRowKind::RadioDefault:
        // Menu Play calls play_radio_station_group (opens group view and
        // plays current = clicked); double-click uses the from-sidebar call.
        act.play = SidebarPlay::StationGroupCurrentClicked;
        break;
    case SidebarRowKind::LastSearch:
        if (state.recent != RecentSearchState::Error &&
            state.recent != RecentSearchState::Empty) {
            act.play = SidebarPlay::RecentPlay;
            act.defer_recent_play = state.recent == RecentSearchState::Loading ||
                                    state.recent == RecentSearchState::Unknown;
            act.shuffle_random_start = state.shuffle;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::Root:
    case SidebarRowKind::Child:
        if (folder_multi_menu(state)) {
            act.play = SidebarPlay::FolderMultiMenuStartZero;
            act.play_requires_ready = true;
        } else {
            act.play = SidebarPlay::FolderRecursive;
            act.shuffle_random_start = state.shuffle;
        }
        break;
    default:
        break;
    }
    return act;
}

SidebarAction resolve_menu_queue(const SidebarRow& row, const SidebarActionState& state)
{
    SidebarAction act;
    switch (row.kind) {
    case SidebarRowKind::AllTracks:
        if (!state.empty)
            act.queue = SidebarQueue::AllTracks;
        break;
    case SidebarRowKind::Playlist:
        if (!playlist_multi_menu(state))
            act.queue = SidebarQueue::SavedPlaylist;
        break;
    case SidebarRowKind::YouTubePlaylist:
        if (!playlist_multi_menu(state))
            act.queue = SidebarQueue::YouTubePlaylist;
        break;
    case SidebarRowKind::Root:
    case SidebarRowKind::Child:
        act.queue = folder_multi_menu(state) ? SidebarQueue::FolderMulti
                                             : SidebarQueue::Folder;
        break;
    case SidebarRowKind::LastSearch:
        // Radio stations never enter a theme queue.
        if (row.last_source != 2)
            act.queue = SidebarQueue::Recent;
        break;
    default:
        break;
    }
    return act;
}

} // namespace

SidebarSection sidebar_section_for_row(const SidebarRow& row)
{
    switch (row.kind) {
    case SidebarRowKind::LibraryHeader:
        return SidebarSection::Library;
    case SidebarRowKind::PlaylistsHeader:
        return SidebarSection::Playlists;
    case SidebarRowKind::FoldersHeader:
        return SidebarSection::Folders;
    case SidebarRowKind::MyRadiosHeader:
        return SidebarSection::MyRadios;
    case SidebarRowKind::RecentHeader:
        return row.last_source == 2 ? SidebarSection::RecentRadio
                                    : SidebarSection::RecentYouTube;
    case SidebarRowKind::CountriesHeader:
        return SidebarSection::Countries;
    case SidebarRowKind::CategoriesHeader:
        return SidebarSection::Categories;
    case SidebarRowKind::FavsHeader:
        return SidebarSection::Favs;
    case SidebarRowKind::FavsGroupHeader:
        switch (row.fav_group) {
        case 0: return SidebarSection::FavsMtv;
        case 1: return SidebarSection::FavsTatw;
        case 2: return SidebarSection::FavsNumetal;
        case 3: return SidebarSection::FavsPop;
        case 4: return SidebarSection::FavsDnb;
        default: return SidebarSection::FavsLiquid;
        }
    case SidebarRowKind::YouTubeHeader:
        return SidebarSection::MyYouTube;
    default:
        return SidebarSection::Library;
    }
}

SidebarAction resolve_sidebar_action(const SidebarRow& row, SidebarEvent event,
                                     const SidebarActionState& state)
{
    SidebarAction act;
    act.tab = state.tab;
    if (event == SidebarEvent::RightClick)
        return resolve_right_click(row, state);
    if (event == SidebarEvent::MenuPlay)
        return resolve_menu_play(row, state);
    if (event == SidebarEvent::MenuAddToQueue)
        return resolve_menu_queue(row, state);
    if (event == SidebarEvent::KeyLeft || event == SidebarEvent::KeyRight) {
        const bool expand = event == SidebarEvent::KeyRight;
        switch (row.kind) {
        case SidebarRowKind::LibraryHeader:
        case SidebarRowKind::PlaylistsHeader:
        case SidebarRowKind::FoldersHeader:
        case SidebarRowKind::MyRadiosHeader:
        case SidebarRowKind::RecentHeader:
        case SidebarRowKind::CountriesHeader:
        case SidebarRowKind::CategoriesHeader:
        case SidebarRowKind::FavsHeader:
        case SidebarRowKind::FavsGroupHeader:
        case SidebarRowKind::YouTubeHeader:
            act.section = sidebar_section_for_row(row);
            act.kind = expand ? SidebarActionKind::ExpandSection
                              : SidebarActionKind::CollapseSection;
            break;
        case SidebarRowKind::RadioGroupHeader:
            act.kind = expand ? SidebarActionKind::ExpandRadioGroup
                              : SidebarActionKind::CollapseRadioGroup;
            break;
        case SidebarRowKind::Root:
            act.kind = expand ? SidebarActionKind::ExpandFolder
                              : SidebarActionKind::CollapseFolder;
            break;
        case SidebarRowKind::Child:
            // Left collapses the parent root; Right is a no-op.
            act.kind = expand ? SidebarActionKind::None
                              : SidebarActionKind::CollapseParentFolder;
            break;
        default:
            break;
        }
        return act;
    }

    const bool click = event == SidebarEvent::Click;
    const bool enter = event == SidebarEvent::Enter;
    const bool dbl = event == SidebarEvent::DoubleClick;
    if (!click && !enter && !dbl)
        return act;

    if (is_tab(row.kind)) {
        if (click) {
            act.kind = SidebarActionKind::SwitchTab;
            act.tab = row.kind == SidebarRowKind::TabRadio
                          ? SidebarTab::Radio
                          : (row.kind == SidebarRowKind::TabYouTube ? SidebarTab::YouTube
                                                                    : SidebarTab::Local);
            act.cancel_pending = true;
            act.focus_search = act.tab != SidebarTab::Local;
        }
        return act;
    }
    if (is_header(row.kind)) {
        act.section = sidebar_section_for_row(row);
        act.cancel_pending = true;
        if (dbl)
            act.kind = SidebarActionKind::Consume;
        else
            act.kind = SidebarActionKind::ToggleSection;
        return act;
    }

    switch (row.kind) {
    case SidebarRowKind::AddFolder:
        if (click)
            act.kind = SidebarActionKind::AddFolderDialog;
        break;
    case SidebarRowKind::RadioAdd:
        if (click)
            act.kind = SidebarActionKind::AddRadioDialog;
        break;
    case SidebarRowKind::PlaylistsAdd:
        if (click)
            act.kind = SidebarActionKind::PlaylistsAddMenu;
        break;
    case SidebarRowKind::YouTubeAdd:
        if (click)
            act.kind = SidebarActionKind::YouTubeAddMenu;
        break;
    case SidebarRowKind::LastSearchClear:
        if (click)
            act.kind = SidebarActionKind::ClearRecentSearches;
        break;
    case SidebarRowKind::Root:
    case SidebarRowKind::Child:
        if (row.kind == SidebarRowKind::Root && row.chevron) {
            act.cancel_pending = true;
            act.kind = dbl ? SidebarActionKind::Consume : SidebarActionKind::ToggleFolder;
            break;
        }
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = state.explorer_mode
                       ? (row.kind == SidebarRowKind::Root
                              ? SidebarOpen::ExplorerOpenRoot
                              : SidebarOpen::ExplorerEnterChild)
                       : SidebarOpen::FolderView;
        if (dbl) {
            act.play = SidebarPlay::FolderRecursive;
            act.shuffle_random_start = state.shuffle;
        }
        break;
    case SidebarRowKind::AllTracks:
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = SidebarOpen::AllTracks;
        if (dbl && !state.empty) {
            act.play = SidebarPlay::AllTracksStart;
            act.shuffle_random_start = state.shuffle;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::Playlist:
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = SidebarOpen::SavedPlaylist;
        if (dbl && !state.empty) {
            act.play = SidebarPlay::SavedPlaylistStart;
            act.shuffle_random_start = state.shuffle;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::SmartList:
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = SidebarOpen::SmartList;
        break;
    case SidebarRowKind::RadioDefault:
        act.cancel_pending = true;
        act.kind = dbl ? SidebarActionKind::SelectAndPlayStation
                       : SidebarActionKind::SelectStation;
        break;
    case SidebarRowKind::RadioUser:
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = SidebarOpen::RadioUser;
        if (dbl) {
            act.play = SidebarPlay::LikedRadios;
            act.shuffle_random_start = state.shuffle;
        }
        break;
    case SidebarRowKind::RadioGroupHeader:
        act.cancel_pending = true;
        if (row.chevron) {
            act.kind = dbl ? SidebarActionKind::Consume
                           : SidebarActionKind::ToggleRadioGroup;
        } else {
            // Double-click opens the group view only (current behavior; the
            // RESTORE play-all double-click rule is not implemented).
            act.kind = SidebarActionKind::ActivateRow;
            act.open = SidebarOpen::RadioGroup;
        }
        break;
    case SidebarRowKind::LastSearch:
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = SidebarOpen::LastSearchFocus;
        act.focus_search = true;
        // YouTube playlist-search recent rows are content-only (no play on
        // double-click); song/radio recent rows play cached results or defer
        // while loading, and never touch the queue when failed/empty.
        if (dbl && row.last_source != 1 &&
            state.recent != RecentSearchState::Error &&
            state.recent != RecentSearchState::Empty) {
            act.play = SidebarPlay::RecentPlay;
            act.defer_recent_play = state.recent == RecentSearchState::Loading ||
                                    state.recent == RecentSearchState::Unknown;
            act.shuffle_random_start = state.shuffle;
            act.play_requires_ready = true;
        }
        break;
    case SidebarRowKind::YouTubePlaylist:
        act.kind = SidebarActionKind::ActivateRow;
        act.cancel_pending = true;
        act.open = SidebarOpen::YouTubePlaylist;
        if (dbl) {
            act.play = SidebarPlay::YouTubePlaylistStart;
            act.shuffle_random_start = state.shuffle;
            act.play_requires_ready = true;
        }
        break;
    default:
        break;
    }
    return act;
}

bool sidebar_play_ready(const SidebarAction& action, const SidebarActionState& post)
{
    switch (action.play) {
    case SidebarPlay::None:
        return false;
    case SidebarPlay::AllTracksStart:
    case SidebarPlay::AllTracksMenuStartZero:
        return !post.empty;
    case SidebarPlay::SavedPlaylistStart:
    case SidebarPlay::SavedPlaylistMenuStartZero:
        return !post.empty;
    case SidebarPlay::YouTubePlaylistStart:
        return !post.empty && !post.loading && !post.error;
    case SidebarPlay::YouTubePlaylistMenuStartZero:
        return !post.empty;
    case SidebarPlay::RecentPlay:
        return post.recent != RecentSearchState::Error &&
               post.recent != RecentSearchState::Empty;
    case SidebarPlay::FolderMultiMenuStartZero:
        return !post.empty;
    case SidebarPlay::FolderRecursive:
    case SidebarPlay::LikedRadios:
    case SidebarPlay::StationGroupCurrentClicked:
        return true;
    }
    return false;
}
