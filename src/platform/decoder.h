#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct DecodedFormat {
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    double duration_sec = 0.0;
};

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;

    // Opens and initializes the decoder. Fills error on failure.
    virtual bool open(const std::wstring& path, std::wstring& error) = 0;

    virtual DecodedFormat format() const = 0;

    // Decodes up to max_frames interleaved float32 frames in [-1, 1].
    // Returns > 0 frames decoded, 0 on end of stream, < 0 on error.
    virtual int read(float* out, uint32_t max_frames) = 0;

    virtual bool seek(double seconds) = 0;
    virtual void close() = 0;
};

// Picks the right backend for the file (Media Foundation first, then OGG/AIFF
// fallbacks). Returns nullptr and fills error when nothing can open it.
std::unique_ptr<AudioDecoder> open_audio_decoder(const std::wstring& path, std::wstring& error);
