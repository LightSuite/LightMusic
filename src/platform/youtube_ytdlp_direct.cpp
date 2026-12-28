#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "youtube_ytdlp_internal.h"
#include "json.h"
#include "utf8.h"
#include "platform/egress_proxy.h"
#include "platform/platform_internal.h"

namespace youtube_ytdlp_detail {

// Streaming scan of an Innertube search response: collects
// videoRenderer (Songs) or playlistRenderer (Playlists) entries and the
// continuation token, skipping everything else.
struct DirectScanner {
    jsonmini::JsonParser& p;
    bool playlists = false;
    std::vector<DirectHit> hits;
    std::wstring token;

    bool parse_text_field(bool join_all, std::wstring& out)
    {
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c != L'{')
            return p.skip_value();
        if (!p.consume(L'{'))
            return false;
        bool have_simple = false;
        for (;;) {
            if (p.consume(L'}'))
                return have_simple || !out.empty();
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"simpleText") {
                std::wstring v;
                if (!p.parse_string(v))
                    return false;
                if (out.empty())
                    out = v;
                have_simple = true;
            } else if (key == L"runs") {
                if (!parse_runs(join_all, out))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return have_simple || !out.empty();
            return false;
        }
    }

    bool parse_runs(bool join_all, std::wstring& out)
    {
        if (!p.consume(L'['))
            return false;
        for (;;) {
            if (p.consume(L']'))
                return true;
            wchar_t c = 0;
            if (!p.peek(c))
                return false;
            if (c == L'{') {
                if (!p.consume(L'{'))
                    return false;
                for (;;) {
                    if (p.consume(L'}'))
                        break;
                    std::wstring key;
                    if (!p.parse_string(key) || !p.consume(L':'))
                        return false;
                    if (key == L"text") {
                        std::wstring v;
                        if (!p.parse_string(v))
                            return false;
                        if (join_all)
                            out += v;
                        else if (out.empty())
                            out = v;
                    } else if (!p.skip_value()) {
                        return false;
                    }
                    if (p.consume(L','))
                        continue;
                    if (p.consume(L'}'))
                        break;
                    return false;
                }
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L']'))
                return true;
            return false;
        }
    }

    bool parse_renderer(DirectHit& hit)
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"videoId" || key == L"playlistId") {
                if (!p.parse_string(hit.id))
                    return false;
            } else if (key == L"title") {
                if (!parse_text_field(true, hit.title))
                    return false;
            } else if (key == L"ownerText") {
                if (!parse_text_field(false, hit.channel))
                    return false;
            } else if (key == L"lengthText") {
                std::wstring len;
                if (!parse_text_field(true, len))
                    return false;
                hit.duration_sec = parse_length_text(len);
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    bool scan_for_token(int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                if (key == L"token" && token.empty()) {
                    if (!p.parse_string(token))
                        return false;
                } else if (!scan_for_token(depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_for_token(depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }

    bool scan_value(int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                if (!playlists && key == L"videoRenderer") {
                    DirectHit hit;
                    if (!parse_renderer(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (playlists && key == L"playlistRenderer") {
                    DirectHit hit;
                    if (!parse_renderer(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (key == L"continuationItemRenderer") {
                    if (!scan_for_token(depth + 1))
                        return false;
                } else if (!scan_value(depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_value(depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }
};

bool direct_youtube_search(const std::wstring& query, bool playlists,
                           const std::wstring& token_in, std::vector<DirectHit>& hits,
                           std::wstring& token_out, std::wstring& error_out)
{
    hits.clear();
    token_out.clear();
    error_out.clear();
    const std::vector<EgressEndpoint> endpoints = load_endpoints();
    const EgressEndpoint endpoint = current_endpoint(endpoints);
    LocalEgressProxy local;
    std::wstring proxy_url;
    if (endpoint.is_proxy) {
        proxy_url = endpoint.value;
    } else if (!endpoint.value.empty()) {
        if (!local.start(endpoint.value)) {
            error_out = L"YouTube: could not start the local egress proxy.";
            return false;
        }
        proxy_url = local.url();
    }

    std::string body =
        "{\"context\":{\"client\":{\"clientName\":\"WEB\","
        "\"clientVersion\":\"2.20261226.00.00\",\"hl\":\"en\",\"gl\":\"US\"}},";
    if (!token_in.empty()) {
        body += "\"continuation\":\"" + json_escape_utf8(wide_to_utf8(token_in)) + "\"}";
    } else {
        body += "\"query\":\"" + json_escape_utf8(wide_to_utf8(query)) +
                "\",\"params\":\"EgIQAQ%3D%3D\"}";
    }
    std::string response;
    const std::wstring path =
        L"/youtubei/v1/search?key=AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8";
    if (!winhttp_post_text(L"www.youtube.com", path.c_str(), body, proxy_url, response,
                           error_out))
        return false;
    const std::wstring wide = lm_utf8_to_wide(response);
    jsonmini::JsonParser parser(wide);
    DirectScanner scanner{ parser, playlists, {}, L"" };
    if (!scanner.scan_value(0)) {
        error_out = L"YouTube: could not parse search results.";
        return false;
    }
    hits = std::move(scanner.hits);
    token_out = scanner.token;
    if (hits.empty()) {
        error_out = wide.find(L"Sign in to confirm") != std::wstring::npos
                        ? L"YouTube: Sign in to confirm you're not a bot."
                        : L"YouTube: no results found.";
        return false;
    }
    return true;
}

} // namespace youtube_ytdlp_detail
