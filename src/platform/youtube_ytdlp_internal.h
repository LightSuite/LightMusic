#pragma once

// Internal contract shared by the youtube_ytdlp translation units. Not part
// of the public platform headers.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "youtube_ytdlp.h"

namespace youtube_ytdlp_detail {

// yt-dlp jobs: one cancellable process per kind. Starting a new job of the
// same kind cancels the previous one (its process tree is terminated via
// its per-process job object); different kinds run independently. No
// thread ever waits on a mutex held by a long yt-dlp run.
enum class JobKind { Resolve, SearchSongs, SearchPlaylists, Listing, Download };

struct ProcessResult {
    bool started = false;
    bool timed_out = false;
    bool cancelled = false;
    int exit_code = -1;
    std::wstring out;
    std::wstring err;
};

// Per-app egress rotation, no system/network changes and no extra
// software required: endpoints are this machine's own source addresses
// (LAN IPv4 first — behind NAT it egresses via the public IPv4, whose
// reputation often differs from the IPv6 prefix — then global IPv6),
// plus optional proxies from proxies.txt in the youtube folder (one
// proxy URL per line, '#' comments allowed). Only this app's yt-dlp
// traffic uses them (--source-address / --proxy per invocation).
struct EgressEndpoint {
    bool is_proxy = false;
    std::wstring value; // proxy URL, or local source IP literal
};

// ---- Direct Innertube search (fast path) ----
// One HTTPS POST to the WEB client's search endpoint replaces the
// yt-dlp process spawn (~0.7 s vs ~3 s), and continuation tokens page
// through results without refetching prefixes. Any failure (botgate,
// parse) falls back to the yt-dlp rotating path.
struct DirectHit {
    std::wstring id;
    std::wstring title;
    std::wstring channel;
    double duration_sec = 0.0;
};

// ---- Process layer (youtube_ytdlp_process.cpp) ----
std::wstring log_first_line(const std::wstring& text);
std::wstring find_in_path(const wchar_t* exe_name);
std::wstring youtube_error_from(const ProcessResult& res);
using BuildArgsFn = std::function<std::vector<std::wstring>()>;
using IsOkFn = std::function<bool(const ProcessResult&)>;
ProcessResult run_capture_rotating(const std::wstring& exe, const BuildArgsFn& build_args,
                                   int timeout_ms, JobKind kind, const IsOkFn& is_ok,
                                   EgressEndpoint* used_out = nullptr);
std::vector<std::wstring> base_args();
ProcessResult run_shell(const std::wstring& command, int timeout_ms);

// ---- Network/tools layer (youtube_ytdlp_net.cpp) ----
std::wstring ensure_ytdlp(std::wstring& error);
bool winhttp_download(const std::wstring& url, const std::wstring& dest, std::wstring& error,
                      unsigned long long min_bytes = 1024ull * 1024ull);
bool winhttp_post_text(const wchar_t* host, const wchar_t* path, const std::string& body,
                       const std::wstring& proxy_url, std::string& response,
                       std::wstring& error);
std::vector<EgressEndpoint> load_endpoints();
EgressEndpoint current_endpoint(const std::vector<EgressEndpoint>& endpoints);
size_t egress_index_load();
void egress_index_advance();
std::string json_escape_utf8(const std::string& s);
double parse_length_text(const std::wstring& text);

// ---- Direct Innertube layer (youtube_ytdlp_direct.cpp) ----
bool direct_youtube_search(const std::wstring& query, bool playlists,
                           const std::wstring& token_in, std::vector<DirectHit>& hits,
                           std::wstring& token_out, std::wstring& error_out);

// ---- SABR fallback layer (youtube_ytdlp_sabr.cpp) ----
std::wstring sabr_exe_path();
std::vector<std::wstring> sabr_base_args();
bool ensure_sabr_stack(std::wstring& error_out);
bool download_youtube_audio_sabr(const std::wstring& video_id, std::wstring& file_out,
                                 std::wstring& error_out);

} // namespace youtube_ytdlp_detail
