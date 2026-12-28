#include "transport.h"
#include <algorithm>
#include <cmath>
#include "app_icon.h"
#include "format.h"
#include "playback_rules.h"
#include "row_paint.h"

Transport::~Transport() { if (fallback_icon_) DestroyIcon(fallback_icon_); }
int Transport::snap_volume(int volume) { return snap_step(volume, 5, 0, 100); }
void Transport::set_dpi(int dpi) { dpi_ = dpi > 0 ? dpi : 96; relayout(); }
void Transport::set_bounds(const RECT& bounds) {
    if (bounds.left == bounds_.left && bounds.top == bounds_.top && bounds.right == bounds_.right && bounds.bottom == bounds_.bottom) { return; } bounds_ = bounds; relayout();
}
void Transport::set_live(bool live) { if (live_ == live) return; live_ = live; relayout(); }
void Transport::set_player_mode(bool on) { if (player_mode_ == on) return; player_mode_ = on; relayout(); }

void Transport::relayout() { rc_prev_ = rc_play_ = rc_next_ = RECT{};
    rc_shuffle_ = rc_repeat_ = rc_queue_ = RECT{}; rc_volume_icon_ = rc_volume_hit_ = rc_volume_line_ = RECT{};
    rc_title_ = rc_elapsed_ = rc_seek_hit_ = rc_seek_line_ = rc_total_ = rc_info_ = RECT{}; rc_now_playing_ = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top) return;

    auto S = [this](int v) { return MulDiv(v, dpi_, 96); }; const int left = bounds_.left, right = bounds_.right, top = bounds_.top, margin = S(16), gap = S(16);
    // Right cluster, right to left: volume slider, speaker, queue toggle; vertically
    // centred on the bar (logical height 92).
    const int cy_right = top + S(46); int r = right - margin; rc_volume_line_ = { r - S(108), cy_right - S(10), r, cy_right + S(10) };
    r = rc_volume_line_.left - S(8); rc_volume_icon_ = { r - S(24), cy_right - S(12), r, cy_right + S(12) };
    rc_volume_hit_ = { rc_volume_icon_.left - S(4), cy_right - S(14), rc_volume_line_.right + S(8), cy_right + S(14) }; r = rc_volume_icon_.left - S(12);
    // Queue toggle only exists in Full mode; keep the right cluster footprint stable
    // in Player mode so the centred controls do not jump.
    if (!player_mode_) { rc_queue_ = { r - S(32), cy_right - S(16), r, cy_right + S(16) }; } const int right_block_left = r - S(32);

    // Centred column: responsive width, clamped so it never overlaps the right
    // cluster or squeezes the now-playing block out of existence.
    const int center_w = S(std::clamp(MulDiv(right - left, 96, dpi_) * 36 / 100, 380, 560));
    const int cx = (left + right) / 2, col_max_right = right_block_left - gap; const int col_min_left = left + margin + S(160) + gap;
    int col_left = cx - center_w / 2, col_right = col_left + center_w; if (col_right > col_max_right) {
        col_right = col_max_right; col_left = std::max(col_min_left, col_right - center_w);
    } else if (col_left < col_min_left) {
        col_left = col_min_left; col_right = std::min(col_max_right, col_left + center_w);
    }

    // Transport cluster is strictly symmetric around cx: PlayPause on cx, Prev/Next
    // at equal distances, Shuffle left of Prev and Repeat right of Next. Live radio
    // has no seek row, so the cluster centres vertically on the bar.
    const int cy_ctrl = top + S(live_ ? 46 : 33); rc_prev_ = { cx - S(70), cy_ctrl - S(18), cx - S(34), cy_ctrl + S(18) };
    rc_play_ = { cx - S(22), cy_ctrl - S(22), cx + S(22), cy_ctrl + S(22) }; rc_next_ = { cx + S(34), cy_ctrl - S(18), cx + S(70), cy_ctrl + S(18) };
    rc_shuffle_ = { cx - S(110), cy_ctrl - S(16), cx - S(78), cy_ctrl + S(16) }; rc_repeat_ = { cx + S(78), cy_ctrl - S(16), cx + S(110), cy_ctrl + S(16) };

    // Seek row under the transport buttons: elapsed, slider, total.
    const int seek_top = top + S(66), seek_bottom = top + S(82); rc_elapsed_ = { col_left, seek_top, col_left + S(48), seek_bottom };
    rc_seek_hit_ = { col_left + S(60), seek_top, std::max(col_left + S(60), col_right - S(60)), seek_bottom }; rc_seek_line_ = rc_seek_hit_;
    rc_total_ = { col_right - S(48), seek_top, col_right, seek_bottom };

    // Left block: now-playing title/artist over output info / status.
    const int left_block_right = std::max(left + margin, col_left - gap); rc_title_ = { left + margin, top + S(26), left_block_right, top + S(48) };
    rc_info_ = { left + margin, top + S(50), left_block_right, top + S(66) }; rc_now_playing_ = { left, top, left_block_right, bounds_.bottom };
}

