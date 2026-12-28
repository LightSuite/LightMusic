#pragma once

#include <charconv>
#include <cmath>
#include <string_view>
#include <system_error>

// Exact full-string numeric parsing (no surrounding whitespace, no trailing
// characters). Shared by the cache and session-style core parsers.
namespace num_parse {

template <typename T>
inline bool parse_int_exact(std::string_view text, T& out)
{
    if (text.empty()) {
        return false;
    }
    T value{};
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    auto res = std::from_chars(begin, end, value);
    if (res.ec != std::errc() || res.ptr != end) {
        return false;
    }
    out = value;
    return true;
}

inline bool parse_double_exact(std::string_view text, double& out)
{
    if (text.empty()) {
        return false;
    }
    double value = 0.0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    auto res = std::from_chars(begin, end, value);
    if (res.ec != std::errc() || res.ptr != end || !std::isfinite(value)) {
        return false;
    }
    if (value < 0.0) {
        value = 0.0;
    }
    out = value;
    return true;
}

} // namespace num_parse
