#include "dialog_component.h"

#include <algorithm>
#include <commctrl.h>
#include <cwchar>
#include <utility>
#include <vector>

#include "format.h"
#include "themed_edit.h"

namespace dialogui {

int px(int dpi, int logical)
{
    return MulDiv(logical, dpi > 0 ? dpi : 96, 96);
}

UiFont title_font(int dpi)
{
    return make_ui_font(16, 600, L"Segoe UI Variable Display", dpi);
}

std::vector<std::wstring> wrap_lines(const UiFont& font, const std::wstring& text,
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

void apply_frame(HWND hwnd, int width_px, int height_px, int dpi, const Theme& theme)
{
    if (!hwnd)
        return;
    apply_window_theme(hwnd, theme);
    const int r = px(dpi, kRadiusLogical);
    if (HRGN rgn = CreateRoundRectRgn(0, 0, width_px + 1, height_px + 1, r * 2, r * 2))
        SetWindowRgn(hwnd, rgn, TRUE);
}

void paint_surface(Canvas& canvas, const Theme& theme, int w, int h, int dpi)
{
    (void)dpi;
    canvas.ring(0, 0, w, h, canvas.s(kRadiusLogical), 1, theme.border, theme.card);
}

void paint_title_row(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                     const UiFont& title_font, int dpi, const RECT& title_rect,
                     const RECT& close_rect, const std::wstring& title, bool close_hot,
                     bool close_pressed)
{
    (void)dpi;
    canvas.text(title_font, title, title_rect, DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER,
                theme.text);
    if (close_rect.right > close_rect.left) {
        if (close_hot) {
            const int inset = canvas.s(2);
            canvas.round_fill(close_rect.left + inset, close_rect.top + inset,
                              close_rect.right - inset, close_rect.bottom - inset,
                              canvas.s(ui_metrics::kRadiusSmall),
                              close_pressed ? style_press_fill(theme) : style_control_hover(theme));
        }
        canvas.text(fonts.icons, glyph::kCancel, close_rect, DT_CENTER,
                    close_hot ? theme.text : theme.text2);
    }
}

ButtonLayout layout_buttons(int content_left, int content_right, int y, int dpi,
                            const std::wstring& action_label, bool show_cancel)
{
    ButtonLayout out;
    out.has_cancel = show_cancel;
    const UiFont button_font = make_ui_font(12, 600, L"Segoe UI Variable Text", dpi);
    const int h = px(dpi, kButtonHLogical);
    const int gap = px(dpi, kButtonGapLogical);
    const int min_w = px(dpi, kButtonMinWLogical);
    const int pad_x = px(dpi, 12);
    const int action_w =
        std::max(min_w, static_cast<int>(text_measure(button_font, action_label).cx) + pad_x * 2);
    int right = content_right;
    if (show_cancel) {
        const int cancel_w =
            std::max(min_w, static_cast<int>(text_measure(button_font, L"Cancel").cx) +
                                pad_x * 2);
        out.cancel = { right - cancel_w, y, right, y + h };
        right = out.cancel.left - gap;
    }
    out.action = { right - action_w, y, right, y + h };
    if (out.action.left < content_left)
        out.action.left = content_left;
    return out;
}

static COLORREF contrast_text(COLORREF fill)
{
    const int lum = (GetRValue(fill) * 299 + GetGValue(fill) * 587 + GetBValue(fill) * 114) / 1000;
    return lum > 145 ? RGB(20, 20, 20) : RGB(255, 255, 255);
}

static void paint_button_frame(Canvas& canvas, const Theme& theme, const RECT& rect,
                               COLORREF fill, COLORREF border, bool focused, int radius)
{
    const int r = radius > 0 ? radius : canvas.s(kRadiusLogical);
    if (focused) {
        canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, r, fill, theme.accent);
        const int th = std::max(1, canvas.s(2));
        canvas.ring(rect.left, rect.top, rect.right, rect.bottom, r, th, theme.accent, fill);
    } else {
        canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, r, fill, border);
    }
}