TransportControl Transport::hit_test(POINT pt, const TransportState& state) const { (void)state; if (point_in(rc_prev_, pt)) return TransportControl::Prev;
    if (point_in(rc_play_, pt)) { return TransportControl::PlayPause; } if (point_in(rc_next_, pt)) return TransportControl::Next;
    if (point_in(rc_shuffle_, pt)) { return TransportControl::Shuffle; } if (point_in(rc_repeat_, pt)) return TransportControl::Repeat;
    // "Up next" line is clickable only when actually painted (error/status notes win).
    if (up_next_clickable(!state.up_next.empty(), !state.error.empty()) && point_in(rc_info_, pt)) return TransportControl::UpNext;
    if (!player_mode_ && point_in(rc_queue_, pt)) return TransportControl::Queue;
    if (point_in(rc_volume_icon_, pt)) { return TransportControl::VolumeIcon; } if (point_in(rc_volume_line_, pt)) return TransportControl::VolumeTrack;
    if (!state.live && point_in(rc_seek_hit_, pt)) { return TransportControl::SeekTrack; } return TransportControl::None;
}

bool Transport::in_seek_hit(POINT pt) const { return point_in(rc_seek_hit_, pt); }
bool Transport::in_volume_hit(POINT pt) const { return point_in(rc_volume_hit_, pt); }

RECT Transport::progress_rect() const { if (rc_seek_line_.right <= rc_seek_line_.left) return RECT{};
    const int pad = MulDiv(12, dpi_, 96), controls_pad = MulDiv(5, dpi_, 96);
    // Keep the dirty row below the transport buttons (including the play button
    // hover halo) so partial progress repaints never clip the buttons.
    const int top = std::max(rc_seek_line_.top - pad, rc_play_.bottom + controls_pad);
    return RECT{ rc_elapsed_.left - pad, top, rc_total_.right + pad, rc_seek_line_.bottom + pad };
}

double Transport::seek_fraction_at(int x) const { return slider_fraction_at(x, rc_seek_line_); }
int Transport::volume_at_x(int x) const { if (rc_volume_line_.right <= rc_volume_line_.left) return 0;
    return snap_volume(static_cast<int>(std::lround(slider_fraction_at(x, rc_volume_line_) * 100.0)));
}
void Transport::set_artwork_ready_callback(std::function<void()> callback) { cover_art_.set_on_ready(std::move(callback)); }

