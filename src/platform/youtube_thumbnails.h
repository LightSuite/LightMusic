#pragma once

#include <string>

// Blocking YouTube thumbnail download + disk cache. Call only from
// background workers (the artwork caches); never from the UI thread.
// Files live under %LOCALAPPDATA%\LightMusic\youtube\thumbs\ and are
// validated (HTTP 200, plausible JPEG dimensions, not the 120x90 grey
// placeholder) before being written atomically.

// Returns the cached thumbnail file for a video at the requested edge tier
// (small rows vs large covers are cached separately), downloading it first
// when missing. Empty when unavailable (offline, deleted video, bad id).
std::wstring ensure_youtube_video_thumbnail(const std::wstring& video_id, int edge_px);

// Returns the cached YouTube Music album cover for an OLAK playlist id,
// downloading it first when missing. Empty for other ids or on failure.
std::wstring ensure_youtube_playlist_thumbnail(const std::wstring& playlist_id);
