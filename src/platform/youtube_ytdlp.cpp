#include "youtube_ytdlp.h"
#include "youtube_ytdlp_internal.h"

#include <cwchar>
#include <limits>
#include <string>
#include <vector>

#include "format.h"
#include "platform/action_log.h"
#include "platform/util.h"

using namespace youtube_ytdlp_detail;

std::wstring find_cached_youtube_file(const std::wstring& video_id)
{
    if (video_id.empty())
        return std::wstring();
    const std::wstring cache = youtube_cache_dir();
    if (cache.empty())
        return std::wstring();
    for (const wchar_t* ext : { L".m4a", L".mp4", L".webm" }) {
        const std::wstring path = join_path(cache, video_id + ext);
        if (file_exists(path))
            return path;
    }
    return std::wstring();
}

bool fetch_youtube_listing(const std::wstring& url, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out, std::wstring& error_out,
                           int playlist_limit)
{
    title_out.clear();
    entries_out.clear();
    error_out.clear();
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
    // remains the fallback for any direct failure.
    {
        const std::wstring token_in = continuation_io ? *continuation_io : std::wstring();
        std::vector<DirectHit> hits;
        std::wstring tok;
        std::wstring derr;
        if (direct_youtube_search(query, false, token_in, hits, tok, derr)) {
            for (const DirectHit& hit : hits)
                results_out.push_back(YouTubeEntry{ hit.id, hit.title, hit.channel,
                                                    hit.duration_sec });
            if (continuation_io)
                *continuation_io = tok;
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
        std::wstring tok;
        std::wstring derr;
        if (direct_youtube_search(query, true, token_in, hits, tok, derr)) {
            for (const DirectHit& hit : hits) {
                results_out.push_back(YouTubeSearchResult{
                    hit.id, hit.title, hit.channel,
                    L"https://www.youtube.com/playlist?list=" + hit.id });
            }
            if (continuation_io)
                *continuation_io = tok;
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
    auto build_args = [&]() {
        std::vector<std::wstring> args = base_args();
        args.push_back(L"--no-playlist");
        args.push_back(L"-f");
        args.push_back(L"bestaudio[ext=m4a]/bestaudio[ext=mp4]");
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
        error_out = youtube_error_from(res);
        if (file_out.empty() && res.exit_code == 0)
            error_out = L"YouTube: audio stream unavailable.";
        // SABR fallback for botgated egress / SABR-only media (403).
        const bool sabr_worthy = res.err.find(L"Sign in") != std::wstring::npos ||
                                 res.err.find(L"not a bot") != std::wstring::npos ||
                                 res.err.find(L"403") != std::wstring::npos;
        if (sabr_worthy) {
            std::wstring sabr_error;
            if (download_youtube_audio_sabr(video_id, file_out, sabr_error))
                return true;
        }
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
    auto build_args = [&]() {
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
        return args;
    };
    // On failure (e.g. botgate on the current egress IP) rotate through
    // the egress endpoints, one attempt each.
    EgressEndpoint used;
    const ProcessResult res = run_capture_rotating(
        exe, build_args, 25000, JobKind::Resolve,
        [](const ProcessResult& r) {
            std::wstring url;
            return r.started && !r.timed_out && r.exit_code == 0 &&
                   parse_youtube_stream_url(r.out, url);
        },
        &used);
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
