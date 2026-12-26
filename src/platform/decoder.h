#pragma once

#include <cstdint>
#include <memory>
#include <string>

struct DecodedFormat {
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    double duration_sec = 0.0;
};

// read() result: producer still buffering (not EOF, not an error).
inline constexpr int kDecodeStarved = -2;

// Per-open transport metadata (streaming sources only; local decoders may
// ignore it). Lets the resolver hand the exact User-Agent and duration to
// the decoder that will consume the URL, instead of global state plus a
// separate probe run.
struct DecoderOpenInfo {
    std::wstring user_agent;
    double duration_sec = 0.0; // <= 0: decoder probes/basics itself
    // Egress the URL was resolved for: googlevideo binds URLs to the
    // resolving IP, so playback must leave from the same address (local
    // source binding via the decoder's proxy) or, when set, via proxy.
    std::wstring source_address; // local IP literal, empty = default route
    std::wstring proxy_url;      // explicit proxy URL, empty = none
};

class AudioDecoder {
public:
    virtual ~AudioDecoder() = default;

    // Opens and initializes the decoder. Fills error on failure.
    virtual bool open(const std::wstring& path, std::wstring& error,
                      const DecoderOpenInfo& info) = 0;

    virtual DecodedFormat format() const = 0;

    // Decodes up to max_frames interleaved float32 frames in [-1, 1].
    // Returns > 0 frames decoded, 0 on end of stream, < 0 on error.
    // kDecodeStarved (-2): no data available yet, but not EOF and not an
    // error (streaming decoders whose producer is still buffering).
    virtual int read(float* out, uint32_t max_frames) = 0;

    virtual bool seek(double seconds) = 0;
    virtual void close() = 0;
};

// Picks the right backend for the file (Media Foundation first, then OGG/AIFF
// fallbacks). Returns nullptr and fills error when nothing can open it.
std::unique_ptr<AudioDecoder> open_audio_decoder(const std::wstring& path, std::wstring& error,
                                                 const DecoderOpenInfo& info = {});
