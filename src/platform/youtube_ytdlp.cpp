#include "youtube_ytdlp.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <cwchar>
#include <limits>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include <tlhelp32.h>

#include "platform/platform_internal.h"
#include "platform/util.h"

namespace {

constexpr const wchar_t* kYtDlpDownloadUrl =
    L"https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe";

std::once_flag g_job_once;
HANDLE g_job = nullptr;
std::mutex g_download_mutex;

// yt-dlp jobs: one cancellable process per kind. Starting a new job of the
// same kind cancels the previous one (its process tree is terminated via
// its per-process job object); different kinds run independently. No
// thread ever waits on a mutex held by a long yt-dlp run.
enum class JobKind { Resolve, SearchSongs, SearchPlaylists, Listing, Download };

struct JobEntry {
    uint64_t id = 0;
    HANDLE cancel = nullptr; // manual-reset event
};
std::mutex g_jobs_mutex;
std::map<JobKind, JobEntry> g_jobs;
uint64_t g_job_seq = 0;

uint64_t register_job(JobKind kind, HANDLE& cancel_out)
{
    std::lock_guard<std::mutex> lock(g_jobs_mutex);
    auto it = g_jobs.find(kind);
    if (it != g_jobs.end() && it->second.cancel)
        SetEvent(it->second.cancel); // supersede previous run of this kind
    JobEntry entry;
    entry.id = ++g_job_seq;
    entry.cancel = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_jobs[kind] = entry;
    cancel_out = entry.cancel;
    return entry.id;
}

void unregister_job(JobKind kind, uint64_t id)
{
    std::lock_guard<std::mutex> lock(g_jobs_mutex);
    auto it = g_jobs.find(kind);
    if (it != g_jobs.end() && it->second.id == id) {
        if (it->second.cancel)
            CloseHandle(it->second.cancel);
        g_jobs.erase(it);
    }
}

void cancel_job_kind(JobKind kind)
{
    std::lock_guard<std::mutex> lock(g_jobs_mutex);
    auto it = g_jobs.find(kind);
    if (it != g_jobs.end() && it->second.cancel)
        SetEvent(it->second.cancel);
}

HANDLE kill_on_close_job()
{
    std::call_once(g_job_once, []() {
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        if (!job)
            return;
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
            CloseHandle(job);
            return;
        }
        g_job = job;
    });
    return g_job;
}

std::wstring quote_arg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    size_t i = 0;
    while (true) {
        size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++i;
            ++backslashes;
        }
        if (i == arg.size()) {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            ++i;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(arg[i]);
            ++i;
        }
    }
    out.push_back(L'"');
    return out;
}

