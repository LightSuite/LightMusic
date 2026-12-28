#pragma once

#include "tray_panel.h"
#include "app_version.h"
#include "cover_art.h"
#include "format.h"
#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

// Internal shared types, constants, and declarations for the tray panel.
// Global-scope so the split TUs and the unity-included harness see the same symbols.

inline constexpr wchar_t kTrayPanelClass[] = L"LightMusic.TrayPanel";
inline constexpr UINT_PTR kTimerPoll = 1;
inline constexpr UINT_PTR kTimerWatch = 2;

enum PanelHit {
    kHitNone = -1, kRowOpen = 1, kHitPrev = 10, kHitPlayPause = 11, kHitNext = 12,
    kHitVolume = 13, kHitSeek = 14, kHitLiked = 15, kHitTitle = 16, kHitOrigin = 17,
    kHitShuffle = 18, kHitVolumeButton = 19, kHitScrollbar = 90,
};

struct PanelState {
    HWND hwnd = nullptr;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    int width = 0, height = 0, content_h = 0, scroll_y = 0, scroll_max = 0;
    TrayPanelState snap;
    int hover = kHitNone, pressed = kHitNone, dragging = kHitNone;
    int scroll_drag_off = 0, drag_volume = 0;
    bool volume_dragging = false, volume_popover_open = false;
    double drag_seek_fraction = -1.0;    // >= 0 while dragging the seek bar
    double seek_preview_fraction = -1.0; // committed target until reported position catches up
    double seek_preview_duration = 0.0;
    ULONGLONG seek_preview_deadline = 0;
    bool armed = false, done = false;
    TrayPanelRow chosen = TrayPanelRow::None;
    TrayPanelCallbacks cb;
    CoverArt cover_art; // background-decoded album art for the now-playing tile

    RECT rc_tile{}, rc_header_title{}, rc_header_version{}, rc_header_chip{};
    RECT rc_card{}, rc_art{}, rc_title{}, rc_artist{}, rc_origin{}, rc_liked{};
    RECT rc_elapsed{}, rc_seek_hit{}, rc_seek_track{}, rc_total{};
    RECT rc_prev{}, rc_play_pause{}, rc_next{}, rc_shuffle{};
    RECT rc_volume_icon{}; // speaker button (right edge of the controls row)
    RECT rc_volume_hit{}, rc_volume_track{}; // vertical popover slider track
    RECT rc_volume_popover{}, rc_volume_percent{};
    RECT rc_rows[2]{}; // [0] = Open LightMusic row (below-card action row)
    int content_left = 0, content_right = 0; // card content borders (12px inside the card)
    POINT liked_anchor_screen{};
    int s(int v) const { return MulDiv(v, dpi, 96); }
};

bool seek_enabled(const TrayPanelState& snap);
void panel_layout(PanelState& st);
RECT scroll_thumb(const PanelState& st);
int volume_from_y(const PanelState& st, int content_y);
int panel_hit(const PanelState& st, POINT pt);
void scroll_set(PanelState& st, int y);
void scroll_drag(PanelState& st, int mouse_y);
void paint_panel(PanelState& st, HDC target, int w, int h);
