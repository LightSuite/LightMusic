#include "tray_panel.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "app_version.h"
#include "cover_art.h"
#include "format.h"

namespace {

constexpr wchar_t kTrayPanelClass[] = L"LightMusic.TrayPanel";
constexpr UINT_PTR kTimerPoll = 1;
constexpr UINT_PTR kTimerWatch = 2;

enum PanelHit {
    kHitNone = -1,
    kRowOpen = 1,
    kHitPrev = 10,
    kHitPlayPause = 11,
    kHitNext = 12,
    kHitVolume = 13,
    kHitSeek = 14,
    kHitLiked = 15,
    kHitTitle = 16,
    kHitOrigin = 17,
    kHitShuffle = 18,
    kHitVolumeButton = 19,
    kHitScrollbar = 90,
};

struct PanelState {
    HWND hwnd = nullptr;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    int width = 0;
    int height = 0;
    int content_h = 0;
    int scroll_y = 0;
    int scroll_max = 0;
    TrayPanelState snap;
    int hover = kHitNone;
    int pressed = kHitNone;
    int dragging = kHitNone;
    int scroll_drag_off = 0;
    int drag_volume = 0;
    bool volume_dragging = false;
    bool volume_popover_open = false; // drawn inside this panel, above the speaker
    double drag_seek_fraction = -1.0; // >= 0 while dragging the seek bar (preview only)
    double seek_preview_fraction = -1.0; // committed target until reported position catches up
    double seek_preview_duration = 0.0;
    ULONGLONG seek_preview_deadline = 0;
    bool armed = false;
    bool done = false;
    TrayPanelRow chosen = TrayPanelRow::None;
    TrayPanelCallbacks cb;
    CoverArt cover_art; // background-decoded album art for the now-playing tile

    RECT rc_tile{};
    RECT rc_header_title{};
    RECT rc_header_version{};
    RECT rc_header_chip{};
    RECT rc_card{};
    RECT rc_art{};
    RECT rc_title{};
    RECT rc_artist{};
    RECT rc_origin{};
    RECT rc_liked{};
    RECT rc_elapsed{};
    RECT rc_seek_hit{};
    RECT rc_seek_track{};
    RECT rc_total{};
    RECT rc_prev{};
    RECT rc_play_pause{};
    RECT rc_next{};
    RECT rc_shuffle{};
    RECT rc_volume_icon{}; // speaker button (right edge of the controls row)
    RECT rc_volume_hit{};
    RECT rc_volume_track{}; // vertical popover slider track
    RECT rc_volume_popover{};
    RECT rc_volume_percent{};
    RECT rc_rows[2]{}; // [0] = Open LightMusic row (below-card action row)
    int content_left = 0; // card content borders (12px inside the card)
    int content_right = 0;
    POINT liked_anchor_screen{};

