#pragma once

#include <string>
#include <vector>

#include "core/youtube.h"

// Persistent imported YouTube playlists stored in
// %APPDATA%\LightMusic\youtube_playlists.txt.
std::vector<YouTubePlaylist> load_youtube_playlists();
bool save_youtube_playlists(const std::vector<YouTubePlaylist>& playlists);
std::wstring youtube_playlist_store_path();
