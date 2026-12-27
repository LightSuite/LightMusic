#include "track.h"

#include <wchar.h>

#include "format.h"

namespace {

bool is_blank(const std::wstring& value)
{
    for (wchar_t c : value) {
        if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n') {
            return false;
        }
    }
    return true;
}

// Local stem helper so core stays free of platform dependencies.
std::wstring path_stem(const std::wstring& path)
{
    size_t end = path.size();
    while (end > 0 && (path[end - 1] == L'\\' || path[end - 1] == L'/')) {
        --end;
    }
    size_t start = end;
    while (start > 0 && path[start - 1] != L'\\' && path[start - 1] != L'/') {
        --start;
    }
    std::wstring name = path.substr(start, end - start);
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        name.resize(dot);
    }
    return name;
}

} // namespace

std::wstring track_path_stem(const std::wstring& path)
{
    return path_stem(path);
}

std::wstring track_display_title(const Track& track)
{
    if (!is_blank(track.title)) {
        return track.title;
    }
    return path_stem(track.path);
}

std::wstring track_display_artist(const Track& track)
{
    if (!is_blank(track.artist)) {
        return track.artist;
    }
    if (!is_blank(track.album_artist)) {
        return track.album_artist;
    }
    return kUnknownArtist;
}

std::wstring track_display_album(const Track& track)
{
    if (!is_blank(track.album)) {
        return track.album;
    }
    return kUnknownAlbum;
}

namespace {

bool starts_with_ci(const std::wstring& value, const wchar_t* prefix)
{
    const size_t n = wcslen(prefix);
    return value.size() >= n && _wcsnicmp(value.c_str(), prefix, n) == 0;
}

// Case-insensitive equality against a canonical fallback label: a tag that
// literally carries the fallback text counts as missing in queue display.
bool equals_label_ci(const std::wstring& value, const wchar_t* label)
{
    return _wcsicmp(value.c_str(), label) == 0;
}

} // namespace

bool track_path_is_radio(const std::wstring& path)
{
    return starts_with_ci(path, L"http://") || starts_with_ci(path, L"https://");
}

bool track_path_is_stream(const std::wstring& path)
{
    return track_path_is_radio(path) || starts_with_ci(path, L"youtube:");
}

std::wstring track_queue_subtitle(const Track& track)
{
    if (track_path_is_radio(track.path)) {
        if (!is_blank(track.format_ext)) {
            return format_extension_upper(track.format_ext, std::wstring());
        }
        return L"Radio";
    }
    const std::wstring& artist = !is_blank(track.artist) ? track.artist : track.album_artist;
    if (is_blank(artist) || equals_label_ci(artist, kUnknownArtist)) {
        return std::wstring();
    }
    return artist;
}

std::wstring track_queue_album(const Track& track)
{
    if (is_blank(track.album) || equals_label_ci(track.album, kUnknownAlbum)) {
        return std::wstring();
    }
    return track.album;
}

std::wstring track_queue_duration_text(const Track& track)
{
    if (track_path_is_radio(track.path)) {
        return L"LIVE";
    }
    return format_duration(track.duration_sec);
}
