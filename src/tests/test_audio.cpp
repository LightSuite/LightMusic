#include "test_util.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "decoder_internal.h"
#include "platform/decoder.h"
#include "platform/player.h"
#include "platform/util.h"
#include "scan.h"

namespace {

const double kPi = 3.14159265358979323846;

void put16(std::vector<uint8_t>& out, uint16_t v, bool big_endian)
{
    if (big_endian) {
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    } else {
        out.push_back(static_cast<uint8_t>(v & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    }
}

void put32(std::vector<uint8_t>& out, uint32_t v, bool big_endian)
{
    if (big_endian) {
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    } else {
        out.push_back(static_cast<uint8_t>(v & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }
}

void put_bytes(std::vector<uint8_t>& out, const char* s, size_t n)
{
    for (size_t i = 0; i < n; ++i)
        out.push_back(static_cast<uint8_t>(s[i]));
}

void put_extended80(std::vector<uint8_t>& out, double value)
{
    if (!(value > 0.0)) {
        for (int i = 0; i < 10; ++i)
            out.push_back(0);
        return;
    }
    int exp = 0;
    double m = std::frexp(value, &exp); // value = m * 2^exp, m in [0.5, 1)
    long double scaled = static_cast<long double>(m) * 18446744073709551616.0L; // 2^64
    uint64_t mant = static_cast<uint64_t>(scaled);
    int e = exp - 1 + 16383;
    out.push_back(static_cast<uint8_t>((e >> 8) & 0x7F));
    out.push_back(static_cast<uint8_t>(e & 0xFF));
    for (int i = 0; i < 8; ++i)
        out.push_back(static_cast<uint8_t>((mant >> (56 - 8 * i)) & 0xFF));
}

bool write_bytes(const std::wstring& path, const std::vector<uint8_t>& data)
{
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f)
        return false;
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

std::vector<int16_t> make_pcm(uint32_t frames, uint32_t rate, uint32_t channels)
{
    std::vector<int16_t> pcm(static_cast<size_t>(frames) * channels);
    for (uint32_t i = 0; i < frames; ++i) {
        double t = static_cast<double>(i) / static_cast<double>(rate);
        for (uint32_t c = 0; c < channels; ++c) {
            double freq = (c == 0) ? 440.0 : 660.0;
            double amp = (c == 0) ? 0.5 : 0.25;
            double s = std::sin(2.0 * kPi * freq * t) * amp;
            pcm[static_cast<size_t>(i) * channels + c] = static_cast<int16_t>(std::lrint(s * 32767.0));
        }
    }
    return pcm;
}

bool write_wav16(const std::wstring& path, uint32_t rate, uint32_t channels, const std::vector<int16_t>& pcm)
{
    std::vector<uint8_t> out;
    const uint32_t data_bytes = static_cast<uint32_t>(pcm.size() * 2);
    put_bytes(out, "RIFF", 4);
    put32(out, 36 + data_bytes, false);
    put_bytes(out, "WAVE", 4);
    put_bytes(out, "fmt ", 4);
    put32(out, 16, false);
    put16(out, 1, false); // PCM
    put16(out, static_cast<uint16_t>(channels), false);
    put32(out, rate, false);
    put32(out, rate * channels * 2, false);
    put16(out, static_cast<uint16_t>(channels * 2), false);
    put16(out, 16, false);
    put_bytes(out, "data", 4);
    put32(out, data_bytes, false);
    for (int16_t sample : pcm)
        put16(out, static_cast<uint16_t>(sample), false);
    return write_bytes(path, out);
}

bool write_aiff16(const std::wstring& path, uint32_t rate, uint32_t channels, const std::vector<int16_t>& pcm)
{
    std::vector<uint8_t> out;
    const uint32_t frames = channels ? static_cast<uint32_t>(pcm.size() / channels) : 0;
    const uint32_t data_bytes = static_cast<uint32_t>(pcm.size() * 2);
    put_bytes(out, "FORM", 4);
    put32(out, static_cast<uint32_t>(4 + (8 + 18) + (8 + 8 + data_bytes)), true);
    put_bytes(out, "AIFF", 4);
    put_bytes(out, "COMM", 4);
    put32(out, 18, true);
    put16(out, static_cast<uint16_t>(channels), true);
    put32(out, frames, true);
    put16(out, 16, true);
    put_extended80(out, static_cast<double>(rate));
    put_bytes(out, "SSND", 4);
    put32(out, 8 + data_bytes, true);
    put32(out, 0, true); // offset
    put32(out, 0, true); // block size
    for (int16_t sample : pcm)
        put16(out, static_cast<uint16_t>(sample), true);
    return write_bytes(path, out);
}

bool write_aifc_sowt16(const std::wstring& path, uint32_t rate, uint32_t channels, const std::vector<int16_t>& pcm)
{
    std::vector<uint8_t> out;
    const uint32_t frames = channels ? static_cast<uint32_t>(pcm.size() / channels) : 0;
    const uint32_t data_bytes = static_cast<uint32_t>(pcm.size() * 2);
    // COMM carries compression type + empty pstring name (one zero byte).
    const uint32_t comm_size = 18 + 4 + 1 + 1; // padded to even
    put_bytes(out, "FORM", 4);
    put32(out, static_cast<uint32_t>(4 + (8 + comm_size) + (8 + 8 + data_bytes)), true);
    put_bytes(out, "AIFC", 4);
    put_bytes(out, "COMM", 4);
    put32(out, comm_size, true);
    put16(out, static_cast<uint16_t>(channels), true);
    put32(out, frames, true);
    put16(out, 16, true);
    put_extended80(out, static_cast<double>(rate));
    put_bytes(out, "sowt", 4);
    out.push_back(0); // empty compression name pstring (length byte)
    out.push_back(0); // padding to even chunk size
    put_bytes(out, "SSND", 4);
    put32(out, 8 + data_bytes, true);
    put32(out, 0, true);
    put32(out, 0, true);
    for (int16_t sample : pcm)
        put16(out, static_cast<uint16_t>(sample), false); // little-endian samples
    return write_bytes(path, out);
}

// Tiny 0.5 s stereo 48 kHz Ogg Opus tone (440 Hz, 24 kbps CBR, with
// title/artist tags), generated once with ffmpeg and embedded so the test
// stays deterministic and offline.
const char* const kOpusToneBase64 =
    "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";

std::vector<uint8_t> base64_decode(const char* text)
{
    auto value_of = [](char c) -> int {
        if (c >= 'A' && c <= 'Z')
            return c - 'A';
        if (c >= 'a' && c <= 'z')
            return c - 'a' + 26;
        if (c >= '0' && c <= '9')
            return c - '0' + 52;
        if (c == '+')
            return 62;
        if (c == '/')
            return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for (const char* p = text; *p; ++p) {
        const int v = value_of(*p);
        if (v < 0)
            continue;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

void delete_quiet(const std::wstring& path)
{
    DeleteFileW(path.c_str());
}

} // namespace

void run_audio_tests()
{
    HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool co_ok = SUCCEEDED(co_hr);

    wchar_t temp_buf[MAX_PATH] = {};
    DWORD temp_len = GetTempPathW(MAX_PATH, temp_buf);
    std::wstring base = temp_len > 0 ? std::wstring(temp_buf, temp_len) : L".";
    wchar_t leaf[96];
    swprintf(leaf, 96, L"LightMusicAudioTest_%lu_%llu", static_cast<unsigned long>(GetCurrentProcessId()),
             static_cast<unsigned long long>(qpc_now_ms()));
    std::wstring dir = join_path(base, leaf);
    ensure_dir(dir);

    const std::wstring wav_path = join_path(dir, L"tone16.wav");
    const std::wstring aiff_path = join_path(dir, L"tone16.aiff");
    const std::wstring aifc_path = join_path(dir, L"tone16_sowt.aif");
    const std::wstring opus_path = join_path(dir, L"tone.opus");
    const std::wstring opus_unicode_path = join_path(dir, L"tono_\u00FC.opus");
    const std::wstring bad_ogg = join_path(dir, L"broken.ogg");
    const std::wstring bad_opus = join_path(dir, L"broken.opus");
    const std::wstring bad_wav = join_path(dir, L"broken.wav");
    const std::wstring fake_ext = join_path(dir, L"fake.xyz");
    const std::wstring missing_mp3 = join_path(dir, L"missing_track.mp3");
    const std::wstring missing_ogg = join_path(dir, L"missing_track.ogg");
    const std::wstring missing_opus = join_path(dir, L"missing_track.opus");

    const uint32_t kRate = 44100;
    const uint32_t kFrames = 22050; // 0.5 s
    std::vector<int16_t> pcm = make_pcm(kFrames, kRate, 2);
    CHECK(write_wav16(wav_path, kRate, 2, pcm));
    CHECK(write_aiff16(aiff_path, kRate, 2, pcm));
    {
        std::vector<int16_t> mono = make_pcm(800, 8000, 1);
        CHECK(write_aifc_sowt16(aifc_path, 8000, 1, mono));
    }
    {
        const std::vector<uint8_t> opus_bytes = base64_decode(kOpusToneBase64);
        CHECK(write_bytes(opus_path, opus_bytes));
        CHECK(write_bytes(opus_unicode_path, opus_bytes));
        std::vector<uint8_t> junk;
        put_bytes(junk, "OggS-not-a-real-vorbis-stream", 29);
        CHECK(write_bytes(bad_ogg, junk));
        CHECK(write_bytes(bad_opus, junk));
        std::vector<uint8_t> bad_riff;
        put_bytes(bad_riff, "RIFF", 4);
        put32(bad_riff, 20, false);
        put_bytes(bad_riff, "WAVEjunkjunkjunk", 16);
        CHECK(write_bytes(bad_wav, bad_riff));
        std::vector<uint8_t> fake;
        put_bytes(fake, "this is not audio", 17);
        CHECK(write_bytes(fake_ext, fake));
    }

    // --- WAV through open_audio_decoder (Media Foundation first) ---
    {
        std::wstring err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(wav_path, err);
        CHECK(dec != nullptr);
        if (dec) {
            DecodedFormat fmt = dec->format();
            CHECK_EQ(fmt.sample_rate, 44100u);
            CHECK_EQ(fmt.channels, 2u);
            CHECK(std::fabs(fmt.duration_sec - 0.5) < 0.05);

            std::vector<float> buf(2 * 1024);
            int got = dec->read(buf.data(), 1024);
            CHECK_EQ(got, 1024);
            CHECK(std::fabs(buf[0] - static_cast<float>(pcm[0]) / 32768.0f) < 2e-3f);
            CHECK(std::fabs(buf[1] - static_cast<float>(pcm[1]) / 32768.0f) < 2e-3f);

            CHECK(dec->seek(0.25));
            uint32_t total = 0;
            int r = 0;
            while ((r = dec->read(buf.data(), 1024)) > 0)
                total += static_cast<uint32_t>(r);
            CHECK_EQ(r, 0);
            CHECK(total >= 11020 && total <= 11030); // 0.25 s = 11025 frames
            CHECK_EQ(dec->read(buf.data(), 1024), 0);

            CHECK(dec->seek(0.0));
            CHECK_EQ(dec->read(buf.data(), 16), 16);
            CHECK(std::fabs(buf[0] - static_cast<float>(pcm[0]) / 32768.0f) < 2e-3f);
        }
    }

    // Media Foundation is released when the last decoder closes and must
    // start cleanly again on the next open (pause-suspend / next track).
    {
        std::wstring err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(wav_path, err);
        CHECK(dec != nullptr);
        if (dec) {
            std::vector<float> buf(2 * 1024);
            CHECK_EQ(dec->read(buf.data(), 1024), 1024);
            CHECK(std::fabs(buf[0] - static_cast<float>(pcm[0]) / 32768.0f) < 2e-3f);
            dec->close();
        }
    }

    // --- WAV fallback decoder directly ---
    {
        std::wstring err;
        std::unique_ptr<AudioDecoder> dec = make_wav_decoder();
        CHECK(dec->open(wav_path, err, {}));
        DecodedFormat fmt = dec->format();
        CHECK_EQ(fmt.sample_rate, 44100u);
        CHECK_EQ(fmt.channels, 2u);
        CHECK(std::fabs(fmt.duration_sec - 0.5) < 1e-6);

        std::vector<float> buf(2 * 2048);
        CHECK_EQ(dec->read(buf.data(), 1024), 1024);
        CHECK(std::fabs(buf[0] - static_cast<float>(pcm[0]) / 32768.0f) < 1e-6f);
        CHECK(std::fabs(buf[1] - static_cast<float>(pcm[1]) / 32768.0f) < 1e-6f);

        CHECK(dec->seek(0.25));
        CHECK_EQ(dec->read(buf.data(), 100), 100);
        size_t idx = static_cast<size_t>(kFrames / 2) * 2; // frame 11025 at 44.1 kHz
        CHECK(std::fabs(buf[0] - static_cast<float>(pcm[idx]) / 32768.0f) < 1e-6f);
        uint32_t total = 100;
        int r = 0;
        while ((r = dec->read(buf.data(), 1024)) > 0)
            total += static_cast<uint32_t>(r);
        CHECK_EQ(r, 0);
        CHECK_EQ(total, 11025u);

        // 8-bit and out-of-range seeks stay in bounds.
        CHECK(dec->seek(-5.0));
        CHECK_EQ(dec->read(buf.data(), 8), 8);
        CHECK(dec->seek(100.0));
        CHECK_EQ(dec->read(buf.data(), 8), 0);
    }

    // --- AIFF 16-bit big-endian PCM ---
    {
        std::wstring err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(aiff_path, err);
        CHECK(dec != nullptr);
        if (dec) {
            DecodedFormat fmt = dec->format();
            CHECK_EQ(fmt.sample_rate, 44100u);
            CHECK_EQ(fmt.channels, 2u);
            CHECK(std::fabs(fmt.duration_sec - 0.5) < 1e-6);

            std::vector<float> buf(2 * 1024);
            CHECK_EQ(dec->read(buf.data(), 512), 512);
            CHECK(std::fabs(buf[0] - static_cast<float>(pcm[0]) / 32768.0f) < 1e-6f);
            CHECK(std::fabs(buf[1] - static_cast<float>(pcm[1]) / 32768.0f) < 1e-6f);

            CHECK(dec->seek(0.25));
            uint32_t total = 0;
            int r = 0;
            while ((r = dec->read(buf.data(), 1024)) > 0)
                total += static_cast<uint32_t>(r);
            CHECK_EQ(r, 0);
            CHECK_EQ(total, 11025u);
            CHECK_EQ(dec->read(buf.data(), 8), 0);

            CHECK(dec->seek(0.0));
            CHECK_EQ(dec->read(buf.data(), 8), 8);
            CHECK(std::fabs(buf[2] - static_cast<float>(pcm[2]) / 32768.0f) < 1e-6f);
        }
    }

    // --- AIFF-C sowt (little-endian PCM, mono 8 kHz) ---
    {
        std::wstring err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(aifc_path, err);
        CHECK(dec != nullptr);
        if (dec) {
            DecodedFormat fmt = dec->format();
            CHECK_EQ(fmt.sample_rate, 8000u);
            CHECK_EQ(fmt.channels, 1u);
            CHECK(std::fabs(fmt.duration_sec - 0.1) < 1e-6);
            std::vector<float> buf(256);
            CHECK_EQ(dec->read(buf.data(), 256), 256);
            std::vector<int16_t> mono = make_pcm(800, 8000, 1);
            CHECK(std::fabs(buf[0] - static_cast<float>(mono[0]) / 32768.0f) < 1e-6f);
            CHECK(std::fabs(buf[100] - static_cast<float>(mono[100]) / 32768.0f) < 1e-6f);
            CHECK(dec->seek(0.05));
            uint32_t total = 0;
            int r = 0;
            while ((r = dec->read(buf.data(), 256)) > 0)
                total += static_cast<uint32_t>(r);
            CHECK_EQ(r, 0);
            CHECK(total >= 399 && total <= 401);
        }
    }

    // --- Ogg Opus via vendored libopusfile / libopus / libogg ---
    {
        CHECK(is_supported_audio_ext(L"opus"));
        CHECK(is_supported_audio_ext(L"OPUS"));
        std::wstring err;
        std::unique_ptr<AudioDecoder> dec = open_audio_decoder(opus_path, err);
        CHECK(dec != nullptr);
        if (dec) {
            const DecodedFormat fmt = dec->format();
            CHECK_EQ(fmt.sample_rate, 48000u);
            CHECK_EQ(fmt.channels, 2u);
            CHECK(fmt.duration_sec > 0.4 && fmt.duration_sec < 0.6);

            std::vector<float> buf(2 * 4096);
            const int first = dec->read(buf.data(), 1024);
            CHECK(first > 0 && first <= 1024);
            bool sane = first > 0;
            for (int i = 0; sane && i < first * 2; ++i)
                sane = std::isfinite(buf[i]) && std::fabs(buf[i]) <= 1.5f;
            CHECK(sane);
            uint32_t total = first > 0 ? static_cast<uint32_t>(first) : 0;
            int r = 0;
            while ((r = dec->read(buf.data(), 4096)) > 0)
                total += static_cast<uint32_t>(r);
            CHECK_EQ(r, 0);
            const uint32_t expected_total =
                static_cast<uint32_t>(std::lround(fmt.duration_sec * 48000.0));
            CHECK(total >= expected_total - 2 && total <= expected_total + 2);
            CHECK_EQ(dec->read(buf.data(), 64), 0);

            CHECK(dec->seek(0.25));
            uint32_t tail = 0;
            while ((r = dec->read(buf.data(), 4096)) > 0)
                tail += static_cast<uint32_t>(r);
            CHECK_EQ(r, 0);
            const uint32_t expected_tail =
                static_cast<uint32_t>(std::lround((fmt.duration_sec - 0.25) * 48000.0));
            CHECK(tail >= expected_tail - 2 && tail <= expected_tail + 2);

            CHECK(dec->seek(-5.0));
            CHECK(dec->read(buf.data(), 16) > 0);
            CHECK(dec->seek(100.0));
            while ((r = dec->read(buf.data(), 4096)) > 0) {
            }
            CHECK_EQ(r, 0);
        }

        // Unicode path through the wide-path callbacks.
        err.clear();
        std::unique_ptr<AudioDecoder> uni = open_audio_decoder(opus_unicode_path, err);
        CHECK(uni != nullptr);
        if (uni)
            CHECK_EQ(uni->format().sample_rate, 48000u);
    }

    // --- Failure paths ---
    {
        std::wstring err;
        CHECK(open_audio_decoder(missing_mp3, err) == nullptr);
        CHECK(!err.empty());

        err.clear();
        CHECK(open_audio_decoder(missing_ogg, err) == nullptr);
        CHECK(!err.empty());

        err.clear();
        CHECK(open_audio_decoder(L"", err) == nullptr);
        CHECK(!err.empty());

        // Corrupt OGG: stb wrapper fails gracefully and the fallbacks do not crash.
        err.clear();
        CHECK(open_audio_decoder(bad_ogg, err) == nullptr);
        CHECK(!err.empty());

        char verr[128] = {};
        int vr = 0, vc = 0;
        double vd = 0.0;
        void* vh = lmVorbisOpen(bad_ogg.c_str(), &vr, &vc, &vd, verr, static_cast<int>(sizeof(verr)));
        CHECK(vh == nullptr);
        CHECK(verr[0] != '\0');
        CHECK(lmVorbisRead(nullptr, nullptr, 16) < 0);
        CHECK_EQ(lmVorbisSeek(nullptr, 1.0), 0);
        lmVorbisClose(nullptr);

        // Corrupt Opus: libopusfile rejects it cleanly.
        err.clear();
        CHECK(open_audio_decoder(bad_opus, err) == nullptr);
        CHECK(!err.empty());

        err.clear();
        CHECK(open_audio_decoder(missing_opus, err) == nullptr);
        CHECK(!err.empty());

        // Corrupt WAV: both MF and the PCM fallback reject it.
        err.clear();
        CHECK(open_audio_decoder(bad_wav, err) == nullptr);
        CHECK(!err.empty());
        {
            std::unique_ptr<AudioDecoder> w = make_wav_decoder();
            std::wstring werr;
            CHECK(!w->open(bad_wav, werr, {}));
            CHECK(!werr.empty());
        }

        // Unsupported extension.
        err.clear();
        CHECK(open_audio_decoder(fake_ext, err) == nullptr);
        CHECK(err.find(L"xyz") != std::wstring::npos);
    }

    // --- Player lifecycle without requiring an audio device ---
    {
        Player player;
        CHECK(!player.active());
        CHECK(!player.take_track_finished());

        std::wstring perr;
        CHECK(!player.play_file(missing_mp3, perr));
        CHECK(!perr.empty());
        PlayerInfo info = player.info();
        CHECK(info.state == PlayerState::Stopped);
        CHECK(info.error == perr);
        CHECK(!player.take_track_finished());

        // Async open reports completion exactly once.
        player.play_file_async(missing_mp3);
        bool async_done = false;
        std::wstring async_path;
        std::wstring async_err;
        bool async_ok = true;
        for (int i = 0; i < 500 && !async_done; ++i) {
            async_done = player.take_async_play_result(async_path, async_ok, async_err);
            if (!async_done)
                Sleep(10);
        }
        CHECK(async_done);
        CHECK(async_path == missing_mp3);
        CHECK(!async_ok);
        CHECK(!async_err.empty());
        CHECK(!player.take_async_play_result(async_path, async_ok, async_err));

        player.set_volume(0.35f);
        CHECK(std::fabs(player.volume() - 0.35f) < 1e-4f);
        player.set_volume(2.0f);
        CHECK(std::fabs(player.volume() - 1.0f) < 1e-4f);
        player.set_volume(-1.0f);
        CHECK(std::fabs(player.volume()) < 1e-4f);

        player.pause();
        player.resume();
        CHECK(!player.seek(1.0));
        player.set_next_file(missing_ogg);
        player.set_next_file(L"");
        player.stop();
        CHECK(!player.active());
    }

    // --- Cleanup ---
    delete_quiet(wav_path);
    delete_quiet(aiff_path);
    delete_quiet(aifc_path);
    delete_quiet(opus_path);
    delete_quiet(opus_unicode_path);
    delete_quiet(bad_ogg);
    delete_quiet(bad_opus);
    delete_quiet(bad_wav);
    delete_quiet(fake_ext);
    RemoveDirectoryW(dir.c_str());

    if (co_ok)
        CoUninitialize();
}
