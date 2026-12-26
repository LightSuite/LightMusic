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
// Resolves the direct media stream URL (yt-dlp -g) for progressive playback
// while the full file still downloads to the cache in the background. The URL
// is short-lived (minutes to hours); callers must not persist it. Blocking.
// User-Agent yt-dlp used for the last resolved stream URL (may be empty).
std::wstring youtube_stream_user_agent();
bool resolve_youtube_stream_url(const std::wstring& video_id, std::wstring& url_out,
                                std::wstring& error_out);
