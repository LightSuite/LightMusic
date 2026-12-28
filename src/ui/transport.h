#pragma once
#include <functional>
#include <string>
#include "cover_art.h"
#include "gfx.h"
#include "player.h"
#include "playlist.h"
#include "theme.h"
#include "ui_style.h"

struct TransportState {
    PlayerState player_state = PlayerState::Stopped;
    double position_sec = 0.0, duration_sec = 0.0;
    bool has_track = false, has_queue = false, shuffle = false, queue_view = false, player_mode = false;
    RepeatMode repeat = RepeatMode::Off;
    bool live = false; // internet radio stream (no seek/duration)
    int volume = 80;
    std::wstring now_title, now_artist, now_album, now_path, now_art_path;
    bool now_liked = false;
    std::wstring info_line, up_next, error, status;
};

enum class TransportControl {
    None, Prev, PlayPause, Next, Shuffle, Repeat, Queue,
    UpNext, // "∞ Up next: …" info line; click opens the queue
    SeekTrack, VolumeIcon, VolumeTrack
};

// Bottom transport bar: transport buttons, now-playing + output info, seek slider,
// shuffle/repeat/queue toggles and volume slider. Logical 96-DPI geometry.
class Transport {
public:
    ~Transport();
    void set_dpi(int dpi);
    void set_bounds(const RECT& bounds); // full bar rect including the 1px top border
    void set_live(bool live);            // radio mode: no seek row, recentre controls
    void set_player_mode(bool on);       // Player workspace: Library replaces queue toggle
    RECT bounds() const { return bounds_; }
    TransportControl hit_test(POINT pt, const TransportState& state) const;
    double seek_fraction_at(int x) const;
    int volume_at_x(int x) const; // 0..100 volume snapped to 5-point steps
    static int snap_volume(int volume);
    bool in_seek_hit(POINT pt) const;
    bool in_volume_hit(POINT pt) const;
    RECT now_playing_rect() const { return rc_now_playing_; }
    RECT progress_rect() const; // elapsed + seek bar + total (for timer repaints)
    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const TransportState& state,
               TransportControl hover, TransportControl pressed, bool dragging_seek,
               bool dragging_volume, bool show_volume_indicator, double drag_seek_fraction = -1.0) const;
    void set_artwork_ready_callback(std::function<void()> callback);

private:
    void relayout();
    int dpi_ = 96;
    bool live_ = false, player_mode_ = false;
    RECT bounds_{}, rc_prev_{}, rc_play_{}, rc_next_{}, rc_shuffle_{}, rc_repeat_{}, rc_queue_{};
    RECT rc_volume_icon_{}, rc_volume_hit_{}, rc_volume_line_{};
    RECT rc_title_{}, rc_elapsed_{}, rc_seek_hit_{}, rc_seek_line_{}, rc_total_{}, rc_info_{}, rc_now_playing_{};
    mutable CoverArt cover_art_; // mutable: paint() is const while lookup updates LRU state
    mutable HICON fallback_icon_ = nullptr; // themed app icon when no embedded cover
    mutable COLORREF fallback_accent_ = CLR_INVALID;
    mutable int fallback_px_ = 0;
};
