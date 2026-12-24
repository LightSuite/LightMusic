#pragma once

#include <string>
#include <vector>

#include "track.h"

// One playable audio entry inside a YouTube playlist.
struct YouTubeEntry {
    std::wstring id; // YouTube video id
    std::wstring title;
    std::wstring channel;
    double duration_sec = 0.0;
};

// An imported YouTube playlist (or a single video, stored with id "v_<video>").
struct YouTubePlaylist {
    std::wstring id;  // playlist id, or "v_<videoId>" for single videos
    std::wstring url; // canonical URL passed to yt-dlp
    std::wstring title;
    std::vector<YouTubeEntry> entries;
};

struct YouTubeUrlInfo {
    bool valid = false;
    bool is_playlist = false;
    std::wstring id;          // raw playlist id or video id
    std::wstring playlist_id; // stored key: list id or "v_<videoId>"
    std::wstring canonical_url;
};

// Parses youtube.com / music.youtube.com / youtu.be playlist and video URLs.
// A watch URL that also carries a playlist (except auto-generated RD mixes)
// resolves to the playlist; single videos resolve to a video key.
YouTubeUrlInfo parse_youtube_url(const std::wstring& input);

// Remote tracks use "youtube:<videoId>" as their Track::path identity.
inline constexpr const wchar_t* kYouTubeTrackPrefix = L"youtube:";
bool is_youtube_track_path(const std::wstring& path);
std::wstring youtube_track_path(const std::wstring& video_id);
std::wstring youtube_video_id_from_path(const std::wstring& path);

// Converts a listing entry to a Track playing from the local YouTube cache.
Track youtube_entry_to_track(const YouTubeEntry& entry, const std::wstring& playlist_title);

// Parses yt-dlp --print output with tagged lines:
//   E\t<id>\t<title>\t<channel>\t<duration>
//   playlist:P\t<title>
bool parse_youtube_listing(const std::wstring& output, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out);

// Persistence format for %APPDATA%\LightMusic\youtube_playlists.txt (UTF-8).
std::string serialize_youtube_playlists(const std::vector<YouTubePlaylist>& playlists);
bool parse_youtube_playlists(const std::string& utf8, std::vector<YouTubePlaylist>& out);

// One playlist search hit (YouTube search results filtered to playlists).
struct YouTubeSearchResult {
    std::wstring id;
    std::wstring title;
    std::wstring channel;
    std::wstring url; // canonical playlist URL
};

// YouTube search URL filtered to playlists (sp=EgIQAw).
std::wstring youtube_playlist_search_url(const std::wstring& query);

// Parses yt-dlp --print output with tagged lines:
//   S\t<playlistId>\t<title>\t<channel>
bool parse_youtube_search_results(const std::wstring& output,
                                  std::vector<YouTubeSearchResult>& out);
