#pragma once

#include <string>

// Shared "Start with Windows" (HKCU Run) command formatting for setup and app.

namespace lm::startup {

inline constexpr const wchar_t* kRunKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
inline constexpr const wchar_t* kRunValue = L"LightMusic";

inline std::wstring run_command(const std::wstring& exe)
{
    return L"\"" + exe + L"\" --minimized";
}

// True when the Run command targets a LightMusic executable (installed or DEV).
inline bool is_lightmusic_command(const std::wstring& command)
{
    if (command.empty())
        return false;
    std::wstring path;
    if (command.front() == L'"') {
        const size_t end = command.find(L'"', 1);
        path = command.substr(1, end == std::wstring::npos ? std::wstring::npos : end - 1);
    } else {
        const size_t end = command.find(L' ');
        path = command.substr(0, end);
    }
    const size_t slash = path.find_last_of(L"\\/");
    const std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
    std::wstring lower = name;
    for (wchar_t& c : lower) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return lower == L"lightmusic.exe" || lower == L"lightmusic-dev.exe";
}

} // namespace lm::startup