std::wstring trim_ws(const std::wstring& value)
{
    const size_t first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return std::wstring();
    const size_t last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::wstring find_in_path(const wchar_t* exe_name)
{
    // Search only the explicit PATH entries (never the current directory).
    DWORD n = GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (n <= 1)
        return std::wstring();
    std::wstring path(n, L'\0');
    const DWORD m = GetEnvironmentVariableW(L"PATH", &path[0], n);
    if (m == 0 || m >= n)
        return std::wstring();
    path.resize(m);
    size_t pos = 0;
    while (pos <= path.size()) {
        const size_t semi = path.find(L';', pos);
        std::wstring dir = path.substr(pos, semi == std::wstring::npos ? std::wstring::npos
                                                                        : semi - pos);
        pos = semi == std::wstring::npos ? path.size() + 1 : semi + 1;
        while (!dir.empty() && (dir.back() == L' ' || dir.back() == L'\t'))
            dir.pop_back();
        if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"')
            dir = dir.substr(1, dir.size() - 2);
        if (dir.empty())
            continue;
        const std::wstring candidate = join_path(dir, exe_name);
        if (file_exists(candidate))
            return candidate;
    }
    return std::wstring();
}

std::wstring youtube_temp_dir()
{
    const std::wstring local = local_app_data_dir();
    std::wstring base = local;
    if (base.empty()) {
        wchar_t tmp[MAX_PATH];
        const DWORD len = GetTempPathW(MAX_PATH, tmp);
        if (len == 0 || len >= MAX_PATH)
            return std::wstring();
        base = join_path(std::wstring(tmp), L"LightMusic");
        ensure_dir(base);
    }
    if (base.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(base, L"youtube"), L"tmp");
    ensure_dir(dir);
    return dir;
}

struct ProcessResult {
    bool started = false;
    bool timed_out = false;
    bool cancelled = false;
    int exit_code = -1;
    std::wstring out;
    std::wstring err;
};

ProcessResult run_capture(const std::wstring& exe, const std::vector<std::wstring>& args,
                          int timeout_ms, JobKind kind)
{
    ProcessResult result;
    HANDLE cancel_event = nullptr;
    const uint64_t job_id = register_job(kind, cancel_event);
    const std::wstring tmp = youtube_temp_dir();
    if (exe.empty()) {
        unregister_job(kind, job_id);
        return result;
    }
    std::wstring out_path;
    std::wstring err_path;
    if (!tmp.empty()) {
        static volatile LONG counter = 0;
        const LONG seq = InterlockedIncrement(&counter);
        wchar_t suffix[64];
        swprintf(suffix, 64, L"yt%lu-%ld", static_cast<unsigned long>(GetCurrentProcessId()), seq);
        out_path = join_path(tmp, std::wstring(suffix) + L".out");
        err_path = join_path(tmp, std::wstring(suffix) + L".err");
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE h_out = CreateFileW(out_path.c_str(), GENERIC_WRITE | GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    HANDLE h_err = CreateFileW(err_path.c_str(), GENERIC_WRITE | GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    HANDLE h_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h_out == INVALID_HANDLE_VALUE || h_err == INVALID_HANDLE_VALUE ||
        h_in == INVALID_HANDLE_VALUE) {
        if (h_out != INVALID_HANDLE_VALUE)
            CloseHandle(h_out);
        if (h_err != INVALID_HANDLE_VALUE)
            CloseHandle(h_err);
        if (h_in != INVALID_HANDLE_VALUE)
            CloseHandle(h_in);
        result.err = L"Unable to create temporary files.";
        unregister_job(kind, job_id);
        return result;
    }

    std::wstring cmd = quote_arg(exe);
    for (const std::wstring& arg : args)
        cmd += L" " + quote_arg(arg);

    // Inherit only our three std handles (never another worker's capture files).
    HANDLE inherit_handles[3] = { h_in, h_out, h_err };
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<BYTE> attr_buf(attr_size > 0 ? attr_size : 1);
    auto attr_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
    const bool attr_init =
        attr_size > 0 && InitializeProcThreadAttributeList(attr_list, 1, 0, &attr_size);
    const bool attr_ok =
        attr_init &&
        UpdateProcThreadAttribute(attr_list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  inherit_handles, sizeof(inherit_handles), nullptr, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.StartupInfo.wShowWindow = SW_HIDE;
    si.StartupInfo.hStdInput = h_in;
    si.StartupInfo.hStdOutput = h_out;
    si.StartupInfo.hStdError = h_err;
    if (attr_ok)
        si.lpAttributeList = attr_list;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
    cmd_buf.push_back(L'\0');
    // Per-process job object, assigned while suspended so children spawned
    // in the first instants (PyInstaller python worker) are inside it too.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    }
    const DWORD create_flags =
        CREATE_NO_WINDOW | CREATE_SUSPENDED | (attr_ok ? EXTENDED_STARTUPINFO_PRESENT : 0u);
    const BOOL ok = CreateProcessW(exe.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE,
                                   create_flags, nullptr, nullptr, &si.StartupInfo, &pi);
    if (attr_init)
        DeleteProcThreadAttributeList(attr_list);
    CloseHandle(h_in);
    CloseHandle(h_out);
    CloseHandle(h_err);
    if (!ok) {
        if (job)
            CloseHandle(job);
        DeleteFileW(out_path.c_str());
        DeleteFileW(err_path.c_str());
        result.err = L"Unable to start yt-dlp.";
        unregister_job(kind, job_id);
        return result;
    }
    result.started = true;
    if (HANDLE global_job = kill_on_close_job())
        AssignProcessToJobObject(global_job, pi.hProcess);
    if (job)
        AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    {
        HANDLE waits[2] = { pi.hProcess, cancel_event };
        const DWORD waited = WaitForMultipleObjects(2, waits, FALSE,
                                                    static_cast<DWORD>(timeout_ms));
        if (waited == WAIT_TIMEOUT) {
            result.timed_out = true;
        } else if (waited == WAIT_OBJECT_0 + 1) {
            result.cancelled = true;
        }
        if (result.timed_out || result.cancelled) {
            // Terminate the whole tree (wrapper + python child + node).
            if (job)
                TerminateJobObject(job, 2);
            else
                TerminateProcess(pi.hProcess, 2);
            WaitForSingleObject(pi.hProcess, 2000);
        }
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exit_code = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (job)
        CloseHandle(job); // KILL_ON_JOB_CLOSE sweeps any leftover children
    unregister_job(kind, job_id);

    std::string bytes;
    if (!out_path.empty() && lm_read_file_bytes(out_path, bytes))
        result.out = lm_utf8_to_wide(bytes);
    bytes.clear();
    if (!err_path.empty() && lm_read_file_bytes(err_path, bytes))
        result.err = lm_utf8_to_wide(bytes);
    if (!out_path.empty())
        DeleteFileW(out_path.c_str());
    if (!err_path.empty())
        DeleteFileW(err_path.c_str());
    return result;
}

std::wstring youtube_error_from(const ProcessResult& res)
{
    std::wstring detail;
    size_t pos = 0;
    while (pos < res.err.size()) {
        size_t eol = res.err.find(L'\n', pos);
        std::wstring line = trim_ws(res.err.substr(
            pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos));
        pos = eol == std::wstring::npos ? res.err.size() : eol + 1;
        if (line.empty())
            continue;
        if (line.compare(0, 6, L"ERROR:") == 0) {
            line = trim_ws(line.substr(6));
            if (!line.empty())
                detail = line;
        } else if (detail.empty()) {
            detail = line;
        }
    }
    if (detail.empty())
        detail = res.timed_out ? L"Timed out." : L"yt-dlp failed.";
    if (detail.size() > 160)
        detail = detail.substr(0, 157) + L"...";
    return L"YouTube: " + detail;
}

bool winhttp_download(const std::wstring& url, const std::wstring& dest, std::wstring& error)
{
    auto fail = [&error](const wchar_t* message) {
        error = message;
        return false;
    };
    const size_t scheme = url.find(L"://");
    if (scheme == std::wstring::npos)
        return fail(L"Invalid download URL.");
    const std::wstring host_part = url.substr(scheme + 3);
    const size_t slash = host_part.find(L'/');
    if (slash == std::wstring::npos)
        return fail(L"Invalid download URL.");
    const std::wstring host = host_part.substr(0, slash);
    const std::wstring path = host_part.substr(slash);

    HINTERNET session = WinHttpOpen(L"LightMusic/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(L"LightMusic/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        return fail(L"Could not start the download (WinHTTP).");
    DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));

    HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                      WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(request, nullptr)) {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            const std::wstring part = dest + L".part";
            HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                unsigned long long total = 0;
                std::vector<char> buffer(64 * 1024);
                DWORD got = 0;
                bool write_ok = true;
                while (WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()),
                                       &got) && got > 0) {
                    DWORD wrote = 0;
                    if (!WriteFile(file, buffer.data(), got, &wrote, nullptr) || wrote != got) {
                        write_ok = false;
                        break;
                    }
                    total += got;
                }
                CloseHandle(file);
                if (write_ok && total > 1024 * 1024 &&
                    MoveFileExW(part.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    ok = true;
                } else {
                    DeleteFileW(part.c_str());
                }
            }
        }
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (!ok && error.empty())
        error = L"Could not download yt-dlp from GitHub.";
    return ok;
}

std::wstring ensure_ytdlp(std::wstring& error)
{
    error.clear();
    std::wstring found = find_ytdlp_path();
    if (!found.empty())
        return found;
    std::lock_guard<std::mutex> lock(g_download_mutex);
    found = find_ytdlp_path();
    if (!found.empty())
        return found;
    const std::wstring tools = youtube_tools_dir();
    if (tools.empty()) {
        error = L"YouTube: could not create the tools folder.";
        return std::wstring();
    }
    const std::wstring dest = join_path(tools, L"yt-dlp.exe");
    std::wstring download_error;
    if (!winhttp_download(kYtDlpDownloadUrl, dest, download_error)) {
        error = download_error.empty() ? L"YouTube: could not download yt-dlp."
                                       : L"YouTube: " + download_error;
        return std::wstring();
    }
    return dest;
}

std::vector<std::wstring> base_args()
{
    std::vector<std::wstring> args = { L"--ignore-config", L"--no-warnings", L"--no-progress" };
    const bool has_node = !find_in_path(L"node.exe").empty();
    if (has_node) {
        args.push_back(L"--js-runtimes");
        args.push_back(L"node");
    }
    return args;
}

} // namespace

