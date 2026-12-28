#include "platform/radio_logos.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winhttp.h>

#include "app_version.h"
#include "platform/action_log.h"
#include "platform/util.h"

namespace {

std::atomic<unsigned long long> g_temp_counter{0};
constexpr int64_t kMissTtlSeconds = 7 * 24 * 60 * 60;

std::wstring logos_dir()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(local, L"radio"), L"logos");
    ensure_dir(dir);
    return dir;
}

std::wstring logo_cache_base(const std::wstring& dir, const std::wstring& identity)
{
    uint64_t hash = 1469598103934665603ULL;
    for (wchar_t ch : identity) {
        hash ^= static_cast<uint64_t>(ch);
        hash *= 1099511628211ULL;
    }
    wchar_t name[32];
    swprintf(name, 32, L"%016llx", static_cast<unsigned long long>(hash));
    return join_path(dir, name);
}

std::wstring lower_ascii_copy(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return value;
}

bool starts_with_http(const std::wstring& value)
{
    const std::wstring lower = lower_ascii_copy(value.substr(0, std::min<size_t>(8, value.size())));
    return lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0;
}

std::wstring trim_ws(const std::wstring& value)
{
    const size_t first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return std::wstring();
    const size_t last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::wstring upgrade_https(std::wstring url)
{
    const std::wstring lower = lower_ascii_copy(url.substr(0, std::min<size_t>(8, url.size())));
    if (lower.rfind(L"http://", 0) == 0)
        url.replace(0, 7, L"https://");
    return url;
}

bool http_get(const std::wstring& url, std::vector<uint8_t>& out, size_t max_bytes,
              const wchar_t* accept)
{
    out.clear();
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t scheme[16] = {};
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    wchar_t extra[2048] = {};
    parts.lpszScheme = scheme;
    parts.dwSchemeLength = _countof(scheme);
    parts.lpszHostName = host;
    parts.dwHostNameLength = _countof(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = _countof(path);
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = _countof(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return false;
    if ((parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS) ||
        parts.dwHostNameLength == 0)
        return false;
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    std::wstring target(path, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength > 0)
        target.append(extra, parts.dwExtraInfoLength);
    if (target.empty() || target[0] != L'/')
        return false;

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
    WinHttpSetTimeouts(session, 3500, 3500, 5000, 7000);

    HINTERNET connect = WinHttpConnect(session, host, parts.nPort, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"GET", target.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     secure ? WINHTTP_FLAG_SECURE : 0)
                : nullptr;
    bool ok = false;
    if (request) {
        const std::wstring headers = std::wstring(L"Accept: ") + (accept ? accept : L"*/*") +
                                     L"\r\n";
        if (WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()),
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX)) {
                status = 0;
            }
            if (status == 200) {
                std::vector<uint8_t> buffer(16 * 1024);
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, buffer.data(),
                                       static_cast<DWORD>(buffer.size()), &got) &&
                       got > 0) {
                    if (out.size() + got > max_bytes) {
                        ok = false;
                        break;
                    }
                    out.insert(out.end(), buffer.begin(), buffer.begin() + got);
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

bool looks_like_image(const std::vector<uint8_t>& bytes)
{
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' &&
        bytes[3] == 'G')
        return true;
    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF)
        return true;
    if (bytes.size() >= 6 &&
        (std::memcmp(bytes.data(), "GIF87a", 6) == 0 ||
         std::memcmp(bytes.data(), "GIF89a", 6) == 0))
        return true;
    if (bytes.size() >= 6 && bytes[0] == 0x00 && bytes[1] == 0x00 &&
        (bytes[2] == 0x01 || bytes[2] == 0x02) && bytes[3] == 0x00)
        return true;
    if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M')
        return true;
    if (bytes.size() >= 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
        std::memcmp(bytes.data() + 8, "WEBP", 4) == 0)
        return true;
    return false;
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
        const DWORD want =
            static_cast<DWORD>(std::min<size_t>(bytes.size() - total, 1u << 20));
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

int64_t read_miss_timestamp(const std::wstring& path)
{
    FILE* f = _wfopen(path.c_str(), L"r");
    if (!f)
        return 0;
    char buf[64] = {};
    const size_t got = std::fread(buf, 1, sizeof(buf) - 1, f);
    std::fclose(f);
    buf[got] = '\0';
    char* end = nullptr;
    const long long value = std::strtoll(buf, &end, 10);
    return end == buf ? 0 : static_cast<int64_t>(value);
}

void write_miss_timestamp(const std::wstring& path)
{
    std::string text = std::to_string(static_cast<long long>(unix_now()));
    std::vector<uint8_t> bytes(text.begin(), text.end());
    write_file_atomically(path, bytes);
}

bool download_image_to(const std::wstring& url, const std::wstring& final_path)
{
    std::vector<uint8_t> bytes;
    if (!http_get(url, bytes, 2u * 1024u * 1024u, L"image/*") || !looks_like_image(bytes)) {
        lm_log(L"radioart", L"fetch rejected " + url);
        return false;
    }
    if (!write_file_atomically(final_path, bytes)) {
        lm_log(L"radioart", L"write failed err=" +
                               std::to_wstring(static_cast<long long>(GetLastError())));
        return false;
    }
    lm_log(L"radioart", L"cached " + final_path);
    return true;
}

std::wstring tunein_logo_url(const std::wstring& station_name)
{
    if (station_name.empty())
        return std::wstring();
    const std::wstring url = L"https://opml.radiotime.com" + tunein_search_api_path(station_name);
    std::vector<uint8_t> bytes;
    if (!http_get(url, bytes, 512u * 1024u, L"application/json"))
        return std::wstring();
    const std::string body(bytes.begin(), bytes.end());
    std::vector<TuneInStation> stations;
    if (!parse_tunein_search_json(body, stations))
        return std::wstring();
    std::wstring image = pick_tunein_logo_url(station_name, stations);
    if (image.empty())
        return std::wstring();
    return upgrade_https(image);
}

std::wstring url_origin_and_dir(const std::wstring& url, std::wstring& directory)
{
    const size_t scheme = url.find(L"://");
    if (scheme == std::wstring::npos)
        return std::wstring();
    const size_t authority_end = url.find_first_of(L"/?#", scheme + 3);
    const std::wstring origin =
        url.substr(0, authority_end == std::wstring::npos ? url.size() : authority_end);
    std::wstring path = authority_end == std::wstring::npos ? std::wstring()
                                                             : url.substr(authority_end);
    const size_t frag = path.find(L'#');
    if (frag != std::wstring::npos)
        path.resize(frag);
    const size_t query = path.find(L'?');
    if (query != std::wstring::npos)
        path.resize(query);
    if (path.empty() || path[0] != L'/')
        path = L"/";
    const size_t slash = path.rfind(L'/');
    directory = origin + (slash == std::wstring::npos ? L"/" : path.substr(0, slash + 1));
    return origin;
}

std::wstring html_unescape_amp(std::wstring value)
{
    size_t pos = 0;
    while ((pos = value.find(L"&amp;", pos)) != std::wstring::npos) {
        value.replace(pos, 5, L"&");
        pos += 1;
    }
    return value;
}

std::wstring resolve_url(const std::wstring& origin, const std::wstring& directory,
                         const std::wstring& href_raw)
{
    const std::wstring href = html_unescape_amp(trim_ws(href_raw));
    if (href.empty())
        return std::wstring();
    const std::wstring lower = lower_ascii_copy(href);
    if (href.rfind(L"//", 0) == 0) {
        const size_t scheme = origin.find(L":");
        return (scheme == std::wstring::npos ? std::wstring(L"https") : origin.substr(0, scheme)) +
               L":" + href;
    }
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0)
        return href;
    if (href[0] == L'/')
        return origin + href;
    return directory + href;
}

bool extract_attr(const std::wstring& tag, const std::wstring& attr, std::wstring& value_out)
{
    const std::wstring lower_tag = lower_ascii_copy(tag);
    const std::wstring needle = attr + L"=";
    size_t pos = 0;
    while ((pos = lower_tag.find(needle, pos)) != std::wstring::npos) {
        const size_t attr_start = pos;
        pos += needle.size();
        if (attr_start > 0) {
            const wchar_t prev = lower_tag[attr_start - 1];
            if (prev != L' ' && prev != L'\t' && prev != L'\r' && prev != L'\n')
                continue;
        }
        while (pos < tag.size() && (tag[pos] == L' ' || tag[pos] == L'\t'))
            ++pos;
        if (pos >= tag.size())
            return false;
        const wchar_t quote = tag[pos];
        if (quote == L'"' || quote == L'\'') {
            const size_t end = tag.find(quote, pos + 1);
            if (end == std::wstring::npos)
                return false;
            value_out = tag.substr(pos + 1, end - pos - 1);
            return true;
        }
        size_t end = pos;
        while (end < tag.size() && tag[end] != L' ' && tag[end] != L'\t' && tag[end] != L'/' &&
               tag[end] != L'>')
            ++end;
        if (end == pos)
            return false;
        value_out = tag.substr(pos, end - pos);
        return true;
    }
    return false;
}

std::vector<std::wstring> homepage_icon_candidates(const std::wstring& homepage)
{
    std::vector<std::wstring> candidates;
    if (!starts_with_http(homepage))
        return candidates;
    std::wstring directory;
    const std::wstring origin = url_origin_and_dir(homepage, directory);
    if (origin.empty())
        return candidates;
    std::vector<uint8_t> html_bytes;
    if (http_get(homepage, html_bytes, 512u * 1024u, L"text/html,application/xhtml+xml")) {
        std::wstring html(html_bytes.begin(), html_bytes.end());
        std::wstring lower_html = lower_ascii_copy(html);
        size_t pos = 0;
        while ((pos = lower_html.find(L"<link", pos)) != std::wstring::npos) {
            const size_t end = lower_html.find(L'>', pos);
            if (end == std::wstring::npos)
                break;
            const std::wstring tag = html.substr(pos, end - pos + 1);
            pos = end + 1;
            std::wstring rel, href;
            if (!extract_attr(tag, L"rel", rel) || !extract_attr(tag, L"href", href))
                continue;
            const std::wstring rel_lower = lower_ascii_copy(rel);
            if (rel_lower.find(L"icon") == std::wstring::npos)
                continue;
            const std::wstring resolved = resolve_url(origin, directory, href);
            if (starts_with_http(resolved) &&
                std::find(candidates.begin(), candidates.end(), resolved) == candidates.end())
                candidates.push_back(resolved);
            if (candidates.size() >= 5)
                break;
        }
    }
    const std::wstring fallback = origin + L"/favicon.ico";
    if (std::find(candidates.begin(), candidates.end(), fallback) == candidates.end())
        candidates.push_back(fallback);
    return candidates;
}

} // namespace

