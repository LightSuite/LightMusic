#include "platform/http_client.h"

#include <cwchar>
#include <utility>
#include <vector>

namespace http_client {

namespace {

struct RequestHandles {
    HINTERNET session = nullptr;
    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;

    RequestHandles() = default;
    RequestHandles(const RequestHandles&) = delete;
    RequestHandles& operator=(const RequestHandles&) = delete;
    ~RequestHandles()
    {
        if (request) WinHttpCloseHandle(request);
        if (connect) WinHttpCloseHandle(connect);
        if (session) WinHttpCloseHandle(session);
    }
};

void open_request(const GetOptions& options, const wchar_t* method, const std::wstring& host,
                  const std::wstring& target, int port, bool secure, RequestHandles& out,
                  GetTrace* trace)
{
    SessionOptions so{options.user_agent, options.timeouts, options.named_proxy,
                      options.follow_redirects};
    Session session = open_session(so);
    out.session = session.handle;
    session.handle = nullptr;
    if (out.session) {
        out.connect = WinHttpConnect(out.session, host.c_str(), static_cast<INTERNET_PORT>(port), 0);
        out.request = out.connect
                          ? WinHttpOpenRequest(out.connect, method, target.c_str(), nullptr,
                                               WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                               secure ? WINHTTP_FLAG_SECURE : 0)
                          : nullptr;
    }
    trace->session_opened = out.session != nullptr;
    trace->request_opened = out.request != nullptr;
    if (out.session && !out.request) trace->open_error = GetLastError();
}

bool send_and_receive(RequestHandles& handles, const wchar_t* headers, bool with_body,
                      const std::string* body, GetTrace* trace)
{
    const DWORD header_len = headers ? static_cast<DWORD>(wcslen(headers)) : 0;
    const wchar_t* header_ptr = headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS;
    const DWORD body_len = with_body ? static_cast<DWORD>(body->size()) : 0;
    const BOOL sent = WinHttpSendRequest(handles.request, header_ptr, header_len,
                                         with_body ? const_cast<char*>(body->data())
                                                   : WINHTTP_NO_REQUEST_DATA,
                                         body_len, body_len, 0);
    if (!sent) {
        trace->sent = false;
        trace->send_error = GetLastError();
        return false;
    }
    trace->sent = true;
    if (!WinHttpReceiveResponse(handles.request, nullptr)) return false;
    trace->received_response = true;
    return true;
}

template <typename OnChunk>
bool read_body(HINTERNET request, const GetOptions& options, GetTrace* trace, uint64_t& received,
               OnChunk on_chunk)
{
    std::vector<char> buffer(options.buffer_size > 0 ? options.buffer_size : 16 * 1024);
    DWORD got = 0;
    received = 0;
    while (WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &got) &&
           got > 0) {
        if (options.max_bytes > 0 && received + got > options.max_bytes) {
            trace->max_bytes_exceeded = true;
            return false;
        }
        received += got;
        if (!on_chunk(buffer.data(), static_cast<size_t>(got), received)) return false;
    }
    return true;
}

bool begin_request(const wchar_t* method, bool with_body, const std::string* body,
                   const std::wstring& host, const std::wstring& target, int port, bool secure,
                   const GetOptions& options, GetTrace*& trace, GetTrace& local, RequestHandles& h)
{
    if (!trace) trace = &local;
    *trace = GetTrace{};
    open_request(options, method, host, target, port, secure, h, trace);
    if (!h.request) return false;
    if (!send_and_receive(h, options.headers, with_body, body, trace)) return false;
    query_status(h.request, trace->status);
    return trace->status == 200;
}

template <typename Append>
bool request_impl(const wchar_t* method, bool with_body, const std::string* body,
                  const std::wstring& host, const std::wstring& target, int port, bool secure,
                  const GetOptions& options, GetTrace* trace, Append append)
{
    GetTrace local;
    RequestHandles handles;
    if (!begin_request(method, with_body, body, host, target, port, secure, options, trace, local,
                       handles))
        return false;
    uint64_t received = 0;
    return read_body(handles.request, options, trace, received,
                     [&append](const char* data, size_t size, uint64_t) {
                         append(data, size);
                         return true;
                     });
}

} // namespace

Session::~Session()
{
    if (handle)
        WinHttpCloseHandle(handle);
}

Session::Session(Session&& other) noexcept : handle(other.handle)
{
    other.handle = nullptr;
}

