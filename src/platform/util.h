#pragma once

#include <cstdint>
#include <string>

uint64_t qpc_now_ms();
int64_t unix_now();

std::wstring exe_dir();
// Compacts the process heaps and asks Windows to trim this process's working
// set. Called after transient peaks (track switch, scan, background idle) so
// freed pages are actually returned instead of inflating long-run RAM.
void lm_trim_process_memory();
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

std::wstring file_name_of(const std::wstring& path);
std::wstring stem_of(const std::wstring& path);
std::wstring parent_dir_of(const std::wstring& path);
std::wstring join_path(const std::wstring& a, const std::wstring& b);

bool file_exists(const std::wstring& path);
bool ensure_dir(const std::wstring& path);
