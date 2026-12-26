#include "platform/action_log.h"

#include <windows.h>

#include <cstdio>
#include <mutex>

#include "platform/util.h"

namespace {

std::mutex g_log_mutex;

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
