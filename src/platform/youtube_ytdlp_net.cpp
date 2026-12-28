#include <winsock2.h>
#include <ws2tcpip.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <atomic>
#include <windows.h>
#include <iphlpapi.h>
#include <winhttp.h>

#include <cwchar>
#include <mutex>
#include <string>
#include <vector>

#include "youtube_ytdlp_internal.h"
#include "format.h"
#include "platform/action_log.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

namespace youtube_ytdlp_detail {

constexpr const wchar_t* kYtDlpDownloadUrl =
    L"https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe";

std::mutex g_download_mutex;

// min_bytes guards against saving an error page as the payload; small
// text payloads (checksums, plugin sources) pass a lower bound explicitly.
bool winhttp_download(const std::wstring& url, const std::wstring& dest, std::wstring& error,
                      unsigned long long min_bytes)
{
    const size_t scheme = url.find(L"://");
    if (scheme == std::wstring::npos) {
        error = L"Invalid download URL.";
        return false;
    }
    const std::wstring host_part = url.substr(scheme + 3);
    const size_t slash = host_part.find(L'/');
    if (slash == std::wstring::npos) {
        error = L"Invalid download URL.";
        return false;
    }
    const std::wstring host = host_part.substr(0, slash);
    const std::wstring path = host_part.substr(slash);

    // One full attempt on one session access type. AUTOMATIC_PROXY relies
    // on WPAD, which fails or stalls on machines without a discovery
    // server, so a failed attempt is retried on a default-proxy session
    // before giving up (previously the fallback only ran when WinHttpOpen
    // itself failed, never when connect/send failed).
    auto attempt_with = [&](DWORD access_type) -> bool {
        HINTERNET session = WinHttpOpen(L"LightMusic/1.0", access_type, WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) {
            lm_log(L"ytdlp", L"winhttp open failed err=" +
                                 std::to_wstring(static_cast<long long>(GetLastError())) +
                                 L" host=" + host);
            return false;
        }
        DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
        WinHttpSetTimeouts(session, 15000, 15000, 30000, 60000);

        HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        HINTERNET request =
            connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         WINHTTP_FLAG_SECURE)
                    : nullptr;
        bool ok = false;
        if (!request) {
            lm_log(L"ytdlp", L"winhttp connect/open-request failed err=" +
                                 std::to_wstring(static_cast<long long>(GetLastError())) +
                                 L" host=" + host);
        } else if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                       WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                   !WinHttpReceiveResponse(request, nullptr)) {
            lm_log(L"ytdlp", L"winhttp send/receive failed err=" +
                                 std::to_wstring(static_cast<long long>(GetLastError())) +
                                 L" host=" + host + L" path=" + path);
        } else {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX)) {
                status = 0;
            }
            if (status != 200) {
                lm_log(L"ytdlp", L"winhttp HTTP " + std::to_wstring(status) + L" " + path);
            } else {
                const std::wstring part = dest + L".part";
                HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    unsigned long long total = 0;
                    std::vector<char> buffer(64 * 1024);
                    DWORD got = 0;
                    bool write_ok = true;
                    while (WinHttpReadData(request, buffer.data(),
                                           static_cast<DWORD>(buffer.size()), &got) &&
                           got > 0) {
                        DWORD wrote = 0;
                        if (!WriteFile(file, buffer.data(), got, &wrote, nullptr) ||
                            wrote != got) {
                            write_ok = false;
                            break;
                        }
                        total += got;
                    }
                    CloseHandle(file);
                    if (write_ok && total >= min_bytes &&
                        MoveFileExW(part.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                        ok = true;
                    } else {
                        lm_log(L"ytdlp", L"winhttp body rejected bytes=" +
                                             std::to_wstring(total) + L" min=" +
                                             std::to_wstring(min_bytes) + L" " + path);
                        DeleteFileW(part.c_str());
                    }
                }
            }
        }
        if (request)
            WinHttpCloseHandle(request);
        if (connect)
            WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return ok;
    };

    if (attempt_with(WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY))
        return true;
    if (attempt_with(WINHTTP_ACCESS_TYPE_DEFAULT_PROXY))
        return true;
    if (error.empty())
        error = L"Could not download yt-dlp from GitHub.";
    return false;
}

