#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "explorer.h"
#include "gfx.h"
#include "smart_views.h"
#include "row_artwork.h"
#include "theme.h"
#include "track.h"
#include "ui_style.h"

// Row data provider implemented by the application controller. The list asks
// for references into existing track storage so painting never copies tracks.
class TrackRowModel {
public:
    virtual ~TrackRowModel() = default;
    virtual size_t row_count() const = 0;
    virtual const Track& row_track(size_t row) const = 0;
    virtual bool row_is_current(size_t row) const = 0;
    virtual bool row_is_queue() const = 0; // # column shows queue position
    virtual bool row_is_dimmed(size_t row) const { (void)row; return false; }
    virtual bool row_is_liked(size_t row) const { (void)row; return false; }
    virtual std::wstring row_artwork_path(size_t row) const { return row_track(row).path; }
    virtual int row_number(size_t row) const = 0;
    // Optional trailing "Recommended for you" section (Liked Songs main list).
    virtual size_t autoplay_row_count() const { return 0; }
    virtual const Track* autoplay_row_track(size_t row) const
    {
        (void)row;
        return nullptr;
    }
    virtual bool autoplay_row_is_liked(size_t row) const
    {
        (void)row;
        return false;
    }
    virtual bool autoplay_row_is_current(size_t row) const
    {
        (void)row;
        return false;
    }
};

// Row data provider for the optional Explorer (folder) view. Rows are either
// folders or audio files; folder rows have no track.
class ExplorerRowModel {
public:
    virtual ~ExplorerRowModel() = default;
    virtual const ExplorerEntry& explorer_entry(size_t row) const = 0;
    virtual const Track* explorer_track_at(size_t row) const = 0;
    virtual bool explorer_row_is_current(size_t row) const = 0;
    virtual bool explorer_top_level() const = 0; // showing the configured roots
};

// One row of a main collection list (smart groups, playlists, radio
// groups, recent searches): tile art or glyph, name, optional
// subtitle and trailing count.
struct CollectionEntry {
    std::wstring title;
    std::wstring subtitle;
    const wchar_t* glyph = nullptr;
    std::wstring art_path;
    size_t count = 0;
    bool show_count = false;
    int action_id = -1;
    int action_index = -1;
};

// Row data provider for main collection-list views (smart group list
// and breadcrumb section listings): rows are entries, not tracks.
class CollectionListRowModel {
public:
    virtual ~CollectionListRowModel() = default;
    virtual size_t list_count() const = 0;
    virtual const CollectionEntry& list_entry(size_t row) const = 0;
    virtual std::wstring list_header() const = 0;
};

enum TrackListColumn {
    COL_NUMBER = 0,
    COL_TITLE,
    COL_ARTIST,
    COL_ALBUM,
    COL_DURATION,
    COL_FORMAT,
    COL_BITRATE,
    COL_SIZE,
    COL_PATH,
    COL_COUNT
};

constexpr uint32_t kAllColumnsMask = 0x1FFu;

// Explorer shares the Library column set and default order so folder browsing
// uses the same Spotify-style rows (Title with cover art, Album, Duration...).
constexpr int kExplorerColumnCount = COL_COUNT;
constexpr uint32_t kExplorerColumnsMask = kAllColumnsMask;

// Maps between UI columns and TrackQuery::sort_column (0..5), -1 when unsortable.
int track_sort_column_for_ui(int ui_column);
int track_ui_column_for_sort(int sort_column);
// Header label and visibility bit for a column (0..COL_COUNT-1).
const wchar_t* track_list_column_label(int column);
const wchar_t* explorer_column_label(int column);
uint32_t track_list_column_bit(int column);

struct TrackListHit {
    enum Kind {
        None,
        Row,
        Header,
        Scrollbar,
        ScrollTrack,
        HScrollbar,
        HScrollTrack,
        AutoplayHeader,
        AutoplayToggle,
        AutoplayRow
    };
    Kind kind = None;
    int row = -1;
    int column = -1;
};

struct TrackListEmptyState {
    std::wstring title;
    std::wstring hint;
    bool hide_rows = false; // loading/error overlay: never show the old list
};

struct TrackListSection {
    int row_start = 0;
    std::wstring label;
};

// Virtual owner-drawn track table: column header (sortable) + fixed-height
// rows scrolled by whole rows, with a thin custom scrollbar in a right gutter.
// Owns Windows Explorer style multi-selection (selection set, focus row and
// shift anchor) plus the rubber-band marquee rectangle drawn over the rows.
class TrackList {
public:
    static constexpr int kRowLogical = 46;
    static constexpr int kHeaderLogical = 28;
    static constexpr int kGutterLogical = 12;
    static constexpr int kMinThumbLogical = 28;

