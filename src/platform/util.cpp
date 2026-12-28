#include "platform/util.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <vector>

#include "platform/platform_internal.h"

namespace {

bool g_dev_mode = false;

bool dir_exists_raw(const std::wstring& path)
{
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool create_one_dir(const std::wstring& path)
{
    if (CreateDirectoryW(path.c_str(), nullptr))
        return true;
    DWORD err = GetLastError();
    if (err == ERROR_ALREADY_EXISTS)
        return dir_exists_raw(path);
    // Some roots (for example a UNC share root) report access denied even
    // though they already exist and are usable.
    return dir_exists_raw(path);
}

bool write_all_bytes(HANDLE file, const void* data, size_t size)
{
    const char* bytes = static_cast<const char*>(data);
    size_t total = 0;
    while (total < size) {
        const DWORD want = static_cast<DWORD>(std::min<size_t>(size - total, 1u << 20));
        DWORD wrote = 0;
        if (!WriteFile(file, bytes + total, want, &wrote, nullptr) || wrote == 0)
            return false;
        total += wrote;
    }
    return true;
}

} // namespace

uint64_t qpc_now_ms()
{
    static const uint64_t freq = []() -> uint64_t {
        LARGE_INTEGER f{};
        if (!QueryPerformanceFrequency(&f) || f.QuadPart <= 0)
            return 1;
        return static_cast<uint64_t>(f.QuadPart);
    }();
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    uint64_t ticks = static_cast<uint64_t>(c.QuadPart);
    return (ticks / freq) * 1000ull + ((ticks % freq) * 1000ull) / freq;
}

int64_t unix_now()
{
    using namespace std::chrono;
    return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
}

std::wstring exe_path()
{
    std::vector<wchar_t> buf(1024);
    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0)
            return std::wstring();
        if (n < buf.size() - 1)
            return std::wstring(buf.data(), n);
        buf.resize(buf.size() * 2);
    }
    return std::wstring();
}

std::wstring exe_dir()
{
    return parent_dir_of(exe_path());
}

void lm_set_dev_mode(bool dev)
{
    g_dev_mode = dev;
}

bool lm_dev_mode()
{
    return g_dev_mode;
}

const wchar_t* lm_data_folder_name()
{
    return g_dev_mode ? L"LightMusic-DEV" : L"LightMusic";
}

std::wstring app_data_dir()
{
    std::wstring base;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, KF_FLAG_DEFAULT, nullptr, &known)) && known) {
        base = known;
        CoTaskMemFree(known);
    }
    if (base.empty()) {
        wchar_t buf[MAX_PATH] = {};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, buf)))
            base = buf;
    }
    if (base.empty()) {
        DWORD n = GetEnvironmentVariableW(L"APPDATA", nullptr, 0);
        if (n > 1) {
            std::wstring value(n, L'\0');
            DWORD m = GetEnvironmentVariableW(L"APPDATA", &value[0], n);
            if (m > 0 && m < n) {
                value.resize(m);
                base = value;
            }
        }
    }
    if (base.empty())
        return std::wstring();

    std::wstring dir = join_path(base, lm_data_folder_name());
    if (!ensure_dir(dir))
        return std::wstring();
    return dir;
}

std::wstring local_app_data_dir()
{
    std::wstring base;
    PWSTR known = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &known)) &&
        known) {
        base = known;
        CoTaskMemFree(known);
    }
    if (base.empty()) {
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
        if (n > 1) {
            std::wstring value(n, L'\0');
            DWORD m = GetEnvironmentVariableW(L"LOCALAPPDATA", &value[0], n);
            if (m > 0 && m < n) {
                value.resize(m);
                base = value;
            }
        }
    }
    if (base.empty())
        return std::wstring();
    std::wstring dir = join_path(base, lm_data_folder_name());
    if (!ensure_dir(dir))
        return std::wstring();
    return dir;
}

std::wstring platform_data_file(const wchar_t* name)
{
    const std::wstring dir = app_data_dir();
    if (dir.empty())
        return std::wstring();
    return join_path(dir, name);
}

std::wstring file_name_of(const std::wstring& path)
{
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring::npos)
        return path;
    return path.substr(pos + 1);
}

std::wstring stem_of(const std::wstring& path)
{
    std::wstring name = file_name_of(path);
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0)
        return name;
    return name.substr(0, dot);
}

std::wstring parent_dir_of(const std::wstring& path)
{
    if (path.empty())
        return std::wstring();
    std::wstring p = path;
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) {
        if (p.size() == 3 && p[1] == L':')
            break; // keep drive root "C:\"
        p.pop_back();
    }
    size_t pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos)
        return std::wstring();
    if (pos == 0)
        return p.substr(0, 1);
    if (pos == 2 && p[1] == L':')
        return p.substr(0, 3);
    return p.substr(0, pos);
}

std::wstring join_path(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (b.empty())
        return a;
    wchar_t last = a.back();
    if (last == L'\\' || last == L'/')
        return a + b;
    return a + L"\\" + b;
}