void paint_action_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                         const RECT& rect, const std::wstring& label, bool destructive,
                         bool enabled, bool focused, bool hot, bool down, int radius)
{
    COLORREF fill;
    COLORREF border;
    COLORREF text;
    if (!enabled) {
        fill = blend_color(theme.card, theme.text, theme.dark ? 0.14 : 0.08);
        border = theme.border;
        text = style_disabled(theme);
    } else if (destructive) {
        fill = down ? blend_color(theme.bad, RGB(0, 0, 0), 0.16)
                    : hot ? blend_color(theme.bad, theme.text, 0.12) : theme.bad;
        border = fill;
        text = contrast_text(fill);
    } else {
        fill = down ? style_accent_pressed(theme)
                    : hot ? style_accent_hover(theme) : theme.accent;
        border = fill;
        text = theme.on_accent;
    }
    paint_button_frame(canvas, theme, rect, fill, border, enabled && focused, radius);
    canvas.text(font, label, rect, DT_CENTER, text);
}

void paint_cancel_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                         const RECT& rect, bool focused, bool hot, bool down, int radius)
{
    const COLORREF fill = style_neutral_fill(theme, hot, down);
    paint_button_frame(canvas, theme, rect, fill, theme.border, focused, radius);
    canvas.text(font, L"Cancel", rect, DT_CENTER, theme.text);
}

namespace {
constexpr wchar_t kVeilClass[] = L"LightMusic.DialogVeil";

LRESULT CALLBACK veil_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    HWND card = reinterpret_cast<HWND>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return TRUE;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        HBRUSH black = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(dc, &rc, black);
        DeleteObject(black);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        if (card && IsWindow(card))
            PostMessageW(card, kBackdropCloseMessage, 0, 0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_veil_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = veil_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kVeilClass;
    RegisterClassExW(&wc);
    registered = true;
}
} // namespace

void create_veil(HWND owner, const Theme& theme, HWND card_hwnd, HWND* veil_out)
{
    *veil_out = nullptr;
    register_veil_class();
    RECT target{};
    if (owner && IsWindow(owner))
        GetWindowRect(owner, &target);
    if (target.right <= target.left || target.bottom <= target.top) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &target, 0);
        if (target.right <= target.left || target.bottom <= target.top)
            target = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    const int w = target.right - target.left;
    const int h = target.bottom - target.top;
    HWND veil = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                kVeilClass, L"", WS_POPUP, target.left, target.top, w, h,
                                owner, nullptr, GetModuleHandleW(nullptr), card_hwnd);
    if (!veil)
        return;
    SetLayeredWindowAttributes(veil, 0, static_cast<BYTE>(theme.dark ? 140 : 89), LWA_ALPHA);
    ShowWindow(veil, SW_SHOWNOACTIVATE);
    *veil_out = veil;
}

void destroy_veil(HWND veil)
{
    if (veil && IsWindow(veil))
        DestroyWindow(veil);
}

void restore_owner_focus(HWND owner, HWND prev_focus)
{
    if (owner && IsWindow(owner)) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
    if (prev_focus && IsWindow(prev_focus) && IsWindowEnabled(prev_focus))
        SetFocus(prev_focus);
    else if (owner && IsWindow(owner))
        SetFocus(owner);
}

} // namespace dialogui

