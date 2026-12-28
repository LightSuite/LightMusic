#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#include <cwctype>
#include <filesystem>
#include <limits>
#include <mutex>
#include <string>
#include <vector>

#include "youtube_ytdlp_internal.h"
#include "format.h"
#include "platform/action_log.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

namespace youtube_ytdlp_detail {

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
        ProcessResult r = run_shell(L"tar -xf \"" + zip + L"\" -C \"" + extract + L"\"", 120000);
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
        r = run_shell(L"cd /d \"" + server +
                          L"\" && npm ci --no-audit --no-fund && npm run build && npm prune "
                          L"--omit=dev",
                      900000);
        std::filesystem::remove_all(extract, ec);
        DeleteFileW(zip.c_str());
        if (!r.started || r.exit_code != 0 || !file_exists(cli_js)) {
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
    args.push_back(L"--extractor-args");
    args.push_back(L"youtube:player-client=web,web_creator,mweb");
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

} // namespace youtube_ytdlp_detail
