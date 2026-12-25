#include "tray_panel.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "app_version.h"

namespace {

constexpr wchar_t kTrayPanelClass[] = L"LightMusic.TrayPanel";
constexpr UINT_PTR kTimerPoll = 1;
constexpr UINT_PTR kTimerWatch = 2;

enum PanelHit {
    kHitNone = -1,
    kRowOpen = 1,
    kRowRescan = 2,
    kHitPrev = 10,
    kHitPlayPause = 11,
    kHitNext = 12,
    kHitVolume = 13,
    kHitClear = 14,
    kHitConfirmYes = 15,
    kHitConfirmNo = 16,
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
    bool confirm_clear = false;
    int drag_volume = 0;
    bool volume_dragging = false;
    bool armed = false;
    bool done = false;
    TrayPanelRow chosen = TrayPanelRow::None;
    TrayPanelCallbacks cb;

    RECT rc_tile{};
    RECT rc_header_title{};
    RECT rc_header_version{};
    RECT rc_header_chip{};
    RECT rc_card{};
    RECT rc_art{};
    RECT rc_title{};
    RECT rc_artist{};
    RECT rc_time{};
    RECT rc_prev{};
    RECT rc_play_pause{};
    RECT rc_next{};
    RECT rc_volume_icon{};
    RECT rc_volume_hit{};
    RECT rc_volume_track{};
    RECT rc_volume_value{};
    RECT rc_clear{};
    RECT rc_confirm_yes{};
    RECT rc_confirm_no{};
    RECT rc_rows[2]{};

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
    return a.title == b.title && a.artist == b.artist && a.time_text == b.time_text &&
           a.status_label == b.status_label && a.status_kind == b.status_kind &&
           a.player_state == b.player_state && a.has_track == b.has_track &&
           a.can_play == b.can_play && a.can_prev == b.can_prev && a.can_next == b.can_next &&
           a.can_clear == b.can_clear && a.volume == b.volume;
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
    if (st.confirm_clear && !st.snap.can_clear)
        st.confirm_clear = false;
    return true;
}

void panel_layout(PanelState& st)
{
    const int pad = st.s(14);
    const int cpad = st.s(12);
    st.width = st.s(324);
    const int cx0 = pad + cpad;
    const int cx1 = st.width - pad - cpad;

    // Header: accent icon tile, wordmark + version, compact status chip.
    const int tile = st.s(32);
    st.rc_tile = RECT{ pad, pad, pad + tile, pad + tile };
    st.rc_header_chip = RECT{ st.width - pad - st.s(76), pad + st.s(4), st.width - pad,
                              pad + st.s(28) };
    const int hx = pad + tile + st.s(10);
    const int hr = st.rc_header_chip.left - st.s(8);
    st.rc_header_title = RECT{ hx, pad, hr, pad + st.s(18) };
    st.rc_header_version = RECT{ hx, pad + st.s(17), hr, pad + st.s(33) };

    // Main card: now playing, transport, volume, Clear queue confirmation.
    const int card_top = pad + st.s(40) + st.s(12);
    const int art = st.s(40);
    const int art_top = card_top + cpad;
    st.rc_art = RECT{ cx0, art_top, cx0 + art, art_top + art };
    const int tx = st.rc_art.right + st.s(10);
    st.rc_title = RECT{ tx, art_top, cx1, art_top + st.s(18) };
    st.rc_artist = RECT{ tx, art_top + st.s(18), cx1 - st.s(70), art_top + art };
    st.rc_time = RECT{ cx1 - st.s(70), art_top + st.s(18), cx1, art_top + art };

    const int ty = art_top + art + st.s(12);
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

    const int vy = ty + play_w + st.s(12);
    const int row_h = st.s(24);
    st.rc_volume_hit = RECT{ cx0 - st.s(4), vy, cx1 + st.s(4), vy + row_h };
    st.rc_volume_icon = RECT{ cx0, vy, cx0 + st.s(22), vy + row_h };
    st.rc_volume_value = RECT{ cx1 - st.s(44), vy, cx1, vy + row_h };
    st.rc_volume_track = RECT{ cx0 + st.s(28), vy + st.s(10), cx1 - st.s(52), vy + st.s(14) };

    const int clear_y = vy + row_h + st.s(10);
    st.rc_clear = RECT{ cx0, clear_y, cx1, clear_y + st.s(32) };
    st.rc_confirm_yes = RECT{ st.rc_clear.right - st.s(132), clear_y + st.s(4),
                              st.rc_clear.right - st.s(70), clear_y + st.s(28) };
    st.rc_confirm_no = RECT{ st.rc_clear.right - st.s(64), clear_y + st.s(4),
                             st.rc_clear.right - st.s(4), clear_y + st.s(28) };
    st.rc_card = RECT{ pad, card_top, st.width - pad, clear_y + st.s(32) + cpad };

    // Action rows below the card.
    int y = st.rc_card.bottom + st.s(10);
    for (int i = 0; i < 2; ++i) {
        st.rc_rows[i] = RECT{ pad - st.s(4), y, st.width - pad + st.s(4), y + st.s(38) };
        y += st.s(38);
    }
    st.content_h = y + st.s(10);
    st.height = st.content_h;
    st.scroll_max = 0;
    st.scroll_y = 0;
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

int volume_from_x(const PanelState& st, int x)
{
    const double frac = slider_fraction_at(x, st.rc_volume_track);
    return snap_step(static_cast<int>(std::lround(frac * 100.0)), 5, 0, 100);
}

int panel_hit(const PanelState& st, POINT pt)
{
    if (st.scroll_max > 0 && pt.x >= st.width - st.s(10))
        return kHitScrollbar;
    POINT cp{ pt.x, pt.y + st.scroll_y };
    if (st.confirm_clear) {
        if (point_in(st.rc_confirm_yes, cp))
            return kHitConfirmYes;
        if (point_in(st.rc_confirm_no, cp))
            return kHitConfirmNo;
        return kHitNone;
    }
    if (st.snap.can_prev && point_in(st.rc_prev, cp))
        return kHitPrev;
    if (st.snap.can_play && point_in(st.rc_play_pause, cp))
        return kHitPlayPause;
    if (st.snap.can_next && point_in(st.rc_next, cp))
        return kHitNext;
    if (point_in(st.rc_volume_hit, cp))
        return kHitVolume;
    if (st.snap.can_clear && point_in(st.rc_clear, cp))
        return kHitClear;
    if (point_in(st.rc_rows[0], cp))
        return kRowOpen;
    if (point_in(st.rc_rows[1], cp))
        return kRowRescan;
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

    const RECT card = shifted(st, st.rc_card);
    c.boxed(card.left, card.top, card.right, card.bottom, S(8), theme.bg, theme.border);

    // Now playing tile, title, artist and time.
    const RECT art = shifted(st, st.rc_art);
    const COLORREF art_bg = blend_color(theme.bg, theme.accent, theme.dark ? 0.20 : 0.12);
    c.round_fill(art.left, art.top, art.right, art.bottom, S(8), art_bg);
    c.text(fonts.icons_large, glyph::kMusicNote, art, DT_CENTER, theme.accent);
    c.text(fonts.body_strong, st.snap.title, shifted(st, st.rc_title),
           DT_LEFT | DT_END_ELLIPSIS, st.snap.has_track ? theme.text : theme.text2);
    c.text(fonts.small, st.snap.artist, shifted(st, st.rc_artist),
           DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    if (!st.snap.time_text.empty()) {
        c.text(fonts.small, st.snap.time_text, shifted(st, st.rc_time), DT_RIGHT, theme.text2);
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

    // Volume: speaker glyph + 5-step slider + percentage value.
    {
        const int vol = std::clamp(st.volume_dragging ? st.drag_volume : st.snap.volume, 0, 100);
        const bool hot = st.hover == kHitVolume || st.dragging == kHitVolume;
        c.text(fonts.icons, glyph::kVolume, shifted(st, st.rc_volume_icon), DT_CENTER,
               vol == 0 ? theme.text2 : theme.text);
        paint_slider(c, theme, shifted(st, st.rc_volume_track), vol / 100.0, true, hot, false);
        c.text(fonts.small_strong, std::to_wstring(vol) + L"%", shifted(st, st.rc_volume_value),
               DT_RIGHT, theme.text);
    }

    // Clear queue button; transforms inline into "Are you sure? [Yes] [No]".
    const RECT rb = shifted(st, st.rc_clear);
    if (st.confirm_clear) {
        c.boxed(rb.left, rb.top, rb.right, rb.bottom, S(6), theme.control, theme.border);
        const RECT yes = shifted(st, st.rc_confirm_yes);
        const RECT no = shifted(st, st.rc_confirm_no);
        c.text(fonts.body, L"Are you sure?",
               RECT{ rb.left + S(10), rb.top, yes.left - S(4), rb.bottom },
               DT_LEFT | DT_END_ELLIPSIS, theme.text);
        const bool yes_hot = st.hover == kHitConfirmYes || st.pressed == kHitConfirmYes;
        c.round_fill(yes.left, yes.top, yes.right, yes.bottom, S(5),
                     yes_hot ? style_accent_hover(theme) : theme.accent);
        c.text(fonts.button, L"Yes", yes, DT_CENTER, theme.on_accent);
        const bool no_hot = st.hover == kHitConfirmNo || st.pressed == kHitConfirmNo;
        c.boxed(no.left, no.top, no.right, no.bottom, S(5),
                no_hot ? style_hover_fill(theme) : theme.bg,
                no_hot ? theme.accent : theme.border);
        c.text(fonts.button, L"No", no, DT_CENTER, theme.text);
    } else {
        const bool enabled = st.snap.can_clear;
        const bool hot = enabled && st.hover == kHitClear;
        const bool down = enabled && st.pressed == kHitClear;
        c.boxed(rb.left, rb.top, rb.right, rb.bottom, S(6),
                style_neutral_fill(theme, hot, down), theme.border);
        c.text(fonts.button, L"Clear queue", rb, DT_CENTER,
               enabled ? theme.text : style_disabled(theme));
    }

    // Action rows.
    static const wchar_t* const kRowLabels[2] = { L"Open LightMusic", L"Rescan library" };
    static const wchar_t* const kRowGlyphs[2] = { L"\uE8A7", L"\uE72C" };
    const int row_ids[2] = { kRowOpen, kRowRescan };
    for (int i = 0; i < 2; ++i) {
        const RECT r = shifted(st, st.rc_rows[i]);
        const bool hot = st.hover == row_ids[i];
        if (hot) {
            c.round_fill(r.left, r.top + S(1), r.right, r.bottom - S(1), S(6),
                         style_hover_card(theme));
        }
        c.text(fonts.icons, kRowGlyphs[i],
               RECT{ r.left + S(10), r.top, r.left + S(34), r.bottom }, DT_CENTER, theme.text2);
        c.text(fonts.body, kRowLabels[i],
               RECT{ r.left + S(40), r.top, r.right - S(10), r.bottom },
               DT_LEFT | DT_END_ELLIPSIS, theme.text);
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
    case kHitClear:
        if (st.snap.can_clear)
            st.confirm_clear = true;
        break;
    case kRowOpen:
        st.chosen = TrayPanelRow::Open;
        st.done = true;
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    case kRowRescan:
        st.chosen = TrayPanelRow::Rescan;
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
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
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
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (st->dragging == kHitScrollbar) {
            scroll_drag(*st, pt.y);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (st->dragging == kHitVolume) {
            const int v = volume_from_x(*st, pt.x);
            if (v != st->drag_volume) {
                st->drag_volume = v;
                if (st->cb.set_volume)
                    st->cb.set_volume(v, false);
                refresh_snapshot(*st);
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
        const int hit = panel_hit(*st, pt);
        if (st->confirm_clear) {
            st->pressed = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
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
        if (hit == kHitVolume) {
            st->dragging = kHitVolume;
            st->volume_dragging = true;
            st->drag_volume = volume_from_x(*st, pt.x);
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
        const int hit = panel_hit(*st, pt);
        const int pressed = st->pressed;
        st->pressed = kHitNone;
        if (st->confirm_clear) {
            const bool yes = hit == kHitConfirmYes;
            st->confirm_clear = false;
            if (yes && st->cb.clear_queue)
                st->cb.clear_queue();
            refresh_snapshot(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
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
        if (st->confirm_clear)
            return 0;
        if (panel_hit(*st, pt) == kHitVolume) {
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
            if (st->confirm_clear) {
                st->confirm_clear = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                st->done = true;
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
        } else if (wparam == VK_SPACE) {
            if (st->snap.can_play && !st->confirm_clear && st->cb.toggle_play_pause) {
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
                             const TrayPanelCallbacks& callbacks)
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
    panel_layout(st);
    st.snap = st.cb.snapshot();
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
    if (HRGN rgn = CreateRoundRectRgn(0, 0, st.width + 1, st.height + 1, st.s(24), st.s(24)))
        SetWindowRgn(hwnd, rgn, TRUE);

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
    if (saw_quit)
        PostQuitMessage(static_cast<int>(quit_code));
    return st.chosen;
}
