#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Shared persisted UI defaults/bounds (single source for settings, UI and core).
inline constexpr int kZoomMinPercent = 90;
inline constexpr int kZoomMaxPercent = 110;
inline constexpr int kZoomDefaultPercent = 100;
inline constexpr int kZoomStepPercent = 5;
inline constexpr int kVolumeDefault = 80;
inline constexpr int kVolumeStep = 5;
inline constexpr int kWheelDelta = 120;

inline int volume_after_wheel_delta(int volume, int wheel_delta)
{
    if (wheel_delta == 0)
        return volume;
    int steps = wheel_delta / kWheelDelta;
    if (steps == 0)
        steps = wheel_delta > 0 ? 1 : -1;
    const int next = volume + steps * kVolumeStep;
    return next < 0 ? 0 : (next > 100 ? 100 : next);
}
inline constexpr int kWindowDefaultWidth = 1120;
inline constexpr int kWindowDefaultHeight = 720;
inline constexpr int kSortColumnMin = 0;
inline constexpr int kSortColumnMax = 5;
inline constexpr uint32_t kVisibleColumnsAllowed = 0x1FFu;
inline constexpr uint32_t kVisibleColumnsDefault = 0x1FBu; // # Title Album Duration Format Bitrate Size Path
inline constexpr uint32_t kYouTubeColumnsAllowed = 0x1Fu;
inline constexpr uint32_t kYouTubeColumnsDefault = 0x1Bu; // # Title Playlist Duration
inline constexpr uint32_t kYouTubeSearchColumnsAllowed = 0x107u;
inline constexpr uint32_t kYouTubeSearchColumnsDefault = 0x103u; // # Playlist Link
inline constexpr uint32_t kYouTubeSongSearchColumnsAllowed = 0x17u;
inline constexpr uint32_t kYouTubeSongSearchColumnsDefault = 0x13u; // # Title Duration
inline constexpr uint32_t kRadioColumnsDefault = 0x23u;          // # Station Format
inline constexpr uint32_t kRadioColumnsAllowed = 0x2Fu;          // # Station Tags Country Format
inline constexpr int kSidebarWidthDefault = 300;
inline constexpr int kSidebarWidthMin = 300;
inline constexpr int kSidebarWidthMax = 440;
inline constexpr int kPlaylistWidthDefault = 300;
inline constexpr int kPlaylistWidthMin = 300;
inline constexpr int kPlaylistWidthMax = 520;

struct UserRadio {
    std::wstring name;
    std::wstring url;
    std::wstring format; // mp3, aac, aacp
    std::wstring favicon;  // station logo URL (http/https), empty when none
    std::wstring homepage; // station website (http/https), logo fallback source
};

// Persisted sort state of one saved playlist view, keyed by playlist name.
struct SavedPlaylistSort {
    std::wstring name;
    int column = 0;
    bool descending = false;
};

inline constexpr int kRecommendSubgenreDefaultPct = 70;

