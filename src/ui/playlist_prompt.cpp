#include "playlist_prompt.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <utility>
#include <vector>

#include "dialog_chrome.h"
#include "format.h"
#include "gfx.h"
#include "text.h"
#include "themed_edit.h"
#include "ui_style.h"

namespace {

constexpr wchar_t kPromptClass[] = L"LightMusic.PromptWindow";
constexpr int kEditId = 1001;

struct PromptState {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    ThemedEdit edit_helper;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    std::wstring label;
    std::wstring ok_label;
    std::wstring* out = nullptr;
    bool confirmed = false;
    bool confirm_mode = false; // message + OK/Cancel, no edit field
    std::wstring title;
    std::vector<std::wstring> message_lines; // confirm mode, wrapped
    int hover_button = 0; // 1 = OK, 2 = Cancel, 3 = Close
    int pressed_button = 0;
    bool tracking = false;
    bool closing = false;
    HWND owner = nullptr;
    DialogChrome chrome;
    RECT rc_label{};
    RECT rc_edit_frame{};
    RECT rc_edit{};
    RECT rc_ok{};
    RECT rc_cancel{};
};

int button_at(const PromptState* state, POINT pt)
{
    if (dialog_chrome_hit_test(state->chrome, pt) == DialogChromeHit::Close)
        return 3;
    if (!state->confirm_mode && point_in(state->rc_edit_frame, pt))
        return 0;
    if (point_in(state->rc_ok, pt))
        return 1;
    if (point_in(state->rc_cancel, pt))
        return 2;
    return 0;
}

// Greedy word wrap for confirmation messages (DirectWrite here is NO_WRAP).
std::vector<std::wstring> wrap_message_lines(const UiFont& font, const std::wstring& text,
                                             int max_width_px)
{
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t nl = text.find(L'\n', start);
        std::wstring para =
            text.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start);
        if (!para.empty() && para.back() == L'\r')
            para.pop_back();
        if (para.empty()) {
            lines.push_back(L"");
        } else {
            std::wstring cur;
            size_t i = 0;
            while (i < para.size()) {
                size_t sp = para.find(L' ', i);
                if (sp == std::wstring::npos)
                    sp = para.size();
                const std::wstring word = para.substr(i, sp - i);
                const std::wstring trial = cur.empty() ? word : cur + L" " + word;
                if (!cur.empty() && text_measure(font, trial).cx > max_width_px) {
                    lines.push_back(cur);
                    cur = word;
                } else {
                    cur = trial;
                }
                if (sp >= para.size())
                    break;
                i = sp + 1;
            }
            if (!cur.empty())
                lines.push_back(cur);
        }
        if (nl == std::wstring::npos)
            break;
        start = nl + 1;
        if (start == text.size()) {
            lines.push_back(L"");
            break;
        }
    }
    if (lines.empty())
        lines.push_back(L"");
    return lines;
}