namespace {

constexpr wchar_t kModalClass[] = L"LightMusic.ModalDialog";
constexpr int kEditId = 1001;
constexpr UINT kBackdropMessage = dialogui::kBackdropCloseMessage;

enum class ModalKind { Prompt, Confirm, Alert };
enum { FocusNone = 0, FocusAction = 1, FocusCancel = 2, FocusEdit = 3, FocusClose = 4 };

struct ModalState {
    HWND hwnd = nullptr;
    HWND edit = nullptr;
    HWND owner = nullptr;
    HWND prev_focus = nullptr;
    HDC layer_dc = nullptr;
    HBITMAP layer_bmp = nullptr;
    HGDIOBJ layer_old = nullptr;
    void* layer_bits = nullptr;
    int layer_w = 0;
    int layer_h = 0;
    int win_x = 0;
    int win_y = 0;
    int win_w = 0;
    int win_h = 0;
    int card_x = 0;
    int card_y = 0;
    bool layered = false;
    ThemedEdit edit_helper;
    Theme theme;
    UiFonts fonts;
    UiFont title_font;
    int dpi = 96;
    ModalKind kind = ModalKind::Prompt;
    std::wstring title;
    std::wstring label;
    std::wstring placeholder;
    std::wstring initial;
    std::wstring action_label;
    std::wstring error_text;
    std::wstring* out = nullptr;
    bool destructive = false;
    bool label_as_placeholder = false;
    std::vector<std::wstring> message_lines;
    bool confirmed = false;
    bool closing = false;
    int width_px = 0;
    int height_px = 0;
    int hover_id = 0;
    int pressed_id = 0;
    int focus_id = FocusNone;
    bool tracking = false;
    RECT title_rect{};
    RECT close_rect{};
    RECT label_rect{};
    RECT field_rect{};
    RECT error_rect{};
    RECT message_rect{};
    RECT action_rect{};
    RECT cancel_rect{};
    bool has_cancel = false;
};

std::wstring edit_text(ModalState* s)
{
    if (!s->edit)
        return std::wstring();
    const int len = GetWindowTextLengthW(s->edit);
    if (len <= 0)
        return std::wstring();
    std::wstring value(static_cast<size_t>(len) + 1, L'\0');
    const int got = GetWindowTextW(s->edit, &value[0], len + 1);
    value.resize(got > 0 ? static_cast<size_t>(got) : 0);
    return value;
}

bool action_enabled(ModalState* s)
{
    if (s->kind != ModalKind::Prompt)
        return true;
    return !trim_ws(s->edit ? edit_text(s) : s->initial).empty();
}

void compute_modal_geometry(ModalState* s);

void release_layer_surface(ModalState* s)
{
    if (!s)
        return;
    if (s->layer_dc) {
        if (s->layer_old)
            SelectObject(s->layer_dc, s->layer_old);
        if (s->layer_bmp)
            DeleteObject(s->layer_bmp);
        DeleteDC(s->layer_dc);
    }
    s->layer_dc = nullptr;
    s->layer_bmp = nullptr;
    s->layer_old = nullptr;
    s->layer_bits = nullptr;
    s->layer_w = 0;
    s->layer_h = 0;
}

void modal_layout(ModalState* s, bool apply)
{
    const int w = s->width_px;
    const int pad = dialogui::px(s->dpi, dialogui::kPaddingLogical);
    const int content_left = pad;
    const int content_right = w - pad;
    const int cy = pad;
    const int title_row = dialogui::px(s->dpi, dialogui::kTitleRowLogical);
    const int close_sz = dialogui::px(s->dpi, dialogui::kCloseSizeLogical);
    s->close_rect = { content_right - close_sz, cy, content_right, cy + close_sz };
    s->title_rect = { content_left, cy, s->close_rect.left - dialogui::px(s->dpi, 8),
                      cy + title_row };
    int y = cy + title_row + dialogui::px(s->dpi, dialogui::kTitleContentGapLogical);

    if (s->kind == ModalKind::Prompt) {
        if (!s->label_as_placeholder && !s->label.empty()) {
            s->label_rect = { content_left, y, content_right, y + dialogui::px(s->dpi, 18) };
            y += dialogui::px(s->dpi, 18) + dialogui::px(s->dpi, 8);
        } else {
            s->label_rect = RECT{};
        }
        s->field_rect = { content_left, y, content_right, y + dialogui::px(s->dpi, 36) };
        y += dialogui::px(s->dpi, 36);
        if (!s->error_text.empty()) {
            const int eh = dialogui::px(s->dpi, 18);
            s->error_rect = { content_left, y + dialogui::px(s->dpi, 6), content_right,
                              y + dialogui::px(s->dpi, 6) + eh };
            y += dialogui::px(s->dpi, 6) + eh;
        } else {
            s->error_rect = RECT{};
        }
    } else {
        const int line_h = dialogui::px(s->dpi, 20);
        const int lines = std::max(1, static_cast<int>(s->message_lines.size()));
        s->message_rect = { content_left, y, content_right, y + lines * line_h };
        y += lines * line_h;
    }

    y += dialogui::px(s->dpi, dialogui::kContentButtonsGapLogical);
    const dialogui::ButtonLayout buttons = dialogui::layout_buttons(
        content_left, content_right, y, s->dpi, s->action_label, s->has_cancel);
    s->action_rect = buttons.action;
    s->cancel_rect = buttons.cancel;
    s->height_px = y + dialogui::px(s->dpi, dialogui::kButtonHLogical) + pad;

    if (!apply)
        return;
    if (s->edit) {
        const int inset_x = dialogui::px(s->dpi, 8);
        const int frame_h = static_cast<int>(s->field_rect.bottom - s->field_rect.top);
        const int eh = std::min(frame_h - dialogui::px(s->dpi, 4),
                                s->edit_helper.line_height() + dialogui::px(s->dpi, 2));
        const int ew = std::max(1, static_cast<int>(s->field_rect.right - s->field_rect.left) -
                                       2 * inset_x);
        const int ex = s->card_x + s->field_rect.left + inset_x;
        const int ey = s->card_y + s->field_rect.top + (frame_h - eh) / 2;
        MoveWindow(s->edit, ex, ey, ew, std::max(1, eh), TRUE);
    }
}

void modal_prepare(ModalState& s)
{
    s.fonts = make_ui_fonts(s.dpi);
    s.title_font = dialogui::title_font(s.dpi);
    const int pad = dialogui::px(s.dpi, dialogui::kPaddingLogical);
    if (s.kind == ModalKind::Prompt) {
        s.width_px = dialogui::px(s.dpi, 400);
        s.has_cancel = true;
    } else {
        s.action_label = s.action_label.empty() ? L"Close" : s.action_label;
        s.has_cancel = s.kind == ModalKind::Confirm;
        s.width_px = dialogui::px(s.dpi, 400);
        s.message_lines = dialogui::wrap_lines(s.fonts.body, s.label, s.width_px - 2 * pad);
        if (s.kind == ModalKind::Confirm && s.message_lines.size() > 3) {
            s.width_px = dialogui::px(s.dpi, 480);
            s.message_lines = dialogui::wrap_lines(s.fonts.body, s.label, s.width_px - 2 * pad);
        }
    }
    modal_layout(&s, false);
}

void modal_set_error(ModalState* s, const std::wstring& error)
{
    if (!s || s->error_text == error)
        return;
    s->error_text = error;
    modal_layout(s, false);
    if (s->hwnd && IsWindow(s->hwnd)) {
        compute_modal_geometry(s);
        SetWindowPos(s->hwnd, nullptr, s->win_x, s->win_y, s->win_w, s->win_h,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        modal_layout(s, true);
        InvalidateRect(s->hwnd, nullptr, FALSE);
    }
}

std::wstring required_error(const ModalState* s)
{
    std::wstring label = s->label;
    for (wchar_t& c : label) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    if (label.find(L"name") != std::wstring::npos)
        return L"Enter a name.";
    if (label.find(L"link") != std::wstring::npos || label.find(L"url") != std::wstring::npos)
        return L"Enter a link.";
    return L"Enter a value.";
}

int modal_button_at(ModalState* s, POINT pt)
{
    if (point_in(s->close_rect, pt))
        return FocusClose;
    if (point_in(s->action_rect, pt))
        return FocusAction;
    if (s->has_cancel && point_in(s->cancel_rect, pt))
        return FocusCancel;
    return FocusNone;
}

void modal_close(ModalState* s, bool confirmed)
{
    s->confirmed = confirmed;
    s->closing = true;
    if (s->hwnd)
        PostMessageW(s->hwnd, WM_CLOSE, 0, 0);
}

void modal_try_confirm(ModalState* s)
{
    if (!s)
        return;
    if (s->kind == ModalKind::Prompt) {
        const std::wstring value = trim_ws(s->edit ? edit_text(s) : s->initial);
        if (value.empty()) {
            modal_set_error(s, required_error(s));
            if (s->edit)
                SetFocus(s->edit);
            s->focus_id = FocusEdit;
            InvalidateRect(s->hwnd, nullptr, FALSE);
            return;
        }
        if (s->out)
            *s->out = value;
        modal_close(s, true);
        return;
    }
    modal_close(s, true);
}

void modal_cancel(ModalState* s)
{
    if (s)
        modal_close(s, false);
}

std::vector<int> focus_cycle(ModalState* s)
{
    std::vector<int> ids;
    if (s->kind == ModalKind::Prompt)
        ids.push_back(FocusEdit);
    if (action_enabled(s))
        ids.push_back(FocusAction);
    if (s->has_cancel)
        ids.push_back(FocusCancel);
    return ids;
}

void modal_move_focus(ModalState* s, bool backward)
{
    std::vector<int> ids = focus_cycle(s);
    if (ids.empty())
        return;
    int cur = s->focus_id;
    if (s->edit && GetFocus() == s->edit)
        cur = FocusEdit;
    int idx = 0;
    if (std::find(ids.begin(), ids.end(), cur) == ids.end()) {
        const int next = backward ? ids.back() : ids.front();
        s->focus_id = next;
    } else {
        idx = static_cast<int>(std::find(ids.begin(), ids.end(), cur) - ids.begin());
        idx = backward ? (idx - 1 + static_cast<int>(ids.size())) %
                             static_cast<int>(ids.size())
                       : (idx + 1) % static_cast<int>(ids.size());
        s->focus_id = ids[static_cast<size_t>(idx)];
    }
    if (s->focus_id == FocusEdit && s->edit)
        SetFocus(s->edit);
    else if (s->hwnd)
        SetFocus(s->hwnd);
    InvalidateRect(s->hwnd, nullptr, FALSE);
}

void paint_modal(Canvas& canvas, ModalState* s)
{
    const int w = s->width_px;
    const int h = s->height_px;
    if (w <= 0 || h <= 0)
        return;
    const Theme& theme = s->theme;
    auto S = [&canvas](int v) { return canvas.s(v); };
    dialogui::paint_surface(canvas, theme, w, h, s->dpi);
    const bool close_hot = s->hover_id == FocusClose;
    const bool close_down = close_hot && s->pressed_id == FocusClose;
    dialogui::paint_title_row(canvas, theme, s->fonts, s->title_font, s->dpi, s->title_rect,
                              s->close_rect, s->title, close_hot, close_down);

    if (s->kind == ModalKind::Prompt) {
        if (s->label_rect.bottom > s->label_rect.top)
            canvas.text(s->fonts.body, s->label, s->label_rect,
                        DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text2);
        const bool edit_focus =
            s->focus_id == FocusEdit &&
            (!s->edit || GetFocus() == s->edit);
        const bool focused = edit_focus || !s->edit;
        const COLORREF edge = focused ? theme.accent : theme.border;
        canvas.ring(s->field_rect.left, s->field_rect.top, s->field_rect.right,
                    s->field_rect.bottom, S(ui_metrics::kRadiusControl),
                    focused ? std::max(1, S(2)) : 1, edge, theme.control);
        if (!s->edit) {
            RECT tr = s->field_rect;
            tr.left += dialogui::px(s->dpi, 8);
            tr.right -= dialogui::px(s->dpi, 8);
            const bool has_value = !s->initial.empty();
            canvas.text(s->fonts.body, has_value ? s->initial : s->placeholder, tr,
                        DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER,
                        has_value ? theme.text : theme.text2);
        }
        if (s->error_rect.bottom > s->error_rect.top)
            canvas.text(s->fonts.small, s->error_text, s->error_rect,
                        DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.bad);
    } else {
        const int line_h = dialogui::px(s->dpi, 20);
        for (size_t i = 0; i < s->message_lines.size(); ++i) {
            RECT lr{ s->message_rect.left,
                     s->message_rect.top + static_cast<int>(i) * line_h,
                     s->message_rect.right,
                     s->message_rect.top + static_cast<int>(i + 1) * line_h };
            canvas.text(s->fonts.body, s->message_lines[i], lr,
                        DT_LEFT | DT_END_ELLIPSIS | DT_VCENTER, theme.text);
        }
    }

    const bool enabled = action_enabled(s);
    const int radius = S(ui_metrics::kRadiusControl);
    dialogui::paint_action_button(canvas, theme, s->fonts.button, s->action_rect,
                                  s->action_label, s->destructive, enabled,
                                  s->focus_id == FocusAction, s->hover_id == FocusAction,
                                  s->pressed_id == FocusAction && s->hover_id == FocusAction,
                                  radius);
    if (s->has_cancel) {
        dialogui::paint_cancel_button(canvas, theme, s->fonts.button, s->cancel_rect,
                                      s->focus_id == FocusCancel, s->hover_id == FocusCancel,
                                      s->pressed_id == FocusCancel &&
                                          s->hover_id == FocusCancel,
                                      radius);
    }
}

bool ensure_layer_surface(ModalState* s, int w, int h)
{
    if (s->layer_dc && s->layer_w == w && s->layer_h == h && s->layer_bits)
        return true;
    release_layer_surface(s);
    if (w <= 0 || h <= 0)
        return false;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp)
            DeleteObject(bmp);
        DeleteDC(dc);
        return false;
    }
    s->layer_dc = dc;
    s->layer_bmp = bmp;
    s->layer_old = SelectObject(dc, bmp);
    s->layer_bits = bits;
    s->layer_w = w;
    s->layer_h = h;
    return true;
}

