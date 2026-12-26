#include "radio_browser.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <string>
#include <vector>

#include "app_version.h"
#include "platform/util.h"

namespace {

bool http_get(const std::wstring& host, const std::wstring& path, std::string& body,
              std::wstring& error)
{
    body.clear();
    HINTERNET session = WinHttpOpen(L"LightMusic/" LIGHTMUSIC_VERSION_WIDE,
                                    WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(L"LightMusic/" LIGHTMUSIC_VERSION_WIDE,
                              WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        error = L"Could not start the radio search.";
        return false;
    }
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 20000);

    HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    DWORD status = 0;
    if (request) {
        const std::wstring headers = L"Accept: application/json\r\n";
        if (WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()),
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX)) {
                status = 0;
            }
            if (status == 200) {
                const size_t kMaxBytes = 4u * 1024u * 1024u;
                std::vector<char> buffer(32 * 1024);
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()),
                                       &got) &&
                       got > 0) {
                    if (body.size() + got > kMaxBytes) {
                        ok = false;
                        break;
                    }
                    body.append(buffer.data(), got);
                }
            }
        }
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (ok)
        return true;
    if (status != 0 && status != 200)
        error = L"Radio search failed (HTTP " + std::to_wstring(status) + L").";
    else if (error.empty())
        error = L"Could not reach the radio directory.";
    return false;
}

} // namespace

bool search_radio_stations(const std::wstring& query,
                           std::vector<RadioStationResult>& results_out,
                           std::wstring& error_out, int limit, int offset)
{
    results_out.clear();
    error_out.clear();
    const std::wstring path = radio_search_api_path(query, limit, offset);
    static const wchar_t* const kHosts[] = {
        L"all.api.radio-browser.info",
        L"de1.api.radio-browser.info",
    };
    std::string body;
    std::wstring last_error;
    for (const wchar_t* host : kHosts) {
        std::wstring error;
        if (http_get(host, path, body, error) && !body.empty()) {
            if (parse_radio_search_json(body, results_out))
                return true;
            error_out = L"Radio: invalid directory response.";
            return false;
        }
        if (!error.empty())
            last_error = error;
    }
    error_out = last_error.empty() ? L"Could not reach the radio directory." : last_error;
    return false;
}