std::wstring ensure_ytdlp(std::wstring& error)
{
    error.clear();
    std::wstring found = find_ytdlp_path();
    if (!found.empty())
        return found;
    std::lock_guard<std::mutex> lock(g_download_mutex);
    found = find_ytdlp_path();
    if (!found.empty())
        return found;
    const std::wstring tools = youtube_tools_dir();
    if (tools.empty()) {
        error = L"YouTube: could not create the tools folder.";
        return std::wstring();
    }
    const std::wstring dest = join_path(tools, L"yt-dlp.exe");
    std::wstring download_error;
    if (!winhttp_download(kYtDlpDownloadUrl, dest, download_error)) {
        error = download_error.empty() ? L"YouTube: could not download yt-dlp."
                                       : L"YouTube: " + download_error;
        return std::wstring();
    }
    return dest;
}

std::vector<EgressEndpoint> load_endpoints()
{
    std::vector<EgressEndpoint> endpoints;
    std::vector<std::wstring> v4;
    std::vector<std::wstring> v6;
    static std::once_flag wsa_once;
    std::call_once(wsa_once, []() {
        WSADATA data{};
        WSAStartup(MAKEWORD(2, 2), &data);
    });
    ULONG buf_size = 0;
    if (GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, nullptr, &buf_size) ==
            ERROR_BUFFER_OVERFLOW &&
        buf_size > 0) {
        std::vector<char> buf(buf_size);
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        if (GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &buf_size) ==
            ERROR_SUCCESS) {
            for (auto* a = adapters; a; a = a->Next) {
                for (auto* addr = a->FirstUnicastAddress; addr; addr = addr->Next) {
                    if (addr->Address.lpSockaddr == nullptr)
                        continue;
                    const sockaddr* sa = addr->Address.lpSockaddr;
                    wchar_t text[64] = {};
                    DWORD tlen = static_cast<DWORD>(std::size(text));
                    const DWORD addr_len = sa->sa_family == AF_INET
                                               ? static_cast<DWORD>(sizeof(sockaddr_in))
                                               : static_cast<DWORD>(sizeof(sockaddr_in6));
                    if (WSAAddressToStringW(const_cast<sockaddr*>(sa), addr_len, nullptr, text,
                                            &tlen) != 0)
                        continue;
                    const std::wstring ip(text);
                    if (sa->sa_family == AF_INET) {
                        // Skip loopback/unspecified and the 100.64.0.0/10
                        // CGNAT range (Tailscale overlay addresses would
                        // egress via the overlay, not the physical NIC).
                        bool cgnat = false;
                        if (ip.rfind(L"100.", 0) == 0) {
                            const int second = _wtoi(ip.substr(4).c_str());
                            cgnat = second >= 64 && second <= 127;
                        }
                        if (!cgnat && ip.rfind(L"127.", 0) != 0 && ip != L"0.0.0.0")
                            v4.push_back(ip);
                    } else if (sa->sa_family == AF_INET6) {
                        // Global unicast only: skip loopback/link-local/ULA.
                        // WSAAddressToStringW brackets IPv6 literals.
                        std::wstring bare = ip;
                        if (bare.size() > 2 && bare.front() == L'[' && bare.back() == L']')
                            bare = bare.substr(1, bare.size() - 2);
                        if (bare.size() > 1 && bare[0] >= L'2' && bare[0] <= L'3')
                            v6.push_back(bare);
                    }
                }
            }
        }
    }
    auto push_addr = [&endpoints](const std::wstring& ip) {
        for (const auto& e : endpoints)
            if (!e.is_proxy && e.value == ip)
                return;
        endpoints.push_back(EgressEndpoint{ false, ip });
    };
    for (const auto& ip : v4)
        push_addr(ip);
    for (const auto& ip : v6)
        push_addr(ip);

    const std::wstring local = local_app_data_dir();
    if (!local.empty()) {
        const std::wstring path = join_path(join_path(local, L"youtube"), L"proxies.txt");
        std::string bytes;
        if (lm_read_file_bytes(path, bytes)) {
            const std::wstring text = lm_utf8_to_wide(bytes);
            size_t pos = 0;
            while (pos < text.size()) {
                const size_t eol = text.find(L'\n', pos);
                std::wstring line = trim_ws(text.substr(
                    pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos));
                pos = eol == std::wstring::npos ? text.size() : eol + 1;
                if (!line.empty() && line[0] != L'#')
                    endpoints.push_back(EgressEndpoint{ true, line });
            }
        }
    }
    return endpoints;
}

