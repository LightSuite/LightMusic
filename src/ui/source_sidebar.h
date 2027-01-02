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
    enum Kind { None, AllTracks, Root, Child, Playlist, SmartGroup, SmartList, RadioDefault, RadioUser, RadioSearch, YouTubePlaylist, YouTubeSearch, LastSearch };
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

inline bool operator==(const SidebarSelection& a, const SidebarSelection& b)
{
    return a.kind == b.kind && a.root == b.root && a.child == b.child &&
           a.playlist == b.playlist && a.youtube == b.youtube &&
           a.smart_kind == b.smart_kind && a.smart_name == b.smart_name &&
           a.smart_artist == b.smart_artist && a.last_source == b.last_source &&
           a.last_index == b.last_index;
}

inline bool operator!=(const SidebarSelection& a, const SidebarSelection& b)
{
    return !(a == b);
}

enum class SidebarSection { Library, Playlists, Folders, MyYouTube, MyRadios, RecentRadio, RecentYouTube, Countries, Categories, Favs, FavsMtv, FavsTatw, FavsNumetal, FavsPop, FavsDnb, FavsLiquid };
// Section subtrees with a right-click Expand/Collapse All menu.
enum class SidebarTree { Folders, Countries, Categories, Favs };
enum class SidebarTab { Local, Radio, YouTube };

struct SidebarHit {
    enum Kind {
        None,
        AllTracks,
        AddFolder,
        LibraryHeader,
        MyRadiosHeader,
        RecentHeader,
        Root,
        Child,
        CountriesHeader,
        CategoriesHeader,
        PlaylistsAdd,
        PlaylistsHeader,
        FoldersHeader,
        Playlist,
        SmartList,
        RadioDefault,
        RadioUser,
        RadioGroupHeader,
        RadioAdd,
        LastSearch,
        LastSearchClear,
        YouTubeHeader,
        FavsHeader,
        FavsGroupHeader,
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
    bool on_name = false; // playlist rows: point lies on the name label
    RECT rect{};
    // LastSearch only: 0 = YouTube songs, 1 = YouTube playlists, 2 = radio.
    int last_source = 0;
    size_t last_index = 0;
    // FavsGroupHeader only: 0 = MTV group, 1 = TATW group.
    int fav_group = 0;
};

// One recent-search display entry (merged, newest first).
struct SidebarRecentEntry {
    int source = 0; // 0 = YouTube songs, 1 = YouTube playlists, 2 = radio
    size_t index = 0; // index inside that source's history list
    std::wstring label; // display label (renamed text or the query)
};

// Left source list, one flat scheme for every tab: plain section
// headers (LIBRARY / PLAYLISTS / MUSIC FOLDERS; MY RADIOS / RECENT /
// COUNTRIES / CATEGORIES; MY YOUTUBE / RECENT / LIGHTMUSIC FAVS) over
// uniform 40px rows. The play queue lives in the right playlist
// sidebar, not here.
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

    void set_radio_counts(size_t default_count, size_t user_count,
                          const std::vector<std::wstring>& default_names = {},
                          const std::vector<std::wstring>& default_formats = {},
                          const std::vector<std::wstring>& group_names = {},
                          const std::vector<size_t>& group_starts = {},
                          const std::vector<size_t>& group_counts = {},
                          int separator_after = -1);
    void toggle_radio_group(int group);
    // Expand/collapse one section subtree (the four section headers
    // with a right-click menu; intentionally no visible icon).
    void set_tree_expanded(SidebarTree tree, bool expand);
    // Breadcrumb reveals: switch to the tab and expand the path.
    void expand_youtube_favs_group(int group);
    void expand_radio_favs();
    void expand_radio_group(const std::wstring& name);
    void set_youtube_playlists(const std::vector<std::wstring>& names,
                               const std::vector<size_t>& counts,
                               const std::vector<std::wstring>& art_paths = {},
                               int liked_index = -1,
                               const std::vector<int>& mtv_indices = {},
                               const std::vector<int>& tatw_indices = {},
                               const std::vector<int>& numetal_indices = {},
                               const std::vector<int>& pop_indices = {},
                               const std::vector<int>& dnb_indices = {},
                               const std::vector<int>& liquid_indices = {},
                               int hidden_index = -1,
                               int home_index = -1);
    // Recent searches shown as RECENT in the Radio/YouTube tabs
    // (merged newest-first entries, capped by the caller).
    void set_recent_searches(std::vector<SidebarRecentEntry> youtube,
                             std::vector<SidebarRecentEntry> radio);
    // Row-artwork ready callback (thumbnail decoded in background).
    void set_artwork_ready_callback(std::function<void()> callback);
    // Drops decoded sidebar thumbnails while hidden/minimized.
    void release_caches();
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
    // Playlist store indices in sidebar display order (visible rows only);
    // shift-range selection runs over this list so hidden favs rows
    // between two visible rows are never swept into the range.
    std::vector<size_t> visible_playlist_indices(bool youtube) const;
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
    // Queue-origin model (the collection the loaded queue came from): its row
    // (or collapsed parent header) uses the same accent label + tinted
    // background as the playing source (UI §2), never an icon glyph.
    void set_queue_origin(const SidebarSelection& origin, bool active);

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
    bool is_radio_group_expanded(int group) const;

    bool is_expanded(size_t root) const;
    void toggle_expanded(size_t root);
    void set_expanded(size_t root, bool expanded);
    void resort_children();

