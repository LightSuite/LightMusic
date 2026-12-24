#include "platform/lightapo_bridge.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>

#include <algorithm>
#include <cctype>
#include <string>

#include "platform/platform_internal.h"
#include "platform/util.h"

namespace {

std::wstring known_folder(REFKNOWNFOLDERID id, int csidl)
{
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p) {
        std::wstring result = p;
        CoTaskMemFree(p);
        return result;
    }
    wchar_t buf[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, csidl, nullptr, 0, buf)))
        return buf;
    return std::wstring();
}

std::wstring env_or(const wchar_t* name, REFKNOWNFOLDERID id, int csidl)
{
    DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n > 1) {
        std::wstring value(n, L'\0');
        DWORD m = GetEnvironmentVariableW(name, &value[0], n);
        if (m > 0 && m < n) {
            value.resize(m);
            return value;
        }
    }
    return known_folder(id, csidl);
}

// Mirrors LightAPO's own data directory resolution: prefer %ProgramData%\LightAPO,
// fall back to the legacy %ProgramData%\LightEQ when only that one exists.
std::wstring lightapo_data_dir()
{
    std::wstring base = env_or(L"ProgramData", FOLDERID_ProgramData, CSIDL_COMMON_APPDATA);
    if (base.empty()) {
        wchar_t win[MAX_PATH] = {};
        DWORD n = GetWindowsDirectoryW(win, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::wstring s(win, n);
            size_t colon = s.find(L':');
            if (colon != std::wstring::npos)
                base = s.substr(0, colon + 1) + L"\\ProgramData";
        }
    }
    if (base.empty())
        return std::wstring();
    std::wstring current = join_path(base, L"LightAPO");
    DWORD attrs = GetFileAttributesW(current.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES)
        return current;
    std::wstring legacy = join_path(base, L"LightEQ");
    attrs = GetFileAttributesW(legacy.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES)
        return legacy;
    return current;
}

std::wstring lightapo_exe_path()
{
    std::wstring pf = env_or(L"ProgramFiles", FOLDERID_ProgramFiles, CSIDL_PROGRAM_FILES);
    if (pf.empty())
        return std::wstring();
    std::wstring exe = join_path(join_path(pf, L"LightAPO"), L"LightAPO.exe");
    if (file_exists(exe))
        return exe;
    return std::wstring();
}

bool lightapo_registered()
{
    HKEY key = nullptr;
    LONG r = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                           L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LightAPO",
                           0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (r == ERROR_SUCCESS) {
        RegCloseKey(key);
        return true;
    }
    return false;
}

std::string trim_ascii(const std::string& s)
{
    size_t a = 0;
    size_t b = s.size();
    auto space = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (a < b && space(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && space(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

std::string lower_ascii(std::string s)
{
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// Returns the value of `enabled` in config.txt, or `fallback` when the file or
// the key is missing/unreadable.
bool parse_eq_enabled(const std::wstring& config_path, bool fallback)
{
    std::string data;
    if (!lm_read_file_bytes(config_path, data))
        return fallback;
    const size_t kMaxConfigBytes = 1024 * 1024;
    if (data.size() > kMaxConfigBytes)
        return fallback;

    bool value = fallback;
    size_t pos = 0;
    while (pos <= data.size()) {
        size_t eol = data.find('\n', pos);
        if (eol == std::string::npos)
            eol = data.size();
        std::string line = trim_ascii(data.substr(pos, eol - pos));
        pos = eol + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = lower_ascii(trim_ascii(line.substr(0, eq)));
        if (key != "enabled")
            continue;
        std::string val = lower_ascii(trim_ascii(line.substr(eq + 1)));
        if (val == "0" || val == "false" || val == "off" || val == "no")
            value = false;
        else if (val == "1" || val == "true" || val == "on" || val == "yes")
            value = true;
    }
    return value;
}

// active_profile.txt is written by LightAPO as UTF-8; older files may be in
// the ANSI code page. Decode UTF-8 strictly first, then fall back to ANSI.
std::wstring decode_profile_name(const std::string& raw)
{
    std::string s = raw;
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) {
        s.erase(0, 3);
    }
    // Cut at the first CR/LF and trim surrounding whitespace.
    size_t cut = s.find_first_of("\r\n");
    if (cut != std::string::npos)
        s.resize(cut);
    s = trim_ascii(s);
    if (s.size() >= 2 && ((s.front() == '"' && s.back() == '"') || (s.front() == '\'' && s.back() == '\''))) {
        s = s.substr(1, s.size() - 2);
        s = trim_ascii(s);
    }
    if (s.empty())
        return std::wstring();

    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n > 0) {
        std::wstring out(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &out[0], n);
        return out;
    }
    return lm_ansi_to_wide(s);
}

} // namespace

LightApoStatus lightapo_query()
{
    LightApoStatus status;
    std::wstring dir = lightapo_data_dir();
    std::wstring config_path = dir.empty() ? std::wstring() : join_path(dir, L"config.txt");
    std::wstring profile_path = dir.empty() ? std::wstring() : join_path(dir, L"active_profile.txt");

    bool has_config = !config_path.empty() && file_exists(config_path);
    status.exe_path = lightapo_exe_path();
    status.installed = has_config || !status.exe_path.empty() || lightapo_registered();
    status.running = FindWindowA("LightAPOWindow", nullptr) != nullptr ||
                     FindWindowW(L"LightAPOWindow", nullptr) != nullptr;
    status.eq_enabled = has_config ? parse_eq_enabled(config_path, true) : true;

    if (!profile_path.empty() && file_exists(profile_path)) {
        std::string raw;
        if (lm_read_file_bytes(profile_path, raw)) {
            if (raw.size() > 4096)
                raw.resize(4096);
            status.preset = decode_profile_name(raw);
        }
    }
    return status;
}

void lightapo_open()
{
    HWND hwnd = FindWindowA("LightAPOWindow", nullptr);
    if (!hwnd)
        hwnd = FindWindowW(L"LightAPOWindow", nullptr);
    if (hwnd) {
        // LightAPO handles WM_APP + 12 (WM_SHOW_EXISTING) on its own UI thread:
        // it shows/restores, activates and repaints the window, which avoids
        // the black unpainted frame when another process forces ShowWindow on
        // a window hidden in the tray.
        constexpr UINT kLightApoShowExisting = WM_APP + 12;
        PostMessageA(hwnd, kLightApoShowExisting, 0, 0);
        if (IsIconic(hwnd))
            ShowWindowAsync(hwnd, SW_RESTORE);
        else if (!IsWindowVisible(hwnd))
            ShowWindowAsync(hwnd, SW_SHOW);
        // Ask for a clean synchronous-style repaint on the target thread.
        InvalidateRect(hwnd, nullptr, FALSE);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid)
            AllowSetForegroundWindow(pid);
        SetForegroundWindow(hwnd);
        return;
    }
    std::wstring exe = lightapo_exe_path();
    if (!exe.empty()) {
        ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}
