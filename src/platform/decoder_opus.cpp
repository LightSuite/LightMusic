#include "platform/decoder_opus.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include <opusfile.h>

#include "platform/decoder_internal.h"

namespace {

constexpr double kOpusRate = 48000.0;
constexpr uint32_t kOpusRateU32 = 48000;
// Upper bound for frames requested per op_read_float call; keeps the float
// element count within int range regardless of channel count.
constexpr uint32_t kMaxChunkFrames = 1u << 16;
// Recoverable OP_HOLE results are retried this many times per read call.
constexpr int kMaxHoleRetries = 16;

// Opusfile callbacks over a stdio FILE* opened with _wfopen, so Windows
// Unicode paths work independently of the ANSI code page.
int opus_read_cb(void* stream, unsigned char* ptr, int nbytes)
{
    if (!stream || !ptr || nbytes <= 0)
        return 0;
    FILE* f = static_cast<FILE*>(stream);
    size_t got = std::fread(ptr, 1, static_cast<size_t>(nbytes), f);
    if (got > 0 || std::feof(f))
        return static_cast<int>(got);
    return OP_EREAD;
}

int opus_seek_cb(void* stream, opus_int64 offset, int whence)
{
    if (!stream)
        return -1;
    return _fseeki64(static_cast<FILE*>(stream), static_cast<__int64>(offset), whence) == 0 ? 0 : -1;
}

opus_int64 opus_tell_cb(void* stream)
{
    if (!stream)
        return -1;
    return static_cast<opus_int64>(_ftelli64(static_cast<FILE*>(stream)));
}

int opus_close_cb(void* stream)
{
    if (!stream)
        return 0;
    return std::fclose(static_cast<FILE*>(stream)) == 0 ? 0 : -1;
}

class OpusFileDecoder final : public AudioDecoder {
public:
    ~OpusFileDecoder() override { close(); }

    bool open(const std::wstring& path, std::wstring& error, const DecoderOpenInfo&) override
    {
        close();
        error.clear();
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) {
            error = L"Failed to open file";
            return false;
        }
        OpusFileCallbacks cb;
        cb.read = opus_read_cb;
        cb.seek = opus_seek_cb;
        cb.tell = opus_tell_cb;
        cb.close = opus_close_cb;
        int err = 0;
        OggOpusFile* of = op_open_callbacks(f, &cb, nullptr, 0, &err);
        if (!of) {
            // op_open_callbacks leaves the stream open on failure.
            std::fclose(f);
            if (err == OP_ENOTFORMAT)
                error = L"Unsupported Opus stream";
            else
                error = L"Failed to open Opus stream (" + std::to_wstring(err) + L")";
            return false;
        }
        const int channels = op_channel_count(of, -1);
        if (channels <= 0 || channels > 8) {
            op_free(of);
            error = L"Unsupported Opus stream";
            return false;
        }
        fmt_.sample_rate = kOpusRateU32;
        fmt_.channels = static_cast<uint32_t>(channels);
        const ogg_int64_t total = op_pcm_total(of, -1);
        fmt_.duration_sec = total > 0 ? static_cast<double>(total) / kOpusRate : 0.0;
        of_ = of;
        total_pcm_ = total > 0 ? total : 0;
        return true;
    }

    DecodedFormat format() const override { return fmt_; }

    int read(float* out, uint32_t max_frames) override
    {
        if (!of_ || !out)
            return -1;
        if (max_frames == 0)
            return 0;
        const uint32_t channels = fmt_.channels;
        if (channels == 0)
            return -1;
        uint32_t want = std::min(max_frames, kMaxChunkFrames);
        if (want > static_cast<uint32_t>(0x7FFFFFFF) / channels)
            want = static_cast<uint32_t>(0x7FFFFFFF) / channels;
        if (want == 0)
            return -1;
        for (int attempt = 0; attempt <= kMaxHoleRetries; ++attempt) {
            const int got = op_read_float(of_, out, static_cast<int>(want * channels), nullptr);
            if (got == OP_HOLE)
                continue; // Recoverable gap: keep decoding past it.
            if (got < 0)
                return -1;
            return got;
        }
        return -1;
    }

    bool seek(double seconds) override
    {
        if (!of_)
            return false;
        if (!(seconds >= 0.0))
            seconds = 0.0;
        if (seconds > fmt_.duration_sec)
            seconds = fmt_.duration_sec;
        if (seconds > 1.0e9)
            seconds = 1.0e9;
        ogg_int64_t target = static_cast<ogg_int64_t>(std::llround(seconds * kOpusRate));
        if (target < 0)
            target = 0;
        // op_pcm_seek rejects offsets at or past the end; land on the final
        // frame so callers naturally reach EOF right after.
        if (total_pcm_ > 0 && target >= total_pcm_)
            target = total_pcm_ - 1;
        return op_pcm_seek(of_, target) == 0;
    }

    void close() override
    {
        if (of_) {
            op_free(of_);
            of_ = nullptr;
        }
        fmt_ = DecodedFormat{};
        total_pcm_ = 0;
    }

private:
    OggOpusFile* of_ = nullptr;
    DecodedFormat fmt_;
    ogg_int64_t total_pcm_ = 0;
};

} // namespace

std::unique_ptr<AudioDecoder> make_opus_decoder()
{
    return std::unique_ptr<AudioDecoder>(new OpusFileDecoder());
}