std::atomic<size_t> g_egress_index{0};

size_t egress_index_load()
{
    return g_egress_index.load();
}

void egress_index_advance()
{
    g_egress_index.fetch_add(1);
}

EgressEndpoint current_endpoint(const std::vector<EgressEndpoint>& endpoints)
{
    if (endpoints.empty())
        return EgressEndpoint{};
    return endpoints[g_egress_index.load() % endpoints.size()];
}

bool winhttp_post_text(const wchar_t* host, const wchar_t* path, const std::string& body,
                       const std::wstring& proxy_url, std::string& response,
                       std::wstring& error)
{
    response.clear();
    HINTERNET session = nullptr;
    const wchar_t* kAgent =
        L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
        L"Chrome/131.0.0.0 Safari/537.36";
    if (!proxy_url.empty()) {
        std::wstring named = proxy_url;
        const size_t scheme = named.find(L"://");
        if (scheme != std::wstring::npos)
            named = named.substr(scheme + 3);
        session = WinHttpOpen(kAgent, WINHTTP_ACCESS_TYPE_NAMED_PROXY, named.c_str(),
                              WINHTTP_NO_PROXY_BYPASS, 0);
    } else {
        session = WinHttpOpen(kAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session)
            session = WinHttpOpen(kAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        error = L"YouTube: could not start the search request.";
        return false;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 20000);
    HINTERNET connect = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"POST", path, nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    DWORD status = 0;
    if (request) {
        const std::wstring headers = L"Content-Type: application/json\r\n";
        if (WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()),
                               const_cast<char*>(body.data()),
                               static_cast<DWORD>(body.size()),
                               static_cast<DWORD>(body.size()), 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX))
                status = 0;
            if (status == 200) {
                const size_t kMaxBytes = 4u * 1024u * 1024u;
                std::vector<char> buffer(32 * 1024);
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, buffer.data(),
                                       static_cast<DWORD>(buffer.size()), &got) &&
                       got > 0) {
                    if (response.size() + got > kMaxBytes) {
                        ok = false;
                        break;
                    }
                    response.append(buffer.data(), got);
                }
            }
        }
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (!ok) {
        error = (status != 0 && status != 200)
                    ? L"YouTube search failed (HTTP " + std::to_wstring(status) + L")."
                    : L"YouTube search request failed.";
        return false;
    }
    return true;
}

std::string json_escape_utf8(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    static const char* kHex = "0123456789ABCDEF";
    for (const unsigned char c : s) {
        if (c == '"')
            out += "\\\"";
        else if (c == '\\')
            out += "\\\\";
        else if (c < 0x20) {
            out += "\\u00";
            out += kHex[(c >> 4) & 0xF];
            out += kHex[c & 0xF];
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

double parse_length_text(const std::wstring& text)
{
    double total = 0.0;
    size_t pos = 0;
    bool any = false;
    while (pos < text.size()) {
        const size_t colon = text.find(L':', pos);
        const std::wstring part =
            text.substr(pos, colon == std::wstring::npos ? std::wstring::npos : colon - pos);
        wchar_t* end = nullptr;
        const double v = wcstod(part.c_str(), &end);
        if (!end || end == part.c_str() || *end != L'\0')
            return 0.0;
        total = total * 60.0 + v;
        any = true;
        if (colon == std::wstring::npos)
            break;
        pos = colon + 1;
    }
    return any ? total : 0.0;
}

} // namespace youtube_ytdlp_detail

using namespace youtube_ytdlp_detail;

std::wstring youtube_cache_dir()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(local, L"youtube"), L"cache");
    ensure_dir(dir);
    return dir;
}

std::wstring youtube_tools_dir()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(local, L"youtube"), L"tools");
    ensure_dir(dir);
    return dir;
}

std::wstring find_ytdlp_path()
{
    const std::wstring beside = join_path(exe_dir(), L"yt-dlp.exe");
    if (file_exists(beside))
        return beside;
    const std::wstring tools = youtube_tools_dir();
    if (!tools.empty()) {
        const std::wstring bundled = join_path(tools, L"yt-dlp.exe");
        if (file_exists(bundled))
            return bundled;
    }
    return find_in_path(L"yt-dlp.exe");
}