    int s(int v) const { return MulDiv(v, dpi, 96); }
};

RECT shifted(const PanelState& st, RECT r)
{
    r.top -= st.scroll_y;
    r.bottom -= st.scroll_y;
    return r;
}

bool same_snapshot(const TrayPanelState& a, const TrayPanelState& b)
{
    return a.title == b.title && a.artist == b.artist && a.origin_text == b.origin_text &&
           a.art_path == b.art_path && a.has_track == b.has_track && a.has_origin == b.has_origin &&
           a.liked == b.liked && a.live == b.live && a.shuffle == b.shuffle &&
           a.muted == b.muted &&
           std::abs(a.position_sec - b.position_sec) < 0.25 &&
           std::abs(a.duration_sec - b.duration_sec) < 0.25 &&
           a.status_label == b.status_label && a.status_kind == b.status_kind &&
           a.player_state == b.player_state && a.can_play == b.can_play &&
           a.can_prev == b.can_prev && a.can_next == b.can_next && a.volume == b.volume;
}

bool refresh_snapshot(PanelState& st)
{
    if (!st.cb.snapshot)
        return false;
    TrayPanelState next = st.cb.snapshot();
    if (same_snapshot(st.snap, next))
        return false;
    st.snap = std::move(next);
    if (!st.volume_dragging)
        st.drag_volume = st.snap.volume;
    return true;
}

// Single geometry source for paint and hit-test. One uniform outer margin
// (pad) on all four sides; button and panel widths match the previous panel.
void panel_layout(PanelState& st)
{
    const int pad = st.s(14);
    const int cpad = st.s(12);
    st.width = st.s(324);
    const int cx0 = pad + cpad;
    const int cx1 = st.width - pad - cpad;
    st.content_left = cx0;
    st.content_right = cx1;
    // Fixed side columns for the times row, wide enough for "0:00:00".
    const int time_w =
        static_cast<int>(text_measure(st.fonts.time, L"0:00:00").cx) + st.s(2);
    const int col_left_w = std::max(st.s(44), time_w);
    const int col_right_w = std::max(st.s(44), time_w);
    const bool has_track = st.snap.has_track;

    // Header: accent icon tile, wordmark + version, compact status chip
    // (painted only for Playing/Paused; reserved space keeps text stable).
    const int tile = st.s(32);
    st.rc_tile = RECT{ pad, pad, pad + tile, pad + tile };
    st.rc_header_chip = RECT{ st.width - pad - st.s(76), pad + st.s(4), st.width - pad,
                              pad + st.s(28) };
    const int hx = pad + tile + st.s(10);
    const int hr = st.rc_header_chip.left - st.s(8);
    st.rc_header_title = RECT{ hx, pad, hr, pad + st.s(18) };
    st.rc_header_version = RECT{ hx, pad + st.s(17), hr, pad + st.s(33) };

    // Main (media player) card: cover + title/artist/origin, Liked chip,
    // seek row (or LIVE badge for radio), transport, volume.
    const int card_top = pad + st.s(32) + st.s(10);
    const int art = st.s(56);
    const int art_top = card_top + cpad;
    st.rc_art = RECT{ cx0, art_top, cx0 + art, art_top + art };
    const int tx = st.rc_art.right + st.s(10);
    st.rc_title = RECT{ tx, art_top, cx1, art_top + st.s(18) };
    st.rc_artist = RECT{ tx, art_top + st.s(18), cx1, art_top + st.s(34) };
    st.rc_origin = RECT{ tx, art_top + st.s(34), cx1, art_top + st.s(50) };

    // Liked: icon-only button against the right content border, beside
    // the title (the title ellipsizes before it).
    if (has_track) {
        const int like_sz = st.s(22);
        const int like_top = art_top + (st.s(18) - like_sz) / 2;
        st.rc_liked = RECT{ cx1 - like_sz, like_top, cx1, like_top + like_sz };
        st.rc_title.right = st.rc_liked.left - st.s(8);
    } else {
        st.rc_liked = RECT{};
    }

    int y = art_top + art;

    // Progress: one bar edge to edge of the card content, times below it
    // (current left, duration right). Radio shows the LIVE badge in this
    // row instead and has no times row. No separate volume row anymore.
    if (has_track) {
        y += st.s(10);
        const int seek_h = st.s(24);
        st.rc_seek_hit = RECT{ cx0, y, cx1, y + seek_h };
        const int cy = y + seek_h / 2;
        st.rc_seek_track = RECT{ cx0, cy - st.s(2), cx1, cy + st.s(2) };
        y += seek_h;
        if (!st.snap.live) {
            const int times_h = st.s(16);
            st.rc_elapsed = RECT{ cx0, y, cx0 + col_left_w, y + times_h };
            st.rc_total = RECT{ cx1 - col_right_w, y, cx1, y + times_h };
            y += times_h;
        } else {
            st.rc_elapsed = RECT{};
            st.rc_total = RECT{};
        }
    } else {
        st.rc_elapsed = RECT{};
        st.rc_seek_hit = RECT{};
        st.rc_seek_track = RECT{};
        st.rc_total = RECT{};
    }

    const int ty = y + st.s(12);
    const int prev_w = st.s(36);
    const int play_w = st.s(40);
    const int gap = st.s(8);
    const int cluster_w = prev_w + gap + play_w + gap + prev_w;
    const int bx = cx0 + ((cx1 - cx0) - cluster_w) / 2;
    st.rc_prev = RECT{ bx, ty + st.s(2), bx + prev_w, ty + st.s(38) };
    const int play_x = bx + prev_w + gap;
    st.rc_play_pause = RECT{ play_x, ty, play_x + play_w, ty + play_w };
    const int next_x = play_x + play_w + gap;
    st.rc_next = RECT{ next_x, ty + st.s(2), next_x + prev_w, ty + st.s(38) };

    // Controls row edges: Shuffle at the left content border, speaker at
    // the right (no Shuffle on radio). The transport cluster stays centered.
    st.rc_shuffle = (!has_track || st.snap.live)
                        ? RECT{}
                        : RECT{ cx0, ty + st.s(2), cx0 + prev_w, ty + st.s(38) };
    st.rc_volume_icon = RECT{ cx1 - prev_w, ty + st.s(2), cx1, ty + st.s(38) };
    st.rc_volume_hit = st.rc_volume_icon;

    st.rc_card = RECT{ pad, card_top, st.width - pad, ty + play_w + cpad };

    // Volume popover: drawn inside this panel entirely above the speaker
    // (4px separation, panel height unchanged); percent on top, vertical
    // slider, mute button at the bottom. The top clamp shrinks the height
    // instead of pushing the bottom over the speaker.
    {
        const int pop_w = st.s(48);
        const int pop_h = st.s(150);
        const int pop_cx = (st.rc_volume_icon.left + st.rc_volume_icon.right) / 2;
        const int pop_bottom = st.rc_volume_icon.top - st.s(4);
        // Never cover the header status chip: when it is painted the
        // popover starts below it (height shrinks); when it is hidden
        // (stopped/no queue) the popover may use the empty chip area.
        const int pop_top_min = st.snap.status_label.empty() ? pad + st.s(2) : pad + st.s(30);
        const int pop_top = std::max(pop_top_min, pop_bottom - pop_h);
        // One axis for the whole popover: box, percent, track and knob are
        // all centered on the speaker button's center (the box may extend
        // into the card padding at the right edge; clamping it to the
        // content borders would shift its center off the speaker's).
        const int pop_left = pop_cx - pop_w / 2;
        st.rc_volume_popover = RECT{ pop_left, pop_top, pop_left + pop_w, pop_bottom };
        st.rc_volume_percent =
            RECT{ pop_left, pop_top, pop_left + pop_w, pop_top + st.s(24) };
        const int track_top = pop_top + st.s(30);
        const int track_bottom = pop_bottom - st.s(16);
        st.rc_volume_track = RECT{ pop_cx - st.s(2), track_top, pop_cx + st.s(2),
                                   std::max(track_top, track_bottom) };
    }

    // Below the card: only the Open row LAST — the bottom row of every
    // Light quick panel is always "Open Light<app>". Bottom margin = pad.
    int oy = st.rc_card.bottom + st.s(10);
    st.rc_rows[0] = RECT{ pad, oy, st.width - pad, oy + st.s(38) };
    st.content_h = oy + st.s(38) + pad;
    st.height = st.content_h;
    st.scroll_max = 0;
    st.scroll_y = 0;
}

bool seek_enabled(const TrayPanelState& snap)
{
    return !snap.live && snap.has_track && snap.duration_sec > 0.0 &&
           snap.player_state != PlayerState::Stopped;
}

RECT scroll_thumb(const PanelState& st)
{
    const int top = st.s(4);
    const int bottom = st.height - st.s(4);
    int th = static_cast<int>(static_cast<long long>(bottom - top) * st.height /
                              (st.content_h > 0 ? st.content_h : 1));
    if (th < st.s(28))
        th = st.s(28);
    if (th > bottom - top)
        th = bottom - top;
    const int travel = (bottom - top) - th;
    const int ty = top + (st.scroll_max > 0
                              ? static_cast<int>(static_cast<long long>(travel) * st.scroll_y /
                                                 st.scroll_max)
                              : 0);
    return RECT{ st.width - st.s(7), ty, st.width - st.s(3), ty + th };
}

int volume_from_y(const PanelState& st, int content_y)
{
    const RECT& track = st.rc_volume_track;
    const int h = track.bottom - track.top;
    const double frac =
        h > 0 ? std::clamp(1.0 - static_cast<double>(content_y - track.top) / h, 0.0, 1.0)
              : 0.0;
    return snap_step(static_cast<int>(std::lround(frac * 100.0)), 5, 0, 100);
}

int panel_hit(const PanelState& st, POINT pt)
{
    if (st.scroll_max > 0 && pt.x >= st.width - st.s(10))
        return kHitScrollbar;
    POINT cp{ pt.x, pt.y + st.scroll_y };
    if (st.volume_popover_open && point_in(st.rc_volume_popover, cp))
        return kHitVolume;
    if (st.snap.can_prev && point_in(st.rc_prev, cp))
        return kHitPrev;
    if (st.snap.can_play && point_in(st.rc_play_pause, cp))
        return kHitPlayPause;
    if (st.snap.can_next && point_in(st.rc_next, cp))
        return kHitNext;
    if (point_in(st.rc_shuffle, cp))
        return kHitShuffle;
    if (point_in(st.rc_volume_icon, cp))
        return kHitVolumeButton;
    if (st.snap.has_track && point_in(st.rc_liked, cp))
        return kHitLiked;
    if (seek_enabled(st.snap) && point_in(st.rc_seek_hit, cp))
        return kHitSeek;
    if (point_in(st.rc_rows[0], cp))
        return kRowOpen;
    if (st.snap.has_track && point_in(st.rc_title, cp))
        return kHitTitle;
    if (st.snap.has_track && st.snap.has_origin && !st.snap.origin_text.empty() &&
        point_in(st.rc_origin, cp))
        return kHitOrigin;
    return kHitNone;
}

void scroll_set(PanelState& st, int y)
{
    st.scroll_y = std::clamp(y, 0, st.scroll_max);
}

void scroll_drag(PanelState& st, int mouse_y)
{
    const int top = st.s(4);
    const int bottom = st.height - st.s(4);
    const RECT th = scroll_thumb(st);
    const int th_h = th.bottom - th.top;
    const int travel = (bottom - top) - th_h;
    if (travel <= 0 || st.scroll_max <= 0) {
        st.scroll_y = 0;
        return;
    }
    const int ny = std::clamp(mouse_y - st.scroll_drag_off - top, 0, travel);
    st.scroll_y = static_cast<int>(static_cast<long long>(ny) * st.scroll_max / travel);
}

void paint_panel(PanelState& st, HDC target, int w, int h)
{
    const Theme& theme = st.theme;
    const UiFonts& fonts = st.fonts;
    Canvas c;
    if (!c.begin(target, w, h, theme.card, st.dpi))
        return;
    auto S = [&c](int v) { return c.s(v); };
    c.ring(0, 0, w, h, S(12), 1, theme.border, theme.card);

    const RECT tile = shifted(st, st.rc_tile);
    c.round_fill(tile.left, tile.top, tile.right, tile.bottom, S(8), theme.accent);
    c.text(fonts.icons_large, glyph::kMusicNote, tile, DT_CENTER, theme.on_accent);

    c.text(fonts.body_strong, L"LightMusic", shifted(st, st.rc_header_title),
           DT_LEFT | DT_END_ELLIPSIS, theme.text);
    c.text(fonts.small, L"v" LIGHTMUSIC_VERSION_WIDE, shifted(st, st.rc_header_version),
           DT_LEFT, theme.text2);

    // Status chip only while Playing or Paused (empty label = hidden).
    if (!st.snap.status_label.empty()) {
        const RECT chip = shifted(st, st.rc_header_chip);
        const int kind = st.snap.status_kind;
        const COLORREF chip_bg =
            kind == 1 ? style_chip_bg(theme)
                      : kind == 2 ? blend_color(theme.card, theme.bad, theme.dark ? 0.22 : 0.14)
                                  : blend_color(theme.card, theme.text, theme.dark ? 0.10 : 0.06);
        const COLORREF chip_fg = kind == 1 ? theme.accent : kind == 2 ? theme.bad : theme.text2;
        c.round_fill(chip.left, chip.top, chip.right, chip.bottom, (chip.bottom - chip.top) / 2,
                     chip_bg);
        c.text(fonts.small_strong, st.snap.status_label, chip, DT_CENTER, chip_fg);
    }

    const RECT card = shifted(st, st.rc_card);
    c.boxed(card.left, card.top, card.right, card.bottom, S(8), theme.bg, theme.border);

    // Now playing tile, title, artist and time. Real album art (background
    // decoded) paints edge-to-edge over the glyph fallback tile.
    const RECT art = shifted(st, st.rc_art);
    const COLORREF art_bg = blend_color(theme.bg, theme.accent, theme.dark ? 0.20 : 0.12);
    c.round_fill(art.left, art.top, art.right, art.bottom, S(8), art_bg);
    c.text(fonts.icons_large, glyph::kMusicNote, art, DT_CENTER, theme.accent);
    if (!st.snap.art_path.empty())
        st.cover_art.paint(c, theme, st.snap.art_path, art, 8);
    c.text(fonts.body_strong, st.snap.title, shifted(st, st.rc_title),
           DT_LEFT | DT_END_ELLIPSIS, st.snap.has_track ? theme.text : theme.text2);
    if (st.snap.has_track && !st.snap.artist.empty())
        c.text(fonts.small, st.snap.artist, shifted(st, st.rc_artist),
               DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    if (st.snap.has_track && !st.snap.origin_text.empty())
        c.text(fonts.small, st.snap.origin_text, shifted(st, st.rc_origin),
               DT_LEFT | DT_END_ELLIPSIS, theme.text2);

    // Liked: icon-only circle beside the title (accent check when liked,
    // ring + "+" otherwise; same colors as the Player-workspace chip icon).
    if (st.snap.has_track && st.rc_liked.right > st.rc_liked.left) {
        const RECT chip = shifted(st, st.rc_liked);
        const int radius = (chip.bottom - chip.top) / 2;
        const bool hot = st.hover == kHitLiked && st.pressed != kHitLiked;
        const bool down = st.pressed == kHitLiked;
        if (st.snap.liked) {
            // Same accent-circle + check as the queue rows' Liked marker.
            const COLORREF fill = down ? style_accent_pressed(theme)
                                       : hot ? style_accent_hover(theme) : theme.accent;
            c.round_fill(chip.left, chip.top, chip.right, chip.bottom, radius, fill);
            c.text(fonts.icons_small, glyph::kCheck, chip, DT_CENTER,
                   down ? theme.accent : theme.on_accent);
        } else {
            const COLORREF edge = blend_color(theme.card, theme.text, theme.dark ? 0.38 : 0.30);
            const COLORREF fill = down ? style_press_fill(theme)
                                       : hot ? style_hover_fill(theme)
                                             : blend_color(theme.card, theme.text,
                                                           theme.dark ? 0.10 : 0.05);
            c.ring(chip.left, chip.top, chip.right, chip.bottom, radius, std::max(1, S(1)), edge,
                   fill);
            c.text(fonts.icons_small, glyph::kAdd, chip, DT_CENTER, theme.text2);
        }
    }

    // Progress row: seek slider with elapsed/total times (transport
    // semantics), or the LIVE badge in place of the bar for radio.
    if (st.snap.has_track && st.rc_seek_hit.right > st.rc_seek_hit.left) {
        if (st.snap.live) {
            const RECT row = shifted(st, st.rc_seek_hit);
            const std::wstring label = L"LIVE";
            const SIZE label_size = c.text_size(fonts.small_strong, label);
            const int pad_x = S(7);
            const int dot = S(5);
            const int gap = S(5);
            const int badge_h = S(18);
            const int content_w = dot + gap + static_cast<int>(label_size.cx);
            const int cy = (row.top + row.bottom) / 2;
            const RECT badge{ row.left, cy - badge_h / 2,
                              std::min<int>(row.right, row.left + content_w + pad_x * 2),
                              cy - badge_h / 2 + badge_h };
            if (badge.right > badge.left) {
                c.round_fill(badge.left, badge.top, badge.right, badge.bottom, badge_h / 2,
                             style_chip_bg(theme));
                c.fill_circle(badge.left + pad_x + dot / 2, cy, dot / 2, theme.accent);
                const int label_left =
                    std::min(badge.right - pad_x, badge.left + pad_x + dot + gap);
                RECT label_rect{ label_left, badge.top - S(1),
                                 std::max<int>(label_left, badge.right - pad_x),
                                 badge.bottom - S(1) };
                c.text(fonts.small_strong, label, label_rect, DT_LEFT, theme.accent);
            }
        } else {
            const bool enabled = seek_enabled(st.snap);
            double frac = 0.0;
            double shown_pos = st.snap.position_sec;
            if (st.dragging == kHitSeek && st.drag_seek_fraction >= 0.0 &&
                st.snap.duration_sec > 0.0) {
                frac = std::clamp(st.drag_seek_fraction, 0.0, 1.0);
                shown_pos = frac * st.snap.duration_sec;
            } else if (st.seek_preview_fraction >= 0.0 &&
                       std::abs(st.seek_preview_duration - st.snap.duration_sec) < 0.25 &&
                       GetTickCount64() < st.seek_preview_deadline &&
                       st.snap.duration_sec > 0.0) {
                frac = std::clamp(st.seek_preview_fraction, 0.0, 1.0);
                shown_pos = frac * st.snap.duration_sec;
            } else if (enabled && st.snap.duration_sec > 0.0) {
                frac = std::clamp(st.snap.position_sec / st.snap.duration_sec, 0.0, 1.0);
            }
            c.text(fonts.time, format_duration(enabled || frac > 0.0 ? shown_pos : 0.0),
                   shifted(st, st.rc_elapsed), DT_LEFT, enabled ? theme.text : theme.text2);
            c.text(fonts.time, format_duration(st.snap.duration_sec), shifted(st, st.rc_total),
                   DT_RIGHT, theme.text2);
            paint_slider(c, theme, shifted(st, st.rc_seek_track), frac, enabled,
                         st.dragging == kHitSeek || st.hover == kHitSeek, false);
        }
    }

    // Transport: prev/next with accent glow hover, accent play/pause circle.
    auto round_button = [&](const RECT& r, const wchar_t* glyph_text, bool enabled, int id) {
        const bool hot = enabled && st.hover == id && st.pressed != id;
        const bool down = enabled && st.pressed == id;
        COLORREF fg = enabled ? theme.text : style_disabled(theme);
        const int rr = (r.bottom - r.top) / 2;
        if (hot) {
            c.round_fill(r.left - S(2), r.top - S(2), r.right + S(2), r.bottom + S(2),
                         rr + S(2), style_accent_glow(theme, 0.14));
            c.round_fill(r.left - S(1), r.top - S(1), r.right + S(1), r.bottom + S(1),
                         rr + S(1), style_accent_glow(theme, 0.24));
            c.round_fill(r.left, r.top, r.right, r.bottom, rr, style_accent_glow(theme, 0.34));
            fg = style_accent_glow_text(theme);
        } else if (down) {
            c.round_fill(r.left - S(1), r.top - S(1), r.right + S(1), r.bottom + S(1),
                         rr + S(1), style_accent_glow(theme, 0.18));
            c.round_fill(r.left, r.top, r.right, r.bottom, rr, style_accent_pressed(theme));
            fg = theme.on_accent;
        }
        c.text(fonts.icons_large, glyph_text, r, DT_CENTER, fg);
    };
    round_button(shifted(st, st.rc_prev), glyph::kPrev, st.snap.can_prev, kHitPrev);
    round_button(shifted(st, st.rc_next), glyph::kNext, st.snap.can_next, kHitNext);

    {
        const RECT pr = shifted(st, st.rc_play_pause);
        const int pcx = (pr.left + pr.right) / 2;
        const int pcy = (pr.top + pr.bottom) / 2;
        const int radius = S(20);
        const bool enabled = st.snap.can_play;
        const bool hot = enabled && st.hover == kHitPlayPause;
        const bool down = enabled && st.pressed == kHitPlayPause;
        const bool playing = st.snap.player_state == PlayerState::Playing;
        if (!enabled) {
            c.fill_circle(pcx, pcy, radius,
                          blend_color(theme.bg, theme.text, theme.dark ? 0.12 : 0.08));
            c.text(fonts.icons_play, glyph::kPlay, pr, DT_CENTER, style_disabled(theme));
        } else {
            if (down) {
                c.fill_circle(pcx, pcy, radius + S(2), style_accent_glow(theme, 0.22));
                c.fill_circle(pcx, pcy, radius, style_accent_pressed(theme));
            } else if (hot) {
                c.fill_circle(pcx, pcy, radius + S(4), style_accent_glow(theme, 0.14));
                c.fill_circle(pcx, pcy, radius + S(2), style_accent_glow(theme, 0.26));
                c.fill_circle(pcx, pcy, radius, style_accent_hover(theme));
            } else {
                c.fill_circle(pcx, pcy, radius, theme.accent);
            }
            c.text(fonts.icons_play, playing ? glyph::kPause : glyph::kPlay, pr, DT_CENTER,
                   theme.on_accent);
        }
    }

    // Controls-row edges: Shuffle at the left content border (transport
    // toggle look, absent on radio) and the speaker button at the right
    // border, which opens the volume popover.
    if (st.rc_shuffle.right > st.rc_shuffle.left) {
        const RECT r = shifted(st, st.rc_shuffle);
        const bool on = st.snap.shuffle;
        const bool hot = st.hover == kHitShuffle && st.pressed != kHitShuffle;
        const bool down = st.pressed == kHitShuffle;
        if (on) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(ui_metrics::kRadiusHover),
                         down ? style_accent_pressed(theme)
                              : hot ? style_accent_hover(theme) : theme.accent);
        } else if (hot) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(ui_metrics::kRadiusHover),
                         style_hover_fill(theme));
        } else if (down) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(ui_metrics::kRadiusHover),
                         style_press_fill(theme));
        }
        c.text(fonts.icons, glyph::kShuffle, r, DT_CENTER, on ? theme.on_accent : theme.text2);
    }
    {
        const RECT r = shifted(st, st.rc_volume_icon);
        const int vol = std::clamp(st.volume_dragging ? st.drag_volume : st.snap.volume, 0, 100);
        const bool muted = st.volume_dragging ? (vol == 0) : st.snap.muted;
        const bool hot = st.hover == kHitVolumeButton && st.pressed != kHitVolumeButton;
        const bool down = st.pressed == kHitVolumeButton;
        const bool open = st.volume_popover_open;
        if (open) {
            // Active while its popover is open, like a toggled transport button.
            c.round_fill(r.left, r.top, r.right, r.bottom, S(ui_metrics::kRadiusHover),
                         down ? style_accent_pressed(theme)
                              : hot ? style_accent_hover(theme) : theme.accent);
        } else if (hot) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(ui_metrics::kRadiusHover),
                         style_hover_fill(theme));
        } else if (down) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(ui_metrics::kRadiusHover),
                         style_press_fill(theme));
        }
        const COLORREF glyph_color =
            (open || down) ? theme.on_accent : (muted ? theme.text2 : theme.text);
        // Muted uses the system icon font's mute glyph (E74F), no drawn slash.
        c.text(fonts.icons, muted ? L"\uE74F" : glyph::kVolume, r, DT_CENTER, glyph_color);
    }

    // Open row.
    {
        const RECT r = shifted(st, st.rc_rows[0]);
        if (st.hover == kRowOpen) {
            c.round_fill(r.left, r.top + S(3), r.right, r.bottom - S(3),
                         S(ui_metrics::kRadiusHover), style_hover_card(theme));
        }
        c.text(fonts.icons, L"\uE8A7",
               RECT{ st.content_left, r.top, st.content_left + S(24), r.bottom }, DT_LEFT,
               theme.text2);
        c.text(fonts.body, L"Open LightMusic",
               RECT{ st.content_left + S(30), r.top, r.right - S(10), r.bottom },
               DT_LEFT | DT_END_ELLIPSIS, theme.text);
    }

    // Volume popover: percent, vertical slider filling upward, mute button.
    // Drawn last so it overlays the card content inside this same panel.
    if (st.volume_popover_open) {
        const RECT pop = shifted(st, st.rc_volume_popover);
        const int vol = std::clamp(st.volume_dragging ? st.drag_volume : st.snap.volume, 0, 100);
        // Soft, even shadow: stepped rounded layers growing outward and
        // downward (Canvas fills are opaque, so blended steps toward the
        // text tone instead of alpha). The farthest layer ends exactly at
        // the speaker's top edge, so the button below stays fully visible.
        struct ShadowLayer {
            int grow;
            int yoff;
            float t;
        };
        const ShadowLayer shadow_layers[] = { { 2, 2, 0.04f }, { 1, 1, 0.08f }, { 1, 0, 0.13f } };
        for (const ShadowLayer& layer : shadow_layers) {
            const int g = S(layer.grow);
            const int yo = S(layer.yoff);
            c.round_fill(pop.left - g, pop.top - g + yo, pop.right + g,
                         pop.bottom + g + yo, S(10) + g,
                         blend_color(theme.card, theme.text, layer.t));
        }
        c.round_fill(pop.left, pop.top, pop.right, pop.bottom, S(10), theme.card);
        c.ring(pop.left, pop.top, pop.right, pop.bottom, S(10), std::max(1, S(1)), theme.border,
               theme.card);
        c.text(fonts.small_strong, std::to_wstring(vol) + L"%",
               shifted(st, st.rc_volume_percent), DT_CENTER, theme.text);
        const RECT track = shifted(st, st.rc_volume_track);
        const int tr_r = std::max(1, static_cast<int>((track.right - track.left) / 2));
        c.round_fill(track.left, track.top, track.right, track.bottom, tr_r, theme.track);
        const double frac = vol / 100.0;
        const int fill_top =
            track.bottom - static_cast<int>((track.bottom - track.top) * frac);
        if (fill_top < track.bottom)
            c.round_fill(track.left, fill_top, track.right, track.bottom, tr_r, theme.accent);
        const int knob_outer =
            (st.dragging == kHitVolume || st.hover == kHitVolume) ? S(8) : S(7);
        c.fill_circle((track.left + track.right) / 2, fill_top, knob_outer, theme.accent);
        c.fill_circle((track.left + track.right) / 2, fill_top, S(3), theme.bg);
    }

    // Thin scrollbar only when the work area clamps the panel height.
    if (st.scroll_max > 0) {
        c.round_fill(w - S(6), S(4), w - S(2), h - S(4), S(2),
                     blend_color(theme.card, theme.border, 0.6));
        const RECT th = scroll_thumb(st);
        c.round_fill(th.left, th.top, th.right, th.bottom, S(2),
                     blend_color(theme.text2, theme.card, 0.35));
    }
    c.end(0, 0);
}