void youtube_cancel_active_processes()
{
    {
        std::lock_guard<std::mutex> lock(g_jobs_mutex);
        for (auto& entry : g_jobs)
            if (entry.second.cancel)
                SetEvent(entry.second.cancel);
    }
    if (HANDLE job = kill_on_close_job())
        TerminateJobObject(job, 1);
}

void youtube_cancel_download()
{
    cancel_job_kind(JobKind::Download);
}

void youtube_cancel_resolve()
{
    cancel_job_kind(JobKind::Resolve);
}

void youtube_cleanup_temp()
{
    const std::wstring dir = youtube_temp_dir();
    if (dir.empty())
        return;
    WIN32_FIND_DATAW data{};
    HANDLE find = FindFirstFileW(join_path(dir, L"*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        DeleteFileW(join_path(dir, data.cFileName).c_str());
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

std::wstring youtube_cache_dir()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(local, L"youtube"), L"cache");
    ensure_dir(dir);
    return dir;
}

std::wstring youtube_tools_dir()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(join_path(local, L"youtube"), L"tools");
    ensure_dir(dir);
    return dir;
}

std::wstring find_ytdlp_path()
{
    const std::wstring beside = join_path(exe_dir(), L"yt-dlp.exe");
    if (file_exists(beside))
        return beside;
    const std::wstring tools = youtube_tools_dir();
    if (!tools.empty()) {
        const std::wstring bundled = join_path(tools, L"yt-dlp.exe");
        if (file_exists(bundled))
            return bundled;
    }
    return find_in_path(L"yt-dlp.exe");
}

