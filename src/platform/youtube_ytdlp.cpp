#include <winsock2.h>
#include <ws2tcpip.h>

#include "youtube_ytdlp.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <atomic>
#include <windows.h>
#include <iphlpapi.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <filesystem>

#include <ctime>
#include <cwchar>
#include <limits>
#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <tlhelp32.h>

#include "platform/action_log.h"
#include "platform/decoder_internal.h"
#include "platform/egress_proxy.h"
#include "json.h"
#include "utf8.h"
#include "youtube_policy.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

bool sha256_file_hex(const std::wstring& path, std::wstring& hex_out);

namespace {

constexpr const wchar_t* kYtDlpDownloadUrl =
    L"https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp.exe";
constexpr const wchar_t* kYtDlpSumsUrl =
    L"https://github.com/yt-dlp/yt-dlp/releases/latest/download/SHA2-256SUMS";

// Per-video/source refusal memory (protected: resolve/download run on workers).
std::mutex g_refusal_mutex;
YoutubeRefusalMemory g_refusals;
std::mutex g_player_hook_mutex;
YoutubePlayerHttpHook g_player_http_hook;

uint64_t refusal_now_sec()
{
    const std::time_t now = std::time(nullptr);
    return now > 0 ? static_cast<uint64_t>(now) : 0;
}

bool refusal_cooling(const std::wstring& video_id, YoutubeSource source,
                     YoutubeErrorKind* kind_out)
{
    std::lock_guard<std::mutex> lock(g_refusal_mutex);
    const uint64_t now = refusal_now_sec();
    if (kind_out != nullptr)
        *kind_out = g_refusals.last_kind(video_id, source, now);
    return g_refusals.is_cooling(video_id, source, now);
}

void refusal_mark(const std::wstring& video_id, YoutubeSource source, YoutubeErrorKind kind)
{
    if (video_id.empty() || youtube_refusal_cooldown_sec(kind) == 0)
        return;
    std::lock_guard<std::mutex> lock(g_refusal_mutex);
    g_refusals.mark_refused(video_id, source, kind, refusal_now_sec());
}

void refusal_clear_video(const std::wstring& video_id)
{
    std::lock_guard<std::mutex> lock(g_refusal_mutex);
    g_refusals.clear_video(video_id);
}

std::once_flag g_job_once;
HANDLE g_job = nullptr;
std::mutex g_download_mutex;

// yt-dlp jobs: one cancellable process per kind. Starting a new job of the
// same kind cancels the previous one (its process tree is terminated via
// its per-process job object); different kinds run independently. No
// thread ever waits on a mutex held by a long yt-dlp run.
enum class JobKind { Resolve, SearchSongs, SearchPlaylists, Listing, Download };

const wchar_t* job_kind_name(JobKind kind)
{
    switch (kind) {
    case JobKind::Resolve:
        return L"Resolve";
    case JobKind::SearchSongs:
        return L"SearchSongs";
    case JobKind::SearchPlaylists:
        return L"SearchPlaylists";
    case JobKind::Listing:
        return L"Listing";
    case JobKind::Download:
        return L"Download";
    }
    return L"?";
}

std::wstring log_first_line(const std::wstring& text)
{
    const size_t eol = text.find(L'\n');
    std::wstring line = eol == std::wstring::npos ? text : text.substr(0, eol);
    while (!line.empty()) {
        const wchar_t c = line.back();
        if (c != L' ' && c != L'\t' && c != L'\r')
            break;
        line.pop_back();
    }
    return line;
}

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
                          int timeout_ms, JobKind kind,
                          const std::wstring* cwd = nullptr)
{
    ProcessResult result;
    lm_log(L"ytdlp", std::wstring(L"start ") + job_kind_name(kind) + L" timeout=" +
                         std::to_wstring(timeout_ms));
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
    const wchar_t* work_dir = cwd && !cwd->empty() ? cwd->c_str() : nullptr;
    const BOOL ok = CreateProcessW(exe.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE,
                                   create_flags, nullptr, work_dir, &si.StartupInfo, &pi);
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
    lm_log(L"ytdlp", std::wstring(L"done ") + job_kind_name(kind) +
                         L" exit=" + std::to_wstring(result.exit_code) +
                         (result.timed_out ? L" timeout" : L"") +
                         (result.cancelled ? L" cancelled" : L"") +
                         (result.started ? L"" : L" not-started") +
                         (result.err.empty() ? std::wstring() : L" err=" + log_first_line(result.err)));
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

// min_bytes guards against saving an error page as the payload; small
// text payloads (checksums, plugin sources) pass a lower bound explicitly.
bool winhttp_download(const std::wstring& url, const std::wstring& dest, std::wstring& error,
                      unsigned long long min_bytes = 1024ull * 1024ull)
{
    const size_t scheme = url.find(L"://");
    if (scheme == std::wstring::npos) {
        error = L"Invalid download URL.";
        return false;
    }
    const std::wstring host_part = url.substr(scheme + 3);
    const size_t slash = host_part.find(L'/');
    if (slash == std::wstring::npos) {
        error = L"Invalid download URL.";
        return false;
    }
    const std::wstring host = host_part.substr(0, slash);
    const std::wstring path = host_part.substr(slash);

    // One full attempt on one session access type. AUTOMATIC_PROXY relies
    // on WPAD, which fails or stalls on machines without a discovery
    // server, so a failed attempt is retried on a default-proxy session
    // before giving up (previously the fallback only ran when WinHttpOpen
    // itself failed, never when connect/send failed).
    auto attempt_with = [&](DWORD access_type) -> bool {
        HINTERNET session = WinHttpOpen(L"LightMusic/1.0", access_type, WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) {
            lm_log(L"ytdlp", L"winhttp open failed err=" +
                                 std::to_wstring(static_cast<long long>(GetLastError())) +
                                 L" host=" + host);
            return false;
        }
        DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(session, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect));
        WinHttpSetTimeouts(session, 15000, 15000, 30000, 60000);

        HINTERNET connect = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        HINTERNET request =
            connect ? WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         WINHTTP_FLAG_SECURE)
                    : nullptr;
        bool ok = false;
        if (!request) {
            lm_log(L"ytdlp", L"winhttp connect/open-request failed err=" +
                                 std::to_wstring(static_cast<long long>(GetLastError())) +
                                 L" host=" + host);
        } else if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                       WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
                   !WinHttpReceiveResponse(request, nullptr)) {
            lm_log(L"ytdlp", L"winhttp send/receive failed err=" +
                                 std::to_wstring(static_cast<long long>(GetLastError())) +
                                 L" host=" + host + L" path=" + path);
        } else {
            DWORD status = 0;
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX)) {
                status = 0;
            }
            if (status != 200) {
                lm_log(L"ytdlp", L"winhttp HTTP " + std::to_wstring(status) + L" " + path);
            } else {
                const std::wstring part = dest + L".part";
                HANDLE file = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    unsigned long long total = 0;
                    std::vector<char> buffer(64 * 1024);
                    DWORD got = 0;
                    bool write_ok = true;
                    while (WinHttpReadData(request, buffer.data(),
                                           static_cast<DWORD>(buffer.size()), &got) &&
                           got > 0) {
                        DWORD wrote = 0;
                        if (!WriteFile(file, buffer.data(), got, &wrote, nullptr) ||
                            wrote != got) {
                            write_ok = false;
                            break;
                        }
                        total += got;
                    }
                    CloseHandle(file);
                    if (write_ok && total >= min_bytes &&
                        MoveFileExW(part.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                        ok = true;
                    } else {
                        lm_log(L"ytdlp", L"winhttp body rejected bytes=" +
                                             std::to_wstring(total) + L" min=" +
                                             std::to_wstring(min_bytes) + L" " + path);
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
        return ok;
    };

    if (attempt_with(WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY))
        return true;
    if (attempt_with(WINHTTP_ACCESS_TYPE_DEFAULT_PROXY))
        return true;
    if (error.empty())
        error = L"Could not download yt-dlp from GitHub.";
    return false;
}

struct EgressEndpoint;
std::vector<EgressEndpoint> load_endpoints();
EgressEndpoint current_endpoint(const std::vector<EgressEndpoint>& endpoints);

uint64_t file_mtime_epoch(const std::wstring& path)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return 0;
    ULARGE_INTEGER ticks{};
    ticks.LowPart = data.ftLastWriteTime.dwLowDateTime;
    ticks.HighPart = data.ftLastWriteTime.dwHighDateTime;
    const uint64_t unix_100ns = ticks.QuadPart;
    const uint64_t epoch_100ns = 11644473600ull * 10000000ull;
    return unix_100ns > epoch_100ns ? (unix_100ns - epoch_100ns) / 10000000ull : 0;
}

// Downloads the latest yt-dlp to a temp file, verifies its SHA-256 against
// the release SHA2-256SUMS when reachable, then replaces the tools copy.
// A refresh failure keeps the existing working binary.
bool download_ytdlp_verified(const std::wstring& tools, const std::wstring& dest,
                             std::wstring& error)
{
    const std::wstring part = join_path(tools, L"yt-dlp-new.exe");
    const std::wstring sums_path = join_path(tools, L"yt-dlp-sums.tmp");
    DeleteFileW(part.c_str());
    DeleteFileW(sums_path.c_str());
    std::wstring dl_error;
    const bool sums_ok = winhttp_download(kYtDlpSumsUrl, sums_path, dl_error, 1);
    if (!sums_ok)
        lm_log(L"ytdlp", L"checksum list unavailable; downloading without verification");
    if (!winhttp_download(kYtDlpDownloadUrl, part, dl_error)) {
        DeleteFileW(sums_path.c_str());
        error = dl_error.empty() ? L"YouTube: could not download yt-dlp."
                                 : L"YouTube: " + dl_error;
        return false;
    }
    if (sums_ok) {
        std::string sums_bytes;
        lm_read_file_bytes(sums_path, sums_bytes);
        DeleteFileW(sums_path.c_str());
        std::wstring actual;
        const bool verified =
            sha256_file_hex(part, actual) &&
            verify_sha256_in_sums(utf8_to_wide(sums_bytes), L"yt-dlp.exe", actual);
        if (!verified) {
            DeleteFileW(part.c_str());
            error = L"YouTube: yt-dlp checksum verification failed.";
            lm_log(L"ytdlp", L"download rejected: sha256 mismatch");
            return false;
        }
    } else {
        DeleteFileW(sums_path.c_str());
    }
    if (!MoveFileExW(part.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(part.c_str());
        error = L"YouTube: could not install yt-dlp.";
        return false;
    }
    return true;
}

std::wstring ensure_ytdlp(std::wstring& error)
{
    error.clear();
    std::wstring found = find_ytdlp_path();
    const std::wstring tools = youtube_tools_dir();
    const std::wstring dest = tools.empty() ? std::wstring() : join_path(tools, L"yt-dlp.exe");
    auto is_auto_copy = [&](const std::wstring& path) {
        return !dest.empty() && !path.empty() && _wcsicmp(path.c_str(), dest.c_str()) == 0;
    };
    if (!found.empty() && !is_auto_copy(found))
        return found; // user-managed beside the exe or on PATH
    if (!found.empty() && !ytdlp_needs_refresh(file_mtime_epoch(found),
                                               static_cast<uint64_t>(std::time(nullptr))))
        return found;
    std::lock_guard<std::mutex> lock(g_download_mutex);
    found = find_ytdlp_path();
    if (!found.empty() && !is_auto_copy(found))
        return found;
    if (!found.empty() &&
        !ytdlp_needs_refresh(file_mtime_epoch(found), static_cast<uint64_t>(std::time(nullptr))))
        return found;
    if (tools.empty()) {
        error = L"YouTube: could not create the tools folder.";
        return std::wstring();
    }
    std::wstring download_error;
    if (!download_ytdlp_verified(tools, dest, download_error)) {
        if (!found.empty()) {
            lm_log(L"ytdlp", L"refresh failed; keeping existing binary: " +
                                 log_first_line(download_error));
            return found; // stale binary is better than none
        }
        error = download_error.empty() ? L"YouTube: could not download yt-dlp."
                                       : download_error;
        return std::wstring();
    }
    return dest;
}

// Per-app egress rotation, no system/network changes and no extra
// software required: endpoints are this machine's own source addresses
// (LAN IPv4 first — behind NAT it egresses via the public IPv4, whose
// reputation often differs from the IPv6 prefix — then global IPv6),
// plus optional proxies from proxies.txt in the youtube folder (one
// proxy URL per line, '#' comments allowed). Only this app's yt-dlp
// traffic uses them (--source-address / --proxy per invocation).
// When YouTube botgates the current egress ("Sign in to confirm you're
// not a bot" — reputation is per IP/prefix, and DNS does not change the
// egress IP), resolve/download retry on the next endpoint (bounded),
// and the winning endpoint is reported back so playback egresses from
// the same address (googlevideo binds URLs to the resolving IP).
struct EgressEndpoint {
    bool is_proxy = false;
    std::wstring value; // proxy URL, or local source IP literal
};

// Test seam: deterministic endpoint list (empty = host discovery).
std::mutex g_test_egress_mutex;
bool g_test_egress_active = false;
std::vector<EgressEndpoint> g_test_egress_endpoints;

std::vector<EgressEndpoint> load_endpoints()
{
    {
        std::lock_guard<std::mutex> lock(g_test_egress_mutex);
        if (g_test_egress_active)
            return g_test_egress_endpoints;
    }
    std::vector<EgressEndpoint> endpoints;
    std::vector<std::wstring> v4;
    std::vector<std::wstring> v6;
    static std::once_flag wsa_once;
    std::call_once(wsa_once, []() {
        WSADATA data{};
        WSAStartup(MAKEWORD(2, 2), &data);
    });
    ULONG buf_size = 0;
    if (GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, nullptr, &buf_size) ==
            ERROR_BUFFER_OVERFLOW &&
        buf_size > 0) {
        std::vector<char> buf(buf_size);
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        if (GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &buf_size) ==
            ERROR_SUCCESS) {
            for (auto* a = adapters; a; a = a->Next) {
                for (auto* addr = a->FirstUnicastAddress; addr; addr = addr->Next) {
                    if (addr->Address.lpSockaddr == nullptr)
                        continue;
                    const sockaddr* sa = addr->Address.lpSockaddr;
                    wchar_t text[64] = {};
                    DWORD tlen = static_cast<DWORD>(std::size(text));
                    const DWORD addr_len = sa->sa_family == AF_INET
                                               ? static_cast<DWORD>(sizeof(sockaddr_in))
                                               : static_cast<DWORD>(sizeof(sockaddr_in6));
                    if (WSAAddressToStringW(const_cast<sockaddr*>(sa), addr_len, nullptr, text,
                                            &tlen) != 0)
                        continue;
                    const std::wstring ip(text);
                    if (sa->sa_family == AF_INET) {
                        // Skip loopback/unspecified and the 100.64.0.0/10
                        // CGNAT range (Tailscale overlay addresses would
                        // egress via the overlay, not the physical NIC).
                        bool cgnat = false;
                        if (ip.rfind(L"100.", 0) == 0) {
                            const int second = _wtoi(ip.substr(4).c_str());
                            cgnat = second >= 64 && second <= 127;
                        }
                        if (!cgnat && ip.rfind(L"127.", 0) != 0 && ip != L"0.0.0.0")
                            v4.push_back(ip);
                    } else if (sa->sa_family == AF_INET6) {
                        // Global unicast only: skip loopback/link-local/ULA.
                        // WSAAddressToStringW brackets IPv6 literals.
                        std::wstring bare = ip;
                        if (bare.size() > 2 && bare.front() == L'[' && bare.back() == L']')
                            bare = bare.substr(1, bare.size() - 2);
                        if (bare.size() > 1 && bare[0] >= L'2' && bare[0] <= L'3')
                            v6.push_back(bare);
                    }
                }
            }
        }
    }
    // System default route first: it follows VPN/WARP tunnels transparently
    // (binding a physical source address would bypass an active tunnel).
    endpoints.push_back(EgressEndpoint{ false, std::wstring() });
    auto push_addr = [&endpoints](const std::wstring& ip) {
        for (const auto& e : endpoints)
            if (!e.is_proxy && e.value == ip)
                return;
        endpoints.push_back(EgressEndpoint{ false, ip });
    };
    for (const auto& ip : v4)
        push_addr(ip);

    const std::wstring local = local_app_data_dir();
    if (!local.empty()) {
        const std::wstring path = join_path(join_path(local, L"youtube"), L"proxies.txt");
        std::string bytes;
        if (lm_read_file_bytes(path, bytes)) {
            const std::wstring text = lm_utf8_to_wide(bytes);
            size_t pos = 0;
            while (pos < text.size()) {
                const size_t eol = text.find(L'\n', pos);
                std::wstring line = trim_ws(text.substr(
                    pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos));
                pos = eol == std::wstring::npos ? text.size() : eol + 1;
                if (!line.empty() && line[0] != L'#')
                    endpoints.push_back(EgressEndpoint{ true, line });
            }
        }
    }
    for (const auto& ip : v6)
        push_addr(ip);
    return endpoints;
}

