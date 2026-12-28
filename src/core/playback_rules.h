#pragma once

// Pure playback/next decisions, sidebar markers, and surface rules shared by
// App, UI surfaces, and tests. Core-only: no Win32/UI/global state.

#include <cstddef>
#include <string>
#include <vector>

#include "playlist.h"
#include "smart_views.h"
#include "tab_memory.h"
#include "track.h"

// Moved verbatim from ui/source_sidebar.h (same type identity).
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

enum class NextKind { None, QueueTrack, Recommendation, LoadingRecommendations };

struct NextInput {
    bool radio_active = false;
    bool has_current = false;
    bool autoplay_enabled = false;
    bool has_recommendations = false;
    bool current_is_youtube = false;
    bool current_youtube_id_empty = false;
    bool autoplay_fetch_failed_for_current = false;
    int count = 0;
    int current_index = -1;
    RepeatMode repeat = RepeatMode::Off;
    const std::vector<int>* order = nullptr;
};

struct NextDecision {
    NextKind kind = NextKind::None;
    int queue_row = -1;
    bool replay_current = false;
};

NextDecision resolve_next(const NextInput& input, bool natural_end);
int resolve_queue_next_row(const std::vector<int>& order, int current_index, RepeatMode repeat,
                           bool natural_end); // -1 none; RepeatOne -> current
int resolve_queue_prev_row(const std::vector<int>& order, int current_index, RepeatMode repeat);

enum class NextPressAction {
    PendingThemeStart,
    RadioGroupAdvance,
    RadioGroupStopKeepQueue,
    RadioSingleStopClearQueue,
    Advance,
};
NextPressAction resolve_next_press(bool radio_active, bool radio_group_queue,
                                   bool has_pending_theme, bool radio_group_can_advance);

enum class PrevPressAction {
    RadioGroupPrevious,
    RadioSingleStopClearQueue,
    SeekRestart,
    QueuePrevious,
};
PrevPressAction resolve_prev_press(bool radio_active, bool radio_group_queue,
                                   bool player_stopped, double position_sec,
                                   bool queue_has_current);

size_t clamp_radio_current(int current, size_t count);
Track normalize_radio_queue_item(const Track& station, bool group_queue);

bool should_start_autoplay_prefetch(bool enabled, bool radio_active, bool fetch_in_flight,
                                    bool stopped, bool force, RepeatMode repeat,
                                    size_t rec_count, bool has_current, bool current_is_youtube,
                                    bool failed_for_current);
bool should_skip_after_error(size_t error_skip_streak, size_t queue_count);

struct MarkerData {
    bool stopped = false;
    bool radio_active = false;
    bool has_radio = false;
    bool radio_user_match = false;
    bool radio_search_match = false;
    bool radio_default_url = false;
    int radio_default_index = -1;
    SidebarSelection queue_origin;
    bool has_current = false;
    bool youtube_current = false;
    int youtube_playlist_match = -1;
    bool youtube_preview_match = false;
    bool local_root_valid = false;
    size_t local_root = 0;
    int local_child_match = -1;
};
SidebarSelection resolve_playing_marker(const MarkerData& data);
bool recent_search_matches(int source_a, size_t index_a, int source_b, size_t index_b);
bool should_show_queue_origin(bool has_origin, size_t queue_count);
std::wstring resolve_queue_header_title(bool queue_empty, bool has_origin,
                                        const std::wstring& origin_title);

struct OriginData {
    size_t saved_playlist_count = 0;
    size_t youtube_playlist_count = 0;
    size_t radio_group_flat = 0;
    int radio_search_last_index = -1;
    int yt_song_last_index = -1;
    int yt_playlist_last_index = -1;
};
SidebarSelection resolve_origin_selection(const TabViewMemory& memory, const OriginData& data);

enum class TransportInfoSlot { Error, UpNext, StatusNote, LiveBadge, InfoLine };
TransportInfoSlot resolve_transport_info_slot(bool has_error, bool has_up_next, bool has_status,
                                              bool live, bool has_info);
bool up_next_clickable(bool has_up_next, bool has_error);
std::wstring format_up_next_label(bool radio_active, bool has_current, bool youtube_current,
                                  NextKind kind, const std::wstring& queue_title,
                                  const std::wstring& rec_title);

std::wstring resolve_player_origin_line(bool youtube_current, const std::wstring& album,
                                        const std::wstring& origin_title);
enum class TrayChip { Hidden, Paused, Playing };
// Matches PlayerState underlying values (Stopped=0, Playing=1, Paused=2).
TrayChip resolve_tray_chip(int player_state);
std::wstring resolve_tray_origin_text(bool live, bool has_origin,
                                      const std::wstring& origin_title,
                                      const std::wstring& album);
