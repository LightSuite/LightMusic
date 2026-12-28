#pragma once
#include <functional>
#include <string>
#include "player.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"

// Compact tray quick panel: now playing (art, title, artist, origin, Liked chip,
// seek/LIVE row) + transport + volume + Open LightMusic row. Closed on outside
// click, deactivation, capture loss, Escape or WM_CLOSE.
struct TrayPanelState {
    std::wstring title, artist, origin_text, art_path;
    bool has_track = false, has_origin = false, liked = false, shuffle = false, muted = false;
    bool live = false;
    double position_sec = 0.0, duration_sec = 0.0;
    std::wstring status_label;
    int status_kind = 0; // 0 neutral, 1 playing/active accent, 2 error
    PlayerState player_state = PlayerState::Stopped;
    bool can_play = false, can_prev = false, can_next = false;
    int volume = 80;
};
struct TrayPanelCallbacks {
    std::function<TrayPanelState()> snapshot;
    std::function<void()> toggle_play_pause, next, prev;
    std::function<void(int volume, bool commit)> set_volume;
    std::function<void()> toggle_shuffle, toggle_mute;
    std::function<void(double seconds)> seek_to; // commits once on seek release
};
enum class TrayPanelRow {
    None = 0, Open = 1,
    Liked = 2,      // liked chip clicked; screen anchor returned via out param
    OpenOrigin = 3, // title/origin clicked: open the app at the queue origin
};

// Shows the quick panel anchored bottom-right of the cursor monitor's work area and
// runs a local message loop until dismissed. On TrayPanelRow::Liked,
// *liked_anchor_screen (when given) receives the chip's top-left screen point.
TrayPanelRow show_tray_panel(const Theme& theme, const UiFonts& fonts, int dpi,
                             const TrayPanelCallbacks& callbacks, POINT* liked_anchor_screen = nullptr);
