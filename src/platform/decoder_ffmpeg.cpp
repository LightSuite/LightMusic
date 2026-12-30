#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "platform/action_log.h"
#include "platform/egress_proxy.h"
#include "platform/decoder.h"
#include "platform/decoder_internal.h"
#include "platform/platform_internal.h"
#include "platform/util.h"
#include "youtube_ytdlp.h"

// Streaming decoder backed by an ffmpeg child process (pipe:1, raw f32le).
// Seek = kill + relaunch with -ss (fast on ranged HTTP sources). A reader
// thread pushes PCM into a bounded ring buffer; read() never blocks on the
// network: no data yet yields kDecodeStarved. The process runs in its own
// job object so cancel/close kills the whole tree synchronously.

namespace {

// Generation counter: superseding a play request bumps it; an open/reader
// that sees its captured generation change unwinds immediately.
std::atomic<uint64_t> g_abort_gen{0};

std::wstring quote_arg_ff(const std::wstring& arg)
{
    if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    for (wchar_t c : arg) {
        if (c == L'"')
            out += L"\\\"";
        else
            out += c;
    }
    out += L"\"";
    return out;
}

std::wstring find_ffmpeg()
{
    static std::wstring cached;
    static bool tried = false;
    if (tried)
        return cached;
    tried = true;
    const std::wstring beside = join_path(exe_dir(), L"ffmpeg.exe");
    if (file_exists(beside)) {
        cached = beside;
        return cached;
    }
    const std::wstring tools = youtube_tools_dir();
    if (!tools.empty()) {
        const std::wstring bundled = join_path(tools, L"ffmpeg.exe");
        if (file_exists(bundled)) {
            cached = bundled;
            return cached;
        }
    }
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH)
        cached.assign(buf, n);
    return cached;
}

// Runs one short-lived process with stderr captured to a temp file.
std::wstring run_probe_stderr(const std::wstring& exe, const std::vector<std::wstring>& args,
                              DWORD timeout_ms)
{
    wchar_t tmp[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, tmp))
        return std::wstring();
    static volatile LONG counter = 0;
    const LONG seq = InterlockedIncrement(&counter);
    wchar_t name[96];
    swprintf(name, 96, L"lmffmpeg-%lu-%ld.err", static_cast<unsigned long>(GetCurrentProcessId()),
             static_cast<long>(seq));
    const std::wstring err_path = join_path(std::wstring(tmp), name);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE h_err = CreateFileW(err_path.c_str(), GENERIC_WRITE | GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
    HANDLE h_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE h_out = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h_err == INVALID_HANDLE_VALUE || h_in == INVALID_HANDLE_VALUE ||
        h_out == INVALID_HANDLE_VALUE) {
        if (h_err != INVALID_HANDLE_VALUE)
            CloseHandle(h_err);
        if (h_in != INVALID_HANDLE_VALUE)
            CloseHandle(h_in);
        if (h_out != INVALID_HANDLE_VALUE)
            CloseHandle(h_out);
        return std::wstring();
    }
    std::wstring cmd = quote_arg_ff(exe);
    for (const std::wstring& a : args)
        cmd += L" " + quote_arg_ff(a);
    HANDLE inherit_handles[3] = { h_in, h_out, h_err };
    SIZE_T attr_size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::vector<BYTE> attr_buf(attr_size > 0 ? attr_size : 1);
    auto* attr_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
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
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    }
    const DWORD flags =
        CREATE_NO_WINDOW | CREATE_SUSPENDED | (attr_ok ? EXTENDED_STARTUPINFO_PRESENT : 0u);
    const BOOL ok = CreateProcessW(exe.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE, flags,
                                   nullptr, nullptr, &si.StartupInfo, &pi);
    if (attr_init)
        DeleteProcThreadAttributeList(attr_list);
    CloseHandle(h_in);
    CloseHandle(h_out);
    CloseHandle(h_err);
    std::wstring text;
    if (ok) {
        if (job)
            AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);
        if (WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_TIMEOUT && job)
            TerminateJobObject(job, 2);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        std::string bytes;
        // Small local read of the capture file (probe only).
        HANDLE f = CreateFileW(err_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            char buf[8192];
            DWORD got = 0;
            while (ReadFile(f, buf, sizeof(buf), &got, nullptr) && got > 0)
                bytes.append(buf, got);
            CloseHandle(f);
        }
        text = lm_utf8_to_wide(bytes);
    }
    if (job)
        CloseHandle(job);
    DeleteFileW(err_path.c_str());
    return text;
}

double parse_ffmpeg_duration(const std::wstring& text)
{
    const size_t pos = text.find(L"Duration:");
    if (pos == std::wstring::npos)
        return 0.0;
    long long h = 0;
    long long m = 0;
    double s = 0.0;
    if (swscanf(text.c_str() + pos, L"Duration: %lld:%lld:%lf", &h, &m, &s) == 3)
        return static_cast<double>(h) * 3600.0 + static_cast<double>(m) * 60.0 + s;
    return 0.0;
}