void Transport::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const TransportState& state,
                      TransportControl hover, TransportControl pressed, bool dragging_seek,
                      bool dragging_volume, bool show_volume_indicator, double drag_seek_fraction) const {
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top) { return; } auto S = [&canvas](int v) { return canvas.s(v); };
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right, bounds_.bottom, theme.bg); const bool playing = state.player_state == PlayerState::Playing;

    // Prev / Next: accent-tinted rounded glow pill on hover, solid pressed accent
    // with on_accent glyph while held.
    auto transport_button = [&](const RECT& r, const wchar_t* glyph_text, bool enabled, TransportControl id) {
        const bool hot = enabled && hover == id && pressed != id, down = enabled && pressed == id;
        COLORREF fg = enabled ? theme.text : style_disabled(theme); paint_round_button_glow(canvas, theme, r, hot, down, fg);
        canvas.text(fonts.icons_large, glyph_text, r, DT_CENTER, fg);
    };
    transport_button(rc_prev_, glyph::kPrev, state.has_queue, TransportControl::Prev); transport_button(rc_next_, glyph::kNext, state.has_queue, TransportControl::Next);

    // Play / Pause: largest accent circle, multi-ring halo on hover.
    { const int pcx = (rc_play_.left + rc_play_.right) / 2, pcy = (rc_play_.top + rc_play_.bottom) / 2;
        paint_play_circle(canvas, theme, pcx, pcy, S(22), hover == TransportControl::PlayPause, pressed == TransportControl::PlayPause);
        canvas.text(fonts.icons_play, playing ? glyph::kPause : glyph::kPlay, rc_play_, DT_CENTER, theme.on_accent);
    }

    // Shuffle / Repeat / Queue toggles.
    auto toggle_button = [&](const RECT& r, const wchar_t* glyph_text, bool active, TransportControl id) {
        COLORREF fg = theme.text, fill = theme.bg; bool has_fill = false; if (active) {
            fg = theme.on_accent; has_fill = true; fill = pressed == id ? style_accent_pressed(theme) : (hover == id ? style_accent_hover(theme) : theme.accent);
        } else if (pressed == id) {
            has_fill = true; fill = style_press_fill(theme);
        } else if (hover == id) {
            has_fill = true; fill = style_hover_fill(theme);
        }
        if (has_fill) { canvas.round_fill(r.left, r.top, r.right, r.bottom, S(8), fill); } canvas.text(fonts.icons_large, glyph_text, r, DT_CENTER, fg);
    };
    toggle_button(rc_shuffle_, glyph::kShuffle, state.shuffle, TransportControl::Shuffle);
    toggle_button(rc_repeat_, state.repeat == RepeatMode::One ? glyph::kRepeatOne : glyph::kRepeatAll,
                  state.repeat != RepeatMode::Off, TransportControl::Repeat);
    if (!state.player_mode) toggle_button(rc_queue_, glyph::kQueue, state.queue_view, TransportControl::Queue);

    // Now playing: optional 44x44 cover card followed by title semibold + artist
    // muted. Artwork availability is runtime per-track, so the effective text rects
    // are derived here from the base layout rects; without artwork layout is unchanged.
    RECT title_area = rc_title_, info_area = rc_info_; if (state.has_track && !state.now_art_path.empty()) {
        const int cover_edge = S(44), title_left = rc_title_.left, title_right = rc_title_.right;
        if (title_right - title_left >= S(120) && (bounds_.bottom - bounds_.top) >= cover_edge + S(16)) {
            // Vertically centered on the now-playing block, clamped inside the bar.
            const int block_cy = (rc_title_.top + rc_info_.bottom) / 2, min_top = bounds_.top + S(8);
            const int max_top = std::max<int>(min_top, bounds_.bottom - S(8) - cover_edge); const int cover_top = std::clamp(block_cy - cover_edge / 2, min_top, max_top);
            const RECT cover_rect{ title_left, cover_top, title_left + cover_edge, cover_top + cover_edge }; const int edge_px = cover_rect.right - cover_rect.left;
            const bool cover_in_clip = cover_rect.right > canvas.origin_x() && cover_rect.left < canvas.origin_x() + canvas.width() &&
                                       cover_rect.bottom > canvas.origin_y() && cover_rect.top < canvas.origin_y() + canvas.height();
            const bool has_art = cover_art_.has_art(state.now_art_path, edge_px); bool shown = has_art; if (has_art && cover_in_clip) {
                shown = cover_art_.paint(canvas, theme, state.now_art_path, cover_rect, 4);
            } else if (!has_art && cover_in_clip) {
                // No embedded/sidecar art: show the themed app icon (cached per accent + size).
                if (!fallback_icon_ || fallback_accent_ != theme.accent || fallback_px_ != edge_px) {
                    if (fallback_icon_) { DestroyIcon(fallback_icon_); } fallback_icon_ = create_themed_app_icon(theme, edge_px);
                    fallback_accent_ = theme.accent; fallback_px_ = edge_px;
                }
                if (fallback_icon_) { canvas.sync_gdi();
                    DrawIconEx(canvas.dc(), cover_rect.left - canvas.origin_x(), cover_rect.top - canvas.origin_y(),
                               fallback_icon_, edge_px, edge_px, 0, nullptr, DI_NORMAL);
                    GdiFlush(); shown = true;
                }
            }
            if (shown) { const int shift = cover_edge + S(10), new_title_left = std::min(title_left + shift, title_right);
                title_area = { new_title_left, rc_title_.top, std::max(new_title_left, title_right), rc_title_.bottom };
                const int info_left = rc_info_.left, info_right = rc_info_.right, new_info_left = std::min(info_left + shift, info_right);
                info_area = { new_info_left, rc_info_.top, std::max(new_info_left, info_right), rc_info_.bottom };
            }
        }
    }

    std::wstring info_text = state.info_line; if (!state.up_next.empty()) {
        info_text = state.up_next; if (!state.info_line.empty()) info_text += L" \u00B7 " + state.info_line;
    }
    bool artist_inline = false;
    { const int avail = title_area.right - title_area.left; int title_end_x = title_area.left;
        if (state.now_title.empty()) { canvas.text(fonts.body, L"Nothing playing", title_area, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        } else {
            const SIZE ts = canvas.text_size(fonts.body_strong, state.now_title); const int tw = std::min<int>(ts.cx, std::max(0, avail));
            if (!state.now_artist.empty()) { const SIZE as = canvas.text_size(fonts.body, state.now_artist);
                artist_inline = static_cast<int>(ts.cx) + S(20) + static_cast<int>(as.cx) <= avail; if (!artist_inline) {
                    // Larger font sizes: keep the title readable and move the artist
                    // onto the info line with the format details.
                    info_text = state.now_artist; if (!state.up_next.empty()) info_text += L" \u00B7 " + state.up_next;
                    if (!state.info_line.empty()) info_text += L" \u00B7 " + state.info_line;
                }
            }
            if (artist_inline) { RECT title_rect{ title_area.left, title_area.top, title_area.left + tw + S(1), title_area.bottom };
                canvas.text(fonts.body_strong, state.now_title, title_rect, DT_LEFT | DT_END_ELLIPSIS, theme.text);
                RECT artist_rect{ title_area.left + tw + S(12), title_area.top, title_area.right, title_area.bottom };
                canvas.text(fonts.body, state.now_artist, artist_rect, DT_LEFT | DT_END_ELLIPSIS, theme.text2); const SIZE as = canvas.text_size(fonts.body, state.now_artist);
                const int shown_artist = std::min<int>(as.cx, std::max(0, static_cast<int>(artist_rect.right - artist_rect.left)));
                title_end_x = title_area.left + tw + S(12) + shown_artist;
            } else {
                canvas.text(fonts.body_strong, state.now_title, title_area, DT_LEFT | DT_END_ELLIPSIS, theme.text); title_end_x = title_area.left + tw;
            }
        }
        if (state.now_liked && !state.now_title.empty()) { const int sz = S(16), check_left = title_end_x + S(8);
            if (check_left + sz <= title_area.right) { const int top = (title_area.top + title_area.bottom) / 2 - sz / 2;
                canvas.round_fill(check_left, top, check_left + sz, top + sz, sz / 2, theme.accent); RECT cr{ check_left, top, check_left + sz, top + sz };
                canvas.text(fonts.icons_small, glyph::kCheck, cr, DT_CENTER, theme.on_accent);
            }
        }
    }

    // Seek row (hidden while a live stream is playing: no duration/seek).
    if (!state.live) { const bool seek_enabled = state.player_state != PlayerState::Stopped && state.duration_sec > 0.0;
        double frac = 0.0, shown_pos = state.position_sec;
        // While dragging (and briefly after committing) show the seek target instead of
        // the reported position so the thumb never jumps back before decoder relaunch.
        if (drag_seek_fraction >= 0.0 && state.duration_sec > 0.0) { frac = std::clamp(drag_seek_fraction, 0.0, 1.0); shown_pos = frac * state.duration_sec;
        } else if (seek_enabled) {
            frac = std::clamp(state.position_sec / state.duration_sec, 0.0, 1.0);
        }
        canvas.text(fonts.time, format_duration(seek_enabled ? shown_pos : 0.0), rc_elapsed_, DT_RIGHT, seek_enabled ? theme.text : theme.text2);
        canvas.text(fonts.time, format_duration(state.has_track ? state.duration_sec : 0.0), rc_total_, DT_LEFT, theme.text2);
        const int l = rc_seek_line_.left, r = rc_seek_line_.right, cy = (rc_seek_line_.top + rc_seek_line_.bottom) / 2, half = S(2);
        const RECT track{ l, cy - half, r, cy + half };
        if (seek_enabled && r > l)
            paint_slider(canvas, theme, track, frac, true, dragging_seek || hover == TransportControl::SeekTrack, false);
        else if (r > l)
            paint_slider(canvas, theme, track, 0.0, false, false, false);
    }

    // Output info / inline error. Live streams show a compact LIVE badge followed by
    // the stream format details.
    const TransportInfoSlot info_slot = resolve_transport_info_slot(
        !state.error.empty(), !state.up_next.empty(), !state.status.empty(), state.live, !info_text.empty());
    switch (info_slot) {
    case TransportInfoSlot::Error:
        canvas.text(fonts.small_strong, state.error, info_area, DT_LEFT | DT_END_ELLIPSIS, theme.bad); break;
    case TransportInfoSlot::UpNext:
        canvas.text(fonts.small, info_text, info_area, DT_LEFT | DT_END_ELLIPSIS, theme.text2); break;
    case TransportInfoSlot::StatusNote:
        canvas.text(fonts.small_strong, state.status, info_area, DT_LEFT | DT_END_ELLIPSIS, theme.accent); break;
    case TransportInfoSlot::LiveBadge: { const RECT badge = paint_live_badge(canvas, theme, fonts, info_area);
        if (!info_text.empty()) { RECT text_rect{ badge.right + S(8), info_area.top, info_area.right, info_area.bottom };
            if (text_rect.right > text_rect.left)
                canvas.text(fonts.small, info_text, text_rect, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        }
        break;
    }
    case TransportInfoSlot::InfoLine:
        if (!info_text.empty()) { canvas.text(fonts.small, info_text, info_area, DT_LEFT | DT_END_ELLIPSIS, theme.text2); } break;
    }

    // Volume: speaker glyph + 5-step slider with tick marks.
    const int vol = snap_volume(state.volume);
    {
        if (pressed == TransportControl::VolumeIcon)
            canvas.round_fill(rc_volume_icon_.left, rc_volume_icon_.top, rc_volume_icon_.right, rc_volume_icon_.bottom, S(8), style_press_fill(theme));
        else if (hover == TransportControl::VolumeIcon)
            canvas.round_fill(rc_volume_icon_.left, rc_volume_icon_.top, rc_volume_icon_.right, rc_volume_icon_.bottom, S(8), style_hover_fill(theme));
        canvas.text(fonts.icons_large, glyph::kVolume, rc_volume_icon_, DT_CENTER, vol == 0 ? theme.text2 : theme.text);
        const int l = rc_volume_line_.left, r = rc_volume_line_.right, cy = (rc_volume_line_.top + rc_volume_line_.bottom) / 2, half = S(2);
        const RECT track{ l, cy - half, r, cy + half }; paint_slider(canvas, theme, track, vol / 100.0, true, dragging_volume || hover == TransportControl::VolumeTrack, true);
    }

    // Keep the top edge crisp even where a halo approaches it.
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right, bounds_.top + std::max(1, S(1)), theme.border);

    // Floating percentage pill above the volume thumb, clamped inside the bar.
    if (show_volume_indicator) { const std::wstring label = std::to_wstring(vol) + L"%"; const SIZE ts = canvas.text_size(fonts.small_strong, label);
        const int pill_h = S(22), pill_w = std::max(S(40), static_cast<int>(ts.cx) + S(16)); const int min_x = bounds_.left + S(8);
        const int px = std::clamp(slider_x_for_fraction(rc_volume_line_, vol / 100.0) - pill_w / 2, min_x,
                                  std::max(min_x, static_cast<int>(bounds_.right) - S(8) - pill_w));
        const int min_y = bounds_.top + S(4);
        const int py = std::clamp(static_cast<int>(rc_volume_line_.top) - S(2) - pill_h, min_y,
                                  std::max(min_y, static_cast<int>(bounds_.bottom) - S(4) - pill_h));
        RECT pill{ px, py, px + pill_w, py + pill_h }; canvas.round_fill(px, py, px + pill_w, py + pill_h, pill_h / 2, theme.accent);
        canvas.text(fonts.small_strong, label, pill, DT_CENTER, theme.on_accent);
    }
}
