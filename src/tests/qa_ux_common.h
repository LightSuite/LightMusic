// Windowless UX flow QA (tests executable only): shared fixtures/helpers.
// Drives the real MainWindow/App handlers with fake in-memory state. No window
// is created, App::init is never called, the player worker is neutralized so no
// decoder/network open can start, and nothing touches %APPDATA% live data
// (DEV mode is set first). PNG per step goes to out_dir.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>

#define private public
#include "app.h"
#undef private

#include "platform/util.h"
#include "playlist_prompt.h"
#include "render_guard.h"
#include "themed_menu.h"
#include "tray_panel.h"

// Test-only ODR-compatible view of Player::Impl (same prefix as
// render_main_window.cpp: enough to neutralize the worker and poke state).
struct Player::Impl {
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread worker_;
    std::thread async_thread_;
    bool quit_ = false;
    PlayerState state_ = PlayerState::Stopped;
    double position_ = 0.0;
    double duration_ = 0.0;
};

namespace qaux {

extern int g_failures;
extern int g_section_pass[5];
extern int g_section_fail[5];

std::string to_utf8(const std::wstring& w);
void qc(const std::string& step, bool cond, const std::string& detail);

// ---------------------------------------------------------------------------
// PNG writer + paint assertion (same shape as render_main_window.cpp)
// ---------------------------------------------------------------------------

bool qa_paint_current(MainWindow& mw, const std::wstring& path);
// Paints the current window state into an off-screen DIB (no window) and
// measures `area`: `ink` = pixels differing from the local background sampled
// 3px left of the area at its vertical center; `accent` = pixels close to the
// theme accent color (the EQ-bars marker). Used for negative paint assertions
// (right-edge zone has no accent ink while the leading slot has the bars and
// the label still rasterizes).
struct QaRectStats {
    int ink = -1;
    int accent = -1;
};
QaRectStats qa_rect_stats(MainWindow& mw, const RECT& area, COLORREF accent_color);
int qa_ink_in_rect(MainWindow& mw, const RECT& area);
COLORREF qa_pixel_at(MainWindow& mw, POINT pt);

// ---------------------------------------------------------------------------
// Fake data
// ---------------------------------------------------------------------------

extern const wchar_t* kLongPlaylistName;
extern std::vector<std::wstring> g_fake_cache_files;
void ensure_fake_youtube_file(const std::wstring& id);
void cleanup_fake_youtube_files();
Track fake_track(int n, const wchar_t* title, const wchar_t* artist,
                 const wchar_t* album, const wchar_t* ext, double duration_sec,
                 uint32_t bitrate_kbps, uint64_t file_size);
std::vector<Track> populated_library();
std::vector<Track> long_library();
extern std::wstring g_out_dir;
extern const wchar_t* const kYtA1;
extern const wchar_t* const kYtA2;
extern const wchar_t* const kYtB1;
extern const wchar_t* const kYtB2;
extern const wchar_t* const kYtB3;
extern const wchar_t* const kYtC1;
extern const wchar_t* const kYtC2;
extern const wchar_t* const kYtD1;
extern const wchar_t* const kYtD2;
extern const wchar_t* const kYtS1;
extern const wchar_t* const kYtS2;
extern const wchar_t* const kYtS3;
extern const wchar_t* const kYtR1;
extern const wchar_t* const kYtR2;
extern const wchar_t* const kYtR3;
YouTubeEntry yt_entry(const wchar_t* id, const wchar_t* title, const wchar_t* channel,
                      double dur);
Track yt_track(const wchar_t* id, const wchar_t* title, const wchar_t* channel, double dur,
               const wchar_t* playlist_title = L"");
void ensure_all_fake_youtube_cached();

// ---------------------------------------------------------------------------
// Menu test hook
// ---------------------------------------------------------------------------

extern std::vector<ThemedMenuSpec> g_menu;
extern std::wstring g_pick_text;
extern bool g_pick_active;
extern std::wstring g_prompt_title;
extern std::wstring g_prompt_initial;
extern std::wstring g_prompt_result;
extern std::wstring g_prompt_empty_error;
extern std::wstring g_prompt_duplicate_error;
extern bool g_prompt_accept;
bool prompt_text_test_hook(const std::wstring& title, const std::wstring& label,
                           const std::wstring& initial, std::wstring& out_text,
                           const PromptTextValidator& validate);
int menu_test_hook(const std::vector<ThemedMenuSpec>& specs);
std::string describe_menu(const std::vector<ThemedMenuSpec>& specs);
bool menu_has(const std::vector<ThemedMenuSpec>& specs, const wchar_t* text);
bool menu_no_grey(const std::vector<ThemedMenuSpec>& specs);

// ---------------------------------------------------------------------------
// Fixture with fake App state
// ---------------------------------------------------------------------------

struct Fixture {
    App app;
    MainWindow& mw;
    std::vector<Track> lib;
    bool long_texts = false;

