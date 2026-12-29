#include "platform/action_log.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>

#include "platform/util.h"

namespace {

std::mutex g_log_mutex;
std::atomic<bool> g_startup_trace{ false };
LARGE_INTEGER g_startup_qpc{};
LARGE_INTEGER g_startup_freq{};

std::wstring log_path()
{
    const std::wstring base = local_app_data_dir();
    if (base.empty())
        return std::wstring();
    return join_path(join_path(base, L"logs"), L"lightmusic.log");
}

void rotate_if_needed(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return;
    const ULONGLONG size =
        (static_cast<ULONGLONG>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    if (size < (1024ull * 1024ull))
        return;
    const std::wstring prev = join_path(parent_dir_of(path), L"lightmusic.1.log");
    DeleteFileW(prev.c_str());
    MoveFileW(path.c_str(), prev.c_str());
}

} // namespace

void lm_log(const wchar_t* category, const std::wstring& message)
{
    std::lock_guard<std::mutex> lock(g_log_mutex);
    const std::wstring path = log_path();
    if (path.empty())
        return;
    ensure_dir(parent_dir_of(path));
    rotate_if_needed(path);

    std::wstring clean = message;
    for (wchar_t& c : clean)
        if (c == L'\r' || c == L'\n')
            c = L' ';
    if (clean.size() > 500)
        clean.resize(500);

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[48];
    swprintf(stamp, 48, L"%04d-%02d-%02d %02d:%02d:%02d.%03d", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring line = stamp;
    line += L" [";
    line += category ? category : L"app";
    line += L"] ";
    line += clean;
    line += L"\r\n";

    if (FILE* f = _wfopen(path.c_str(), L"a")) {
        fputws(line.c_str(), f);
        fclose(f);
    }
}

void lm_startup_trace_enable(bool enabled)
{
    if (!enabled)
        return;
    QueryPerformanceFrequency(&g_startup_freq);
    QueryPerformanceCounter(&g_startup_qpc);
    g_startup_trace.store(true);
}

namespace {

struct ProcessMemoryCountersEx {
    DWORD cb;
    DWORD PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
    SIZE_T PrivateUsage;
};

using GetProcessMemoryInfoFn = BOOL(WINAPI*)(HANDLE, ProcessMemoryCountersEx*, DWORD);

void append_process_stats(std::wstring& line)
{
    HMODULE psapi = GetModuleHandleW(L"psapi.dll");
    if (!psapi)
        psapi = LoadLibraryW(L"psapi.dll");
    const auto get_info = psapi
        ? reinterpret_cast<GetProcessMemoryInfoFn>(
              reinterpret_cast<void*>(GetProcAddress(psapi, "GetProcessMemoryInfo")))
        : nullptr;
    ProcessMemoryCountersEx counters{};
    counters.cb = sizeof(counters);
    wchar_t stats[96];
    if (get_info && get_info(GetCurrentProcess(), &counters, sizeof(counters))) {
        DWORD handles = 0;
        GetProcessHandleCount(GetCurrentProcess(), &handles);
        swprintf(stats, 96, L" priv=%lluKB ws=%lluKB h=%lu",
                 static_cast<unsigned long long>(counters.PrivateUsage / 1024),
                 static_cast<unsigned long long>(counters.WorkingSetSize / 1024), handles);
        line += stats;
    }
}

} // namespace

void lm_startup_mark(const wchar_t* stage)
{
    if (!g_startup_trace.load())
        return;
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    double ms = 0.0;
    if (g_startup_freq.QuadPart > 0) {
        ms = static_cast<double>(now.QuadPart - g_startup_qpc.QuadPart) * 1000.0 /
             static_cast<double>(g_startup_freq.QuadPart);
    }
    wchar_t buf[64];
    swprintf(buf, 64, L"+%.1fms", ms);
    std::wstring line = buf;
    append_process_stats(line);
    line += L" ";
    line += (stage ? stage : L"");
    lm_log(L"startup", line);
}
