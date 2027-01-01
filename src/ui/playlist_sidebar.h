#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "gfx.h"
#include "theme.h"
#include "track.h"
#include "ui_style.h"

// Queue data provider implemented by the application controller. The sidebar
// reads tracks by reference so painting never copies queue entries.
class QueueRowModel {
public:
    virtual ~QueueRowModel() = default;
    virtual size_t queue_size() const = 0;
    virtual const Track* queue_track(size_t index) const = 0;
    virtual int queue_current_index() const = 0;
    // Entry indices in playback order (shuffle-aware); default = queue order.
    virtual std::vector<int> queue_playback_order() const
    {
        std::vector<int> order(queue_size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = static_cast<int>(i);
        return order;
    }
    virtual bool queue_row_is_liked(size_t index) const { (void)index; return false; }
    // Theme tracks enqueued while radio sounds, shown after the queue
    // rows under an "Up Next" header (they start on Next).
    virtual size_t pending_queue_size() const { return 0; }
    virtual const Track* pending_queue_track(size_t index) const
    {
        (void)index;
        return nullptr;
    }
    // Autoplay recommendations shown below the queue under their own
    // "Autoplay · similar to …" section (separate from the user's queue).
    virtual size_t autoplay_size() const { return 0; }
    virtual const Track* autoplay_track(size_t index) const
    {
        (void)index;
        return nullptr;
    }
    virtual bool autoplay_row_is_liked(size_t index) const
    {
        (void)index;
        return false;
    }
    virtual bool autoplay_row_is_current(size_t index) const
    {
        (void)index;
        return false;
    }
    virtual bool autoplay_playback_active() const { return false; }
    virtual std::wstring autoplay_seed_title() const { return std::wstring(); }
    virtual bool autoplay_enabled() const { return false; }
    virtual bool autoplay_collapsed() const { return false; }
};

struct PlaylistHit {
    enum Kind {
        None, Clear, Row, Header, Scrollbar, ScrollTrack, AutoplayRow, AutoplaySwitch,
        AutoplayHeader
    };
    Kind kind = None;
    int row = -1;
    int column = -1;
};

// Right playlist sidebar: header ("PLAYLIST", track count, Clear button) plus
// a dense virtual list of play queue entries (position, title, artist, time).
// In full-width mode (Player workspace) it becomes the primary queue table with
// columns #, Title, Artist, Album, Duration and Format.
class PlaylistSidebar {
public:
    static constexpr int kRowLogical = 42;
    static constexpr int kFullRowLogical = 46;
    static constexpr int kHeaderLogical = 52;
    static constexpr int kColumnsLogical = 28;
    static constexpr int kGutterLogical = 12;
    static constexpr int kMinThumbLogical = 28;
    static constexpr int kActionColumnLogical = 88;
    static constexpr int kActionButtonLogical = 32;
    static constexpr int kActionIconLogical = 20;
    static constexpr int kActionGapLogical = 8;
    enum class ActionButton { None, Save, AddToQueue };

    enum FullColumn {
        FCOL_NUMBER = 0,
        FCOL_TITLE,
        FCOL_ARTIST,
        FCOL_ALBUM,
        FCOL_DURATION,
        FCOL_FORMAT,
        FCOL_COUNT
    };