struct AppSettings {
    bool close_to_tray = true;
    int volume = kVolumeDefault; // 0..100
    bool shuffle = false;
    int repeat_mode = 0; // 0 off, 1 all, 2 one
    int sort_column = 0; // 0 title, 1 artist, 2 album, 3 duration, 4 format, 5 path
    bool sort_descending = false;
    int window_x = -32000; // -32000 = let Windows place it
    int window_y = -32000;
    int window_w = kWindowDefaultWidth;
    int window_h = kWindowDefaultHeight;
    bool window_maximized = false;
    bool playlist_sidebar = true; // right Playlist sidebar visible
    int sidebar_width = kSidebarWidthDefault;           // left source sidebar (logical px)
    int playlist_sidebar_width = kPlaylistWidthDefault; // right playlist sidebar (logical px)
    bool sort_numbered_first = true; // numbered folders/files before unnumbered specials
    bool explorer_view = false; // optional Explorer (folder) view; default standard library
    bool player_mode = false; // dedicated now-playing + queue workspace
    uint32_t visible_columns = kVisibleColumnsDefault; // bitmask of TrackListColumn (bits 0..8), default all
    uint32_t youtube_visible_columns = kYouTubeColumnsDefault;
    uint32_t youtube_search_visible_columns = kYouTubeSearchColumnsDefault;
    uint32_t youtube_song_search_visible_columns = kYouTubeSongSearchColumnsDefault;
    uint32_t radio_visible_columns = kRadioColumnsDefault;
    int theme_mode = 0; // 0 system, 1 light, 2 dark
    bool autoplay_youtube = false; // continue with the YouTube RD mix at queue end
    bool autoplay_collapsed = false; // "Recommended for you" queue section collapsed
    bool recommend_custom_balance = false; // false = default era-aware selector
    int recommend_subgenre_pct = kRecommendSubgenreDefaultPct; // custom 0..100 subgenre weight
    bool tray_enabled = true; // systray icon shown
    bool tray_quick_panel = true; // single tray click opens the quick panel
    bool shortcut_start_menu = true; // Start Menu shortcut created
    bool shortcut_desktop = true;    // Desktop shortcut created
    bool log_volume = false; // logarithmic volume curve
    bool fade_enabled = false; // fade between tracks
    int fade_seconds = 3; // 0..30
    int zoom_percent = kZoomDefaultPercent; // UI zoom level, 90..110% (100 = default baseline)
    int layout_version = 0; // 2 = Spotify-style two-line Title cell (migrated on load)
    // ReplayGain normalization (AIMP-style): tag gain wins when enabled and
    // present, on-the-fly analysis otherwise, default gain as last resort.
    bool replaygain_enabled = false;
    double replaygain_default_db = 0.0;
    bool replaygain_analyse_on_fly = false;
    double replaygain_preamp_analyse_db = 0.0;
    bool replaygain_use_tags = true;
    double replaygain_preamp_tags_db = 0.0;
    bool replaygain_album_source = false; // false = track/file gain
    // Per-column logical widths (empty = default flexible layout).
    std::vector<int> library_column_widths;  // TrackListColumn order
    std::vector<int> explorer_column_widths; // Explorer column order
    std::vector<int> playlist_column_widths; // PlaylistSidebar::FullColumn order
    std::vector<int> youtube_column_widths;             // YouTube playlist TrackListColumn order
    std::vector<int> youtube_search_column_widths;      // YouTube playlist search TrackListColumn order
    std::vector<int> youtube_song_search_column_widths; // YouTube song search TrackListColumn order
    std::vector<int> radio_column_widths;          // Radio / RadioSearch TrackListColumn order
    std::vector<std::wstring> library_roots;
    std::vector<std::wstring> imported_files; // loose files added to the library via drag-drop
    std::vector<std::wstring> saved_playlist_order; // user drag order of local saved playlists
    std::vector<SavedPlaylistSort> saved_playlist_sorts; // per-playlist view sort
    std::vector<UserRadio> user_radios;       // stations added from the Radio section
    // Search history, most recent first, capped at kLastSearchLimit each.
    // YouTube keeps one list per search kind (songs/playlists are separate
    // histories); radio has its own. Local library search has no history.
    std::vector<std::wstring> youtube_last_song_searches;
    std::vector<std::wstring> youtube_last_playlist_searches;
    std::vector<std::wstring> radio_last_searches;
    // Recently played YouTube video ids, newest first ("<videoId>\t<unix ts>").
    // Drives the YouTube Home recommendations.
    std::vector<std::wstring> youtube_listen_history;
    // Recently played local tracks, newest first ("<artist>\t<title>\t<unix ts>").
    // Portable: only tags/text, never file paths or machine-specific data.
    std::vector<std::wstring> local_listen_history;
    // Top history seed the Home playlist was last generated from (empty = never).
    std::wstring youtube_home_seed;
    // Last played tracks (oldest first, encoded by app.cpp) for the media
    // player's source-independent Prev history across sessions.
    std::vector<std::wstring> playback_history;
    // Persisted YouTube egress route cooldowns (platform/youtube_ytdlp).
    std::vector<std::wstring> youtube_egress_state;
    // Cue sheet import during scan: 0 = ignore, 1 = replace covered files
    // with virtual segments (default), 2 = keep files and add segments.
    int cue_import_mode = 1;
};

