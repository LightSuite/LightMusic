#include "smart_views.h"

#include <algorithm>
#include <cstddef>
#include <cwctype>
#include <map>
#include <utility>

namespace {

const wchar_t* const kUnknownArtist = L"Unknown Artist";
const wchar_t* const kUnknownAlbum = L"Unknown Album";
const wchar_t* const kUnknownGenre = L"Unknown Genre";

// Same blank definition as track.cpp: only spaces/tabs/newlines count as empty.
bool is_blank(const std::wstring& value)
{
    for (wchar_t c : value) {
        if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n') {
            return false;
        }
    }
    return true;
}

wchar_t fold_char(wchar_t c)
{
    if (c >= L'A' && c <= L'Z') {
        return static_cast<wchar_t>(c - L'A' + L'a');
    }
    if (c < 0x80) {
        return c;
    }
    const wint_t lowered = std::towlower(static_cast<wint_t>(c));
    if (lowered != WEOF) {
        return static_cast<wchar_t>(lowered);
    }
    return c;
}

// Artist grouping key: artist first, then album_artist (matches track_display_artist).
std::wstring artist_display(const Track& track)
{
    if (!is_blank(track.artist)) {
        return track.artist;
    }
    if (!is_blank(track.album_artist)) {
        return track.album_artist;
    }
    return kUnknownArtist;
}

std::wstring album_display(const Track& track)
{
    if (!is_blank(track.album)) {
        return track.album;
    }
    return kUnknownAlbum;
}

// Album grouping key: album_artist first, then artist (album-level tag wins).
std::wstring album_artist_display(const Track& track)
{
    if (!is_blank(track.album_artist)) {
        return track.album_artist;
    }
    if (!is_blank(track.artist)) {
        return track.artist;
    }
    return kUnknownArtist;
}

std::wstring genre_display(const Track& track)
{
    if (!is_blank(track.genre)) {
        return track.genre;
    }
    return kUnknownGenre;
}

void add_to_group(std::vector<SmartGroup>& groups, std::map<std::wstring, size_t>& index_by_key, SmartGroup& candidate,
                  const std::wstring& key, const Track& track)
{
    auto found = index_by_key.find(key);
    if (found == index_by_key.end()) {
        candidate.track_count = 1;
        candidate.total_duration_sec = track.duration_sec;
        candidate.total_bytes = track.file_size;
        candidate.sample_path = track.path;
        index_by_key.emplace(key, groups.size());
        groups.push_back(std::move(candidate));
        return;
    }
    SmartGroup& group = groups[found->second];
    ++group.track_count;
    group.total_duration_sec += track.duration_sec;
    group.total_bytes += track.file_size;
}

int compare_exact(const std::wstring& a, const std::wstring& b)
{
    const int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

} // namespace

std::wstring smart_view_fold_key(const std::wstring& value)
{
    std::wstring folded;
    folded.reserve(value.size());
    for (wchar_t c : value) {
        folded.push_back(fold_char(c));
    }
    return folded;
}

std::vector<SmartGroup> build_smart_groups(const std::vector<Track>& tracks, SmartGroupKind kind)
{
    std::vector<SmartGroup> groups;
    if (tracks.empty()) {
        return groups;
    }

    if (kind == SmartGroupKind::Album) {
        // Key is (folded album, folded album artist) so identical album names
        // by different artists stay separate.
        std::map<std::pair<std::wstring, std::wstring>, size_t> index_by_key;
        for (const Track& track : tracks) {
            const std::wstring album = album_display(track);
            const std::wstring artist = album_artist_display(track);
            const std::pair<std::wstring, std::wstring> key(smart_view_fold_key(album), smart_view_fold_key(artist));
            auto found = index_by_key.find(key);
            if (found == index_by_key.end()) {
                SmartGroup group;
                group.name = album;
                group.artist = artist;
                group.track_count = 1;
                group.total_duration_sec = track.duration_sec;
                group.total_bytes = track.file_size;
                group.sample_path = track.path;
                index_by_key.emplace(key, groups.size());
                groups.push_back(std::move(group));
            } else {
                SmartGroup& group = groups[found->second];
                ++group.track_count;
                group.total_duration_sec += track.duration_sec;
                group.total_bytes += track.file_size;
            }
        }
    } else if (kind == SmartGroupKind::Artist) {
        std::map<std::wstring, size_t> index_by_key;
        for (const Track& track : tracks) {
            const std::wstring name = artist_display(track);
            SmartGroup candidate;
            candidate.name = name;
            candidate.artist = name;
            add_to_group(groups, index_by_key, candidate, smart_view_fold_key(name), track);
        }
    } else {
        std::map<std::wstring, size_t> index_by_key;
        for (const Track& track : tracks) {
            const std::wstring name = genre_display(track);
            SmartGroup candidate;
            candidate.name = name;
            add_to_group(groups, index_by_key, candidate, smart_view_fold_key(name), track);
        }
    }

    std::stable_sort(groups.begin(), groups.end(), [](const SmartGroup& a, const SmartGroup& b) {
        const int folded_name = compare_exact(smart_view_fold_key(a.name), smart_view_fold_key(b.name));
        if (folded_name != 0) {
            return folded_name < 0;
        }
        // Folded artist keeps same-name albums ordered by artist for every kind
        // (non-album groups carry an empty artist or the same name as the group).
        const int folded_artist = compare_exact(smart_view_fold_key(a.artist), smart_view_fold_key(b.artist));
        if (folded_artist != 0) {
            return folded_artist < 0;
        }
        const int exact_name = compare_exact(a.name, b.name);
        if (exact_name != 0) {
            return exact_name < 0;
        }
        return compare_exact(a.artist, b.artist) < 0;
    });

    return groups;
}

std::vector<uint32_t> tracks_for_artist(const std::vector<Track>& tracks, const std::wstring& artist)
{
    std::vector<uint32_t> result;
    if (tracks.empty()) {
        return result;
    }
    const std::wstring wanted = smart_view_fold_key(artist);
    for (size_t i = 0; i < tracks.size(); ++i) {
        if (smart_view_fold_key(artist_display(tracks[i])) == wanted) {
            result.push_back(static_cast<uint32_t>(i));
        }
    }
    return result;
}

std::vector<uint32_t> tracks_for_album(const std::vector<Track>& tracks, const std::wstring& album, const std::wstring& artist)
{
    std::vector<uint32_t> result;
    if (tracks.empty()) {
        return result;
    }
    const std::wstring wanted_album = smart_view_fold_key(album);
    const std::wstring wanted_artist = smart_view_fold_key(artist);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const Track& track = tracks[i];
        if (smart_view_fold_key(album_display(track)) == wanted_album &&
            smart_view_fold_key(album_artist_display(track)) == wanted_artist) {
            result.push_back(static_cast<uint32_t>(i));
        }
    }
    return result;
}

std::vector<uint32_t> tracks_for_genre(const std::vector<Track>& tracks, const std::wstring& genre)
{
    std::vector<uint32_t> result;
    if (tracks.empty()) {
        return result;
    }
    const std::wstring wanted = smart_view_fold_key(genre);
    for (size_t i = 0; i < tracks.size(); ++i) {
        if (smart_view_fold_key(genre_display(tracks[i])) == wanted) {
            result.push_back(static_cast<uint32_t>(i));
        }
    }
    return result;
}
