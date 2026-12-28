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

struct PlaylistPickerItem { int id = 0; std::wstring name; size_t song_count = 0; bool checked = false, liked = false; };
struct PlaylistPickerResult { bool create_new = false; std::vector<int> selected_ids; };
bool pick_playlists(HWND owner, const Theme& theme, int dpi, const std::wstring& title, const std::vector<PlaylistPickerItem>& items,
                    bool allow_new, POINT anchor, bool open_above_right, PlaylistPickerResult& out);
