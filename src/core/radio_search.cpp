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

namespace {

std::wstring percent_encode_component(const std::wstring& value)
{
    const std::string utf8 = wide_to_utf8(value);
    static const char* kHex = "0123456789ABCDEF";
    std::wstring out;
    out.reserve(utf8.size() * 3);
    for (unsigned char byte : utf8) {
        const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                                (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
                                byte == '.' || byte == '~';
        if (unreserved) {
            out.push_back(static_cast<wchar_t>(byte));
            continue;
        }
        out.push_back(L'%');
        out.push_back(static_cast<wchar_t>(kHex[(byte >> 4) & 0x0F]));
        out.push_back(static_cast<wchar_t>(kHex[byte & 0x0F]));
    }
    return out;
}

int hex_value(wchar_t c)
{
    if (c >= L'0' && c <= L'9')
        return c - L'0';
    if (c >= L'a' && c <= L'f')
        return c - L'a' + 10;
    if (c >= L'A' && c <= L'F')
        return c - L'A' + 10;
    return -1;
}

bool percent_decode_component(const std::wstring& value, std::wstring& out)
{
    std::string bytes;
    bytes.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == L'%') {
            if (i + 2 >= value.size())
                return false;
            const int hi = hex_value(value[i + 1]);
            const int lo = hex_value(value[i + 2]);
            if (hi < 0 || lo < 0)
                return false;
            bytes.push_back(static_cast<char>((hi << 4) | lo));
            i += 2;
        } else if (value[i] <= 0x7F) {
            bytes.push_back(static_cast<char>(value[i]));
        } else {
            const std::string extra = wide_to_utf8(std::wstring(1, value[i]));
            bytes.append(extra);
        }
    }
    out = utf8_to_wide(bytes);
    return true;
}

std::wstring fold_tunein_name(const std::wstring& raw)
{
    std::wstring out;
    out.reserve(raw.size());
    for (wchar_t c : raw) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
        const bool keep = (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') ||
                          static_cast<unsigned>(c) >= 0x80;
        if (keep)
            out.push_back(c);
    }
    return out;
}

} // namespace

std::wstring radio_logo_artwork_path(const std::wstring& favicon_url)
{
    const std::wstring url = trim_ws(favicon_url);
    if (!starts_with_http(url))
        return std::wstring();
    return std::wstring(kRadioArtworkPrefix) + url;
}

bool is_radio_artwork_path(const std::wstring& path)
{
    return path.rfind(kRadioArtworkPrefix, 0) == 0 ||
           path.rfind(kRadioStationArtworkPrefix, 0) == 0;
}

std::wstring radio_logo_url_from_artwork_path(const std::wstring& path)
{
    if (path.rfind(kRadioArtworkPrefix, 0) != 0)
        return std::wstring();
    const std::wstring url = path.substr(std::wcslen(kRadioArtworkPrefix));
    return starts_with_http(url) ? url : std::wstring();
}

std::wstring radio_station_artwork_path(const std::wstring& name,
                                        const std::wstring& stream_url,
                                        const std::wstring& homepage,
                                        const std::wstring& favicon_url)
{
    const std::wstring clean_name = trim_ws(name);
    const std::wstring clean_stream = trim_ws(stream_url);
    const std::wstring clean_home = starts_with_http(trim_ws(homepage)) ? trim_ws(homepage)
                                                                       : std::wstring();
    const std::wstring clean_fav = starts_with_http(trim_ws(favicon_url))
                                       ? trim_ws(favicon_url)
                                       : std::wstring();
    if (clean_name.empty() && clean_home.empty() && clean_fav.empty())
        return std::wstring();
    return std::wstring(kRadioStationArtworkPrefix) + percent_encode_component(clean_name) + L"|" +
           percent_encode_component(clean_stream) + L"|" + percent_encode_component(clean_home) +
           L"|" + percent_encode_component(clean_fav);
}

bool parse_radio_station_artwork_path(const std::wstring& path, RadioArtworkRequest& out)
{
    out = RadioArtworkRequest{};
    if (path.rfind(kRadioStationArtworkPrefix, 0) != 0)
        return false;
    const std::wstring payload = path.substr(std::wcslen(kRadioStationArtworkPrefix));
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (true) {
        const size_t bar = payload.find(L'|', start);
        if (bar == std::wstring::npos) {
            parts.push_back(payload.substr(start));
            break;
        }
        parts.push_back(payload.substr(start, bar - start));
        start = bar + 1;
    }
    if (parts.size() != 4)
        return false;
    return percent_decode_component(parts[0], out.name) &&
           percent_decode_component(parts[1], out.stream_url) &&
           percent_decode_component(parts[2], out.homepage) &&
           percent_decode_component(parts[3], out.favicon_url);
}