    void set_dpi(int dpi);
    void set_fonts(const UiFonts& fonts); // scales rows/columns/header with the font size
    void set_bounds(const RECT& bounds);
    // Rebuilds automatic album/folder section headers when the queue changes.
    void sync_rows(const QueueRowModel& model, uint64_t revision);
    // Queue context name shown as the header title (empty = generic label).
    void set_queue_title(const std::wstring& title) { queue_title_ = title; }
    void set_full_mode(bool on);
    // Optional secondary header action (e.g. Save Playlist for a YouTube
    // playlist preview), placed left of Clear.
    void set_header_action(const std::wstring& label);
    // Pixel inset reserved at the right of the header row (full mode):
    // room for the main window's Options gear (UI §1/§9).
    void set_header_trailing_reserve(int px);
    int header_height() const { return header_h_; }
    RECT header_action_rect() const { return header_action_rect_; }
    RECT title_rect() const { return title_rect_; }
    RECT subtitle_rect() const { return subtitle_rect_; }
    const std::wstring& subtitle_text() const { return subtitle_text_; }
    // Full-mode column visibility (one bit per FullColumn), driven by the
    // shared visible_columns setting; hidden columns collapse to zero width.
    void set_columns_mask(uint32_t mask);
    uint32_t columns_mask() const { return columns_mask_; }
    void set_sort_state(int column, bool descending);
    void set_drag_state(bool active, int source_row, int drop_index);
    int drop_index_at_y(int y, size_t count) const;
    void set_column_widths(const std::vector<int>& logical_widths);
    const std::vector<int>& column_widths() const { return custom_widths_; }
    int column_resize_target_at(POINT pt) const;
    RECT column_rect(int column) const;
    void begin_column_resize(int column);
    void resize_column_to_px(int column, int pixel_width);
    std::vector<int> auto_fit_widths(const QueueRowModel& model) const;
    bool full_mode() const { return full_mode_; }

    RECT bounds() const { return bounds_; }
    RECT header_rect() const;
    RECT columns_rect() const { return columns_rect_; }
    RECT rows_rect() const;
    RECT full_column_rect(int column) const;
    RECT queue_row_rect(int queue_row) const;
    // Fixed 88px action column before Duration (else Format): save button is
    // the rightmost 32x32 slot (same position for queue and recommended rows),
    // Add-to-Queue sits 8px left of it on recommended rows.
    RECT full_like_rect(int queue_row, const QueueRowModel& model) const;
    RECT like_rect(int queue_row, const QueueRowModel& model) const;
    RECT autoplay_like_rect(int autoplay_index, const QueueRowModel& model) const;
    RECT autoplay_add_rect(int autoplay_index, const QueueRowModel& model) const;
    int like_button_row_at(POINT pt, const QueueRowModel& model, size_t count) const;
    int autoplay_like_button_at(POINT pt, const QueueRowModel& model) const;
    int autoplay_add_button_at(POINT pt, const QueueRowModel& model) const;
    void set_hover_action(ActionButton button, int row, bool autoplay);
    ActionButton hover_action() const { return hover_action_; }
    int hover_action_row() const { return hover_action_row_; }
    bool hover_action_autoplay() const { return hover_action_autoplay_; }
    RECT hover_action_rect(const QueueRowModel& model) const;
    std::wstring hover_action_tooltip(const QueueRowModel& model) const;
    RECT autoplay_switch_rect() const { return autoplay_switch_rect_; }
    RECT autoplay_header_rect() const { return autoplay_header_rect_; }
    RECT clear_rect() const { return clear_rect_; }
    int visible_rows() const;

    // View state.
    int selected() const { return selected_; }
    void set_selected(int row, size_t count, bool ensure_visible = true);
    int hover() const { return hover_; }
    void set_hover(int row);
    int selected_autoplay() const { return selected_autoplay_; }
    void set_selected_autoplay(int index);
    int hover_autoplay() const { return hover_autoplay_; }
    void set_hover_autoplay(int index) { hover_autoplay_ = index; }
    void set_scroll_row(int row, size_t count);
    // Reveals the first "Recommended for you" row for a transport-line click:
    // no scroll when it is already visible; if the current row and the first
    // recommendation fit together, scroll minimally with the current row at
    // the top; otherwise scroll to the recommended header.
    void reveal_autoplay(size_t count, int current_queue_row = -1);
    // First recommended row rect for the current scroll state (empty when the
    // section is absent or the row is not fully visible); used by tests.
    RECT autoplay_row_rect(int index) const;
    int scroll_row() const { return first_row_; }
    void scroll_rows(int delta, size_t count);
    void scroll_to_show(int row, size_t count);
    void reveal_queue_row(int queue_row, size_t count);
    void clamp(size_t count, bool reset_scroll);
    void reset();

