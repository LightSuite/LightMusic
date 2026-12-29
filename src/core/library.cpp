#include "library.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include "explorer.h"
#include "scan.h"
#include "text_fold.h"

namespace {

bool contains(const std::wstring& haystack, const std::wstring& needle)
{
    return haystack.find(needle) != std::wstring::npos;
}

int compare_wstring(const std::wstring& a, const std::wstring& b)
{
    return text_fold_compare(a, b);
}

} // namespace

TrackSortKey track_sort_key_from_column(int sort_column)
{
    switch (sort_column) {
    case 1:
        return TrackSortKey::Artist;
    case 2:
        return TrackSortKey::Album;
    case 3:
        return TrackSortKey::Duration;
    case 4:
        return TrackSortKey::Format;
    case 5:
        return TrackSortKey::Path;
    case 0:
    default:
        return TrackSortKey::Title;
    }
}

TrackSortFields make_track_sort_fields(const Track& track, bool derive_format_ext)
{
    TrackSortFields fields;
    fields.title = text_fold_key(track.title.empty() ? track_display_title(track) : track.title);
    fields.artist = text_fold_key(track.artist.empty() ? track_display_artist(track) : track.artist);
    fields.album = text_fold_key(track.album.empty() ? track_display_album(track) : track.album);
    fields.path = text_fold_key(track.path);
    fields.name = text_fold_key(path_display_name(track.path));
    std::wstring ext = track.format_ext;
    if (ext.empty() && derive_format_ext) {
        ext = extension_of(track.path);
    }
    fields.format_ext = text_fold_key(ext);
    fields.exact_path = track.path;
    fields.duration_sec = track.duration_sec;
    fields.bitrate_kbps = track.bitrate_kbps;
    fields.file_size = track.file_size;
    return fields;
}

int compare_track_sort_fields(const TrackSortFields& a, const TrackSortFields& b,
                              TrackSortKey key, bool descending)
{
    int c = 0;
    switch (key) {
    case TrackSortKey::Title:
        c = compare_wstring(a.title, b.title);
        break;
    case TrackSortKey::Artist:
        c = compare_wstring(a.artist, b.artist);
        break;
    case TrackSortKey::Album:
        c = compare_wstring(a.album, b.album);
        break;
    case TrackSortKey::Duration:
        c = a.duration_sec < b.duration_sec ? -1 : (a.duration_sec > b.duration_sec ? 1 : 0);
        break;
    case TrackSortKey::Format:
        c = compare_wstring(a.format_ext, b.format_ext);
        break;
    case TrackSortKey::Path:
        c = text_path_compare(a.path, b.path);
        break;
    case TrackSortKey::Name:
        c = text_name_compare(a.name, b.name);
        break;
    case TrackSortKey::Bitrate:
        c = a.bitrate_kbps < b.bitrate_kbps ? -1 : (a.bitrate_kbps > b.bitrate_kbps ? 1 : 0);
        break;
    case TrackSortKey::Size:
        c = a.file_size < b.file_size ? -1 : (a.file_size > b.file_size ? 1 : 0);
        break;
    }
    if (descending) {
        c = -c;
    }
    if (c != 0) {
        return c;
    }
    c = compare_wstring(a.title, b.title);
    if (c != 0) {
        return c;
    }
    c = text_path_compare(a.path, b.path);
    if (c != 0) {
        return c;
    }
    return compare_wstring(a.exact_path, b.exact_path);
}

std::vector<uint32_t> sort_track_indices(const std::vector<TrackSortFields>& fields,
                                         TrackSortKey key, bool descending)
{
    std::vector<uint32_t> order(fields.size());
    for (size_t i = 0; i < order.size(); ++i) {
        order[i] = static_cast<uint32_t>(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        return compare_track_sort_fields(fields[a], fields[b], key, descending) < 0;
    });
    return order;
}

std::vector<uint32_t> sort_track_indices(const std::vector<Track>& tracks,
                                         TrackSortKey key, bool descending)
{
    std::vector<TrackSortFields> fields;
    fields.reserve(tracks.size());
    for (const Track& track : tracks) {
        fields.push_back(make_track_sort_fields(track));
    }
    return sort_track_indices(fields, key, descending);
}

Library::Library() : tracks_(std::make_shared<const std::vector<Track>>()) {}

void Library::clear()
{
    tracks_ = std::make_shared<const std::vector<Track>>();
    folded_source_.reset();
    folded_.clear();
}

void Library::set_tracks(std::vector<Track>&& tracks)
{
    tracks_ = std::make_shared<const std::vector<Track>>(std::move(tracks));
    folded_source_.reset();
    folded_.clear();
}

