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
    std::vector<std::wstring> library_roots;
    std::vector<std::wstring> imported_files; // loose files added to the library via drag-drop
};

std::wstring settings_to_ini(const AppSettings& settings);
AppSettings settings_from_ini(const std::wstring& ini_text);
