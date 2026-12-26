#include "radio_search.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <unordered_set>
#include <vector>

#include "utf8.h"
#include "json.h"

namespace {

using jsonmini::JsonParser;

std::wstring trim_ws(const std::wstring& value)
{
    const size_t first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return std::wstring();
    const size_t last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::wstring lower_ascii(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return value;
}

bool starts_with_http(const std::wstring& url)
{
    const std::wstring lower = lower_ascii(url.substr(0, std::min<size_t>(8, url.size())));
    return lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0;
}

std::wstring normalise_codec(const std::wstring& raw, bool& supported)
{
    const std::wstring codec = lower_ascii(trim_ws(raw));
    supported = true;
    if (codec.empty())
        return L"mp3";
    if (codec.find(L"aac+") != std::wstring::npos || codec.find(L"aacplus") != std::wstring::npos ||
        codec.find(L"he-aac") != std::wstring::npos || codec.find(L"aacp") != std::wstring::npos)
        return L"aacp";
    if (codec.find(L"aac") != std::wstring::npos)
        return L"aac";
    if (codec.find(L"mp3") != std::wstring::npos || codec.find(L"mp2") != std::wstring::npos)
        return L"mp3";
    supported = false;
    return std::wstring();
}

} // namespace

std::wstring radio_search_api_path(const std::wstring& query, int limit, int offset)
{
    const std::wstring trimmed = trim_ws(query);
    const std::string utf8 = wide_to_utf8(trimmed);
    std::string encoded;
    encoded.reserve(utf8.size() * 3);
    for (unsigned char byte : utf8) {
        const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                                (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
                                byte == '.' || byte == '~';
        if (unreserved) {
            encoded.push_back(static_cast<char>(byte));
            continue;
        }
        static const char* kHex = "0123456789ABCDEF";
        encoded.push_back('%');
        encoded.push_back(kHex[(byte >> 4) & 0x0F]);
        encoded.push_back(kHex[byte & 0x0F]);
    }
    const int safe_limit = std::clamp(limit, 1, 100);
    wchar_t suffix[192];
    if (offset > 0) {
        swprintf(suffix, 192,
                 L"&limit=%d&offset=%d&hidebroken=true&order=votes&reverse=true", safe_limit,
                 offset);
    } else {
        swprintf(suffix, 192, L"&limit=%d&hidebroken=true&order=votes&reverse=true",
                 safe_limit);
    }
    return L"/json/stations/search?name=" + utf8_to_wide(encoded) + suffix;
}

bool parse_radio_search_json(const std::string& utf8, std::vector<RadioStationResult>& out)
{
    out.clear();
    const std::wstring text = utf8_to_wide(utf8);
    JsonParser parser(text);
    if (!parser.consume(L'['))
        return false;
    std::unordered_set<std::wstring> seen_urls;
    wchar_t ch = 0;
    while (parser.peek(ch)) {
        if (ch == L']') {
            parser.consume(L']');
            return true;
        }
        if (ch == L',') {
            parser.consume(L',');
            continue;
        }
        if (!parser.consume(L'{'))
            return false;
        std::wstring name, url, url_resolved, tags, country, language, codec, uuid;
        bool hls = false;
        int bitrate = 0;
        int votes = 0;
        int lastcheckok = 1;
        bool ok = true;
        while (parser.peek(ch)) {
            if (ch == L'}') {
                parser.consume(L'}');
                break;
            }
            if (ch == L',') {
                parser.consume(L',');
                continue;
            }
            std::wstring key;
            if (!parser.parse_string(key) || !parser.consume(L':')) {
                ok = false;
                break;
            }
            if (key == L"name") {
                if (!parser.parse_string(name)) { ok = false; break; }
            } else if (key == L"url") {
                if (!parser.parse_string(url)) { ok = false; break; }
            } else if (key == L"url_resolved") {
                if (!parser.parse_string(url_resolved)) { ok = false; break; }
            } else if (key == L"tags") {
                if (!parser.parse_string(tags)) { ok = false; break; }
            } else if (key == L"country") {
                if (!parser.parse_string(country)) { ok = false; break; }
            } else if (key == L"language") {
                if (!parser.parse_string(language)) { ok = false; break; }
            } else if (key == L"codec") {
                if (!parser.parse_string(codec)) { ok = false; break; }
            } else if (key == L"stationuuid") {
                if (!parser.parse_string(uuid)) { ok = false; break; }
            } else if (key == L"bitrate") {
                double value = 0.0;
                if (parser.parse_number(value))
                    bitrate = static_cast<int>(std::lround(value));
                else
                    parser.skip_value();
            } else if (key == L"votes") {
                double value = 0.0;
                if (parser.parse_number(value))
                    votes = static_cast<int>(std::lround(value));
                else
                    parser.skip_value();
            } else if (key == L"hls") {
                double value = 0.0;
                if (parser.parse_number(value))
                    hls = value != 0.0;
                else
                    parser.skip_value();
            } else if (key == L"lastcheckok") {
                double value = 0.0;
                if (parser.parse_number(value))
                    lastcheckok = static_cast<int>(std::lround(value));
            } else {
                if (!parser.skip_value()) { ok = false; break; }
            }
        }
        if (!ok)
            return false;
        RadioStationResult station;
        station.name = trim_ws(name);
        station.url = trim_ws(url_resolved.empty() ? url : url_resolved);
        station.tags = trim_ws(tags);
        station.country = trim_ws(country);
        station.language = trim_ws(language);
        station.stationuuid = trim_ws(uuid);
        station.bitrate_kbps = std::max(0, bitrate);
        station.votes = votes;
        bool supported = false;
        station.codec = normalise_codec(codec, supported);
        if (!supported || station.name.empty() || !starts_with_http(station.url) || hls ||
            lastcheckok == 0)
            continue;
        if (!seen_urls.insert(lower_ascii(station.url)).second)
            continue;
        out.push_back(std::move(station));
        if (out.size() >= 100)
            break;
    }
    return !out.empty();
}
