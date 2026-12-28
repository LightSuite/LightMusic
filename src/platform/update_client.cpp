#include "platform/update_client.h"

#include <algorithm>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <bcrypt.h>
#include <winhttp.h>

#include "app_version.h"
#include "platform/action_log.h"
#include "platform/util.h"

namespace {

constexpr const wchar_t* kApiHost = L"api.github.com";
constexpr const wchar_t* kLatestPath = L"/repos/LightSuite/LightMusic/releases/latest";
constexpr const wchar_t* kUserAgent = L"LightMusic/" LIGHTMUSIC_VERSION_WIDE;

HINTERNET open_session()
{
    HINTERNET session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        return nullptr;
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    WinHttpSetTimeouts(session, 8000, 8000, 10000, 15000);
    return session;
}

bool query_status(HINTERNET request, DWORD& status)
{
    status = 0;
    DWORD status_size = sizeof(status);
    return WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                               WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                               WINHTTP_NO_HEADER_INDEX) != FALSE;
}

std::wstring http_error_message(DWORD status)
{
    if (status == 404)
        return L"No published release was found.";
    if (status == 403)
        return L"GitHub update check was rate-limited. Try again later.";
    return L"Could not check for updates (HTTP " + std::to_wstring(status) + L").";
}

bool http_get_small(const std::wstring& path, std::string& body, std::wstring& error_out)
{
    body.clear();
    error_out.clear();
    HINTERNET session = open_session();
    if (!session) {
        error_out = L"Could not reach the update server.";
        return false;
    }
    HINTERNET connect = WinHttpConnect(session, kApiHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    DWORD status = 0;
    if (request) {
        const wchar_t* headers =
            L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
        if (WinHttpSendRequest(request, headers, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            query_status(request, status);
            if (status == 200) {
                const size_t kMaxBytes = 1024u * 1024u;
                std::vector<char> buffer(16 * 1024);
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, buffer.data(),
                                       static_cast<DWORD>(buffer.size()), &got) &&
                       got > 0) {
                    if (body.size() + got > kMaxBytes) {
                        ok = false;
                        error_out = L"Update response was too large.";
                        break;
                    }
                    body.append(buffer.data(), got);
                }
                if (ok && body.empty()) {
                    ok = false;
                    error_out = L"Update server returned an empty response.";
                }
            } else {
                error_out = http_error_message(status);
            }
        } else if (error_out.empty()) {
            error_out = L"Could not reach the update server.";
        }
    } else if (error_out.empty()) {
        error_out = L"Could not reach the update server.";
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    return ok;
}

bool parse_https_url(const std::wstring& url, std::wstring& host, std::wstring& target)
{
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t scheme[16] = {};
    wchar_t host_buf[256] = {};
    wchar_t path[2048] = {};
    wchar_t extra[2048] = {};
    parts.lpszScheme = scheme;
    parts.dwSchemeLength = _countof(scheme);
    parts.lpszHostName = host_buf;
    parts.dwHostNameLength = _countof(host_buf);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = _countof(path);
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = _countof(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return false;
    if (parts.nScheme != INTERNET_SCHEME_HTTPS || parts.dwHostNameLength == 0)
        return false;
    host.assign(host_buf, parts.dwHostNameLength);
    target.assign(path, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength > 0)
        target.append(extra, parts.dwExtraInfoLength);
    if (target.empty() || target[0] != L'/')
        target.insert(target.begin(), L'/');
    return true;
}

std::wstring sha256_file_hex(const std::wstring& path)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::wstring result;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return result;
    DWORD hash_len = 0;
    DWORD got = 0;
    if (BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, reinterpret_cast<PUCHAR>(&hash_len),
                          sizeof(hash_len), &got, 0) >= 0 &&
        hash_len > 0 && hash_len <= 64 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        bool ok = file != INVALID_HANDLE_VALUE;
        std::vector<unsigned char> buffer(64 * 1024);
        DWORD read = 0;
        while (ok && ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read,
                              nullptr) &&
               read > 0) {
            if (BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), read, 0) < 0) {
                ok = false;
                break;
            }
            if (read < buffer.size())
                break;
        }
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        unsigned char digest[64] = {};
        if (ok && BCryptFinishHash(hash, digest, hash_len, 0) >= 0) {
            static const wchar_t* kHex = L"0123456789abcdef";
            result.reserve(hash_len * 2);
            for (DWORD i = 0; i < hash_len; ++i) {
                result.push_back(kHex[digest[i] >> 4]);
                result.push_back(kHex[digest[i] & 0x0F]);
            }
        }
    }
    if (hash)
        BCryptDestroyHash(hash);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    return result;
}

bool file_has_pe_magic(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    unsigned char magic[2] = {};
    DWORD got = 0;
    const bool ok = ReadFile(h, magic, 2, &got, nullptr) && got == 2 && magic[0] == 'M' &&
                    magic[1] == 'Z';
    CloseHandle(h);
    return ok;
}

bool write_all(HANDLE file, const char* data, size_t size)
{
    size_t total = 0;
    while (total < size) {
        const DWORD want =
            static_cast<DWORD>(std::min<size_t>(size - total, 1u << 20));
        DWORD written = 0;
        if (!WriteFile(file, data + total, want, &written, nullptr) || written == 0)
            return false;
        total += written;
    }
    return true;
}

} // namespace

