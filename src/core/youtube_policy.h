#pragma once

// Pure YouTube network/resolution policy shared by the platform layer and
// tests: InnerTube search/player request shapes, live client-context cache,
// anonymous visionOS player response parsing, typed error classification,
// per-video/source refusal memory, yt-dlp flag/refresh policy and next-track
// prefetch decisions. No Win32/network calls live here.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

inline constexpr uint64_t kYtClientContextTtlSec = 12ull * 3600ull;
inline constexpr const wchar_t* kYtDefaultWebClientVersion = L"2.20261226.00.00";
inline constexpr const wchar_t* kYtMusicDefaultWebClientVersion = L"1.20261006.10.00";
inline constexpr const wchar_t* kVisionosClientName = L"VISIONOS";
inline constexpr const wchar_t* kVisionosClientVersion = L"1.02";
inline constexpr const wchar_t* kVisionosUserAgent =
    L"com.google.visionos.youtube/1.02 (RealityDevice17,1; U; CPU visionOS 26.5 like Mac OS X)";
inline constexpr int kYtWebClientId = 1;
inline constexpr int kYtMusicWebClientId = 67;
inline constexpr int kYtVisionosClientId = 101;
inline constexpr const wchar_t* kYtDlpPlayerClients = L"default,web_safari";
inline constexpr const wchar_t* kYtDlpAltPlayerClients = L"web_safari,tv";
inline constexpr uint64_t kYtDlpMaxAgeSec = 7ull * 24ull * 3600ull;

// ---- InnerTube search -------------------------------------------------
// YouTube Music (WEB_REMIX) filters: songs and playlists, matching
// music.youtube.com search tabs.
std::wstring youtube_search_params(bool playlists);
std::string build_innertube_search_body(const std::wstring& query, bool playlists,
                                        const std::wstring& continuation,
                                        const std::wstring& client_version,
                                        const std::wstring& visitor_data);
// YouTube Music song radio ("RDAMVM<videoId>") next request.
std::string build_innertube_radio_body(const std::wstring& video_id,
                                       const std::wstring& client_version,
                                       const std::wstring& visitor_data);
// YouTube Music watch-next request for one video (seed metadata/year).
std::string build_innertube_music_video_body(const std::wstring& video_id,
                                             const std::wstring& client_version,
                                             const std::wstring& visitor_data);
std::string build_innertube_player_body(const std::wstring& video_id,
                                        const std::wstring& client_version,
                                        const std::wstring& visitor_data);
// Header block (CRLF-terminated lines) for an InnerTube POST.
std::wstring build_innertube_headers(const std::wstring& client_version,
                                     const std::wstring& visitor_data, int client_id);

// Scrapes INNERTUBE_CLIENT_VERSION + VISITOR_DATA from a YouTube/YT Music
// HTML page. Returns true when both were found and look sane.
bool parse_ytcfg_from_html(const std::wstring& html, std::wstring& client_version_out,
                           std::wstring& visitor_data_out);

// Disk cache format for the scraped context (LF lines, ASCII/UTF-8):
//   LMYTCLIENT 1
//   <fetched_epoch_sec>
//   <client_version>
//   <visitor_data>
std::string serialize_yt_client_context(const std::wstring& client_version,
                                        const std::wstring& visitor_data, uint64_t fetched_at);
bool parse_yt_client_context(const std::string& text, uint64_t now_sec, uint64_t ttl_sec,
                             std::wstring& client_version_out, std::wstring& visitor_data_out,
                             uint64_t& fetched_at_out);

// ---- Typed YouTube errors ---------------------------------------------
enum class YoutubeErrorKind {
    None,
    BotCheck,     // connection/IP refusal ("Sign in to confirm you're not a bot")
    NeedsAccount, // age-restricted / Premium / members-only / plain LOGIN_REQUIRED
    NotAvailable, // permanent: removed/private/deleted/copyright
    Network,      // connection/timeout/DNS/5xx/all-routes-cooling
    Cipher,       // signature/PO-token/ciphered URL we cannot solve natively
    Cancelled,    // superseded job or user cancel
    Other,
};

YoutubeErrorKind classify_youtube_error(const std::wstring& text);
// True only for failures that are evidence against the egress route itself.
bool youtube_error_blames_egress(YoutubeErrorKind kind);
// Clear, stable user-facing text for a raw error (already-prefixed or raw).
std::wstring youtube_error_user_message(const std::wstring& raw_error,
                                        YoutubeErrorKind* kind_out = nullptr);