class FfmpegDecoder final : public AudioDecoder {
public:
    ~FfmpegDecoder() override { close(); }

    bool open(const std::wstring& path, std::wstring& error,
              const DecoderOpenInfo& info) override
    {
        close();
        error.clear();
        exe_ = find_ffmpeg();
        if (exe_.empty()) {
            error = L"ffmpeg not available";
            lm_log(L"ffmpeg", L"open FAIL ffmpeg not available");
            return false;
        }
        url_ = path;
        ua_ = info.user_agent;
        // Playback egress must match the resolving egress (googlevideo
        // binds URLs to that IP): explicit proxy, or our loopback proxy
        // bound to the session's source address.
        if (!info.proxy_url.empty()) {
            proxy_arg_ = info.proxy_url;
        } else if (!info.source_address.empty() && proxy_.start(info.source_address)) {
            proxy_arg_ = proxy_.url();
        }
        gen_ = g_abort_gen.load();
        // Duration comes from the resolver when available; probing with a
        // separate ffmpeg run is only the fallback.
        duration_ = info.duration_sec > 0.0 ? info.duration_sec : probe_duration(url_);
        if (g_abort_gen.load() != gen_) {
            error = L"Open superseded";
            lm_log(L"ffmpeg", L"open superseded before launch");
            return false;
        }
        if (!launch(0.0)) {
            error = L"Failed to start ffmpeg";
            lm_log(L"ffmpeg", L"open FAIL launch");
            return false;
        }
        // Wait for first PCM (bounded, abortable via generation bump).
        {
            std::unique_lock<std::mutex> lock(ring_mutex_);
            ring_cv_.wait_for(lock, std::chrono::seconds(15), [this]() {
                return ring_count_ > 0 || producer_done_ ||
                       g_abort_gen.load() != gen_;
            });
        }
        if (g_abort_gen.load() != gen_) {
            error = L"Open superseded";
            lm_log(L"ffmpeg", L"open superseded during first-pcm wait");
            close();
            return false;
        }
        bool empty = false;
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(ring_mutex_);
            empty = ring_count_ == 0;
            done = producer_done_;
        }
        if (empty) {
            // close() joins the reader and takes ring_mutex_: never call it locked.
            std::string bytes;
            lm_read_file_bytes(err_path_, bytes); // before close() deletes it
            std::wstring detail = lm_utf8_to_wide(bytes);
            if (detail.size() > 200)
                detail = detail.substr(detail.size() - 200);
            error = done ? L"Stream unavailable" : L"Stream timed out";
            if (!detail.empty())
                error += L": " + detail;
            lm_log(L"ffmpeg", L"open FAIL " + error);
            close();
            return false;
        }
        fmt_ = DecodedFormat{ 48000, 2, duration_ };
        lm_log(L"ffmpeg", L"open ok egress=" +
                              (proxy_arg_.empty()
                                   ? std::wstring(L"direct")
                                   : (!info.proxy_url.empty() ? L"proxy" : L"local-bind ")) +
                              (!info.source_address.empty() ? info.source_address : std::wstring()));
        return true;
    }

    DecodedFormat format() const override { return fmt_; }

    int read(float* out, uint32_t max_frames) override
    {
        if (!out || max_frames == 0)
            return 0;
        std::lock_guard<std::mutex> lock(ring_mutex_);
        if (g_abort_gen.load() != gen_)
            // Superseded by a newer open/stop: not a decode failure. Report
            // starved so the player unwinds via its stop/new-play handling
            // instead of publishing a spurious "Failed to decode audio"
            // while the next track is still opening.
            return kDecodeStarved;
        const size_t want_bytes = static_cast<size_t>(max_frames) * 8; // 2ch f32
        const size_t avail = std::min(ring_count_, want_bytes);
        if (avail < 8) { // less than one whole frame buffered
            if (producer_done_)
                return exit_ok_ ? 0 : -1;
            return kDecodeStarved;
        }
        const size_t frames = avail / 8;
        const size_t bytes = frames * 8;
        copy_out(reinterpret_cast<uint8_t*>(out), bytes);
        ring_count_ -= bytes;
        ring_cv_.notify_all();
        return static_cast<int>(frames);
    }

    bool seek(double seconds) override
    {
        if (exe_.empty() || url_.empty())
            return false;
        if (!(seconds >= 0.0))
            seconds = 0.0;
        std::lock_guard<std::mutex> life(lock_mutex_);
        stop_process();
        {
            std::lock_guard<std::mutex> lock(ring_mutex_);
            ring_clear();
            producer_done_ = false;
            exit_ok_ = true;
        }
        gen_ = g_abort_gen.load();
        return launch(seconds);
    }

    void close() override
    {
        std::lock_guard<std::mutex> life(lock_mutex_);
        stop_process();
        {
            std::lock_guard<std::mutex> lock(ring_mutex_);
            ring_clear();
            producer_done_ = false;
            exit_ok_ = true;
        }
        fmt_ = DecodedFormat{};
        proxy_.stop();
        proxy_arg_.clear();
    }

