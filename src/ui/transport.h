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
    double position_sec = 0.0;
    double duration_sec = 0.0;
    bool has_track = false;
    bool has_queue = false;
    bool shuffle = false;
    RepeatMode repeat = RepeatMode::Off;
    bool queue_view = false;
    bool player_mode = false;
    bool live = false; // internet radio stream (no seek/duration)
    int volume = 80;
    std::wstring now_title;
    std::wstring now_artist;
    std::wstring now_album;
    // Current queue track path (embedded cover art source). Empty when stopped
    // or no track is selected; App::transport_state fills it from queue_.current().
    std::wstring now_path;
    // Artwork-cache key for the current track (local path, synthetic YouTube
    // thumbnail path, or synthetic radio logo key). Empty when none.
    std::wstring now_art_path;
    bool now_liked = false;
    std::wstring info_line;
    std::wstring up_next; // "What's next" label for the info line, empty when none
    std::wstring error;
    std::wstring status; // transient activity note (e.g. loading YouTube audio)
};

enum class TransportControl {
    None,
    Prev,
    PlayPause,
    Next,
    Shuffle,
    Repeat,
    Queue,
    UpNext, // "∞ Up next: …" info line; click opens the queue
    SeekTrack,
    VolumeIcon,
    VolumeTrack
};

// Bottom transport bar: transport buttons, now-playing + output info, seek
// slider, shuffle/repeat/queue toggles and volume slider. Geometry is logical
// (96 DPI) scaled by the current DPI.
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
    // Returns a 0..100 volume snapped to 5-point steps.
    int volume_at_x(int x) const;
    // Snaps a 0..100 volume value to 5-point steps.
    static int snap_volume(int volume);
    bool in_seek_hit(POINT pt) const;
    bool in_volume_hit(POINT pt) const;
    RECT now_playing_rect() const { return rc_now_playing_; }
    // Client rect covering elapsed, seek bar and total (for timer repaints).
    RECT progress_rect() const;

    void paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const TransportState& state,
               TransportControl hover, TransportControl pressed, bool dragging_seek,
               bool dragging_volume, bool show_volume_indicator,
               double drag_seek_fraction = -1.0) const;

    // Background artwork decode completion notification (worker thread).
    void set_artwork_ready_callback(std::function<void()> callback);
    // Drops decoded now-playing cover thumbnails while hidden/minimized.
    void release_caches();

private:
    void relayout();

    int dpi_ = 96;
    bool live_ = false; // radio stream: no seek row, controls vertically centred
    bool player_mode_ = false;
    RECT bounds_{};
    RECT rc_prev_{};
    RECT rc_play_{};
    RECT rc_next_{};
    RECT rc_shuffle_{};
    RECT rc_repeat_{};
    RECT rc_queue_{};
    RECT rc_volume_icon_{};
    RECT rc_volume_hit_{};
    RECT rc_volume_line_{};
    RECT rc_title_{};
    RECT rc_elapsed_{};
    RECT rc_seek_hit_{};
    RECT rc_seek_line_{};
    RECT rc_total_{};
    RECT rc_info_{};
    RECT rc_now_playing_{};

    // Cache-backed cover thumbnails for the now-playing block. Mutable because
    // paint() is const while the lookup updates LRU state, and artwork
    // availability is a per-track runtime property applied inside paint().
    mutable CoverArt cover_art_;

    // Cached themed app icon shown when a track has no embedded cover.
    // Regenerated when the theme accent or the needed pixel size changes.
    mutable HICON fallback_icon_ = nullptr;
    mutable COLORREF fallback_accent_ = CLR_INVALID;
    mutable int fallback_px_ = 0;
};