void layout_prompt(PromptState* state)
{
    if (!state || !state->hwnd)
        return;
    RECT cr{};
    GetClientRect(state->hwnd, &cr);
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
    auto S = [state](int v) { return MulDiv(v, state->dpi, 96); };
    const int pad = S(20);
    const int btn_w = S(88);
    const int btn_h = S(30);
    const int gap = S(8);

    // Custom caption strip (borderless window): title left, close right,
    // drag by empty caption area (see WM_NCHITTEST).
    const int caption_h = S(38);
    DialogChromeSpec chrome_spec;
    chrome_spec.caption_h = caption_h;
    chrome_spec.button_w = S(46);
    chrome_spec.show_minimize = false;
    chrome_spec.show_close = true;
    chrome_spec.title_left = S(20);
    chrome_spec.title_right_gap = S(6);
    chrome_spec.divider = false;
    state->chrome = layout_dialog_chrome(chrome_spec, w);

    int y = caption_h + S(14);
    if (state->confirm_mode) {
        const int label_h =
            std::max(1, static_cast<int>(state->message_lines.size())) * S(20);
        state->rc_label = { pad, y, std::max(pad, w - pad), y + label_h };
        y += label_h + S(16);
    } else {
        state->rc_label = { pad, y, std::max(pad, w - pad), y + S(20) };
        y += S(20) + S(8);
        state->rc_edit_frame = { pad, y, std::max(pad, w - pad), y + S(34) };
        y += S(34) + S(16);
    }
    const int cancel_left = std::max(pad, w - pad - btn_w);
    const int cancel_right = std::max(pad, w - pad);
    state->rc_cancel = { cancel_left, y, cancel_right, y + btn_h };
    const int ok_left = std::max(pad, cancel_left - gap - btn_w);
    const int ok_right = std::max(pad, cancel_left - gap);
    state->rc_ok = { ok_left, y, ok_right, y + btn_h };
    if (state->edit) {
        // Single-line EDIT ignores EM_SETRECT and draws text from the top of
        // its client area: size the child to the font line height and centre
        // it vertically inside the painted frame.
        const RECT& f = state->rc_edit_frame;
        const int inset_x = S(8);
        const int frame_h = static_cast<int>(f.bottom - f.top);
        const int eh = std::min(frame_h - S(4), state->edit_helper.line_height() + S(2));
        const int ew = std::max(1, static_cast<int>(f.right - f.left) - 2 * inset_x);
        const int ex = f.left + inset_x;
        const int ey = f.top + (frame_h - eh) / 2;
        MoveWindow(state->edit, ex, ey, ew, std::max(1, eh), FALSE);
    }
    state->rc_edit = state->rc_edit_frame;
    (void)h;
}

void prompt_try_confirm(PromptState* state)
{
    if (!state)
        return;
    if (state->confirm_mode) {
        state->confirmed = true;
        PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
        return;
    }
    if (!state->edit || !state->out)
        return;
    const int len = GetWindowTextLengthW(state->edit);
    std::wstring value;
    if (len > 0) {
        value.resize(static_cast<size_t>(len) + 1, L'\0');
        const int got = GetWindowTextW(state->edit, &value[0], len + 1);
        value.resize(got > 0 ? static_cast<size_t>(got) : 0);
    }
    value = trim_ws(value);
    if (value.empty()) {
        MessageBeep(MB_OK);
        SetFocus(state->edit);
        return;
    }
    *state->out = value;
    state->confirmed = true;
    PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
}

void prompt_cancel(PromptState* state)
{
    if (state && state->hwnd)
        PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
}

void paint_prompt(PromptState* state, HDC dc)
{
    RECT cr{};
    GetClientRect(state->hwnd, &cr);
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0)
        return;
    Canvas canvas;
    if (!canvas.begin(dc, w, h, state->theme.bg, state->dpi))
        return;
    const Theme& theme = state->theme;
    auto S = [&canvas](int v) { return canvas.s(v); };
    canvas.ring(0, 0, w, h, S(12), 1, theme.border, theme.bg);

    // Caption: title left, close button right (red hover, Win11 style).
    paint_dialog_chrome(canvas, theme, state->fonts.body_strong, state->fonts.icons,
                        state->chrome, state->title, nullptr,
                        state->hover_button == 3 ? DialogChromeHit::Close : DialogChromeHit::None,
                        state->pressed_button == 3 ? DialogChromeHit::Close : DialogChromeHit::None);

    if (state->confirm_mode) {
        int line_y = state->rc_label.top;
        const int line_h = S(20);
        for (const std::wstring& line : state->message_lines) {
            RECT lr{ state->rc_label.left, line_y, state->rc_label.right, line_y + line_h };
            canvas.text(state->fonts.body, line, lr, DT_CENTER | DT_END_ELLIPSIS, theme.text);
            line_y += line_h;
        }
    } else {
        canvas.text(state->fonts.body_strong, state->label, state->rc_label,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text);
        const bool focused = GetFocus() == state->edit;
        paint_edit_frame(canvas, theme, state->rc_edit_frame, focused, S(4));
    }

    // OK button (accent primary).
    paint_primary_button(canvas, theme, state->fonts.button, state->rc_ok, state->ok_label,
                         state->hover_button == 1,
                         state->pressed_button == 1 && state->hover_button == 1, S(4));
    // Cancel button (neutral).
    paint_neutral_button(canvas, theme, state->fonts.button, state->rc_cancel, L"Cancel",
                         state->hover_button == 2,
                         state->pressed_button == 2 && state->hover_button == 2, S(4));
    canvas.end(0, 0);
}