std::wstring find_cached_youtube_file(const std::wstring& video_id)
{
    if (video_id.empty())
        return std::wstring();
    const std::wstring cache = youtube_cache_dir();
    if (cache.empty())
        return std::wstring();
    for (const wchar_t* ext : { L".m4a", L".mp4" }) {
        const std::wstring path = join_path(cache, video_id + ext);
        if (file_exists(path))
            return path;
    }
    return std::wstring();
}

bool fetch_youtube_listing(const std::wstring& url, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out, std::wstring& error_out)
{
    title_out.clear();
    entries_out.clear();
    error_out.clear();
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    std::vector<std::wstring> args = base_args();
    args.push_back(L"--flat-playlist");
    args.push_back(L"--print");
    args.push_back(L"E\t%(id)s\t%(title)j\t%(channel)j\t%(duration)s");
    args.push_back(L"--print");
    args.push_back(L"playlist:P\t%(title)j");
    args.push_back(url);
    const ProcessResult res = run_capture(exe, args, 60000, JobKind::Listing);
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    if (res.timed_out || res.exit_code != 0) {
        error_out = youtube_error_from(res);
        return false;
    }
    if (!parse_youtube_listing(res.out, title_out, entries_out)) {
        error_out = L"YouTube: no playable tracks found.";
        return false;
    }
    return true;
}

bool search_youtube_songs(const std::wstring& query,
                          std::vector<YouTubeEntry>& results_out,
                          std::wstring& error_out)
{
    results_out.clear();
    error_out.clear();
    if (trim_ws(query).empty()) {
        error_out = L"YouTube: type something to search.";
        return false;
    }
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    std::vector<std::wstring> args = base_args();
    args.push_back(L"--flat-playlist");
    args.push_back(L"--playlist-end");
    args.push_back(L"50");
    args.push_back(L"--print");
    args.push_back(L"E\t%(id)s\t%(title)j\t%(channel)j\t%(duration)s");
    args.push_back(youtube_song_search_url(query));
    const ProcessResult res = run_capture(exe, args, 20000, JobKind::SearchSongs);
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    if (res.timed_out || res.exit_code != 0) {
        error_out = youtube_error_from(res);
        return false;
    }
    std::wstring ignored_title;
    if (!parse_youtube_listing(res.out, ignored_title, results_out)) {
        error_out = L"YouTube: no songs found.";
        return false;
    }
    return true;
}

