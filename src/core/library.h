#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "track.h"

struct TrackQuery {
    std::wstring filter; // case-insensitive substring over title/artist/album/path
    int64_t root_id = -1; // -1 = all roots
    std::wstring folder_prefix; // empty = any; case-insensitive path prefix
    int sort_column = 0; // 0 title, 1 artist, 2 album, 3 duration, 4 format, 5 path
    bool sort_descending = false;
};

struct LibraryStats {
    size_t track_count = 0;
    double total_duration_sec = 0.0;
    uint64_t total_bytes = 0;
};

class Library {
public:
    Library();

    void clear();
    void set_tracks(std::vector<Track>&& tracks);
    // Shared immutable snapshot: the UI and a background rescan can read the
    // same vector without copying every Track.
    void set_snapshot(std::shared_ptr<const std::vector<Track>> snapshot);
    std::shared_ptr<const std::vector<Track>> snapshot() const { return tracks_; }
    const std::vector<Track>& tracks() const;
    size_t size() const;

    // Fills out_indices with indices into tracks() matching the query, sorted.
    void query(const TrackQuery& query, std::vector<uint32_t>& out_indices) const;

    LibraryStats stats() const;

private:
    struct FoldedTrack {
        std::wstring title;
        std::wstring display_title;
        std::wstring artist;
        std::wstring display_artist;
        std::wstring album;
        std::wstring display_album;
        std::wstring path;
        std::wstring format_ext;
    };
    void ensure_folded_cache() const;

    std::shared_ptr<const std::vector<Track>> tracks_;
    mutable std::shared_ptr<const std::vector<Track>> folded_source_;
    mutable std::vector<FoldedTrack> folded_;
};
