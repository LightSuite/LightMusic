#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "utf8.h"

// Pure ASCII/UTF-8 text helpers shared by core modules. All functions are
// locale-independent and preserve bytes >= 0x80 untouched.
namespace text_util {

inline bool is_trim_char(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

inline bool is_ascii_digit(wchar_t c)
{
    return c >= L'0' && c <= L'9';
}

inline bool is_ascii_alpha(wchar_t c)
{
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
}

inline wchar_t ascii_lower_char(wchar_t c)
{
    return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
}

inline wchar_t ascii_upper_char(wchar_t c)
{
    return (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - L'a' + L'A') : c;
}

inline std::wstring ascii_lower(std::wstring value)
{
    for (wchar_t& c : value) {
        c = ascii_lower_char(c);
    }
    return value;
}

inline std::wstring ascii_upper(std::wstring value)
{
    for (wchar_t& c : value) {
        c = ascii_upper_char(c);
    }
    return value;
}

inline std::wstring trim_ws(const std::wstring& value)
{
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && is_trim_char(value[begin])) {
        ++begin;
    }
    while (end > begin && is_trim_char(value[end - 1])) {
        --end;
    }
    return value.substr(begin, end - begin);
}

inline bool starts_with(std::wstring_view text, std::wstring_view prefix)
{
    return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

inline bool ends_with(std::wstring_view text, std::wstring_view suffix)
{
    return text.size() >= suffix.size() &&
           text.substr(text.size() - suffix.size()) == suffix;
}

inline bool starts_with_ci(std::wstring_view text, std::wstring_view prefix)
{
    if (text.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (ascii_lower_char(text[i]) != ascii_lower_char(prefix[i])) {
            return false;
        }
    }
    return true;
}

inline bool ends_with_ci(std::wstring_view text, std::wstring_view suffix)
{
    if (text.size() < suffix.size()) {
        return false;
    }
    const size_t offset = text.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (ascii_lower_char(text[offset + i]) != ascii_lower_char(suffix[i])) {
            return false;
        }
    }
    return true;
}

inline bool contains(std::wstring_view haystack, std::wstring_view needle)
{
    return haystack.find(needle) != std::wstring_view::npos;
}

inline bool starts_with_http(std::wstring_view url)
{
    return starts_with_ci(url, L"http://") || starts_with_ci(url, L"https://");
}

inline bool starts_with_https(std::wstring_view url)
{
    return starts_with_ci(url, L"https://");
}

inline int hex_digit_value(wchar_t c)
{
    if (c >= L'0' && c <= L'9') {
        return static_cast<int>(c - L'0');
    }
    if (c >= L'a' && c <= L'f') {
        return static_cast<int>(c - L'a' + 10);
    }
    if (c >= L'A' && c <= L'F') {
        return static_cast<int>(c - L'A' + 10);
    }
    return -1;
}

inline std::string percent_encode_component(std::string_view input)
{
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size());
    for (unsigned char byte : input) {
        const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                                (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
                                byte == '.' || byte == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(byte));
            continue;
        }
        out.push_back('%');
        out.push_back(kHex[(byte >> 4) & 0x0F]);
        out.push_back(kHex[byte & 0x0F]);
    }
    return out;
}

inline std::wstring percent_encode_component(std::wstring_view value)
{
    const std::string utf8 = wide_to_utf8(std::wstring(value));
    return utf8_to_wide(percent_encode_component(std::string_view(utf8)));
}

// Strict component decoder: malformed '%' escapes fail without touching out.
inline bool percent_decode_component(std::wstring_view value, std::wstring& out)
{
    std::string bytes;
    bytes.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == L'%') {
            if (i + 2 >= value.size()) {
                return false;
            }
            const int hi = hex_digit_value(value[i + 1]);
            const int lo = hex_digit_value(value[i + 2]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            bytes.push_back(static_cast<char>((hi << 4) | lo));
            i += 2;
        } else if (value[i] <= 0x7F) {
            bytes.push_back(static_cast<char>(value[i]));
        } else {
            bytes.append(wide_to_utf8(std::wstring(1, value[i])));
        }
    }
    out = utf8_to_wide(bytes);
    return true;
}

// Lenient M3U file-URL decoder: leaves malformed '%' escapes literal and
// replaces unpaired surrogates with U+FFFD.
inline std::wstring percent_decode_utf8(std::wstring_view text)
{
    std::string bytes;
    bytes.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        if (c == L'%' && i + 2 < text.size()) {
            const int hi = hex_digit_value(text[i + 1]);
            const int lo = hex_digit_value(text[i + 2]);
            if (hi >= 0 && lo >= 0) {
                bytes.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        if (c < 0x80) {
            bytes.push_back(static_cast<char>(c));
            continue;
        }
        uint32_t cp = static_cast<uint32_t>(static_cast<uint16_t>(c));
        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 1 < text.size()) {
            const uint32_t lo = static_cast<uint32_t>(static_cast<uint16_t>(text[i + 1]));
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                ++i;
            } else {
                cp = 0xFFFDu;
            }
        } else if (cp >= 0xD800u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        append_codepoint_utf8(bytes, cp);
    }
    return utf8_to_wide(std::string_view(bytes), false, Utf8InvalidPolicy::ConsumeSequence);
}

inline size_t utf8_bom_prefix_len(const unsigned char* bytes, size_t size)
{
    if (size >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
        return 3;
    }
    return 0;
}

inline size_t utf8_bom_prefix_len(std::string_view text)
{
    return utf8_bom_prefix_len(reinterpret_cast<const unsigned char*>(text.data()), text.size());
}

inline void strip_utf8_bom(std::string& text)
{
    text.erase(0, utf8_bom_prefix_len(std::string_view(text)));
}

inline size_t wide_bom_prefix_len(std::wstring_view text)
{
    return (!text.empty() && text[0] == 0xFEFF) ? 1 : 0;
}

inline bool next_line_view(std::string_view text, size_t& pos, std::string_view& line)
{
    if (pos >= text.size()) {
        return false;
    }
    const size_t newline = text.find('\n', pos);
    if (newline == std::string_view::npos) {
        line = text.substr(pos);
        pos = text.size();
    } else {
        line = text.substr(pos, newline - pos);
        pos = newline + 1;
    }
    if (!line.empty() && line.back() == '\r') {
        line.remove_suffix(1);
    }
    return true;
}

inline bool next_line_view(std::wstring_view text, size_t& pos, std::wstring_view& line)
{
    if (pos >= text.size()) {
        return false;
    }
    const size_t newline = text.find(L'\n', pos);
    if (newline == std::wstring_view::npos) {
        line = text.substr(pos);
        pos = text.size();
    } else {
        line = text.substr(pos, newline - pos);
        pos = newline + 1;
    }
    if (!line.empty() && line.back() == L'\r') {
        line.remove_suffix(1);
    }
    return true;
}

} // namespace text_util
