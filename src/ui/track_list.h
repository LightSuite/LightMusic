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

// Row data provider implemented by the application controller. The list asks for
// references into existing track storage so painting never copies tracks.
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
};

// Row data provider for the optional Explorer (folder) view.
class ExplorerRowModel {
public:
    virtual ~ExplorerRowModel() = default;
    virtual const ExplorerEntry& explorer_entry(size_t row) const = 0;
    virtual const Track* explorer_track_at(size_t row) const = 0;
    virtual bool explorer_row_is_current(size_t row) const = 0;
    virtual bool explorer_top_level() const = 0; // showing the configured roots
};

// One row of a main collection list (smart groups, playlists, radio groups, recent
// searches): tile art or glyph, name, optional subtitle and trailing count.
struct CollectionEntry {
    std::wstring title, subtitle;
    const wchar_t* glyph = nullptr;
    std::wstring art_path;
    size_t count = 0;
    bool show_count = false;
    int action_id = -1, action_index = -1;
};

// Row data provider for main collection-list views (smart group list and
// breadcrumb section listings): rows are entries, not tracks.
class CollectionListRowModel {
public:
    virtual ~CollectionListRowModel() = default;
    virtual size_t list_count() const = 0;
    virtual const CollectionEntry& list_entry(size_t row) const = 0;
    virtual std::wstring list_header() const = 0;
};

enum TrackListColumn {
    COL_NUMBER = 0, COL_TITLE, COL_ARTIST, COL_ALBUM, COL_DURATION, COL_FORMAT, COL_BITRATE,
    COL_SIZE, COL_PATH, COL_COUNT
};

constexpr uint32_t kAllColumnsMask = 0x1FFu;
// Explorer shares the Library column set and order (Spotify-style rows).
constexpr int kExplorerColumnCount = COL_COUNT;
constexpr uint32_t kExplorerColumnsMask = kAllColumnsMask;

int track_sort_column_for_ui(int ui_column); // UI column -> TrackQuery::sort_column, -1 if unsortable
int track_ui_column_for_sort(int sort_column);
const wchar_t* track_list_column_label(int column);
uint32_t track_list_column_bit(int column);

struct TrackListHit {
    enum Kind { None, Row, Header, Scrollbar, ScrollTrack, HScrollbar, HScrollTrack };
    Kind kind = None;
    int row = -1, column = -1;
};
struct TrackListEmptyState { std::wstring title, hint; bool hide_rows = false; };
struct TrackListSection { int row_start = 0; std::wstring label; };

// Virtual owner-drawn track table: column header (sortable) + fixed-height rows
// scrolled by whole rows, with a thin custom scrollbar in a right gutter. Owns
// Windows Explorer style multi-selection plus the rubber-band marquee rectangle.
class TrackList {
public:
    static constexpr int kRowLogical = 46, kHeaderLogical = 28, kGutterLogical = 12, kMinThumbLogical = 28;
    void set_dpi(int dpi);
    void set_fonts(const UiFonts& fonts);
    void set_bounds(const RECT& bounds); // header + rows area
    void set_visible_columns(uint32_t mask);
    uint32_t visible_columns() const { return visible_mask_; }
    void set_sections(const std::vector<TrackListSection>& sections, size_t row_count);
    void set_column_widths(const std::vector<int>& logical_widths);
    const std::vector<int>& column_widths() const { return custom_widths_; }
    int column_resize_target_at(POINT pt) const;
    RECT column_rect(int column) const;
    void begin_column_resize(int column);
    void resize_column_to_px(int column, int pixel_width);
    std::vector<int> auto_fit_widths(const TrackRowModel& model, const ExplorerRowModel* explorer,
                                     const CollectionListRowModel* collection = nullptr) const;
    void set_list_mode(bool on);
    bool list_mode() const { return list_mode_; }
    void set_explorer_mode(bool on);
    bool explorer_mode() const { return explorer_mode_; }
    void set_explorer_folders_only(bool on); // folder rows only: media columns hide
    void set_radio_mode(bool on);
    void set_youtube_mode(int mode); // 0 = standard, 1 = playlist, 2 = playlist search
    void set_hide_playlist_column(bool hide);
    bool hide_playlist_column() const { return hide_playlist_column_; }
    void set_playing_phase(int phase) { playing_phase_ = phase; }
    void set_artwork_ready_callback(std::function<void()> callback);

    RECT bounds() const { return bounds_; }
    RECT header_rect() const;
    RECT rows_rect() const;
    RECT rows_content_rect() const; // rows area without the scrollbar gutter
    int visible_rows() const;
    int hover() const { return hover_; }
    void set_hover(int row);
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
    int first_selected_row() const;
    std::vector<int> selected_rows() const; // ascending order
    void select_single(int row, size_t row_count, bool ensure_visible);
    void set_selection(const std::vector<int>& rows, int focus, int anchor, size_t row_count);
    void select_range(int anchor, int row, bool additive, size_t row_count);
    void toggle_row(int row, size_t row_count);
    void select_all(size_t row_count);
    void clear_selection();
    void set_marquee(bool active, const RECT& rect);
    bool marquee_active() const { return marquee_active_; }

    TrackListHit hit_test(POINT pt, size_t row_count) const;
    int like_button_row_at(POINT pt, size_t row_count) const;
    RECT like_button_rect(int row) const;
    int row_at_y(int y) const;
    int column_at_x(int x) const;
    RECT row_rect(int row) const;
    RECT empty_action_rect() const;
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
    int scroll_x_from_drag(int start_scroll, int delta_px) const;
    void set_hscroll_active(bool hot, bool dragging);

    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const TrackRowModel& model,
               int sort_column, bool sort_desc, int hover_column, bool playing,
               const TrackListEmptyState& empty, const ExplorerRowModel* explorer = nullptr,
               const CollectionListRowModel* collection = nullptr) const;

private:
    struct DisplayRow { bool header = false; int row = -1; std::wstring label; };
    void relayout();
    void normalize_size(size_t row_count);
    bool column_visible(int column) const;
    bool column_base_visible(int column) const;
    int like_anchor_column() const;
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
    int row_h_ = 46, header_h_ = 28, gutter_ = 12;
    uint32_t visible_mask_ = kAllColumnsMask, compact_hidden_mask_ = 0;
    std::vector<int> custom_widths_; // logical px per active-mode column; empty = default
    std::vector<TrackListSection> sections_;
    std::vector<DisplayRow> display_rows_;
    std::vector<int> row_to_display_;
    size_t mapped_rows_ = 0;
    bool explorer_mode_ = false, list_mode_ = false, hide_playlist_column_ = false;
    bool explorer_folders_only_ = false, radio_mode_ = false;
    int youtube_mode_ = 0, playing_phase_ = 0;
    std::vector<uint8_t> selected_;
    int focus_ = -1, anchor_ = -1, hover_ = -1, first_row_ = 0, scroll_x_ = 0, content_width_ = 0;
    bool scrollbar_hot_ = false, scrollbar_drag_ = false, hscroll_hot_ = false, hscroll_drag_ = false;
    bool marquee_active_ = false;
    RECT marquee_rect_{};
    mutable RowArtwork artwork_;
    mutable int artwork_first_row_ = -1; // display row at last artwork queue purge
};
