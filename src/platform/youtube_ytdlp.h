#pragma once

#include <functional>
#include <string>
#include <vector>

#include "core/youtube.h"
#include "core/youtube_policy.h"

// yt-dlp integration: locating/auto-downloading the tool, fetching flat
// playlist metadata and downloading audio into the local cache.

std::wstring youtube_cache_dir();
std::wstring youtube_tools_dir();
std::wstring find_ytdlp_path();
// Existing cached audio file for a video id, or empty when not downloaded.
std::wstring find_cached_youtube_file(const std::wstring& video_id);

// Stops any running yt-dlp processes (kills the whole child tree) on quit and
// removes leftover temp capture files from previous runs.
// Persistent egress-router health (routes cooling down across sessions).
void youtube_egress_restore_state(const std::vector<std::wstring>& entries);
// Returns true and fills `entries` when route health changed since last call.
bool youtube_egress_take_state_changes(std::vector<std::wstring>& entries);
void youtube_cancel_active_processes();
void youtube_cancel_download();
void youtube_cancel_resolve();
void youtube_cleanup_temp();

// All blocking; call from background workers. playlist_limit > 0 enumerates
// only the first N playlist entries (--playlist-items 1:N); 0 = whole list.
bool fetch_youtube_listing(const std::wstring& url, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out, std::wstring& error_out,
                           int playlist_limit = 0, int* seed_year_out = nullptr);
// end_index: fetch the first N flat results (paging refetches a growing
// prefix and the caller keeps the new tail). When continuation_io is
// given, an empty *continuation_io requests the first direct (Innertube)
// page and stores its continuation token; a non-empty one pages with it.
// Direct failures fall back to the yt-dlp path inside.
bool search_youtube_songs(const std::wstring& query,
                          std::vector<YouTubeEntry>& results_out,
                          std::wstring& error_out, int end_index = 25,
                          std::wstring* continuation_io = nullptr);
bool search_youtube_playlists(const std::wstring& query,
                              std::vector<YouTubeSearchResult>& results_out,
                              std::wstring& error_out, int end_index = 25,
                              std::wstring* continuation_io = nullptr);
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

// Test seam: replaces the native InnerTube /player HTTP POST so unit tests can
// drive resolve_youtube_stream_info with fake payloads (no network).
// Return true with HTTP 200 + response JSON for success; false for transport
// failure (status 0).
using YoutubePlayerHttpHook = std::function<bool(const std::string& body,
                                                 const std::wstring& proxy_url,
                                                 std::string& response, int& status_out)>;
void youtube_set_player_http_hook_for_tests(YoutubePlayerHttpHook hook);
// Test seam: overrides the egress endpoint list so retry routing is
// deterministic without touching host adapters. Entries: ""/"default" =
// default route, "proxy:<url>" = explicit proxy, otherwise a source IP.
void youtube_set_egress_endpoints_for_tests(const std::vector<std::wstring>& endpoints);
// Test seam: parses one direct Innertube search reply with the production
// scanner (no network) and returns extracted ids, titles, channels and token.
void youtube_test_parse_direct_search(const std::wstring& response, bool playlists,
                                      std::vector<std::wstring>& ids_out,
                                      std::vector<std::wstring>& titles_out,
                                      std::vector<std::wstring>& channels_out,
                                      std::wstring& token_out);
// Test seam: parses one YouTube Music radio (next) reply with the production
// scanner (no network).
void youtube_test_parse_direct_radio(const std::wstring& response,
                                     std::vector<YouTubeEntry>& entries_out);
// Test seam: returns the video id routed to the direct YouTube Music radio
// path for an RD mix URL (empty when it should use the yt-dlp listing path).
std::wstring youtube_test_rd_mix_video_id(const std::wstring& url);
// Test seam: runs only the native visionOS resolver (no yt-dlp fallback).
bool youtube_test_try_visionos_resolve(const std::wstring& video_id,
                                       YoutubeStreamInfo& info_out,
                                       YoutubeErrorKind& kind_out, std::wstring& error_out);
void youtube_reset_runtime_state_for_tests();
