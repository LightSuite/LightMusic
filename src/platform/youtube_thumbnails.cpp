#include "platform/youtube_thumbnails.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <vector>

#include "app_version.h"
#include "core/youtube.h"
#include "platform/action_log.h"
#include "platform/http_client.h"
#include "platform/util.h"

namespace {

std::wstring thumbs_dir()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(local, L"youtube"), L"thumbs");
    ensure_dir(dir);
    return dir;
}

// One HTTPS GET against the thumbnail CDN. Only HTTP 200 bodies are kept;
// a missing size returns 404 (with a placeholder JPEG body we must not use).
bool http_get_jpeg(const std::wstring& host, const std::wstring& path,
                   std::vector<uint8_t>& out)
{
    out.clear();
    http_client::GetOptions options;
    options.user_agent = L"LightMusic/" LIGHTMUSIC_VERSION_WIDE;
    options.timeouts = http_client::Timeouts{ 8000, 8000, 10000, 15000 };
    options.headers = L"Accept: image/jpeg\r\n";
    options.max_bytes = 8u * 1024u * 1024u;
    options.buffer_size = 32 * 1024;
    http_client::GetTrace trace;
    const bool ok = http_client::http_get(host, path, INTERNET_DEFAULT_HTTPS_PORT, true, options,
                                          out, &trace);
    if (!trace.session_opened)
        return false;
    if (!trace.request_opened) {
        lm_log(L"ytthumb", L"open-request/connect failed err=" +
                               std::to_wstring(static_cast<long long>(trace.open_error)) +
                               L" host=" + host + L" path=" + path);
    }
    if (trace.request_opened && !trace.sent) {
        lm_log(L"ytthumb", L"send failed err=" +
                               std::to_wstring(static_cast<long long>(trace.send_error)) +
                               L" host=" + host + L" path=" + path);
    }
    if (trace.received_response && trace.status != 200) {
        lm_log(L"ytthumb", L"HTTP " + std::to_wstring(trace.status) + L" " + path);
    }
    return ok && !out.empty();
}

struct Candidate {
    std::wstring host;
    std::wstring path;
    std::wstring name; // size name used for the placeholder check
};

// Tries each candidate in order; the first validated JPEG wins and is
// written to final_path. Concurrent workers racing the same file write
// distinct temp files and the atomic replace keeps one intact image.
std::wstring ensure_cached(const std::wstring& final_path,
                           const std::vector<Candidate>& candidates)
{
    if (final_path.empty())
        return std::wstring();
    if (file_exists(final_path))
        return final_path;
    for (const Candidate& candidate : candidates) {
        std::vector<uint8_t> bytes;
        if (!http_get_jpeg(candidate.host, candidate.path, bytes)) {
            lm_log(L"ytthumb", L"GET failed " + candidate.path);
            continue;
        }
        int width = 0;
        int height = 0;
        const bool dims_ok = jpeg_dimensions(bytes, width, height);
        const bool acceptable =
            dims_ok && youtube_thumbnail_acceptable(candidate.name, width, height);
        if (!acceptable) {
            lm_log(L"ytthumb", L"GET rejected " + candidate.path + L" bytes=" +
                                   std::to_wstring(bytes.size()) + L" dims=" +
                                   std::to_wstring(width) + L"x" + std::to_wstring(height));
        }
        if (!acceptable)
            continue;
        if (lm_write_file_atomic_bytes(final_path, bytes.data(), bytes.size())) {
            lm_log(L"ytthumb", L"cached " + final_path);
            return final_path;
        }
        lm_log(L"ytthumb", L"write failed err=" +
                               std::to_wstring(static_cast<long long>(GetLastError())) +
                               L" path=" + final_path);
    }
    return std::wstring();
}

} // namespace

std::wstring ensure_youtube_video_thumbnail(const std::wstring& video_id, int edge_px)
{
    const std::wstring dir = thumbs_dir();
    if (dir.empty() || video_id.empty())
        return std::wstring();
    // Row thumbs and large covers keep separate files so a 320px row
    // download never has to serve the Player cover (and vice versa).
    const wchar_t* suffix = edge_px > 160 ? L"_lg.jpg" : L"_sm.jpg";
    const std::wstring final_path = join_path(dir, video_id + suffix);
    if (file_exists(final_path))
        return final_path;
    std::vector<Candidate> candidates;
    for (const std::wstring& name : youtube_thumbnail_candidates(edge_px)) {
        if (youtube_thumbnail_url(video_id, name).empty())
            continue;
        candidates.push_back(Candidate{
            L"i.ytimg.com", L"/vi/" + video_id + L"/" + name + L".jpg", name });
    }
    return ensure_cached(final_path, candidates);
}

std::wstring ensure_youtube_playlist_thumbnail(const std::wstring& playlist_id)
{
    const std::wstring url = youtube_playlist_cover_url(playlist_id);
    const std::wstring dir = thumbs_dir();
    if (url.empty() || dir.empty())
        return std::wstring();
    const std::wstring final_path = join_path(dir, L"pl_" + playlist_id + L".jpg");
    if (file_exists(final_path))
        return final_path;
    // The album cover is square 1200x1200; validate like maxresdefault.
    const Candidate candidate{ L"i9.ytimg.com", L"/s_p/" + playlist_id + L"/maxresdefault.jpg",
                               L"maxresdefault" };
    return ensure_cached(final_path, { candidate });
}