    void set_dpi(int dpi);
    void set_fonts(const UiFonts& fonts); // scales rows/columns with the chosen font size
    void set_bounds(const RECT& bounds); // header + rows area
    void set_visible_columns(uint32_t mask);
    uint32_t visible_columns() const { return visible_mask_; }
    void set_sections(const std::vector<TrackListSection>& sections, size_t row_count);
    // Trailing "Recommended for you" section (Liked Songs main list). Rows are
    // display-only: they are appended after the real rows in display_rows_ and
    // never enter the row selection space.
    void set_autoplay_section(bool visible, bool enabled, bool collapsed,
                              const std::wstring& subtitle, size_t count, size_t row_count);
    bool autoplay_section_visible() const { return autoplay_visible_; }
    int shown_autoplay_rows() const { return shown_autoplay_; }
    void set_column_widths(const std::vector<int>& logical_widths);
    const std::vector<int>& column_widths() const { return custom_widths_; }
    int column_resize_target_at(POINT pt) const;
    RECT column_rect(int column) const;
    void begin_column_resize(int column);
    void resize_column_to_px(int column, int pixel_width);
    std::vector<int> auto_fit_widths(const TrackRowModel& model,
                                     const ExplorerRowModel* explorer,
                                     const CollectionListRowModel* collection = nullptr) const;
    void set_list_mode(bool on);
    bool list_mode() const { return list_mode_; }
    void set_explorer_mode(bool on);
    bool explorer_mode() const { return explorer_mode_; }
    // Explorer listing with folder rows only: media columns hide.
    void set_explorer_folders_only(bool on);
    bool explorer_folders_only() const { return explorer_folders_only_; }
    void set_radio_mode(bool on);
    bool radio_mode() const { return radio_mode_; }
    // 0 = standard columns, 1 = YouTube playlist (Title/Channel/Playlist/
    // Duration), 2 = YouTube playlist search results (Playlist/Channel/Link).
    void set_youtube_mode(int mode);
    int youtube_mode() const { return youtube_mode_; }
    // Hides the Playlist (Album) column in YouTube song/playlist views
    // where every row shares one playlist; mixed lists keep it.
    void set_hide_playlist_column(bool hide);
    bool hide_playlist_column() const { return hide_playlist_column_; }
    // Advances the equalizer-bars animation on the playing row.
    void set_playing_phase(int phase) { playing_phase_ = phase; }
    void set_artwork_ready_callback(std::function<void()> callback);
    // Drops decoded row thumbnails while hidden/minimized; next paint rebuilds
    // only the rows that become visible again.
    void release_caches();

    RECT bounds() const { return bounds_; }
    RECT header_rect() const;
    RECT rows_rect() const;
    RECT rows_content_rect() const; // rows area without the scrollbar gutter
    int row_height() const { return row_h_; }
    int visible_rows() const;

    // View state.
    int hover() const { return hover_; }
    void set_hover(int row);
    int hover_autoplay() const { return hover_autoplay_; }
    void set_hover_autoplay(int index);
    bool hover_autoplay_header() const { return hover_autoplay_header_; }
    void set_hover_autoplay_header(bool hover);
    void set_scroll_row(int row, size_t row_count);
    int scroll_row() const { return first_row_; }
    void scroll_rows(int delta, size_t row_count);
    void scroll_to_show(int row, size_t row_count);
    void clamp(size_t row_count, bool reset_scroll);
    void reset();

    // Multi-selection state.
    bool is_selected(int row) const;
    int focus_row() const { return focus_; }
    int anchor_row() const { return anchor_; }
    int selected_count() const;
    int first_selected_row() const;
    std::vector<int> selected_rows() const; // ascending order
    void select_single(int row, size_t row_count, bool ensure_visible);
    void set_selection(const std::vector<int>& rows, int focus, int anchor, size_t row_count);
    void select_range(int anchor, int row, bool additive, size_t row_count);
    void toggle_row(int row, size_t row_count);
    void select_all(size_t row_count);
    void clear_selection();

    // Rubber-band marquee overlay (drawn over the rows, clipped to rows rect).
    void set_marquee(bool active, const RECT& rect);
    bool marquee_active() const { return marquee_active_; }

