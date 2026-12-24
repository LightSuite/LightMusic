#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct AppSettings {
    bool close_to_tray = true;
    int volume = 80; // 0..100
    bool shuffle = false;
    int repeat_mode = 0; // 0 off, 1 all, 2 one
    int sort_column = 0; // 0 title, 1 artist, 2 album, 3 duration, 4 format, 5 path
    bool sort_descending = false;
    int window_x = -32000; // -32000 = let Windows place it
    int window_y = -32000;
    int window_w = 1120;
    int window_h = 720;
    bool playlist_sidebar = true; // right Playlist sidebar visible
    bool explorer_view = false; // optional Explorer (folder) view; default standard library
    bool minimal_mode = false; // playlist-only window (no library)
    uint32_t visible_columns = 0x1FFu; // bitmask of TrackListColumn (bits 0..8), default all
    int theme_mode = 0; // 0 system, 1 light, 2 dark
    bool tray_enabled = true; // systray icon shown
    bool shortcut_start_menu = false; // Start Menu shortcut created
    bool shortcut_desktop = false;    // Desktop shortcut created
    bool log_volume = false; // logarithmic volume curve
    bool fade_enabled = false; // fade between tracks
    int fade_seconds = 3; // 0..30
    int zoom_percent = 120; // UI zoom level, 70..130% (100 = 1:1, 120 = default)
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
    std::vector<std::wstring> library_roots;
    std::vector<std::wstring> imported_files; // loose files added to the library via drag-drop
};

std::wstring settings_to_ini(const AppSettings& settings);
AppSettings settings_from_ini(const std::wstring& ini_text);
