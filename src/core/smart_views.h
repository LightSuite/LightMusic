#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "track.h"

enum class SmartGroupKind { Artist, Album, Genre };

struct SmartGroup {
    std::wstring name;        // display: artist / album / genre
    std::wstring artist;      // secondary line: for album groups artist/album_artist; for artists the same as name; for genre empty
    uint32_t track_count = 0;
    double total_duration_sec = 0.0;
    uint64_t total_bytes = 0;
    std::wstring sample_path; // first track path for optional thumbnail/debug
};

// Case-insensitive key normalization used for grouping, filtering and sorting:
// ASCII fast path plus towlower for the rest. Never locale-dependent state.
std::wstring smart_view_fold_key(const std::wstring& value);

// Groups library tracks case-insensitively:
// - Artist: display artist = artist, fallback album_artist, fallback
//   "Unknown Artist".
// - Album: keyed by (display album, display artist) where display album is
//   album or "Unknown Album" and display artist is album_artist, fallback
//   artist, fallback "Unknown Artist". The same album name by different
//   artists stays separate; tracks without an album are kept under
//   "Unknown Album".
// - Genre: display genre = genre, fallback "Unknown Genre".
// Display casing is the first-seen casing in tracks. Groups are sorted
// case-insensitively by name, then (albums) by artist, with exact-string
// tie-breaks for a deterministic order.
std::vector<SmartGroup> build_smart_groups(const std::vector<Track>& tracks, SmartGroupKind kind);

// Filters library tracks belonging to a group identified by display fields.
// Returned indices point into the original tracks vector in original order.
// Artist match: display artist (track_display_artist) equals value.
// Album match: display album equals album AND album display artist equals
//   artist (album_artist, fallback artist, fallback "Unknown Artist").
// Genre match: display genre equals value.
std::vector<uint32_t> tracks_for_artist(const std::vector<Track>& tracks, const std::wstring& artist);
std::vector<uint32_t> tracks_for_album(const std::vector<Track>& tracks, const std::wstring& album, const std::wstring& artist);
std::vector<uint32_t> tracks_for_genre(const std::vector<Track>& tracks, const std::wstring& genre);
