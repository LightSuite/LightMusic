#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

// Shared WinHTTP primitives. Per-callsite user agent, timeouts, headers, caps
// and proxy/redirect policy live in options so callers keep exact behavior.
namespace http_client {

struct Timeouts {
    int resolve_ms = 0;
    int connect_ms = 0;
    int send_ms = 0;
    int receive_ms = 0;
};

struct Session {
    HINTERNET handle = nullptr;
    Session() = default;
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Session(Session&& other) noexcept;
    Session& operator=(Session&&) = delete;
    explicit operator bool() const { return handle != nullptr; }
};

struct SessionOptions {
    const wchar_t* user_agent = nullptr;
    Timeouts timeouts{};
    const wchar_t* named_proxy = nullptr; // when set, NAMED_PROXY only
    bool follow_redirects = true;
};
Session open_session(const SessionOptions& options);

bool query_status(HINTERNET request, DWORD& status);

struct UrlParts {
    std::wstring host;
    std::wstring target;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    bool secure = true;
};
// https_only rejects HTTP. prepend_slash inserts '/' when relative; otherwise
// the target must already start with '/'.
bool parse_url(const std::wstring& url, bool https_only, bool prepend_slash, UrlParts& out);

struct GetOptions {
    const wchar_t* user_agent = nullptr;
    Timeouts timeouts{};
    const wchar_t* named_proxy = nullptr;
    bool follow_redirects = true;
    const wchar_t* headers = nullptr; // complete header block with CRLF lines
    size_t max_bytes = 0;             // 0 disables the cap
    size_t buffer_size = 16 * 1024;
};

struct GetTrace {
    bool session_opened = false;
    bool request_opened = false;
    bool sent = false;
    bool received_response = false;
    DWORD open_error = 0;
    DWORD send_error = 0;
    DWORD status = 0;
    bool max_bytes_exceeded = false;
};

// Returns true on HTTP 200 body (partial after read failure keeps true, legacy
// read-loop semantics); max_bytes overflow returns false.
bool http_get(const std::wstring& host, const std::wstring& target, int port, bool secure,
              const GetOptions& options, std::string& body, GetTrace* trace = nullptr);
bool http_get(const std::wstring& host, const std::wstring& target, int port, bool secure,
              const GetOptions& options, std::vector<uint8_t>& body, GetTrace* trace = nullptr);
bool http_post(const std::wstring& host, const std::wstring& target, int port, bool secure,
               const GetOptions& options, const std::string& body, std::string& response,
               GetTrace* trace = nullptr);

struct StreamInfo {
    DWORD status = 0;
    uint64_t content_length = 0;
};
using StreamBegin = std::function<bool(const StreamInfo& info)>;
using StreamChunk = std::function<bool(const char* data, size_t size, uint64_t received)>;
// on_begin runs after HTTP 200 headers; returning false from a callback aborts
// with ok=false.
bool http_get_stream(const std::wstring& host, const std::wstring& target, int port, bool secure,
                     const GetOptions& options, const StreamBegin& on_begin,
                     const StreamChunk& on_chunk, uint64_t& received_out,
                     GetTrace* trace = nullptr);

} // namespace http_client
