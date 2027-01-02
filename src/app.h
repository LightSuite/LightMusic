#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "explorer.h"
#include "library.h"
#include "lightapo_bridge.h"
#include "lightlink.h"
#include "main_window.h"
#include "playlist.h"
#include "playlist_store.h"
#include "radio_catalog.h"
#include "player.h"
#include "platform/profile_store.h"
#include "platform/session_store.h"
#include "settings.h"
#include "smart_views.h"
#include "tab_memory.h"
#include "taskbar_buttons.h"
#include "theme.h"
#include "track_list.h"
#include "tray.h"
#include "transport.h"
#include "youtube.h"
#include "youtube_store.h"
#include "youtube_ytdlp.h"

constexpr UINT WM_APP_SCAN_DONE = WM_APP + 2;
constexpr UINT WM_APP_ARTWORK_READY = WM_APP + 3;
constexpr UINT WM_APP_THEME_RECHECK = WM_APP + 4;
constexpr UINT WM_APP_VOLUME_WHEEL = WM_APP + 5;

// Global multimedia-key hotkeys (RegisterHotKey on the main window, work while
// the app is unfocused or hidden in the tray).
constexpr int kHotkeyPlayPause = 0xA301;
constexpr int kHotkeyNext = 0xA302;
constexpr int kHotkeyPrev = 0xA303;

// Single tray click waits for the system double-click time before opening
// the quick panel (double-click opens the main window instead).
constexpr UINT_PTR kTrayClickTimerId = 4;

// COPYDATA magic for file paths forwarded from a second instance (e.g. via
// shell file associations / "Open with" or the Explorer context menu) to the
// running instance. The magic carries the mode: open/play vs enqueue.
inline constexpr UINT_PTR kLightMusicOpenPathsMagic = 0x4C4D4F50;
inline constexpr UINT_PTR kLightMusicEnqueuePathsMagic = 0x4C4D4551;

UINT app_show_main_message();

enum class ViewMode { AllTracks, Folder, SavedPlaylist, SmartArtist, SmartAlbum, SmartGenre, SmartList, CollectionList, Radio, RadioSearch, YouTubePlaylist, YouTubeSearch, Recommended };
enum class YouTubeSearchKind { Songs, Playlists };
enum class PlaylistChoiceSource { Local, YouTube, Radio };

struct PlaylistChoiceEntry {
    int id = 0;
    std::wstring name;
    size_t song_count = 0;
    bool checked = false;
    bool liked = false;
};

struct PlaylistChoiceData {
    PlaylistChoiceSource source = PlaylistChoiceSource::Local;
    std::vector<PlaylistChoiceEntry> entries;
};

inline bool view_mode_is_smart(ViewMode mode)
{
    return mode == ViewMode::SmartArtist || mode == ViewMode::SmartAlbum ||
           mode == ViewMode::SmartGenre;
}

// Views whose main pane is the Explorer folder browser when Explorer mode is on.
inline bool view_mode_allows_explorer(ViewMode mode)
{
    return mode != ViewMode::Radio && mode != ViewMode::RadioSearch && mode != ViewMode::SmartList &&
           mode != ViewMode::CollectionList && mode != ViewMode::YouTubePlaylist &&
           mode != ViewMode::YouTubeSearch && mode != ViewMode::Recommended;
}

enum class DropTargetKind { Queue, Library, SavedPlaylist };

struct DropTarget {
    DropTargetKind kind = DropTargetKind::Queue;
    int saved_playlist = -1;
};

// Shared state between the UI thread and the background session-restore
// worker. The worker never touches App; it fills this struct and sets done
// last under the mutex.
struct SessionRestoreState {
    std::mutex m;
    bool done = false;
    bool applied = false;
    std::vector<Track> items;
    int mapped_current = -1;
    std::wstring restore_path;
    double restore_sec = 0.0;
};

struct TrayPanelState;

