#pragma once

#include <cstdint>
#include <memory>
#include <string>

enum class PlayerState { Stopped, Playing, Paused };

struct DecoderOpenInfo;

struct PlayerInfo {
    PlayerState state = PlayerState::Stopped;
    double position_sec = 0.0;
    double duration_sec = 0.0;
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    uint32_t bitrate_kbps = 0;
    std::wstring format_ext;
    std::wstring path;
    std::wstring error;
};

// String-free snapshot for high-frequency UI polling (timer, transport paint,
// taskbar buttons): no wstring copies under the player mutex. media_seq
// increments whenever a new file/format is loaded; error_seq increments
// whenever the error text changes.
struct PlayerFastInfo {
    PlayerState state = PlayerState::Stopped;
    double position_sec = 0.0;
    double duration_sec = 0.0;
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    uint64_t media_seq = 0;
    uint64_t error_seq = 0;
};

// Thread-safe playback engine: decode worker + WASAPI shared-mode output.
// All public methods may be called from the UI thread and return quickly.
class Player {
public:
    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // Starts playing a file immediately. On failure returns false, fills error
    // and returns to Stopped.
    bool play_file(const std::wstring& path, std::wstring& error);
    // Queues a file open on a dedicated thread and returns immediately. Only
    // the latest posted request wins; poll take_async_play_result().
    void play_file_async(const std::wstring& path);
    // Same, with per-open transport metadata (stream User-Agent/duration).
    void play_file_async(const std::wstring& path, const DecoderOpenInfo& info);
    // Returns true exactly once for the newest completed async open.
    bool take_async_play_result(std::wstring& path, bool& ok, std::wstring& error);
    void pause();
    void resume();
    void stop();
    bool seek(double seconds);
    void set_volume(float volume); // 0..1
    float volume() const;
    // Per-track linear gain multiplier (ReplayGain), clamped to 0..8.
    // Applied together with the user volume; 1.0 = unity.
    void set_track_gain(float linear_gain);
    // Fade-in/out duration in milliseconds; 0 disables fading.
    void set_fade_ms(int fade_ms);

    PlayerInfo info() const;
    PlayerFastInfo info_fast() const;

    // True exactly once after the current track reaches its natural end.
    bool take_track_finished();

    // Optional next file for gapless-style preload; empty clears it.
    void set_next_file(const std::wstring& path);

    bool active() const;

private:
    bool play_file_sync(const std::wstring& path, std::wstring& error, uint64_t async_gen,
                        bool from_async, const DecoderOpenInfo& info);
    void async_open_loop();

    struct Impl;
    std::unique_ptr<Impl> impl_;
};
