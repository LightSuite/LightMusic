#include "youtube_store.h"

#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "platform/platform_internal.h"
#include "platform/util.h"

namespace {

// RCDATA holding resources\default_playlists.txt (LMYOUTUBE 1 format).
constexpr WORD kDefaultYouTubePlaylistsResource = 201;

} // namespace

std::wstring youtube_playlist_store_path()
{
    return platform_data_file(L"youtube_playlists.txt");
}

std::vector<YouTubePlaylist> load_youtube_playlists()
{
    std::vector<YouTubePlaylist> out;
    const std::wstring path = youtube_playlist_store_path();
    if (path.empty())
        return out;
    std::string bytes;
    if (!lm_read_file_bytes(path, bytes) || bytes.empty())
        return out;
    parse_youtube_playlists(bytes, out);
    return out;
}

std::vector<YouTubePlaylist> load_default_youtube_playlists()
{
    std::vector<YouTubePlaylist> out;
    const HRSRC resource = FindResourceW(
        nullptr, MAKEINTRESOURCEW(kDefaultYouTubePlaylistsResource), RT_RCDATA);
    if (!resource)
        return out;
    const HGLOBAL loaded = LoadResource(nullptr, resource);
    if (!loaded)
        return out;
    const void* data = LockResource(loaded);
    const DWORD size = SizeofResource(nullptr, resource);
    if (!data || size == 0)
        return out;
    const std::string bytes(static_cast<const char*>(data), size);
    parse_youtube_playlists(bytes, out);
    return out;
}

bool save_youtube_playlists(const std::vector<YouTubePlaylist>& playlists)
{
    const std::wstring path = youtube_playlist_store_path();
    if (path.empty())
        return false;
    return lm_write_file_atomic(path, serialize_youtube_playlists(playlists));
}