// Application controller: owns settings, the library index, the background
// scanner, the playback queue/player, LightAPO status and the tray. The main
// window asks it to perform actions and reads its state when painting.
class App : public TrackRowModel, public QueueRowModel, public ExplorerRowModel,
            public CollectionListRowModel {
public:
    App();
    ~App() override;
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    bool init(HINSTANCE instance, bool start_minimized, bool start_silent = false);
    void shutdown();

    // TrackRowModel: rows of the current main-pane view.
    size_t row_count() const override;
    const Track& row_track(size_t row) const override;
    bool row_is_current(size_t row) const override;
    bool row_is_queue() const override;
    bool row_is_dimmed(size_t row) const override;
    bool row_is_liked(size_t row) const override;
    std::wstring row_artwork_path(size_t row) const override;
    int row_number(size_t row) const override;
    // Trailing "Recommended for you" section on saved collection views.
    bool main_autoplay_section_visible() const;
    size_t autoplay_row_count() const override
    {
        return radio_active_ ? size_t{0} : recommended_.size();
    }
    const Track* autoplay_row_track(size_t row) const override
    {
        return !radio_active_ && row < recommended_.size() ? &recommended_[row] : nullptr;
    }
    bool autoplay_row_is_current(size_t row) const override;
    int autoplay_current_row() const { return autoplay_current_index(); }

    // QueueRowModel: play queue rows shown in the right playlist sidebar.
    size_t queue_size() const override;
    const Track* queue_track(size_t index) const override;
    std::vector<int> queue_playback_order() const override;
    int queue_current_index() const override;
    bool queue_row_is_liked(size_t index) const override;
    size_t pending_queue_size() const override { return pending_theme_queue_.size(); }
    const Track* pending_queue_track(size_t index) const override
    {
        return index < pending_theme_queue_.size() ? &pending_theme_queue_[index]
                                                   : nullptr;
    }

    // Autoplay ("Autoplay · similar to …") recommendations: a separate list
    // below the user's queue, never mixed into PlayQueue. Hidden during radio.
    size_t autoplay_size() const override
    {
        return radio_active_ ? size_t{0} : recommended_.size();
    }
    const Track* autoplay_track(size_t index) const override
    {
        return !radio_active_ && index < recommended_.size() ? &recommended_[index]
                                                             : nullptr;
    }
    bool autoplay_row_is_liked(size_t index) const override;
    std::wstring autoplay_seed_title() const override { return autoplay_seed_title_; }
    bool autoplay_playback_active() const override { return autoplay_playing_; }
    bool autoplay_enabled() const override { return settings_.autoplay_youtube; }
    bool autoplay_collapsed() const override { return settings_.autoplay_collapsed; }

    // ExplorerRowModel: rows of the optional Explorer (folder) view.
    const ExplorerEntry& explorer_entry(size_t row) const override;
    const Track* explorer_track_at(size_t row) const override;
    bool explorer_row_is_current(size_t row) const override;
    bool explorer_top_level() const override;

    // Dedicated Player (now playing + queue) workspace.
    bool player_mode() const { return settings_.player_mode; }
    void set_player_mode(bool on);

    // Explorer (folder) view state.
    bool explorer_mode() const { return settings_.explorer_view; }
    const std::wstring& explorer_root() const { return explorer_root_; }
    const std::wstring& explorer_folder() const { return explorer_folder_; }
    const std::wstring& explorer_root_name() const { return explorer_root_name_; }
    int explorer_sort_column() const { return explorer_sort_column_; }
    bool explorer_sort_desc() const { return explorer_sort_desc_; }
    int radio_sort_column() const { return radio_sort_column_; }
    bool radio_sort_desc() const { return radio_sort_desc_; }
    int youtube_sort_column() const { return youtube_sort_column_; }
    bool youtube_sort_desc() const { return youtube_sort_desc_; }
    const std::vector<ExplorerEntry>& explorer_entries() const { return explorer_entries_; }
    size_t explorer_folder_count() const;
    size_t explorer_file_count() const;
    std::vector<std::wstring> explorer_breadcrumb_segments() const;
    std::wstring explorer_breadcrumb_target(size_t index) const;
    bool explorer_can_go_up() const;
    // Pane-header breadcrumb trail for the current view. In Explorer mode
    // these delegate to the explorer APIs above; otherwise the segments are
    // the navigation path of the active view and opening a non-current
    // segment reuses the existing view navigation entry points.
    std::vector<std::wstring> breadcrumb_segments() const;
    // Current queue track when it belongs to the active YouTube view
    // (search results or playlist): the trailing breadcrumb segment.
    // View-history snapshots (MainWindow owns the stacks).
    TabViewMemory snapshot_current_view() const { return capture_current_view(); }
    bool restore_view_snapshot(const TabViewMemory& memory)
    {
        return restore_view_memory(memory);
    }
    void open_breadcrumb_segment(size_t index);
    std::wstring explorer_root_display_name(size_t root_index) const;

    // Read-only state read by the UI.
    const AppSettings& settings() const { return settings_; }
    const Theme& theme() const { return theme_; }
    ViewMode view_mode() const { return view_mode_; }
    int current_row() const { return current_row_; }
    const std::wstring& filter_text() const { return filter_text_; }
    const std::wstring& view_title() const { return view_title_; }
    // Sidebar-opened main views: loading / error overlay state and Retry.
    bool main_view_loading() const;
    std::wstring main_view_error() const;
    void retry_current_view();
    // A new sidebar row / tab navigation supersedes any deferred play from a
    // previous asynchronously loaded row (last navigation wins).
    void cancel_pending_sidebar_play();
    bool scanning() const { return scan_active_; }
    size_t view_count() const { return displayed_count_; }
    double view_duration_sec() const { return displayed_duration_; }
    size_t library_count() const { return library_.size(); }
    std::shared_ptr<const std::vector<Track>> library_snapshot() const
    {
        return library_.snapshot();
    }
    size_t queue_count() const { return queue_.size(); }
    uint64_t queue_revision() const
    {
        return queue_.revision() + recommended_revision_ * 1000003ULL;
    }
    uint64_t view_revision() const { return view_revision_; }
    bool has_roots() const { return !settings_.library_roots.empty(); }
    const LightApoStatus& lightapo() const { return lightapo_; }
    std::wstring lightapo_chip_text() const;
    bool lightapo_chip_active() const { return lightapo_.installed && lightapo_.eq_enabled; }
    int64_t folder_root_id() const { return source_root_id_; }
    const std::wstring& folder_prefix() const { return source_folder_prefix_; }
    PlayerInfo player_info() const { return player_.info(); }
    PlayerState player_state() const { return player_.info_fast().state; }
    const TransportState& transport_state() const;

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
    void open_radio_all();
    void open_user_radios();
    void open_radio_group(const std::wstring& category_id);
    void open_radio_group_by_index(int group_index);
    void open_radio_group_for_station(int flat_index);
    void play_radio_station_group(int flat_index);
    void play_radio_station_from_sidebar(int flat_index);
    void play_radio_group_by_index(int group_index);
    int random_start_index(int count) const;
    void play_youtube_playlist_from_start(int index);
    bool radio_group_view() const { return !radio_view_group_id_.empty(); }
    // Clears one search-history list (0 = YouTube songs, 1 = YouTube
    // playlists, 2 = radio); persisted immediately.
    void clear_last_searches(int source);
    // Search-history entries (label = renamed text or the query itself).
    std::wstring last_search_label(int source, size_t index) const;
    std::wstring last_search_query(int source, size_t index) const;
    bool rename_last_search(int source, size_t index, const std::wstring& label);
    bool remove_last_search(int source, size_t index);
    // Fresh network search for a history entry (bypasses the result cache).
    void refresh_last_search(int source, size_t index);
    // Play / Add to Queue for a history entry: runs immediately when its
    // results are already in hand, otherwise deferred until the search
    // lands (cancelled when the user plays something else meanwhile).
    void play_last_search(int source, size_t index);
    void queue_last_search(int source, size_t index);
    // Queues a saved YouTube playlist's tracks without opening it.
    void queue_youtube_playlist(int index);
    // Queues a YouTube playlist-search result (saved or preview import).
    void queue_youtube_search_playlist(int row);
    const std::wstring& radio_view_group_name() const { return radio_view_group_name_; }
    bool add_user_radio(const std::wstring& name, const std::wstring& url,
                        std::wstring* error_out = nullptr,
                        const std::wstring& format_hint = std::wstring(),
                        bool open_view = true);
    bool rename_user_radio(const std::wstring& url, const std::wstring& new_name);
    void remove_user_radio(const std::wstring& url);
    void play_radio_station(const Track& station);
    bool radio_active() const { return radio_active_; }
    bool radio_group_queue() const { return radio_group_queue_; }
    const Track* current_radio_track() const { return radio_active_ ? &radio_track_ : nullptr; }
    // Radio directory search (Radio Browser): the search box becomes a station
    // search while a radio view is active.
    bool radio_view_active() const
    {
        return view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch;
    }
    const std::wstring& radio_query() const { return radio_query_; }
    void set_radio_query(std::wstring text) { radio_query_ = std::move(text); }
    bool start_radio_search(const std::wstring& query);
    void open_radio_search();
    // Back from another source tab: re-show the preserved radio search
    // (query/results) instead of a fresh empty one.
    void restore_radio_search();
    // Opens a sidebar last-search entry (source: 0 YouTube songs,
    // 1 YouTube playlists, 2 radio). Instant when its results are still
    // in memory; otherwise re-runs the search.
    void open_last_search(int source, size_t index);
    const std::vector<std::wstring>& last_radio_searches() const
    {
        return settings_.radio_last_searches;
    }
    bool radio_search_has_query() const { return !radio_search_title_.empty(); }
    bool radio_search_running() const { return static_cast<bool>(radio_search_state_); }
    const std::vector<Track>& radio_search_tracks() const { return radio_search_tracks_; }
    bool is_default_radio_url(const std::wstring& url) const;
    const std::vector<Track>& radio_default_tracks() const { return radio_default_tracks_; }
    int radio_default_index_for_url(const std::wstring& url) const;
    void report_status_error(const std::wstring& message);
    bool radio_failed(const std::wstring& url) const;
    bool radio_user_view() const { return radio_view_user_; }
    size_t radio_default_count() const { return radio_default_tracks_.size(); }
    size_t radio_user_count() const { return radio_user_tracks_.size(); }

    // YouTube playlists (imported via yt-dlp, played from the local cache).
    const std::vector<YouTubePlaylist>& youtube_playlists() const { return youtube_playlists_; }
    int active_youtube_playlist() const
    {
        return view_mode_ == ViewMode::YouTubePlaylist ? youtube_playlist_index_ : -1;
    }
    bool add_youtube_playlist(const std::wstring& url, std::wstring* error_out = nullptr,
                              bool open_after = true);
    int youtube_playlist_index_for_url(const std::wstring& url) const;
    bool launch_youtube_import(const std::wstring& url, const std::wstring& playlist_id,
                               int replace_index, bool save = true, bool open_after = true,
                               bool autoplay = false, int playlist_limit = 0,
                               const std::wstring& autoplay_key = std::wstring(),
                               const std::wstring& autoplay_query = std::wstring(),
                               bool autoplay_append = false);
    void refresh_youtube_playlist(int index);
    void open_youtube_playlist(int index);
    void refresh_youtube_home();
    bool youtube_home_has_history() const
    {
        return !settings_.youtube_listen_history.empty() ||
               !settings_.local_listen_history.empty();
    }
    bool youtube_home_loading() const { return youtube_home_view() && youtube_home_fetch_; }
    void maybe_extend_youtube_home();
    void open_youtube_preview_view();
    void remove_youtube_playlist(int index);
    int remove_youtube_playlists(const std::vector<int>& indices);
    bool youtube_preview_active() const { return youtube_preview_; }
    const YouTubePlaylist& youtube_preview_playlist() const { return youtube_preview_playlist_; }
    bool save_youtube_preview();
    bool rename_youtube_playlist(int index, const std::wstring& name);
    std::wstring youtube_playlist_rename_error(int index, const std::wstring& new_name) const;
    int create_youtube_playlist(const std::wstring& name);
    int add_tracks_to_youtube_playlist(int index, const std::vector<Track>& tracks);
    int remove_tracks_from_youtube_playlist(int index,
                                            const std::vector<std::wstring>& paths);
    int ensure_local_liked_playlist();
    int ensure_youtube_liked_playlist();
    int add_tracks_to_liked_songs(const std::vector<Track>& tracks);
    bool toggle_track_liked_songs(const Track& track);
    bool remove_track_from_liked_songs(const Track& track);
    bool is_track_liked(const Track& track) const;
    PlaylistChoiceData playlist_choice_data(const Track& track) const;
    void apply_playlist_choice(const Track& track, const std::vector<int>& selected_ids);
    bool add_radio_to_liked_songs(const Track& station,
                                  std::wstring* error_out = nullptr);
    // Search box state: in YouTube views it searches songs (default) or playlists.
    bool youtube_view_active() const
    {
        return view_mode_ == ViewMode::YouTubePlaylist || view_mode_ == ViewMode::YouTubeSearch ||
               view_mode_ == ViewMode::Recommended;
    }
    const std::wstring& youtube_query() const { return youtube_query_; }
    void set_youtube_query(std::wstring text) { youtube_query_ = std::move(text); }
    YouTubeSearchKind youtube_search_kind() const { return youtube_search_kind_; }
    bool youtube_search_songs() const { return youtube_search_kind_ == YouTubeSearchKind::Songs; }
    void set_youtube_search_kind(YouTubeSearchKind kind);
    bool start_youtube_search(const std::wstring& query);
    const std::vector<std::wstring>& last_youtube_song_searches() const
    {
        return settings_.youtube_last_song_searches;
    }
    const std::vector<std::wstring>& last_youtube_playlist_searches() const
    {
        return settings_.youtube_last_playlist_searches;
    }
    // Index of the active search in its history list, or -1 (sidebar
    // selection highlight for last-search entries).
    int active_last_search_index() const;
    void open_youtube_search();
    // Breadcrumb back from a playlist preview: return to the preserved
    // search (query/kind/results) instead of a fresh empty search.
    void restore_youtube_search();
    // Playlist-search result: open the playlist and play it from the top.
    void play_youtube_search_playlist(int row);
    bool youtube_search_has_query() const { return !youtube_search_title_.empty(); }
    // Endless-scroll paging: reveal the next fetched batch (25) when the
    // last visible row nears the shown bottom, and prefetch one more
    // batch in the background. Called from the UI timer.
    void maybe_extend_search(int last_visible_row);
    bool youtube_search_running() const
    {
        return static_cast<bool>(youtube_search_state_) ||
               static_cast<bool>(youtube_playlist_search_state_);
    }
    void set_visible_columns(uint32_t mask);
    void set_youtube_visible_columns(uint32_t mask);
    void set_youtube_search_visible_columns(uint32_t mask);
    void set_youtube_song_search_visible_columns(uint32_t mask);
    void set_youtube_song_search_column_widths(std::vector<int> widths);
    void set_library_column_widths(std::vector<int> widths);
    void set_explorer_column_widths(std::vector<int> widths);
    void set_playlist_column_widths(std::vector<int> widths);
    void set_youtube_column_widths(std::vector<int> widths);
    void set_youtube_search_column_widths(std::vector<int> widths);
    void set_radio_visible_columns(uint32_t mask);
    void set_radio_column_widths(std::vector<int> widths);
    void set_sidebar_width(int width);
    void set_playlist_sidebar_width(int width);
    void toggle_playlist_sidebar();

    // Explorer (folder) view navigation and sorting.
    void set_explorer_view(bool on);
    void explorer_enter_folder(const std::wstring& full_path);
    void explorer_go_up();
    void explorer_open_root(size_t root_index);
    void explorer_open_breadcrumb_segment(size_t index);
    void explorer_toggle_sort(int column);

    // Playback.
    // Single source of truth for "what plays next": used by the transport
    // up-next line and by Next/natural-end advancement.
    struct NextDecision {
        enum Kind {
            None,
            QueueTrack,
            Recommendation,
            AutoplayTrack,
            LoadingRecommendations
        };
        Kind kind = None;
        const Track* track = nullptr;
    };
    NextDecision decide_next_playback(bool natural_end) const;
    void play_visible_row(int row);
    void play_visible_rows(const std::vector<int>& rows, int current_row);
    bool reuse_existing_playlist_queue(int current_row);
    void explorer_play_row(int row);
    void explorer_play_all(const std::wstring& folder_path);
    void play_tracks(std::vector<Track> items, int current,
                     const TabViewMemory* origin_override = nullptr);
    void play_radio_context(const std::vector<Track>& stations, int current,
                            bool group_queue,
                            const std::wstring& queue_title = std::wstring(),
                            const TabViewMemory* origin_override = nullptr);
    void play_liked_radios();
    const std::wstring& queue_title() const { return queue_title_; }
    void play_radio_queue_current();
    // Starts the pending theme queue (enqueued during radio) as the
    // active queue, clearing radio state. Returns false when empty.
    bool start_pending_theme_queue();
    TabViewMemory capture_current_view() const;
    SidebarSelection derive_origin_selection(const TabViewMemory& memory) const;
    void capture_queue_origin(const TabViewMemory* origin_override = nullptr);
    void apply_restored_origin(const QueueSession& session);
    void clear_pending_theme_queue();
    bool restore_view_memory(const TabViewMemory& memory);
    bool origin_view_resolvable(const TabViewMemory& memory) const;
    void build_collection_entries();
    bool pending_search_settled(int source, const std::wstring& query) const;
    void settle_pending_search_action();
    void play_snapshot_tracks(std::shared_ptr<const std::vector<Track>> snapshot,
                              const std::vector<uint32_t>& indices, int current,
                              const TabViewMemory* origin_override = nullptr);
    void play_queue_row(int row);
    void play_next_track(const Track& track);
    void play_next_tracks(const std::vector<Track>& tracks);
    void add_to_queue(const Track& track);
    void add_to_queue_tracks(const std::vector<Track>& tracks);
    // Library tracks under a folder path (case-insensitive prefix), by path.
    std::vector<Track> tracks_under_folder(const std::wstring& folder) const;
    void add_folder_to_queue(const std::wstring& folder);
    bool add_folder_to_saved_playlist(int index, const std::wstring& folder);
    void remove_queue_row(int row);
    void move_queue_row(int from, int to);
    void sort_playlist_by_column(int column);
    void reset_playlist_order();
    int playlist_sort_column() const { return playlist_sort_column_; }
    bool playlist_sort_descending() const { return playlist_sort_desc_; }
    void reset_view_sort_default();
    void clear_queue();
    // Autoplay recommendations (separate from the user's queue).
    size_t autoplay_count() const { return recommended_.size(); }
    const Track* autoplay_track_at(size_t index) const
    {
        return index < recommended_.size() ? &recommended_[index] : nullptr;
    }
    // Moves one recommendation to the end of the user's queue; returns the
    // new queue index or -1. play_now also jumps playback to it.
    int promote_autoplay_row(int index, bool play_now = false);
    void play_autoplay_row(int index);
    void discard_autoplay_row(int index);
    void set_autoplay_enabled(bool on);
    void set_autoplay_collapsed(bool collapsed);
    void show_queue_sidebar();
    void toggle_play_pause();
    void next_track();
    void prev_track();
    void stop_playback();
    void seek_to(double seconds);
    // Flushes the queue session to disk (used after a seek drag completes).
    void persist_session();
    // Flushes any debounced store writes (profile export/import, options).
    void flush_pending_saves() { flush_youtube_playlists_save(); }
    void set_volume(int volume, bool save);
    // Ctrl+Alt+mouse-wheel global volume shortcut: positive delta raises,
    // negative lowers; saves settings and shows the transport indicator.
    void adjust_volume_by_wheel_delta(int wheel_delta);
    void toggle_mute();
    void toggle_shuffle();
    void cycle_repeat();
    void toggle_log_volume();
    void toggle_replaygain();

    // Saved playlists.
    const std::vector<SavedPlaylist>& saved_playlists() const { return saved_playlists_; }
    int active_saved_playlist() const
    {
        return view_mode_ == ViewMode::SavedPlaylist ? saved_playlist_index_ : -1;
    }
    // Creates an empty playlist with a unique name; returns its index or -1.
    int create_saved_playlist(const std::wstring& name);
    void move_saved_playlist(int from, int to);
    void move_youtube_playlist(int from, int to);
    void import_saved_playlist_dialog();
    void export_saved_playlist_dialog(int index);
    void export_current_playlist_dialog();
    // Empty when new_name is a valid rename (non-empty, not a duplicate of
    // another saved playlist); otherwise the user-facing error message.
    std::wstring saved_playlist_rename_error(int index, const std::wstring& new_name) const;
    bool rename_saved_playlist(int index, const std::wstring& new_name);
    // Copies tracks into "Copy of <name>" (uniquified); returns new index or -1.
    int duplicate_saved_playlist(int index);
    bool delete_saved_playlist(int index);
    int delete_saved_playlists(const std::vector<int>& indices);
    int saved_playlist_sort_column(int index) const;
    bool saved_playlist_sort_descending(int index) const;
    int active_saved_playlist_sort_column() const;
    bool active_saved_playlist_sort_descending() const;
    // Appends tracks in order, skipping paths already in the playlist.
    // Returns the number of tracks added.
    int add_tracks_to_saved_playlist(int index, const std::vector<Track>& tracks);
    int remove_tracks_from_saved_playlist(int index, const std::vector<std::wstring>& paths);
    // Removes matching paths from the playlist shown in the main pane.
    // Returns the number of entries removed.
    int remove_tracks_from_current_playlist(const std::vector<std::wstring>& paths);
    void play_saved_playlist(int index);
    void open_saved_playlist(int index);
    // Replaces the queue with the audio files under a folder and plays them.
    void play_folder(const std::wstring& folder);

    // Smart views (Artists / Albums / Genres). Groups are cached per kind and
    // rebuilt lazily after the library changes.
    const std::vector<SmartGroup>& smart_groups(SmartGroupKind kind);
    SmartGroupKind smart_view_kind() const { return smart_kind_; }
    const std::wstring& smart_view_name() const { return smart_name_; }
    const std::wstring& smart_view_artist() const { return smart_artist_; }
    void open_smart_group(SmartGroupKind kind, const std::wstring& name,
                          const std::wstring& artist);
    // Main-pane group list (one row per smart group of the kind).
    void open_smart_list(SmartGroupKind kind);
    // Per-tab view memory + queue origin (0 Local, 1 Radio, 2 YouTube).
    bool has_tab_memory(int tab) const { return tab >= 0 && tab < 3 && tab_memory_valid_[tab]; }
    bool restore_tab_view(int tab);
    bool has_queue_origin() const { return has_queue_origin_; }
    int queue_origin_tab() const
    {
        return has_queue_origin_ ? tab_index_for_kind(queue_origin_view_.kind) : 0;
    }
    SidebarSelection queue_origin_selection() const { return queue_origin_selection_; }
    const std::wstring& queue_origin_title() const { return queue_origin_view_.title; }
    // "Queue · <origin>" while a queue with a known origin is loaded.
    std::wstring queue_header_title() const;
    bool restore_queue_origin_view();
    bool current_belongs_to_recommendations() const;
    const Track* current_playback_track() const { return active_playback_track(); }
    // Opens the transient main-pane "Recommended for you" view: the currently
    // playing song followed by the remaining autoplay recommendations.
    void open_recommended_view();
    // "Go to <origin>" (UI §5): the loaded queue's origin view, when it can
    // be restored offline and the queue has a current track. The label is
    // always "Go to song" (single label for every origin source);
    // nullptr = the menu item is hidden (no resolvable origin).
    bool can_go_to_playing_origin() const;
    const wchar_t* go_to_playing_origin_label() const;
    bool queue_origin_view_is_current() const;
    const SmartGroup& smart_list_group(size_t row) const;
    // Collection lists (breadcrumb section children in main).
    void open_collection_list(CollectionKind kind, int param = -1);
    CollectionKind collection_kind() const { return collection_kind_; }
    void activate_list_row(size_t row);
    void play_list_row(size_t row);
    size_t list_count() const override { return list_entries_.size(); }
    const CollectionEntry& list_entry(size_t row) const override;
    std::wstring list_header() const override;
    void open_track_album(const Track& track);
    void open_track_artist(const Track& track);
    bool can_open_track_folder(const std::wstring& file_path) const;
    void open_track_folder(const std::wstring& file_path);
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
    // Explorer restarted (TaskbarCreated): re-init the taskbar thumb buttons.
    void on_taskbar_recreated();
    void on_files_dropped(const DropTarget& target,
                          const std::vector<std::wstring>& folders,
                          const std::vector<std::wstring>& files);
    // Plays files/folders handed over from the command line or a second
    // instance (shell associations): folders expand recursively.
    void open_external_paths(const std::vector<std::wstring>& paths);
    void enqueue_external_paths(const std::vector<std::wstring>& paths);
    void reveal_in_explorer(const std::wstring& path);
    void copy_to_clipboard(const std::wstring& text);
    void open_lightapo();

    // Lifecycle and messages.
    void on_timer();
    void on_tray_message(WPARAM wparam, LPARAM lparam);
    void on_tray_click_timer();
    void on_close_requested();
    void on_main_destroyed();
    void on_system_theme_changed();
    void on_taskbar_created();
    void show_options_dialog();
    void apply_staged_profile(const ProfileImportRequest& request);
    void lose_library_after_profile_import();
    void restore_profile_session_after_import();
    void finish_profile_import_summary();
    void start_playlist_load_thread();
    // Pushes volume curve/fade/ReplayGain settings into the player.
    void apply_audio_settings();
    void update_tray_icon();
    void on_window_moved_or_resized();
    void save_window_state();
    void show_main();
    void request_quit();
    void on_taskbar_command(int id);

private:
    struct ViewStateSpec {
        ViewMode mode = ViewMode::AllTracks;
        std::wstring title;
        int64_t source_root_id = -1;
        std::wstring source_folder_prefix;
        int saved_playlist_index = -1;
        SmartGroupKind smart_kind = SmartGroupKind::Artist;
        std::wstring smart_name;
        std::wstring smart_artist;
        int collection_kind = 0;
        int collection_param = -1;
        std::vector<Track> playlist_tracks;
        bool load_playlist_tracks = false;
        bool reset_library_view = true;
        bool reset_explorer_view = true;
    };
    void switch_view(ViewStateSpec spec);
    void build_radio_catalog_tracks();
    void rebuild_user_radio_tracks();
    void mark_radio_failed(const std::wstring& url);
    void clear_radio_failed(const std::wstring& url);
    void recompute_view();
    const std::vector<Track>& active_tracks() const;
    std::shared_ptr<const std::vector<Track>> active_snapshot() const;
    void rebuild_transport_strings(const Track& track, const PlayerFastInfo& fast) const;
    void sort_saved_playlists();
    int find_saved_playlist(const std::wstring& name) const;
    std::wstring active_saved_playlist_name() const;
    void recompute_explorer_entries();
    void sort_explorer_entries();
    void reset_explorer_location();
    std::wstring folder_view_root_path() const;
    std::wstring folder_breadcrumb_target(size_t index) const;
    void invalidate_smart_groups();
    void ensure_smart_groups(SmartGroupKind kind);
    void rebuild_smart_library();
    std::wstring smart_view_title() const;
    void update_current_row();
    void after_queue_changed();
    bool play_current(bool from_error_skip = false);
    void skip_after_error(const std::wstring& error);
    std::wstring resolved_play_path(const Track& track) const;
    void cancel_pending_playback();
    void save_session_now();
    void ensure_youtube_library(int index);
    void start_youtube_download(const std::wstring& video_id);
    void drain_youtube_downloads();
    void start_youtube_stream(const std::wstring& video_id);
    void drain_youtube_streams();
    void drain_youtube_imports();
    void drain_youtube_home();
    int ensure_youtube_home_playlist();
    void record_youtube_listened(const std::wstring& video_id, const std::wstring& artist,
                                 const std::wstring& title);
    void record_local_listened(const Track& track);
    void maybe_start_youtube_home_refresh(bool force = false);
    bool youtube_home_view() const;
    int youtube_home_index() const;
    bool queue_origin_is_youtube_home() const;
    struct PlaybackHistoryEntry {
        Track track;
        bool radio = false;
    };
    void record_play_history(const Track& track, bool radio);
    void persist_play_history();
    void restore_play_history_from_settings();
    std::vector<PlaybackHistoryEntry> play_history_; // oldest first; back = current
    bool suppress_play_history_ = false;
    void maybe_start_autoplay_prefetch(bool force = false, bool append = false);
    void clear_autoplay_recommendations();
    void refresh_recommended_view();
    void record_autoplay_played(const std::wstring& video_id);
    void drain_youtube_search();
    void drain_radio_search();
    std::wstring radio_artwork_key(const Track& track) const;
    std::wstring track_artwork_path(const Track& track) const;
    void preload_next();
    void maybe_prefetch_next_youtube();
    const Track* next_queue_track() const;
    void advance_and_play(bool natural_end);
    void save_settings_now();
    // Debounced persistence for like/add/remove bursts on the YouTube store.
    void schedule_youtube_playlists_save();
    void flush_youtube_playlists_save();
    bool youtube_playlists_save_pending_ = false;
    uint64_t youtube_playlists_save_due_ms_ = 0;
    float replaygain_linear_gain(const Track& track);
    void apply_tray_visibility();
    void start_scan_worker();
    void scan_worker(uint64_t generation, std::vector<std::wstring> roots,
                     std::vector<std::wstring> imported,
                     std::shared_ptr<const std::vector<Track>> snapshot, int cue_mode);
    void stop_scan_thread();
    void abandon_session_restore();
    void refresh_lightapo(bool force);
    void poll_lightlink_commands(uint64_t now_ms);
    void publish_lightlink_state(uint64_t now_ms);
    void handle_lightlink_command(const char* cmd, const char* arg);
    static void lightlink_command_callback(const char* cmd, const char* arg, void* user);
    void update_taskbar_buttons(bool force = false);
    void show_tray_menu();
    void show_quick_panel();
    TrayPanelState tray_panel_state() const;
    int find_root_for_path(const std::wstring& path) const;
    bool add_root_internal(const std::wstring& path);
    bool is_imported_file_path(const std::wstring& path) const;
    void append_tracks_to_queue(std::vector<Track> tracks);
    void show_drop_status(const std::wstring& message);
    void clear_playlist_order_backup();

    HINSTANCE instance_ = nullptr;
    MainWindow main_window_;
    Tray tray_;
    TaskbarButtons taskbar_buttons_;
    Theme theme_;
    AppSettings settings_;
    Library library_;
    PlayQueue queue_;
    int playlist_sort_column_ = -1; // -1 = natural queue order
    bool playlist_sort_desc_ = false;
    bool has_playlist_order_backup_ = false;
    std::vector<Track> playlist_order_backup_;
    std::wstring playlist_order_current_path_;
    Player player_;
    LightApoStatus lightapo_;

    ViewMode view_mode_ = ViewMode::AllTracks;
    std::wstring filter_text_;
    std::vector<Track> radio_default_tracks_;
    std::vector<Track> radio_user_tracks_;
    bool radio_view_user_ = false;
    std::wstring radio_view_group_id_;
    std::wstring radio_view_group_name_;
    std::vector<Track> radio_group_tracks_;
    bool radio_active_ = false;
    bool radio_group_queue_ = false; // queue is a station list (group context)
    // Theme tracks enqueued while radio sounds: they wait here (the
    // radio keeps playing) until Next starts them as the queue.
    std::vector<Track> pending_theme_queue_;
    // Deferred Play/Add-to-Queue for a recent search still loading.
    enum class PendingSearchAction { None, Play, Queue };
    PendingSearchAction pending_search_action_ = PendingSearchAction::None;
    int pending_search_source_ = -1;
    std::wstring pending_search_query_;
    uint64_t pending_search_generation_ = 0;
    uint64_t user_play_generation_ = 0; // bumped by explicit play choices
    std::wstring queue_title_; // queue context name shown as playlist header
    Track radio_track_;
    std::unordered_set<std::wstring> radio_failed_urls_;
    // Liked-membership caches for is_track_liked (called per visible row per
    // repaint). Rebuilt when liked_stamp() changes; the stamp hashes sizes
    // and paths of the liked collections, so any mutation invalidates it.
    mutable std::unordered_set<std::wstring> liked_path_keys_;
    mutable std::unordered_set<std::wstring> liked_radio_keys_;
    mutable std::unordered_set<std::wstring> liked_youtube_ids_;
    mutable uint64_t liked_cache_stamp_ = 0;
    mutable bool liked_cache_built_ = false;
    std::vector<YouTubePlaylist> youtube_playlists_;
    int youtube_playlist_index_ = -1;
    bool youtube_preview_ = false;
    bool youtube_pending_play_ = false; // play first track when the preview import lands
    bool youtube_pending_queue_ = false; // queue preview-import tracks when it lands
    std::wstring youtube_pending_play_url_;
    std::wstring youtube_pending_queue_url_;
    uint64_t youtube_pending_generation_ = 0;
    std::wstring autoplay_pending_for_; // video id with an RD mix fetch in flight
    std::wstring autoplay_pending_title_; // seed track title for the in-flight fetch
    std::wstring autoplay_failed_for_; // video id whose last RD fetch failed/was dismissed
    bool autoplay_waiting_ = false; // natural queue end reached, waiting for that fetch
    uint64_t autoplay_generation_ = 0; // user_play_generation_ when the wait began
    // Autoplay recommendations, kept apart from PlayQueue (the user's queue).
    std::vector<Track> recommended_;
    std::vector<Track> recommended_view_tracks_;
    std::wstring autoplay_current_path_;
    bool autoplay_playing_ = false; // playing the recommendation feed, queue untouched
    int autoplay_current_index() const;
    int autoplay_index_for_path(const std::wstring& path) const;
    const Track* active_playback_track() const;
    void leave_autoplay_playback();
    std::wstring autoplay_seed_title_; // track the current recommendations came from
    std::deque<std::wstring> autoplay_played_; // last 50 played YouTube ids (FIFO)
    std::deque<std::wstring> autoplay_discarded_; // discarded ids this session (FIFO, max 200)
    uint64_t recommended_revision_ = 0; // bumped on every recommended_ change
    YouTubePlaylist youtube_preview_playlist_;
    Library youtube_library_;
    struct YouTubePendingImport {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        bool save = true;
        bool open_after = true;
        bool autoplay = false; // RD mix continuation, never saved/opened as a playlist
        bool autoplay_append = false; // append to the existing feed at the end
        int autoplay_after_index = -1; // feed row current when extension requested
        std::wstring autoplay_for; // video id the mix was requested for
        std::wstring autoplay_key; // seed key (video id or "local:<fold(query)>")
        std::wstring autoplay_query; // local seed "artist title" resolved via search
        int autoplay_seed_year = 0; // seed release year from YouTube Music metadata
        std::wstring autoplay_seed_title; // title of the seed track at fetch time
        std::wstring url; // imported playlist URL (pending preview match)
        int replace_index = -1;
        std::wstring id;
        YouTubePlaylist playlist;
        std::wstring error;
    };
    std::vector<std::shared_ptr<YouTubePendingImport>> youtube_imports_;
    struct YouTubeHomeFetch {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        bool append = false; // extend an existing For you list instead of rebuilding
        std::wstring seed;
        std::vector<YouTubeEntry> entries;
    };
    std::shared_ptr<YouTubeHomeFetch> youtube_home_fetch_;
    std::wstring youtube_home_error_;
    bool youtube_home_startup_done_ = false;
    bool youtube_home_exhausted_ = false;
    struct YouTubeDownloadState {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        bool has_gain = false;
        double gain_db = 0.0;
        std::wstring id;
        std::wstring file_path;
        std::wstring error;
    };
    std::unordered_map<std::wstring, std::shared_ptr<YouTubeDownloadState>> youtube_downloads_;
    // Direct stream URL resolution for progressive playback of uncached
    // tracks while the cache download runs in the background.
    struct YouTubeStreamState {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        std::wstring id;
        YoutubeStreamInfo info;
        std::wstring error;
    };
    std::unordered_map<std::wstring, std::shared_ptr<YouTubeStreamState>> youtube_streams_;
    // Next-track prefetch: at most one resolve/download target at a time;
    // the resolved stream info is kept briefly so pressing Next opens fast.
    struct PrefetchedStreamInfo {
        std::wstring id;
        YoutubeStreamInfo info;
        uint64_t resolved_at_ms = 0;
    };
    PrefetchedStreamInfo prefetched_stream_;
    std::wstring prefetch_target_id_;
    std::wstring prefetch_resolve_pending_id_;
    std::wstring prefetch_download_attempted_id_;
    std::wstring youtube_query_;
    YouTubeSearchKind youtube_search_kind_ = YouTubeSearchKind::Songs;
    std::wstring youtube_search_title_;
    std::vector<Track> youtube_search_tracks_;
    struct YouTubePendingSearch {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        YouTubeSearchKind kind = YouTubeSearchKind::Songs;
        std::wstring query;
        std::vector<Track> results;
        std::wstring error;
        int end_index = 0; // page fetches only: prefix length requested
        bool had_token = false; // page fetch was issued with a continuation token
        std::wstring continuation; // direct-search token for the next page
    };
    std::shared_ptr<YouTubePendingSearch> youtube_search_state_;
    // Simultaneous songs+playlists search: the inactive kind's results are
    // cached per query so switching the Songs|Playlists toggle is instant
    // without re-querying.
    std::shared_ptr<YouTubePendingSearch> youtube_playlist_search_state_;
    // Endless-scroll paging for search results: 25 rows shown at a time;
    // scrolling near the bottom reveals the next already-fetched batch
    // instantly and prefetches one more batch in the background.
    std::shared_ptr<YouTubePendingSearch> youtube_page_state_;
    std::wstring youtube_continuation_[2]; // direct-search tokens by kind
    bool youtube_has_more_[2] = { true, true }; // by kind (Songs=0, Playlists=1)
    size_t youtube_search_shown_ = 25;
    std::vector<Track> youtube_song_search_cache_;
    std::vector<Track> youtube_playlist_search_cache_;
    std::wstring youtube_song_search_cache_query_;
    std::wstring youtube_playlist_search_cache_query_;
    // Per-query result caches backing sidebar last-search entries: clicking
    // one reopens its results instantly (no network); typing the same query
    // in the search box always runs a fresh search instead. Front = newest,
    // capped at kLastSearchLimit entries per list.
    using SearchResultCache = std::vector<std::pair<std::wstring, std::vector<Track>>>;
    SearchResultCache youtube_song_result_cache_;
    SearchResultCache youtube_playlist_result_cache_;
    SearchResultCache radio_result_cache_;
    bool launch_youtube_search_kind(YouTubeSearchKind kind, const std::wstring& query);
    void drain_one_youtube_search(std::shared_ptr<YouTubePendingSearch>& slot);
    void launch_youtube_page(YouTubeSearchKind kind);
    void drain_youtube_page();
    void launch_radio_page();
    void drain_radio_page();
    std::wstring radio_query_;
    std::wstring radio_search_title_;
    std::vector<Track> radio_search_tracks_;
    struct RadioPendingSearch {
        std::mutex mutex;
        bool done = false;
        bool ok = false;
        std::wstring query;
        std::vector<Track> results;
        std::wstring error;
    };
    std::shared_ptr<RadioPendingSearch> radio_search_state_;
    std::shared_ptr<RadioPendingSearch> radio_page_state_;
    std::wstring youtube_search_error_;
    std::wstring radio_search_error_;
    int youtube_playlist_error_index_ = -1;
    std::wstring youtube_playlist_error_;
    bool current_youtube_search_pending() const;
    bool current_radio_search_pending() const;
    void play_settled_last_search(int source, const std::wstring& query);
    bool radio_has_more_ = true;
    size_t radio_search_shown_ = 25;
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
    std::vector<SmartGroup> smart_list_groups_; // rows of the SmartList view
    CollectionKind collection_kind_ = CollectionKind::FavGroups;
    int collection_param_ = -1;
    std::vector<CollectionEntry> list_entries_; // SmartList/CollectionList rows
    TabViewMemory tab_memory_[3];
    bool tab_memory_valid_[3] = { false, false, false };
    TabViewMemory queue_origin_view_;
    TabViewMemory pending_origin_view_;
    SidebarSelection queue_origin_selection_;
    bool has_queue_origin_ = false;
    std::vector<SmartGroup> smart_artists_;
    std::vector<SmartGroup> smart_albums_;
    std::vector<SmartGroup> smart_genres_;
    bool smart_artists_dirty_ = true;
    bool smart_albums_dirty_ = true;
    bool smart_genres_dirty_ = true;
    std::vector<uint32_t> visible_;
    uint64_t view_revision_ = 0; // bumped by recompute_view on every visible rebuild
    int current_row_ = -1;
    size_t displayed_count_ = 0;
    double displayed_duration_ = 0.0;

    // Explorer (folder) view state (independent from library sort settings).
    std::wstring explorer_root_;
    std::wstring explorer_folder_;
    std::wstring explorer_root_name_;
    int explorer_sort_column_ = 1; // Library TrackListColumn index (1 = Title)
    bool explorer_sort_desc_ = false;
    int radio_sort_column_ = 0; // 0 Station, 4 Format
    bool radio_sort_desc_ = false;
    int youtube_sort_column_ = -1; // -1 = playlist order
    bool youtube_sort_desc_ = false;
    std::vector<ExplorerEntry> explorer_entries_;

    std::thread scan_thread_;
    std::atomic<bool> scan_cancel_{ false };
    bool scan_active_ = false;
    bool scan_pending_ = false;
    uint64_t scan_generation_ = 0;
    std::atomic<uint64_t> scan_done_generation_{ 0 };
    std::vector<Track> scan_output_;
    std::shared_ptr<SessionRestoreState> session_restore_state_;
    std::thread session_restore_thread_;

    uint64_t last_lightapo_poll_ms_ = 0;
    uint64_t last_lightlink_poll_ms_ = 0;
    uint64_t last_lightlink_publish_ms_ = 0;
    // Last published LightLink state signature + heartbeat: rebuild/serialize
    // the state only when something actually changed (or every 5 s).
    std::wstring lightlink_publish_key_;
    uint64_t lightlink_publish_heartbeat_ms_ = 0;
    bool lightlink_ready_ = false;
    bool silent_ = false; // --silent startup: no window, no tray until show_main
    uint64_t last_session_save_ms_ = 0;
    uint64_t last_taskbar_init_ms_ = 0;
    std::unordered_map<std::wstring, double> rg_analysis_cache_; // path -> gain dB (on-the-fly)
    // On-the-fly ReplayGain analysis runs on a detached worker; state is
    // shared so detached workers never touch App after destruction.
    struct RgAnalysisState {
        std::mutex mutex;
        std::unordered_set<std::wstring> pending;
        std::vector<std::pair<std::wstring, double>> results;
    };
    std::shared_ptr<RgAnalysisState> rg_analysis_state_;
    void drain_replaygain_results();
    // Background startup playlist load (tag inspection per entry is disk I/O).
    struct PlaylistLoadState {
        std::mutex mutex;
        bool done = false;
        std::vector<SavedPlaylist> playlists;
    };
    std::shared_ptr<PlaylistLoadState> playlist_load_state_;
    void drain_playlist_load();
    // Background track resolution for drag & drop and shell "open with".
    struct PendingTrackImport {
        std::mutex mutex;
        bool done = false;
        std::vector<Track> tracks;
        int action = 0; // 0 play, 1 append to queue, 2 append to saved playlist
        int saved_playlist = -1;
    };
    std::vector<std::shared_ptr<PendingTrackImport>> pending_imports_;
    void drain_pending_imports();
    void start_track_import(int action, int saved_playlist,
                            const std::vector<std::wstring>& paths);
    std::wstring restore_position_path_;
    double restore_position_sec_ = 0.0;
    // The one in-flight play request and, once opened, the stream it plays.
    // A new request replaces the whole struct, so no stale flags, counters
    // or cancelled-work markers can leak from a previous track (A->B->A).
    struct PlaySession {
        bool active = false;      // an async open is pending
        bool is_radio = false;
        bool is_youtube = false;  // pending on resolve/download
        bool is_stream = false;   // pending open is a stream URL
        std::wstring video_id;    // YouTube id (pending or playing stream)
        std::wstring expect_path; // path handed to the player async open
        std::wstring restore_path;
        double restore_sec = 0.0;
        double resume_sec = 0.0; // start position for a (re)opened stream
        int resolve_retries = 0;
        int restart_count = 0;
        int download_retries = 0;
        // Opened stream transport; empty when not streaming.
        std::wstring stream_url;
        std::wstring stream_ua;
        double stream_duration = 0.0;
        std::wstring stream_source_address; // egress the URL is bound to
        std::wstring stream_proxy_url;
    };
    PlaySession session_;
    // Video IDs this run already learned are dead (unavailable/private/
    // deleted): replaying them would only burn resolve attempts.
    std::unordered_set<std::wstring> dead_youtube_ids_;
    size_t error_skip_streak_ = 0;
    int volume_before_mute_ = kVolumeDefault;
    std::wstring status_error_;
    std::wstring status_note_;
    std::wstring last_player_error_;
    uint64_t last_player_error_seq_ = 0;

    // Cached transport strings (volatile fields are refreshed on every read).
    mutable TransportState cached_transport_;
    mutable const Track* cached_transport_track_ = nullptr;
    mutable bool cached_transport_has_strings_ = false;
    mutable uint64_t cached_transport_revision_ = 0;
    mutable uint64_t cached_transport_media_seq_ = 0;

    uint64_t last_tray_dblclick_tick_ = 0;
    bool profile_import_summary_pending_ = false;
    bool profile_import_session_pending_ = false;
    bool profile_reload_playlists_on_scan_ = false;
    ProfileApplyResult profile_import_result_;
    int last_scan_ms_ = 0;
    int last_scan_tracks_ = 0;
    uint64_t heap_trim_due_ms_ = 0;
    uint64_t background_trim_due_ms_ = 0;
    uint64_t last_seen_media_seq_ = 0;
    PlayerState last_seen_player_state_ = PlayerState::Stopped;
    bool was_active_ = false;
    bool quitting_ = false;
    bool window_destroyed_ = false;
    bool initialized_ = false;
};
