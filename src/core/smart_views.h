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

// Options for grouping/filtering. When roots are supplied and folder_fallback
// is on, a missing artist/album tag falls back to the folder structure
// (parent folder = album, grandparent = artist) inside the grouping layer
// only; raw tags and the library cache stay untouched.
struct SmartViewOptions {
    const std::vector<std::wstring>* roots = nullptr;
    bool folder_fallback = true;
};

// Effective artist/album/genre fields for a track: tag values first, then
// album_artist/artist fallbacks, then the folder structure (grandparent =
// artist, parent = album, trailing disc segment ignored) when roots are
// supplied and folder_fallback is on. Shared with core/sections.
struct SmartEffectiveFields {
    std::wstring artist;
    bool artist_from_folder = false;
    std::wstring album;
    bool album_from_folder = false;
    std::wstring album_artist;
    bool album_artist_from_folder = false;
    std::wstring genre;
};

SmartEffectiveFields smart_effective_fields(const Track& track,
                                            const SmartViewOptions& options = {});

// Case-insensitive key normalization used for grouping, filtering and sorting;
// delegates to the shared core text_fold_key behavior (ASCII fast path plus
// locale-independent lower-case mapping). Never locale-dependent state.
std::wstring smart_view_fold_key(const std::wstring& value);

// Canonical grouping keys. Generically tolerant of real-world tag mess:
// whitespace/case/diacritic/punctuation variants collapse, "feat." credits
// are dropped from artist credits, multi-artist credits are order-insensitive,
// a leading "The" is ignored for artists/albums, and Various Artists /
// Unknown spellings map to reserved sentinel keys (never colliding with a
// real name). Display names are chosen per group by variant voting.
std::wstring smart_view_artist_key(const std::wstring& raw);
std::wstring smart_view_album_key(const std::wstring& raw);
std::wstring smart_view_genre_key(const std::wstring& raw);

// Groups library tracks by canonical key:
// - Artist: effective artist (artist tag, else album_artist, else folder).
// - Album: keyed by (effective album, effective album artist) so identical
//   album names by different artists stay separate.
// - Genre: effective genre (no folder fallback).
// Display casing is the winning variant by track count (tags beat folder
// values; mixed case and non-ASCII win ties). Groups are sorted by canonical
// key, with exact-string tie-breaks for a deterministic order.
std::vector<SmartGroup> build_smart_groups(const std::vector<Track>& tracks, SmartGroupKind kind,
                                           const SmartViewOptions& options = {});

// Filters library tracks belonging to a group identified by display fields.
// The display strings are canonicalized with the same keys used for
// grouping, so any spelling variant of the group name matches. Returned
// indices point into the original tracks vector in original order.
std::vector<uint32_t> tracks_for_artist(const std::vector<Track>& tracks, const std::wstring& artist,
                                        const SmartViewOptions& options = {});
std::vector<uint32_t> tracks_for_album(const std::vector<Track>& tracks, const std::wstring& album,
                                       const std::wstring& artist,
                                       const SmartViewOptions& options = {});
std::vector<uint32_t> tracks_for_genre(const std::vector<Track>& tracks, const std::wstring& genre,
                                       const SmartViewOptions& options = {});

// Display name for a genre string: a leading ID3v1 numeric code such as
// "(17)" maps to its genre name ("Rock"); anything else (already a name,
// unknown code) returns the input unchanged.
std::wstring genre_display_name(const std::wstring& genre);
