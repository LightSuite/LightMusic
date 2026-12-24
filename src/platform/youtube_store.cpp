#include "youtube_store.h"

#include <string>
#include <vector>

#include "platform/platform_internal.h"
#include "platform/util.h"

std::wstring youtube_playlist_store_path()
{
    const std::wstring dir = app_data_dir();
    if (dir.empty())
        return std::wstring();
    return join_path(dir, L"youtube_playlists.txt");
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

bool save_youtube_playlists(const std::vector<YouTubePlaylist>& playlists)
{
    const std::wstring path = youtube_playlist_store_path();
    if (path.empty())
        return false;
    return lm_write_file_atomic(path, serialize_youtube_playlists(playlists));
}
