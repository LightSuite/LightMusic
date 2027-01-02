#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include "gfx.h"
#include "playlist_sidebar.h"
#include "tab_memory.h"
#include "settings.h"
#include "source_sidebar.h"
#include "text.h"
#include "theme.h"
#include "track_list.h"
#include "transport.h"
#include "ui_style.h"

class App;

// Songbird / classic iTunes style window shell: custom-drawn toolbar, source
// sidebar, library track table, right playlist sidebar, pane header and bottom
// transport bar. Owns the input interaction state; App owns the data and
// performs commands.
class MainWindow {
public:
    // Runtime class name: the DEV build registers a distinct class so it
    // can coexist with the installed app (single-instance lookup by class).
    static const wchar_t* class_name();
    // "LightMusic v<version>" plus " (DEV)" in dev mode.
    static std::wstring window_title();
    static constexpr int kLogicalDefaultWidth = kWindowDefaultWidth;
    static constexpr int kLogicalDefaultHeight = kWindowDefaultHeight;
    static constexpr int kLogicalMinWidth = 960;
    static constexpr int kLogicalMinHeight = 520;
    // Player (now playing + queue) workspace window minimum.
    static constexpr int kLogicalPlayerMinWidth = 640;
    static constexpr int kLogicalPlayerMinHeight = 420;

    static constexpr int kSidebarDefaultLogical = kSidebarWidthDefault;
    static constexpr int kSidebarMinLogical = kSidebarWidthMin;
    static constexpr int kSidebarMaxLogical = kSidebarWidthMax;
    static constexpr int kPlaylistDefaultLogical = kPlaylistWidthDefault;
    static constexpr int kPlaylistMinLogical = kPlaylistWidthMin;
    static constexpr int kPlaylistMaxLogical = kPlaylistWidthMax;
    // Keep the library/explorer table readable: sidebars yield before the
    // main pane drops below this width (160 + 200 + 600 = 960 min window).
    static constexpr int kMainMinLogical = 600;
    // Custom caption metrics (logical px, DPI-scaled only, independent of UI zoom).
    static constexpr int kCaptionLogicalHeight = 36;
    static constexpr int kCaptionButtonLogicalWidth = 46;
    static constexpr int kCaptionIconLogical = 20;
    static constexpr int kCaptionIconLeftLogical = 16;
    static constexpr int kCaptionIconTitleGapLogical = 10;
    static constexpr int kCaptionTitleRightGapLogical = 8;
    static constexpr int kCaptionResizeLogical = 6;

    void create(App* app, HINSTANCE instance);
    void destroy();
    HWND hwnd() const { return hwnd_; }
    bool is_visible() const;
    bool is_foreground_active() const;
    void show(bool maximized = false);
    void hide();
    // Drops the window DIB, text caches and decoded thumbnails when hidden or
    // minimized so background playback does not keep UI memory resident.
    void release_transient_caches();
    RECT window_rect() const;

