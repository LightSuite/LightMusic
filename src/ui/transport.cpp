#include "transport.h"

#include <algorithm>
#include <cmath>

#include "app_icon.h"
#include "format.h"

namespace {

bool point_in(const RECT& r, POINT pt)
{
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

} // namespace

Transport::~Transport()
{
    if (fallback_icon_)
        DestroyIcon(fallback_icon_);
}

int Transport::snap_volume(int volume)
{
    const int clamped = std::clamp(volume, 0, 100);
    return ((clamped + 2) / 5) * 5;
}

void Transport::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void Transport::set_bounds(const RECT& bounds)
{
    bounds_ = bounds;
    relayout();
}

void Transport::relayout()
{
    rc_prev_ = rc_play_ = rc_next_ = RECT{};
    rc_shuffle_ = rc_repeat_ = rc_queue_ = RECT{};
    rc_volume_icon_ = rc_volume_hit_ = rc_volume_line_ = RECT{};
    rc_title_ = rc_elapsed_ = rc_seek_hit_ = rc_seek_line_ = rc_total_ = rc_info_ = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
    const int left = bounds_.left;
    const int right = bounds_.right;
    const int top = bounds_.top;
    const int margin = S(16);
    const int gap = S(16);

    // Right cluster, right to left: volume slider, speaker, queue toggle.
    // Shuffle/Repeat live in the centre cluster next to Prev/Next.
    // Vertically centred on the bar (logical height 92).
    const int cy_right = top + S(46);
    int r = right - margin;
    rc_volume_line_ = { r - S(84), cy_right - S(10), r, cy_right + S(10) };
    r = rc_volume_line_.left - S(8);
    rc_volume_icon_ = { r - S(24), cy_right - S(12), r, cy_right + S(12) };
    rc_volume_hit_ = { rc_volume_icon_.left - S(4), cy_right - S(14),
                       rc_volume_line_.right + S(8), cy_right + S(14) };
    r = rc_volume_icon_.left - S(12);
    rc_queue_ = { r - S(32), cy_right - S(16), r, cy_right + S(16) };
    const int right_block_left = rc_queue_.left;

    // Centred column: responsive width, clamped so it never overlaps the right
    // cluster or squeezes the now-playing block out of existence.
    const int width_logical = MulDiv(right - left, 96, dpi_);
    const int center_w_logical = std::clamp(width_logical * 36 / 100, 380, 560);
    const int center_w = S(center_w_logical);
    const int cx = (left + right) / 2;
    const int col_max_right = right_block_left - gap;
    const int col_min_left = left + margin + S(160) + gap;
    int col_left = cx - center_w / 2;
    int col_right = col_left + center_w;
    if (col_right > col_max_right) {
        col_right = col_max_right;
        col_left = std::max(col_min_left, col_right - center_w);
    } else if (col_left < col_min_left) {
        col_left = col_min_left;
        col_right = std::min(col_max_right, col_left + center_w);
    }

    // Transport cluster is strictly symmetric around the bar centre:
    // PlayPause centred on cx, Prev/Next at equal distances, Shuffle just
    // left of Prev and Repeat just right of Next (standard player layout).
    const int cy_ctrl = top + S(33);
    rc_prev_ = { cx - S(70), cy_ctrl - S(18), cx - S(34), cy_ctrl + S(18) };
    rc_play_ = { cx - S(22), cy_ctrl - S(22), cx + S(22), cy_ctrl + S(22) };
    rc_next_ = { cx + S(34), cy_ctrl - S(18), cx + S(70), cy_ctrl + S(18) };
    rc_shuffle_ = { cx - S(110), cy_ctrl - S(16), cx - S(78), cy_ctrl + S(16) };
    rc_repeat_ = { cx + S(78), cy_ctrl - S(16), cx + S(110), cy_ctrl + S(16) };

    // Seek row under the transport buttons: elapsed, slider, total.
    // 11 px below the play button, 10 px above the bottom edge.
    const int seek_top = top + S(66);
    const int seek_bottom = top + S(82);
    rc_elapsed_ = { col_left, seek_top, col_left + S(48), seek_bottom };
    rc_seek_hit_ = { col_left + S(60), seek_top,
                     std::max(col_left + S(60), col_right - S(60)), seek_bottom };
    rc_seek_line_ = rc_seek_hit_;
    rc_total_ = { col_right - S(48), seek_top, col_right, seek_bottom };

    // Left block: now-playing title/artist over output info / status.
    const int left_block_right = std::max(left + margin, col_left - gap);
    rc_title_ = { left + margin, top + S(26), left_block_right, top + S(48) };
    rc_info_ = { left + margin, top + S(50), left_block_right, top + S(66) };
}

TransportControl Transport::hit_test(POINT pt, const TransportState& state) const
{
    (void)state;
    if (point_in(rc_prev_, pt))
        return TransportControl::Prev;
    if (point_in(rc_play_, pt))
        return TransportControl::PlayPause;
    if (point_in(rc_next_, pt))
        return TransportControl::Next;
    if (point_in(rc_shuffle_, pt))
        return TransportControl::Shuffle;
    if (point_in(rc_repeat_, pt))
        return TransportControl::Repeat;
    if (point_in(rc_queue_, pt))
        return TransportControl::Queue;
    if (point_in(rc_volume_icon_, pt))
        return TransportControl::VolumeIcon;
    if (point_in(rc_volume_line_, pt))
        return TransportControl::VolumeTrack;
    if (point_in(rc_seek_hit_, pt))
        return TransportControl::SeekTrack;
    return TransportControl::None;
}

bool Transport::in_seek_hit(POINT pt) const
{
    return point_in(rc_seek_hit_, pt);
}

bool Transport::in_volume_hit(POINT pt) const
{
    return point_in(rc_volume_hit_, pt);
}

RECT Transport::progress_rect() const
{
    if (rc_seek_line_.right <= rc_seek_line_.left)
        return RECT{};
    const int pad = MulDiv(12, dpi_, 96);
    return RECT{ rc_elapsed_.left - pad, rc_seek_line_.top - pad, rc_total_.right + pad,
                 rc_seek_line_.bottom + pad };
}

double Transport::seek_fraction_at(int x) const
{
    const int width = std::max(1, static_cast<int>(rc_seek_line_.right - rc_seek_line_.left));
    return std::clamp(static_cast<double>(x - rc_seek_line_.left) / width, 0.0, 1.0);
}

int Transport::volume_at_x(int x) const
{
    if (rc_volume_line_.right <= rc_volume_line_.left)
        return 0;
    const int width = static_cast<int>(rc_volume_line_.right - rc_volume_line_.left);
    const double frac = std::clamp(static_cast<double>(x - rc_volume_line_.left) / width, 0.0, 1.0);
    return snap_volume(static_cast<int>(std::lround(frac * 100.0)));
}

void Transport::set_artwork_ready_callback(std::function<void()> callback)
{
    cover_art_.set_on_ready(std::move(callback));
}

void Transport::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                      const TransportState& state, TransportControl hover,
                      TransportControl pressed, bool dragging_seek,
                      bool dragging_volume, bool show_volume_indicator) const
{
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    auto S = [&canvas](int v) { return canvas.s(v); };
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right, bounds_.bottom, theme.bg);

    const bool playing = state.player_state == PlayerState::Playing;

    // Soft accent halo colour: progressively faint tints of accent over the bar.
    auto accent_glow = [&theme](double t) {
        return blend_color(theme.bg, theme.accent, std::clamp(t * (theme.dark ? 1.2 : 1.0), 0.0, 1.0));
    };

    // Prev / Next / Stop: accent-tinted rounded glow pill on hover, solid
    // pressed accent with on_accent glyph while held.
    auto transport_button = [&](const RECT& r, const wchar_t* glyph_text, bool enabled,
                                TransportControl id) {
        const bool hot = enabled && hover == id && pressed != id;
        const bool down = enabled && pressed == id;
        COLORREF fg = enabled ? theme.text : style_disabled(theme);
        const int rr = (r.bottom - r.top) / 2;
        if (hot) {
            canvas.round_fill(r.left - S(2), r.top - S(2), r.right + S(2), r.bottom + S(2),
                              rr + S(2), accent_glow(0.14));
            canvas.round_fill(r.left - S(1), r.top - S(1), r.right + S(1), r.bottom + S(1),
                              rr + S(1), accent_glow(0.24));
            canvas.round_fill(r.left, r.top, r.right, r.bottom, rr, accent_glow(0.34));
            fg = blend_color(theme.text, theme.accent, 0.72);
        } else if (down) {
            canvas.round_fill(r.left - S(1), r.top - S(1), r.right + S(1), r.bottom + S(1),
                              rr + S(1), accent_glow(0.18));
            canvas.round_fill(r.left, r.top, r.right, r.bottom, rr, style_accent_pressed(theme));
            fg = theme.on_accent;
        }
        canvas.text(fonts.icons_large, glyph_text, r, DT_CENTER, fg);
    };

    transport_button(rc_prev_, glyph::kPrev, state.has_queue, TransportControl::Prev);
    transport_button(rc_next_, glyph::kNext, state.has_queue, TransportControl::Next);

    // Play / Pause: largest accent circle, multi-ring halo on hover.
    {
        const int pcx = (rc_play_.left + rc_play_.right) / 2;
        const int pcy = (rc_play_.top + rc_play_.bottom) / 2;
        const int radius = S(22);
        const bool hot = hover == TransportControl::PlayPause;
        const bool down = pressed == TransportControl::PlayPause;
        if (down) {
            canvas.fill_circle(pcx, pcy, radius + S(2), accent_glow(0.22));
            canvas.fill_circle(pcx, pcy, radius, style_accent_pressed(theme));
        } else if (hot) {
            canvas.fill_circle(pcx, pcy, radius + S(4), accent_glow(0.14));
            canvas.fill_circle(pcx, pcy, radius + S(2), accent_glow(0.26));
            canvas.fill_circle(pcx, pcy, radius, style_accent_hover(theme));
        } else {
            canvas.fill_circle(pcx, pcy, radius, theme.accent);
        }
        canvas.text(fonts.icons_play, playing ? glyph::kPause : glyph::kPlay, rc_play_,
                    DT_CENTER, theme.on_accent);
    }

    // Shuffle / Repeat / Queue toggles.
    auto toggle_button = [&](const RECT& r, const wchar_t* glyph_text, bool active,
                             TransportControl id) {
        COLORREF fg = theme.text;
        COLORREF fill = theme.bg;
        bool has_fill = false;
        if (active) {
            fg = theme.on_accent;
            has_fill = true;
            fill = pressed == id ? style_accent_pressed(theme)
                                 : (hover == id ? style_accent_hover(theme) : theme.accent);
        } else if (pressed == id) {
            has_fill = true;
            fill = style_press_fill(theme);
        } else if (hover == id) {
            has_fill = true;
            fill = style_hover_fill(theme);
        }
        if (has_fill)
            canvas.round_fill(r.left, r.top, r.right, r.bottom, S(8), fill);
        canvas.text(fonts.icons_large, glyph_text, r, DT_CENTER, fg);
    };

    toggle_button(rc_shuffle_, glyph::kShuffle, state.shuffle, TransportControl::Shuffle);
    toggle_button(rc_repeat_, state.repeat == RepeatMode::One ? glyph::kRepeatOne : glyph::kRepeatAll,
                  state.repeat != RepeatMode::Off, TransportControl::Repeat);
    toggle_button(rc_queue_, glyph::kQueue, state.queue_view, TransportControl::Queue);

    // Now playing: optional 44x44 cover card followed by title semibold + artist
    // muted. Artwork availability is a runtime per-track property, so the
    // effective text rects are derived here from the base layout rects; the
    // block has no hit targets, and without artwork the layout is unchanged.
    RECT title_area = rc_title_;
    RECT info_area = rc_info_;
    if (state.has_track && !state.now_path.empty()) {
        const int cover_edge = S(44);
        const int title_left = static_cast<int>(rc_title_.left);
        const int title_right = static_cast<int>(rc_title_.right);
        const bool room_for_cover = title_right - title_left >= S(120) &&
                                    (bounds_.bottom - bounds_.top) >= cover_edge + S(16);
        if (room_for_cover) {
            // Vertically centered on the now-playing block, clamped inside the
            // bar with an 8 logical px margin.
            const int block_cy = (rc_title_.top + rc_info_.bottom) / 2;
            const int min_top = bounds_.top + S(8);
            const int max_top =
                std::max<int>(min_top, static_cast<int>(bounds_.bottom) - S(8) - cover_edge);
            const int cover_top = std::clamp(block_cy - cover_edge / 2, min_top, max_top);
            const RECT cover_rect{ title_left, cover_top, title_left + cover_edge,
                                   cover_top + cover_edge };
            const int edge_px = cover_rect.right - cover_rect.left;
            const bool cover_in_clip =
                cover_rect.right > canvas.origin_x() &&
                cover_rect.left < canvas.origin_x() + canvas.width() &&
                cover_rect.bottom > canvas.origin_y() &&
                cover_rect.top < canvas.origin_y() + canvas.height();
            const bool has_art = cover_art_.has_art(state.now_path, edge_px);
            bool shown = has_art;
            if (has_art && cover_in_clip) {
                shown = cover_art_.paint(canvas, theme, state.now_path, cover_rect, 4);
            } else if (!has_art && cover_in_clip) {
                // No embedded/sidecar art: show the themed app icon instead
                // of an empty slot (cached per accent + pixel size).
                if (!fallback_icon_ || fallback_accent_ != theme.accent || fallback_px_ != edge_px) {
                    if (fallback_icon_)
                        DestroyIcon(fallback_icon_);
                    fallback_icon_ = create_themed_app_icon(theme, edge_px);
                    fallback_accent_ = theme.accent;
                    fallback_px_ = edge_px;
                }
                if (fallback_icon_) {
                    canvas.sync_gdi();
                    DrawIconEx(canvas.dc(), cover_rect.left - canvas.origin_x(),
                               cover_rect.top - canvas.origin_y(), fallback_icon_, edge_px,
                               edge_px, 0, nullptr, DI_NORMAL);
                    GdiFlush();
                    shown = true;
                }
            }
            if (shown) {
                const int shift = cover_edge + S(10);
                const int new_title_left = std::min(title_left + shift, title_right);
                title_area = { new_title_left, rc_title_.top, std::max(new_title_left, title_right),
                               rc_title_.bottom };
                const int info_left = static_cast<int>(rc_info_.left);
                const int info_right = static_cast<int>(rc_info_.right);
                const int new_info_left = std::min(info_left + shift, info_right);
                info_area = { new_info_left, rc_info_.top, std::max(new_info_left, info_right),
                              rc_info_.bottom };
            }
        }
    }

    std::wstring info_text = state.info_line;
    bool artist_inline = false;
    {
        const int avail = title_area.right - title_area.left;
        if (state.now_title.empty()) {
            canvas.text(fonts.body, L"Nothing playing", title_area, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text2);
        } else {
            const SIZE ts = canvas.text_size(fonts.body_strong, state.now_title);
            if (!state.now_artist.empty()) {
                const SIZE as = canvas.text_size(fonts.body, state.now_artist);
                artist_inline =
                    static_cast<int>(ts.cx) + S(20) + static_cast<int>(as.cx) <= avail;
                if (!artist_inline) {
                    // Larger font sizes: keep the title readable and move the
                    // artist onto the info line with the format details.
                    info_text = state.now_artist;
                    if (!state.info_line.empty())
                        info_text += L" \u00B7 " + state.info_line;
                }
            }
            if (artist_inline) {
                const int tw = std::min<int>(ts.cx, std::max(0, avail));
                RECT title_rect{ title_area.left, title_area.top, title_area.left + tw + S(1),
                                 title_area.bottom };
                canvas.text(fonts.body_strong, state.now_title, title_rect,
                            DT_LEFT | DT_END_ELLIPSIS, theme.text);
                RECT artist_rect{ title_area.left + tw + S(12), title_area.top,
                                  title_area.right, title_area.bottom };
                canvas.text(fonts.body, state.now_artist, artist_rect, DT_LEFT | DT_END_ELLIPSIS,
                            theme.text2);
            } else {
                canvas.text(fonts.body_strong, state.now_title, title_area,
                            DT_LEFT | DT_END_ELLIPSIS, theme.text);
            }
        }
    }

    // Seek row.
    bool seek_enabled = state.player_state != PlayerState::Stopped && state.duration_sec > 0.0;
    double frac = 0.0;
    if (seek_enabled)
        frac = std::clamp(state.position_sec / state.duration_sec, 0.0, 1.0);
    {
        std::wstring elapsed = format_duration(seek_enabled ? state.position_sec : 0.0);
        std::wstring total = format_duration(state.has_track ? state.duration_sec : 0.0);
        canvas.text(fonts.time, elapsed, rc_elapsed_, DT_RIGHT,
                    seek_enabled ? theme.text : theme.text2);
        canvas.text(fonts.time, total, rc_total_, DT_LEFT, theme.text2);

        const int l = rc_seek_line_.left;
        const int r = rc_seek_line_.right;
        const int cy = (rc_seek_line_.top + rc_seek_line_.bottom) / 2;
        const int half = S(2);
        if (seek_enabled && r > l) {
            const int mid = l + static_cast<int>(std::lround(frac * (r - l)));
            canvas.round_fill(l, cy - half, r, cy + half, half, theme.track);
            if (mid > l)
                canvas.round_fill(l, cy - half, mid, cy + half, half, theme.accent);
            const bool hot = dragging_seek || hover == TransportControl::SeekTrack;
            const int outer = hot ? S(8) : S(7);
            const int inner = S(3);
            canvas.fill_circle(mid, cy, outer, theme.accent);
            canvas.fill_circle(mid, cy, inner, theme.bg);
        } else if (r > l) {
            canvas.round_fill(l, cy - half, r, cy + half, half,
                              blend_color(theme.bg, theme.track, 0.55));
        }
    }

    // Output info / inline error.
    if (!state.error.empty()) {
        canvas.text(fonts.small_strong, state.error, info_area, DT_LEFT | DT_END_ELLIPSIS,
                    theme.bad);
    } else if (!info_text.empty()) {
        canvas.text(fonts.small, info_text, info_area, DT_LEFT | DT_END_ELLIPSIS,
                    theme.text2);
    }

    // Volume: speaker glyph + 5-step slider with tick marks.
    const int vol = snap_volume(state.volume);
    {
        if (pressed == TransportControl::VolumeIcon) {
            canvas.round_fill(rc_volume_icon_.left, rc_volume_icon_.top, rc_volume_icon_.right,
                              rc_volume_icon_.bottom, S(8), style_press_fill(theme));
        } else if (hover == TransportControl::VolumeIcon) {
            canvas.round_fill(rc_volume_icon_.left, rc_volume_icon_.top, rc_volume_icon_.right,
                              rc_volume_icon_.bottom, S(8), style_hover_fill(theme));
        }
        const COLORREF speaker = vol == 0 ? theme.text2 : theme.text;
        canvas.text(fonts.icons_large, glyph::kVolume, rc_volume_icon_, DT_CENTER, speaker);

        const int l = rc_volume_line_.left;
        const int r = rc_volume_line_.right;
        const int cy = (rc_volume_line_.top + rc_volume_line_.bottom) / 2;
        const int half = S(2);
        const int mid = l + static_cast<int>(std::lround(vol / 100.0 * (r - l)));

        const int tick_half = std::max(1, S(1));
        for (int pct : { 25, 50, 75 }) {
            const int tx = l + static_cast<int>(std::lround(pct / 100.0 * (r - l)));
            canvas.round_fill(tx - tick_half, cy + S(6), tx + tick_half, cy + S(9), tick_half,
                              blend_color(theme.bg, theme.text2, 0.45));
        }

        canvas.round_fill(l, cy - half, r, cy + half, half, theme.track);
        if (mid > l)
            canvas.round_fill(l, cy - half, mid, cy + half, half, theme.accent);
        const bool hot = dragging_volume || hover == TransportControl::VolumeTrack;
        const int outer = hot ? S(8) : S(7);
        const int inner = S(3);
        canvas.fill_circle(mid, cy, outer, theme.accent);
        canvas.fill_circle(mid, cy, inner, theme.bg);
    }

    // Keep the top edge crisp even where a halo approaches it.
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right,
                     bounds_.top + std::max(1, S(1)), theme.border);

    // Floating percentage pill above the volume thumb, clamped inside the bar.
    if (show_volume_indicator) {
        const std::wstring label = std::to_wstring(vol) + L"%";
        const SIZE ts = canvas.text_size(fonts.small_strong, label);
        const int pill_h = S(22);
        const int pill_w = std::max(S(40), static_cast<int>(ts.cx) + S(16));
        const int l = rc_volume_line_.left;
        const int r = rc_volume_line_.right;
        const int thumb_x = l + static_cast<int>(std::lround(vol / 100.0 * (r - l)));
        int px = thumb_x - pill_w / 2;
        const int min_x = bounds_.left + S(8);
        const int max_x = std::max(min_x, static_cast<int>(bounds_.right) - S(8) - pill_w);
        px = std::clamp(px, min_x, max_x);
        int py = rc_volume_line_.top - S(2) - pill_h;
        const int min_y = bounds_.top + S(4);
        const int max_y = std::max(min_y, static_cast<int>(bounds_.bottom) - S(4) - pill_h);
        py = std::clamp(py, min_y, max_y);
        RECT pill{ px, py, px + pill_w, py + pill_h };
        canvas.round_fill(px, py, px + pill_w, py + pill_h, pill_h / 2, theme.accent);
        canvas.text(fonts.small_strong, label, pill, DT_CENTER, theme.on_accent);
    }
}
