#pragma once

// Internal player contracts shared by player.cpp, player_engine.cpp and
// player_output.cpp. Tests keep an ODR-compatible stub Player::Impl and must
// never include this header.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmreg.h>
#include <audioclient.h>

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "platform/decoder.h"
#include "platform/player.h"

namespace player_internal {

// Log-safe path: stream URLs are cut at the query (signed params are
// per-request noise and carry the egress IP).
std::wstring log_path_of(const std::wstring& path);

inline constexpr uint32_t kDecodeFrames = 2048;
// Short fades around transport actions (pause/resume, seek, start, next/prev):
// long enough to be heard as a soft transition, short enough to stay snappy.
inline constexpr int kSoftFadeOutMs = 120;
inline constexpr int kSoftFadeInMs = 180;

std::wstring extension_lower(const std::wstring& path);
bool parse_mix_format(const WAVEFORMATEX* mix, bool& is_float, uint32_t& bits, uint32_t& channels, uint32_t& rate);

} // namespace player_internal

struct Player::Impl {
    // ---- Shared state, protected by m_ ----
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread worker_;
    std::thread async_thread_;
    bool quit_ = false;

    PlayerState state_ = PlayerState::Stopped;
    double position_ = 0.0;
    double duration_ = 0.0;
    uint32_t sample_rate_ = 0;
    uint32_t channels_ = 0;
    std::wstring path_;
    std::wstring format_ext_;
    std::wstring error_;
    uint64_t media_seq_ = 0;
    uint64_t error_seq_ = 0;
    bool finished_pending_ = false;
    float volume_ = 0.8f;
    float track_gain_ = 1.0f;
    int fade_ms_ = 0;
    std::wstring next_file_;

    // Async open request (latest wins) and result, under m_.
    bool async_has_req_ = false;
    uint64_t async_req_gen_ = 0;
    std::wstring async_req_path_;
    DecoderOpenInfo async_req_info_;
    bool async_result_ready_ = false;
    std::wstring async_result_path_;
    bool async_result_ok_ = false;
    std::wstring async_result_error_;

    // Play request / response handshake, tagged by request id so a
    // superseding request can never receive the previous request's result.
    std::mutex play_call_m_;
    std::wstring req_play_path_;
    DecoderOpenInfo req_play_info_;
    bool req_play_pending_ = false;
    uint64_t play_req_id_ = 0;
    uint64_t play_done_id_ = 0;
    bool play_done_ = false;
    bool play_ok_ = false;
    std::wstring play_error_;

    // Small control commands consumed by the worker.
    bool req_stop_ = false;
    bool req_seek_ = false;
    double req_seek_sec_ = 0.0;
    // Sticky pause intent: pause() during an in-flight async open must keep
    // the freshly opened file paused (reopening a stream for a seek while
    // paused would otherwise jump back to Playing and position 0).
    bool pending_pause_ = false;

    // ---- Worker-thread-only state ----
    std::unique_ptr<AudioDecoder> decoder_;
    IAudioClient* client_ = nullptr;
    IAudioRenderClient* render_ = nullptr;
    HANDLE audio_event_ = nullptr;
    UINT32 buffer_frames_ = 0;

    bool identity_mode_ = true; // client runs in source float format, WASAPI converts
    bool out_is_float_ = true;
    uint32_t out_bits_ = 32;
    uint32_t out_channels_ = 0;
    uint32_t out_rate_ = 0;
    uint32_t src_channels_ = 0;
    uint32_t src_rate_ = 0;

    std::vector<float> src_fifo_; // interleaved source frames
    size_t src_pos_ = 0;          // float offset into src_fifo_
    std::vector<float> decode_tmp_;
    std::vector<float> mix_scratch_;
    bool decoder_eof_ = false;
    bool decode_failed_ = false;
    bool starved_ = false; // last decode_chunk: producer buffering, no data yet
    double resample_cursor_ = 0.0;
    uint64_t written_frames_ = 0;
    double base_sec_ = 0.0;
    float gain_ = 0.8f;
    uint64_t fade_frames_ = 0; // output frames rendered since start/seek (fade-in clock)
    float soft_lin_ = 0.0f;    // short-fade linear progress 0..1 (shaped with smoothstep)
    float soft_target_ = 1.0f; // 1 = fade in / full, 0 = fade out / silence
    bool pending_seek_ = false;
    double pending_seek_sec_ = 0.0;

    // ---- Playback engine (player_engine.cpp) ----
    uint64_t soft_frames_for(int ms) const;
    bool soft_settled() const;
    void start();
    void worker_main();
    bool start_playback(const std::wstring& path, std::wstring& err, const DecoderOpenInfo& info);
    void release_playback();
    void clear_source();
    void finish_natural();
    void abort_playback(const std::wstring& msg);
    void fail_device(HRESULT hr);
    void run_playback();

    // ---- WASAPI output and format conversion (player_output.cpp) ----
    void release_output();
    bool init_output(uint32_t src_rate, uint32_t src_ch, std::wstring& err);
    size_t src_frames() const;
    const float* src_data() const;
    void drop_src_frames(size_t frames);
    bool decode_chunk();
    float map_channel(const float* frame, uint32_t out_c) const;
    UINT32 produce_frames(UINT32 max_out);
};
