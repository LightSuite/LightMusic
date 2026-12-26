#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "gfx.h"
#include "row_artwork.h"
#include "scrollbar.h"
#include "smart_views.h"
#include "theme.h"
#include "ui_style.h"

struct SidebarSelection {
    enum Kind { None, AllTracks, Root, Child, Playlist, SmartGroup, RadioDefault, RadioUser, RadioSearch, YouTubePlaylist, YouTubeSearch, LastSearch };
    Kind kind = AllTracks;
    size_t root = 0;
    size_t child = 0;
    size_t playlist = 0;
    size_t youtube = 0;
    SmartGroupKind smart_kind = SmartGroupKind::Artist;
    std::wstring smart_name;
    std::wstring smart_artist;
    // LastSearch only: 0 = YouTube songs, 1 = YouTube playlists, 2 = radio.
    int last_source = 0;
    size_t last_index = 0;
};

enum class SidebarSection { Library, Radio, YouTube, Artists, Albums, Genres, Playlists, Folders, SmartViews };
enum class SidebarTab { Local, Radio, YouTube };

struct SidebarHit {
    enum Kind {
        None,
        AllTracks,
        AddFolder,
        Root,
        Child,
        LibraryHeader,
        RadioHeader,
        PlaylistsAdd,
        PlaylistsHeader,
        FoldersHeader,
        Playlist,
        SmartHeader,
        SmartViewsHeader,
        SmartGroup,
        RadioDefault,
        RadioUser,
        RadioAdd,
        LastSearch,
        YouTubeHeader,
        YouTubeAdd,
        YouTubePlaylist,
        TabLocal,
        TabRadio,
        TabYouTube
    };
    Kind kind = None;
    size_t root = 0;
    size_t child = 0;
    size_t playlist = 0;
    size_t youtube = 0;
    SmartGroupKind smart_kind = SmartGroupKind::Artist;
    size_t smart_index = 0;
    bool chevron = false;
    RECT rect{};
    // LastSearch only: 0 = YouTube songs, 1 = YouTube playlists, 2 = radio.
    int last_source = 0;
    size_t last_index = 0;
};

// Left source list: LIBRARY section (All Tracks with count), RADIO section
// (LightMusic Radios defaults and My Radios custom stations, with a + action
// to add a station), collapsible ARTISTS / ALBUMS / GENRES smart view sections,
// PLAYLISTS section (saved playlists with track counts and a + action), and
// MUSIC FOLDERS section with lazily expanded immediate subfolders. The play
// queue lives in the right playlist sidebar, not here.
class SourceSidebar {
public:
    void set_dpi(int dpi);
    void set_font_scale(double scale); // scales row heights with the chosen font size
    void set_bounds(const RECT& bounds);
    void set_roots(const std::vector<std::wstring>& roots);
    void set_playlists(const std::vector<std::wstring>& names,
                       const std::vector<size_t>& counts,
                       const std::vector<std::wstring>& art_paths = {},
                       int liked_index = -1);
    void set_smart_groups(const std::vector<SmartGroup>& artists,
                          const std::vector<SmartGroup>& albums,
                          const std::vector<SmartGroup>& genres);
    void set_radio_counts(size_t default_count, size_t user_count);
    void set_youtube_playlists(const std::vector<std::wstring>& names,
                               const std::vector<size_t>& counts,
                               const std::vector<std::wstring>& art_paths = {},
                               int liked_index = -1);
    // Search history shown as LAST SEARCHES in the Radio/YouTube tabs
    // (most recent first; YouTube songs and playlists are separate lists).
    void set_last_searches(const std::vector<std::wstring>& youtube_songs,
                           const std::vector<std::wstring>& youtube_playlists,
                           const std::vector<std::wstring>& radio);
    // Row-artwork ready callback (thumbnail decoded in background).
    void set_artwork_ready_callback(std::function<void()> callback);
    void set_counts(size_t all_tracks);
    void set_selection(const SidebarSelection& selection);
    // Multi-selection of MUSIC FOLDERS rows (Root/Child paths; hold-drag,
    // Ctrl+click toggle, Shift+click range). Keyed by path so it survives
    // child re-sorts; overlapping root+child selections are de-duplicated
    // by the caller when collecting tracks.
    void set_folder_multi_selection(const std::vector<std::wstring>& paths);
    const std::vector<std::wstring>& folder_multi_selection() const;
    bool is_folder_multi_selected(const std::wstring& path) const;
    // Every Root/Child folder path in tree order (expanded rows only),
    // used to turn anchor/target hits into a contiguous range.
    std::vector<std::wstring> folder_paths_in_order() const;
    // Multi-selection of local/YouTube playlist rows (Ctrl/Shift click).
    void set_playlist_multi_selection(bool youtube, const std::vector<size_t>& indices);
    const std::vector<size_t>& playlist_multi_selection(bool youtube) const;
    bool is_playlist_multi_selected(bool youtube, size_t index) const;
    // Bitmask (1=local, 2=YouTube) of playlist lists replaced since the
    // last call; the owner invalidates index-based anchors on change.
    int consume_playlist_lists_changed();
    // Top Local | Radio | YouTube switch; only the active source's sections
    // are shown below it.
    void set_tab(SidebarTab tab);
    SidebarTab tab() const { return tab_; }
    // Marks the sidebar row that owns the current playback source; returns
    // true when the marker changed (caller repaints the sidebar).
    bool set_playing_source(const SidebarSelection& playing);

