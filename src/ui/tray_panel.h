#pragma once

#include <functional>
#include <string>

#include "player.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"

// Compact tray quick panel: now playing (with album art) + transport +
// volume + Open LightMusic row + logarithmic-volume / ReplayGain toggles.
// Advanced options stay in the main window. Drawn with the app Theme and
// closed on outside click, deactivation, capture loss, Escape or WM_CLOSE.

struct TrayPanelState {
    std::wstring title;
    std::wstring artist;
    std::wstring art_path; // resolved local file for album art; empty = glyph tile
    std::wstring time_text;
    std::wstring status_label;
    int status_kind = 0; // 0 neutral, 1 playing/active accent, 2 error
    PlayerState player_state = PlayerState::Stopped;
    bool has_track = false;
    bool can_play = false;
    bool can_prev = false;
    bool can_next = false;
    int volume = 80;
    bool log_volume = false;
    bool replaygain_enabled = false;
};

struct TrayPanelCallbacks {
    std::function<TrayPanelState()> snapshot;
    std::function<void()> toggle_play_pause;
    std::function<void()> next;
    std::function<void()> prev;
    std::function<void(int volume, bool commit)> set_volume;
    std::function<void()> toggle_log_volume;
    std::function<void()> toggle_replaygain;
};

enum class TrayPanelRow {
    None = 0,
    Open = 1,
};

// Shows the quick panel anchored bottom-right of the cursor monitor's work
// area and runs a local message loop until dismissed. Returns the chosen row.
TrayPanelRow show_tray_panel(const Theme& theme, const UiFonts& fonts, int dpi,
                             const TrayPanelCallbacks& callbacks);