    TrackListHit hit_test(POINT pt, size_t row_count) const;
    int like_button_row_at(POINT pt, size_t row_count) const;
    RECT like_button_rect(int row) const;
    RECT autoplay_header_rect() const;
    RECT autoplay_switch_rect() const;
    RECT autoplay_row_rect(int index) const;
    RECT autoplay_like_rect(int index) const;
    int autoplay_like_button_at(POINT pt) const;
    int row_at_y(int y) const;
    int column_at_x(int x) const;
    RECT row_rect(int row) const;          // client rect of a visible row
    RECT column_text_rect(int column) const;
    RECT empty_action_rect() const;        // centered action button in empty state

    bool need_scrollbar(size_t row_count) const;
    RECT scrollbar_thumb_rect(size_t row_count) const;
    int scroll_from_thumb_top(int thumb_top, size_t row_count) const;
    void set_scrollbar_active(bool hot, bool dragging);

    // Horizontal column scroll (content wider than the pane, e.g. auto-fit).
    bool need_hscroll() const { return max_scroll_x() > 0; }
    int scroll_x() const { return scroll_x_; }
    int max_scroll_x() const;
    void set_scroll_x(int x);
    void scroll_x_by(int delta);
    RECT hscroll_thumb_rect() const;
    RECT hscroll_view_rect() const; // inset bar track (same geometry for paint/hit/drag)
    int hscroll_from_thumb_left(int thumb_left) const;
    // Scroll offset for a relative drag from start_scroll by delta_px.
    int scroll_x_from_drag(int start_scroll, int delta_px) const;
    void set_hscroll_active(bool hot, bool dragging);

    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const TrackRowModel& model,
               int sort_column, bool sort_desc, int hover_column, bool playing,
               const TrackListEmptyState& empty, const ExplorerRowModel* explorer = nullptr,
               const CollectionListRowModel* collection = nullptr) const;

private:
    struct DisplayRow {
        bool header = false;
        bool autoplay_header = false;
        bool autoplay = false;
        int row = -1;
        int autoplay_index = -1;
        std::wstring label;
    };
    void relayout();
    int display_row_at_y(int y) const;
    RECT display_row_rect(int display) const;
    RECT like_rect_for_display(int display) const;
    RECT autoplay_switch_rect_for_display(int display) const;
    void normalize_size(size_t row_count);
    bool column_visible(int column) const;
    bool column_base_visible(int column) const;
    double layout_scale() const;
    int like_size_px() const;
    int like_gap_px() const;
    int like_spacer_px() const;
    void rebuild_display_rows(size_t row_count);
    int display_index_for_row(int row) const;
    int total_rows(size_t row_count) const;

    int dpi_ = 96;
    UiFonts fonts_{};
    double font_scale_ = 1.0;
    RECT bounds_{};
    RECT columns_[COL_COUNT]{};
    int row_h_ = 46;
    int header_h_ = 28;
    int gutter_ = 12;
    uint32_t visible_mask_ = kAllColumnsMask;
    uint32_t compact_hidden_mask_ = 0; // dropped for the current narrow layout only
    std::vector<int> custom_widths_; // logical px per active-mode column; empty = default
    std::vector<TrackListSection> sections_;
    std::vector<DisplayRow> display_rows_;
    std::vector<int> row_to_display_;
    size_t mapped_rows_ = 0;
    bool autoplay_visible_ = false;
    bool autoplay_enabled_ = false;
    bool autoplay_collapsed_ = false;
    std::wstring autoplay_subtitle_;
    size_t autoplay_count_ = 0;
    int shown_autoplay_ = 0;
    int autoplay_header_display_ = -1;
    int autoplay_first_display_ = -1;
    int hover_autoplay_ = -1;
    bool hover_autoplay_header_ = false;
    bool explorer_mode_ = false;
    bool list_mode_ = false;
    bool hide_playlist_column_ = false;
    bool explorer_folders_only_ = false;
    bool radio_mode_ = false;
    int youtube_mode_ = 0;
    int playing_phase_ = 0;
    std::vector<uint8_t> selected_;
    int focus_ = -1;
    int anchor_ = -1;
    int hover_ = -1;
    int first_row_ = 0;
    int scroll_x_ = 0;
    int content_width_ = 0;
    bool scrollbar_hot_ = false;
    bool scrollbar_drag_ = false;
    bool hscroll_hot_ = false;
    bool hscroll_drag_ = false;
    bool marquee_active_ = false;
    RECT marquee_rect_{};
    mutable RowArtwork artwork_;
    mutable int artwork_first_row_ = -1; // display row at last artwork queue purge
};
