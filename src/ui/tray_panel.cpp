#include "tray_panel_internal.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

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

void apply_panel_cursor(const PanelState& st)
{
    SetCursor(LoadCursorW(nullptr, st.hover == kHitTitle || st.hover == kHitOrigin ||
                                           st.hover == kHitLiked || st.hover == kHitShuffle ||
                                           st.hover == kHitVolumeButton
                                       ? IDC_HAND
                                       : IDC_ARROW));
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
        apply_panel_cursor(*st);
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
        apply_panel_cursor(*st);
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
