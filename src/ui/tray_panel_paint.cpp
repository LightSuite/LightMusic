#include "tray_panel_internal.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace {

RECT shifted(const PanelState& st, RECT r)
{
    r.top -= st.scroll_y;
    r.bottom -= st.scroll_y;
    return r;
}

} // namespace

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

    auto chip_fill = [&](const RECT& r, bool active, bool hot, bool down) {
        if (active) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(8),
                         down ? style_accent_pressed(theme)
                              : hot ? style_accent_hover(theme) : theme.accent);
        } else if (hot) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(8), style_hover_fill(theme));
        } else if (down) {
            c.round_fill(r.left, r.top, r.right, r.bottom, S(8), style_press_fill(theme));
        }
    };

    // Controls-row edges: Shuffle at the left content border (transport
    // toggle look, absent on radio) and the speaker button at the right
    // border, which opens the volume popover.
    if (st.rc_shuffle.right > st.rc_shuffle.left) {
        const RECT r = shifted(st, st.rc_shuffle);
        const bool on = st.snap.shuffle;
        const bool hot = st.hover == kHitShuffle && st.pressed != kHitShuffle;
        const bool down = st.pressed == kHitShuffle;
        chip_fill(r, on, hot, down);
        c.text(fonts.icons, glyph::kShuffle, r, DT_CENTER, on ? theme.on_accent : theme.text2);
    }
    {
        const RECT r = shifted(st, st.rc_volume_icon);
        const int vol = std::clamp(st.volume_dragging ? st.drag_volume : st.snap.volume, 0, 100);
        const bool muted = st.volume_dragging ? (vol == 0) : st.snap.muted;
        const bool hot = st.hover == kHitVolumeButton && st.pressed != kHitVolumeButton;
        const bool down = st.pressed == kHitVolumeButton;
        const bool open = st.volume_popover_open;
        chip_fill(r, open, hot, down);
        const COLORREF glyph_color =
            (open || down) ? theme.on_accent : (muted ? theme.text2 : theme.text);
        // Muted uses the system icon font's mute glyph (E74F), no drawn slash.
        c.text(fonts.icons, muted ? L"\uE74F" : glyph::kVolume, r, DT_CENTER, glyph_color);
    }

    // Open row.
    {
        const RECT r = shifted(st, st.rc_rows[0]);
        if (st.hover == kRowOpen) {
            c.round_fill(r.left, r.top + S(1), r.right, r.bottom - S(1), S(6),
                         style_hover_card(theme));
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
