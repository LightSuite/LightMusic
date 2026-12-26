#pragma once

#include <string>
#include <vector>

#include "core/youtube.h"

// yt-dlp integration: locating/auto-downloading the tool, fetching flat
// playlist metadata and downloading audio into the local cache.

std::wstring youtube_cache_dir();
std::wstring youtube_tools_dir();
std::wstring find_ytdlp_path();
// Existing cached audio file for a video id, or empty when not downloaded.
std::wstring find_cached_youtube_file(const std::wstring& video_id);

// Stops any running yt-dlp processes (kills the whole child tree) on quit and
// removes leftover temp capture files from previous runs.
void youtube_cancel_active_processes();
void youtube_cancel_download();
void youtube_cancel_resolve();
void youtube_cleanup_temp();

// All blocking; call from background workers.
bool fetch_youtube_listing(const std::wstring& url, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out, std::wstring& error_out);
bool search_youtube_songs(const std::wstring& query,
                          std::vector<YouTubeEntry>& results_out,
                          std::wstring& error_out);
bool search_youtube_playlists(const std::wstring& query,
                              std::vector<YouTubeSearchResult>& results_out,
                              std::wstring& error_out);
bool download_youtube_audio(const std::wstring& video_id, std::wstring& file_out,
                            std::wstring& error_out);
// Everything one progressive-playback open needs, resolved together so the
// URL, its User-Agent and its duration travel as one unit to the decoder.
struct YoutubeStreamInfo {
    std::wstring url;
    std::wstring user_agent;   // may be empty
    double duration_sec = 0.0; // <= 0 when yt-dlp did not report one
    // Egress this URL was resolved for (googlevideo binds URLs to the
    // resolving IP): playback must leave from the same address/proxy.
    std::wstring source_address; // local IP literal, empty = default route
    std::wstring proxy_url;      // explicit proxy URL, empty = none
};

// Resolves the direct media stream URL for progressive playback while the
// full file still downloads to the cache in the background. The URL is
// short-lived (minutes to hours); callers must not persist it. Blocking.
bool resolve_youtube_stream_info(const std::wstring& video_id, YoutubeStreamInfo& info_out,
                                 std::wstring& error_out);
