#pragma once
#include <cstddef>
#include <functional>
#include <string>
#include <vector>
#include "gfx.h"
#include "playback_rules.h"
#include "row_artwork.h"
#include "scrollbar.h"
#include "sidebar_actions.h"
#include "smart_views.h"
#include "theme.h"
#include "ui_style.h"

struct SidebarHit {
    enum Kind {
        None, AllTracks, AddFolder, LibraryHeader, MyRadiosHeader, RecentHeader, Root, Child,
        CountriesHeader, CategoriesHeader, PlaylistsAdd, PlaylistsHeader, FoldersHeader, Playlist,
        SmartList, RadioDefault, RadioUser, RadioGroupHeader, RadioAdd, LastSearch, LastSearchClear,
        YouTubeHeader, FavsHeader, FavsGroupHeader, YouTubeAdd, YouTubePlaylist, TabLocal, TabRadio, TabYouTube
    };
    Kind kind = None;
    size_t root = 0, child = 0, playlist = 0, youtube = 0;
    SmartGroupKind smart_kind = SmartGroupKind::Artist;
    size_t smart_index = 0;
    bool chevron = false, on_name = false; // on_name: playlist row name label
    RECT rect{};
    int last_source = 0; // LastSearch: 0 = YouTube songs, 1 = playlists, 2 = radio
    size_t last_index = 0;
    int fav_group = 0; // FavsGroupHeader: 0 = MTV group, 1 = TATW group
};
// One recent-search display entry (merged, newest first).
struct SidebarRecentEntry { int source = 0; size_t index = 0; std::wstring label; };

// Left source list, one flat scheme for every tab: plain section headers over
// uniform 40px rows. The play queue lives in the right playlist sidebar.
class SourceSidebar {
public:
    void set_dpi(int dpi);
    void set_font_scale(double scale); // scales row heights with the chosen font size
    void set_bounds(const RECT& bounds);
    void set_roots(const std::vector<std::wstring>& roots);
    void set_playlists(const std::vector<std::wstring>& names, const std::vector<size_t>& counts,
                       const std::vector<std::wstring>& art_paths = {}, int liked_index = -1);
    void set_radio_counts(size_t default_count, size_t user_count, const std::vector<std::wstring>& default_names = {},
                          const std::vector<std::wstring>& default_formats = {}, const std::vector<std::wstring>& group_names = {},
                          const std::vector<size_t>& group_starts = {}, const std::vector<size_t>& group_counts = {},
                          int separator_after = -1);
    void toggle_radio_group(int group);
    void set_tree_expanded(SidebarTree tree, bool expand); // right-click section subtree
    void expand_youtube_favs_group(int group);
    void expand_radio_favs();
    void expand_radio_group(const std::wstring& name);
    void set_youtube_playlists(const std::vector<std::wstring>& names, const std::vector<size_t>& counts,
                               const std::vector<std::wstring>& art_paths = {}, int liked_index = -1,
                               const std::vector<int>& mtv_indices = {}, const std::vector<int>& tatw_indices = {},
                               const std::vector<int>& numetal_indices = {}, const std::vector<int>& pop_indices = {},
                               const std::vector<int>& dnb_indices = {}, const std::vector<int>& liquid_indices = {},
                               int hidden_index = -1);
    void set_recent_searches(std::vector<SidebarRecentEntry> youtube, std::vector<SidebarRecentEntry> radio);
    void set_artwork_ready_callback(std::function<void()> callback);
    void set_counts(size_t all_tracks);
    void set_selection(const SidebarSelection& selection);
    void set_folder_multi_selection(const std::vector<std::wstring>& paths);
    const std::vector<std::wstring>& folder_multi_selection() const;
    bool is_folder_multi_selected(const std::wstring& path) const;
    std::vector<std::wstring> folder_paths_in_order() const;
    void set_playlist_multi_selection(bool youtube, const std::vector<size_t>& indices);
    const std::vector<size_t>& playlist_multi_selection(bool youtube) const;
    bool is_playlist_multi_selected(bool youtube, size_t index) const;
    std::vector<size_t> visible_playlist_indices(bool youtube) const;
    int consume_playlist_lists_changed(); // bitmask 1=local, 2=YouTube since last call
    void set_tab(SidebarTab tab);
    SidebarTab tab() const { return tab_; }
    bool set_playing_source(const SidebarSelection& playing);
    void set_queue_origin(const SidebarSelection& origin, bool active);

    size_t root_count() const { return roots_.size(); }
    const std::wstring& root_path(size_t root) const { return roots_[root].path; }
    const std::wstring& root_name(size_t root) const { return roots_[root].name; }
    size_t child_count(size_t root) const { return roots_[root].children.size(); }
    const std::wstring& child_path(size_t root, size_t child) const { return roots_[root].children[child].path; }
    const std::wstring& child_name(size_t root, size_t child) const { return roots_[root].children[child].name; }
    size_t radio_default_count() const { return radio_default_count_; }
    size_t radio_user_count() const { return radio_user_count_; }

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
    bool center_selected_row(); // centers selection (clamped; fully visible)
    bool thumb_hit(POINT pt) const;
    bool scrollbar_track_hit(POINT pt) const;
    RECT thumb_rect() const { return rc_thumb_; }
    void scroll_from_thumb_top(int thumb_top);
    void set_scrollbar_active(bool hot, bool dragging);
    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const SidebarHit& hover) const;

