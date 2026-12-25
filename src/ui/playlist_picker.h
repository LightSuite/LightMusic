#pragma once

#include <cstddef>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "theme.h"

// Small themed playlist picker popover (Spotify-style "Add to playlist"):
// search, New playlist, Liked Songs / other playlists with multi-select
// toggles, Cancel / Done. Toggles are pending until Done is confirmed.
struct PlaylistPickerItem {
    int id = 0;
    std::wstring name;
    size_t song_count = 0;
    bool checked = false;
    bool liked = false;
};

struct PlaylistPickerResult {
    bool create_new = false;
    std::vector<int> selected_ids;
};

bool pick_playlists(HWND owner, const Theme& theme, int dpi, const std::wstring& title,
                    const std::vector<PlaylistPickerItem>& items, bool allow_new, POINT anchor,
                    bool open_above_right, PlaylistPickerResult& out);
