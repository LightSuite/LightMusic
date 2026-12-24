#pragma once

#include <cstdint>
#include <string>

// "0:00", "3:42", "1:02:03".
std::wstring format_duration(double seconds);

// 12345 -> "12,345".
std::wstring format_number(uint64_t value);

// "4.2 MB".
std::wstring format_file_size(uint64_t bytes);

// "320 kbps" or empty when unknown/zero.
std::wstring format_bitrate(uint32_t kbps);

// "44.1 kHz" or empty when unknown/zero.
std::wstring format_sample_rate(uint32_t hz);

// "44.1 kHz / Stereo / 16-bit" with graceful omissions.
std::wstring format_audio_info(uint32_t sample_rate, uint32_t channels, uint32_t bits);

// ASCII lower-case copy (safe for extensions and basic comparisons).
std::wstring to_lower_ascii(std::wstring value);

std::wstring trim_ws(const std::wstring& value);
