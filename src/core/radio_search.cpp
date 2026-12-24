#include "radio_search.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <unordered_set>
#include <vector>

#include "utf8.h"

namespace {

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

int hex_digit(wchar_t c)
{
    if (c >= L'0' && c <= L'9')
        return c - L'0';
    if (c >= L'a' && c <= L'f')
        return c - L'a' + 10;
    if (c >= L'A' && c <= L'F')
        return c - L'A' + 10;
    return -1;
}

bool starts_with_http(const std::wstring& url)
{
    const std::wstring lower = lower_ascii(url.substr(0, std::min<size_t>(8, url.size())));
    return lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0;
}

class JsonParser {
public:
    explicit JsonParser(const std::wstring& text) : text_(text) {}

    void skip_ws()
    {
        while (pos_ < text_.size() &&
               (text_[pos_] == L' ' || text_[pos_] == L'\t' || text_[pos_] == L'\r' ||
                text_[pos_] == L'\n'))
            ++pos_;
    }

    bool consume(wchar_t ch)
    {
        skip_ws();
        if (pos_ >= text_.size() || text_[pos_] != ch)
            return false;
        ++pos_;
        return true;
    }

    bool peek(wchar_t& ch)
    {
        skip_ws();
        if (pos_ >= text_.size())
            return false;
        ch = text_[pos_];
        return true;
    }

    bool parse_string(std::wstring& out)
    {
        out.clear();
        skip_ws();
        if (pos_ >= text_.size() || text_[pos_] != L'"')
            return false;
        ++pos_;
        while (pos_ < text_.size()) {
            const wchar_t c = text_[pos_++];
            if (c == L'"')
                return true;
            if (c != L'\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size())
                return false;
            const wchar_t esc = text_[pos_++];
            switch (esc) {
            case L'"': out.push_back(L'"'); break;
            case L'\\': out.push_back(L'\\'); break;
            case L'/': out.push_back(L'/'); break;
            case L'b': out.push_back(L'\b'); break;
            case L'f': out.push_back(L'\f'); break;
            case L'n': out.push_back(L'\n'); break;
            case L'r': out.push_back(L'\r'); break;
            case L't': out.push_back(L'\t'); break;
            case L'u': {
                auto read_hex4 = [&](uint32_t& code) -> bool {
                    if (pos_ + 4 > text_.size())
                        return false;
                    uint32_t result = 0;
                    for (int k = 0; k < 4; ++k) {
                        const int digit = hex_digit(text_[pos_ + static_cast<size_t>(k)]);
                        if (digit < 0)
                            return false;
                        result = (result << 4) | static_cast<uint32_t>(digit);
                    }
                    pos_ += 4;
                    code = result;
                    return true;
                };
                uint32_t code = 0;
                if (!read_hex4(code))
                    return false;
                if (code >= 0xD800 && code <= 0xDBFF && pos_ + 6 <= text_.size() &&
                    text_[pos_] == L'\\' && text_[pos_ + 1] == L'u') {
                    const size_t save = pos_;
                    pos_ += 2;
                    uint32_t low = 0;
                    if (read_hex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    } else {
                        pos_ = save;
                    }
                }
                append_codepoint_utf16(out, code);
                break;
            }
            default:
                out.push_back(esc);
                break;
            }
        }
        return false;
    }

    bool parse_number(double& out)
    {
        skip_ws();
        const size_t start = pos_;
        if (pos_ < text_.size() && (text_[pos_] == L'-' || text_[pos_] == L'+'))
            ++pos_;
        bool digits = false;
        while (pos_ < text_.size() &&
               ((text_[pos_] >= L'0' && text_[pos_] <= L'9') || text_[pos_] == L'.' ||
                text_[pos_] == L'e' || text_[pos_] == L'E' || text_[pos_] == L'-' ||
                text_[pos_] == L'+')) {
            if (text_[pos_] >= L'0' && text_[pos_] <= L'9')
                digits = true;
            ++pos_;
        }
        if (!digits)
            return false;
        const std::wstring token = text_.substr(start, pos_ - start);
        wchar_t* end = nullptr;
        const double value = wcstod(token.c_str(), &end);
        if (!end || end == token.c_str())
            return false;
        out = value;
        return true;
    }

    bool parse_bool(bool& out)
    {
        skip_ws();
        if (text_.compare(pos_, 4, L"true") == 0) {
            pos_ += 4;
            out = true;
            return true;
        }
        if (text_.compare(pos_, 5, L"false") == 0) {
            pos_ += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool skip_value()
    {
        skip_ws();
        if (pos_ >= text_.size())
            return false;
        const wchar_t c = text_[pos_];
        if (c == L'"') {
            std::wstring ignored;
            return parse_string(ignored);
        }
        if (c == L'{' || c == L'[') {
            const wchar_t close = c == L'{' ? L'}' : L']';
            ++pos_;
            skip_ws();
            if (pos_ < text_.size() && text_[pos_] == close) {
                ++pos_;
                return true;
            }
            while (pos_ < text_.size()) {
                if (c == L'{') {
                    std::wstring key;
                    if (!parse_string(key) || !consume(L':'))
                        return false;
                }
                if (!skip_value())
                    return false;
                skip_ws();
                if (pos_ >= text_.size())
                    return false;
                if (text_[pos_] == L',') {
                    ++pos_;
                    continue;
                }
                if (text_[pos_] == close) {
                    ++pos_;
                    return true;
                }
                return false;
            }
            return false;
        }
        if (text_.compare(pos_, 4, L"null") == 0) {
            pos_ += 4;
            return true;
        }
        double number = 0.0;
        if (parse_number(number))
            return true;
        bool flag = false;
        return parse_bool(flag);
    }

    size_t pos() const { return pos_; }
    bool at_end()
    {
        skip_ws();
        return pos_ >= text_.size();
    }

private:
    const std::wstring& text_;
    size_t pos_ = 0;
};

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

std::wstring radio_search_api_path(const std::wstring& query, int limit)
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
    wchar_t suffix[160];
    swprintf(suffix, 160,
             L"&limit=%d&hidebroken=true&order=votes&reverse=true", safe_limit);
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