private:
    struct Child { std::wstring path, name; };
    struct Root { std::wstring path, name; bool expanded = false, loaded = false; std::vector<Child> children; };
    struct PlaylistItem { std::wstring name; size_t count = 0; std::wstring art_path; };
    struct Row {
        enum Type {
            SectionLibrary, AllTracks, SmartListRow, SectionPlaylists, PlaylistsEmpty, PlaylistRow,
            SectionFolders, RootRow, ChildRow, SectionMyRadios, RadioUser, SectionRecent, LastSearchRow,
            SectionCountries, SectionCategories, SectionRadioGroup, RadioDefault, SectionYouTube,
            YouTubePlaylistRow, SectionFavs, SectionFavsGroup
        };
        Type type = SectionLibrary;
        size_t root = 0, child = 0, playlist = 0, youtube = 0;
        SmartGroupKind smart_kind = SmartGroupKind::Artist;
        size_t smart_index = 0;
        RECT rect{};
        int last_source = 0; // LastSearchRow: 0 = YouTube songs, 1 = playlists, 2 = radio
        size_t last_index = 0;
        int fav_group = 0;   // SectionFavsGroup: 0 = MTV, 1 = TATW
        int indent = 0;      // child shift in 16px steps under a chevron row
        std::wstring label;  // LastSearchRow display text
    };
    // First-visible-row identity, restored across expand/collapse so the viewport
    // does not jump when rows are inserted/removed above it.
    struct RowAnchor {
        bool valid = false; int type = -1;
        size_t root = 0, child = 0, playlist = 0, youtube = 0;
        int smart_kind = 0;
        size_t smart_index = 0;
        int fav_group = 0;
    };
    void layout_tabs();
    void rebuild();
    RowAnchor capture_anchor() const;
    void restore_anchor(const RowAnchor& anchor);
    void prune_folder_multi_to(const std::vector<std::wstring>& keep, bool allow_within);
    void load_children(size_t root);
    int selected_row_index() const;
    int queue_origin_row() const;
    scrollbar::Layout scrollbar_layout() const;
    scrollbar::Metrics scrollbar_metrics() const;
    int tabs_total_height() const;

    int dpi_ = 96;
    double font_scale_ = 1.0;
    RECT bounds_{};
    std::vector<Root> roots_;
    std::vector<PlaylistItem> playlists_;
    std::vector<size_t> playlist_multi_;
    int playlist_lists_changed_ = 0;
    std::vector<std::wstring> folder_multi_;
    size_t radio_default_count_ = 0, radio_user_count_ = 0;
    std::vector<std::wstring> radio_default_names_, radio_default_formats_;
    std::vector<std::wstring> radio_group_names_;
    std::vector<size_t> radio_group_starts_, radio_group_counts_;
    std::vector<char> radio_group_expanded_;
    int radio_separator_after_ = -1;
    std::vector<PlaylistItem> youtube_playlists_;
    std::vector<size_t> youtube_multi_;
    std::vector<SidebarRecentEntry> recent_yt_searches_, recent_radio_searches_;
    int liked_playlist_index_ = -1, liked_youtube_index_ = -1;
    std::vector<size_t> youtube_mtv_indices_, youtube_tatw_indices_, youtube_numetal_indices_;
    std::vector<size_t> youtube_pop_indices_, youtube_dnb_indices_, youtube_liquid_indices_;
    int youtube_hidden_index_ = -1;
    bool library_expanded_ = true, my_radios_expanded_ = true;
    bool recent_radio_expanded_ = false, recent_youtube_expanded_ = false;
    bool countries_expanded_ = false, categories_expanded_ = false, youtube_expanded_ = true;
    bool favs_expanded_ = false, favs_mtv_expanded_ = false, favs_tatw_expanded_ = false;
    bool favs_numetal_expanded_ = false, favs_pop_expanded_ = false, favs_dnb_expanded_ = false, favs_liquid_expanded_ = false;
    bool playlists_expanded_ = true, folders_expanded_ = true;
    std::vector<Row> rows_, visible_rows_;
    SidebarSelection selection_, playing_source_, queue_origin_;
    bool has_queue_origin_ = false;
    SidebarTab tab_ = SidebarTab::Local;
    RECT rc_tabs_outer_{};
    RECT rc_tabs_[3]{};
    size_t all_count_ = 0;
    int first_row_ = 0, max_first_row_ = 0, scroll_offset_ = 0, content_h_ = 0;
    bool need_scrollbar_ = false, scrollbar_hot_ = false, scrollbar_drag_ = false;
    RECT rc_thumb_{};
    mutable RowArtwork artwork_;
    bool playlist_drag_active_ = false, playlist_drag_youtube_ = false;
    int playlist_drag_from_ = -1, playlist_drag_drop_ = -1;
};
