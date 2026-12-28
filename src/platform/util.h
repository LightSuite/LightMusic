#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

uint64_t qpc_now_ms();
int64_t unix_now();

std::wstring exe_path();
std::wstring exe_dir();
// DEV mode: parallel instance with isolated data folders and identity
// (set once from main() before anything reads a data path).
void lm_set_dev_mode(bool dev);
bool lm_dev_mode();
// Data folder leaf name for the current mode (pure; used by both dirs).
const wchar_t* lm_data_folder_name();
// %APPDATA%\LightMusic (created on demand); LightMusic-DEV in dev mode.
std::wstring app_data_dir();
// %LOCALAPPDATA%\LightMusic (created on demand); for download caches/tools.
std::wstring local_app_data_dir();
// %APPDATA%\LightMusic\<name> (empty when the data dir is unavailable).
std::wstring platform_data_file(const wchar_t* name);

std::wstring file_name_of(const std::wstring& path);
std::wstring stem_of(const std::wstring& path);
std::wstring parent_dir_of(const std::wstring& path);
std::wstring join_path(const std::wstring& a, const std::wstring& b);

bool file_exists(const std::wstring& path);
bool ensure_dir(const std::wstring& path);
// Atomic temp + MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH) byte writer.
bool lm_write_file_atomic_bytes(const std::wstring& path, const void* data, size_t size);