bool inside_round_rect(int x, int y, int w, int h, int r)
{
    if (x < 0 || y < 0 || x >= w || y >= h)
        return false;
    const float fx = static_cast<float>(x) + 0.5f;
    const float fy = static_cast<float>(y) + 0.5f;
    const float rf = static_cast<float>(r);
    float dx = 0.0f;
    float dy = 0.0f;
    if (fx < rf)
        dx = rf - fx;
    else if (fx > static_cast<float>(w) - rf)
        dx = fx - (static_cast<float>(w) - rf);
    if (fy < rf)
        dy = rf - fy;
    else if (fy > static_cast<float>(h) - rf)
        dy = fy - (static_cast<float>(h) - rf);
    return dx * dx + dy * dy <= rf * rf + 0.25f;
}

void modal_update_layered(ModalState* s)
{
    if (!s || !s->hwnd || !IsWindow(s->hwnd) || !s->layered)
        return;
    if (!ensure_layer_surface(s, s->win_w, s->win_h))
        return;
    const BYTE veil_alpha = static_cast<BYTE>(s->theme.dark ? 140 : 89);
    const uint32_t veil_px = static_cast<uint32_t>(veil_alpha) << 24;
    uint32_t* px = static_cast<uint32_t*>(s->layer_bits);
    const size_t total = static_cast<size_t>(s->win_w) * static_cast<size_t>(s->win_h);
    std::fill_n(px, total, veil_px);

    Canvas canvas;
    if (canvas.begin(s->layer_dc, s->width_px, s->height_px, s->theme.card, s->dpi)) {
        paint_modal(canvas, s);
        canvas.end(s->card_x, s->card_y);
    }

    const int radius = dialogui::px(s->dpi, dialogui::kRadiusLogical);
    for (int y = 0; y < s->height_px; ++y) {
        const int py = s->card_y + y;
        if (py < 0 || py >= s->win_h)
            continue;
        uint32_t* row = px + static_cast<size_t>(py) * static_cast<size_t>(s->win_w);
        for (int x = 0; x < s->width_px; ++x) {
            const int px_x = s->card_x + x;
            if (px_x < 0 || px_x >= s->win_w)
                continue;
            if (inside_round_rect(x, y, s->width_px, s->height_px, radius))
                row[px_x] |= 0xFF000000u;
            else
                row[px_x] = veil_px;
        }
    }

    POINT dst{ s->win_x, s->win_y };
    SIZE size{ s->win_w, s->win_h };
    POINT src{ 0, 0 };
    BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(s->hwnd, nullptr, &dst, &size, s->layer_dc, &src, 0, &blend,
                        ULW_ALPHA);
}

