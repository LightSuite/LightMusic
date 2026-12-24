#include "track.h"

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
