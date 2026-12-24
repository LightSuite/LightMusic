#pragma once

#include <cstdint>
#include <memory>
#include <string>

enum class PlayerState { Stopped, Playing, Paused };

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
    void pause();
    void resume();
    void stop();
    bool seek(double seconds);
    void set_volume(float volume); // 0..1
    float volume() const;

    PlayerInfo info() const;

    // True exactly once after the current track reaches its natural end.
    bool take_track_finished();

    // Optional next file for gapless-style preload; empty clears it.
    void set_next_file(const std::wstring& path);

    bool active() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
