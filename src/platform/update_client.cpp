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

#include "app_version.h"
#include "platform/action_log.h"
#include "platform/http_client.h"
#include "platform/util.h"

namespace {

constexpr const wchar_t* kApiHost = L"api.github.com";
constexpr const wchar_t* kLatestPath = L"/repos/LightSuite/LightMusic/releases/latest";
constexpr const wchar_t* kUserAgent = L"LightMusic/" LIGHTMUSIC_VERSION_WIDE;
const http_client::Timeouts kUpdateTimeouts{ 8000, 8000, 10000, 15000 };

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
    http_client::GetOptions options;
    options.user_agent = kUserAgent;
    options.timeouts = kUpdateTimeouts;
    options.headers =
        L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    options.max_bytes = 1024u * 1024u;
    options.buffer_size = 16 * 1024;
    http_client::GetTrace trace;
    const bool ok = http_client::http_get(kApiHost, path, INTERNET_DEFAULT_HTTPS_PORT, true,
                                          options, body, &trace);
    if (ok) {
        if (body.empty()) {
            error_out = L"Update server returned an empty response.";
            return false;
        }
        return true;
    }
    if (trace.max_bytes_exceeded)
        error_out = L"Update response was too large.";
    else if (trace.received_response)
        error_out = http_error_message(trace.status);
    else
        error_out = L"Could not reach the update server.";
    return false;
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
    http_client::UrlParts parts;
    if (!http_client::parse_url(release.setup_url, true, true, parts)) {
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

    http_client::GetOptions options;
    options.user_agent = kUserAgent;
    options.timeouts = kUpdateTimeouts;
    options.headers = L"Accept: */*\r\n";
    options.buffer_size = 64 * 1024;

    uint64_t received = 0;
    uint64_t total = release.size_bytes;
    HANDLE file = INVALID_HANDLE_VALUE;
    auto on_begin = [&](const http_client::StreamInfo& info) -> bool {
        if (info.content_length > 0)
            total = info.content_length;
        file = CreateFileW(part_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            error_out = L"Could not save the update installer.";
            return false;
        }
        if (on_progress && !on_progress(0, total)) {
            error_out = L"Download cancelled.";
            return false;
        }
        return true;
    };
    auto on_chunk = [&](const char* data, size_t size, uint64_t cumulative) -> bool {
        if (!write_all(file, data, size)) {
            error_out = L"Could not save the update installer.";
            return false;
        }
        if (cumulative > 300ULL * 1024ULL * 1024ULL) {
            error_out = L"The update installer is unexpectedly large.";
            return false;
        }
        if (on_progress && !on_progress(cumulative, total)) {
            error_out = L"Download cancelled.";
            return false;
        }
        return true;
    };
    http_client::GetTrace trace;
    bool ok = http_client::http_get_stream(parts.host, parts.target, INTERNET_DEFAULT_HTTPS_PORT,
                                           true, options, on_begin, on_chunk, received, &trace);
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    if (!trace.session_opened) {
        error_out = L"Could not reach the update server.";
        return false;
    }
    if (ok) {
        if (received == 0) {
            ok = false;
            error_out = L"The update download was empty.";
        }
    } else if (error_out.empty()) {
        if (trace.received_response) {
            error_out = L"Could not download the update (HTTP " + std::to_wstring(trace.status) +
                        L").";
        } else {
            error_out = L"Could not reach the update server.";
        }
    }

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