    PlaylistHit hit_test(POINT pt, size_t count) const;
    bool need_scrollbar(size_t count) const;
    RECT scrollbar_thumb_rect(size_t count) const;
    int scroll_from_thumb_top(int thumb_top, size_t count) const;
    void set_scrollbar_active(bool hot, bool dragging);

    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
               const QueueRowModel& model, bool clear_hover, bool clear_pressed,
               bool playing = false, int playing_phase = 0, bool action_hover = false,
               bool action_pressed = false, int autoplay_flash_index = -1,
               double autoplay_flash_strength = 0.0) const;

private:
    void relayout();
    struct DisplayRow {
        bool header = false;
        int queue_index = -1;
        int queue_number = 0;   // display position among queue rows (1-based)
        int pending_index = -1; // >= 0: pending-theme row (view only)
        int autoplay_index = -1; // >= 0: autoplay recommendation row
        bool autoplay_header = false; // the "Autoplay · similar to …" section header
        std::wstring label;
    };
    int total_rows(size_t count) const;
    int display_index_for_queue(int queue_row) const;
    int display_index_for_autoplay(int autoplay_index) const;
    RECT display_action_column_rect(int display_row, const QueueRowModel& model) const;
    RECT display_action_button_rect(int display_row, bool add, const QueueRowModel& model) const;
    int row_height_at(int display_row) const;
    int row_top_at(int display_row) const;
    int display_row_at_y(int y, size_t count) const;
    int max_first_row(size_t count) const;
    bool row_fully_visible(int display_row) const;
    RECT compact_like_rect(int queue_row, const QueueRowModel& model) const;
    RECT display_like_rect(int display_row, const QueueRowModel& model) const;
    RECT display_add_rect(int display_row, const QueueRowModel& model) const;

    std::vector<DisplayRow> display_rows_;
    std::vector<int> queue_to_display_;
    uint64_t synced_revision_ = 0;
    size_t synced_count_ = 0;
    size_t synced_pending_count_ = 0;
    size_t synced_autoplay_count_ = 0;
    std::wstring synced_autoplay_seed_;
    bool synced_autoplay_collapsed_ = false;
    bool synced_ = false;
    int selected_autoplay_ = -1;
    int hover_autoplay_ = -1;
    ActionButton hover_action_ = ActionButton::None;
    int hover_action_row_ = -1;
    bool hover_action_autoplay_ = false;
    mutable RECT autoplay_switch_rect_{};
    mutable RECT autoplay_header_rect_{};

    int dpi_ = 96;
    UiFonts fonts_{};
    double font_scale_ = 1.0;
    int autoplay_header_h_ = 0;
    RECT bounds_{};
    RECT clear_rect_{};
    RECT header_action_rect_{};
    mutable RECT title_rect_{};
    mutable RECT subtitle_rect_{};
    mutable std::wstring subtitle_text_;
    std::wstring header_action_label_;
    std::wstring queue_title_;
    RECT columns_rect_{};
    RECT full_cols_[FCOL_COUNT]{};
    bool full_mode_ = false;
    uint32_t columns_mask_ = 0x3Fu; // bits per FullColumn, default all visible
    std::vector<int> custom_widths_; // logical px per FullColumn; empty = default
    int sort_column_ = -1;
    bool sort_desc_ = false;
    bool drag_active_ = false;
    int drag_source_row_ = -1;
    int drag_drop_index_ = -1;
    int trailing_reserve_px_ = 0;
    int row_h_ = 42;
    int header_h_ = 40;
    int columns_h_ = 0;
    int gutter_ = 12;
    int selected_ = -1;
    int hover_ = -1;
    int first_row_ = 0;
    bool scrollbar_hot_ = false;
    bool scrollbar_drag_ = false;
};