private:
    static constexpr size_t kRingBytes = 2u << 20; // 2 MiB ≈ 5 s at 48 k stereo f32

    double probe_duration(const std::wstring& url)
    {
        std::vector<std::wstring> args = { L"-i", url };
        if (!proxy_arg_.empty())
            args.insert(args.begin(), { L"-http_proxy", proxy_arg_ });
        if (!ua_.empty())
            args.insert(args.begin(), { L"-user_agent", ua_ });
        const std::wstring text = run_probe_stderr(exe_, args, 10000);
        return parse_ffmpeg_duration(text);
    }

    void ring_clear()
    {
        head_ = tail_ = ring_count_ = 0;
    }

    void copy_out(uint8_t* dst, size_t bytes)
    {
        const size_t first = std::min(bytes, ring_.size() - head_);
        std::memcpy(dst, ring_.data() + head_, first);
        if (bytes > first)
            std::memcpy(dst + first, ring_.data(), bytes - first);
        head_ = (head_ + bytes) % ring_.size();
    }

    // Caller holds ring_mutex_.
    void copy_in(const uint8_t* src, size_t bytes)
    {
        const size_t first = std::min(bytes, ring_.size() - tail_);
        std::memcpy(ring_.data() + tail_, src, first);
        if (bytes > first)
            std::memcpy(ring_.data(), src + first, bytes - first);
        tail_ = (tail_ + bytes) % ring_.size();
        ring_count_ += bytes;
    }

    bool launch(double start_sec)
    {
        stop_process();
        reader_abort_.store(false);
        {
            std::lock_guard<std::mutex> lock(ring_mutex_);
            ring_clear();
            producer_done_ = false;
            exit_ok_ = true;
        }
        ring_.assign(kRingBytes, 0);

        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        HANDLE read_pipe = nullptr;
        HANDLE write_pipe = nullptr;
        if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0))
            return false;
        // Parent read end must not be inherited by the child.
        SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

        wchar_t tmp[MAX_PATH] = {};
        if (!GetTempPathW(MAX_PATH, tmp)) {
            CloseHandle(read_pipe);
            CloseHandle(write_pipe);
            return false;
        }
        static volatile LONG counter = 0;
        const LONG seq = InterlockedIncrement(&counter);
        wchar_t name[96];
        swprintf(name, 96, L"lmffmpeg-%lu-%ld.err",
                 static_cast<unsigned long>(GetCurrentProcessId()), static_cast<long>(seq));
        const std::wstring err_path = join_path(std::wstring(tmp), name);
        HANDLE h_err = CreateFileW(err_path.c_str(), GENERIC_WRITE | GENERIC_READ,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr);
        HANDLE h_in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h_err == INVALID_HANDLE_VALUE || h_in == INVALID_HANDLE_VALUE) {
            if (h_err != INVALID_HANDLE_VALUE)
                CloseHandle(h_err);
            if (h_in != INVALID_HANDLE_VALUE)
                CloseHandle(h_in);
            CloseHandle(read_pipe);
            CloseHandle(write_pipe);
            DeleteFileW(err_path.c_str());
            return false;
        }
        err_path_ = err_path;

        wchar_t start_buf[64];
        swprintf(start_buf, 64, L"%.3f", start_sec);
        std::wstring cmd = quote_arg_ff(exe_);
        std::vector<std::wstring> args = {
            L"-nostdin", L"-v", L"error", L"-ss", start_buf, L"-i", url_, L"-vn",
            L"-f", L"f32le", L"-ar", L"48000", L"-ac", L"2", L"pipe:1"
        };
        if (!proxy_arg_.empty()) // input option: must precede -i
            args.insert(args.begin(), { L"-http_proxy", proxy_arg_ });
        if (!ua_.empty()) // input option: must precede -i
            args.insert(args.begin(), { L"-user_agent", ua_ });
        for (const std::wstring& a : args)
            cmd += L" " + quote_arg_ff(a);

        HANDLE inherit_handles[3] = { h_in, write_pipe, h_err };
        SIZE_T attr_size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
        std::vector<BYTE> attr_buf(attr_size > 0 ? attr_size : 1);
        auto* attr_list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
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
        si.StartupInfo.hStdOutput = write_pipe;
        si.StartupInfo.hStdError = h_err;
        if (attr_ok)
            si.lpAttributeList = attr_list;
        job_ = CreateJobObjectW(nullptr, nullptr);
        if (job_) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &info, sizeof(info));
        }
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> cmd_buf(cmd.begin(), cmd.end());
        cmd_buf.push_back(L'\0');
        const DWORD flags =
            CREATE_NO_WINDOW | CREATE_SUSPENDED | (attr_ok ? EXTENDED_STARTUPINFO_PRESENT : 0u);
        const BOOL ok = CreateProcessW(exe_.c_str(), cmd_buf.data(), nullptr, nullptr, TRUE,
                                       flags, nullptr, nullptr, &si.StartupInfo, &pi);
        if (attr_init)
            DeleteProcThreadAttributeList(attr_list);
        CloseHandle(h_in);
        CloseHandle(write_pipe);
        CloseHandle(h_err);
        if (!ok) {
            CloseHandle(read_pipe);
            if (job_) {
                CloseHandle(job_);
                job_ = nullptr;
            }
            return false;
        }
        if (job_)
            AssignProcessToJobObject(job_, pi.hProcess);
        ResumeThread(pi.hThread);
        pi_ = pi;
        read_pipe_ = read_pipe;
        reader_ = std::thread([this]() { reader_loop(); });
        return true;
    }

    void stop_process()
    {
        // Wake the reader first: it may be waiting for ring space that only
        // the (busy seeking) worker would free — joining it otherwise deadlocks.
        reader_abort_.store(true);
        ring_cv_.notify_all();
        if (job_) {
            TerminateJobObject(job_, 1);
        } else if (pi_.hProcess) {
            TerminateProcess(pi_.hProcess, 1);
        }
        if (reader_.joinable())
            reader_.join(); // pipe closes when the process dies
        if (pi_.hProcess) {
            WaitForSingleObject(pi_.hProcess, 2000);
            CloseHandle(pi_.hProcess);
            pi_.hProcess = nullptr;
        }
        if (pi_.hThread) {
            CloseHandle(pi_.hThread);
            pi_.hThread = nullptr;
        }
        if (job_) {
            CloseHandle(job_);
            job_ = nullptr;
        }
        if (read_pipe_) {
            CloseHandle(read_pipe_);
            read_pipe_ = nullptr;
        }
        if (!err_path_.empty()) {
            DeleteFileW(err_path_.c_str());
            err_path_.clear();
        }
    }

    void reader_loop()
    {
        uint8_t chunk[65536];
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(read_pipe_, chunk, sizeof(chunk), &got, nullptr) || got == 0)
                break;
            std::unique_lock<std::mutex> lock(ring_mutex_);
            while (ring_count_ + got > kRingBytes) {
                if (reader_abort_.load() || g_abort_gen.load() != gen_)
                    return;
                ring_cv_.wait_for(lock, std::chrono::milliseconds(50));
            }
            copy_in(chunk, got);
            ring_cv_.notify_all();
        }
        DWORD code = 1;
        if (pi_.hProcess)
            WaitForSingleObject(pi_.hProcess, 2000);
        if (pi_.hProcess && GetExitCodeProcess(pi_.hProcess, &code) &&
            code == STILL_ACTIVE)
            code = 1;
        std::lock_guard<std::mutex> lock(ring_mutex_);
        exit_ok_ = code == 0;
        producer_done_ = true;
        ring_cv_.notify_all();
    }

    std::mutex lock_mutex_; // serializes launch/seek/close (worker thread)
    std::mutex ring_mutex_;
    std::condition_variable ring_cv_;
    std::vector<uint8_t> ring_;
    size_t head_ = 0;
    size_t tail_ = 0;
    size_t ring_count_ = 0;
    bool producer_done_ = false;
    bool exit_ok_ = true;

    PROCESS_INFORMATION pi_{};
    HANDLE job_ = nullptr;
    HANDLE read_pipe_ = nullptr;
    std::thread reader_;
    std::atomic<bool> reader_abort_{false};
    std::wstring err_path_;

    std::wstring exe_;
    std::wstring url_;
    std::wstring ua_; // User-Agent for this open's URL (from the resolver)
    LocalEgressProxy proxy_; // loopback egress pinning (see class comment)
    std::wstring proxy_arg_; // -http_proxy value for ffmpeg, empty = direct
    double duration_ = 0.0;
    DecodedFormat fmt_{};
    uint64_t gen_ = 0;
};

} // namespace

std::wstring ffmpeg_executable_path()
{
    return find_ffmpeg();
}

void abort_pending_audio_opens()
{
    g_abort_gen.fetch_add(1);
}

std::unique_ptr<AudioDecoder> make_ffmpeg_decoder()
{
    return std::make_unique<FfmpegDecoder>();
}
