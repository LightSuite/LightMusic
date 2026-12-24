#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "explorer.h"
#include "library.h"
#include "lightapo_bridge.h"
#include "main_window.h"
#include "playlist.h"
#include "playlist_store.h"
#include "player.h"
#include "settings.h"
#include "smart_views.h"
#include "taskbar_buttons.h"
#include "theme.h"
#include "track_list.h"
#include "tray.h"
#include "transport.h"

constexpr UINT WM_APP_SCAN_DONE = WM_APP + 2;

UINT app_show_main_message();

enum class ViewMode { AllTracks, Folder, SavedPlaylist, SmartArtist, SmartAlbum, SmartGenre };

inline bool view_mode_is_smart(ViewMode mode)
{
    return mode == ViewMode::SmartArtist || mode == ViewMode::SmartAlbum ||
           mode == ViewMode::SmartGenre;
}

enum class DropTargetKind { Queue, Library, SavedPlaylist };

struct DropTarget {
    DropTargetKind kind = DropTargetKind::Queue;
    int saved_playlist = -1;
};

// Application controller: owns settings, the library index, the background
// scanner, the playback queue/player, LightAPO status and the tray. The main
// window asks it to perform actions and reads its state when painting.
class App : public TrackRowModel, public QueueRowModel, public ExplorerRowModel {
public:
    App();
    ~App() override;
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool init(HINSTANCE instance, bool start_minimized);
    void shutdown();

    // TrackRowModel: rows of the current main-pane view.
    size_t row_count() const override;
    const Track& row_track(size_t row) const override;
    bool row_is_current(size_t row) const override;
    bool row_is_queue() const override;
    int row_number(size_t row) const override;

    // QueueRowModel: play queue rows shown in the right playlist sidebar.
    size_t queue_size() const override;
    const Track* queue_track(size_t index) const override;
    int queue_current_index() const override;

    // ExplorerRowModel: rows of the optional Explorer (folder) view.
    const ExplorerEntry& explorer_entry(size_t row) const override;
    const Track* explorer_track_at(size_t row) const override;
    bool explorer_row_is_current(size_t row) const override;
    bool explorer_top_level() const override;

    // Minimal ("Playlist only") mode.
    bool minimal_mode() const { return settings_.minimal_mode; }
    void set_minimal_mode(bool on);

    // Explorer (folder) view state.
    bool explorer_mode() const { return settings_.explorer_view; }
    const std::wstring& explorer_root() const { return explorer_root_; }
    const std::wstring& explorer_folder() const { return explorer_folder_; }
    const std::wstring& explorer_root_name() const { return explorer_root_name_; }
    int explorer_sort_column() const { return explorer_sort_column_; }
    bool explorer_sort_desc() const { return explorer_sort_desc_; }
    const std::vector<ExplorerEntry>& explorer_entries() const { return explorer_entries_; }
    size_t explorer_folder_count() const;
    size_t explorer_file_count() const;
    std::vector<std::wstring> explorer_breadcrumb_segments() const;
    std::wstring explorer_breadcrumb_target(size_t index) const;
    bool explorer_can_go_up() const;
    std::wstring explorer_root_display_name(size_t root_index) const;

    // Read-only state read by the UI.
    const AppSettings& settings() const { return settings_; }
    const Theme& theme() const { return theme_; }
    ViewMode view_mode() const { return view_mode_; }
    const std::wstring& filter_text() const { return filter_text_; }
    const std::wstring& view_title() const { return view_title_; }
    bool scanning() const { return scan_active_; }
    size_t view_count() const { return displayed_count_; }
    double view_duration_sec() const { return displayed_duration_; }
    size_t library_count() const { return library_.size(); }
    size_t queue_count() const { return queue_.size(); }
    bool has_roots() const { return !settings_.library_roots.empty(); }
    const LightApoStatus& lightapo() const { return lightapo_; }
    std::wstring lightapo_chip_text() const;
    bool lightapo_chip_active() const { return lightapo_.installed && lightapo_.eq_enabled; }
    int64_t folder_root_id() const { return source_root_id_; }
    const std::wstring& folder_prefix() const { return source_folder_prefix_; }
    PlayerInfo player_info() const { return player_.info(); }
    TransportState transport_state() const;

