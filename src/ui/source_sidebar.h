#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "gfx.h"
#include "smart_views.h"
#include "theme.h"
#include "ui_style.h"

struct SidebarSelection {
    enum Kind { None, AllTracks, Root, Child, Playlist, SmartGroup };
    Kind kind = AllTracks;
    size_t root = 0;
    size_t child = 0;
    size_t playlist = 0;
    SmartGroupKind smart_kind = SmartGroupKind::Artist;
    std::wstring smart_name;
    std::wstring smart_artist;
};

struct SidebarHit {
    enum Kind {
        None,
        AllTracks,
        AddFolder,
        Root,
        Child,
        PlaylistsAdd,
        PlaylistsHeader,
        Playlist,
        SmartHeader,
        SmartGroup
    };
    Kind kind = None;
    size_t root = 0;
    size_t child = 0;
    size_t playlist = 0;
    SmartGroupKind smart_kind = SmartGroupKind::Artist;
    size_t smart_index = 0;
    bool chevron = false;
    RECT rect{};
};

// Left source list: LIBRARY section (All Tracks with count), collapsible
// ARTISTS / ALBUMS / GENRES smart view sections, PLAYLISTS section (saved
// playlists with track counts and a + action), and MUSIC FOLDERS section with
// lazily expanded immediate subfolders. The play queue lives in the right
// playlist sidebar, not here.
class SourceSidebar {
public:
    void set_dpi(int dpi);
    void set_font_scale(double scale); // scales row heights with the chosen font size
    void set_bounds(const RECT& bounds);
    void set_roots(const std::vector<std::wstring>& roots);
    void set_playlists(const std::vector<std::wstring>& names,
                       const std::vector<size_t>& counts);
    void set_smart_groups(const std::vector<SmartGroup>& artists,
                          const std::vector<SmartGroup>& albums,
                          const std::vector<SmartGroup>& genres);
    void set_counts(size_t all_tracks);
    void set_selection(const SidebarSelection& selection);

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

    SidebarHit hit_test(POINT pt) const;
    void scroll_rows(int delta);
    void ensure_visible();

    // Scrollbar thumb interaction (hold-drag), mirroring track list behaviour.
    bool thumb_hit(POINT pt) const;
    bool scrollbar_track_hit(POINT pt) const;
    RECT thumb_rect() const { return rc_thumb_; }
    void scroll_from_thumb_top(int thumb_top);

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
        SmartGroupKind smart_kind = SmartGroupKind::Artist;
        size_t smart_index = 0;
        RECT rect{};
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
        int smart_kind = 0;
        size_t smart_index = 0;
    };
    RowAnchor capture_anchor() const;
    void restore_anchor(const RowAnchor& anchor);
    void load_children(size_t root);
    int selected_row_index() const;

    int dpi_ = 96;
    double font_scale_ = 1.0;
    RECT bounds_{};
    std::vector<Root> roots_;
    std::vector<PlaylistItem> playlists_;
    std::vector<SmartItem> smart_items_[3];
    bool smart_expanded_[3] = { false, false, false };
    std::vector<Row> rows_;
    std::vector<Row> visible_rows_;
    SidebarSelection selection_;
    size_t all_count_ = 0;
    int first_row_ = 0;
    int max_first_row_ = 0;
    int scroll_offset_ = 0;
    bool need_scrollbar_ = false;
    RECT rc_thumb_{};
};
