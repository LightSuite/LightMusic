#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "track.h"

// Shared sort keys used by Library, Explorer and Playlist sorting.
enum class TrackSortKey {
    Title = 0,
    Artist = 1,
    Album = 2,
    Duration = 3,
    Format = 4,
    Path = 5,
    Name = 6,
    Bitrate = 7,
    Size = 8,
};

// Maps TrackQuery::sort_column (0 title, 1 artist, 2 album, 3 duration,
// 4 format, 5 path) to the shared sort key; out-of-range maps to Title.
TrackSortKey track_sort_key_from_column(int sort_column);

// Precomputed folded/sortable fields for one row.
// title/artist/album are folded display values; path is the folded raw path;
// name is the folded leaf/display name; exact_path keeps the original string.
struct TrackSortFields {
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring path;
    std::wstring name;
    std::wstring format_ext;
    std::wstring exact_path;
    double duration_sec = 0.0;
    uint32_t bitrate_kbps = 0;
    uint64_t file_size = 0;
};

// Builds sort fields with the Library display fallbacks. When derive_format_ext
// is true (default), an empty format_ext is derived from the path extension.
TrackSortFields make_track_sort_fields(const Track& track, bool derive_format_ext = true);

// Shared comparator: primary key honors descending; ties are deterministic
// and always ascending: title, folded path, exact path.
int compare_track_sort_fields(const TrackSortFields& a, const TrackSortFields& b,
                              TrackSortKey key, bool descending);

// Stable index sort helper: returns indices into fields sorted by key and
// direction. Rows that compare equal keep their input order.
std::vector<uint32_t> sort_track_indices(const std::vector<TrackSortFields>& fields,
                                         TrackSortKey key, bool descending);
std::vector<uint32_t> sort_track_indices(const std::vector<Track>& tracks,
                                         TrackSortKey key, bool descending);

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
    // Compact folded search/sort fields (no duplicate name/exact-path copies;
    // tie-breaks read the immutable source track directly).
    struct FoldedTrack {
        std::wstring title;
        std::wstring artist;
        std::wstring album;
        std::wstring path;
        std::wstring format_ext;
        double duration_sec = 0.0;
        uint32_t bitrate_kbps = 0;
        uint64_t file_size = 0;
    };
    void ensure_folded_cache() const;

    std::shared_ptr<const std::vector<Track>> tracks_;
    mutable std::shared_ptr<const std::vector<Track>> folded_source_;
    mutable std::vector<FoldedTrack> folded_;
};
