#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

#include "text_util.h"

// "0:00", "3:42", "1:02:03".
std::wstring format_duration(double seconds);

// Human-readable total for headers: "42s", "5m 12s", "1h 2m".
std::wstring format_total_duration(double seconds);

// Canonical buffer/into forms of the formatting rules above. The *_into
// variants replace the contents of out; the *_buf variants always write a
// NUL-terminated string when out is non-null and size > 0.
std::wstring& format_duration_into(double seconds, std::wstring& out);
void format_duration_buf(double seconds, wchar_t* out, size_t size);

// 12345 -> "12,345".
std::wstring format_number(uint64_t value);

// "4.2 MB", "5.0 GB" (one decimal for every unit above bytes).
std::wstring format_file_size(uint64_t bytes);
std::wstring& format_file_size_into(uint64_t bytes, std::wstring& out);
void format_file_size_buf(uint64_t bytes, wchar_t* out, size_t size);

// "320 kbps" or empty when unknown/zero.
std::wstring format_bitrate(uint32_t kbps);
std::wstring& format_bitrate_into(uint32_t kbps, std::wstring& out);
void format_bitrate_buf(uint32_t kbps, wchar_t* out, size_t size);

// "44.1 kHz" or empty when unknown/zero.
std::wstring format_sample_rate(uint32_t hz);

// "44.1 kHz / Stereo / 16-bit" with graceful omissions.
std::wstring format_audio_info(uint32_t sample_rate, uint32_t channels, uint32_t bits);

// Uppercase extension without dot, e.g. "FLAC". Uses format_ext when non-empty,
// otherwise extracts the extension from path; empty when there is none.
std::wstring format_extension_upper(const std::wstring& format_ext, const std::wstring& path);
std::wstring& format_extension_upper_into(const std::wstring& format_ext, const std::wstring& path,
                                          std::wstring& out);
void format_extension_upper_buf(const std::wstring& format_ext, const std::wstring& path,
                                wchar_t* out, size_t size);

// ASCII lower-case copy (safe for extensions and basic comparisons).
inline std::wstring to_lower_ascii(std::wstring value)
{
    return text_util::ascii_lower(std::move(value));
}

inline std::wstring trim_ws(const std::wstring& value)
{
    return text_util::trim_ws(value);
}