std::atomic<size_t> g_egress_index{0};

EgressEndpoint current_endpoint(const std::vector<EgressEndpoint>& endpoints)
{
    if (endpoints.empty())
        return EgressEndpoint{};
    return endpoints[g_egress_index.load() % endpoints.size()];
}

// ---- Egress router health: sticky winner, cooldown per failing route ----
struct EgressHealth {
    int failures = 0;
    int botgates = 0;
    uint64_t cooldown_until = 0;
    uint64_t last_ok = 0;
};
std::mutex g_egress_health_mutex;
std::unordered_map<std::wstring, EgressHealth> g_egress_health;
bool g_egress_health_dirty = false;
constexpr uint64_t kBotgateCooldownSec = 5u * 60u;
constexpr uint64_t kConnectCooldownSec = 2u * 60u;

uint64_t egress_now_sec()
{
    const std::time_t now = std::time(nullptr);
    return now > 0 ? static_cast<uint64_t>(now) : 0;
}

std::wstring egress_key(const EgressEndpoint& ep)
{
    return (ep.is_proxy ? L"p:" : L"s:") + ep.value;
}

std::wstring egress_label(const EgressEndpoint& ep)
{
    if (ep.is_proxy) {
        std::wstring shown = ep.value;
        // Never log proxy credentials.
        const size_t at = shown.rfind(L'@');
        if (at != std::wstring::npos)
            shown = shown.substr(at + 1);
        return L"proxy=" + shown;
    }
    return ep.value.empty() ? L"default" : L"source=" + ep.value;
}

bool egress_is_connection_failure(const ProcessResult& res)
{
    if (res.timed_out)
        return true;
    return res.err.find(L"Failed to establish a new connection") != std::wstring::npos ||
           res.err.find(L"Unable to download API page") != std::wstring::npos ||
           res.err.find(L"ConnectionError") != std::wstring::npos ||
           res.err.find(L"Connection reset") != std::wstring::npos ||
           res.err.find(L"timed out") != std::wstring::npos;
}

bool egress_is_media_403(const ProcessResult& res)
{
    return res.err.find(L"403") != std::wstring::npos;
}

void egress_mark_success(const EgressEndpoint& ep)
{
    std::lock_guard<std::mutex> lock(g_egress_health_mutex);
    EgressHealth& health = g_egress_health[egress_key(ep)];
    health.failures = 0;
    health.cooldown_until = 0;
    health.last_ok = egress_now_sec();
    g_egress_health_dirty = true;
}

uint64_t egress_mark_failure(const EgressEndpoint& ep, bool botgate)
{
    std::lock_guard<std::mutex> lock(g_egress_health_mutex);
    EgressHealth& health = g_egress_health[egress_key(ep)];
    ++health.failures;
    if (botgate)
        ++health.botgates;
    const uint64_t base = botgate ? kBotgateCooldownSec : kConnectCooldownSec;
    const uint64_t factor = static_cast<uint64_t>(std::min(health.failures, 4));
    health.cooldown_until = egress_now_sec() + base * factor;
    g_egress_health_dirty = true;
    return base * factor;
}

bool egress_is_healthy(const EgressEndpoint& ep)
{
    const uint64_t now = egress_now_sec();
    std::lock_guard<std::mutex> lock(g_egress_health_mutex);
    const auto it = g_egress_health.find(egress_key(ep));
    return it == g_egress_health.end() || it->second.cooldown_until <= now;
}

bool egress_is_ipv6_literal(const EgressEndpoint& ep)
{
    return !ep.is_proxy && ep.value.find(L':') != std::wstring::npos;
}

// Retry route after a refusal: prefer a healthy IPv6 route (IPv4 reputation
// is classically worse), else the next healthy route, else the same route
// once with a fresh visitorData.
size_t pick_retry_egress_index(const std::vector<EgressEndpoint>& endpoints, size_t current)
{
    const size_t n = endpoints.size();
    if (n == 0)
        return 0;
    for (size_t i = 0; i < n; ++i) {
        if (i == current || !egress_is_ipv6_literal(endpoints[i]))
            continue;
        if (egress_is_healthy(endpoints[i]))
            return i;
    }
    for (size_t off = 1; off < n; ++off) {
        const size_t i = (current + off) % n;
        if (egress_is_healthy(endpoints[i]))
            return i;
    }
    return current;
}

// Returns the first route at/after `start` whose cooldown has expired, or
// endpoints.size() when every route is cooling down (remaining_ms = soonest).
size_t egress_select(const std::vector<EgressEndpoint>& endpoints, size_t start,
                     uint64_t& remaining_ms)
{
    const size_t n = endpoints.size();
    remaining_ms = 0;
    if (n == 0)
        return 0;
    const uint64_t now = egress_now_sec();
    uint64_t soonest = UINT64_MAX;
    std::lock_guard<std::mutex> lock(g_egress_health_mutex);
    for (size_t i = 0; i < n; ++i) {
        const size_t idx = (start + i) % n;
        const auto it = g_egress_health.find(egress_key(endpoints[idx]));
        if (it == g_egress_health.end() || it->second.cooldown_until <= now)
            return idx;
        if (it->second.cooldown_until - now < soonest)
            soonest = it->second.cooldown_until - now;
    }
    remaining_ms = soonest == UINT64_MAX ? 0 : soonest * 1000u;
    return n;
}

// Runs yt-dlp with args rebuilt per attempt (so the egress follows the
// router selection), failing over to the next healthy endpoint on botgate or
// connection errors. A working endpoint becomes sticky for playback/search.
template <typename BuildArgs, typename IsOk>
ProcessResult run_capture_rotating(const std::wstring& exe, const BuildArgs& build_args,
                                   int timeout_ms, JobKind kind, const IsOk& is_ok,
                                   EgressEndpoint* used_out = nullptr)
{
    const std::vector<EgressEndpoint> endpoints = load_endpoints();
    if (endpoints.empty()) {
        ProcessResult res = run_capture(exe, build_args(), timeout_ms, kind);
        if (used_out != nullptr)
            *used_out = EgressEndpoint{};
        return res;
    }
    const size_t n = endpoints.size();
    size_t cursor = g_egress_index.load() % n;
    const size_t max_runs = std::min<size_t>(n, 4) + 1; // + one transient-403 retry
    size_t ran = 0;
    bool retried_403 = false;
    bool have_res = false;
    ProcessResult res;
    while (ran < max_runs) {
        uint64_t remaining_ms = 0;
        const size_t idx = egress_select(endpoints, cursor, remaining_ms);
        if (idx >= n) {
            if (!have_res) {
                const unsigned long long secs =
                    std::max<unsigned long long>(1, (remaining_ms + 999) / 1000);
                res = ProcessResult{};
                res.started = false;
                res.exit_code = -1;
                res.err = std::wstring(
                              L"YouTube: all egress routes are cooling down (rate-limited). "
                              L"Connect WARP/VPN or configure proxies.txt (retry in ") +
                          std::to_wstring(secs) + L"s).";
                lm_log(L"egress", std::wstring(L"skip kind=") + job_kind_name(kind) +
                                      L" all_cooling retry_in_s=" + std::to_wstring(secs));
                if (used_out != nullptr)
                    *used_out = endpoints[cursor % n];
            }
            break;
        }
        g_egress_index.store(idx);
        const EgressEndpoint ep = endpoints[idx];
        lm_log(L"egress", std::wstring(L"attempt ") + std::to_wstring(ran) +
                              L" kind=" + job_kind_name(kind) + L" " + egress_label(ep));
        res = run_capture(exe, build_args(), timeout_ms, kind);
        have_res = true;
        ++ran;
        if (used_out != nullptr)
            *used_out = ep;
        if (is_ok(res)) {
            egress_mark_success(ep);
            g_egress_index.store(idx);
            break;
        }
        // A superseded play (user clicked another track) must stop here.
        if (res.cancelled)
            break;
        // A dead/unavailable id or an account-gated one will not heal on
        // another egress IP; keep the route healthy (no cooldown).
        const YoutubeErrorKind fail_kind = classify_youtube_error(res.err);
        if (fail_kind == YoutubeErrorKind::NotAvailable ||
            fail_kind == YoutubeErrorKind::NeedsAccount)
            break;
        if (res.err.find(L"unavailable") != std::wstring::npos ||
            res.err.find(L"not available") != std::wstring::npos)
            break;
        const bool botgate = fail_kind == YoutubeErrorKind::BotCheck;
        const bool connect_fail =
            egress_is_connection_failure(res) || fail_kind == YoutubeErrorKind::Network;
        if (botgate || connect_fail) {
            const uint64_t cooldown_s = egress_mark_failure(ep, botgate);
            lm_log(L"egress", L"degraded " + egress_label(ep) + L" kind=" +
                                  job_kind_name(kind) +
                                  (botgate ? L" reason=botgate" : L" reason=connect") +
                                  L" cooldown_s=" + std::to_wstring(cooldown_s));
            cursor = (idx + 1) % n;
            continue;
        }
        if (egress_is_media_403(res)) {
            // Media-stage 403s can heal on a fresh resolve from the same
            // route (yt-dlp #18323): retry it once, then try the next route.
            if (!retried_403) {
                retried_403 = true;
                cursor = idx;
                continue;
            }
            cursor = (idx + 1) % n;
            continue;
        }
        break; // other failures do not blame the egress route
    }
    return res;
}