    // Notifications from App.
    void on_view_changed(bool keep_selection_by_path, bool reset_scroll);
    // App-wide view history (back/forward never touches playback).
    bool can_go_back() const { return history_index_ > 0; }
    bool can_go_forward() const
    {
        return history_index_ >= 0 &&
               history_index_ + 1 < static_cast<int>(history_.size());
    }
    bool go_history(int direction);
    void on_queue_changed();
    void play_selected();
    void reveal_playlist_track(int queue_row);
    // Breadcrumb reveals: expand the sidebar path to the current view.
    void reveal_youtube_favs_path(int playlist_index);
    void reveal_radio_favs();
    void reveal_radio_group(const std::wstring& category_id);
    void reveal_queue_origin();
    // "Go to <origin>" menu action (UI §5): navigate the main pane to the
    // loaded queue's origin view and reveal/select the current track.
    bool go_to_playing_origin();
    // Currently playing track/station, or null when stopped with no queue.
    const Track* current_playback_track() const;
    // Liked-chip action for the current track/station (Player chip and tray
    // panel share this path): adds to the source default list when not
    // liked, otherwise opens the playlist picker above the chip anchor.
    void toggle_current_liked(POINT screen_chip_anchor);
    void on_playback_changed();
    void on_roots_changed();
    void on_saved_playlists_changed();
    void on_columns_changed();
    void on_sort_mode_changed();
    void on_playlist_sidebar_changed();
    void on_player_mode_changed();
    void invalidate_all();
    void invalidate_transport();
    void show_volume_indicator();
    void invalidate_transport_progress();
    void invalidate_toolbar(bool relayout = true);
    void invalidate_caption();
    void invalidate_header();
    void apply_themed_icons(const Theme& theme);
    // Re-sends the current window/class icons (after an explorer restart).
    void reassert_window_icon();
    // Theme-recoloured icon for the tray (biggest themed size; the shell
    // scales it down). Null until apply_themed_icons has run.
    HICON tray_icon() const { return themed_icon_big_ ? themed_icon_big_ : themed_icon_small_; }
    const UiFonts& fonts() const { return fonts_; }
    int dpi() const { return ui_dpi(); }
    void on_font_scale_changed();
    void reload_settings_layout();
    void sync_timer_interval();

private:
    enum ControlId {
        ID_NONE = 0,
        ID_ADD_FOLDER,
        ID_RESCAN,
        ID_SEARCH_CLEAR,
        ID_CHIP,
        ID_CLEAR_PLAYLIST,
        ID_SAVE_YOUTUBE_PREVIEW,
        ID_EMPTY_ACTION,
        ID_SPLITTER,
        ID_SPLITTER_RIGHT,
        ID_TOGGLE_LIBRARY,
        ID_TOGGLE_EXPLORER,
        ID_TOGGLE_PLAYER,
        ID_OPTIONS,
        ID_HEADER_ACTION1,
        ID_HEADER_ACTION2,
        ID_YOUTUBE_SONGS,
        ID_YOUTUBE_PLAYLISTS,
        ID_YOUTUBE_KIND,
        ID_SEARCH_GO,
        ID_SEARCH_REFRESH,
        ID_BACK,
        ID_FORWARD
    };

    struct CrumbRect {
        size_t index = 0;
        std::wstring text;
        RECT rect{};
        bool current = false;
    };

