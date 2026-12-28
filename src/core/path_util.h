#pragma once

#include <string>

// Pure Windows/POSIX separator path helpers. Does not touch the filesystem.
namespace path_util {

inline bool is_sep(wchar_t c)
{
    return c == L'\\' || c == L'/';
}

// Exact cue semantics: no separator yields an empty parent; a separator at
// index 0 also yields an empty parent.
inline std::wstring parent_dir_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

// Joins dir and name with a backslash unless dir is empty or already ends in
// a separator.
inline std::wstring join_path(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty()) {
        return name;
    }
    const wchar_t last = dir.back();
    if (last == L'\\' || last == L'/') {
        return dir + name;
    }
    return dir + L"\\" + name;
}

} // namespace path_util
