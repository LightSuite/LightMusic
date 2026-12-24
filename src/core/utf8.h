#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// Shared UTF-8 <-> UTF-16 helpers. Windows builds use 16-bit wchar_t.

// How malformed multi-byte sequences advance the input cursor.
// ConsumeSingleByte: each byte of a malformed sequence is reported separately
// (tag readers and cache fields). ConsumeSequence: a well-framed sequence with
// an invalid code point collapses to a single U+FFFD (M3U parser).
enum class Utf8InvalidPolicy {
    ConsumeSingleByte,
    ConsumeSequence,
};

// Strict UTF-8 validation over the whole range (NUL bytes are plain ASCII).
bool utf8_is_valid(const uint8_t* data, size_t size);

// Appends a code point as UTF-8. Callers pass a valid scalar value; the
// value is encoded as-is (no surrogate/range replacement).
void append_codepoint_utf8(std::string& out, uint32_t cp);

// Appends a code point as UTF-16, replacing invalid values with U+FFFD.
void append_codepoint_utf16(std::wstring& out, uint32_t cp);

// UTF-16 -> UTF-8. Unpaired surrogates become U+FFFD.
std::string wide_to_utf8(const std::wstring& text);
std::string& append_wide_as_utf8(std::string& out, const std::wstring& text);

// UTF-8 -> UTF-16. Invalid sequences become U+FFFD.
std::wstring utf8_to_wide(const uint8_t* data, size_t size,
                          bool stop_at_nul = false,
                          Utf8InvalidPolicy invalid_policy = Utf8InvalidPolicy::ConsumeSingleByte);
std::wstring utf8_to_wide(std::string_view text,
                          bool stop_at_nul = false,
                          Utf8InvalidPolicy invalid_policy = Utf8InvalidPolicy::ConsumeSingleByte);

// Raw UTF-16 bytes (little or big endian) -> UTF-16 string.
std::wstring utf16_to_wide(const uint8_t* data, size_t size, bool big_endian, bool stop_at_nul = true);