bool search_youtube_playlists(const std::wstring& query,
                              std::vector<YouTubeSearchResult>& results_out,
                              std::wstring& error_out)
{
    results_out.clear();
    error_out.clear();
    if (trim_ws(query).empty()) {
        error_out = L"YouTube: type something to search.";
        return false;
    }
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    std::vector<std::wstring> args = base_args();
    args.push_back(L"--flat-playlist");
    args.push_back(L"--playlist-end");
    args.push_back(L"50");
    args.push_back(L"--print");
    args.push_back(L"S\t%(id)s\t%(title)j\t%(channel)j");
    args.push_back(youtube_playlist_search_url(query));
    const ProcessResult res = run_capture(exe, args, 20000, JobKind::SearchPlaylists);
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    if (res.timed_out || res.exit_code != 0) {
        error_out = youtube_error_from(res);
        return false;
    }
    if (!parse_youtube_search_results(res.out, results_out)) {
        error_out = L"YouTube: no playlists found.";
        return false;
    }
    return true;
}

bool download_youtube_audio(const std::wstring& video_id, std::wstring& file_out,
                            std::wstring& error_out)
{
    file_out.clear();
    error_out.clear();
    const std::wstring cached = find_cached_youtube_file(video_id);
    if (!cached.empty()) {
        file_out = cached;
        return true;
    }
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    const std::wstring cache = youtube_cache_dir();
    if (cache.empty()) {
        error_out = L"YouTube: could not create the cache folder.";
        return false;
    }
    std::vector<std::wstring> args = base_args();
    args.push_back(L"--no-playlist");
    args.push_back(L"-f");
    args.push_back(L"bestaudio[ext=m4a]/bestaudio[ext=mp4]");
    args.push_back(L"-o");
    args.push_back(join_path(cache, video_id + L".%(ext)s"));
    args.push_back(L"https://www.youtube.com/watch?v=" + video_id);
    // Hours-long tracks can take far longer than 5 min to download on slow
    // links; do not kill the transfer (track change / quit cancel it).
    const ProcessResult res =
        run_capture(exe, args, (std::numeric_limits<int>::max)(), JobKind::Download);
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    file_out = find_cached_youtube_file(video_id);
    if (res.timed_out || res.exit_code != 0 || file_out.empty()) {
        error_out = youtube_error_from(res);
        if (file_out.empty() && res.exit_code == 0)
            error_out = L"YouTube: audio stream unavailable.";
        return false;
    }
    return true;
}

bool resolve_youtube_stream_info(const std::wstring& video_id, YoutubeStreamInfo& info_out,
                                 std::wstring& error_out)
{
    info_out = YoutubeStreamInfo{};
    error_out.clear();
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    std::vector<std::wstring> args = base_args();
    args.push_back(L"--no-playlist");
    args.push_back(L"--print");
    args.push_back(L"urls");
    args.push_back(L"--print");
    args.push_back(L"UA\t%(http_headers.User-Agent)s");
    args.push_back(L"--print");
    args.push_back(L"DUR\t%(duration)s");
    args.push_back(L"-f");
    args.push_back(L"bestaudio[ext=m4a]/bestaudio[ext=mp4]");
    args.push_back(L"https://www.youtube.com/watch?v=" + video_id);
    const ProcessResult res = run_capture(exe, args, 25000, JobKind::Resolve);
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    if (res.timed_out || res.exit_code != 0 ||
        !parse_youtube_stream_url(res.out, info_out.url)) {
        error_out = youtube_error_from(res);
        return false;
    }
    auto printed_field = [&res](const wchar_t* tag) {
        const std::wstring needle = std::wstring(tag) + L"\t";
        const size_t pos = res.out.find(needle);
        if (pos == std::wstring::npos)
            return std::wstring();
        const size_t eol = res.out.find_first_of(L"\r\n", pos);
        std::wstring value = trim_ws(res.out.substr(
            pos + needle.size(),
            eol == std::wstring::npos ? std::wstring::npos : eol - pos - needle.size()));
        return value == L"NA" ? std::wstring() : value;
    };
    info_out.user_agent = printed_field(L"UA");
    const std::wstring dur = printed_field(L"DUR");
    if (!dur.empty()) {
        const double seconds = std::wcstod(dur.c_str(), nullptr);
        if (seconds > 0.0)
            info_out.duration_sec = seconds;
    }
    return true;
}