    // Selection helpers for the window.
    const Track* visible_track(int row) const;
    std::wstring visible_path(int row) const;
    int find_visible_row_by_path(const std::wstring& path) const;

    // View and sorting.
    void set_view_all();
    void set_view_folder(int64_t root_id, const std::wstring& prefix, const std::wstring& title);
    void set_filter(const std::wstring& text);
    void clear_filter();
    void toggle_sort(int ui_column);
    void set_visible_columns(uint32_t mask);
    void toggle_playlist_sidebar();

    // Explorer (folder) view navigation and sorting.
    void set_explorer_view(bool on);
    void explorer_enter_folder(const std::wstring& full_path);
    void explorer_go_up();
    void explorer_open_root(size_t root_index);
    void explorer_open_breadcrumb_segment(size_t index);
    void explorer_toggle_sort(int column);

    // Playback.
    void play_visible_row(int row);
    void explorer_play_row(int row);
    void explorer_play_all(const std::wstring& folder_path);
    void play_tracks(std::vector<Track> items, int current);
    void play_queue_row(int row);
    void play_next_track(const Track& track);
    void play_next_tracks(const std::vector<Track>& tracks);
    void add_to_queue(const Track& track);
    void add_to_queue_tracks(const std::vector<Track>& tracks);
    void remove_queue_row(int row);
    void clear_queue();
    void toggle_play_pause();
    void next_track();
    void prev_track();
    void stop_playback();
    void seek_to(double seconds);
    void set_volume(int volume, bool save);
    void toggle_mute();
    void toggle_shuffle();
    void cycle_repeat();

    // Saved playlists.
    const std::vector<SavedPlaylist>& saved_playlists() const { return saved_playlists_; }
    int active_saved_playlist() const
    {
        return view_mode_ == ViewMode::SavedPlaylist ? saved_playlist_index_ : -1;
    }
    // Creates an empty playlist with a unique name; returns its index or -1.
    int create_saved_playlist(const std::wstring& name);
    void import_saved_playlist_dialog();
    void export_saved_playlist_dialog(int index);
    void export_current_playlist_dialog();
    bool rename_saved_playlist(int index, const std::wstring& new_name);
    bool delete_saved_playlist(int index);
    // Appends tracks in order, skipping paths already in the playlist.
    // Returns the number of tracks added.
    int add_tracks_to_saved_playlist(int index, const std::vector<Track>& tracks);
    // Removes matching paths from the playlist shown in the main pane.
    // Returns the number of entries removed.
    int remove_tracks_from_current_playlist(const std::vector<std::wstring>& paths);
    void play_saved_playlist(int index);
    void open_saved_playlist(int index);

    // Smart views (Artists / Albums / Genres). Groups are cached per kind and
    // rebuilt lazily after the library changes.
    const std::vector<SmartGroup>& smart_groups(SmartGroupKind kind);
    SmartGroupKind smart_view_kind() const { return smart_kind_; }
    const std::wstring& smart_view_name() const { return smart_name_; }
    const std::wstring& smart_view_artist() const { return smart_artist_; }
    void open_smart_group(SmartGroupKind kind, const std::wstring& name,
                          const std::wstring& artist);
    std::vector<Track> smart_group_tracks(SmartGroupKind kind, const std::wstring& name,
                                          const std::wstring& artist) const;
    void play_smart_group(SmartGroupKind kind, const std::wstring& name,
                          const std::wstring& artist);
    void add_smart_group_to_queue(SmartGroupKind kind, const std::wstring& name,
                                  const std::wstring& artist);

    // Library management.
    void add_folder_dialog();
    void add_root(const std::wstring& path);
    void remove_root(size_t index);
    void rescan();
    void on_scan_done();
    void on_files_dropped(const DropTarget& target,
                          const std::vector<std::wstring>& folders,
                          const std::vector<std::wstring>& files);
    void reveal_in_explorer(const std::wstring& path);
    void copy_to_clipboard(const std::wstring& text);
    void open_lightapo();