    explicit Fixture(bool use_long = false);
    void paint(const char* step, const wchar_t* suffix);
    void setup_youtube_song_search();
    void setup_youtube_playlist_search();
    std::vector<Track> fake_radio_search_tracks();
    void setup_radio_search();
    void simulate_unsaved_playlist_preview();
    void set_player_state(PlayerState state, double position = 0.0, double duration = 0.0);
    std::vector<std::wstring> queue_paths() const;
    int playlist_index(const wchar_t* name) const;
    int yt_index(const wchar_t* id) const;
};

// ---------------------------------------------------------------------------
// Hit-test / click helpers
// ---------------------------------------------------------------------------

POINT rect_center(const RECT& r);
POINT row_point(MainWindow& mw, int row);
bool hit_is_row(MainWindow& mw, POINT pt, int row, size_t count);
void qa_click(MainWindow& mw, POINT pt, bool ctrl, bool shift);
void qa_dblclick(MainWindow& mw, POINT pt);
void qa_rclick(MainWindow& mw, POINT pt, const wchar_t* pick = nullptr);
POINT find_sidebar(MainWindow& mw, const std::function<bool(const SidebarHit&)>& pred);
bool click_sidebar(MainWindow& mw, const std::function<bool(const SidebarHit&)>& pred);
void expand_recent_section(MainWindow& mw);
POINT find_queue_point(App& app, MainWindow& mw, int row);
const wchar_t* tab_name(SidebarTab tab);
std::string local_track_menu_expected(bool liked, bool play_next, bool in_playlist);
std::string yt_song_menu_expected(bool liked, bool play_next, bool remove_from_playlist);
std::string saved_playlist_menu_expected(bool liked_system);
std::string yt_playlist_menu_expected(int kind);
std::string folder_menu_expected(bool root);
std::string radio_row_menu_expected(bool liked);
int category_for_flat(int flat_index, const RadioCategory*& category_out);
std::string recent_menu_expected(bool radio);
std::string now_playing_local_expected(bool liked, bool can_folder);
std::string now_playing_yt_expected(bool liked);

// Sidebar row type values (SourceSidebar::Row::Type order).
enum SidebarRowTypeInt {
    SR_SectionLibrary = 0,
    SR_AllTracks = 1,
    SR_SmartListRow = 2,
    SR_SectionPlaylists = 3,
    SR_PlaylistsEmpty = 4,
    SR_PlaylistRow = 5,
    SR_SectionFolders = 6,
    SR_RootRow = 7,
    SR_ChildRow = 8,
    SR_SectionMyRadios = 9,
    SR_RadioUser = 10,
    SR_SectionRecent = 11,
    SR_LastSearchRow = 12,
    SR_SectionCountries = 13,
    SR_SectionCategories = 14,
    SR_SectionRadioGroup = 15,
    SR_RadioDefault = 16,
    SR_SectionYouTube = 17,
    SR_YouTubePlaylistRow = 18,
    SR_SectionFavs = 19,
    SR_SectionFavsGroup = 20,
};

int sidebar_origin_click_row(MainWindow& mw, int want_type, size_t playlist = 0,
                             bool check_playlist = false);
bool sidebar_row_is_header(int type_int);
RECT sidebar_old_speaker_rect(MainWindow& mw, int row_index, bool header_row);
RECT sidebar_marker_slot(MainWindow& mw, int row_index);
// Left EQ-bars marker present: accent ink in the leading slot AND no accent
// ink in the old right-edge speaker zone (never overlaps the label).
struct SidebarMarkerProbe {
    bool present = false;
    int slot_accent = -1;
    int right_accent = -1;
};
SidebarMarkerProbe sidebar_marker_probe(MainWindow& mw, int row_index, COLORREF accent);
bool sidebar_marker_absent(MainWindow& mw, int row_index, COLORREF accent);
int sidebar_row_of_type(MainWindow& mw, int type_int, int occurrence = 0);
// F5c: sidebar origin mark state after "Go to song": selection matches the
// expected origin row, the row is fully visible in the sidebar viewport and,
// when the scroll range allows (not clamped at the ends), centered within
// one row height of the viewport center.
struct SidebarMark {
    bool selected = false;
    bool visible = false;
    bool centered = false;
    int row_index = -1;
    int center_delta = -1;
};
SidebarMark sidebar_mark_state(MainWindow& mw, SidebarSelection::Kind kind, size_t playlist = 0,
                               size_t root = 0, size_t child = 0, size_t youtube = 0);
POINT find_playlist_point(App& app, MainWindow& mw, PlaylistHit::Kind kind, int row);
bool click_tab(Fixture& f, int idx);
bool click_crumb(Fixture& f, size_t index, const wchar_t* expected_text = nullptr);
bool crumbs_are(MainWindow& mw, const std::vector<std::wstring>& expected);
void key_with_alt(MainWindow& mw, WPARAM vk);
void key_with_ctrl_shift(MainWindow& mw, WPARAM vk);
bool player_state_is(App& app, PlayerState st);

std::string queue_local_expected(bool liked);
std::string queue_yt_expected(bool liked);
std::string queue_radio_expected(bool liked);

// Area entry points (one per source/area block; full run preserves A..E order).
void run_a_local();
void run_a_radio();
void run_a_youtube();
void run_a_sidebar();
void run_b_local();
void run_b_youtube();
void run_b_radio();
void run_b_restored();
void run_b_chrome();
void test_area_c();
void run_d_menus();
void run_d_goto_song();
void run_d_like_shortcut();
void run_d_saved_playlists();
void test_area_e();

} // namespace qaux