    size_t root_count() const { return roots_.size(); }
    const std::wstring& root_path(size_t root) const { return roots_[root].path; }
    const std::wstring& root_name(size_t root) const { return roots_[root].name; }
    size_t child_count(size_t root) const { return roots_[root].children.size(); }
    const std::wstring& child_path(size_t root, size_t child) const
    {
        return roots_[root].children[child].path;
    }
    const std::wstring& child_name(size_t root, size_t child) const
    {
        return roots_[root].children[child].name;
    }
    size_t playlist_count() const { return playlists_.size(); }
    size_t radio_default_count() const { return radio_default_count_; }
    size_t radio_user_count() const { return radio_user_count_; }
    size_t youtube_count() const { return youtube_playlists_.size(); }
    const std::wstring& youtube_name(size_t index) const
    {
        return youtube_playlists_[index].name;
    }

    bool is_section_expanded(SidebarSection section) const;
    void toggle_section(SidebarSection section);
    bool is_smart_expanded(SmartGroupKind kind) const;
    void toggle_smart_expanded(SmartGroupKind kind);
    void set_smart_expanded(SmartGroupKind kind, bool expanded);
    size_t smart_group_count(SmartGroupKind kind) const;
    const std::wstring& smart_group_name(SmartGroupKind kind, size_t index) const;
    const std::wstring& smart_group_artist(SmartGroupKind kind, size_t index) const;
    size_t smart_group_track_count(SmartGroupKind kind, size_t index) const;

    bool is_expanded(size_t root) const;
    void toggle_expanded(size_t root);
    void set_expanded(size_t root, bool expanded);
    void resort_children();

    SidebarHit hit_test(POINT pt) const;
    int playlist_drop_index(int y, bool youtube) const;
    void set_playlist_drag(bool active, bool youtube, int from_index, int drop_index);
    void scroll_rows(int delta);
    void ensure_visible();

    // Scrollbar thumb interaction (hold-drag), mirroring track list behaviour.
    bool thumb_hit(POINT pt) const;
    bool scrollbar_track_hit(POINT pt) const;
    RECT thumb_rect() const { return rc_thumb_; }
    void scroll_from_thumb_top(int thumb_top);
    void set_scrollbar_active(bool hot, bool dragging);

    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
               const SidebarHit& hover) const;