void close_panel(PanelState& st)
{
    if (st.done)
        return;
    st.done = true;
    if (st.hwnd)
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
}

void activate_hit(PanelState& st, int hit)
{
    switch (hit) {
    case kHitPrev:
        if (st.cb.prev)
            st.cb.prev();
        break;
    case kHitPlayPause:
        if (st.cb.toggle_play_pause)
            st.cb.toggle_play_pause();
        break;
    case kHitNext:
        if (st.cb.next)
            st.cb.next();
        break;
    case kHitShuffle:
        if (st.cb.toggle_shuffle)
            st.cb.toggle_shuffle();
        break;
    case kHitVolumeButton:
        // Closed: the speaker opens the popover. Open: it toggles mute.
        if (st.volume_popover_open) {
            if (st.cb.toggle_mute)
                st.cb.toggle_mute();
        } else {
            st.volume_popover_open = true;
        }
        break;
    case kRowOpen:
        st.chosen = TrayPanelRow::Open;
        st.done = true;
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    case kHitLiked: {
        // Close first; the caller replays the Player-chip liked action
        // (add, or open the selector when already liked) at this anchor.
        POINT anchor{ st.rc_liked.left, st.rc_liked.top - st.scroll_y };
        ClientToScreen(st.hwnd, &anchor);
        st.liked_anchor_screen = anchor;
        st.chosen = TrayPanelRow::Liked;
        st.done = true;
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    case kHitTitle:
    case kHitOrigin:
        st.chosen = TrayPanelRow::OpenOrigin;
        st.done = true;
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    default:
        return;
    }
    refresh_snapshot(st);
    if (st.hwnd)
        InvalidateRect(st.hwnd, nullptr, FALSE);
}

void commit_volume(PanelState& st)
{
    st.dragging = kHitNone;
    st.volume_dragging = false;
    if (st.cb.set_volume)
        st.cb.set_volume(st.drag_volume, true);
    refresh_snapshot(st);
    if (st.hwnd)
        InvalidateRect(st.hwnd, nullptr, FALSE);
}

// Seek commits once on release (transport semantics: preview while
// dragging, seek at the release point), then keeps painting the committed
// target until the reported position catches up.
void commit_seek(PanelState& st, int release_x)
{
    const double frac = slider_fraction_at(release_x, st.rc_seek_track);
    st.dragging = kHitNone;
    st.drag_seek_fraction = -1.0;
    refresh_snapshot(st);
    if (seek_enabled(st.snap) && st.snap.duration_sec > 0.0) {
        st.seek_preview_fraction = std::clamp(frac, 0.0, 1.0);
        st.seek_preview_duration = st.snap.duration_sec;
        st.seek_preview_deadline = GetTickCount64() + 10000;
        if (st.cb.seek_to)
            st.cb.seek_to(st.seek_preview_fraction * st.snap.duration_sec);
    }
    refresh_snapshot(st);
    if (st.hwnd)
        InvalidateRect(st.hwnd, nullptr, FALSE);
}

LRESULT CALLBACK panel_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    PanelState* st = reinterpret_cast<PanelState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<PanelState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return TRUE;
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wparam, lparam);

    switch (msg) {
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, st->hover == kHitTitle || st->hover == kHitOrigin ||
                                               st->hover == kHitLiked || st->hover == kHitShuffle ||
                                                st->hover == kHitVolumeButton
                                           ? IDC_HAND
                                           : IDC_ARROW));
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_ACTIVATE:
        if (st->armed && LOWORD(wparam) == WA_INACTIVE && !st->done) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (st->armed && !st->done && reinterpret_cast<HWND>(lparam) != hwnd) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        paint_panel(*st, dc, rc.right - rc.left, rc.bottom - rc.top);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        SetCursor(LoadCursorW(nullptr, st->hover == kHitTitle || st->hover == kHitOrigin ||
                                               st->hover == kHitLiked || st->hover == kHitShuffle ||
                                                st->hover == kHitVolumeButton
                                           ? IDC_HAND
                                           : IDC_ARROW));
        if (st->dragging == kHitScrollbar) {
            scroll_drag(*st, pt.y);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (st->dragging == kHitVolume) {
            const int v = volume_from_y(*st, pt.y + st->scroll_y);
            if (v != st->drag_volume) {
                st->drag_volume = v;
                if (st->cb.set_volume)
                    st->cb.set_volume(v, false);
                refresh_snapshot(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (st->dragging == kHitSeek) {
            const double frac = slider_fraction_at(pt.x, st->rc_seek_track);
            if (std::abs(frac - st->drag_seek_fraction) > 0.001) {
                st->drag_seek_fraction = frac;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        const int hit = panel_hit(*st, pt);
        if (hit != st->hover) {
            st->hover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (st->volume_popover_open) {
            const int hit0 = panel_hit(*st, pt);
            if (hit0 != kHitVolume && hit0 != kHitVolumeButton) {
                // Click outside closes only the popover, not the panel.
                st->volume_popover_open = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        const int hit = panel_hit(*st, pt);
        if (hit == kHitScrollbar) {
            const RECT th = scroll_thumb(*st);
            if (point_in(th, pt)) {
                st->scroll_drag_off = pt.y - th.top;
            } else {
                st->scroll_drag_off = (th.bottom - th.top) / 2;
                scroll_drag(*st, pt.y);
            }
            st->dragging = kHitScrollbar;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit == kHitSeek) {
            st->dragging = kHitSeek;
            st->drag_seek_fraction = slider_fraction_at(pt.x, st->rc_seek_track);
            st->seek_preview_fraction = -1.0;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (hit == kHitVolume) {
            st->dragging = kHitVolume;
            st->volume_dragging = true;
            st->drag_volume = volume_from_y(*st, pt.y + st->scroll_y);
            if (st->cb.set_volume)
                st->cb.set_volume(st->drag_volume, false);
            refresh_snapshot(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        st->pressed = hit;
        if (hit != kHitNone)
            InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        RECT cr{};
        GetClientRect(hwnd, &cr);
        if (!point_in(cr, pt)) {
            close_panel(*st);
            return 0;
        }
        if (st->dragging == kHitScrollbar) {
            st->dragging = kHitNone;
            return 0;
        }
        if (st->dragging == kHitVolume) {
            commit_volume(*st);
            return 0;
        }
        if (st->dragging == kHitSeek) {
            commit_seek(*st, pt.x);
            return 0;
        }
        const int hit = panel_hit(*st, pt);
        const int pressed = st->pressed;
        st->pressed = kHitNone;
        if (hit != kHitNone && hit == pressed) {
            activate_hit(*st, hit);
        } else {
            st->hover = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_RBUTTONUP:
    case WM_MBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        RECT cr{};
        GetClientRect(hwnd, &cr);
        if (!point_in(cr, pt))
            close_panel(*st);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        ScreenToClient(hwnd, &pt);
        const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
        const int wheel_hit = panel_hit(*st, pt);
        if (wheel_hit == kHitVolume || wheel_hit == kHitVolumeButton) {
            const int cur = st->snap.volume;
            const int next = snap_step(cur + (delta > 0 ? 5 : -5), 5, 0, 100);
            if (next != cur) {
                if (st->cb.set_volume)
                    st->cb.set_volume(next, true);
                refresh_snapshot(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (st->scroll_max > 0) {
            scroll_set(*st, st->scroll_y + (delta > 0 ? -st->s(48) : st->s(48)));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == kTimerPoll) {
            if (refresh_snapshot(*st))
                InvalidateRect(hwnd, nullptr, FALSE);
        } else if (wparam == kTimerWatch) {
            if (st->armed && !st->done && GetForegroundWindow() != hwnd &&
                GetCapture() != hwnd) {
                st->done = true;
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            if (st->volume_popover_open) {
                st->volume_popover_open = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        } else if (wparam == VK_SPACE) {
            if (st->snap.can_play && st->cb.toggle_play_pause) {
                st->cb.toggle_play_pause();
                refresh_snapshot(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } else if (st->scroll_max > 0) {
            if (wparam == VK_UP || wparam == VK_PRIOR)
                scroll_set(*st, st->scroll_y - (wparam == VK_PRIOR ? st->s(200) : st->s(48)));
            else if (wparam == VK_DOWN || wparam == VK_NEXT)
                scroll_set(*st, st->scroll_y + (wparam == VK_NEXT ? st->s(200) : st->s(48)));
            else if (wparam == VK_HOME)
                scroll_set(*st, 0);
            else if (wparam == VK_END)
                scroll_set(*st, st->scroll_max);
            else
                return 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_CLOSE:
        st->done = true;
        ReleaseCapture();
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, kTimerPoll);
        KillTimer(hwnd, kTimerWatch);
        st->done = true;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

bool register_panel_class()
{
    static bool registered = false;
    if (registered)
        return true;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = panel_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kTrayPanelClass;
    if (!RegisterClassExW(&wc))
        return false;
    registered = true;
    return true;
}

} // namespace

TrayPanelRow show_tray_panel(const Theme& theme, const UiFonts& fonts, int dpi,
                             const TrayPanelCallbacks& callbacks, POINT* liked_anchor_screen)
{
    static bool open = false;
    if (open || !callbacks.snapshot)
        return TrayPanelRow::None;
    if (!register_panel_class())
        return TrayPanelRow::None;

    PanelState st;
    st.theme = theme;
    st.fonts = fonts;
    st.dpi = dpi > 0 ? dpi : 96;
    st.cb = callbacks;
    st.hover = kHitNone;
    st.pressed = kHitNone;
    st.dragging = kHitNone;
    // Album art decodes on the CoverArt worker; repaint when it lands.
    st.cover_art.set_on_ready([&st]() {
        if (st.hwnd)
            InvalidateRect(st.hwnd, nullptr, FALSE);
    });
    st.snap = st.cb.snapshot();
    panel_layout(st); // layout depends on the initial snapshot (track rows)
    st.drag_volume = st.snap.volume;

    POINT anchor{};
    GetCursorPos(&anchor);
    RECT work{};
    HMONITOR mon = MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    } else if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    int max_h = (work.bottom - work.top) - st.s(24);
    if (max_h < st.s(200))
        max_h = work.bottom - work.top;
    if (st.height > max_h) {
        st.height = max_h;
        st.scroll_max = st.content_h - st.height;
        st.scroll_y = 0;
    }

    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kTrayPanelClass, L"LightMusic",
                                WS_POPUP | WS_CLIPCHILDREN, 0, 0, st.width, st.height, nullptr,
                                nullptr, GetModuleHandleW(nullptr), &st);
    if (!hwnd)
        return TrayPanelRow::None;
    open = true;
    apply_window_theme(hwnd, theme);
    // Prefer the DWM corner preference (Win11); clip with a rounded region
    // only where DWM does not honour it.
    if (!apply_rounded_corners(hwnd)) {
        if (HRGN rgn = CreateRoundRectRgn(0, 0, st.width + 1, st.height + 1, st.s(24), st.s(24)))
            SetWindowRgn(hwnd, rgn, TRUE);
    }

    const int margin = st.s(8);
    int x = work.right - st.width - margin;
    int y = work.bottom - st.height - margin;
    if (x < work.left)
        x = work.left;
    if (x + st.width > work.right)
        x = work.right - st.width;
    if (y < work.top)
        y = work.top;
    if (y + st.height > work.bottom)
        y = work.bottom - st.height;

    SetWindowPos(hwnd, HWND_TOPMOST, x, y, st.width, st.height, SWP_SHOWWINDOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    SetCapture(hwnd);
    st.armed = true;
    SetTimer(hwnd, kTimerPoll, 200, nullptr);
    SetTimer(hwnd, kTimerWatch, 200, nullptr);
    InvalidateRect(hwnd, nullptr, FALSE);
    UpdateWindow(hwnd);

    MSG msg{};
    bool saw_quit = false;
    UINT quit_code = 0;
    while (!st.done) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0) {
                saw_quit = true;
                quit_code = static_cast<UINT>(msg.wParam);
            }
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    ReleaseCapture();
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    open = false;
    if (liked_anchor_screen)
        *liked_anchor_screen = st.liked_anchor_screen;
    if (saw_quit)
        PostQuitMessage(static_cast<int>(quit_code));
    return st.chosen;
}