std::wstring tunein_search_api_path(const std::wstring& query)
{
    const std::wstring trimmed = trim_ws(query);
    const std::wstring encoded = percent_encode_component(trimmed);
    return L"/Search.ashx?query=" + encoded + L"&render=json&formats=mp3,aac&filter=s";
}

bool parse_tunein_search_json(const std::string& utf8, std::vector<TuneInStation>& out)
{
    out.clear();
    const std::wstring text = utf8_to_wide(utf8);
    JsonParser parser(text);
    if (!parser.consume(L'{'))
        return false;
    bool have_body = false;
    wchar_t ch = 0;
    while (parser.peek(ch)) {
        if (ch == L'}') {
            parser.consume(L'}');
            return have_body;
        }
        if (ch == L',') {
            parser.consume(L',');
            continue;
        }
        std::wstring key;
        if (!parser.parse_string(key) || !parser.consume(L':'))
            return false;
        if (key != L"body") {
            if (!parser.skip_value())
                return false;
            continue;
        }
        if (!parser.consume(L'['))
            return false;
        have_body = true;
        wchar_t ac = 0;
        while (parser.peek(ac)) {
            if (ac == L']') {
                parser.consume(L']');
                break;
            }
            if (ac == L',') {
                parser.consume(L',');
                continue;
            }
            if (ac != L'{') {
                if (!parser.skip_value())
                    return false;
                continue;
            }
            parser.consume(L'{');
            std::wstring element, item, text_value, image;
            wchar_t fc = 0;
            bool ok = true;
            while (parser.peek(fc)) {
                if (fc == L'}') {
                    parser.consume(L'}');
                    break;
                }
                if (fc == L',') {
                    parser.consume(L',');
                    continue;
                }
                std::wstring field;
                if (!parser.parse_string(field) || !parser.consume(L':')) {
                    ok = false;
                    break;
                }
                if (field == L"element") {
                    if (!parser.parse_string(element)) { ok = false; break; }
                } else if (field == L"item") {
                    if (!parser.parse_string(item)) { ok = false; break; }
                } else if (field == L"text") {
                    if (!parser.parse_string(text_value)) { ok = false; break; }
                } else if (field == L"image") {
                    if (!parser.parse_string(image)) { ok = false; break; }
                } else if (!parser.skip_value()) {
                    ok = false;
                    break;
                }
            }
            if (!ok)
                return false;
            const std::wstring clean_image = trim_ws(image);
            const std::wstring clean_name = trim_ws(text_value);
            if (item == L"station" && (element.empty() || element == L"outline") &&
                !clean_name.empty() && starts_with_http(clean_image)) {
                out.push_back(TuneInStation{ clean_name, clean_image });
            }
        }
    }
    return false;
}

std::wstring pick_tunein_logo_url(const std::wstring& station_name,
                                  const std::vector<TuneInStation>& stations)
{
    const std::wstring query = fold_tunein_name(station_name);
    if (query.empty())
        return std::wstring();
    int best_score = 0;
    std::wstring best;
    for (const TuneInStation& station : stations) {
        const std::wstring candidate = fold_tunein_name(station.name);
        if (candidate.empty() || !starts_with_http(station.image_url))
            continue;
        int score = 0;
        if (candidate == query) {
            score = 100;
        } else if (candidate.size() > query.size() && query.size() >= 5 &&
                   candidate.rfind(query, 0) == 0) {
            score = 80;
        } else if (query.size() > candidate.size() && candidate.size() >= 5 &&
                   query.rfind(candidate, 0) == 0) {
            score = 80;
        } else if (query.size() >= 6 && candidate.find(query) != std::wstring::npos) {
            score = 60;
        }
        if (score > best_score) {
            best_score = score;
            best = station.image_url;
        }
    }
    return best_score > 0 ? best : std::wstring();
}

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
        std::wstring name, url, url_resolved, tags, country, language, codec, uuid, favicon,
            homepage;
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
            } else if (key == L"favicon") {
                if (!parser.parse_string(favicon)) { ok = false; break; }
            } else if (key == L"homepage") {
                if (!parser.parse_string(homepage)) { ok = false; break; }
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
        const std::wstring logo = trim_ws(favicon);
        station.favicon = starts_with_http(logo) ? logo : std::wstring();
        const std::wstring home = trim_ws(homepage);
        station.homepage = starts_with_http(home) ? home : std::wstring();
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
