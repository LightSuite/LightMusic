#include "options_dialog_internal.h"

#include <algorithm>
#include <cwchar>
#include <iterator>
#include <string>

#include "app_icon.h"
#include "platform/util.h"
#include "shell_integration.h"

namespace {

// ---- File associations (HKCU\Software\Classes) ---------------------------

bool ext_associated_with_us(const wchar_t* ext)
{
    return shell_integration::ext_associated_with_us(ext);
}

bool set_ext_association(const wchar_t* ext, bool on)
{
    return shell_integration::set_ext_association(ext, on);
}

void refresh_assoc_flags(OptionsState* state)
{
    for (int i = 0; i < kAssocCount; ++i)
        state->assoc[static_cast<size_t>(i)] = ext_associated_with_us(kAssocExts[i]);
}

// ---- Row metadata -----------------------------------------------------------

bool all_formats_associated(const OptionsState* state)
{
    for (int i = 0; i < kAssocCount; ++i) {
        if (!state->assoc[static_cast<size_t>(i)])
            return false;
    }
    return true;
}

void toggle_row(OptionsState* state, int id)
{
    AppSettings& s = state->working;
    switch (id) {
    case R_LOGVOL: s.log_volume = !s.log_volume; break;
    case R_FADE_EN: s.fade_enabled = !s.fade_enabled; break;
    case R_THEME_SYS: s.theme_mode = 0; break;
    case R_THEME_LIGHT: s.theme_mode = 1; break;
    case R_THEME_DARK: s.theme_mode = 2; break;
    case R_CUE_REPLACE: s.cue_import_mode = 1; break;
    case R_CUE_ADD: s.cue_import_mode = 2; break;
    case R_CUE_IGNORE: s.cue_import_mode = 0; break;
    case R_NUMBERED_FIRST: s.sort_numbered_first = !s.sort_numbered_first; break;
    case R_RG_EN: s.replaygain_enabled = !s.replaygain_enabled; break;
    case R_RG_ANALYSE: s.replaygain_analyse_on_fly = !s.replaygain_analyse_on_fly; break;
    case R_RG_USE_TAGS: s.replaygain_use_tags = !s.replaygain_use_tags; break;
    case R_RG_ALBUM: s.replaygain_album_source = !s.replaygain_album_source; break;
    case R_AUTOPLAY_YT: s.autoplay_youtube = !s.autoplay_youtube; break;
    case R_TRAY: s.tray_enabled = !s.tray_enabled; break;
    case R_SHORTCUT_START: state->shortcut_start = !state->shortcut_start; break;
    case R_SHORTCUT_DESKTOP: state->shortcut_desktop = !state->shortcut_desktop; break;
    default:
        if (id >= R_ASSOC0 && id < R_ASSOC0 + kAssocCount) {
            bool& value = state->assoc[static_cast<size_t>(id - R_ASSOC0)];
            value = !value;
        }
        break;
    }
}

bool is_theme_option(int id)
{
    return id == R_THEME_SYS || id == R_THEME_LIGHT || id == R_THEME_DARK;
}

void set_edit_text_quiet(OptionsState* state, HWND edit, const std::wstring& text)
{
    if (!edit)
        return;
    const bool previous = state->suppress_edit_events;
    state->suppress_edit_events = true;
    SetWindowTextW(edit, text.c_str());
    state->suppress_edit_events = previous;
}

// ---- Live apply helpers ------------------------------------------------------

double read_edit_double(HWND edit, double fallback)
{
    if (!edit)
        return fallback;
    wchar_t buf[64] = {};
    GetWindowTextW(edit, buf, static_cast<int>(std::size(buf)));
    wchar_t* end = nullptr;
    const double value = std::wcstod(buf, &end);
    return end == buf ? fallback : value;
}

int read_edit_int(HWND edit, int fallback)
{
    if (!edit)
        return fallback;
    wchar_t buf[64] = {};
    GetWindowTextW(edit, buf, static_cast<int>(std::size(buf)));
    wchar_t* end = nullptr;
    const long value = std::wcstol(buf, &end, 10);
    return end == buf ? fallback : static_cast<int>(value);
}

bool commit_edits(OptionsState* state, bool rewrite)
{
    AppSettings& s = state->working;
    bool changed = false;
    const int fade = std::clamp(read_edit_int(state->edits[0], s.fade_seconds), 0, 30);
    if (fade != s.fade_seconds) {
        s.fade_seconds = fade;
        changed = true;
    }
    auto apply_double = [&](HWND edit, double& value) {
        const double parsed = std::clamp(read_edit_double(edit, value), -30.0, 30.0);
        if (parsed != value) {
            value = parsed;
            changed = true;
        }
    };
    apply_double(state->edits[1], s.replaygain_default_db);
    apply_double(state->edits[2], s.replaygain_preamp_analyse_db);
    apply_double(state->edits[3], s.replaygain_preamp_tags_db);
    if (rewrite) {
        set_edit_text_quiet(state, state->edits[0], format_int(s.fade_seconds));
        set_edit_text_quiet(state, state->edits[1], format_double(s.replaygain_default_db));
        set_edit_text_quiet(state, state->edits[2], format_double(s.replaygain_preamp_analyse_db));
        set_edit_text_quiet(state, state->edits[3], format_double(s.replaygain_preamp_tags_db));
    }
    return changed;
}

void sync_shortcut_settings(OptionsState* state)
{
    state->working.shortcut_start_menu = state->shortcut_start;
    state->working.shortcut_desktop = state->shortcut_desktop;
}

void notify_changed(OptionsState* state)
{
    sync_shortcut_settings(state);
    if (state->on_change)
        state->on_change(state->working);
}

void refresh_edit_font(OptionsState* state)
{
    state->edit_helper.set_font(state->fonts.body);
}

void resize_window_for_scale(OptionsState* state)
{
    if (!state->hwnd)
        return;
    const int cw = S_of(state, kWinW);
    const int ch = S_of(state, kWinH) + D_of(state, kCaptionH);
    RECT outer{ 0, 0, cw, ch };
    AdjustWindowRectExForDpi(&outer, kOptionsStyle, FALSE, 0, static_cast<UINT>(state->dpi));
    const int w = outer.right - outer.left;
    const int h = outer.bottom - outer.top;
    RECT rc{};
    GetWindowRect(state->hwnd, &rc);
    // Anchor the top-left corner so the zoom slider stays under the pointer
    // while dragging and the dialog grows/shrinks in place.
    int x = rc.left;
    int y = rc.top;
    HMONITOR mon = MonitorFromWindow(state->hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        x = std::clamp(x, static_cast<int>(mi.rcWork.left),
                       std::max(static_cast<int>(mi.rcWork.left),
                                static_cast<int>(mi.rcWork.right) - w));
        y = std::clamp(y, static_cast<int>(mi.rcWork.top),
                       std::max(static_cast<int>(mi.rcWork.top),
                                static_cast<int>(mi.rcWork.bottom) - h));
    }
    SetWindowPos(state->hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void refresh_caption_icon(OptionsState* state)
{
    if (state->caption_icon) {
        DestroyIcon(state->caption_icon);
        state->caption_icon = nullptr;
    }
    const int px = std::max(16, D_of(state, 20));
    state->caption_icon = create_themed_app_icon(state->theme, px);
}

void apply_visual_state(OptionsState* state, bool fonts_changed)
{
    if (fonts_changed) {
        state->fonts = make_ui_fonts(state->dpi, state->working.zoom_percent);
        state->font_factor = ui_font_scale_from_fonts(state->fonts, state->dpi);
        resize_window_for_scale(state);
    }
    refresh_edit_font(state);
    state->theme = load_theme(state->working.theme_mode);
    refresh_caption_icon(state);
    state->edit_helper.set_theme(state->theme);
    apply_window_theme(state->hwnd, state->theme);
    apply_rounded_corners(state->hwnd);
    layout_dialog(state);
    InvalidateRect(state->hwnd, nullptr, TRUE);
    for (HWND edit : state->edits) {
        if (edit)
            InvalidateRect(edit, nullptr, TRUE);
    }
    UpdateWindow(state->hwnd);
    for (HWND edit : state->edits) {
        if (edit && IsWindowVisible(edit))
            UpdateWindow(edit);
    }
}

void set_zoom_live(OptionsState* state, int zoom)
{
    zoom = snap_zoom(zoom);
    if (zoom == state->working.zoom_percent)
        return;
    state->working.zoom_percent = zoom;
    notify_changed(state);
    apply_visual_state(state, true);
}

void request_close(OptionsState* state)
{
    if (state->hwnd)
        PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK options_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    auto* state = reinterpret_cast<OptionsState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        state = static_cast<OptionsState*>(create->lpCreateParams);
        if (state) {
            state->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        }
    }
    if (!state)
        return DefWindowProcW(hwnd, msg, wparam, lparam);

    switch (msg) {
    case WM_NCHITTEST:
        return dialog_chrome_nchittest(state->chrome, hwnd, lparam);
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        if (info) {
            const int cw = S_of(state, kWinW);
            const int ch = S_of(state, kWinH) + D_of(state, kCaptionH);
            RECT outer{ 0, 0, cw, ch };
            AdjustWindowRectExForDpi(&outer, kOptionsStyle, FALSE, 0,
                                     static_cast<UINT>(state->dpi));
            info->ptMinTrackSize.x = outer.right - outer.left;
            info->ptMinTrackSize.y = outer.bottom - outer.top;
            info->ptMaxTrackSize = info->ptMinTrackSize;
        }
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0) == SC_MAXIMIZE)
            return 0;
        if ((wparam & 0xFFF0) == SC_CLOSE) {
            request_close(state);
            return 0;
        }
        break;
    case WM_SETTINGCHANGE:
        if (lparam && lstrcmpiW(reinterpret_cast<LPCWSTR>(lparam), L"ImmersiveColorSet") == 0) {
            if (state->working.theme_mode == 0)
                apply_visual_state(state, false);
            return 0;
        }
        break;
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (state->working.theme_mode == 0)
            apply_visual_state(state, false);
        return 0;
    case WM_SIZE:
        layout_dialog(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) != WA_INACTIVE) {
            refresh_assoc_flags(state);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case kAssocRefreshMessage:
        refresh_assoc_flags(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case kUpdateNotifyMessage:
        sync_update_from_job(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paint_dialog(state, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        return state->edit_helper.handle_ctlcolor(dc, state->theme, msg == WM_CTLCOLOREDIT);
    }
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        const int code = HIWORD(wparam);
        if (id >= 2000 && id < 2004)
            state->edit_helper.handle_command(code);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (state->slider_drag) {
            set_zoom_live(state, zoom_from_x(state, pt.x));
            state->hover_row = R_ZOOM;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        bool repaint = false;
        const DialogChromeHit cap = state->chrome_pressed == DialogChromeHit::None
                                        ? dialog_chrome_hit_test(state->chrome, pt)
                                        : state->chrome_pressed;
        if (cap != state->chrome_hover) {
            state->chrome_hover = cap;
            repaint = true;
        }
        const int hot =
            state->pressed_row == R_NONE ? row_at_point(state, pt) : state->pressed_row;
        if (hot != state->hover_row) {
            state->hover_row = hot;
            repaint = true;
        }
        if (repaint)
            InvalidateRect(hwnd, nullptr, FALSE);
        if (!state->tracking) {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd;
            if (TrackMouseEvent(&track))
                state->tracking = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        state->tracking = false;
        if (state->pressed_row == R_NONE && state->chrome_pressed == DialogChromeHit::None &&
            (state->hover_row != R_NONE || state->chrome_hover != DialogChromeHit::None)) {
            state->hover_row = R_NONE;
            state->chrome_hover = DialogChromeHit::None;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        const DialogChromeHit cap = dialog_chrome_hit_test(state->chrome, pt);
        if (cap != DialogChromeHit::None) {
            SetFocus(hwnd);
            state->chrome_pressed = cap;
            state->chrome_hover = cap;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        for (const Row& row : state->rows) {
            if (row.kind == RowKind::Slider && point_in(row.slider_hit, pt)) {
                SetFocus(hwnd);
                state->slider_drag = true;
                state->drag_slider_track_screen = row.slider_track;
                POINT tl{ row.slider_track.left, 0 };
                POINT br{ row.slider_track.right, 0 };
                ClientToScreen(hwnd, &tl);
                ClientToScreen(hwnd, &br);
                state->drag_slider_track_screen.left = tl.x;
                state->drag_slider_track_screen.right = br.x;
                state->hover_row = row.id;
                state->pressed_row = row.id;
                SetCapture(hwnd);
                set_zoom_live(state, zoom_from_x(state, pt.x));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        // Clicking the frame around an edit focuses it instead of toggling a row.
        for (const Row& row : state->rows) {
            if (row.edit_frame.right > row.edit_frame.left && point_in(row.edit_frame, pt)) {
                const int edit_index = edit_index_for_row(row.id);
                HWND edit = edit_index >= 0 ? state->edits[edit_index] : nullptr;
                if (edit && IsWindowEnabled(edit))
                    SetFocus(edit);
                return 0;
            }
        }
        SetFocus(hwnd);
        const int hit = row_at_point(state, pt);
        state->hover_row = hit;
        if (hit != R_NONE) {
            state->pressed_row = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (state->chrome_pressed != DialogChromeHit::None) {
            const DialogChromeHit pressed = state->chrome_pressed;
            state->chrome_pressed = DialogChromeHit::None;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (dialog_chrome_hit_test(state->chrome, pt) == pressed) {
                if (pressed == DialogChromeHit::Minimize)
                    ShowWindow(hwnd, SW_MINIMIZE);
                else
                    request_close(state);
            }
            state->chrome_hover = dialog_chrome_hit_test(state->chrome, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (state->slider_drag) {
            const int zoom = zoom_from_x(state, pt.x);
            state->slider_drag = false;
            state->pressed_row = R_NONE;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            set_zoom_live(state, zoom);
            state->hover_row = row_at_point(state, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const int pressed = state->pressed_row;
        state->pressed_row = R_NONE;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        if (pressed != R_NONE && row_at_point(state, pt) == pressed) {
            if (pressed == R_UPDATE) {
                handle_update_action(state);
            } else if (pressed == R_ASSOC_ALL) {
                const bool want = !all_formats_associated(state);
                int fallback_index = -1;
                for (int i = 0; i < kAssocCount; ++i) {
                    const size_t slot = static_cast<size_t>(i);
                    if (state->assoc[slot] == want)
                        continue;
                    const bool now = set_ext_association(kAssocExts[i], want);
                    state->assoc[slot] = now;
                    if (want && !now && fallback_index < 0)
                        fallback_index = i;
                }
                refresh_assoc_flags(state);
                if (fallback_index >= 0) {
                    shell_integration::open_default_app_picker_async(
                        hwnd, kAssocRefreshMessage, kAssocExts[fallback_index]);
                }
            } else if (pressed >= R_ASSOC0 && pressed < R_ASSOC0 + kAssocCount) {
                const int index = pressed - R_ASSOC0;
                const size_t slot = static_cast<size_t>(index);
                const bool want = !state->assoc[slot];
                const bool now = set_ext_association(kAssocExts[index], want);
                state->assoc[slot] = now;
                if (want && !now) {
                    shell_integration::open_default_app_picker_async(hwnd, kAssocRefreshMessage,
                                                                     kAssocExts[index]);
                }
            } else {
                const bool theme_clicked = is_theme_option(pressed);
                const bool edit_deps_clicked = pressed == R_RG_EN || pressed == R_FADE_EN;
                toggle_row(state, pressed);
                if (theme_clicked) {
                    apply_visual_state(state, false);
                } else if (edit_deps_clicked) {
                    layout_dialog(state);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    for (HWND edit : state->edits) {
                        if (edit)
                            InvalidateRect(edit, nullptr, TRUE);
                    }
                }
                if (pressed == R_SHORTCUT_START) {
                    state->shortcut_start =
                        shell_integration::apply_shortcut(true, state->shortcut_start);
                } else if (pressed == R_SHORTCUT_DESKTOP) {
                    state->shortcut_desktop =
                        shell_integration::apply_shortcut(false, state->shortcut_desktop);
                }
                notify_changed(state);
            }
        }
        state->hover_row = row_at_point(state, pt);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (state->slider_drag) {
            state->slider_drag = false;
            state->pressed_row = R_NONE;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (state->chrome_pressed != DialogChromeHit::None) {
            state->chrome_pressed = DialogChromeHit::None;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (state->pressed_row != R_NONE) {
            state->pressed_row = R_NONE;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (state->hover_row == R_ZOOM) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
            if (delta != 0) {
                set_zoom_live(state, state->working.zoom_percent + (delta > 0 ? 5 : -5));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            if (commit_edits(state, true))
                notify_changed(state);
            request_close(state);
        }
        return 0;
    case WM_CLOSE:
        if (commit_edits(state, true))
            notify_changed(state);
        cancel_update_on_close(state);
        DestroyWindow(hwnd);
        return 0;
    case WM_NCDESTROY:
        cancel_update_on_close(state);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(nullptr));
        state->hwnd = nullptr;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_options_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = options_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = options_class();
    RegisterClassExW(&wc);
    registered = true;
}

} // namespace

// ---- Shared model/edit metadata ---------------------------------------------

std::wstring format_int(int value)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", value);
    return buf;
}

std::wstring format_double(double value)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.2f", value);
    return buf;
}

std::wstring format_edit_value(const OptionsState* state, int row_id)
{
    switch (row_id) {
    case R_FADE_EN:
        return format_int(state->working.fade_seconds);
    case R_RG_DEFAULT:
        return format_double(state->working.replaygain_default_db);
    case R_RG_ANALYSE:
        return format_double(state->working.replaygain_preamp_analyse_db);
    case R_RG_USE_TAGS:
        return format_double(state->working.replaygain_preamp_tags_db);
    default:
        return std::wstring();
    }
}

const wchar_t* seg_label(int id)
{
    switch (id) {
    case R_THEME_SYS: return L"System";
    case R_THEME_LIGHT: return L"Light";
    case R_THEME_DARK: return L"Dark";
    case R_CUE_REPLACE: return L"Replace";
    case R_CUE_ADD: return L"Add both";
    case R_CUE_IGNORE: return L"Ignore";
    default: return L"";
    }
}

bool row_checked(const OptionsState* state, int id)
{
    const AppSettings& s = state->working;
    switch (id) {
    case R_ASSOC_ALL: return all_formats_associated(state);
    case R_LOGVOL: return s.log_volume;
    case R_FADE_EN: return s.fade_enabled;
    case R_THEME_SYS: return s.theme_mode == 0;
    case R_THEME_LIGHT: return s.theme_mode == 1;
    case R_THEME_DARK: return s.theme_mode == 2;
    case R_CUE_REPLACE: return s.cue_import_mode == 1;
    case R_CUE_ADD: return s.cue_import_mode == 2;
    case R_CUE_IGNORE: return s.cue_import_mode == 0;
    case R_NUMBERED_FIRST: return s.sort_numbered_first;
    case R_RG_EN: return s.replaygain_enabled;
    case R_RG_ANALYSE: return s.replaygain_analyse_on_fly;
    case R_RG_USE_TAGS: return s.replaygain_use_tags;
    case R_RG_ALBUM: return s.replaygain_album_source;
    case R_AUTOPLAY_YT: return s.autoplay_youtube;
    case R_TRAY: return s.tray_enabled;
    case R_SHORTCUT_START: return state->shortcut_start;
    case R_SHORTCUT_DESKTOP: return state->shortcut_desktop;
    default:
        if (id >= R_ASSOC0 && id < R_ASSOC0 + kAssocCount)
            return state->assoc[static_cast<size_t>(id - R_ASSOC0)];
        return false;
    }
}

// Numeric field of a row: follows the row's enabled state and, for combined
// edit+switch rows, its own switch (greyed like the ReplayGain dependents
// when the switch is off). The switch itself stays clickable when the row is
// enabled (e.g. enabling Fade between tracks from off).
bool row_edit_enabled(const OptionsState* state, const Row& row)
{
    if (!row.enabled)
        return false;
    if (row.kind == RowKind::EditToggle)
        return row_checked(state, row.id);
    return true;
}

int edit_index_for_row(int row_id)
{
    switch (row_id) {
    case R_FADE_EN: return 0;
    case R_RG_DEFAULT: return 1;
    case R_RG_ANALYSE: return 2;
    case R_RG_USE_TAGS: return 3;
    default: return -1;
    }
}

void show_options_dialog(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                         const AppSettings& current,
                         const std::function<void(const AppSettings&)>& on_change)
{
    register_options_class();
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (dpi <= 0)
        dpi = 96;

    OptionsState state;
    state.theme = theme;
    state.fonts = fonts;
    state.dpi = dpi;
    state.caption_font = make_ui_font(12, 400, L"Segoe UI Variable Text", dpi);
    state.font_factor = ui_font_scale_from_fonts(fonts, dpi);
    state.working = current;
    state.on_change = on_change;
    state.update_phase = lm_dev_mode() ? UpdatePhase::DevDisabled : UpdatePhase::Idle;
    refresh_assoc_flags(&state);
    state.shortcut_start = shell_integration::shortcut_is_current(true);
    state.shortcut_desktop = shell_integration::shortcut_is_current(false);
    sync_shortcut_settings(&state);
    state.edit_helper.set_theme(theme);
    state.edit_helper.set_callbacks(ThemedEditCallbacks{
        // Enter takes the field value and drops focus from the edit so the
        // blinking caret stops and the value shows as committed.
        [&state]() {
            if (commit_edits(&state, true))
                notify_changed(&state);
            if (state.hwnd) {
                SetFocus(state.hwnd);
                InvalidateRect(state.hwnd, nullptr, FALSE);
                UpdateWindow(state.hwnd);
            }
        },
        [&state]() {
            const bool changed = commit_edits(&state, true);
            if (changed)
                notify_changed(&state);
            if (state.hwnd)
                PostMessageW(state.hwnd, WM_CLOSE, 0, 0);
        },
        [&state]() {
            if (!state.suppress_edit_events && commit_edits(&state, false))
                notify_changed(&state);
        },
        [&state]() {
            if (commit_edits(&state, true))
                notify_changed(&state);
            if (state.hwnd)
                InvalidateRect(state.hwnd, nullptr, FALSE);
        },
    });
    refresh_edit_font(&state);
    refresh_caption_icon(&state);

    const int cw = S_of(&state, kWinW);
    const int ch = S_of(&state, kWinH) + D_of(&state, kCaptionH);
    RECT outer_rc{ 0, 0, cw, ch };
    AdjustWindowRectExForDpi(&outer_rc, kOptionsStyle, FALSE, 0, static_cast<UINT>(dpi));
    const int w = outer_rc.right - outer_rc.left;
    const int h = outer_rc.bottom - outer_rc.top;
    const bool has_owner = owner && IsWindow(owner);

    // Fixed-size borderless window with a custom caption (minimize/close,
    // maximize disabled), centred on the work area of the owner's monitor.
    int x = 0;
    int y = 0;
    HMONITOR mon = MonitorFromWindow(has_owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        const int work_w = static_cast<int>(mi.rcWork.right - mi.rcWork.left);
        const int work_h = static_cast<int>(mi.rcWork.bottom - mi.rcWork.top);
        x = static_cast<int>(mi.rcWork.left) + (work_w - w) / 2;
        y = static_cast<int>(mi.rcWork.top) + (work_h - h) / 2;
    } else {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        x = work.left + ((work.right - work.left) - w) / 2;
        y = work.top + ((work.bottom - work.top) - h) / 2;
    }

    HWND hwnd = CreateWindowExW(0, options_class(), L"Options", kOptionsStyle, x, y, w, h, owner,
                                nullptr, instance, &state);
    if (!hwnd) {
        if (state.caption_icon)
            DestroyIcon(state.caption_icon);
        return;
    }
    state.hwnd = hwnd;
    apply_window_theme(hwnd, theme);
    apply_rounded_corners(hwnd);

    auto make_edit = [&](int index, const std::wstring& value) {
        state.edits[index] = state.edit_helper.create(hwnd, 2000 + index, value);
    };
    make_edit(0, format_edit_value(&state, R_FADE_EN));
    make_edit(1, format_edit_value(&state, R_RG_DEFAULT));
    make_edit(2, format_edit_value(&state, R_RG_ANALYSE));
    make_edit(3, format_edit_value(&state, R_RG_USE_TAGS));

    layout_dialog(&state);

    // Subwindow behaviour: the owner stays enabled so the main window can be
    // used and clicked while Options stays open; the owned popup stays above
    // its owner and comes back to the front when clicked.
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    if (state.edits[0])
        SetFocus(state.edits[0]);

    bool quit_requested = false;
    while (IsWindow(hwnd) && !quit_requested) {
        MSG msg{};
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0)
                PostQuitMessage(static_cast<int>(msg.wParam));
            quit_requested = true;
            break;
        }
        if ((msg.hwnd == hwnd || IsChild(hwnd, msg.hwnd)) && IsDialogMessageW(hwnd, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    cancel_update_on_close(&state);
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    if (state.caption_icon)
        DestroyIcon(state.caption_icon);
}