    // Lifecycle and messages.
    void on_timer();
    void on_tray_message(WPARAM wparam, LPARAM lparam);
    void on_close_requested();
    void on_main_destroyed();
    void on_system_theme_changed();
    void on_taskbar_created();
    void update_tray_icon();
    void on_window_moved_or_resized();
    void save_window_state();
    void show_main();
    void request_quit();
    void on_taskbar_command(int id);

private:
    void recompute_view();
    const std::vector<Track>& active_tracks() const;
    void sort_saved_playlists();
    int find_saved_playlist(const std::wstring& name) const;
    std::wstring active_saved_playlist_name() const;
    void recompute_explorer_entries();
    void sort_explorer_entries();
    void reset_explorer_location();
    void invalidate_smart_groups();
    void ensure_smart_groups();
    void rebuild_smart_library();
    std::wstring smart_view_title() const;
    void update_current_row();
    void after_queue_changed();
    bool play_current();
    void save_session_now();
    void preload_next();
    const Track* next_queue_track() const;
    void advance_and_play(bool natural_end);
    void save_settings_now();
    void start_scan_worker();
    void scan_worker(uint64_t generation, std::vector<std::wstring> roots,
                     std::vector<std::wstring> imported);
    void stop_scan_thread();
    void refresh_lightapo(bool force);
    void update_taskbar_buttons(bool force = false);
    void show_tray_menu();
    int find_root_for_path(const std::wstring& path) const;
    bool add_root_internal(const std::wstring& path);
    bool is_imported_file_path(const std::wstring& path) const;
    std::vector<Track> resolve_dropped_tracks(const std::vector<std::wstring>& folders,
                                              const std::vector<std::wstring>& files) const;
    void append_tracks_to_queue(std::vector<Track> tracks);
    void show_drop_status(const std::wstring& message);

    HINSTANCE instance_ = nullptr;
    MainWindow main_window_;
    Tray tray_;
    TaskbarButtons taskbar_buttons_;
    Theme theme_;
    AppSettings settings_;
    Library library_;
    std::vector<Track> cached_tracks_; // snapshot used for rescan reuse (worker reads it)
    PlayQueue queue_;
    Player player_;
    LightApoStatus lightapo_;

    ViewMode view_mode_ = ViewMode::AllTracks;
    std::wstring filter_text_;
    int64_t source_root_id_ = -1;
    std::wstring source_folder_prefix_;
    std::wstring view_title_ = L"All Tracks";
    std::vector<SavedPlaylist> saved_playlists_;
    int saved_playlist_index_ = -1;
    Library playlist_library_; // tracks of the saved playlist shown in SavedPlaylist view
    Library smart_library_;    // tracks of the smart group shown in smart views
    SmartGroupKind smart_kind_ = SmartGroupKind::Artist;
    std::wstring smart_name_;
    std::wstring smart_artist_;
    std::vector<SmartGroup> smart_artists_;
    std::vector<SmartGroup> smart_albums_;
    std::vector<SmartGroup> smart_genres_;
    bool smart_groups_dirty_ = true;
    std::vector<uint32_t> visible_;
    int current_row_ = -1;
    size_t displayed_count_ = 0;
    double displayed_duration_ = 0.0;

    // Explorer (folder) view state (independent from library sort settings).
    std::wstring explorer_root_;
    std::wstring explorer_folder_;
    std::wstring explorer_root_name_;
    int explorer_sort_column_ = 0; // 0 Name, 1 Title, 2 Artist, 3 Album, 4 Duration, 5 Format, 6 Bitrate, 7 Size
    bool explorer_sort_desc_ = false;
    std::vector<ExplorerEntry> explorer_entries_;

    std::thread scan_thread_;
    std::atomic<bool> scan_cancel_{ false };
    bool scan_active_ = false;
    bool scan_pending_ = false;
    uint64_t scan_generation_ = 0;
    std::atomic<uint64_t> scan_done_generation_{ 0 };
    std::vector<Track> scan_output_;

    int tick_counter_ = 0;
    int session_save_ticks_ = 0;
    std::wstring restore_position_path_;
    double restore_position_sec_ = 0.0;
    int volume_before_mute_ = 80;
    std::wstring status_error_;
    std::wstring last_player_error_;
    bool was_active_ = false;
    bool quitting_ = false;
    bool window_destroyed_ = false;
    bool initialized_ = false;
};
