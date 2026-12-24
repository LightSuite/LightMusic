#pragma once

// Internal helpers shared by the platform layer only. Not part of the public
// platform headers.

#include <string>

// Manual UTF-8 / UTF-16 / ANSI conversions (WideCharToMultiByte and friends).
std::string lm_wide_to_utf8(const std::wstring& wide);
std::wstring lm_utf8_to_wide(const std::string& utf8);
std::string lm_wide_to_ansi(const std::wstring& wide);
std::wstring lm_ansi_to_wide(const std::string& ansi);

// Adds a \\?\ prefix for long absolute paths so Win32 file APIs keep working
// past MAX_PATH.
std::wstring lm_extend_path(const std::wstring& path);

// Whole-file read/write helpers. lm_write_file_atomic writes a temporary file
// in the same directory, flushes it and replaces the target with
// MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH).
bool lm_read_file_bytes(const std::wstring& path, std::string& out);
bool lm_write_file_atomic(const std::wstring& path, const std::string& data);
