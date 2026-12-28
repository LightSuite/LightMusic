#pragma once

// Pure sidebar row x event action resolver. No Win32/UI includes and no
// global state: MainWindow copies row identity from SidebarHit and calls this
// instead of duplicating per-tab conditions in its input handlers.

enum class SidebarSection { Library, Playlists, Folders, MyYouTube, MyRadios, RecentRadio, RecentYouTube, Countries, Categories, Favs, FavsMtv, FavsTatw, FavsNumetal, FavsPop, FavsDnb, FavsLiquid };
// Section subtrees with a right-click Expand/Collapse All menu.
enum class SidebarTree { Folders, Countries, Categories, Favs };
enum class SidebarTab { Local, Radio, YouTube };

enum class SidebarRowKind {
    None, TabLocal, TabRadio, TabYouTube, AllTracks, AddFolder,
    LibraryHeader, PlaylistsHeader, FoldersHeader, MyRadiosHeader, RecentHeader,
    CountriesHeader, CategoriesHeader, FavsHeader, FavsGroupHeader, YouTubeHeader,
    PlaylistsAdd, RadioAdd, YouTubeAdd, LastSearchClear, Root, Child, Playlist,
    SmartList, RadioDefault, RadioUser, RadioGroupHeader, LastSearch, YouTubePlaylist
};

struct SidebarRow {
    SidebarRowKind kind = SidebarRowKind::None;
    // LastSearch/LastSearchClear/RecentHeader: 0 = YouTube songs, 1 = YouTube
    // playlists, 2 = radio, 3 = merged YouTube header/clear.
    int last_source = 0;
    // RadioGroupHeader: catalog group index; FavsGroupHeader: 0..5.
    int fav_group = 0;
    bool chevron = false;
};

enum class SidebarEvent { Click, DoubleClick, Enter, RightClick, KeyLeft, KeyRight, MenuPlay, MenuAddToQueue };

enum class RecentSearchState { Unknown, Cached, Loading, Error, Empty };

struct SidebarActionState {
    SidebarTab tab = SidebarTab::Local;
    bool expanded = false;
    bool loading = false;
    bool error = false;
    bool empty = false;
    bool shuffle = false;
    bool explorer_mode = false;
    bool protected_row = false;
    bool is_liked = false;
    bool local_youtube = false;
    bool playlist_clicked_selected = false;
    int playlist_multi_count = 0;
    bool folder_clicked_selected = false;
    int folder_multi_count = 0;
    RecentSearchState recent = RecentSearchState::Unknown;
};

enum class SidebarActionKind {
    None, Consume, ToggleSection, ExpandSection, CollapseSection,
    ToggleRadioGroup, ExpandRadioGroup, CollapseRadioGroup,
    ToggleFolder, ExpandFolder, CollapseFolder, CollapseParentFolder,
    ActivateRow, SelectStation, SelectAndPlayStation, SwitchTab, AddFolderDialog,
    AddRadioDialog, PlaylistsAddMenu, YouTubeAddMenu, ClearRecentSearches, ShowContextMenu
};

enum class SidebarOpen {
    None, AllTracks, SavedPlaylist, FolderView, ExplorerOpenRoot, ExplorerEnterChild,
    RadioUser, YouTubePlaylist, SmartList, RadioGroup, LastSearchFocus
};

enum class SidebarPlay {
    None, AllTracksStart, SavedPlaylistStart, FolderRecursive, LikedRadios,
    YouTubePlaylistStart, RecentPlay, StationGroupCurrentClicked,
    AllTracksMenuStartZero, SavedPlaylistMenuStartZero, YouTubePlaylistMenuStartZero,
    FolderMultiMenuStartZero
};

enum class SidebarQueue {
    None, AllTracks, SavedPlaylist, YouTubePlaylist, Folder, FolderMulti, Recent
};

enum class SidebarMenuKind {
    None, PlaylistsAdd, YouTubeAdd, SavedPlaylist, SavedPlaylistMulti,
    YouTubePlaylist, YouTubePlaylistMulti, AllTracks, RadioUser, RadioStation, Recent,
    Folder, FolderMulti, TreeFolders, TreeCountries, TreeCategories, TreeFavs
};

struct SidebarAction {
    SidebarActionKind kind = SidebarActionKind::None;
    SidebarSection section = SidebarSection::Library;
    SidebarTree tree = SidebarTree::Folders;
    SidebarTab tab = SidebarTab::Local;
    SidebarOpen open = SidebarOpen::None;
    SidebarPlay play = SidebarPlay::None;
    SidebarQueue queue = SidebarQueue::None;
    SidebarMenuKind menu = SidebarMenuKind::None;
    bool menu_liked = false;
    bool menu_local_youtube = false;
    bool shuffle_random_start = false;
    bool play_requires_ready = false;
    bool defer_recent_play = false;
    bool focus_search = false;
    bool cancel_pending = false;
    bool right_clear_playlist_multi = false;
    bool right_clear_folder_multi = false;
    bool right_set_folder_single = false;
    bool right_set_playlist_anchor = false;
    bool right_set_active_station = false;
};

SidebarAction resolve_sidebar_action(const SidebarRow& row, SidebarEvent event,
                                     const SidebarActionState& state);
// Gate for play actions using state sampled after the open step (loading,
// error, empty/row_count, recent search state).
bool sidebar_play_ready(const SidebarAction& action, const SidebarActionState& post_open_state);
// Section targeted by a header/group row (Library for non-section rows).
SidebarSection sidebar_section_for_row(const SidebarRow& row);
