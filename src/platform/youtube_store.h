#pragma once

#include <string>
#include <vector>

#include "core/youtube.h"

// Persistent imported YouTube playlists stored in
// %APPDATA%\LightMusic\youtube_playlists.txt.
std::vector<YouTubePlaylist> load_youtube_playlists();
bool save_youtube_playlists(const std::vector<YouTubePlaylist>& playlists);

// Curated playlists embedded in the exe (RCDATA, resources\default_playlists.txt):
// the public-facing MTV year lists seeded once per profile (see App).
std::vector<YouTubePlaylist> load_default_youtube_playlists();
std::wstring youtube_playlist_store_path();