// ---- Direct Innertube search (fast path) ----
// One HTTPS POST to the WEB client's search endpoint replaces the
// yt-dlp process spawn (~0.7 s vs ~3 s), and continuation tokens page
// through results without refetching prefixes. Any failure (botgate,
// parse) falls back to the yt-dlp rotating path. Egress matches the
// rotating endpoints: explicit proxy directly, or our loopback proxy
// bound to the endpoint source address.
struct DirectHit {
    std::wstring id;
    std::wstring title;
    std::wstring channel;
    double duration_sec = 0.0;
    bool is_video = false;
    int year = 0;
};

const wchar_t* kBrowserAgent =
    L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
    L"Chrome/131.0.0.0 Safari/537.36";

bool winhttp_request_text(const wchar_t* method, const wchar_t* host, const wchar_t* path,
                          const wchar_t* agent, const std::wstring& headers,
                          const std::string* body, const std::wstring& proxy_url,
                          std::string& response, int& status_out, std::wstring& error,
                          size_t max_bytes)
{
    response.clear();
    status_out = 0;
    HINTERNET session = nullptr;
    const wchar_t* use_agent = agent && *agent ? agent : kBrowserAgent;
    if (!proxy_url.empty()) {
        std::wstring named = proxy_url;
        const size_t scheme = named.find(L"://");
        if (scheme != std::wstring::npos)
            named = named.substr(scheme + 3);
        session = WinHttpOpen(use_agent, WINHTTP_ACCESS_TYPE_NAMED_PROXY, named.c_str(),
                              WINHTTP_NO_PROXY_BYPASS, 0);
    } else {
        session = WinHttpOpen(use_agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session)
            session = WinHttpOpen(use_agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!session) {
        error = L"YouTube: could not start the request.";
        return false;
    }
    WinHttpSetTimeouts(session, 10000, 10000, 15000, 20000);
    HINTERNET connect = WinHttpConnect(session, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request =
        connect ? WinHttpOpenRequest(connect, method, path, nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                : nullptr;
    bool ok = false;
    DWORD status = 0;
    if (request) {
        const wchar_t* header_ptr = headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str();
        const DWORD header_len = headers.empty() ? 0 : static_cast<DWORD>(headers.size());
        const char* body_ptr = body ? body->data() : nullptr;
        const DWORD body_len = body ? static_cast<DWORD>(body->size()) : 0;
        if (WinHttpSendRequest(request, header_ptr, header_len, const_cast<char*>(body_ptr),
                               body_len, body_len, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            DWORD status_size = sizeof(status);
            if (!WinHttpQueryHeaders(request,
                                     WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                     WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                                     WINHTTP_NO_HEADER_INDEX))
                status = 0;
            status_out = static_cast<int>(status);
            if (status == 200) {
                std::vector<char> buffer(32 * 1024);
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, buffer.data(),
                                       static_cast<DWORD>(buffer.size()), &got) &&
                       got > 0) {
                    if (response.size() + got > max_bytes) {
                        ok = false;
                        break;
                    }
                    response.append(buffer.data(), got);
                }
            }
        }
    }
    if (request)
        WinHttpCloseHandle(request);
    if (connect)
        WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (!ok) {
        error = (status != 0 && status != 200)
                    ? L"YouTube request failed (HTTP " + std::to_wstring(status) + L")."
                    : L"YouTube request failed.";
        return false;
    }
    return true;
}

bool winhttp_post_text(const wchar_t* host, const wchar_t* path, const std::wstring& headers,
                       const std::string& body, const std::wstring& proxy_url,
                       const wchar_t* agent, std::string& response, int& status_out,
                       std::wstring& error, size_t max_bytes = 8u * 1024u * 1024u)
{
    return winhttp_request_text(L"POST", host, path, agent, headers, &body, proxy_url, response,
                                status_out, error, max_bytes);
}

bool winhttp_get_text(const wchar_t* host, const wchar_t* path, std::string& response,
                      int& status_out, std::wstring& error)
{
    return winhttp_request_text(L"GET", host, path, nullptr, std::wstring(), nullptr,
                                std::wstring(), response, status_out, error,
                                4u * 1024u * 1024u);
}

// ---- Live client context (clientVersion + visitorData) ---------------
struct YtClientContext {
    std::wstring version;
    std::wstring visitor;
    uint64_t fetched_at = 0;
    bool valid = false;
};

std::mutex g_client_ctx_mutex;
YtClientContext g_client_ctx;

std::wstring yt_client_cache_path()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(local, L"youtube");
    ensure_dir(dir);
    return join_path(dir, L"yt_client.txt");
}

bool write_text_atomic(const std::wstring& path, const std::string& bytes)
{
    const std::wstring temp = path + L".tmp";
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD wrote = 0;
    const bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote,
                              nullptr) &&
                    wrote == bytes.size();
    CloseHandle(file);
    if (!ok) {
        DeleteFileW(temp.c_str());
        return false;
    }
    return MoveFileExW(temp.c_str(), path.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

YtClientContext load_yt_client_context(bool force)
{
    std::lock_guard<std::mutex> lock(g_client_ctx_mutex);
    const uint64_t now = refusal_now_sec();
    auto memory_fresh = [&]() {
        return g_client_ctx.valid && !g_client_ctx.version.empty() &&
               now <= g_client_ctx.fetched_at + kYtClientContextTtlSec;
    };
    if (!force && memory_fresh())
        return g_client_ctx;

    const std::wstring cache_path = yt_client_cache_path();
    std::string disk_bytes;
    const bool have_disk = !cache_path.empty() && lm_read_file_bytes(cache_path, disk_bytes);
    if (!force && have_disk) {
        std::wstring version;
        std::wstring visitor;
        uint64_t fetched = 0;
        if (parse_yt_client_context(disk_bytes, now, kYtClientContextTtlSec, version, visitor,
                                    fetched)) {
            g_client_ctx = YtClientContext{ version, visitor, fetched, true };
            return g_client_ctx;
        }
    }

    // Scrape the live ytcfg from www.youtube.com first: its WEB client version
    // matches the search endpoint, while music.youtube.com lags behind (old
    // version returns legacy song pages and empty playlist results).
    for (const wchar_t* host : { L"www.youtube.com", L"music.youtube.com" }) {
        std::string html;
        int status = 0;
        std::wstring err;
        if (!winhttp_get_text(host, L"/", html, status, err))
            continue;
        std::wstring version;
        std::wstring visitor;
        if (!parse_ytcfg_from_html(utf8_to_wide(html), version, visitor))
            continue;
        g_client_ctx = YtClientContext{ version, visitor, now, true };
        if (!cache_path.empty())
            write_text_atomic(cache_path, serialize_yt_client_context(version, visitor, now));
        lm_log(L"ytclient", L"scraped client context version=" + version);
        return g_client_ctx;
    }

    // Scrape failed: fall back to stale disk values when present, else
    // synthetic defaults; retry the scrape after a short backoff.
    std::wstring stale_version;
    std::wstring stale_visitor;
    if (have_disk) {
        uint64_t ignored = 0;
        parse_yt_client_context(disk_bytes, 0, UINT64_MAX, stale_version, stale_visitor, ignored);
    }
    if (stale_version.empty())
        stale_version = kYtDefaultWebClientVersion;
    const uint64_t backoff_anchor =
        now > (kYtClientContextTtlSec - 600) ? now - (kYtClientContextTtlSec - 600) : 0;
    g_client_ctx = YtClientContext{ stale_version, stale_visitor, backoff_anchor, true };
    return g_client_ctx;
}

void invalidate_yt_visitor_only()
{
    std::lock_guard<std::mutex> lock(g_client_ctx_mutex);
    g_client_ctx.valid = false;
    g_client_ctx.visitor.clear();
    const std::wstring cache_path = yt_client_cache_path();
    if (!cache_path.empty())
        DeleteFileW(cache_path.c_str());
}

// YouTube Music (WEB_REMIX) has its own 1.x client version, distinct from
// www.youtube.com's 2.x WEB version, so it gets a separate cached context.
std::mutex g_music_ctx_mutex;
YtClientContext g_music_ctx;

std::wstring yt_music_client_cache_path()
{
    const std::wstring local = local_app_data_dir();
    if (local.empty())
        return std::wstring();
    const std::wstring dir = join_path(local, L"youtube");
    ensure_dir(dir);
    return join_path(dir, L"yt_music_client.txt");
}

YtClientContext load_yt_music_client_context(bool force)
{
    const uint64_t now = refusal_now_sec();
    auto fresh = [&](const YtClientContext& ctx) {
        return ctx.valid && !ctx.version.empty() &&
               now <= ctx.fetched_at + kYtClientContextTtlSec;
    };
    if (!force) {
        std::lock_guard<std::mutex> lock(g_music_ctx_mutex);
        if (fresh(g_music_ctx))
            return g_music_ctx;
    }
    const std::wstring cache_path = yt_music_client_cache_path();
    std::string disk_bytes;
    const bool have_disk = !cache_path.empty() && lm_read_file_bytes(cache_path, disk_bytes);
    if (!force && have_disk) {
        std::wstring version;
        std::wstring visitor;
        uint64_t fetched = 0;
        if (parse_yt_client_context(disk_bytes, now, kYtClientContextTtlSec, version, visitor,
                                    fetched)) {
            const YtClientContext from_disk{ version, visitor, fetched, true };
            std::lock_guard<std::mutex> lock(g_music_ctx_mutex);
            if (fresh(g_music_ctx))
                return g_music_ctx;
            g_music_ctx = from_disk;
            return g_music_ctx;
        }
    }
    // Network scrape runs outside the mutex so search/radio on other threads
    // are not blocked behind a slow music.youtube.com response.
    std::string html;
    int status = 0;
    std::wstring err;
    YtClientContext scraped;
    if (winhttp_request_text(L"GET", L"music.youtube.com", L"/", nullptr,
                             L"Cookie: SOCS=CAISAiAD\r\nAccept-Language: en-US,en;q=0.9\r\n",
                             nullptr, std::wstring(), html, status, err,
                             4u * 1024u * 1024u)) {
        std::wstring version;
        std::wstring visitor;
        if (parse_ytcfg_from_html(utf8_to_wide(html), version, visitor))
            scraped = YtClientContext{ version, visitor, now, true };
    }
    if (scraped.valid) {
        {
            std::lock_guard<std::mutex> lock(g_music_ctx_mutex);
            if (!force && fresh(g_music_ctx))
                return g_music_ctx;
            g_music_ctx = scraped;
        }
        if (!cache_path.empty())
            write_text_atomic(cache_path,
                              serialize_yt_client_context(scraped.version, scraped.visitor, now));
        lm_log(L"ytclient", L"scraped music client context version=" + scraped.version);
        return scraped;
    }
    std::wstring stale_version;
    std::wstring stale_visitor;
    if (have_disk) {
        uint64_t ignored = 0;
        parse_yt_client_context(disk_bytes, 0, UINT64_MAX, stale_version, stale_visitor, ignored);
    }
    if (stale_version.empty())
        stale_version = kYtMusicDefaultWebClientVersion;
    const uint64_t backoff_anchor =
        now > (kYtClientContextTtlSec - 600) ? now - (kYtClientContextTtlSec - 600) : 0;
    const YtClientContext stale{ stale_version, stale_visitor, backoff_anchor, true };
    std::lock_guard<std::mutex> lock(g_music_ctx_mutex);
    if (!force && fresh(g_music_ctx))
        return g_music_ctx;
    g_music_ctx = stale;
    return g_music_ctx;
}

void invalidate_yt_music_client_context()
{
    std::lock_guard<std::mutex> lock(g_music_ctx_mutex);
    g_music_ctx.valid = false;
    const std::wstring cache_path = yt_music_client_cache_path();
    if (!cache_path.empty())
        DeleteFileW(cache_path.c_str());
}

void invalidate_yt_music_visitor_only()
{
    std::lock_guard<std::mutex> lock(g_music_ctx_mutex);
    g_music_ctx.valid = false;
    g_music_ctx.visitor.clear();
    const std::wstring cache_path = yt_music_client_cache_path();
    if (!cache_path.empty())
        DeleteFileW(cache_path.c_str());
}

double parse_length_text(const std::wstring& text)
{
    double total = 0.0;
    size_t pos = 0;
    bool any = false;
    while (pos < text.size()) {
        const size_t colon = text.find(L':', pos);
        const std::wstring part =
            text.substr(pos, colon == std::wstring::npos ? std::wstring::npos : colon - pos);
        wchar_t* end = nullptr;
        const double v = wcstod(part.c_str(), &end);
        if (!end || end == part.c_str() || *end != L'\0')
            return 0.0;
        total = total * 60.0 + v;
        any = true;
        if (colon == std::wstring::npos)
            break;
        pos = colon + 1;
    }
    return any ? total : 0.0;
}

// Streaming scan of an Innertube search response: collects
// videoRenderer (Songs) or playlistRenderer (Playlists) entries and the
// continuation token, skipping everything else.
struct DirectScanner {
    jsonmini::JsonParser& p;
    bool playlists = false;
    std::vector<DirectHit> hits;
    std::wstring token;
    bool radio = false;

    bool parse_text_field(bool join_all, std::wstring& out)
    {
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c != L'{')
            return p.skip_value();
        if (!p.consume(L'{'))
            return false;
        bool have_simple = false;
        for (;;) {
            if (p.consume(L'}'))
                return have_simple || !out.empty();
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"simpleText" || key == L"content") {
                std::wstring v;
                if (!p.parse_string(v))
                    return false;
                if (out.empty())
                    out = v;
                have_simple = true;
            } else if (key == L"runs") {
                if (!parse_runs(join_all, out))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return have_simple || !out.empty();
            return false;
        }
    }

    bool parse_runs(bool join_all, std::wstring& out)
    {
        if (!p.consume(L'['))
            return false;
        for (;;) {
            if (p.consume(L']'))
                return true;
            wchar_t c = 0;
            if (!p.peek(c))
                return false;
            if (c == L'{') {
                if (!p.consume(L'{'))
                    return false;
                for (;;) {
                    if (p.consume(L'}'))
                        break;
                    std::wstring key;
                    if (!p.parse_string(key) || !p.consume(L':'))
                        return false;
                    if (key == L"text") {
                        std::wstring v;
                        if (!p.parse_string(v))
                            return false;
                        if (join_all)
                            out += v;
                        else if (out.empty())
                            out = v;
                    } else if (!p.skip_value()) {
                        return false;
                    }
                    if (p.consume(L','))
                        continue;
                    if (p.consume(L'}'))
                        break;
                    return false;
                }
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L']'))
                return true;
            return false;
        }
    }

    // metadataParts[0].text.content = channel of a lockup entry.
    bool parse_part_text(std::wstring& out)
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"text" && out.empty()) {
                if (!parse_text_field(true, out))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    bool parse_first_part_text(std::wstring& out)
    {
        if (!p.consume(L'['))
            return false;
        bool first = true;
        for (;;) {
            if (p.consume(L']'))
                return true;
            if (first) {
                first = false;
                if (!parse_part_text(out))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L']'))
                return true;
            return false;
        }
    }

    // YouTube Music search rows: flexColumns[] ->
    // musicResponsiveListItemFlexColumnRenderer.text.
    bool parse_flex_columns(std::vector<std::wstring>& columns)
    {
        if (!p.consume(L'['))
            return false;
        for (;;) {
            if (p.consume(L']'))
                return true;
            wchar_t c = 0;
            if (!p.peek(c))
                return false;
            if (c != L'{') {
                if (!p.skip_value())
                    return false;
            } else {
                if (!p.consume(L'{'))
                    return false;
                std::wstring column;
                for (;;) {
                    if (p.consume(L'}'))
                        break;
                    std::wstring key;
                    if (!p.parse_string(key) || !p.consume(L':'))
                        return false;
                    if (key == L"musicResponsiveListItemFlexColumnRenderer") {
                        if (!p.consume(L'{'))
                            return false;
                        for (;;) {
                            if (p.consume(L'}'))
                                break;
                            std::wstring inner;
                            if (!p.parse_string(inner) || !p.consume(L':'))
                                return false;
                            if (inner == L"text") {
                                if (!parse_text_field(true, column))
                                    return false;
                            } else if (!p.skip_value()) {
                                return false;
                            }
                            if (p.consume(L','))
                                continue;
                            if (p.consume(L'}'))
                                break;
                            return false;
                        }
                    } else if (!p.skip_value()) {
                        return false;
                    }
                    if (p.consume(L','))
                        continue;
                    if (p.consume(L'}'))
                        break;
                    return false;
                }
                columns.push_back(std::move(column));
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L']'))
                return true;
            return false;
        }
    }

    bool scan_music_ids(std::wstring& browse, std::wstring& video, int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                if (key == L"browseId" && browse.empty()) {
                    if (!p.parse_string(browse))
                        return false;
                } else if (key == L"videoId" && video.empty()) {
                    if (!p.parse_string(video))
                        return false;
                } else if (!scan_music_ids(browse, video, depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_music_ids(browse, video, depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }

    bool parse_music_row(DirectHit& hit)
    {
        if (!p.consume(L'{'))
            return false;
        std::vector<std::wstring> columns;
        std::wstring browse;
        std::wstring video;
        for (;;) {
            if (p.consume(L'}'))
                break;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"flexColumns") {
                if (!parse_flex_columns(columns))
                    return false;
            } else if (key == L"playlistItemData" || key == L"navigationEndpoint") {
                if (!scan_music_ids(browse, video, 0))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                break;
            return false;
        }
        if (playlists) {
            if (browse.size() > 2 && browse.compare(0, 2, L"VL") == 0)
                hit.id = browse.substr(2);
        } else {
            hit.id = video;
        }
        if (!columns.empty())
            hit.title = columns[0];
        if (columns.size() > 1) {
            const std::wstring& meta = columns[1];
            std::vector<std::wstring> parts;
            size_t start = 0;
            for (;;) {
                const size_t bullet = meta.find(L'\u2022', start);
                parts.push_back(trim_ws(meta.substr(
                    start, bullet == std::wstring::npos ? std::wstring::npos : bullet - start)));
                if (bullet == std::wstring::npos)
                    break;
                start = bullet + 1;
            }
            if (!parts.empty())
                hit.channel = parts[0];
            if (parts.size() >= 2) {
                const std::wstring& tail = parts.back();
                if (tail.find(L':') != std::wstring::npos)
                    hit.duration_sec = parse_length_text(tail);
            }
        }
        return true;
    }

    // Walk a lockupViewModel subtree collecting playlist contentId, title
    // (lockupMetadataViewModel.title) and first metadata row channel.
    bool scan_lockup_value(DirectHit& hit, bool in_metadata, int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                const bool child_meta = in_metadata || key == L"lockupMetadataViewModel";
                if (key == L"contentId" && hit.id.empty()) {
                    std::wstring v;
                    if (!p.parse_string(v))
                        return false;
                    if (v.compare(0, 2, L"PL") == 0)
                        hit.id = std::move(v);
                } else if (in_metadata && key == L"title" && hit.title.empty()) {
                    if (!parse_text_field(true, hit.title))
                        return false;
                } else if (key == L"metadataParts" && hit.channel.empty()) {
                    if (!parse_first_part_text(hit.channel))
                        return false;
                } else if (!scan_lockup_value(hit, child_meta, depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_lockup_value(hit, in_metadata, depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }

    bool parse_lockup(DirectHit& hit)
    {
        return scan_lockup_value(hit, false, 0);
    }

    bool scan_video_flag(bool& is_video, int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                if (key == L"musicVideoType") {
                    std::wstring value;
                    if (!p.parse_string(value))
                        return false;
                    if (value == L"MUSIC_VIDEO_TYPE_OMV" || value == L"MUSIC_VIDEO_TYPE_UGC" ||
                        value == L"MUSIC_VIDEO_TYPE_OFFICIAL_SOURCE_MUSIC")
                        is_video = true;
                } else if (!scan_video_flag(is_video, depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_video_flag(is_video, depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }

    bool parse_renderer(DirectHit& hit)
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"videoId") {
                if (!p.parse_string(hit.id))
                    return false;
            } else if (key == L"playlistId") {
                if (hit.id.empty()) {
                    if (!p.parse_string(hit.id))
                        return false;
                } else if (!p.skip_value()) {
                    return false;
                }
            } else if (key == L"title") {
                if (!parse_text_field(true, hit.title))
                    return false;
            } else if (key == L"longBylineText") {
                std::wstring byline;
                if (!parse_text_field(true, byline))
                    return false;
                std::vector<std::wstring> parts;
                size_t start = 0;
                for (;;) {
                    const size_t bullet = byline.find(L'\u2022', start);
                    parts.push_back(trim_ws(byline.substr(
                        start, bullet == std::wstring::npos ? std::wstring::npos
                                                            : bullet - start)));
                    if (bullet == std::wstring::npos)
                        break;
                    start = bullet + 1;
                }
                if (hit.channel.empty() && !parts.empty())
                    hit.channel = parts[0];
                for (const std::wstring& part : parts) {
                    if (part.size() != 4)
                        continue;
                    bool digits = true;
                    int year = 0;
                    for (wchar_t c : part) {
                        if (c < L'0' || c > L'9') {
                            digits = false;
                            break;
                        }
                        year = year * 10 + (c - L'0');
                    }
                    if (digits && year >= 1900 && year <= 2099) {
                        hit.year = year;
                        break;
                    }
                }
            } else if (key == L"ownerText" || key == L"shortBylineText") {
                if (!parse_text_field(false, hit.channel))
                    return false;
            } else if (key == L"lengthText") {
                std::wstring len;
                if (!parse_text_field(true, len))
                    return false;
                hit.duration_sec = parse_length_text(len);
            } else if (key == L"navigationEndpoint") {
                if (!scan_video_flag(hit.is_video, 0))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    // Radio queue items may wrap the primary entry with a counterpart (the
    // music-video version). Read only primaryRenderer, as the web player does.
    bool parse_radio_wrapper(DirectHit& hit)
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"primaryRenderer") {
                if (!p.consume(L'{'))
                    return false;
                for (;;) {
                    if (p.consume(L'}'))
                        break;
                    std::wstring inner;
                    if (!p.parse_string(inner) || !p.consume(L':'))
                        return false;
                    if (inner == L"playlistPanelVideoRenderer") {
                        if (!parse_renderer(hit))
                            return false;
                    } else if (!p.skip_value()) {
                        return false;
                    }
                    if (p.consume(L','))
                        continue;
                    if (p.consume(L'}'))
                        break;
                    return false;
                }
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    bool scan_for_token(int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                if ((key == L"token" || key == L"continuation") && token.empty()) {
                    if (!p.parse_string(token))
                        return false;
                } else if (!scan_for_token(depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_for_token(depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }

    bool scan_value(int depth)
    {
        if (depth > 80)
            return p.skip_value();
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'{') {
            if (!p.consume(L'{'))
                return false;
            for (;;) {
                if (p.consume(L'}'))
                    return true;
                std::wstring key;
                if (!p.parse_string(key) || !p.consume(L':'))
                    return false;
                if (!playlists && key == L"videoRenderer") {
                    DirectHit hit;
                    if (!parse_renderer(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (playlists && key == L"playlistRenderer") {
                    DirectHit hit;
                    if (!parse_renderer(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (key == L"continuationItemRenderer") {
                    if (!scan_for_token(depth + 1))
                        return false;
                } else if (key == L"nextContinuationData") {
                    // Legacy search replies carry the next-page token here
                    // instead of a continuationItemRenderer.
                    if (!scan_for_token(depth + 1))
                        return false;
                } else if (playlists && key == L"lockupViewModel") {
                    // Modern playlist search entries use lockupViewModel.
                    DirectHit hit;
                    if (!parse_lockup(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (!radio && key == L"musicResponsiveListItemRenderer") {
                    // YouTube Music search rows (songs and playlists).
                    DirectHit hit;
                    if (!parse_music_row(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (radio && key == L"playlistPanelVideoWrapperRenderer") {
                    DirectHit hit;
                    if (!parse_radio_wrapper(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (radio && key == L"playlistPanelVideoRenderer") {
                    // YouTube Music radio/queue rows.
                    DirectHit hit;
                    if (!parse_renderer(hit))
                        return false;
                    if (!hit.id.empty())
                        hits.push_back(std::move(hit));
                } else if (!scan_value(depth + 1)) {
                    return false;
                }
                if (p.consume(L','))
                    continue;
                if (p.consume(L'}'))
                    return true;
                return false;
            }
        }
        if (c == L'[') {
            if (!p.consume(L'['))
                return false;
            for (;;) {
                if (p.consume(L']'))
                    return true;
                if (!scan_value(depth + 1))
                    return false;
                if (p.consume(L','))
                    continue;
                if (p.consume(L']'))
                    return true;
                return false;
            }
        }
        return p.skip_value();
    }
};

bool direct_youtube_search(const std::wstring& query, bool playlists,
                           const std::wstring& token_in, std::vector<DirectHit>& hits,
                           std::wstring& token_out, std::wstring& error_out)
{
    hits.clear();
    token_out.clear();
    error_out.clear();
    const std::vector<EgressEndpoint> endpoints = load_endpoints();
    const size_t n = endpoints.size();
    const size_t max_attempts = std::min<size_t>(n, 4) + 1; // + fresh-visitor retry
    size_t cursor = n > 0 ? g_egress_index.load() % n : 0;
    const std::wstring path = L"/youtubei/v1/search?prettyPrint=false";
    size_t ran = 0;
    bool any_attempt = false;
    bool fresh_visitor_retried = false;
    std::wstring last_error;
    while (ran < max_attempts) {
        EgressEndpoint endpoint;
        if (n > 0) {
            uint64_t remaining_ms = 0;
            const size_t idx = egress_select(endpoints, cursor, remaining_ms);
            if (idx >= n) {
                if (!any_attempt) {
                    const unsigned long long secs = std::max<unsigned long long>(
                        1, (remaining_ms + 999) / 1000);
                    error_out =
                        L"YouTube: all egress routes are cooling down (rate-limited). "
                        L"Connect WARP/VPN or configure proxies.txt (retry in " +
                        std::to_wstring(secs) + L"s).";
                }
                break;
            }
            g_egress_index.store(idx);
            endpoint = endpoints[idx];
            cursor = (idx + 1) % n;
        }
        ++ran;
        any_attempt = true;
        LocalEgressProxy local;
        std::wstring proxy_url;
        if (endpoint.is_proxy) {
            proxy_url = endpoint.value;
        } else if (!endpoint.value.empty()) {
            if (!local.start(endpoint.value)) {
                last_error = L"YouTube: could not start the local egress proxy.";
                continue;
            }
            proxy_url = local.url();
        }
        const YtClientContext ctx = load_yt_music_client_context(false);
        const std::string body = build_innertube_search_body(query, playlists, token_in,
                                                            ctx.version, ctx.visitor);
        const std::wstring headers =
            build_innertube_headers(ctx.version, ctx.visitor, kYtMusicWebClientId);
        std::string response;
        int status = 0;
        std::wstring req_err;
        const bool http_ok = winhttp_post_text(
            L"music.youtube.com", path.c_str(), headers, body, proxy_url, nullptr, response,
            status, req_err);
        if (http_ok) {
            const std::wstring wide = utf8_to_wide(response);
            const YoutubeErrorKind web_kind = classify_youtube_error(wide);
            if (web_kind == YoutubeErrorKind::BotCheck) {
                // Fresh visitorData once, then next endpoint; stale visitor
                // IDs are the usual cause of a sudden web botgate.
                if (!ctx.visitor.empty() && !fresh_visitor_retried) {
                    fresh_visitor_retried = true;
                    invalidate_yt_music_visitor_only();
                    lm_log(L"egress", L"direct search bot check; refreshing visitorData");
                } else {
                    invalidate_yt_music_client_context();
                }
                if (n > 0)
                    egress_mark_failure(endpoint, true);
                last_error = L"YouTube: Sign in to confirm you're not a bot.";
                continue;
            }
            jsonmini::JsonParser parser(wide);
            DirectScanner scanner{ parser, playlists, {}, L"", false };
            if (scanner.scan_value(0)) {
                if (!scanner.hits.empty()) {
                    hits = std::move(scanner.hits);
                    token_out = scanner.token;
                    if (n > 0)
                        egress_mark_success(endpoint);
                    return true;
                }
                error_out = L"YouTube: no results found.";
                return false;
            }
            error_out = L"YouTube: could not parse search results.";
            return false;
        }
        last_error = req_err.empty() ? L"YouTube search request failed." : req_err;
        if (status == 0 || status == 403 || status == 429 || status >= 500) {
            if (n > 0)
                egress_mark_failure(endpoint, status == 403 || status == 429);
            continue;
        }
        break;
    }
    error_out = last_error.empty() ? L"YouTube search failed." : last_error;
    return false;
}


std::vector<std::wstring> base_args(const std::wstring& player_clients = kYtDlpPlayerClients)
{
    std::vector<std::wstring> args = { L"--ignore-config", L"--no-warnings", L"--no-progress" };
    // Deliberate JS runtime + player-client policy instead of relying on
    // whatever the yt-dlp build defaults to.
    std::vector<std::wstring> runtimes;
    if (!find_in_path(L"node.exe").empty())
        runtimes.push_back(L"node");
    if (!find_in_path(L"deno.exe").empty())
        runtimes.push_back(L"deno");
    if (!find_in_path(L"qjs.exe").empty())
        runtimes.push_back(L"quickjs");
    for (const std::wstring& arg : youtube_js_runtime_args(runtimes))
        args.push_back(arg);
    for (const std::wstring& arg : youtube_ytdlp_extractor_args(player_clients))
        args.push_back(arg);
    const EgressEndpoint endpoint = current_endpoint(load_endpoints());
    if (endpoint.is_proxy) {
        args.push_back(L"--proxy");
        args.push_back(endpoint.value);
    } else if (!endpoint.value.empty()) {
        args.push_back(L"--source-address");
        args.push_back(endpoint.value);
    }
    return args;
}

} // namespace

bool youtube_egress_take_state_changes(std::vector<std::wstring>& entries)
{
    entries.clear();
    std::lock_guard<std::mutex> lock(g_egress_health_mutex);
    if (!g_egress_health_dirty)
        return false;
    g_egress_health_dirty = false;
    const uint64_t now = egress_now_sec();
    for (const auto& item : g_egress_health) {
        const EgressHealth& health = item.second;
        if (health.cooldown_until <= now)
            continue;
        entries.push_back(item.first + L"\t" + std::to_wstring(health.cooldown_until) + L"\t" +
                          std::to_wstring(health.failures) + L"\t" +
                          std::to_wstring(health.botgates));
        if (entries.size() >= 32)
            break;
    }
    return true;
}

void youtube_egress_restore_state(const std::vector<std::wstring>& entries)
{
    std::lock_guard<std::mutex> lock(g_egress_health_mutex);
    g_egress_health.clear();
    g_egress_health_dirty = false;
    const uint64_t now = egress_now_sec();
    for (const std::wstring& entry : entries) {
        if (g_egress_health.size() >= 32)
            break;
        std::vector<std::wstring> parts;
        size_t begin = 0;
        while (parts.size() < 4) {
            const size_t tab = entry.find(L'\t', begin);
            if (tab == std::wstring::npos) {
                parts.push_back(entry.substr(begin));
                break;
            }
            parts.push_back(entry.substr(begin, tab - begin));
            begin = tab + 1;
        }
        if (parts.size() < 3 || parts[0].empty())
            continue;
        auto parse_u64 = [](const std::wstring& text, uint64_t& out) {
            if (text.empty())
                return false;
            uint64_t value = 0;
            for (wchar_t ch : text) {
                if (ch < L'0' || ch > L'9')
                    return false;
                value = value * 10 + static_cast<uint64_t>(ch - L'0');
            }
            out = value;
            return true;
        };
        uint64_t cooldown = 0;
        uint64_t failures = 0;
        uint64_t botgates = 0;
        if (!parse_u64(parts[1], cooldown) || cooldown <= now)
            continue;
        parse_u64(parts[2], failures);
        if (parts.size() > 3)
            parse_u64(parts[3], botgates);
        EgressHealth health;
        health.cooldown_until = cooldown;
        health.failures = static_cast<int>(std::min<uint64_t>(failures, 4));
        health.botgates = static_cast<int>(std::min<uint64_t>(botgates, 100000));
        g_egress_health[parts[0]] = health;
    }
}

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

// ---- SABR fallback stack (fetched lazily into the tools folder) ----
// Some videos are SABR-only (official music videos): googlevideo rejects
// plain https media with 403 even on a clean egress, and botgated IPs
// fail extraction. The SABR yt-dlp build (bashonly fork, PR #13515) with
// grqz's POT plugin (bgptp, script-node provider) downloads those via
// the SABR protocol. Everything is downloaded on first use; without
// Node.js >= 22 the fallback is unavailable and callers keep the stable
// path's error. Plugin/server are separate GPL-3.0 files spawned as
// subprocesses (aggregate), with their license kept alongside.
std::mutex g_sabr_bootstrap_mutex;

std::wstring sabr_exe_path()
{
    return join_path(youtube_tools_dir(), L"yt-dlp-sabr.exe");
}

std::wstring sabr_server_dir()
{
    return join_path(youtube_tools_dir(), L"bgptp-server");
}

std::wstring sabr_plugins_dir()
{
    return join_path(join_path(youtube_tools_dir(), L"bgptp"), L"plugins");
}

std::wstring sabr_plugin_extractor_dir()
{
    return join_path(join_path(join_path(sabr_plugins_dir(), L"bgptp"), L"yt_dlp_plugins"),
                     L"extractor");
}

bool sha256_file_hex(const std::wstring& path, std::wstring& hex_out)
{
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
        return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    std::vector<unsigned char> buf(65536);
    if (ok) {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        ok = f != INVALID_HANDLE_VALUE;
        DWORD got = 0;
        while (ok && ReadFile(f, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr) &&
               got > 0)
            ok = BCryptHashData(hash, buf.data(), got, 0) == 0;
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
    }
    unsigned char digest[32];
    if (ok)
        ok = BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0;
    if (hash)
        BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok)
        return false;
    static constexpr const wchar_t hexd[] = L"0123456789abcdef";
    hex_out.clear();
    for (DWORD i = 0; i < sizeof(digest); ++i) {
        hex_out += hexd[digest[i] >> 4];
        hex_out += hexd[digest[i] & 0xF];
    }
    return true;
}

bool verify_against_sums(const std::wstring& exe_path, const std::wstring& sums_path)
{
    std::string bytes;
    if (!lm_read_file_bytes(sums_path, bytes))
        return false;
    const std::wstring text = lm_utf8_to_wide(bytes);
    std::wstring want;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t eol = text.find(L'\n', pos);
        const std::wstring line = trim_ws(text.substr(
            pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos));
        pos = eol == std::wstring::npos ? text.size() : eol + 1;
        if (line.size() > 11 && line.find(L"yt-dlp.exe") != std::wstring::npos) {
            const size_t sp = line.find_first_of(L" \t");
            if (sp != std::wstring::npos)
                want = line.substr(0, sp);
            break;
        }
    }
    if (want.empty())
        return false;
    std::wstring got;
    if (!sha256_file_hex(exe_path, got))
        return false;
    for (wchar_t& c : want)
        c = static_cast<wchar_t>(towlower(c));
    return got == want;
}

ProcessResult run_shell(const std::wstring& command, int timeout_ms)
{
    wchar_t comspec[MAX_PATH] = {};
    std::wstring shell = L"C:\\Windows\\System32\\cmd.exe";
    if (GetEnvironmentVariableW(L"COMSPEC", comspec, MAX_PATH) > 0)
        shell = comspec;
    return run_capture(shell, { L"/c", command }, timeout_ms, JobKind::Download);
}

bool ensure_sabr_stack(std::wstring& error_out)
{
    error_out.clear();
    if (find_in_path(L"node.exe").empty()) {
        error_out = L"YouTube SABR fallback requires Node.js 22 or newer.";
        return false;
    }
    std::lock_guard<std::mutex> lock(g_sabr_bootstrap_mutex);
    const std::wstring tools = youtube_tools_dir();
    if (tools.empty()) {
        error_out = L"YouTube: could not create the tools folder.";
        return false;
    }
    std::wstring dl_error;

    const std::wstring exe = sabr_exe_path();
    if (!file_exists(exe)) {
        const std::wstring sums = join_path(tools, L"SHA2-256SUMS.txt");
        if (!winhttp_download(
                L"https://github.com/bashonly/yt-dlp/releases/download/sabr/yt-dlp.exe", exe,
                dl_error) ||
            !winhttp_download(
                L"https://github.com/bashonly/yt-dlp/releases/download/sabr/SHA2-256SUMS", sums,
                dl_error, 1)) {
            DeleteFileW(exe.c_str());
            error_out = L"YouTube SABR fallback: could not download yt-dlp-sabr.";
            return false;
        }
        const bool verified = verify_against_sums(exe, sums);
        DeleteFileW(sums.c_str());
        if (!verified) {
            DeleteFileW(exe.c_str());
            error_out = L"YouTube SABR fallback: yt-dlp-sabr checksum mismatch.";
            return false;
        }
        lm_log(L"sabr", L"yt-dlp-sabr.exe downloaded and verified");
    }

    const std::wstring plug_extractor = sabr_plugin_extractor_dir();
    ensure_dir(plug_extractor);
    ensure_dir(join_path(sabr_plugins_dir(), L"bgptp"));
    auto touch_empty = [](const std::wstring& p) {
        HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
    };
    touch_empty(join_path(join_path(sabr_plugins_dir(), L"bgptp"), L"yt_dlp_plugins\\__init__.py"));
    touch_empty(join_path(plug_extractor, L"__init__.py"));
    for (const wchar_t* file : { L"bghttp.py", L"bgscript.py", L"bgptp.py" }) {
        const std::wstring dest = join_path(plug_extractor, file);
        if (file_exists(dest))
            continue;
        const std::wstring url =
            std::wstring(L"https://raw.githubusercontent.com/grqz/yt-dlp-bgptp/refactor/"
                         L"plugin/yt_dlp_plugins/extractor/") +
            file;
        if (!winhttp_download(url, dest, dl_error, 1)) {
            error_out = L"YouTube SABR fallback: could not download POT plugin.";
            return false;
        }
    }

    const std::wstring server = sabr_server_dir();
    const std::wstring cli_js = join_path(join_path(server, L"build\\main"), L"cli.js");
    if (!file_exists(cli_js)) {
        const std::wstring zip = join_path(tools, L"bgptp.zip");
        const std::wstring extract = join_path(tools, L"bgptp-extract");
        std::error_code ec;
        std::filesystem::remove_all(extract, ec);
        ensure_dir(extract);
        if (!winhttp_download(
                L"https://codeload.github.com/grqz/yt-dlp-bgptp/zip/refs/heads/refactor", zip,
                dl_error, 1024)) {
            error_out = L"YouTube SABR fallback: could not download POT provider.";
            return false;
        }
        // Run tar directly (no cmd.exe quoting): cmd /c double-quoted paths
        // made bsdtar open the literal quote characters.
        std::wstring tar_exe = find_in_path(L"tar.exe");
        if (tar_exe.empty())
            tar_exe = L"C:\\Windows\\System32\\tar.exe";
        ProcessResult r = run_capture(tar_exe, { L"-xf", zip, L"-C", extract }, 120000,
                                      JobKind::Download);
        const std::wstring src_server =
            join_path(join_path(extract, L"yt-dlp-bgptp-refactor"), L"server");
        if (!r.started || r.exit_code != 0 || !file_exists(src_server)) {
            error_out = L"YouTube SABR fallback: could not unpack POT provider.";
            return false;
        }
        std::filesystem::remove_all(server, ec);
        std::filesystem::rename(src_server, server, ec);
        if (ec) {
            error_out = L"YouTube SABR fallback: could not install POT provider.";
            return false;
        }
        const std::wstring node_exe = find_in_path(L"node.exe");
        std::wstring npm_cli;
        if (!node_exe.empty()) {
            const size_t slash = node_exe.find_last_of(L"\\\\");
            if (slash != std::wstring::npos) {
                const std::wstring node_dir = node_exe.substr(0, slash);
                npm_cli = join_path(join_path(join_path(node_dir, L"node_modules"),
                                              L"npm\\bin"),
                                    L"npm-cli.js");
            }
        }
        bool built = !node_exe.empty() && file_exists(npm_cli);
        if (built) {
            auto run_npm = [&](const std::vector<std::wstring>& npm_args) {
                std::vector<std::wstring> args;
                args.reserve(npm_args.size() + 1);
                args.push_back(npm_cli);
                args.insert(args.end(), npm_args.begin(), npm_args.end());
                const ProcessResult nr =
                    run_capture(node_exe, args, 900000, JobKind::Download, &server);
                return nr.started && nr.exit_code == 0;
            };
            built = run_npm({ L"ci", L"--no-audit", L"--no-fund" }) &&
                    run_npm({ L"run", L"build" }) &&
                    run_npm({ L"prune", L"--omit=dev" });
        }
        std::filesystem::remove_all(extract, ec);
        DeleteFileW(zip.c_str());
        if (!built || !file_exists(cli_js)) {
            error_out = L"YouTube SABR fallback: POT provider build failed.";
            return false;
        }
        lm_log(L"sabr", L"POT provider built");
    }
    return true;
}

std::vector<std::wstring> sabr_base_args()
{
    std::vector<std::wstring> args = base_args();
    args.push_back(L"--plugin-dirs");
    args.push_back(sabr_plugins_dir());
    std::wstring server_home = sabr_server_dir();
    for (wchar_t& c : server_home)
        if (c == L'\\')
            c = L'/';
    args.push_back(L"--extractor-args");
    args.push_back(L"youtubepot-bgscript:server_home=" + server_home);
    // SABR + GVS PO token (bind to video id) is the no-cookie path through
    // botgated egress: mweb first, then the web clients as fallbacks.
    args.push_back(L"--extractor-args");
    args.push_back(L"youtube:player-client=mweb,web;fetch_pot=always");
    return args;
}

bool download_youtube_audio_sabr(const std::wstring& video_id, std::wstring& file_out,
                                 std::wstring& error_out)
{
    file_out.clear();
    error_out.clear();
    if (!ensure_sabr_stack(error_out)) {
        lm_log(L"sabr", L"stack unavailable id=" + video_id + L" err=" +
                           log_first_line(error_out));
        return false;
    }
    const std::wstring cache = youtube_cache_dir();
    if (cache.empty()) {
        error_out = L"YouTube: could not create the cache folder.";
        return false;
    }
    lm_log(L"sabr", L"download start id=" + video_id);
    auto build_args = [&]() {
        std::vector<std::wstring> args = sabr_base_args();
        args.push_back(L"--no-playlist");
        args.push_back(L"-f");
        args.push_back(L"ba[protocol=sabr]/ba");
        args.push_back(L"-o");
        args.push_back(join_path(cache, video_id + L".%(ext)s"));
        args.push_back(L"https://www.youtube.com/watch?v=" + video_id);
        return args;
    };
    const ProcessResult res = run_capture_rotating(
        sabr_exe_path(), build_args, (std::numeric_limits<int>::max)(), JobKind::Download,
        [&video_id](const ProcessResult& r) {
            return r.started && !r.timed_out && r.exit_code == 0 &&
                   !find_cached_youtube_file(video_id).empty();
        });
    file_out = find_cached_youtube_file(video_id);
    if (res.timed_out || res.exit_code != 0 || file_out.empty()) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        lm_log(L"sabr", L"download FAIL id=" + video_id + L" err=" + log_first_line(error_out));
        return false;
    }
    lm_log(L"sabr", L"download ok id=" + video_id);
    return true;
}

std::wstring find_cached_youtube_file(const std::wstring& video_id)
{
    if (video_id.empty())
        return std::wstring();
    const std::wstring cache = youtube_cache_dir();
    if (cache.empty())
        return std::wstring();
    for (const std::wstring& ext : youtube_cache_extensions()) {
        const std::wstring path = join_path(cache, video_id + ext);
        if (file_exists(path))
            return path;
    }
    return std::wstring();
}

namespace {

std::wstring rd_mix_video_id(const std::wstring& url)
{
    const std::wstring www = L"https://www.youtube.com/watch?";
    const std::wstring music = L"https://music.youtube.com/watch?";
    size_t query = std::wstring::npos;
    if (url.compare(0, www.size(), www) == 0)
        query = www.size();
    else if (url.compare(0, music.size(), music) == 0)
        query = music.size();
    if (query == std::wstring::npos)
        return std::wstring();
    std::wstring video;
    std::wstring list;
    while (query < url.size()) {
        const size_t amp = url.find(L'&', query);
        const std::wstring part =
            url.substr(query, amp == std::wstring::npos ? std::wstring::npos : amp - query);
        if (part.compare(0, 2, L"v=") == 0)
            video = part.substr(2);
        else if (part.compare(0, 7, L"list=RD") == 0)
            list = part.substr(7);
        if (amp == std::wstring::npos)
            break;
        query = amp + 1;
    }
    if (video.size() < 6 || video.size() > 24 || list != video)
        return std::wstring();
    for (wchar_t c : video) {
        const bool ok = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                        (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
        if (!ok)
            return std::wstring();
    }
    return video;
}

struct MusicRadioCacheEntry {
    uint64_t ts = 0;
    int seed_year = 0;
    std::vector<YouTubeEntry> entries;
};
std::mutex g_music_radio_cache_mutex;
std::unordered_map<std::wstring, MusicRadioCacheEntry> g_music_radio_cache;

bool fetch_music_radio_direct(const std::wstring& video_id, std::wstring& title_out,
                              std::vector<YouTubeEntry>& entries_out,
                              std::wstring& error_out, int limit, int* seed_year_out)
{
    {
        std::lock_guard<std::mutex> lock(g_music_radio_cache_mutex);
        const auto it = g_music_radio_cache.find(video_id);
        if (it != g_music_radio_cache.end() &&
            refusal_now_sec() <= it->second.ts + 600) {
            entries_out = it->second.entries;
            if (limit > 0 && entries_out.size() > static_cast<size_t>(limit))
                entries_out.resize(static_cast<size_t>(limit));
            if (entries_out.empty()) {
                error_out = L"YouTube: radio cache empty.";
                return false;
            }
            if (seed_year_out)
                *seed_year_out = it->second.seed_year;
            title_out = L"Mix";
            return true;
        }
    }
    const std::wstring path = L"/youtubei/v1/next?prettyPrint=false";
    const std::vector<EgressEndpoint> endpoints = load_endpoints();
    const size_t n = endpoints.size();
    const size_t max_attempts = std::min<size_t>(n, 4) + 1;
    size_t cursor = n > 0 ? g_egress_index.load() % n : 0;
    size_t ran = 0;
    bool fresh_visitor_retried = false;
    std::wstring last_error;
    while (ran < max_attempts) {
        EgressEndpoint endpoint;
        if (n > 0) {
            uint64_t remaining_ms = 0;
            const size_t idx = egress_select(endpoints, cursor, remaining_ms);
            if (idx >= n) {
                if (last_error.empty()) {
                    const unsigned long long secs = std::max<unsigned long long>(
                        1, (remaining_ms + 999) / 1000);
                    error_out = L"YouTube: all egress routes are cooling down (retry in " +
                                std::to_wstring(secs) + L"s).";
                }
                break;
            }
            g_egress_index.store(idx);
            endpoint = endpoints[idx];
            cursor = (idx + 1) % n;
        }
        ++ran;
        LocalEgressProxy local;
        std::wstring proxy_url;
        if (endpoint.is_proxy) {
            proxy_url = endpoint.value;
        } else if (!endpoint.value.empty()) {
            if (!local.start(endpoint.value)) {
                last_error = L"YouTube: could not start the local egress proxy.";
                continue;
            }
            proxy_url = local.url();
        }
        const YtClientContext ctx = load_yt_music_client_context(fresh_visitor_retried);
        const std::string body =
            build_innertube_radio_body(video_id, ctx.version, ctx.visitor);
        const std::wstring headers =
            build_innertube_headers(ctx.version, ctx.visitor, kYtMusicWebClientId);
        std::string response;
        int status = 0;
        std::wstring req_err;
        if (!winhttp_post_text(L"music.youtube.com", path.c_str(), headers, body, proxy_url,
                               nullptr, response, status, req_err)) {
            last_error = req_err.empty() ? L"YouTube: radio request failed." : req_err;
            if (n > 0 && (status == 0 || status == 403 || status == 429 || status >= 500))
                egress_mark_failure(endpoint, status == 403 || status == 429);
            if (n > 0 && (status == 0 || status == 403 || status == 429 || status >= 500))
                continue;
            break;
        }
        const std::wstring wide = utf8_to_wide(response);
        if (classify_youtube_error(wide) == YoutubeErrorKind::BotCheck) {
            if (!ctx.visitor.empty() && !fresh_visitor_retried) {
                fresh_visitor_retried = true;
                invalidate_yt_music_visitor_only();
            } else {
                invalidate_yt_music_client_context();
            }
            if (n > 0)
                egress_mark_failure(endpoint, true);
            last_error = L"YouTube: Sign in to confirm you're not a bot.";
            continue;
        }
        jsonmini::JsonParser parser(wide);
        DirectScanner scanner{ parser, false, {}, L"", true };
        if (!scanner.scan_value(0) || scanner.hits.empty()) {
            error_out = L"YouTube: could not parse radio.";
            return false;
        }
        std::vector<YouTubeEntry> songs;
        std::vector<YouTubeEntry> videos;
        std::unordered_set<std::wstring> seen_ids;
        songs.reserve(scanner.hits.size());
        for (const DirectHit& hit : scanner.hits) {
            if (hit.id.empty() || !seen_ids.insert(hit.id).second)
                continue;
            YouTubeEntry entry{ hit.id, hit.title, hit.channel, hit.duration_sec, hit.year };
            if (hit.is_video)
                videos.push_back(std::move(entry));
            else
                songs.push_back(std::move(entry));
        }
        std::vector<YouTubeEntry> entries =
            songs.empty() ? std::move(videos) : std::move(songs);
        const size_t min_needed =
            static_cast<size_t>(std::min(limit > 0 ? limit : 50, 40));
        if (entries.size() < min_needed) {
            error_out = L"YouTube: radio listing too short.";
            return false;
        }
        // Fetch the seed's own metadata (album/year) with a tiny second next
        // call; gives the era filter an exact anchor instead of a top-10 guess.
        int seed_year = 0;
        {
            const std::string seed_body =
                build_innertube_music_video_body(video_id, ctx.version, ctx.visitor);
            std::string seed_response;
            int seed_status = 0;
            std::wstring seed_err;
            if (winhttp_post_text(L"music.youtube.com", path.c_str(), headers, seed_body,
                                  proxy_url, nullptr, seed_response, seed_status, seed_err)) {
                jsonmini::JsonParser sp(utf8_to_wide(seed_response));
                DirectScanner ss{ sp, false, {}, L"", true };
                if (ss.scan_value(0)) {
                    for (const DirectHit& hit : ss.hits) {
                        if (hit.id == video_id && hit.year >= 1900 && hit.year <= 2099) {
                            seed_year = hit.year;
                            break;
                        }
                    }
                }
            }
        }
        {
            std::lock_guard<std::mutex> lock(g_music_radio_cache_mutex);
            if (g_music_radio_cache.size() >= 64)
                g_music_radio_cache.clear();
            g_music_radio_cache[video_id] = MusicRadioCacheEntry{
                refusal_now_sec(), seed_year, entries };
        }
        if (seed_year_out)
            *seed_year_out = seed_year;
        if (limit > 0 && entries.size() > static_cast<size_t>(limit))
            entries.resize(static_cast<size_t>(limit));
        if (n > 0)
            egress_mark_success(endpoint);
        entries_out = std::move(entries);
        title_out = L"Mix";
        return true;
    }
    error_out = last_error.empty() ? L"YouTube: radio request failed." : last_error;
    return false;
}

} // namespace

std::wstring youtube_test_rd_mix_video_id(const std::wstring& url)
{
    return rd_mix_video_id(url);
}

bool fetch_youtube_listing(const std::wstring& url, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out, std::wstring& error_out,
                           int playlist_limit, int* seed_year_out)
{
    title_out.clear();
    entries_out.clear();
    error_out.clear();
    if (seed_year_out)
        *seed_year_out = 0;
    const std::wstring radio_id = rd_mix_video_id(url);
    if (!radio_id.empty()) {
        std::wstring radio_err;
        if (fetch_music_radio_direct(radio_id, title_out, entries_out, radio_err,
                                     playlist_limit, seed_year_out))
            return true;
        lm_log(L"youtube", L"music radio direct failed id=" + radio_id + L" err=" +
                               radio_err);
        title_out.clear();
        entries_out.clear();
        error_out.clear();
    }
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    auto build_args = [&]() {
        std::vector<std::wstring> args = base_args();
        args.push_back(L"--flat-playlist");
        args.push_back(L"--print");
        args.push_back(L"E\t%(id)s\t%(title)j\t%(channel)j\t%(duration)s");
        args.push_back(L"--print");
        args.push_back(L"playlist:P\t%(title)j");
        if (playlist_limit > 0) {
            args.push_back(L"--playlist-items");
            args.push_back(L"1:" + std::to_wstring(playlist_limit));
        }
        args.push_back(url);
        return args;
    };
    const ProcessResult res = run_capture_rotating(
        exe, build_args, 60000, JobKind::Listing, [](const ProcessResult& r) {
            std::wstring t;
            std::vector<YouTubeEntry> e;
            return r.started && !r.timed_out && r.exit_code == 0 &&
                   parse_youtube_listing(r.out, t, e);
        });
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    if (res.timed_out || res.exit_code != 0 ||
        !parse_youtube_listing(res.out, title_out, entries_out)) {
        // SABR fallback: same listing through the SABR build + POT
        // provider (botgated egress / SABR-only extraction).
        std::wstring sabr_error;
        if (ensure_sabr_stack(sabr_error)) {
            auto sabr_build = [&]() {
                std::vector<std::wstring> sargs = sabr_base_args();
                sargs.push_back(L"--flat-playlist");
                sargs.push_back(L"--print");
                sargs.push_back(L"E\t%(id)s\t%(title)j\t%(channel)j\t%(duration)s");
                sargs.push_back(L"--print");
                sargs.push_back(L"playlist:P\t%(title)j");
                if (playlist_limit > 0) {
                    sargs.push_back(L"--playlist-items");
                    sargs.push_back(L"1:" + std::to_wstring(playlist_limit));
                }
                sargs.push_back(url);
                return sargs;
            };
            const ProcessResult sres = run_capture_rotating(
                sabr_exe_path(), sabr_build, 60000, JobKind::Listing,
                [](const ProcessResult& r) {
                    std::wstring t;
                    std::vector<YouTubeEntry> e;
                    return r.started && !r.timed_out && r.exit_code == 0 &&
                           parse_youtube_listing(r.out, t, e);
                });
            if (sres.started && !sres.timed_out && sres.exit_code == 0 &&
                parse_youtube_listing(sres.out, title_out, entries_out)) {
                lm_log(L"sabr", L"listing ok via SABR fallback");
                return true;
            }
        }
        error_out = (res.timed_out || res.exit_code != 0)
                        ? youtube_error_from(res)
                        : L"YouTube: no playable tracks found.";
        return false;
    }
    return true;
}

void youtube_test_parse_direct_search(const std::wstring& response, bool playlists,
                                      std::vector<std::wstring>& ids_out,
                                      std::vector<std::wstring>& titles_out,
                                      std::vector<std::wstring>& channels_out,
                                      std::wstring& token_out)
{
    ids_out.clear();
    titles_out.clear();
    channels_out.clear();
    token_out.clear();
    jsonmini::JsonParser parser(response);
    DirectScanner scanner{ parser, playlists, {}, L"" };
    if (!scanner.scan_value(0))
        return;
    for (const DirectHit& hit : scanner.hits) {
        ids_out.push_back(hit.id);
        titles_out.push_back(hit.title);
        channels_out.push_back(hit.channel);
    }
    token_out = scanner.token;
}

void youtube_test_parse_direct_radio(const std::wstring& response,
                                     std::vector<YouTubeEntry>& entries_out)
{
    entries_out.clear();
    jsonmini::JsonParser parser(response);
    DirectScanner scanner{ parser, false, {}, L"", true };
    if (!scanner.scan_value(0))
        return;
    std::vector<YouTubeEntry> songs;
    std::vector<YouTubeEntry> videos;
    for (const DirectHit& hit : scanner.hits) {
        YouTubeEntry entry{ hit.id, hit.title, hit.channel, hit.duration_sec, hit.year };
        if (hit.is_video)
            videos.push_back(std::move(entry));
        else
            songs.push_back(std::move(entry));
    }
    entries_out = songs.empty() ? std::move(videos) : std::move(songs);
}

bool search_youtube_songs(const std::wstring& query,
                          std::vector<YouTubeEntry>& results_out,
                          std::wstring& error_out, int end_index,
                          std::wstring* continuation_io)
{
    results_out.clear();
    error_out.clear();
    if (trim_ws(query).empty()) {
        error_out = L"YouTube: type something to search.";
        return false;
    }
    // Direct Innertube fast path (with continuation paging); yt-dlp below
    // remains the fallback for any direct failure. The search list standard
    // is 25 rows per load: a single Innertube page often returns fewer
    // (~17-19), so keep pulling continuation pages until the page is topped
    // up to 25 (or the continuation runs out).
    {
        const std::wstring token_in = continuation_io ? *continuation_io : std::wstring();
        std::vector<DirectHit> hits;
        std::wstring token = token_in;
        std::wstring derr;
        const size_t target = token_in.empty()
                                  ? static_cast<size_t>(std::max(1, end_index))
                                  : size_t{25};
        std::unordered_set<std::wstring> seen;
        bool first_page_ok = false;
        while (true) {
            std::vector<DirectHit> page;
            std::wstring next_token;
            if (!direct_youtube_search(query, false, token, page, next_token, derr)) {
                if (!first_page_ok)
                    break;
                break; // keep gathered rows; continuation stays for retry
            }
            first_page_ok = true;
            for (DirectHit& hit : page) {
                if (seen.insert(hit.id).second)
                    hits.push_back(std::move(hit));
            }
            token = next_token;
            if (hits.size() >= target || token.empty())
                break;
        }
        if (first_page_ok) {
            for (const DirectHit& hit : hits)
                results_out.push_back(YouTubeEntry{ hit.id, hit.title, hit.channel,
                                                    hit.duration_sec });
            if (continuation_io)
                *continuation_io = token;
            return true;
        }
        if (continuation_io)
            continuation_io->clear();
    }
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    auto build_args = [&]() {
        std::vector<std::wstring> args = base_args();
        args.push_back(L"--flat-playlist");
        args.push_back(L"--playlist-end");
        args.push_back(std::to_wstring(end_index));
        args.push_back(L"--print");
        args.push_back(L"E\t%(id)s\t%(title)j\t%(channel)j\t%(duration)s\t%(extractor_key)s");
        args.push_back(youtube_song_search_url(query));
        return args;
    };
    const ProcessResult res = run_capture_rotating(
        exe, build_args, 20000, JobKind::SearchSongs, [](const ProcessResult& r) {
            std::wstring t;
            std::vector<YouTubeEntry> e;
            return r.started && !r.timed_out && r.exit_code == 0 &&
                   parse_youtube_listing(r.out, t, e);
        });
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
                              std::wstring& error_out, int end_index,
                              std::wstring* continuation_io)
{
    results_out.clear();
    error_out.clear();
    if (trim_ws(query).empty()) {
        error_out = L"YouTube: type something to search.";
        return false;
    }
    {
        const std::wstring token_in = continuation_io ? *continuation_io : std::wstring();
        std::vector<DirectHit> hits;
        std::wstring token = token_in;
        std::wstring derr;
        const size_t target = token_in.empty()
                                  ? static_cast<size_t>(std::max(1, end_index))
                                  : size_t{25};
        std::unordered_set<std::wstring> seen;
        bool first_page_ok = false;
        while (true) {
            std::vector<DirectHit> page;
            std::wstring next_token;
            if (!direct_youtube_search(query, true, token, page, next_token, derr)) {
                if (!first_page_ok)
                    break;
                break; // keep gathered rows; continuation stays for retry
            }
            first_page_ok = true;
            for (DirectHit& hit : page) {
                if (seen.insert(hit.id).second)
                    hits.push_back(std::move(hit));
            }
            token = next_token;
            if (hits.size() >= target || token.empty())
                break;
        }
        if (first_page_ok) {
            for (const DirectHit& hit : hits) {
                results_out.push_back(YouTubeSearchResult{
                    hit.id, hit.title, hit.channel,
                    L"https://www.youtube.com/playlist?list=" + hit.id });
            }
            if (continuation_io)
                *continuation_io = token;
            return true;
        }
        if (continuation_io)
            continuation_io->clear();
    }
    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    auto build_args = [&]() {
        std::vector<std::wstring> args = base_args();
        args.push_back(L"--flat-playlist");
        args.push_back(L"--playlist-end");
        args.push_back(std::to_wstring(end_index));
        args.push_back(L"--print");
        args.push_back(L"S\t%(id)s\t%(title)j\t%(channel)j");
        args.push_back(youtube_playlist_search_url(query));
        return args;
    };
    const ProcessResult res = run_capture_rotating(
        exe, build_args, 20000, JobKind::SearchPlaylists, [](const ProcessResult& r) {
            std::vector<YouTubeSearchResult> v;
            return r.started && !r.timed_out && r.exit_code == 0 &&
                   parse_youtube_search_results(r.out, v);
        });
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
    // Opus 251 (WebM) is remuxed to Ogg Opus when ffmpeg is available so the
    // cached file plays through the native Opus decoder; without ffmpeg the
    // selector keeps the safe AAC/m4a cache format.
    const std::wstring ffmpeg = ffmpeg_executable_path();
    const bool opus_cache_safe = !ffmpeg.empty();
    auto build_args = [&]() {
        std::vector<std::wstring> args = base_args();
        args.push_back(L"--no-playlist");
        args.push_back(L"-f");
        args.push_back(youtube_ytdlp_download_format_selector(opus_cache_safe));
        for (const std::wstring& extra :
             youtube_ytdlp_download_extra_args(opus_cache_safe, ffmpeg))
            args.push_back(extra);
        args.push_back(L"-o");
        args.push_back(join_path(cache, video_id + L".%(ext)s"));
        args.push_back(L"https://www.youtube.com/watch?v=" + video_id);
        return args;
    };
    // Hours-long tracks can take far longer than 5 min to download on slow
    // links; do not kill the transfer (track change / quit cancel it).
    // A failed attempt (e.g. botgated egress IP) rotates to the next
    // configured proxy and resumes the same .part file.
    const ProcessResult res = run_capture_rotating(
        exe, build_args, (std::numeric_limits<int>::max)(), JobKind::Download,
        [&video_id](const ProcessResult& r) {
            return r.started && !r.timed_out && r.exit_code == 0 &&
                   !find_cached_youtube_file(video_id).empty();
        });
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    file_out = find_cached_youtube_file(video_id);
    if (res.timed_out || res.exit_code != 0 || file_out.empty()) {
        const std::wstring raw = res.err.empty() ? youtube_error_from(res) : res.err;
        YoutubeErrorKind kind = YoutubeErrorKind::None;
        std::wstring message = youtube_error_user_message(raw, &kind);
        if (file_out.empty() && res.exit_code == 0)
            message = L"YouTube: this video is unavailable.";
        // SABR fallback for SABR-only media (403). A botgated player response
        // (LOGIN_REQUIRED / "Sign in") is not lifted by a PO token, so fail
        // fast there instead of spending ~12s on the SABR attempt.
        const bool sabr_worthy = res.err.find(L"403") != std::wstring::npos;
        if (sabr_worthy) {
            std::wstring sabr_error;
            if (download_youtube_audio_sabr(video_id, file_out, sabr_error))
                return true;
        }
        if (kind == YoutubeErrorKind::None || kind == YoutubeErrorKind::Other) {
            const YoutubeErrorKind fallback = classify_youtube_error(youtube_error_from(res));
            if (fallback != YoutubeErrorKind::None && fallback != YoutubeErrorKind::Other)
                kind = fallback;
        }
        if (kind == YoutubeErrorKind::NotAvailable || kind == YoutubeErrorKind::NeedsAccount ||
            kind == YoutubeErrorKind::BotCheck || kind == YoutubeErrorKind::Cipher)
            refusal_mark(video_id, YoutubeSource::YtDlp, kind);
        error_out = message;
        return false;
    }
    refusal_clear_video(video_id);
    return true;
}

// ---- Native anonymous InnerTube /player (visionOS client) ------------
// Plain audio URLs without signature deobfuscation or a PO token; yt-dlp
// remains the fallback whenever this fails or returns only ciphered URLs.
bool visionos_player_fetch(const std::string& body, const std::wstring& headers,
                           const std::wstring& proxy_url, std::string& response, int& status)
{
    YoutubePlayerHttpHook hook;
    {
        std::lock_guard<std::mutex> lock(g_player_hook_mutex);
        hook = g_player_http_hook;
    }
    if (hook)
        return hook(body, proxy_url, response, status);
    const std::wstring path =
        L"/youtubei/v1/player?key=AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8";
    std::wstring error;
    return winhttp_post_text(L"www.youtube.com", path.c_str(), headers, body, proxy_url,
                             kVisionosUserAgent, response, status, error, 8u * 1024u * 1024u);
}

bool try_visionos_resolve(const std::wstring& video_id, YoutubeStreamInfo& info_out,
                          YoutubeErrorKind& kind_out, std::wstring& error_out)
{
    kind_out = YoutubeErrorKind::Other;
    error_out.clear();
    const std::vector<EgressEndpoint> endpoints = load_endpoints();
    const size_t n = endpoints.size();
    size_t current_idx = n > 0 ? g_egress_index.load() % n : 0;
    size_t ran = 0;
    bool fresh_visitor_retried = false;
    YoutubeErrorKind last_kind = YoutubeErrorKind::Other;
    std::wstring last_error;
    // Primary attempt + at most one fresh-visitor retry on another egress
    // route; only then does the caller fall through to yt-dlp.
    while (ran < 2) {
        EgressEndpoint endpoint;
        if (n > 0) {
            if (ran == 0) {
                uint64_t remaining_ms = 0;
                const size_t idx = egress_select(endpoints, current_idx, remaining_ms);
                if (idx >= n) {
                    const unsigned long long secs = std::max<unsigned long long>(
                        1, (remaining_ms + 999) / 1000);
                    error_out =
                        L"YouTube: all egress routes are cooling down (rate-limited). "
                        L"Connect WARP/VPN or configure proxies.txt (retry in " +
                        std::to_wstring(secs) + L"s).";
                    kind_out = YoutubeErrorKind::Network;
                    return false;
                }
                current_idx = idx;
            }
            g_egress_index.store(current_idx);
            endpoint = endpoints[current_idx];
        }
        ++ran;
        LocalEgressProxy local;
        std::wstring proxy_url;
        if (endpoint.is_proxy) {
            proxy_url = endpoint.value;
        } else if (!endpoint.value.empty()) {
            if (!local.start(endpoint.value)) {
                last_error = L"YouTube: could not start the local egress proxy.";
                last_kind = YoutubeErrorKind::Network;
                if (!fresh_visitor_retried && n > 0) {
                    fresh_visitor_retried = true;
                    current_idx = pick_retry_egress_index(endpoints, current_idx);
                    continue;
                }
                break;
            }
            proxy_url = local.url();
        }
        bool hook_active = false;
        {
            std::lock_guard<std::mutex> lock(g_player_hook_mutex);
            hook_active = static_cast<bool>(g_player_http_hook);
        }
        // Test hook mode has no network scrape; expose the retry's fresh
        // visitor deterministically in the request body/headers.
        const YtClientContext ctx =
            hook_active
                ? YtClientContext{ kVisionosClientVersion,
                                   fresh_visitor_retried ? L"test-visitor-data-fresh"
                                                         : L"test-visitor-data",
                                   0, true }
                : load_yt_client_context(false);
        const std::string body =
            build_innertube_player_body(video_id, kVisionosClientVersion, ctx.visitor);
        const std::wstring headers =
            build_innertube_headers(kVisionosClientVersion, ctx.visitor, kYtVisionosClientId);
        std::string response;
        int status = 0;
        const bool transport_ok =
            visionos_player_fetch(body, headers, proxy_url, response, status);
        bool retryable = false;
        bool blames_egress = false;
        if (transport_ok && status == 200 && !response.empty()) {
            YoutubeStreamChoice choice;
            parse_youtube_player_response(utf8_to_wide(response), choice);
            if (choice.ok) {
                info_out = YoutubeStreamInfo{};
                info_out.url = choice.url;
                info_out.user_agent = kVisionosUserAgent;
                info_out.duration_sec = choice.duration_sec;
                if (endpoint.is_proxy)
                    info_out.proxy_url = endpoint.value;
                else
                    info_out.source_address = endpoint.value;
                if (n > 0)
                    egress_mark_success(endpoint);
                refusal_clear_video(video_id);
                kind_out = YoutubeErrorKind::None;
                return true;
            }
            kind_out = choice.error_kind == YoutubeErrorKind::None ? YoutubeErrorKind::Other
                                                                  : choice.error_kind;
            last_kind = kind_out;
            retryable = youtube_visionos_should_retry(kind_out, choice.status);
            blames_egress = youtube_error_blames_egress(kind_out);
            if (kind_out == YoutubeErrorKind::BotCheck)
                last_error = L"YouTube: Sign in to confirm you're not a bot.";
            else if (kind_out == YoutubeErrorKind::Network)
                last_error = L"YouTube: player request failed.";
            else
                last_error = choice.reason.empty() ? L"YouTube: player response not playable."
                                                   : L"YouTube: " + choice.reason;
            if (!retryable) {
                error_out = last_error;
                return false;
            }
        } else if (status == 0 || status == 403 || status == 429 || status >= 500) {
            last_kind = YoutubeErrorKind::Network;
            retryable = true;
            blames_egress = true;
            last_error = status != 0
                             ? L"YouTube: player request failed (HTTP " +
                                   std::to_wstring(status) + L")."
                             : L"YouTube: player request failed.";
        } else if (transport_ok && status == 200) {
            last_kind = YoutubeErrorKind::Other;
            last_error = L"YouTube: could not parse player response.";
            break;
        } else {
            last_kind = YoutubeErrorKind::Other;
            last_error =
                L"YouTube: player request failed (HTTP " + std::to_wstring(status) + L").";
            break;
        }
        if (blames_egress && n > 0) {
            const bool botgate = last_kind == YoutubeErrorKind::BotCheck ||
                                 status == 403 || status == 429;
            egress_mark_failure(endpoint, botgate);
        }
        if (!retryable || fresh_visitor_retried)
            break;
        fresh_visitor_retried = true;
        // Drop the refused visitorData so the retry scrapes a fresh one.
        if (!hook_active)
            invalidate_yt_visitor_only();
        if (n > 0)
            current_idx = pick_retry_egress_index(endpoints, current_idx);
    }
    kind_out = last_kind;
    error_out = last_error.empty() ? L"YouTube: player resolve failed." : last_error;
    return false;
}

std::wstring combined_refusal_message(YoutubeErrorKind vision_kind, YoutubeErrorKind ytdlp_kind)
{
    if (vision_kind == YoutubeErrorKind::NeedsAccount || ytdlp_kind == YoutubeErrorKind::NeedsAccount)
        return youtube_error_user_message(L"sign in to confirm your age");
    if (vision_kind == YoutubeErrorKind::NotAvailable || ytdlp_kind == YoutubeErrorKind::NotAvailable)
        return youtube_error_user_message(L"video unavailable");
    if (vision_kind == YoutubeErrorKind::Cipher || ytdlp_kind == YoutubeErrorKind::Cipher)
        return youtube_error_user_message(L"no formats");
    return L"YouTube: all sources are cooling down for this video (retry shortly).";
}

bool resolve_youtube_stream_info(const std::wstring& video_id, YoutubeStreamInfo& info_out,
                                 std::wstring& error_out)
{
    info_out = YoutubeStreamInfo{};
    error_out.clear();

    // Native visionOS fast path first (skipped while refused for this video).
    YoutubeErrorKind vision_kind = YoutubeErrorKind::None;
    {
        YoutubeErrorKind refused = YoutubeErrorKind::None;
        if (refusal_cooling(video_id, YoutubeSource::VisionOs, &refused)) {
            vision_kind = refused == YoutubeErrorKind::None ? YoutubeErrorKind::Other : refused;
        } else {
            YoutubeErrorKind kind = YoutubeErrorKind::Other;
            std::wstring verr;
            if (try_visionos_resolve(video_id, info_out, kind, verr))
                return true;
            info_out = YoutubeStreamInfo{};
            vision_kind = kind;
            refusal_mark(video_id, YoutubeSource::VisionOs, kind);
        }
    }

    // yt-dlp fallback: skipped while refused for this video; when refused the
    // returned message names the real cause instead of burning egress.
    {
        YoutubeErrorKind refused = YoutubeErrorKind::None;
        if (refusal_cooling(video_id, YoutubeSource::YtDlp, &refused)) {
            const YoutubeErrorKind yk =
                refused == YoutubeErrorKind::None ? YoutubeErrorKind::Other : refused;
            error_out = combined_refusal_message(vision_kind, yk);
            return false;
        }
    }

    const std::wstring exe = ensure_ytdlp(error_out);
    if (exe.empty())
        return false;
    auto build_args = [&](const std::wstring& player_clients) {
        std::vector<std::wstring> args = base_args(player_clients);
        args.push_back(L"--no-playlist");
        args.push_back(L"--print");
        args.push_back(L"urls");
        args.push_back(L"--print");
        args.push_back(L"UA\t%(http_headers.User-Agent)s");
        args.push_back(L"--print");
        args.push_back(L"DUR\t%(duration)s");
        args.push_back(L"-f");
        args.push_back(youtube_ytdlp_resolve_format_selector());
        args.push_back(L"https://www.youtube.com/watch?v=" + video_id);
        return args;
    };
    auto is_stream_ok = [](const ProcessResult& r) {
        std::wstring url;
        return r.started && !r.timed_out && r.exit_code == 0 &&
               parse_youtube_stream_url(r.out, url);
    };
    auto run_attempt = [&](const std::wstring& clients, EgressEndpoint& used) {
        return run_capture_rotating(
            exe, [&]() { return build_args(clients); }, 25000, JobKind::Resolve,
            is_stream_ok, &used);
    };
    // On failure (e.g. botgate on the current egress IP) rotate through
    // the egress endpoints, one attempt each.
    EgressEndpoint used;
    ProcessResult res = run_attempt(kYtDlpPlayerClients, used);
    if (!res.started) {
        error_out = res.err.empty() ? L"YouTube: unable to start yt-dlp." : res.err;
        return false;
    }
    bool resolved = !res.timed_out && res.exit_code == 0 &&
                    parse_youtube_stream_url(res.out, info_out.url);
    if (!resolved) {
        const ProcessResult first = res;
        const std::wstring first_raw = first.err.empty() ? youtube_error_from(first) : first.err;
        YoutubeErrorKind first_kind = YoutubeErrorKind::None;
        youtube_error_user_message(first_raw, &first_kind);
        if (first_kind == YoutubeErrorKind::None || first_kind == YoutubeErrorKind::Other)
            first_kind = classify_youtube_error(youtube_error_from(first));
        if (youtube_ytdlp_should_retry_alt_clients(vision_kind, first_kind, first.cancelled)) {
            lm_log(L"egress", L"yt-dlp fallback retry with alt player clients");
            EgressEndpoint alt_used;
            ProcessResult alt = run_attempt(kYtDlpAltPlayerClients, alt_used);
            if (alt.started && !alt.timed_out && alt.exit_code == 0 &&
                parse_youtube_stream_url(alt.out, info_out.url)) {
                res = alt;
                used = alt_used;
                resolved = true;
            } else if (alt.started) {
                res = alt;
                used = alt_used;
            }
        }
    }
    if (!resolved) {
        const std::wstring raw = res.err.empty() ? youtube_error_from(res) : res.err;
        YoutubeErrorKind kind = YoutubeErrorKind::None;
        const std::wstring message = youtube_error_user_message(raw, &kind);
        if (kind == YoutubeErrorKind::None || kind == YoutubeErrorKind::Other)
            kind = classify_youtube_error(youtube_error_from(res));
        refusal_mark(video_id, YoutubeSource::YtDlp, kind);
        if (kind == YoutubeErrorKind::NeedsAccount && vision_kind == YoutubeErrorKind::NeedsAccount)
            error_out = youtube_error_user_message(L"sign in to confirm your age");
        else
            error_out = message;
        info_out = YoutubeStreamInfo{};
        return false;
    }
    refusal_clear_video(video_id);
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
    if (used.is_proxy)
        info_out.proxy_url = used.value;
    else
        info_out.source_address = used.value;
    info_out.user_agent = printed_field(L"UA");
    const std::wstring dur = printed_field(L"DUR");
    if (!dur.empty()) {
        const double seconds = std::wcstod(dur.c_str(), nullptr);
        if (seconds > 0.0)
            info_out.duration_sec = seconds;
    }
    return true;
}

void youtube_set_player_http_hook_for_tests(YoutubePlayerHttpHook hook)
{
    std::lock_guard<std::mutex> lock(g_player_hook_mutex);
    g_player_http_hook = std::move(hook);
}

bool youtube_test_try_visionos_resolve(const std::wstring& video_id,
                                       YoutubeStreamInfo& info_out,
                                       YoutubeErrorKind& kind_out, std::wstring& error_out)
{
    return try_visionos_resolve(video_id, info_out, kind_out, error_out);
}

void youtube_set_egress_endpoints_for_tests(const std::vector<std::wstring>& endpoints)
{
    std::lock_guard<std::mutex> lock(g_test_egress_mutex);
    g_test_egress_endpoints.clear();
    g_test_egress_active = !endpoints.empty();
    for (const std::wstring& raw : endpoints) {
        if (raw.rfind(L"proxy:", 0) == 0)
            g_test_egress_endpoints.push_back(EgressEndpoint{ true, raw.substr(6) });
        else if (raw == L"default")
            g_test_egress_endpoints.push_back(EgressEndpoint{ false, std::wstring() });
        else
            g_test_egress_endpoints.push_back(EgressEndpoint{ false, raw });
    }
}

void youtube_reset_runtime_state_for_tests()
{
    {
        std::lock_guard<std::mutex> lock(g_player_hook_mutex);
        g_player_http_hook = nullptr;
    }
    {
        std::lock_guard<std::mutex> lock(g_refusal_mutex);
        g_refusals.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_test_egress_mutex);
        g_test_egress_active = false;
        g_test_egress_endpoints.clear();
    }
    {
        std::lock_guard<std::mutex> lock(g_egress_health_mutex);
        g_egress_health.clear();
        g_egress_health_dirty = false;
    }
    g_egress_index.store(0);
}