// ---- Anonymous visionOS player response ------------------------------
struct YoutubeStreamChoice {
    bool ok = false;
    std::wstring url;
    std::wstring itag;
    std::wstring mime_type;
    double duration_sec = 0.0;
    bool has_cipher_only = false;
    YoutubeErrorKind error_kind = YoutubeErrorKind::Other;
    std::wstring status; // playabilityStatus.status
    std::wstring reason; // playabilityStatus.reason
    bool has_playability_status = false;
};

// Parses a visionOS /player JSON response and picks the best plain audio URL
// (itag 251 Opus first, then 140 AAC, then any other plain audio format).
// Ciphered-only formats never succeed (yt-dlp fallback stays in charge).
bool parse_youtube_player_response(const std::wstring& json, YoutubeStreamChoice& out);

// ---- Per-video/source refusal memory ----------------------------------
enum class YoutubeSource { VisionOs = 0, YtDlp = 1, Sabr = 2 };
const wchar_t* youtube_source_name(YoutubeSource source);
// Cooldown before retrying a refused (video, source) pair; 0 = do not remember.
uint64_t youtube_refusal_cooldown_sec(YoutubeErrorKind kind);

class YoutubeRefusalMemory {
public:
    void mark_refused(const std::wstring& video_id, YoutubeSource source,
                      YoutubeErrorKind kind, uint64_t now_sec);
    bool is_cooling(const std::wstring& video_id, YoutubeSource source, uint64_t now_sec) const;
    YoutubeErrorKind last_kind(const std::wstring& video_id, YoutubeSource source,
                               uint64_t now_sec) const;
    void clear_video(const std::wstring& video_id);
    void prune(uint64_t now_sec);
    void clear();
    size_t size() const { return entries_.size(); }

private:
    struct Entry {
        std::wstring key; // "<video_id>|<source>"
        uint64_t until = 0;
        YoutubeErrorKind kind = YoutubeErrorKind::Other;
    };
    std::vector<Entry> entries_;
};

// ---- yt-dlp audio format / cache / retry policy -----------------------
// Cache file extensions searched for a downloaded video id, preferred first.
const std::vector<std::wstring>& youtube_cache_extensions();
// Format selectors prefer Opus (251) then AAC (140), then any best audio.
// Progressive streaming always prefers Opus (FFmpeg decodes WebM/Opus);
// cache downloads only request Opus when the local Ogg Opus remux path is
// available, otherwise they keep the safe AAC/m4a fallback.
std::wstring youtube_ytdlp_resolve_format_selector();
std::wstring youtube_ytdlp_download_format_selector(bool opus_cache_safe);
std::vector<std::wstring> youtube_ytdlp_download_extra_args(
    bool opus_cache_safe, const std::wstring& ffmpeg_location);

// ---- visionOS / yt-dlp refusal retry policy ---------------------------
// True when a native visionOS failure is bot-check/refusal-like and should
// get one fresh-visitor retry on another egress route before yt-dlp.
bool youtube_visionos_should_retry(YoutubeErrorKind kind,
                                   const std::wstring& playability_status);
// True when the native path ended in a bot-check/egress refusal.
bool youtube_native_botcheck_refusal(YoutubeErrorKind kind);
// True when the yt-dlp fallback should retry once with the alternative
// player-client set after its first failure.
bool youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind native_kind,
                                            YoutubeErrorKind first_kind, bool cancelled);

// ---- yt-dlp hygiene ---------------------------------------------------
std::vector<std::wstring> youtube_ytdlp_extractor_args(const std::wstring& player_clients);
// available_runtimes in priority order subset of {"node","deno","quickjs"};
// returns repeated `--js-runtimes <name>` pairs.
std::vector<std::wstring> youtube_js_runtime_args(
    const std::vector<std::wstring>& available_runtimes);
bool ytdlp_needs_refresh(uint64_t mtime_sec, uint64_t now_sec);
bool verify_sha256_in_sums(const std::wstring& sums_text, const std::wstring& file_name,
                           const std::wstring& actual_hex);

// ---- Next-track prefetch ----------------------------------------------
struct YoutubePrefetchInput {
    bool radio_active = false;
    bool player_playing = false; // strictly Playing (not paused/stopped)
    bool current_is_youtube = false;
    bool has_next = false;
    bool next_is_youtube = false;
    bool repeat_one = false;
    std::wstring current_id;
    std::wstring next_id;
    bool next_cached = false;
    bool next_resolve_inflight = false;
    bool next_resolve_attempted = false; // already prefetched this next id
    bool any_download_active = false;    // single cache-download job busy
    bool current_settled = true;         // current open finished (not pending)
};

struct YoutubePrefetchDecision {
    bool resolve_stream = false;
    bool start_download = false;
    std::wstring video_id;
};

YoutubePrefetchDecision decide_youtube_next_prefetch(const YoutubePrefetchInput& in);
