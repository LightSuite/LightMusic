#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "platform/decoder_internal.h"
#include "platform/platform_internal.h"

namespace {

class VorbisDecoder final : public AudioDecoder {
public:
    ~VorbisDecoder() override { close(); }

    bool open(const std::wstring& path, std::wstring& error, const DecoderOpenInfo&) override
    {
        close();
        error.clear();
        int rate = 0;
        int channels = 0;
        double duration = 0.0;
        char err[256] = {};
        handle_ = lmVorbisOpen(path.c_str(), &rate, &channels, &duration, err, static_cast<int>(sizeof(err)));
        if (!handle_) {
            error = err[0] ? lm_utf8_to_wide(err) : L"Failed to open file";
            return false;
        }
        if (rate <= 0 || channels <= 0) {
            close();
            error = L"Unsupported Vorbis stream";
            return false;
        }
        fmt_.sample_rate = static_cast<uint32_t>(rate);
        fmt_.channels = static_cast<uint32_t>(channels);
        fmt_.duration_sec = duration > 0.0 ? duration : 0.0;
        position_frames_ = 0;
        return true;
    }

    DecodedFormat format() const override { return fmt_; }

    int read(float* out, uint32_t max_frames) override
    {
        if (!handle_ || !out)
            return -1;
        if (max_frames == 0)
            return 0;
        // The wrapper takes an int frame count; keep each call bounded.
        const uint32_t kChunkFrames = 1u << 16;
        uint32_t want = std::min(max_frames, kChunkFrames);
        int got = lmVorbisRead(handle_, out, static_cast<int>(want));
        if (got < 0)
            return -1;
        if (got > 0)
            position_frames_ += static_cast<uint64_t>(got);
        return got;
    }

    bool seek(double seconds) override
    {
        if (!handle_)
            return false;
        if (seconds < 0.0)
            seconds = 0.0;
        if (fmt_.duration_sec > 0.0 && seconds > fmt_.duration_sec)
            seconds = fmt_.duration_sec;
        if (!lmVorbisSeek(handle_, seconds))
            return false;
        position_frames_ = static_cast<uint64_t>(std::llround(seconds * fmt_.sample_rate));
        return true;
    }

    void close() override
    {
        if (handle_) {
            lmVorbisClose(handle_);
            handle_ = nullptr;
        }
        fmt_ = DecodedFormat{};
        position_frames_ = 0;
    }

private:
    void* handle_ = nullptr;
    DecodedFormat fmt_;
    uint64_t position_frames_ = 0;
};

} // namespace

std::unique_ptr<AudioDecoder> make_vorbis_decoder()
{
    return std::unique_ptr<AudioDecoder>(new VorbisDecoder());
}