private:
    struct Child {
        std::wstring path;
        std::wstring name;
    };

    struct Root {
        std::wstring path;
        std::wstring name;
        bool expanded = false;
        bool loaded = false;
        std::vector<Child> children;
    };

    struct PlaylistItem {
        std::wstring name;
        size_t count = 0;
        std::wstring art_path; // first-track/album artwork key, empty = glyph
    };

    struct SmartItem {
        std::wstring name;
        std::wstring artist;
        size_t count = 0;
    };

    struct Row {
        enum Type {
            SectionLibrary,
            AllTracks,
            SectionRadio,
            SectionLastSearches,
            LastSearchPlaylistsHeader,
            LastSearchRow,
            RadioDefault,
            RadioUser,
            SectionYouTube,
            YouTubePlaylistRow,
            SectionSmartViews,
            SectionSavedPlaylists,
            SectionSmart,
            SmartEmpty,
            SmartGroupRow,
            SectionPlaylists,
            PlaylistsEmpty,
            PlaylistRow,
            SectionFolders,
            RootRow,
            ChildRow
        };
        Type type = SectionLibrary;
        size_t root = 0;
        size_t child = 0;
        size_t playlist = 0;
        size_t youtube = 0;
        SmartGroupKind smart_kind = SmartGroupKind::Artist;
        size_t smart_index = 0;
        RECT rect{};
        // LastSearchRow only: 0 = YouTube songs, 1 = YouTube playlists, 2 = radio.
        int last_source = 0;
        size_t last_index = 0;
    };

    static int smart_slot(SmartGroupKind kind);
    static SmartGroupKind smart_slot_kind(int slot);
    void rebuild();

    // First-visible-row identity, restored across expand/collapse so the
    // viewport does not jump when rows are inserted/removed above it.
    struct RowAnchor {
        bool valid = false;
        int type = -1;
        size_t root = 0;
        size_t child = 0;
        size_t playlist = 0;
        size_t youtube = 0;
        int smart_kind = 0;
        size_t smart_index = 0;
    };
    RowAnchor capture_anchor() const;
    void restore_anchor(const RowAnchor& anchor);
    void prune_folder_multi_to(const std::vector<std::wstring>& keep, bool allow_within);
    void load_children(size_t root);
    int selected_row_index() const;
    scrollbar::Layout scrollbar_layout() const;
    scrollbar::Metrics scrollbar_metrics() const;

    int dpi_ = 96;
    double font_scale_ = 1.0;
    RECT bounds_{};
    std::vector<Root> roots_;
    std::vector<PlaylistItem> playlists_;
    std::vector<size_t> playlist_multi_;
    int playlist_lists_changed_ = 0;
    std::vector<std::wstring> folder_multi_;
    size_t radio_default_count_ = 0;
    size_t radio_user_count_ = 0;
    std::vector<PlaylistItem> youtube_playlists_;
    std::vector<size_t> youtube_multi_;
    std::vector<std::wstring> last_yt_song_searches_;
    std::vector<std::wstring> last_yt_playlist_searches_;
    std::vector<std::wstring> last_radio_searches_;
    int liked_playlist_index_ = -1; // local Liked Songs row (Library section)
    int liked_youtube_index_ = -1;  // YouTube Liked Songs row (tab top)
    bool smart_views_expanded_ = false; // contains Artists/Albums/Genres
    std::vector<SmartItem> smart_items_[3];
    bool library_expanded_ = true;
    bool radio_expanded_ = true;
    bool youtube_expanded_ = true;
    bool playlists_expanded_ = true;
    bool folders_expanded_ = true;
    bool smart_expanded_[3] = { false, false, false };
    std::vector<Row> rows_;
    std::vector<Row> visible_rows_;
    int tabs_total_height() const;
    SidebarSelection selection_;
    SidebarSelection playing_source_;
    SidebarTab tab_ = SidebarTab::Local;
    RECT rc_tabs_outer_{};
    RECT rc_tabs_[3]{};
    size_t all_count_ = 0;
    int first_row_ = 0;
    int max_first_row_ = 0;
    int scroll_offset_ = 0;
    int content_h_ = 0;
    bool need_scrollbar_ = false;
    bool scrollbar_hot_ = false;
    bool scrollbar_drag_ = false;
    RECT rc_thumb_{};
    mutable RowArtwork artwork_;
    bool playlist_drag_active_ = false;
    bool playlist_drag_youtube_ = false;
    int playlist_drag_from_ = -1;
    int playlist_drag_drop_ = -1;
};
