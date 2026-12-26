#include "platform/youtube_thumbnails.h"

#include <algorithm>
#include <atomic>
#include <cstdio>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winhttp.h>

#include <string>
#include <vector>

#include "app_version.h"
#include "core/youtube.h"
#include "platform/action_log.h"
#include "platform/util.h"

namespace {

std::atomic<unsigned long long> g_temp_counter{0};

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
    HINTERNET session = WinHttpOpen(L"LightMusic/" LIGHTMUSIC_VERSION_WIDE,
                                    WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(L"LightMusic/" LIGHTMUSIC_VERSION_WIDE,
                              WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        return false;
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    WinHttpSetTimeouts(session, 8000, 8000, 10000, 15000);

    HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    if (!request) {
        lm_log(L"ytthumb", L"open-request/connect failed err=" +
                               std::to_wstring(static_cast<long long>(GetLastError())) +
                               L" host=" + host + L" path=" + path);
    }
    if (request) {
        const wchar_t* headers = L"Accept: image/jpeg\r\n";
        const BOOL sent =
            WinHttpSendRequest(request, headers, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        const DWORD send_err = sent ? 0 : GetLastError();
        if (!sent) {
            lm_log(L"ytthumb", L"send failed err=" +
                                   std::to_wstring(static_cast<long long>(send_err)) +
                                   L" host=" + host + L" path=" + path);
        }
        if (sent && WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX)) {
                status = 0;
            }
            if (status != 200) {
                lm_log(L"ytthumb", L"HTTP " + std::to_wstring(status) + L" " + path);
            }
            if (status == 200) {
                const size_t kMaxBytes = 8u * 1024u * 1024u;
                std::vector<char> buffer(32 * 1024);
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, buffer.data(),
                                       static_cast<DWORD>(buffer.size()), &got) &&
                       got > 0) {
                    if (out.size() + got > kMaxBytes) {
                        ok = false;
                        break;
                    }
                    out.insert(out.end(), buffer.data(), buffer.data() + got);
                }
            }
        }
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok && !out.empty();
}

bool write_file_atomically(const std::wstring& final_path, const std::vector<uint8_t>& bytes)
{
    const unsigned long long n = g_temp_counter.fetch_add(1);
    wchar_t tmp_name[64];
    _snwprintf_s(tmp_name, _countof(tmp_name), _TRUNCATE, L".dl%llu.tmp", n);
    const std::wstring tmp_path = final_path + tmp_name;
    HANDLE h = CreateFileW(tmp_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    size_t total = 0;
    bool ok = true;
    while (total < bytes.size()) {
        const DWORD want = static_cast<DWORD>(
            std::min<size_t>(bytes.size() - total, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(h, bytes.data() + total, want, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        total += written;
    }
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    if (!MoveFileExW(tmp_path.c_str(), final_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    return true;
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
        if (write_file_atomically(final_path, bytes)) {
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