bool modal_card_contains(const ModalState* s, LPARAM lparam)
{
    const int x = static_cast<short>(LOWORD(lparam));
    const int y = static_cast<short>(HIWORD(lparam));
    return x >= s->card_x && x < s->card_x + s->width_px && y >= s->card_y &&
           y < s->card_y + s->height_px;
}

POINT modal_card_point(const ModalState* s, LPARAM lparam)
{
    return POINT{ static_cast<short>(LOWORD(lparam)) - s->card_x,
                  static_cast<short>(HIWORD(lparam)) - s->card_y };
}

void modal_backdrop_click(ModalState* s)
{
    if (s->kind != ModalKind::Prompt || trim_ws(edit_text(s)).empty())
        modal_cancel(s);
    else if (s->edit)
        SetFocus(s->edit);
}

LRESULT CALLBACK modal_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    ModalState* s = reinterpret_cast<ModalState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        s = static_cast<ModalState*>(create->lpCreateParams);
        if (s) {
            s->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
        }
    }
    if (!s)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_SIZE:
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        if (s->layered) {
            modal_update_layered(s);
            ValidateRect(hwnd, nullptr);
            return 0;
        }
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        Canvas canvas;
        if (canvas.begin(dc, s->width_px, s->height_px, s->theme.card, s->dpi)) {
            paint_modal(canvas, s);
            canvas.end(0, 0);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        return s->edit_helper.handle_ctlcolor(reinterpret_cast<HDC>(wparam), s->theme, true);
    case WM_COMMAND:
        if (HIWORD(wparam) == EN_CHANGE) {
            s->edit_helper.handle_command(EN_CHANGE);
            if (!s->error_text.empty() && !trim_ws(edit_text(s)).empty())
                modal_set_error(s, L"");
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEMOVE: {
        const POINT pt = modal_card_point(s, lparam);
        const int hot = s->pressed_id == 0 ? modal_button_at(s, pt) : s->hover_id;
        if (hot != s->hover_id) {
            s->hover_id = hot;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (!s->tracking) {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd;
            if (TrackMouseEvent(&track))
                s->tracking = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        s->tracking = false;
        if (s->hover_id != 0) {
            s->hover_id = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        if (!modal_card_contains(s, lparam)) {
            modal_backdrop_click(s);
            return 0;
        }
        const POINT pt = modal_card_point(s, lparam);
        const int id = modal_button_at(s, pt);
        if (id != FocusNone) {
            s->pressed_id = id;
            s->hover_id = id;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (s->edit && point_in(s->field_rect, pt)) {
            s->focus_id = FocusEdit;
            SetFocus(s->edit);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        const POINT pt = modal_card_point(s, lparam);
        const int pressed = s->pressed_id;
        s->pressed_id = 0;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        if (pressed != 0 && modal_button_at(s, pt) == pressed) {
            if (pressed == FocusAction)
                modal_try_confirm(s);
            else
                modal_cancel(s);
        }
        s->hover_id = modal_button_at(s, pt);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (s->pressed_id != 0) {
            s->pressed_id = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE)
            modal_cancel(s);
        else if (wparam == VK_RETURN)
            modal_try_confirm(s);
        else if (wparam == VK_TAB)
            modal_move_focus(s, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
        return 0;
    case kBackdropMessage:
        modal_backdrop_click(s);
        return 0;
    case WM_CLOSE:
        s->closing = true;
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        s->hwnd = nullptr;
        s->edit = nullptr;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_modal_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = modal_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kModalClass;
    RegisterClassExW(&wc);
    registered = true;
}

void center_window(HWND owner, int w, int h, int& x, int& y)
{
    const bool has_owner = owner && IsWindow(owner);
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
    HMONITOR mon = MonitorFromWindow(has_owner ? owner : GetDesktopWindow(),
                                     MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        const int wl = static_cast<int>(mi.rcWork.left);
        const int wt = static_cast<int>(mi.rcWork.top);
        const int wr = static_cast<int>(mi.rcWork.right);
        const int wb = static_cast<int>(mi.rcWork.bottom);
        x = std::clamp(x, wl, std::max(wl, wr - w));
        y = std::clamp(y, wt, std::max(wt, wb - h));
    }
}

void compute_modal_geometry(ModalState* s)
{
    RECT anchor{};
    const bool has_owner = s->owner && IsWindow(s->owner);
    if (has_owner)
        GetWindowRect(s->owner, &anchor);
    if (anchor.right <= anchor.left || anchor.bottom <= anchor.top) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &anchor, 0);
        if (anchor.right <= anchor.left || anchor.bottom <= anchor.top)
            anchor = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    int x = 0, y = 0;
    center_window(has_owner ? s->owner : nullptr, s->width_px, s->height_px, x, y);
    int left = static_cast<int>(anchor.left);
    int top = static_cast<int>(anchor.top);
    int right = static_cast<int>(anchor.right);
    int bottom = static_cast<int>(anchor.bottom);
    left = std::min(left, x);
    top = std::min(top, y);
    right = std::max(right, x + s->width_px);
    bottom = std::max(bottom, y + s->height_px);
    s->win_x = left;
    s->win_y = top;
    s->win_w = right - left;
    s->win_h = bottom - top;
    s->card_x = x - left;
    s->card_y = y - top;
}

bool run_modal(ModalState& state)
{
    register_modal_class();
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    const bool has_owner = state.owner && IsWindow(state.owner);
    state.prev_focus = GetFocus();
    modal_prepare(state);
    compute_modal_geometry(&state);

    HWND hwnd = CreateWindowExW(WS_EX_LAYERED, kModalClass, state.title.c_str(),
                                WS_POPUP | WS_CLIPCHILDREN, state.win_x, state.win_y,
                                state.win_w, state.win_h,
                                has_owner ? state.owner : nullptr, nullptr, instance, &state);
    if (!hwnd)
        return false;
    state.hwnd = hwnd;
    state.layered = true;
    apply_window_theme(hwnd, state.theme);

    if (state.kind == ModalKind::Prompt) {
        ThemedEditCallbacks callbacks;
        callbacks.on_enter = [&state]() { modal_try_confirm(&state); };
        callbacks.on_escape = [&state]() { modal_cancel(&state); };
        callbacks.on_change = [&state]() {
            if (!state.error_text.empty() && !trim_ws(edit_text(&state)).empty())
                modal_set_error(&state, L"");
        };
        state.edit_helper.set_callbacks(std::move(callbacks));
        state.edit_helper.set_theme(state.theme);
        state.edit_helper.set_font(state.fonts.body);
        state.edit = state.edit_helper.create(hwnd, kEditId, state.initial, 200);
        if (state.edit && !state.placeholder.empty())
            SendMessageW(state.edit, EM_SETCUEBANNER, TRUE,
                         reinterpret_cast<LPARAM>(state.placeholder.c_str()));
        modal_layout(&state, true);
    }

    modal_update_layered(&state);
    if (has_owner)
        EnableWindow(state.owner, FALSE);
    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
    if (state.kind == ModalKind::Prompt && state.edit) {
        state.focus_id = FocusEdit;
        SendMessageW(state.edit, EM_SETSEL, 0, -1);
        SetFocus(state.edit);
    } else {
        state.focus_id = state.destructive && state.has_cancel ? FocusCancel : FocusAction;
        SetFocus(hwnd);
    }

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
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB) {
            modal_move_focus(&state, (GetKeyState(VK_SHIFT) & 0x8000) != 0);
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    release_layer_surface(&state);
    dialogui::restore_owner_focus(has_owner ? state.owner : nullptr, state.prev_focus);
    return state.confirmed;
}

int dpi_for_owner(HWND owner)
{
    int dpi = owner && IsWindow(owner) ? static_cast<int>(GetDpiForWindow(owner)) : 0;
    return dpi > 0 ? dpi : 96;
}

} // namespace

bool dialog_prompt(HWND owner, const Theme& theme, const std::wstring& title,
                   const std::wstring& label, const std::wstring& placeholder,
                   const std::wstring& initial, const std::wstring& action_label,
                   bool destructive, bool label_as_placeholder, std::wstring& out_text,
                   size_t max_chars)
{
    (void)max_chars;
    ModalState state;
    state.owner = owner && IsWindow(owner) ? owner : nullptr;
    state.theme = theme;
    state.dpi = dpi_for_owner(owner);
    state.kind = ModalKind::Prompt;
    state.title = title;
    state.label = label;
    state.placeholder = !placeholder.empty() ? placeholder : (label_as_placeholder ? label : L"");
    state.label_as_placeholder = label_as_placeholder;
    state.initial = initial;
    state.action_label = action_label.empty() ? L"Save" : action_label;
    state.destructive = destructive;
    std::wstring value;
    state.out = &value;
    if (!run_modal(state))
        return false;
    out_text = value;
    return true;
}

bool dialog_confirm(HWND owner, const Theme& theme, const std::wstring& title,
                    const std::wstring& message, const std::wstring& action_label,
                    bool destructive)
{
    ModalState state;
    state.owner = owner && IsWindow(owner) ? owner : nullptr;
    state.theme = theme;
    state.dpi = dpi_for_owner(owner);
    state.kind = ModalKind::Confirm;
    state.title = title;
    state.label = message;
    state.action_label = action_label.empty() ? L"Delete" : action_label;
    state.destructive = destructive;
    return run_modal(state);
}

void dialog_alert(HWND owner, const Theme& theme, const std::wstring& title,
                  const std::wstring& message)
{
    ModalState state;
    state.owner = owner && IsWindow(owner) ? owner : nullptr;
    state.theme = theme;
    state.dpi = dpi_for_owner(owner);
    state.kind = ModalKind::Alert;
    state.title = title;
    state.label = message;
    state.action_label = L"Close";
    state.destructive = false;
    run_modal(state);
}

void dialog_render_preview(HDC dc, int w, int h, const Theme& theme, int dpi,
                           const DialogPreviewSpec& spec)
{
    ModalState state;
    state.theme = theme;
    state.dpi = dpi;
    state.title = spec.title;
    state.label = spec.body;
    state.action_label = spec.action_label;
    state.destructive = spec.destructive;
    state.label_as_placeholder = spec.label_as_placeholder;
    state.initial = spec.initial;
    state.error_text = spec.has_error ? spec.error_text : L"";
    if (spec.kind == 0) {
        state.kind = ModalKind::Prompt;
        state.placeholder = spec.label_as_placeholder ? spec.label : L"";
    } else if (spec.kind == 1) {
        state.kind = ModalKind::Confirm;
    } else {
        state.kind = ModalKind::Alert;
    }
    modal_prepare(state);
    state.focus_id = state.kind == ModalKind::Prompt
                         ? FocusEdit
                         : (state.destructive && state.has_cancel ? FocusCancel : FocusAction);
    const COLORREF veil = blend_color(theme.bg, RGB(0, 0, 0), theme.dark ? 0.55 : 0.35);
    Canvas bg;
    if (bg.begin(dc, w, h, veil, dpi))
        bg.end(0, 0);
    const int cx = std::max(0, (w - state.width_px) / 2);
    const int cy = std::max(0, (h - state.height_px) / 2);
    Canvas card;
    if (card.begin(dc, state.width_px, state.height_px, veil, dpi)) {
        paint_modal(card, &state);
        card.end(cx, cy);
    }
}