std::wstring ensure_radio_logo(const RadioArtworkRequest& request)
{
    const std::wstring favicon = trim_ws(request.favicon_url);
    const std::wstring homepage = trim_ws(request.homepage);
    const std::wstring name = trim_ws(request.name);
    const std::wstring stream = trim_ws(request.stream_url);
    if (!starts_with_http(favicon) && !starts_with_http(homepage) && name.empty())
        return std::wstring();
    const std::wstring dir = logos_dir();
    if (dir.empty())
        return std::wstring();
    const std::wstring identity = !stream.empty() ? stream
                                   : !homepage.empty() ? homepage
                                   : favicon;
    const std::wstring base = logo_cache_base(dir, identity);
    const std::wstring image_path = base + L".img";
    const std::wstring miss_path = base + L".miss";
    if (file_exists(image_path))
        return image_path;
    const int64_t miss_ts = read_miss_timestamp(miss_path);
    if (miss_ts > 0 && unix_now() - miss_ts < kMissTtlSeconds)
        return std::wstring();
    if (miss_ts > 0)
        DeleteFileW(miss_path.c_str());

    if (starts_with_http(favicon)) {
        if (download_image_to(favicon, image_path)) {
            DeleteFileW(miss_path.c_str());
            return image_path;
        }
    }
    if (!name.empty()) {
        const std::wstring tunein_image = tunein_logo_url(name);
        if (!tunein_image.empty() && download_image_to(tunein_image, image_path)) {
            DeleteFileW(miss_path.c_str());
            return image_path;
        }
    }
    if (starts_with_http(homepage)) {
        const std::vector<std::wstring> candidates = homepage_icon_candidates(homepage);
        for (const std::wstring& candidate : candidates) {
            if (download_image_to(candidate, image_path)) {
                DeleteFileW(miss_path.c_str());
                return image_path;
            }
        }
    }
    write_miss_timestamp(miss_path);
    if (!name.empty())
        lm_log(L"radioart", L"no logo for " + name);
    return std::wstring();
}

std::wstring ensure_radio_logo(const std::wstring& favicon_url)
{
    RadioArtworkRequest request;
    request.favicon_url = favicon_url;
    request.stream_url = trim_ws(favicon_url);
    return ensure_radio_logo(request);
}