bool file_exists(const std::wstring& path)
{
    if (path.empty())
        return false;
    std::wstring ext = lm_extend_path(path);
    DWORD attrs = GetFileAttributesW(ext.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return false;
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool ensure_dir(const std::wstring& path)
{
    if (path.empty())
        return false;
    std::wstring p = path;
    for (wchar_t& c : p) {
        if (c == L'/')
            c = L'\\';
    }
    // Trim trailing separators, keeping roots intact.
    while (p.size() > 1 && p.back() == L'\\') {
        if (p.size() == 3 && p[1] == L':')
            break;
        if (p.size() > 2 && p[0] == L'\\' && p[1] == L'\\' && p.find(L'\\', 2) == p.size() - 1)
            break;
        p.pop_back();
    }
    if (p.empty())
        return false;

    std::wstring ext = lm_extend_path(p);
    if (dir_exists_raw(ext))
        return true;

    size_t start = 0;
    if (ext.compare(0, 8, L"\\\\?\\UNC\\") == 0) {
        size_t s1 = ext.find(L'\\', 8);
        if (s1 == std::wstring::npos)
            return false;
        size_t s2 = ext.find(L'\\', s1 + 1);
        if (s2 == std::wstring::npos)
            return create_one_dir(ext);
        start = s2 + 1;
    } else if (ext.compare(0, 4, L"\\\\?\\") == 0) {
        start = (ext.size() > 6 && ext[5] == L':' && ext[6] == L'\\') ? 7 : 4;
    } else if (ext.compare(0, 2, L"\\\\") == 0) {
        size_t s1 = ext.find(L'\\', 2);
        if (s1 == std::wstring::npos)
            return false;
        size_t s2 = ext.find(L'\\', s1 + 1);
        if (s2 == std::wstring::npos)
            return create_one_dir(ext);
        start = s2 + 1;
    } else if (ext.size() >= 3 && ext[1] == L':' && ext[2] == L'\\') {
        start = 3;
    }

    bool ok = true;
    for (size_t pos = start; pos < ext.size();) {
        size_t next = ext.find(L'\\', pos);
        if (next == std::wstring::npos)
            break;
        if (next > 0 && !create_one_dir(ext.substr(0, next)))
            ok = false;
        pos = next + 1;
    }
    if (!create_one_dir(ext))
        ok = false;
    return ok && dir_exists_raw(ext);
}

// ---------------------------------------------------------------------------
// Internal helpers

std::string lm_wide_to_utf8(const std::wstring& wide)
{
    if (wide.empty())
        return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return std::string();
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring lm_utf8_to_wide(const std::string& utf8)
{
    if (utf8.empty())
        return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0)
        return std::wstring();
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &out[0], n);
    return out;
}

std::wstring lm_ansi_to_wide(const std::string& ansi)
{
    if (ansi.empty())
        return std::wstring();
    int n = MultiByteToWideChar(CP_ACP, 0, ansi.data(), static_cast<int>(ansi.size()), nullptr, 0);
    if (n <= 0)
        return std::wstring();
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, ansi.data(), static_cast<int>(ansi.size()), &out[0], n);
    return out;
}

std::wstring lm_extend_path(const std::wstring& path)
{
    if (path.size() < 240 || path.compare(0, 4, L"\\\\?\\") == 0)
        return path;
    if (path.compare(0, 2, L"\\\\") == 0)
        return L"\\\\?\\UNC\\" + path.substr(2);
    if (path.size() >= 2 && path[1] == L':')
        return L"\\\\?\\" + path;
    return path;
}

bool lm_read_file_bytes(const std::wstring& path, std::string& out)
{
    out.clear();
    if (path.empty())
        return false;
    std::wstring ext = lm_extend_path(path);
    HANDLE h = CreateFileW(ext.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || size.QuadPart < 0) {
        CloseHandle(h);
        return false;
    }
    const uint64_t kMaxBytes = 512ull * 1024ull * 1024ull;
    if (static_cast<uint64_t>(size.QuadPart) > kMaxBytes) {
        CloseHandle(h);
        return false;
    }
    out.resize(static_cast<size_t>(size.QuadPart));
    size_t total = 0;
    while (total < out.size()) {
        DWORD want = static_cast<DWORD>(std::min<size_t>(out.size() - total, 1u << 20));
        DWORD got = 0;
        if (!ReadFile(h, &out[total], want, &got, nullptr)) {
            CloseHandle(h);
            out.clear();
            return false;
        }
        if (got == 0)
            break;
        total += got;
    }
    CloseHandle(h);
    out.resize(total);
    return true;
}

bool lm_write_file_atomic(const std::wstring& path, const std::string& data)
{
    if (path.empty())
        return false;
    std::wstring dir = parent_dir_of(path);
    if (!dir.empty() && !ensure_dir(dir))
        return false;

    static std::atomic<unsigned> counter{ 0 };
    unsigned seq = counter.fetch_add(1, std::memory_order_relaxed);
    wchar_t suffix[80];
    swprintf(suffix, 80, L".tmp.%lu.%u.%llu", static_cast<unsigned long>(GetCurrentProcessId()), seq,
             static_cast<unsigned long long>(qpc_now_ms()));

    std::wstring tmp = lm_extend_path(path + suffix);
    std::wstring dst = lm_extend_path(path);
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;

    bool ok = write_all_bytes(h, data.data(), data.size());
    if (ok && !FlushFileBuffers(h))
        ok = false;
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

bool lm_write_file_atomic_bytes(const std::wstring& path, const void* data, size_t size)
{
    if (path.empty())
        return false;
    static std::atomic<unsigned long long> counter{ 0 };
    const unsigned long long seq = counter.fetch_add(1);
    wchar_t suffix[32];
    swprintf(suffix, 32, L".dl%llu.tmp", seq);
    const std::wstring tmp = path + suffix;
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    const bool ok = write_all_bytes(h, data, size);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