Session open_session(const SessionOptions& options)
{
    Session session;
    if (options.named_proxy) {
        session.handle = WinHttpOpen(options.user_agent, WINHTTP_ACCESS_TYPE_NAMED_PROXY,
                                     options.named_proxy, WINHTTP_NO_PROXY_BYPASS, 0);
    } else {
        session.handle = WinHttpOpen(options.user_agent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session.handle) {
            session.handle = WinHttpOpen(options.user_agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        }
    }
    if (!session.handle)
        return session;
    if (options.follow_redirects) {
        DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(session.handle, WINHTTP_OPTION_REDIRECT_POLICY, &redirect,
                         sizeof(redirect));
    }
    WinHttpSetTimeouts(session.handle, options.timeouts.resolve_ms, options.timeouts.connect_ms,
                       options.timeouts.send_ms, options.timeouts.receive_ms);
    return session;
}

bool query_status(HINTERNET request, DWORD& status)
{
    status = 0;
    DWORD status_size = sizeof(status);
    return WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                               WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                               WINHTTP_NO_HEADER_INDEX) != FALSE;
}

bool parse_url(const std::wstring& url, bool https_only, bool prepend_slash, UrlParts& out)
{
    out = UrlParts{};
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t scheme[16] = {};
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    wchar_t extra[2048] = {};
    parts.lpszScheme = scheme;
    parts.dwSchemeLength = _countof(scheme);
    parts.lpszHostName = host;
    parts.dwHostNameLength = _countof(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = _countof(path);
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = _countof(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts))
        return false;
    const bool https = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (https_only) {
        if (!https || parts.dwHostNameLength == 0)
            return false;
    } else if ((parts.nScheme != INTERNET_SCHEME_HTTP && !https) || parts.dwHostNameLength == 0) {
        return false;
    }
    out.host.assign(host, parts.dwHostNameLength);
    out.target.assign(path, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength > 0)
        out.target.append(extra, parts.dwExtraInfoLength);
    if (prepend_slash) {
        if (out.target.empty() || out.target[0] != L'/')
            out.target.insert(out.target.begin(), L'/');
    } else if (out.target.empty() || out.target[0] != L'/') {
        return false;
    }
    out.port = parts.nPort;
    out.secure = https;
    return true;
}

bool http_get(const std::wstring& host, const std::wstring& target, int port, bool secure,
              const GetOptions& options, std::string& body, GetTrace* trace)
{
    return request_impl(L"GET", false, nullptr, host, target, port, secure, options, trace,
                        [&body](const char* data, size_t size) { body.append(data, size); });
}

bool http_get(const std::wstring& host, const std::wstring& target, int port, bool secure,
              const GetOptions& options, std::vector<uint8_t>& body, GetTrace* trace)
{
    return request_impl(L"GET", false, nullptr, host, target, port, secure, options, trace,
                        [&body](const char* data, size_t size) {
                            body.insert(body.end(), data, data + size);
                        });
}

bool http_post(const std::wstring& host, const std::wstring& target, int port, bool secure,
               const GetOptions& options, const std::string& body, std::string& response,
               GetTrace* trace)
{
    return request_impl(L"POST", true, &body, host, target, port, secure, options, trace,
                        [&response](const char* data, size_t size) {
                            response.append(data, size);
                        });
}

bool http_get_stream(const std::wstring& host, const std::wstring& target, int port, bool secure,
                     const GetOptions& options, const StreamBegin& on_begin,
                     const StreamChunk& on_chunk, uint64_t& received_out, GetTrace* trace)
{
    received_out = 0;
    GetTrace local_trace;
    if (!trace)
        trace = &local_trace;
    *trace = GetTrace{};
    RequestHandles handles;
    open_request(options, L"GET", host, target, port, secure, handles, trace);
    if (!handles.request)
        return false;
    if (!send_and_receive(handles, options.headers, false, nullptr, trace))
        return false;
    query_status(handles.request, trace->status);
    if (trace->status != 200)
        return false;
    DWORD content_len = 0;
    DWORD len_size = sizeof(content_len);
    if (!WinHttpQueryHeaders(handles.request,
                             WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &content_len, &len_size,
                             WINHTTP_NO_HEADER_INDEX))
        content_len = 0;
    StreamInfo info;
    info.status = trace->status;
    info.content_length = content_len;
    if (on_begin && !on_begin(info))
        return false;
    return read_body(handles.request, options, trace, received_out,
                     [&on_chunk](const char* data, size_t size, uint64_t received) {
                         return !on_chunk || on_chunk(data, size, received);
                     });
}

} // namespace http_client
