#include "platform/decoder.h"

#include <cwchar>
#include <cwctype>
#include <string>
#include <utility>

#include "platform/decoder_internal.h"
#include "platform/decoder_opus.h"
#include "platform/util.h"

namespace {

std::wstring extension_lower(const std::wstring& path)
{
    std::wstring name = file_name_of(path);
    size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size())
        return std::wstring();
    std::wstring ext = name.substr(dot + 1);
    for (wchar_t& c : ext) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return ext;
}

using Factory = std::unique_ptr<AudioDecoder> (*)();

std::unique_ptr<AudioDecoder> try_open(Factory factory, const std::wstring& path,
                                       std::wstring& error, const DecoderOpenInfo& info)
{
    std::unique_ptr<AudioDecoder> decoder = factory();
    if (decoder && decoder->open(path, error, info))
        return decoder;
    decoder.reset();
    return nullptr;
}

bool is_known_mf_ext(const std::wstring& ext)
{
    return ext == L"mp3" || ext == L"mp2" || ext == L"flac" || ext == L"aac" || ext == L"m4a" ||
           ext == L"mp4" || ext == L"m4b" || ext == L"wma";
}

std::wstring pick_error(const std::wstring& preferred, const std::wstring& secondary)
{
    if (!preferred.empty())
        return preferred;
    if (!secondary.empty())
        return secondary;
    return L"Failed to open file";
}

bool is_stream_url(const std::wstring& path)
{
    auto starts = [&path](const wchar_t* prefix) {
        const size_t n = wcslen(prefix);
        if (path.size() < n)
            return false;
        for (size_t i = 0; i < n; ++i) {
            if (std::towlower(path[i]) != prefix[i])
                return false;
        }
        return true;
    };
    return starts(L"http://") || starts(L"https://");
}

} // namespace

std::unique_ptr<AudioDecoder> open_audio_decoder(const std::wstring& path, std::wstring& error,
                                                 const DecoderOpenInfo& info)
{
    error.clear();
    if (path.empty()) {
        error = L"Failed to open file";
        return nullptr;
    }
    if (is_stream_url(path)) {
        // Direct YouTube media URLs decode through ffmpeg: its seek is a
        // process restart with -ss (fast ranged input seeking) and reads
        // never block the player worker on network stalls. Other streams
        // (radio) keep the Media Foundation HTTP source.
        const std::wstring lower = [&path] {
            std::wstring s = path;
            for (wchar_t& c : s)
                if (c >= L'A' && c <= L'Z')
                    c = static_cast<wchar_t>(c - L'A' + L'a');
            return s;
        }();
        const bool googlevideo = lower.find(L"googlevideo.com") != std::wstring::npos &&
                                 lower.find(L"googlevideo.com") <
                                     lower.find(L'/', lower.find(L"://") + 3);
        std::wstring e_mf;
        if (googlevideo) {
            std::wstring e_ff;
            if (auto d = try_open(make_ffmpeg_decoder, path, e_ff, info))
                return d;
            if (auto d = try_open(make_mf_decoder, path, e_mf, info))
                return d;
            error = pick_error(e_ff, e_mf);
            return nullptr;
        }
        // Media Foundation's HTTP source handles Icecast/Shoutcast direct
        // streams (MP3/AAC/AAC+) and sniffs the codec from the response.
        if (auto d = try_open(make_mf_decoder, path, e_mf, info))
            return d;
        error = pick_error(e_mf, std::wstring());
        return nullptr;
    }
    if (!file_exists(path)) {
        error = L"Failed to open file";
        return nullptr;
    }
    const std::wstring ext = extension_lower(path);

    if (ext == L"ogg" || ext == L"oga") {
        std::wstring e_vorbis, e_mf;
        if (auto d = try_open(make_vorbis_decoder, path, e_vorbis, info))
            return d;
        if (auto d = try_open(make_mf_decoder, path, e_mf, info))
            return d;
        error = pick_error(e_vorbis, e_mf);
        return nullptr;
    }
    if (ext == L"opus") {
        std::wstring e_opus, e_mf, e_ff;
        if (auto d = try_open(make_opus_decoder, path, e_opus, info))
            return d;
        if (auto d = try_open(make_mf_decoder, path, e_mf, info))
            return d;
        if (auto d = try_open(make_ffmpeg_decoder, path, e_ff, info))
            return d;
        error = pick_error(e_opus, pick_error(e_mf, e_ff));
        return nullptr;
    }
    if (ext == L"webm" || ext == L"mka") {
        // YouTube Opus 251 downloads use WebM; Media Foundation handles it
        // when Web Media Extensions are present, otherwise try ffmpeg.
        std::wstring e_mf, e_ff;
        if (auto d = try_open(make_mf_decoder, path, e_mf, info))
            return d;
        if (auto d = try_open(make_ffmpeg_decoder, path, e_ff, info))
            return d;
        error = pick_error(e_mf, e_ff);
        if (error.empty() || error == L"No decoder available")
            error = L"No decoder available for ." + ext;
        return nullptr;
    }
    if (ext == L"aif" || ext == L"aiff") {
        std::wstring e_aiff, e_mf;
        if (auto d = try_open(make_aiff_decoder, path, e_aiff, info))
            return d;
        if (auto d = try_open(make_mf_decoder, path, e_mf, info))
            return d;
        error = pick_error(e_aiff, e_mf);
        return nullptr;
    }
    if (ext == L"wav") {
        std::wstring e_mf, e_wav;
        if (auto d = try_open(make_mf_decoder, path, e_mf, info))
            return d;
        if (auto d = try_open(make_wav_decoder, path, e_wav, info))
            return d;
        error = pick_error(e_wav, e_mf);
        return nullptr;
    }

    // Everything else goes through Media Foundation first.
    std::wstring e_mf;
    if (auto d = try_open(make_mf_decoder, path, e_mf, info))
        return d;
    if (is_known_mf_ext(ext)) {
        error = pick_error(e_mf, std::wstring());
        return nullptr;
    }
    error = ext.empty() ? L"Unsupported format" : (L"No decoder available for ." + ext);
    return nullptr;
}
