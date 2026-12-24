#pragma once

#include <cstdint>
#include <string>

uint64_t qpc_now_ms();
int64_t unix_now();

std::wstring exe_dir();
// %APPDATA%\LightMusic (created on demand).
std::wstring app_data_dir();
// %LOCALAPPDATA%\LightMusic (created on demand); for download caches/tools.
std::wstring local_app_data_dir();

std::wstring file_name_of(const std::wstring& path);
std::wstring stem_of(const std::wstring& path);
std::wstring parent_dir_of(const std::wstring& path);
std::wstring join_path(const std::wstring& a, const std::wstring& b);

bool file_exists(const std::wstring& path);
bool ensure_dir(const std::wstring& path);