    enum DragMode {
        DRAG_NONE,
        DRAG_SPLITTER,
        DRAG_SPLITTER_RIGHT,
        DRAG_SEEK,
        DRAG_VOLUME,
        DRAG_LIST_THUMB,
        DRAG_LIST_HSCROLL,
        DRAG_LIST_MIDDLE,
        DRAG_PLAYLIST_THUMB,
        DRAG_SIDEBAR_THUMB,
        DRAG_LIST_COLUMN,
        DRAG_PLAYLIST_COLUMN,
        DRAG_PLAYLIST_ROW,
        DRAG_SIDEBAR_PLAYLIST,
        DRAG_SIDEBAR_FOLDER
    };

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT msg, WPARAM wparam, LPARAM lparam);

    // Effective UI DPI: resolution-adaptive scale for geometry/fonts/children;
    // dpi_ stays the real monitor DPI for native frame metrics. 0 keeps the
    // explicit harness/fallback dpi_ baseline.
    int ui_dpi() const { return ui_dpi_ > 0 ? ui_dpi_ : dpi_; }
    int s(int logical) const { return MulDiv(logical, ui_dpi(), 96); }
    void sync_ui_scale(const RECT* suggested, bool recenter);
    void recreate_fonts();
    void destroy_fonts();
    void layout();
    void sync_track_list_autoplay();
    void init_artwork_ready_callback();
    void paint(HDC target, int width, int height, const RECT& dirty);
    void paint_caption(Canvas& canvas, const Theme& theme);
    void paint_toolbar(Canvas& canvas, const Theme& theme);
    void paint_options_gear(Canvas& canvas, const Theme& theme) const;
    int caption_button_at(POINT pt) const;
    void paint_pane_header(Canvas& canvas, const Theme& theme);
    void paint_mode_toggle(Canvas& canvas, const Theme& theme) const;
    void paint_youtube_toggle(Canvas& canvas, const Theme& theme) const;
    void paint_player_pane(Canvas& canvas, const Theme& theme);
    void layout_player_pane();
    void ensure_mode_min_size();
    void layout_pane_header();
    void layout_header_actions();
    void paint_header_actions(Canvas& canvas, const Theme& theme) const;
    void refresh_header_actions();
    std::vector<TrackListSection> current_track_sections() const;
    void paint_empty_action(Canvas& canvas, const Theme& theme) const;
    TrackListEmptyState compute_empty_state() const;
    std::wstring explorer_count_text() const;
    // (count/subtitle text, scanning/searching text) for the pane header.
    std::pair<std::wstring, std::wstring> pane_header_meta_texts() const;
    bool show_empty_action() const;
    bool playlist_visible() const;
    void sync_sidebar();
    bool sidebar_playlist_protected(bool youtube, size_t index) const;
    // Single sidebar -> main -> playback dispatch path for every tab.
    // Row kinds: A playable collection, B content-only, C expand/collapse
    // group, D station.
    enum class SidebarRowKind { None, Playable, ContentOnly, Group, Station };
    SidebarRowKind classify_sidebar_row(const SidebarHit& hit) const;
    void activate_sidebar_row(const SidebarHit& hit, bool double_click);
    void open_sidebar_row(const SidebarHit& hit);
    void play_sidebar_row_all(const SidebarHit& hit);
    void toggle_sidebar_group(const SidebarHit& hit);
    void expand_collapse_sidebar_row(const SidebarHit& hit, bool expand);
    void clear_sidebar_playlist_selection();
    // MUSIC FOLDERS multi-selection (hold-drag / Ctrl / Shift) for batch
    // Play / Add to Queue from the folder context menu.
    std::wstring sidebar_folder_path(const SidebarHit& hit) const;
    void clear_sidebar_folder_selection();
    // Batch-selection base: the current multi-selection, or — when none
    // exists yet — the single open folder, so the first Ctrl+click / Ctrl
    // drag ADDS to what the user already has selected instead of replacing
    // it with a one-item set.
    std::vector<std::wstring> sidebar_folder_seed() const;
    void toggle_sidebar_folder(const std::wstring& path);
    void select_sidebar_folder_range(const std::wstring& anchor,
                                       const std::wstring& target, bool additive,
                                       const std::vector<std::wstring>& base);
    std::vector<std::wstring> selected_sidebar_folder_paths() const;
    std::vector<Track> tracks_for_sidebar_folders(
        const std::vector<std::wstring>& folders) const;
    bool delete_sidebar_playlist_selection();
    void confirm_delete_sidebar_playlists(bool youtube, const std::vector<size_t>& indices);
    void show_sidebar_playlist_multi_menu(POINT screen_pt, bool youtube,
                                          const std::vector<size_t>& indices);
    SidebarSelection current_sidebar_selection() const;
    SidebarSelection current_playing_source() const;
    const std::wstring& search_box_text() const;
    bool fixed_columns_view() const;
    int crumb_at_point(POINT pt) const;

    int control_at(POINT pt) const;
    void invalidate_for_control(int id);
    void invalidate_list();
    void invalidate_playlist();
    void activate_control(int id);
    void activate_transport(TransportControl control, POINT pt);
    void perform_upnext_reveal();
    bool consume_upnext_pending_click(ULONGLONG now);
    void on_mouse_down(POINT pt);
    void on_middle_down(POINT pt);
    void cancel_list_autoscroll();
    void on_mouse_dblclk(POINT pt);
    void on_mouse_move(POINT pt);
    void on_mouse_up(POINT pt);
    void on_mouse_leave();
    void on_rbutton_up(POINT pt);
    void on_wheel(POINT screen_pt, int delta);
    void on_key_down(WPARAM vk);
    void on_char(WPARAM ch);
    void on_filter_edited();
    void on_drop(HDROP drop);
    void on_dpi_changed(int dpi, const RECT* suggested);
    void update_hover(POINT pt);
    void update_song_tooltip_target(POINT pt);
    void hide_song_tooltip();
    void clear_song_tooltip();
    void tick_song_tooltip(ULONGLONG now);
    void ensure_mouse_tracking();
    void reset_interaction_state(unsigned flags);
    void set_search_focus(bool focused);
    RECT search_text_rect() const;
    int search_caret_at(POINT pt) const;
    bool search_selection(int& lo, int& hi) const; // [lo,hi) range, false if collapsed
    const wchar_t* cursor_for_point(POINT pt) const;

    // Track list selection and marquee.
    void select_row(int row, bool ensure_visible);
    void move_selection(int delta, bool extend);
    void select_to(int row, bool extend);
    void seek_by(double delta_seconds);
    void capture_selection_paths();
    std::vector<Track> selected_visible_tracks() const;
    void begin_list_press(POINT pt, int row);
    void update_marquee(POINT pt);
    void finish_list_press(POINT pt);
    void cancel_list_press();
    RECT marquee_rect_for(POINT pt, const RECT& rows) const;

    // Playlist sidebar.
    void playlist_move_selection(int delta);
    void playlist_remove_selected();

    // Context menus.
    void show_track_menu(POINT screen_pt, int row);
    void show_now_playing_menu(POINT screen_pt);
    void show_radio_row_menu(POINT screen_pt, int row);
    void show_explorer_folder_menu(POINT screen_pt, int row);
    void show_playlist_menu(POINT screen_pt, int row);
    void show_autoplay_menu(POINT screen_pt, int row);
    void show_column_menu(POINT screen_pt);
    void show_playlist_column_menu(POINT screen_pt);
    void show_sidebar_menu(POINT screen_pt, const SidebarHit& hit);
    void show_recent_search_menu(POINT screen_pt, int source, size_t index);
    void show_smart_group_menu(POINT screen_pt, SmartGroupKind kind,
                               const std::wstring& name, const std::wstring& artist);
    void show_playlists_header_menu(POINT screen_pt);
    void show_youtube_column_menu(POINT screen_pt);
    void show_radio_column_menu(POINT screen_pt);
    void show_saved_playlist_row_menu(POINT screen_pt, int index);
    void show_youtube_playlist_menu(POINT screen_pt, int index);
    void open_playlist_picker(const Track& track, POINT screen_anchor,
                              bool open_above_right = false);
    // Applies an "Add to playlist" picker result: Done selections, or the
    // picker's New playlist row (prompt + create + add the track).
    void apply_playlist_picker_result(const Track& track, bool youtube, bool create_new,
                                      const std::vector<int>& selected_ids);
    void prompt_new_saved_playlist();
    void prompt_rename_saved_playlist(int index);
    void prompt_add_user_radio();
    void prompt_add_youtube_playlist();
    void show_youtube_add_menu(POINT screen_pt);
    int prompt_create_saved_playlist();
    int prompt_create_youtube_playlist();

    App* app_ = nullptr;
    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    int dpi_ = 96;
    int ui_dpi_ = 0;
    HMONITOR last_monitor_ = nullptr;
    bool adjusting_window_ = false;
    int client_w_ = 0;
    int client_h_ = 0;
    int sidebar_w_logical_ = kSidebarDefaultLogical;
    int playlist_w_logical_ = kPlaylistDefaultLogical;
    UiFonts fonts_;
    UiFont caption_font_;
    HICON app_icon_ = nullptr;
    HICON themed_icon_small_ = nullptr;
    HICON themed_icon_big_ = nullptr;
    COLORREF toolbar_icon_accent_ = 0;
    int toolbar_icon_px_ = 0;
    bool toolbar_icon_dark_ = false;
    int themed_small_px_ = 0;
    int themed_big_px_ = 0;

    TrackList track_list_;
    SourceSidebar sidebar_;
    PlaylistSidebar playlist_;
    Transport transport_;

    RECT rc_caption_{};
    RECT rc_caption_icon_{};
    RECT rc_caption_title_{};
    RECT rc_caption_mode_{};
    RECT rc_caption_min_{};
    RECT rc_caption_max_{};
    RECT rc_caption_close_{};
    RECT rc_toolbar_{};
    RECT rc_btn_add_{};
    RECT rc_btn_rescan_{};
    RECT rc_search_{};
    RECT rc_search_clear_{};
    RECT rc_search_go_{}; // in-field magnifier button (right end, all views)
    RECT rc_search_divider_{}; // 1px separator between YouTube selector and text
    RECT rc_chip_{};
    std::wstring chip_text_; // caption chip label chosen by layout() (full or short)
    RECT rc_options_{};
    RECT rc_sidebar_{};
    RECT rc_splitter_{};
    RECT rc_pane_{};
    RECT rc_pane_header_{};
    RECT rc_now_playing_{};
    RECT rc_player_art_{};
    RECT rc_player_title_{};
    RECT rc_player_meta_{};
    RECT rc_player_liked_{};
    RECT rc_playlist_{};
    RECT rc_playlist_splitter_{};
    RECT rc_transport_{};
    RECT rc_empty_action_{};
    RECT rc_toggle_{};
    RECT rc_toggle_library_{};
    RECT rc_toggle_explorer_{};
    RECT rc_yt_toggle_{};
    RECT rc_yt_songs_{};
    RECT rc_yt_playlists_{};
    RECT rc_back_{};
    RECT rc_forward_{};
    RECT rc_header_crumbs_{};
    RECT rc_header_action1_{};
    RECT rc_header_action2_{};
    RECT rc_header_refresh_{}; // results-header refresh button (online search views)
    std::wstring header_action1_label_;
    std::wstring header_action2_label_;
    RECT rc_header_count_{};
    RECT rc_header_scan_{};
    std::wstring header_count_text_;
    std::wstring header_scan_text_;
    RECT rc_crumb_ellipsis_{};
    std::vector<CrumbRect> crumbs_;

    int hover_id_ = ID_NONE;
    int pressed_id_ = ID_NONE;
    int caption_hover_ = 0;   // 1 minimize, 2 maximize/restore, 3 close
    int caption_pressed_ = 0;
    int hover_crumb_ = -1;
    TransportControl hover_transport_ = TransportControl::None;
    TransportControl pressed_transport_ = TransportControl::None;
    SidebarHit hover_sidebar_;
    // Per-tab main-list scroll/selection memory (Local/Radio/YouTube),
    // restored when returning to a tab.
    struct TabUiMemory {
        int first_row = -1;
        std::vector<int> selected;
        int focus = -1;
        int anchor = -1;
    };
    TabUiMemory tab_ui_[3];
    struct HistoryEntry {
        TabViewMemory view;
        TabUiMemory ui;
    };
    void rewrite_history_playlist_key(const std::wstring& old_name,
                                      const std::wstring& new_name);
    std::vector<HistoryEntry> history_;
    int history_index_ = -1;
    bool history_suppressed_ = false;
    bool queue_all_youtube_ = false; // Format column hidden in the queue
    POINT hover_pt_{};
    int hover_row_ = -1;
    int hover_autoplay_row_ = -1;
    std::wstring tooltip_key_;
    std::wstring tooltip_text_;
    POINT tooltip_anchor_pt_{};
    POINT tooltip_cursor_pt_{};
    ULONGLONG tooltip_show_at_ms_ = 0;
    ULONGLONG tooltip_hide_at_ms_ = 0;
    bool tooltip_visible_ = false;
    bool tooltip_has_target_ = false;
    bool hover_autoplay_header_ = false;
    bool hover_autoplay_like_ = false;
    int hover_header_col_ = -1;
    int hover_playlist_row_ = -1;
    bool scrollbar_hot_ = false;
    bool hscroll_hot_ = false;
    bool playlist_scrollbar_hot_ = false;
    bool sidebar_scrollbar_hot_ = false;
    int painted_current_row_ = -1;
    bool painted_playing_ = false;
    int last_sidebar_tab_ = -1;
    bool has_last_sidebar_tab_ = false;
    int playing_phase_ = 0;
    int autoplay_flash_index_ = -1;
    ULONGLONG autoplay_flash_until_ms_ = 0;
    ULONGLONG upnext_click_deadline_ms_ = 0;
    double seek_drag_fraction_ = -1.0; // seek bar preview (drag + post-commit hold)
    double seek_preview_duration_ = 0.0; // duration at commit; mismatch clears preview
    ULONGLONG seek_preview_deadline_ms_ = 0; // failsafe: drop preview after this tick
    bool search_focused_ = false;
    int search_anchor_ = -1; // selection anchor index; -1 = collapsed at caret
    int search_caret_ = 0; // active caret index (UTF-16 units) into search_box_text()
    bool search_caret_visible_ = true; // caret blink phase (reset on typing/click)
    ULONGLONG search_caret_blink_deadline_ms_ = 0;
    bool search_select_dragging_ = false; // mouse held down inside the search box
    bool playlist_active_ = false;
    bool player_stacked_ = false; // Player workspace stacks now-playing above the queue
    mutable CoverArt player_art_;
    bool mouse_tracking_ = false;
    DragMode drag_ = DRAG_NONE;
    unsigned mouse_button_state_ = 0;
    int drag_start_x_ = 0;
    int drag_start_y_ = 0;
    int drag_column_ = -1;
    int drag_column_start_px_ = 0;
    bool playlist_drag_started_ = false;
    bool playlist_drag_autoplay_ = false; // drag source is an autoplay row
    int playlist_drop_index_ = -1;
    bool sidebar_playlist_drag_started_ = false;
    bool sidebar_playlist_drag_youtube_ = false;
    int sidebar_playlist_drag_from_ = -1;
    int sidebar_playlist_drag_drop_ = -1;
    int active_radio_station_ = -1; // sidebar station row last opened
    bool sidebar_key_active_ = false; // keyboard acts on the last sidebar row
    SidebarHit sidebar_key_hit_;
    bool sidebar_playlist_anchor_valid_ = false;
    bool sidebar_playlist_anchor_youtube_ = false;
    size_t sidebar_playlist_anchor_index_ = 0;
    // MUSIC FOLDERS hold-drag selection press state (plain click still
    // activates the folder view on mouse-up; crossing the drag threshold
    // turns the press into a contiguous multi-selection instead).
    bool sidebar_folder_drag_started_ = false;
    bool sidebar_folder_press_ctrl_ = false;
    SidebarHit sidebar_folder_press_hit_;
    std::wstring sidebar_folder_press_path_;
    std::wstring sidebar_folder_anchor_path_;
    std::vector<std::wstring> sidebar_folder_pre_drag_;
    int sidebar_start_logical_ = kSidebarDefaultLogical;
    int playlist_start_logical_ = kPlaylistDefaultLogical;
    int drag_grab_offset_ = 0;
    int drag_middle_scroll_x_ = 0;
    bool autoscroll_held_ = false;
    int autoscroll_cur_x_ = 0;
    int autoscroll_cur_y_ = 0;
    double autoscroll_rows_acc_ = 0.0;
    double autoscroll_x_acc_ = 0.0;
    uint64_t autoscroll_last_qpc_ = 0;

    // Left-button press/marquee state over the track list rows.
    bool list_pressed_ = false;
    bool marquee_active_ = false;
    int list_press_row_ = -1;
    POINT list_press_pt_{};
    bool press_ctrl_ = false;
    bool press_shift_ = false;
    std::vector<int> pre_drag_rows_;

    // Selection preserved by path across view refresh/sort/rescan.
    std::vector<std::wstring> selected_paths_;
    // Cache for current_track_sections(): rebuilding it iterates every row
    // with allocations, and layout() runs per splitter/resize step.
    mutable std::vector<TrackListSection> sections_cache_;
    mutable uint64_t sections_cache_stamp_ = 0;
    mutable bool sections_cache_valid_ = false;
    std::wstring focus_path_;

    // Volume percentage indicator timeout (GetTickCount64 deadline).
    uint64_t volume_indicator_until_ms_ = 0;
    uint64_t last_splitter_layout_ms_ = 0; // coalesces splitter-drag relayouts
    uint64_t last_resize_paint_ms_ = 0;    // coalesces WM_SIZE repaints during window-edge drags
    int timer_interval_ms_ = 100;
    int scan_tick_ = 0; // advances the indeterminate scanning bar (100 ms timer)
};
