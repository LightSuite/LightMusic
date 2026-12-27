#pragma once

#include <functional>
#include <string>

#include "player.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"

// Compact tray quick panel: now playing (art, title, artist, origin, Liked
// chip, seek/LIVE row) + transport + volume + Open LightMusic row. Drawn
// with the app Theme and closed on outside click, deactivation, capture
// loss, Escape or WM_CLOSE. Volume-mode/ReplayGain toggles live in Options.
struct TrayPanelState {
    std::wstring title;
    std::wstring artist;
    std::wstring origin_text; // "From: <origin>" (ellipsized in paint); empty hides the line
    std::wstring art_path;    // resolved local file for album art; empty = glyph tile
    bool has_track = false;   // a current/fallback track is displayed (even when stopped)
    bool has_origin = false;  // queue origin known: title/origin clicks navigate to it
    bool liked = false;
    bool shuffle = false; // app shuffle state (transport toggle look)
    bool muted = false;   // volume is 0 (mute toggle restores the prior level)
    bool live = false; // radio stream: LIVE badge instead of the seek row
    double position_sec = 0.0;
    double duration_sec = 0.0;
    std::wstring status_label; // "Playing"/"Paused"; empty hides the header chip
    int status_kind = 0;       // 0 neutral, 1 playing/active accent, 2 error
    PlayerState player_state = PlayerState::Stopped;
    bool can_play = false;
    bool can_prev = false;
    bool can_next = false;
    int volume = 80;
};

struct TrayPanelCallbacks {
    std::function<TrayPanelState()> snapshot;
    std::function<void()> toggle_play_pause;
    std::function<void()> next;
    std::function<void()> prev;
    std::function<void(int volume, bool commit)> set_volume;
    std::function<void()> toggle_shuffle;
    std::function<void()> toggle_mute;
    std::function<void(double seconds)> seek_to; // commits once on seek release
};

enum class TrayPanelRow {
    None = 0,
    Open = 1,
    Liked = 2,       // liked chip clicked; chip screen anchor returned via out param
    OpenOrigin = 3,  // title/origin clicked: open the app at the queue origin
};

// Shows the quick panel anchored bottom-right of the cursor monitor's work
// area and runs a local message loop until dismissed. On TrayPanelRow::Liked,
// *liked_anchor_screen (when given) receives the chip's top-left screen point
// so the caller can open the playlist picker there after the panel closes.
TrayPanelRow show_tray_panel(const Theme& theme, const UiFonts& fonts, int dpi,
                             const TrayPanelCallbacks& callbacks,
                             POINT* liked_anchor_screen = nullptr);
