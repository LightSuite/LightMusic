#pragma once

#include <cstdint>
#include <string>

#include "youtube.h"

// Remembered main-pane view for one source tab (Local/Radio/YouTube),
// so switching tabs restores content, breadcrumb target and selection
// context instead of dropping to a blank/default view. Pure data +
// the restore decision; App captures/restores the concrete views.
enum class TabViewKind {
    None,
    AllTracks,
    Folder,
    SavedPlaylist,
    SmartGroup,
    SmartList,
    RadioCatalog,
    RadioUser,
    RadioGroup,
    RadioSearch,
    YTPlaylist,
    YTPreview,
    YTSongsSearch,
    YTPlaylistsSearch,
    CollectionList,
    Recommended,
};

struct TabViewMemory {
    TabViewKind kind = TabViewKind::None;
    int64_t root_id = -1;
    std::wstring folder_prefix;
    int playlist_index = -1; // SavedPlaylist / YouTubePlaylist index
    std::wstring playlist_key; // stable identity: saved name / YouTube playlist id
    int smart_kind = 0; // 0 Artist, 1 Album, 2 Genre
    std::wstring smart_name;
    std::wstring smart_artist;
    std::wstring radio_group_id;
    std::wstring query; // search kinds: the search text
    int search_kind = 0; // YouTube: 0 songs, 1 playlists
    YouTubePlaylist preview_playlist; // YTPreview only
    std::wstring explorer_root;
    std::wstring explorer_folder;
    std::wstring title; // display name of the collection (queue header)
    int collection_kind = 0; // CollectionList only (see below)
    int collection_param = -1; // CollectionList only (e.g. FAVS group id)
};

// Main-pane collection lists (breadcrumb section children).
enum class CollectionKind {
    FavGroups = 0,
    FavGroupPlaylists = 1,
    YTSavedPlaylists = 2,
    LocalSavedPlaylists = 3,
    RadioCountries = 4,
    RadioCategories = 5,
    RecentYT = 6,
    RecentRadio = 7,
};

// Tab index (0 Local, 1 Radio, 2 YouTube) a view kind belongs to.
inline int tab_index_for_kind(TabViewKind kind, int collection_kind = 0)
{
    if (kind == TabViewKind::CollectionList) {
        switch (static_cast<CollectionKind>(collection_kind)) {
        case CollectionKind::LocalSavedPlaylists:
            return 0;
        case CollectionKind::RadioCountries:
        case CollectionKind::RadioCategories:
        case CollectionKind::RecentRadio:
            return 1;
        default:
            return 2;
        }
    }
    switch (kind) {
    case TabViewKind::RadioCatalog:
    case TabViewKind::RadioUser:
    case TabViewKind::RadioGroup:
    case TabViewKind::RadioSearch:
        return 1;
    case TabViewKind::YTPlaylist:
    case TabViewKind::YTPreview:
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
    case TabViewKind::Recommended:
        return 2;
    default:
        return 0;
    }
}

enum class TabRestoreAction { RestoreMemory, OpenQueueOrigin, DefaultView };

// What a tab switch should show: the remembered view for that tab
// when there is one; else the queue's origin collection when the
// loaded queue came from the target tab; else the tab's default view.
inline TabRestoreAction decide_tab_restore(bool has_memory, bool has_origin,
                                           int origin_tab, int target_tab)
{
    if (has_memory)
        return TabRestoreAction::RestoreMemory;
    if (has_origin && origin_tab == target_tab)
        return TabRestoreAction::OpenQueueOrigin;
    return TabRestoreAction::DefaultView;
}

// Identity comparison for history dedupe: same kind and key fields
// (explorer location included; preview identity by title + entries).
inline bool tab_view_equal(const TabViewMemory& a, const TabViewMemory& b)
{
    if (a.kind != b.kind)
        return false;
    if (a.explorer_root != b.explorer_root || a.explorer_folder != b.explorer_folder)
        return false;
    switch (a.kind) {
    case TabViewKind::None:
        return true;
    case TabViewKind::AllTracks:
        return true;
    case TabViewKind::Folder:
        return a.root_id == b.root_id && a.folder_prefix == b.folder_prefix;
    case TabViewKind::SavedPlaylist:
    case TabViewKind::YTPlaylist:
        if (!a.playlist_key.empty() || !b.playlist_key.empty())
            return a.playlist_key == b.playlist_key;
        return a.playlist_index == b.playlist_index;
    case TabViewKind::SmartGroup:
        return a.smart_kind == b.smart_kind && a.smart_name == b.smart_name &&
               a.smart_artist == b.smart_artist;
    case TabViewKind::SmartList:
        return a.smart_kind == b.smart_kind;
    case TabViewKind::RadioCatalog:
    case TabViewKind::RadioUser:
        return true;
    case TabViewKind::RadioGroup:
        return a.radio_group_id == b.radio_group_id;
    case TabViewKind::RadioSearch:
        return a.query == b.query;
    case TabViewKind::YTPreview:
        return a.preview_playlist.title == b.preview_playlist.title &&
               a.preview_playlist.entries.size() == b.preview_playlist.entries.size() &&
               (a.preview_playlist.entries.empty() ||
                a.preview_playlist.entries.front().id ==
                    b.preview_playlist.entries.front().id);
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        return a.query == b.query && a.search_kind == b.search_kind;
    case TabViewKind::CollectionList:
        return a.collection_kind == b.collection_kind &&
               a.collection_param == b.collection_param;
    case TabViewKind::Recommended:
        return true;
    }
    return false;
}