std::wstring settings_to_ini(const AppSettings& settings);
AppSettings settings_from_ini(const std::wstring& ini_text);

inline constexpr size_t kLastSearchLimit = 10;
inline constexpr size_t kListenHistoryLimit = 30;

// Records a played YouTube video id at the front of the listening history:
// tabs/whitespace stripped, empty ids ignored, duplicate moved to the front
// with a fresh timestamp, capped at kListenHistoryLimit. Optional artist/title
// metadata (new format "<id>\t<ts>\t<artist>\t<title>") drives seed diversity;
// legacy "<id>\t<ts>" entries still parse. Returns true when the history changed.
bool push_youtube_listen_history(std::vector<std::wstring>& list,
                                 const std::wstring& video_id, long long ts,
                                 const std::wstring& artist = std::wstring(),
                                 const std::wstring& title = std::wstring());
// Stored listening-history fields (missing legacy fields are empty/0).
std::wstring youtube_listen_id_of(const std::wstring& entry);
std::wstring youtube_listen_artist_of(const std::wstring& entry);
std::wstring youtube_listen_title_of(const std::wstring& entry);
long long youtube_listen_ts_of(const std::wstring& entry);
// Records a played local track (artist/title tags only) at the front of the
// local listening history, deduped case-insensitively and capped like YouTube.
bool push_local_listen_history(std::vector<std::wstring>& list,
                               const std::wstring& artist, const std::wstring& title,
                               long long ts);
// YouTube search query ("artist title") for a stored local-history entry.
std::wstring local_listen_query_of(const std::wstring& entry);
std::wstring local_listen_artist_of(const std::wstring& entry);
std::wstring local_listen_title_of(const std::wstring& entry);
long long local_listen_ts_of(const std::wstring& entry);

// Records a completed search at the front of a history list: tabs/newlines
// stripped, empty queries ignored, case-insensitive duplicates moved to
// the front (latest casing wins), list capped at kLastSearchLimit. When
// ts > 0 the entry is stamped with it (unix seconds) as a trailing
// tab-separated field; re-pushing a renamed entry keeps its label.
void push_last_search(std::vector<std::wstring>& list, const std::wstring& query,
                      long long ts = 0);
// Unix timestamp stamped on a stored entry, or 0 for legacy entries.
long long last_search_ts_of(const std::wstring& entry);

// One entry of a merged recent-search display list.
struct RecentSearchItem {
    int source = 0; // passed through to the caller (0/1 YouTube kinds, 2 radio)
    size_t index = 0; // index inside that source's history list
    long long ts = 0; // 0 = legacy unstamped entry
};

// Merges two history lists newest-first: stamped entries sorted by ts
// descending (source A wins ties), then legacy unstamped entries in
// stored order (list A first, then list B). Capped at limit.
std::vector<RecentSearchItem> merge_recent_searches(
    const std::vector<std::wstring>& list_a, int source_a,
    const std::vector<std::wstring>& list_b, int source_b, size_t limit);
// Index of query in a history list (case-insensitive trimmed match), or -1.
int find_last_search(const std::vector<std::wstring>& list, const std::wstring& query);
// Stored history entries are the query, or "<label>\t<query>" after a
// rename (legacy plain entries stay valid: label == query). These split
// a stored entry back into display label and searchable query.
std::wstring last_search_query_of(const std::wstring& entry);
std::wstring last_search_label_of(const std::wstring& entry);
// Renames one entry (label == query stores the plain legacy form);
// returns false for an out-of-range index or an empty label.
bool rename_last_search_entry(std::vector<std::wstring>& list, size_t index,
                              const std::wstring& label);
// Removes one entry; returns false for an out-of-range index.
bool remove_last_search_entry(std::vector<std::wstring>& list, size_t index);
