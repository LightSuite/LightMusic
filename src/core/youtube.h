#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

#include "track.h"

// One playable audio entry inside a YouTube playlist.
struct YouTubeEntry {
    std::wstring id; // YouTube video id
    std::wstring title;
    std::wstring channel;
    double duration_sec = 0.0;
    int year = 0; // release year from music radio metadata (0 = unknown)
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
std::wstring youtube_watch_url(const std::wstring& video_id);

// YouTube's auto-generated similar-tracks mix for a video ("RD<id>" playlist).
// Empty when the id is not a valid video id.
std::wstring youtube_mix_url(const std::wstring& video_id);

// Normalized artist/channel key (case-folded, strips "- Topic" and VEVO
// suffixes) and song key (normalized artist + title without bracket
// annotations such as "(Official Video)") used to diversify and dedupe
// recommendations across uploads of the same song.
std::wstring youtube_artist_key(const std::wstring& channel);
std::wstring youtube_song_key(const std::wstring& artist, const std::wstring& title);

// Interleaves seed listings round-robin without filtering (used to merge
// several auto-generated RD mixes before autoplay filtering).
std::vector<YouTubeEntry> youtube_interleave_listings(
    const std::vector<std::vector<YouTubeEntry>>& seed_listings);

// Filters a mix listing down to the autoplay continuation: entries whose
// video id is not excluded (already queued/playing/discarded) or whose
// normalized song key is excluded, de-duplicated in order, preferring at
// most max_per_artist entries per artist/channel in a first pass and filling
// any remaining room in a second pass. Capped at limit entries.
std::vector<YouTubeEntry> autoplay_continuation_entries(
    const std::vector<YouTubeEntry>& entries,
    const std::unordered_set<std::wstring>& excluded_video_ids, size_t limit = 20,
    size_t max_per_artist = 3,
    const std::unordered_set<std::wstring>& excluded_song_keys = {},
    int seed_year = 0, int subgenre_pct = -1);

// Merges several seed listings (RD mixes) into one Home recommendation list:
// round-robin across listings so every recently played seed contributes,
// dropping excluded/duplicate/empty ids and applying the same artist-diversity
// and normalized-title dedupe as autoplay_continuation_entries.
std::vector<YouTubeEntry> youtube_home_entries(
    const std::vector<std::vector<YouTubeEntry>>& seed_listings,
    const std::unordered_set<std::wstring>& excluded_video_ids, size_t limit = 40,
    size_t max_per_artist = 3,
    const std::unordered_set<std::wstring>& excluded_song_keys = {},
    int seed_year = 0, int subgenre_pct = -1);

// Synthetic artwork-cache key for a YouTube Music album/playlist cover
// (OLAK... ids): "youtubepl:<playlistId>". Regular playlists have no single
// cover file, so their rows reuse the first entry's video thumbnail instead.
inline constexpr const wchar_t* kYouTubePlaylistThumbPrefix = L"youtubepl:";
bool is_youtube_playlist_thumb_path(const std::wstring& path);
std::wstring youtube_playlist_thumb_path(const std::wstring& playlist_id);
std::wstring youtube_playlist_id_from_thumb_path(const std::wstring& path);
bool is_youtube_artwork_path(const std::wstring& path);

// Thumbnail URLs live on the public image CDN at predictable addresses:
// https://i.ytimg.com/vi/<videoId>/<name>.jpg. Names: maxresdefault (1280),
// sddefault (640), hqdefault (480), mqdefault (320), default (120). Only
// mqdefault/hqdefault are guaranteed; larger names 404 (with a valid grey
// 120x90 JPEG body) when the upload never had that size.
std::wstring youtube_thumbnail_url(const std::wstring& video_id, const std::wstring& name);
// Ordered fallback names for a surface of the given pixel edge: small row
// thumbs go straight to the always-present mqdefault; large covers probe
// maxres down to mqdefault.
std::vector<std::wstring> youtube_thumbnail_candidates(int edge_px);
// Parses JPEG dimensions from the SOF marker; false when not a JPEG or the
// headers are truncated.
bool jpeg_dimensions(const std::vector<uint8_t>& bytes, int& width_out, int& height_out);
// Rejects the 120x90 grey placeholder YouTube serves for missing sizes.
bool youtube_thumbnail_acceptable(const std::wstring& name, int width, int height);
// YouTube Music album covers: https://i9.ytimg.com/s_p/<id>/maxresdefault.jpg
// (square, unsigned). Empty for non-album playlist ids.
std::wstring youtube_playlist_cover_url(const std::wstring& playlist_id);

// Default built-in playlist name shared by Local, Radio and YouTube sources.
inline constexpr const wchar_t* kLikedSongsName = L"Liked Songs";

// Locally-created YouTube playlists (from search results or New Playlist)
// use a synthetic id/url so they never collide with imported playlists.
inline constexpr const wchar_t* kYouTubeLocalPlaylistPrefix = L"local_";
inline constexpr const wchar_t* kYouTubeLocalPlaylistUrl = L"local";
inline constexpr const wchar_t* kYouTubeLikedPlaylistId = L"local_liked";
// Built-in "Home" recommendations playlist (recent YouTube listening history).
inline constexpr const wchar_t* kYouTubeHomePlaylistId = L"local_home";
inline constexpr const wchar_t* kYouTubeHomeName = L"For you";
// Legacy user playlist literally named "LightMusic Favs" (a flat song list).
// The sidebar's pinned LightMusic Favs section replaces its row; the stored
// playlist itself is kept untouched.
inline constexpr const wchar_t* kYouTubeLegacyFavsPlaylistId = L"local_favs";
bool is_youtube_local_playlist_id(const std::wstring& id);
// Curated default playlists shipped with the app (local_mtv2000..2005),
// shown inside the sidebar's LIGHTMUSIC YOUTUBE FAVS section, MTV group.
bool is_default_youtube_playlist_id(const std::wstring& id);
// TATW ranges shipped with the app (local_tatw200_249 etc.), shown in the
// TATW group of the same section.
bool is_tatw_playlist_id(const std::wstring& id);
// Recommended NU METAL YouTube playlists shipped with the app (real playlist
// ids), shown in the NU METAL group of the same section.
bool is_numetal_playlist_id(const std::wstring& id);
// Recommended POP (1990s-2010s hits) and Drum & Bass YouTube playlists
// shipped with the app (real playlist ids), shown in the POP and DRUM AND
// BASS groups of the same section.
bool is_pop_playlist_id(const std::wstring& id);
bool is_dnb_playlist_id(const std::wstring& id);
// Liquid Drum & Bass playlists shipped with the app, shown in their own
// LIQUID DRUM AND BASS group of the same section.
bool is_liquid_playlist_id(const std::wstring& id);
// App-shipped catalogue/feed playlists (MTV/TATW/NU METAL/POP/DNB/LIQUID
// groups, legacy LightMusic Favs and the For you feed). Liked Songs and
// user-created/imported playlists are not curated.
bool is_curated_youtube_playlist_id(const std::wstring& id);
std::wstring next_local_youtube_playlist_id(const std::vector<YouTubePlaylist>& playlists);

// Appends non-duplicate entries (by video id) and returns how many were added.
int add_youtube_entries(YouTubePlaylist& playlist, const std::vector<YouTubeEntry>& entries);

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

// Appends every playlist from `defaults` whose id is not already present in
// `playlists` (curated defaults shipped with the app) and returns how many
// were added. Existing playlists are never modified or reordered, so a
// default the user deleted stays deleted until the caller seeds again.
int merge_missing_youtube_playlists(std::vector<YouTubePlaylist>& playlists,
                                    const std::vector<YouTubePlaylist>& defaults);

// One playlist search hit (YouTube search results filtered to playlists).
struct YouTubeSearchResult {
    std::wstring id;
    std::wstring title;
    std::wstring channel;
    std::wstring url; // canonical playlist URL
};

// YouTube search URLs: songs (no filter) and playlists (sp=EgIQAw).
std::wstring youtube_song_search_url(const std::wstring& query);
std::wstring youtube_playlist_search_url(const std::wstring& query);

// Parses yt-dlp --print output with tagged lines:
//   S\t<playlistId>\t<title>\t<channel>
bool parse_youtube_search_results(const std::wstring& output,
                                  std::vector<YouTubeSearchResult>& out);

// Parses yt-dlp -g output: the first non-empty line that is an http(s) URL
// (the direct media stream URL used for progressive playback).
bool parse_youtube_stream_url(const std::wstring& output, std::wstring& url_out);