std::wstring update_download_path(const UpdateRelease& release)
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(local, L"updates");
    if (!ensure_dir(dir))
        return std::wstring();
    return join_path(dir, update_installer_file_name(release));
}

bool fetch_latest_release(UpdateRelease& out, std::wstring& error_out)
{
    out = UpdateRelease{};
    error_out.clear();
    std::string body;
    if (!http_get_small(kLatestPath, body, error_out)) {
        lm_log(L"update", L"check failed: " + error_out);
        return false;
    }
    UpdateRelease parsed;
    std::wstring parse_error;
    if (!parse_github_latest_release_json(body, parsed, &parse_error)) {
        error_out = parse_error.empty() ? L"Update server returned an invalid response."
                                        : parse_error;
        lm_log(L"update", L"parse failed: " + error_out);
        return false;
    }
    out = parsed;
    lm_log(L"update", L"latest=" + out.version);
    return true;
}

bool download_update_installer(
    const UpdateRelease& release, const std::wstring& dest_path,
    const std::function<bool(uint64_t received, uint64_t total)>& on_progress,
    std::wstring& error_out)
{
    error_out.clear();
    if (!release.found || release.setup_url.empty() || dest_path.empty()) {
        error_out = L"No installer URL is available.";
        return false;
    }
    std::wstring host;
    std::wstring target;
    if (!parse_https_url(release.setup_url, host, target)) {
        error_out = L"The installer URL is not a valid HTTPS address.";
        return false;
    }
    const std::wstring dir = parent_dir_of(dest_path);
    if (!dir.empty() && !ensure_dir(dir)) {
        error_out = L"Could not create the update download folder.";
        return false;
    }
    const std::wstring part_path = dest_path + L".part";
    DeleteFileW(part_path.c_str());

    HINTERNET session = open_session();
    if (!session) {
        error_out = L"Could not reach the update server.";
        return false;
    }
    HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    DWORD status = 0;
    uint64_t received = 0;
    uint64_t total = release.size_bytes;
    if (request) {
        const wchar_t* headers = L"Accept: */*\r\n";
        if (WinHttpSendRequest(request, headers, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            query_status(request, status);
            if (status == 200) {
                DWORD content_len = 0;
                DWORD len_size = sizeof(content_len);
                if (WinHttpQueryHeaders(request,
                                        WINHTTP_QUERY_CONTENT_LENGTH |
                                            WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &content_len, &len_size,
                                        WINHTTP_NO_HEADER_INDEX) &&
                    content_len > 0) {
                    total = content_len;
                }
                HANDLE file = CreateFileW(part_path.c_str(), GENERIC_WRITE, 0, nullptr,
                                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file == INVALID_HANDLE_VALUE) {
                    error_out = L"Could not save the update installer.";
                } else {
                    std::vector<char> buffer(64 * 1024);
                    DWORD got = 0;
                    ok = true;
                    if (on_progress && !on_progress(0, total)) {
                        ok = false;
                        error_out = L"Download cancelled.";
                    }
                    while (ok && WinHttpReadData(request, buffer.data(),
                                                 static_cast<DWORD>(buffer.size()), &got) &&
                           got > 0) {
                        if (!write_all(file, buffer.data(), got)) {
                            ok = false;
                            error_out = L"Could not save the update installer.";
                            break;
                        }
                        received += got;
                        if (received > 300ULL * 1024ULL * 1024ULL) {
                            ok = false;
                            error_out = L"The update installer is unexpectedly large.";
                            break;
                        }
                        if (on_progress && !on_progress(received, total)) {
                            ok = false;
                            error_out = L"Download cancelled.";
                            break;
                        }
                    }
                    if (ok && received == 0) {
                        ok = false;
                        error_out = L"The update download was empty.";
                    }
                    CloseHandle(file);
                }
            } else {
                error_out = L"Could not download the update (HTTP " + std::to_wstring(status) +
                            L").";
            }
        } else if (error_out.empty()) {
            error_out = L"Could not reach the update server.";
        }
    } else if (error_out.empty()) {
        error_out = L"Could not reach the update server.";
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    if (ok && release.size_bytes > 0 && received != release.size_bytes) {
        ok = false;
        error_out = L"The downloaded installer is incomplete.";
    }
    if (ok && !file_has_pe_magic(part_path)) {
        ok = false;
        error_out = L"The downloaded file is not a valid installer.";
    }
    if (ok && !release.sha256.empty()) {
        const std::wstring actual = sha256_file_hex(part_path);
        if (actual != release.sha256) {
            ok = false;
            error_out = L"The downloaded installer failed verification.";
        }
    }
    if (!ok) {
        DeleteFileW(part_path.c_str());
        lm_log(L"update", L"download failed: " + error_out);
        return false;
    }
    if (on_progress)
        on_progress(received, total > 0 ? total : received);
    if (!MoveFileExW(part_path.c_str(), dest_path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(part_path.c_str());
        error_out = L"Could not finalize the downloaded installer.";
        return false;
    }
    lm_log(L"update", L"downloaded " + dest_path);
    return true;
}
