#include "radio_browser.h"

#include <string>
#include <vector>

#include "app_version.h"
#include "platform/http_client.h"

namespace {

bool http_get(const std::wstring& host, const std::wstring& path, std::string& body,
              std::wstring& error)
{
    body.clear();
    http_client::GetOptions options;
    options.user_agent = L"LightMusic/" LIGHTMUSIC_VERSION_WIDE;
    options.timeouts = http_client::Timeouts{ 10000, 10000, 15000, 20000 };
    options.headers = L"Accept: application/json\r\n";
    options.max_bytes = 4u * 1024u * 1024u;
    options.buffer_size = 32 * 1024;
    http_client::GetTrace trace;
    const bool ok = http_client::http_get(host, path, INTERNET_DEFAULT_HTTPS_PORT, true, options,
                                          body, &trace);
    if (!trace.session_opened) {
        error = L"Could not start the radio search.";
        return false;
    }
    if (ok)
        return true;
    if (trace.status != 0 && trace.status != 200)
        error = L"Radio search failed (HTTP " + std::to_wstring(trace.status) + L").";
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
