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

// Loopback HTTP CONNECT proxy owned by one decoder open. ffmpeg's http
// input has no source-bind option in this build, and googlevideo binds
// stream URLs to the resolving IP, so playback egress is pinned by
// routing ffmpeg through this proxy, which binds each upstream socket
// to the session's source address. App-local only; nothing system-wide.
class LocalEgressProxy {
public:
    bool start(const std::wstring& source_ip)
    {
        stop();
        source_ip_ = source_ip;
        static std::once_flag wsa_once;
        std::call_once(wsa_once, []() {
            WSADATA data{};
            WSAStartup(MAKEWORD(2, 2), &data);
        });
        listen_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_ == INVALID_SOCKET)
            return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (bind(listen_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
            listen(listen_, 16) != 0) {
            closesocket(listen_);
            listen_ = INVALID_SOCKET;
            return false;
        }
        sockaddr_in bound{};
        int len = sizeof(bound);
        if (getsockname(listen_, reinterpret_cast<sockaddr*>(&bound), &len) != 0) {
            closesocket(listen_);
            listen_ = INVALID_SOCKET;
            return false;
        }
        wchar_t buf[64];
        swprintf(buf, 64, L"http://127.0.0.1:%u", ntohs(bound.sin_port));
        url_ = buf;
        stop_.store(false);
        thread_ = std::thread([this]() { accept_loop(); });
        return true;
    }

    void stop()
    {
        stop_.store(true);
        if (listen_ != INVALID_SOCKET) {
            shutdown(listen_, SD_BOTH);
            closesocket(listen_);
            listen_ = INVALID_SOCKET;
        }
        if (thread_.joinable())
            thread_.join();
        url_.clear();
    }

    const std::wstring& url() const { return url_; }

private:
    static void pump(SOCKET from, SOCKET to)
    {
        char buf[65536];
        for (;;) {
            const int got = recv(from, buf, sizeof(buf), 0);
            if (got <= 0)
                break;
            int sent = 0;
            while (sent < got) {
                const int n = send(to, buf + sent, got - sent, 0);
                if (n <= 0) {
                    shutdown(to, SD_BOTH);
                    return;
                }
                sent += n;
            }
        }
        shutdown(to, SD_BOTH);
    }

    SOCKET dial(const std::string& host, const std::string& port)
    {
        addrinfo hints{};
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_family = AF_UNSPEC;
        addrinfo* res = nullptr;
        if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0)
            return INVALID_SOCKET;
        SOCKET sock = INVALID_SOCKET;
        for (addrinfo* ai = res; ai; ai = ai->ai_next) {
            sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (sock == INVALID_SOCKET)
                continue;
            if (!source_ip_.empty() && bind_to_source(sock, ai->ai_family) != 0) {
                closesocket(sock);
                sock = INVALID_SOCKET;
                continue;
            }
            DWORD timeout_ms = 15000;
            setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO,
                       reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO,
                       reinterpret_cast<const char*>(&timeout_ms), sizeof(timeout_ms));
            if (connect(sock, ai->ai_addr, static_cast<int>(ai->ai_addrlen)) == 0)
                break;
            closesocket(sock);
            sock = INVALID_SOCKET;
        }
        freeaddrinfo(res);
        return sock;
    }

    int bind_to_source(SOCKET sock, int family)
    {
        // Narrow conversions: source_ip_ is an IP literal from the
        // endpoint list (ASCII digits/colons), safe to pass as ANSI.
        const std::string ip(source_ip_.begin(), source_ip_.end());
        if (family == AF_INET) {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            if (InetPtonA(AF_INET, ip.c_str(), &addr.sin_addr) != 1)
                return -1;
            return bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        }
        if (family == AF_INET6) {
            sockaddr_in6 addr{};
            addr.sin6_family = AF_INET6;
            if (InetPtonA(AF_INET6, ip.c_str(), &addr.sin6_addr) != 1)
                return -1;
            return bind(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        }
        return -1;
    }

    void handle(SOCKET client)
    {
        std::string req;
        char buf[4096];
        while (req.find("\r\n\r\n") == std::string::npos && req.size() < 65536) {
            const int got = recv(client, buf, sizeof(buf), 0);
            if (got <= 0) {
                closesocket(client);
                return;
            }
            req.append(buf, static_cast<size_t>(got));
        }
        const size_t line_end = req.find("\r\n");
        const std::string line = req.substr(0, line_end);
        const size_t sp1 = line.find(' ');
        const size_t sp2 = line.rfind(' ');
        const std::string method = line.substr(0, sp1);
        const std::string target =
            sp1 == std::string::npos ? std::string() : line.substr(sp1 + 1, sp2 - sp1 - 1);

        std::string host;
        std::string port;
        std::string forward_head = req;
        bool connect_tunnel = false;
        if (method == "CONNECT") {
            const size_t colon = target.rfind(':');
            host = target.substr(0, colon);
            port = target.substr(colon + 1);
            connect_tunnel = true;
        } else if (target.rfind("http://", 0) == 0) {
            const size_t host_begin = 7;
            const size_t slash = target.find('/', host_begin);
            const std::string authority =
                target.substr(host_begin, slash == std::string::npos
                                               ? std::string::npos
                                               : slash - host_begin);
            const size_t colon = authority.rfind(':');
            host = colon == std::string::npos ? authority : authority.substr(0, colon);
            port = colon == std::string::npos ? "80" : authority.substr(colon + 1);
            const std::string path =
                slash == std::string::npos ? "/" : target.substr(slash);
            forward_head = method + " " + path + " " +
                           (sp2 == std::string::npos ? std::string() : line.substr(sp2 + 1)) +
                           req.substr(line_end);
        } else {
            closesocket(client);
            return;
        }

        SOCKET upstream = dial(host, port);
        if (upstream == INVALID_SOCKET) {
            const char* bad = "HTTP/1.1 502 Bad Gateway\r\n\r\n";
            send(client, bad, static_cast<int>(std::strlen(bad)), 0);
            closesocket(client);
            return;
        }
        if (connect_tunnel) {
            const char* ok = "HTTP/1.1 200 Connection Established\r\n\r\n";
            send(client, ok, static_cast<int>(std::strlen(ok)), 0);
        } else {
            send(upstream, forward_head.data(), static_cast<int>(forward_head.size()), 0);
        }
        std::thread([client, upstream]() { pump(client, upstream); }).detach();
        pump(upstream, client);
        closesocket(upstream);
        closesocket(client);
    }

    void accept_loop()
    {
        while (!stop_.load()) {
            SOCKET client = accept(listen_, nullptr, nullptr);
            if (client == INVALID_SOCKET)
                break;
            std::thread([this, client]() { handle(client); }).detach();
        }
    }

    SOCKET listen_ = INVALID_SOCKET;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::wstring source_ip_;
    std::wstring url_;
};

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

void abort_pending_audio_opens()
{
    g_abort_gen.fetch_add(1);
}

std::unique_ptr<AudioDecoder> make_ffmpeg_decoder()
{
    return std::make_unique<FfmpegDecoder>();
}
