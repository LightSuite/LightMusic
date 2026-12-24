#include "platform/decoder.h"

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

std::unique_ptr<AudioDecoder> try_open(Factory factory, const std::wstring& path, std::wstring& error)
{
    std::unique_ptr<AudioDecoder> decoder = factory();
    if (decoder && decoder->open(path, error))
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

} // namespace

std::unique_ptr<AudioDecoder> open_audio_decoder(const std::wstring& path, std::wstring& error)
{
    error.clear();
    if (path.empty() || !file_exists(path)) {
        error = L"Failed to open file";
        return nullptr;
    }
    const std::wstring ext = extension_lower(path);

    if (ext == L"ogg" || ext == L"oga") {
        std::wstring e_vorbis, e_mf;
        if (auto d = try_open(make_vorbis_decoder, path, e_vorbis))
            return d;
        if (auto d = try_open(make_mf_decoder, path, e_mf))
            return d;
        error = pick_error(e_vorbis, e_mf);
        return nullptr;
    }
    if (ext == L"opus") {
        std::wstring e_opus, e_mf;
        if (auto d = try_open(make_opus_decoder, path, e_opus))
            return d;
        if (auto d = try_open(make_mf_decoder, path, e_mf))
            return d;
        error = pick_error(e_opus, e_mf);
        return nullptr;
    }
    if (ext == L"aif" || ext == L"aiff") {
        std::wstring e_aiff, e_mf;
        if (auto d = try_open(make_aiff_decoder, path, e_aiff))
            return d;
        if (auto d = try_open(make_mf_decoder, path, e_mf))
            return d;
        error = pick_error(e_aiff, e_mf);
        return nullptr;
    }
    if (ext == L"wav") {
        std::wstring e_mf, e_wav;
        if (auto d = try_open(make_mf_decoder, path, e_mf))
            return d;
        if (auto d = try_open(make_wav_decoder, path, e_wav))
            return d;
        error = pick_error(e_wav, e_mf);
        return nullptr;
    }

    // Everything else goes through Media Foundation first.
    std::wstring e_mf;
    if (auto d = try_open(make_mf_decoder, path, e_mf))
        return d;
    if (is_known_mf_ext(ext)) {
        error = pick_error(e_mf, std::wstring());
        return nullptr;
    }
    error = ext.empty() ? L"Unsupported format" : (L"No decoder available for ." + ext);
    return nullptr;
}