    SidebarHit hit_test(POINT pt) const;
    int playlist_drop_index(int y, bool youtube) const;
    void set_playlist_drag(bool active, bool youtube, int from_index, int drop_index);
    void scroll_rows(int delta);
    void ensure_visible();
    // F5c: scrolls so the selected row is centered in the sidebar viewport
    // (clamped to the scroll range; always fully visible). Returns true when
    // the current selection maps to a sidebar row, false when it has none.
    bool center_selected_row();

    // Scrollbar thumb interaction (hold-drag), mirroring track list behaviour.
    // Screen rect of the row matching a hit (empty when the hit has no row,
    // e.g. a tab/add button); lets callers repaint just the hovered rows.
    RECT row_rect_for_hit(const SidebarHit& hit) const;
    bool thumb_hit(POINT pt) const;
    bool scrollbar_track_hit(POINT pt) const;
    RECT thumb_rect() const { return rc_thumb_; }
    void scroll_from_thumb_top(int thumb_top);
    void set_scrollbar_active(bool hot, bool dragging);

    // Playing/origin rows use accent text + subtle accent-tinted background
    // like the main track list; selected rows use neutral gray (UI §2).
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

    struct Row {
        enum Type {
            SectionLibrary,
            AllTracks,
            SmartListRow,
            SectionPlaylists,
            PlaylistsEmpty,
            PlaylistRow,
            SectionFolders,
            RootRow,
            ChildRow,
            SectionMyRadios,
            RadioUser,
            SectionRecent,
            LastSearchRow,
            SectionCountries,
            SectionCategories,
            SectionRadioGroup,
            RadioDefault,
            SectionYouTube,
            YouTubePlaylistRow,
            SectionFavs,
            SectionFavsGroup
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
        // SectionFavsGroup only: 0 = MTV, 1 = TATW.
        int fav_group = 0;
        // Child rows under a chevron row (YouTube FAVS groups) shift
        // right by this many 16px steps in paint.
        int indent = 0;
        std::wstring label; // LastSearchRow display text
    };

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
        int fav_group = 0;
    };
    RowAnchor capture_anchor() const;
    void restore_anchor(const RowAnchor& anchor);
    void prune_folder_multi_to(const std::vector<std::wstring>& keep, bool allow_within);
    void load_children(size_t root);
    int selected_row_index() const;
    int queue_origin_row() const;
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
    // Default catalog stations listed under LIGHTMUSIC RADIO FAVS.
    std::vector<std::wstring> radio_default_names_;
    std::vector<std::wstring> radio_default_formats_;
    // Catalog groups (countries first, then genres) as collapsible
    // subgroups inside the section; starts are flat station indices.
    std::vector<std::wstring> radio_group_names_;
    std::vector<size_t> radio_group_starts_;
    std::vector<size_t> radio_group_counts_;
    std::vector<char> radio_group_expanded_;
    int radio_separator_after_ = -1; // group index before the CUSTOM separator
    std::vector<PlaylistItem> youtube_playlists_;
    std::vector<size_t> youtube_multi_;
    std::vector<SidebarRecentEntry> recent_yt_searches_;
    std::vector<SidebarRecentEntry> recent_radio_searches_;
    int liked_playlist_index_ = -1; // local Liked Songs row (Library section)
    int liked_youtube_index_ = -1;  // YouTube Liked Songs row (tab top)
    int home_youtube_index_ = -1;   // YouTube Home recommendations row (tab top)
    // Curated default playlists shown in the LIGHTMUSIC YOUTUBE FAVS
    // section (MTV and TATW groups) above everything else in the tab.
    std::vector<size_t> youtube_mtv_indices_;
    std::vector<size_t> youtube_tatw_indices_;
    std::vector<size_t> youtube_numetal_indices_;
    std::vector<size_t> youtube_pop_indices_;
    std::vector<size_t> youtube_dnb_indices_;
    std::vector<size_t> youtube_liquid_indices_;
    // Stored playlist with no sidebar row (legacy "LightMusic Favs" list,
    // replaced by the section above); its data stays in the store.
    int youtube_hidden_index_ = -1;
    bool library_expanded_ = true; // LIBRARY section
    bool my_radios_expanded_ = true; // MY RADIOS section
    bool recent_radio_expanded_ = false; // Radio RECENT section (collapsed until user expands)
    bool recent_youtube_expanded_ = false; // YouTube RECENT section (collapsed until user expands)
    bool countries_expanded_ = false; // COUNTRIES section (collapsed by default)
    bool categories_expanded_ = false; // CATEGORIES section (collapsed by default)
    bool youtube_expanded_ = true; // MY YOUTUBE section
    bool favs_expanded_ = false; // LIGHTMUSIC YOUTUBE FAVS section (collapsed by default)
    bool favs_mtv_expanded_ = false; // MTV group inside it (collapsed by default)
    bool favs_tatw_expanded_ = false; // TATW group inside it (collapsed by default)
    bool favs_numetal_expanded_ = false; // NU METAL group inside it (collapsed by default)
    bool favs_pop_expanded_ = false; // POP group inside it (collapsed by default)
    bool favs_dnb_expanded_ = false; // DRUM AND BASS group inside it (collapsed by default)
    bool favs_liquid_expanded_ = false; // LIQUID DRUM AND BASS group inside it (collapsed by default)
    bool playlists_expanded_ = true;
    bool folders_expanded_ = true;
    std::vector<Row> rows_;
    std::vector<Row> visible_rows_;
    int tabs_total_height() const;
    SidebarSelection selection_;
    SidebarSelection playing_source_;
    SidebarSelection queue_origin_;
    bool has_queue_origin_ = false;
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
