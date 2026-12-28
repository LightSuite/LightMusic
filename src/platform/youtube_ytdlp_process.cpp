#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cwchar>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "youtube_ytdlp_internal.h"
#include "format.h"
#include "platform/action_log.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

namespace youtube_ytdlp_detail {

std::once_flag g_job_once;
HANDLE g_job = nullptr;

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

ProcessResult run_capture(const std::wstring& exe, const std::vector<std::wstring>& args,
                          int timeout_ms, JobKind kind)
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

// Runs yt-dlp with args rebuilt per attempt (so the egress follows the
// rotation index), retrying on failure while untried endpoints remain.
// On return *used_out (when given) is the endpoint of the last attempt.
ProcessResult run_capture_rotating(const std::wstring& exe, const BuildArgsFn& build_args,
                                   int timeout_ms, JobKind kind, const IsOkFn& is_ok,
                                   EgressEndpoint* used_out)
{
    const std::vector<EgressEndpoint> endpoints = load_endpoints();
    // Every endpoint gets a second chance with a fresh resolve (cap 4):
    // media-stage 403s on the current clients are intermittent (yt-dlp
    // #18323) and routinely succeed on the next attempt from the same
    // egress, so stopping at the first 403 made users press play twice.
    const size_t attempts =
        endpoints.empty() ? 1 : std::min<size_t>(std::max<size_t>(endpoints.size() * 2, 2), 4);
    ProcessResult res;
    for (size_t attempt = 0; attempt < attempts; ++attempt) {
        const size_t idx = egress_index_load();
        if (!endpoints.empty()) {
            const EgressEndpoint& ep = endpoints[idx % endpoints.size()];
            std::wstring shown = ep.value;
            if (ep.is_proxy) {
                // Never log proxy credentials.
                const size_t at = shown.rfind(L'@');
                if (at != std::wstring::npos)
                    shown = shown.substr(at + 1);
            }
            lm_log(L"egress", std::wstring(L"attempt ") + std::to_wstring(attempt) +
                                  L" kind=" + job_kind_name(kind) +
                                  (ep.is_proxy ? L" proxy=" : L" source=") + shown);
        }
        res = run_capture(exe, build_args(), timeout_ms, kind);
        if (used_out != nullptr && !endpoints.empty())
            *used_out = endpoints[idx % endpoints.size()];
        if (is_ok(res) || attempt + 1 >= attempts)
            break;
        // A superseded play (user clicked another track) must stop here:
        // rotating on cancelled results only burns the shared egress index
        // and spams instant-fail attempts for a download nobody wants.
        if (res.cancelled)
            break;
        // A dead/unavailable id will not heal on another egress IP.
        if (res.err.find(L"unavailable") != std::wstring::npos ||
            res.err.find(L"not available") != std::wstring::npos)
            break;
        // Media-stage 403s are NOT treated as permanent: SABR-only gating
        // 403s deterministically, but transient googlevideo 403s heal on a
        // fresh resolve (often from the same egress), and the download
        // path's SABR fallback still runs after these bounded attempts.
        egress_index_advance();
    }
    return res;
}

std::vector<std::wstring> base_args()
{
    std::vector<std::wstring> args = { L"--ignore-config", L"--no-warnings", L"--no-progress" };
    const bool has_node = !find_in_path(L"node.exe").empty();
    if (has_node) {
        args.push_back(L"--js-runtimes");
        args.push_back(L"node");
    }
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

ProcessResult run_shell(const std::wstring& command, int timeout_ms)
{
    wchar_t comspec[MAX_PATH] = {};
    std::wstring shell = L"C:\\Windows\\System32\\cmd.exe";
    if (GetEnvironmentVariableW(L"COMSPEC", comspec, MAX_PATH) > 0)
        shell = comspec;
    return run_capture(shell, { L"/c", command }, timeout_ms, JobKind::Download);
}

} // namespace youtube_ytdlp_detail

using namespace youtube_ytdlp_detail;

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