LRESULT CALLBACK prompt_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    PromptState* state = reinterpret_cast<PromptState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        state = static_cast<PromptState*>(create->lpCreateParams);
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

    case WM_SIZE:
        layout_prompt(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paint_prompt(state, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_CTLCOLOREDIT: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        return state->edit_helper.handle_ctlcolor(dc, state->theme, true);
    }

    case WM_MOUSEMOVE: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        const int hot = state->pressed_button == 0 ? button_at(state, pt) : state->hover_button;
        if (hot != state->hover_button) {
            state->hover_button = hot;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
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
        if (state->pressed_button == 0 && state->hover_button != 0) {
            state->hover_button = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONDOWN: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (state->edit)
            SetFocus(state->edit);
        const int id = button_at(state, pt);
        if (id != 0) {
            state->pressed_button = id;
            state->hover_button = id;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        const int pressed = state->pressed_button;
        state->pressed_button = 0;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        if (pressed != 0 && button_at(state, pt) == pressed) {
            if (pressed == 1)
                prompt_try_confirm(state);
            else
                prompt_cancel(state); // Cancel and Close (3) both dismiss
        }
        state->hover_button = button_at(state, pt);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (state->pressed_button != 0) {
            state->pressed_button = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE)
            prompt_cancel(state);
        else if (wparam == VK_RETURN) {
            // Confirm dialogs default to Cancel (former MB_DEFBUTTON2).
            if (state->confirm_mode)
                prompt_cancel(state);
            else
                prompt_try_confirm(state);
        }
        return 0;

    case WM_CLOSE:
        // Stop the loop; the owner is re-enabled and re-activated before the
        // popup is destroyed so Windows never flashes the window behind us.
        state->closing = true;
        return 0;

    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        state->hwnd = nullptr;
        state->edit = nullptr;
        return DefWindowProcW(hwnd, msg, wparam, lparam);

    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_prompt_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = prompt_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kPromptClass;
    RegisterClassExW(&wc);
    registered = true;
}

} // namespace

namespace {

bool show_prompt_window(HWND owner, const Theme& theme, const std::wstring& title,
                        const std::wstring& label, const std::wstring& initial,
                        const std::wstring& ok_label, bool confirm_mode,
                        std::wstring* out_text, size_t max_chars)
{
    register_prompt_class();
    const HINSTANCE instance = GetModuleHandleW(nullptr);

    int dpi = owner && IsWindow(owner) ? static_cast<int>(GetDpiForWindow(owner)) : 0;
    if (dpi <= 0)
        dpi = 96;

    PromptState state;
    state.theme = theme;
    state.fonts = make_ui_fonts(dpi);
    state.dpi = dpi;
    state.title = title;
    state.confirm_mode = confirm_mode;
    state.label = label;
    if (confirm_mode) {
        state.message_lines =
            wrap_message_lines(state.fonts.body, label, MulDiv(340, dpi, 96));
    }
    state.ok_label = ok_label.empty() ? L"OK" : ok_label;
    state.out = out_text;
    ThemedEditCallbacks edit_callbacks;
    edit_callbacks.on_enter = [&state]() { prompt_try_confirm(&state); };
    edit_callbacks.on_escape = [&state]() { prompt_cancel(&state); };
    state.edit_helper.set_callbacks(std::move(edit_callbacks));
    state.edit_helper.set_theme(theme);
    state.edit_helper.set_font(state.fonts.body);

    // Borderless popup with a custom caption (drawn in paint_prompt); the
    // system frame would render as a pre-Windows-11 dialog.
    const DWORD style = WS_POPUP | WS_CLIPCHILDREN;
    const DWORD exstyle = 0;
    const int height_logical =
        confirm_mode
            ? 38 + 14 +
                  std::max(1, static_cast<int>(state.message_lines.size())) * 20 + 16 + 30 + 16
            : 38 + 14 + 20 + 8 + 34 + 16 + 30 + 16;
    const int w = MulDiv(380, dpi, 96);
    const int h = MulDiv(height_logical, dpi, 96);

    const bool has_owner = owner && IsWindow(owner);
    int x = 0;
    int y = 0;
    if (has_owner) {
        RECT orc{};
        GetWindowRect(owner, &orc);
        x = orc.left + ((orc.right - orc.left) - w) / 2;
        y = orc.top + ((orc.bottom - orc.top) - h) / 2;
    } else {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        x = work.left + ((work.right - work.left) - w) / 2;
        y = work.top + ((work.bottom - work.top) - h) / 2;
    }
    HMONITOR mon = MonitorFromWindow(has_owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        const int work_left = static_cast<int>(mi.rcWork.left);
        const int work_top = static_cast<int>(mi.rcWork.top);
        const int work_right = static_cast<int>(mi.rcWork.right);
        const int work_bottom = static_cast<int>(mi.rcWork.bottom);
        x = std::clamp(x, work_left, std::max(work_left, work_right - w));
        y = std::clamp(y, work_top, std::max(work_top, work_bottom - h));
    }

    HWND hwnd = CreateWindowExW(exstyle, kPromptClass, title.c_str(), style, x, y, w, h, owner,
                                nullptr, instance, &state);
    if (!hwnd)
        return false;
    state.hwnd = hwnd;
    state.owner = has_owner ? owner : nullptr;
    apply_window_theme(hwnd, theme);
    if (HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, MulDiv(24, dpi, 96),
                                      MulDiv(24, dpi, 96))) {
        SetWindowRgn(hwnd, rgn, TRUE);
    }

    if (!confirm_mode)
        state.edit =
            state.edit_helper.create(hwnd, kEditId, initial, static_cast<int>(max_chars));
    // Size the EDIT before selecting its text: selecting while it is still the
    // 10 px creation size scrolls the caret to the end and leaves long names
    // showing only their tail.
    layout_prompt(&state);
    if (state.edit) {
        SendMessageW(state.edit, EM_SETSEL, 0, -1);
        SetFocus(state.edit);
    }

    if (has_owner)
        EnableWindow(owner, FALSE);
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    if (state.edit)
        SetFocus(state.edit);
    else
        SetFocus(hwnd);

    bool quit_requested = false;
    while (IsWindow(hwnd) && !quit_requested && !state.closing) {
        MSG msg{};
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0)
                PostQuitMessage(static_cast<int>(msg.wParam));
            quit_requested = true;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (has_owner && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    return state.confirmed;
}

} // namespace

bool prompt_text(HWND owner, const Theme& theme, const std::wstring& title,
                 const std::wstring& label, const std::wstring& initial,
                 const std::wstring& ok_label, std::wstring& out_text, size_t max_chars)
{
    std::wstring value;
    if (!show_prompt_window(owner, theme, title, label, initial, ok_label, false, &value,
                            max_chars))
        return false;
    out_text = value;
    return true;
}

bool confirm_dialog(HWND owner, const Theme& theme, const std::wstring& title,
                    const std::wstring& message)
{
    return show_prompt_window(owner, theme, title, message, L"", L"OK", true, nullptr, 0);
}
