#include "tray_panel_internal.h"

#include <algorithm>
#include <cmath>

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
