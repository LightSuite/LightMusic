#pragma once

#include <atomic>
#include <cstring>
#include <string>
#include <thread>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

// Loopback egress proxy: forwards HTTP proxy requests (CONNECT tunnels
// and absolute-URI GETs) to their targets, optionally binding each
// upstream socket to a chosen local source address. Used to pin
// playback/search egress to the IP a stream URL was resolved for
// (googlevideo binds URLs to the resolving IP). App-local only.

// Loopback HTTP CONNECT proxy owned by one decoder open. ffmpeg's http
// input has no source-bind option in this build, and googlevideo binds
// stream URLs to the resolving IP, so playback egress is pinned by
// routing ffmpeg through this proxy, which binds each upstream socket
// to the session's source address. App-local only; nothing system-wide.
class LocalEgressProxy {
public:
    LocalEgressProxy() = default;
    ~LocalEgressProxy() { stop(); }
    LocalEgressProxy(const LocalEgressProxy&) = delete;
    LocalEgressProxy& operator=(const LocalEgressProxy&) = delete;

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
            // No recv/send timeouts: with ring-buffer backpressure the
            // upstream can legitimately idle while ffmpeg is paused on a
            // full pipe; a 15 s timeout killed the tunnel mid-song and
            // ffmpeg saw a clean EOF ("track finished" early).
            if (connect(sock, ai->ai_addr, static_cast<int>(ai->ai_addrlen)) == 0) {
                // Absorb bursts so decoder backpressure pauses upstream
                // reads as rarely and as briefly as possible.
                DWORD buf_size = 1u << 20;
                setsockopt(sock, SOL_SOCKET, SO_RCVBUF,
                           reinterpret_cast<const char*>(&buf_size), sizeof(buf_size));
                setsockopt(sock, SOL_SOCKET, SO_SNDBUF,
                           reinterpret_cast<const char*>(&buf_size), sizeof(buf_size));
                break;
            }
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
        DWORD buf_size = 1u << 20;
        setsockopt(client, SOL_SOCKET, SO_RCVBUF,
                   reinterpret_cast<const char*>(&buf_size), sizeof(buf_size));
        setsockopt(client, SOL_SOCKET, SO_SNDBUF,
                   reinterpret_cast<const char*>(&buf_size), sizeof(buf_size));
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
