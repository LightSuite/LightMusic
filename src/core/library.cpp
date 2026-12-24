#include "library.h"

#include <algorithm>
#include <cstddef>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "format.h"

namespace {

bool is_ascii(const std::wstring& value)
{
    for (wchar_t c : value) {
        if (c >= 0x80) {
            return false;
        }
    }
    return true;
}

// Case folding for search and sorting: ASCII fast path, locale-independent
// Windows mapping for anything else.
std::wstring fold_case(const std::wstring& value)
{
    if (value.empty()) {
        return std::wstring();
    }
    if (is_ascii(value)) {
        return to_lower_ascii(value);
    }
    const int len = static_cast<int>(value.size());
    int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.c_str(), len, nullptr, 0, nullptr, nullptr, 0);
    if (needed <= 0) {
        return to_lower_ascii(value);
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    int written = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.c_str(), len, &out[0], needed, nullptr, nullptr, 0);
    if (written <= 0) {
        return to_lower_ascii(value);
    }
    out.resize(static_cast<size_t>(written));
    return out;
}

bool contains(const std::wstring& haystack, const std::wstring& needle)
{
    return haystack.find(needle) != std::wstring::npos;
}

std::wstring trim_trailing_separators(const std::wstring& prefix)
{
    size_t end = prefix.size();
    while (end > 1 && (prefix[end - 1] == L'\\' || prefix[end - 1] == L'/')) {
        --end;
    }
    return prefix.substr(0, end);
}

bool path_prefix_match(const std::wstring& folded_path, const std::wstring& folded_prefix)
{
    if (folded_prefix.empty()) {
        return true;
    }
    if (folded_path.size() < folded_prefix.size()) {
        return false;
    }
    if (folded_path.compare(0, folded_prefix.size(), folded_prefix) != 0) {
        return false;
    }
    if (folded_path.size() == folded_prefix.size()) {
        return true;
    }
    wchar_t next = folded_path[folded_prefix.size()];
    return next == L'\\' || next == L'/';
}

int compare_wstring(const std::wstring& a, const std::wstring& b)
{
    int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

struct SortItem {
    uint32_t index = 0;
    const std::wstring* primary = nullptr;
    const std::wstring* title = nullptr;
    const std::wstring* path = nullptr;
    const std::wstring* exact_path = nullptr;
    double duration = 0.0;
};

} // namespace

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
        keys.title = fold_case(track.title);
        keys.display_title =
            track.title.empty() ? fold_case(track_display_title(track)) : keys.title;
        keys.artist = fold_case(track.artist);
        keys.display_artist =
            track.artist.empty() ? fold_case(track_display_artist(track)) : keys.artist;
        keys.album = fold_case(track.album);
        keys.display_album =
            track.album.empty() ? fold_case(track_display_album(track)) : keys.album;
        keys.path = fold_case(track.path);
        keys.format_ext = fold_case(track.format_ext);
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

    const std::wstring needle = fold_case(query.filter);
    const std::wstring prefix = fold_case(trim_trailing_separators(query.folder_prefix));
    const int column = query.sort_column < 0 || query.sort_column > 5 ? 0 : query.sort_column;

    std::vector<SortItem> items;
    const std::vector<Track>& source = *tracks_;
    items.reserve(source.size());
    static const std::wstring kEmpty;
    for (size_t i = 0; i < source.size(); ++i) {
        const Track& track = source[i];
        if (query.root_id >= 0 && track.root_id != query.root_id) {
            continue;
        }
        const FoldedTrack& keys = folded_[i];
        if (!prefix.empty() && !path_prefix_match(keys.path, prefix)) {
            continue;
        }
        if (!needle.empty()) {
            const bool match = contains(keys.display_title, needle) || contains(keys.title, needle) ||
                               contains(keys.artist, needle) ||
                               contains(keys.display_artist, needle) ||
                               contains(keys.album, needle) || contains(keys.path, needle);
            if (!match) {
                continue;
            }
        }

        SortItem item;
        item.index = static_cast<uint32_t>(i);
        item.title = &keys.display_title;
        item.path = &keys.path;
        item.exact_path = &track.path;
        item.duration = track.duration_sec;
        switch (column) {
        case 1:
            item.primary = &keys.display_artist;
            break;
        case 2:
            item.primary = &keys.display_album;
            break;
        case 3:
            item.primary = &kEmpty;
            break;
        case 4:
            item.primary = &keys.format_ext;
            break;
        case 5:
            item.primary = &keys.path;
            break;
        case 0:
        default:
            item.primary = &keys.display_title;
            break;
        }
        items.push_back(item);
    }

    const bool descending = query.sort_descending;
    std::stable_sort(items.begin(), items.end(), [column, descending](const SortItem& a, const SortItem& b) {
        int c = 0;
        if (column == 3) {
            c = a.duration < b.duration ? -1 : (a.duration > b.duration ? 1 : 0);
        } else {
            c = compare_wstring(*a.primary, *b.primary);
        }
        if (descending) {
            c = -c;
        }
        if (c != 0) {
            return c < 0;
        }
        c = compare_wstring(*a.title, *b.title);
        if (c != 0) {
            return c < 0;
        }
        c = compare_wstring(*a.path, *b.path);
        if (c != 0) {
            return c < 0;
        }
        return *a.exact_path < *b.exact_path;
    });

    out_indices.reserve(items.size());
    for (const SortItem& item : items) {
        out_indices.push_back(item.index);
    }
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