void Library::set_snapshot(std::shared_ptr<const std::vector<Track>> snapshot)
{
    tracks_ = snapshot ? std::move(snapshot)
                       : std::make_shared<const std::vector<Track>>();
    folded_source_.reset();
    folded_.clear();
}

void Library::ensure_folded_cache() const
{
    if (folded_source_ == tracks_ && folded_.size() == tracks_->size())
        return;
    const std::vector<Track>& source = *tracks_;
    folded_.clear();
    folded_.reserve(source.size());
    for (const Track& track : source) {
        FoldedTrack keys;
        keys.title = text_fold_key(track.title.empty() ? track_display_title(track) : track.title);
        keys.artist = text_fold_key(track.artist.empty() ? track_display_artist(track) : track.artist);
        keys.album = text_fold_key(track.album.empty() ? track_display_album(track) : track.album);
        keys.path = text_fold_key(track.path);
        // Keep the historical Library behavior: do not derive a missing
        // format_ext from the path here.
        keys.format_ext = text_fold_key(track.format_ext);
        keys.duration_sec = track.duration_sec;
        keys.bitrate_kbps = track.bitrate_kbps;
        keys.file_size = track.file_size;
        folded_.push_back(std::move(keys));
    }
    folded_source_ = tracks_;
}

const std::vector<Track>& Library::tracks() const
{
    return *tracks_;
}

size_t Library::size() const
{
    return tracks_->size();
}

void Library::query(const TrackQuery& query, std::vector<uint32_t>& out_indices) const
{
    out_indices.clear();
    ensure_folded_cache();

    const std::wstring needle = text_fold_key(query.filter);
    const bool has_prefix = !query.folder_prefix.empty();
    const std::wstring prefix_key = has_prefix ? path_fold_key(query.folder_prefix) : std::wstring();
    const TrackSortKey key = track_sort_key_from_column(query.sort_column);

    const std::vector<Track>& source = *tracks_;
    out_indices.reserve(source.size());
    for (size_t i = 0; i < source.size(); ++i) {
        const Track& track = source[i];
        if (query.root_id >= 0 && track.root_id != query.root_id) {
            continue;
        }
        const FoldedTrack& folded = folded_[i];
        if (has_prefix && !path_is_within_folder(folded.path, prefix_key)) {
            continue;
        }
        if (!needle.empty()) {
            const bool match = contains(folded.title, needle) ||
                               contains(folded.artist, needle) ||
                               (!track.album.empty() && contains(folded.album, needle)) ||
                               contains(folded.path, needle);
            if (!match) {
                continue;
            }
        }
        out_indices.push_back(static_cast<uint32_t>(i));
    }

    const bool descending = query.sort_descending;
    const auto folded_less = [&](uint32_t ia, uint32_t ib) {
        const FoldedTrack& a = folded_[ia];
        const FoldedTrack& b = folded_[ib];
        int c = 0;
        switch (key) {
        case TrackSortKey::Title:
            c = compare_wstring(a.title, b.title);
            break;
        case TrackSortKey::Artist:
            c = compare_wstring(a.artist, b.artist);
            break;
        case TrackSortKey::Album:
            c = compare_wstring(a.album, b.album);
            break;
        case TrackSortKey::Duration:
            c = a.duration_sec < b.duration_sec ? -1 : (a.duration_sec > b.duration_sec ? 1 : 0);
            break;
        case TrackSortKey::Format:
            c = compare_wstring(a.format_ext, b.format_ext);
            break;
        case TrackSortKey::Path:
            c = text_path_compare(a.path, b.path);
            break;
        case TrackSortKey::Name:
            c = text_name_compare(path_display_name(source[ia].path),
                                  path_display_name(source[ib].path));
            break;
        case TrackSortKey::Bitrate:
            c = a.bitrate_kbps < b.bitrate_kbps ? -1 : (a.bitrate_kbps > b.bitrate_kbps ? 1 : 0);
            break;
        case TrackSortKey::Size:
            c = a.file_size < b.file_size ? -1 : (a.file_size > b.file_size ? 1 : 0);
            break;
        }
        if (descending)
            c = -c;
        if (c != 0)
            return c < 0;
        c = compare_wstring(a.title, b.title);
        if (c != 0)
            return c < 0;
        c = text_path_compare(a.path, b.path);
        if (c != 0)
            return c < 0;
        c = compare_wstring(source[ia].path, source[ib].path);
        return c < 0;
    };
    std::stable_sort(out_indices.begin(), out_indices.end(), folded_less);
}

LibraryStats Library::stats() const
{
    LibraryStats result;
    result.track_count = tracks_->size();
    for (const Track& track : *tracks_) {
        result.total_duration_sec += track.duration_sec;
        result.total_bytes += track.file_size;
    }
    return result;
}
