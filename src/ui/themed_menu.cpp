#include "themed_menu.h"

#include <algorithm>
#include <cstdint>

#include <windowsx.h>

#include "gfx.h"
#include "text.h"

// Custom Windows 11 popup menu (flat surface, hairline border, accent check/
// chevron, 32 px rows, soft shadow) modeled on LightCompressor's run_win11_menu.
// No native TrackPopupMenu is used; the popup owns its message loop.

namespace {

constexpr int kMenuRowHeight = 32;
constexpr int kMenuSepHeight = 8;
constexpr int kMenuPadY = 4;
constexpr int kMenuRadius = 6;
constexpr int kMenuHoverRadius = 4;
constexpr int kMenuGlyphX = 8;
constexpr int kMenuGlyphW = 16;
constexpr int kMenuLabelX = 32;
constexpr int kMenuRightPad = 16;
constexpr int kMenuMinWidth = 140;
constexpr wchar_t kMenuClassName[] = L"LightThemedMenuPopupWindow";

struct MenuEntry {
    int id = 0;
    std::wstring label;
    std::wstring accel;
    bool enabled = true;
    bool checked = false;
    bool separator = false;
    bool is_default = false;
    const std::vector<ThemedMenuSpec>* submenu = nullptr;
    bool has_submenu() const { return submenu && !submenu->empty(); }
};

ThemedMenuTestHook g_test_hook = nullptr;

void flatten_specs(const std::vector<ThemedMenuSpec>& specs, std::vector<MenuEntry>& out)
{
    for (const ThemedMenuSpec& spec : specs) {
        MenuEntry entry;
        entry.id = spec.id;
        entry.enabled = spec.enabled;
        entry.checked = spec.checked;
        entry.separator = spec.separator;
        entry.is_default = spec.is_default;
        if (spec.separator) {
            entry.label.clear();
        } else {
            const size_t tab = spec.text.find(L'\t');
            if (tab == std::wstring::npos) {
                entry.label = spec.text;
            } else {
                entry.label = spec.text.substr(0, tab);
                entry.accel = spec.text.substr(tab + 1);
            }
            if (!spec.submenu.empty())
                entry.submenu = &spec.submenu;
        }
        out.push_back(std::move(entry));
    }
}

struct MenuPopupState {
    HWND owner = nullptr;
    const Theme* theme = nullptr;
    const UiFont* label_font = nullptr;
    const UiFont* accel_font = nullptr;
    const UiFont* icon_font = nullptr;
    const std::vector<MenuEntry>* items = nullptr;
    std::vector<RECT> hit_rects;
    int width = 0;
    int height = 0;
    int dpi = 96;
    int hover = -1;
    int pressed = -1;
    bool child_open = false;
    bool done = false;
    UINT result = 0;
    bool animating = false;
    uint64_t anim_start = 0;
    int anim_from_y = 0;
    int anim_to_y = 0;
    HWND hwnd = nullptr;

    int scale(int logical) const { return MulDiv(logical, dpi, 96); }

    int item_at(POINT pt) const
    {
        if (!items)
            return -1;
        for (size_t i = 0; i < hit_rects.size() && i < items->size(); ++i) {
            const RECT& r = hit_rects[i];
            if (r.right <= r.left)
                continue;
            if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom)
                return static_cast<int>(i);
        }
        return -1;
    }

    int first_enabled() const
    {
        if (!items)
            return -1;
        for (size_t i = 0; i < items->size(); ++i)
            if (!(*items)[i].separator && (*items)[i].enabled)
                return static_cast<int>(i);
        return -1;
    }

    int step_enabled(int from, int dir) const
    {
        if (!items || items->empty())
            return -1;
        const int n = static_cast<int>(items->size());
        int i = from < 0 ? (dir > 0 ? -1 : n) : from;
        for (int step = 0; step < n; ++step) {
            i = (i + dir + n) % n;
            if (!(*items)[i].separator && (*items)[i].enabled)
                return i;
        }
        return -1;
    }
};

void menu_layout(const std::vector<MenuEntry>& items, int dpi, const UiFont& label_font,
                 const UiFont& accel_font, int min_width, int& width, int& height,
                 std::vector<RECT>& rects)
{
    auto sc = [dpi](int v) { return MulDiv(v, dpi, 96); };
    const int row_h = sc(kMenuRowHeight);
    const int sep_h = sc(kMenuSepHeight);
    const int pad_y = sc(kMenuPadY);
    int max_w = sc(min_width);
    for (const MenuEntry& e : items) {
        if (e.separator)
            continue;
        int w = sc(kMenuLabelX) + text_measure(label_font, e.label).cx + sc(kMenuRightPad);
        if (!e.accel.empty())
            w += sc(24) + text_measure(accel_font, e.accel).cx;
        if (e.has_submenu())
            w += sc(20);
        max_w = std::max(max_w, w);
    }
    width = max_w;
    rects.assign(items.size(), RECT{0, 0, 0, 0});
    int y = pad_y;
    for (size_t i = 0; i < items.size(); ++i) {
        const MenuEntry& e = items[i];
        const int h = e.separator ? sep_h : row_h;
        if (!e.separator)
            rects[i] = RECT{ sc(4), y, width - sc(4), y + h };
        y += h;
    }
    height = y + pad_y;
}

void menu_paint_window(HWND hwnd, MenuPopupState& st)
{
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    if (!dc)
        return;
    Canvas canvas;
    if (!canvas.begin(dc, st.width, st.height, st.theme->menu_bg, st.dpi)) {
        EndPaint(hwnd, &ps);
        return;
    }
    const Theme& th = *st.theme;
    auto sc = [&](int v) { return MulDiv(v, st.dpi, 96); };
    const int radius = sc(kMenuRadius);
    // Flat popup surface with a 1 px hairline border.
    canvas.boxed(0, 0, st.width, st.height, radius, th.menu_bg, th.menu_border);
    const UiFont& label_font = *st.label_font;
    const UiFont& accel_font = *st.accel_font;
    const UiFont& icon_font = *st.icon_font;
    for (size_t i = 0; i < st.items->size(); ++i) {
        const MenuEntry& e = (*st.items)[i];
        const RECT& row = st.hit_rects[i];
        if (e.separator) {
            int sep_top = sc(kMenuPadY);
            for (size_t j = 0; j < i; ++j)
                sep_top += (*st.items)[j].separator ? sc(kMenuSepHeight) : sc(kMenuRowHeight);
            const int mid = sep_top + sc(kMenuSepHeight) / 2;
            const int line_h = std::max(1, sc(1));
            canvas.fill_rect(sc(8), mid, st.width - sc(8), mid + line_h, th.menu_sep);
            continue;
        }
        const bool hovered = static_cast<int>(i) == st.hover && e.enabled;
        const bool pressed = static_cast<int>(i) == st.pressed && e.enabled;
        if (hovered || pressed) {
            const COLORREF fill = pressed ? blend_color(th.menu_hover, th.menu_text, 0.06)
                                          : th.menu_hover;
            canvas.round_fill(row.left, row.top + sc(2), row.right, row.bottom - sc(2),
                              sc(kMenuHoverRadius), fill);
        }
        const COLORREF ink = e.enabled ? th.menu_text : th.menu_disabled;
        if (e.checked) {
            RECT check_rect{ sc(kMenuGlyphX), row.top, sc(kMenuGlyphX + kMenuGlyphW), row.bottom };
            canvas.text(icon_font, L"\uE73E", check_rect, DT_CENTER,
                        e.enabled ? th.menu_check : th.menu_disabled);
        }
        int right_reserve = sc(12);
        if (!e.accel.empty())
            right_reserve = sc(16) + text_measure(accel_font, e.accel).cx + sc(16);
        else if (e.has_submenu())
            right_reserve = sc(34);
        RECT label_rect{ sc(kMenuLabelX), row.top, std::max(sc(kMenuLabelX), st.width - right_reserve),
                         row.bottom };
        UiFont label = label_font;
        if (e.is_default)
            label.weight = 600;
        canvas.text(label, e.label, label_rect, DT_LEFT | DT_END_ELLIPSIS, ink);
        if (!e.accel.empty()) {
            RECT accel_rect{ row.left, row.top, st.width - sc(16), row.bottom };
            canvas.text(accel_font, e.accel, accel_rect, DT_RIGHT | DT_END_ELLIPSIS,
                        e.enabled ? th.menu_shortcut : th.menu_disabled);
        }
        if (e.has_submenu()) {
            RECT chev{ st.width - sc(26), row.top, st.width - sc(8), row.bottom };
            canvas.text(icon_font, L"\uE76C", chev, DT_CENTER,
                        e.enabled ? th.menu_check : th.menu_disabled);
        }
    }
    canvas.end(0, 0);
    EndPaint(hwnd, &ps);
}

UINT run_menu(HWND owner, const Theme& theme, const UiFont& label_font, const UiFont& accel_font,
              const UiFont& icon_font, int dpi, const std::vector<ThemedMenuSpec>& specs,
              POINT screen_pt, int min_width);

void menu_activate_submenu(HWND hwnd, MenuPopupState& st, int index)
{
    if (!st.items || index < 0 || index >= static_cast<int>(st.items->size()))
        return;
    const MenuEntry& e = (*st.items)[index];
    if (!e.has_submenu() || !e.submenu)
        return;
    const RECT& row = st.hit_rects[index];
    POINT screen_left{ 0, 0 };
    ClientToScreen(hwnd, &screen_left);
    POINT anchor{ screen_left.x + st.width - st.scale(2),
                  screen_left.y + row.top - st.scale(4) };
    st.child_open = true;
    const UINT child_cmd = run_menu(st.owner, *st.theme, *st.label_font, *st.accel_font,
                                    *st.icon_font, st.dpi, *e.submenu, anchor, kMenuMinWidth);
    st.child_open = false;
    if (child_cmd != 0) {
        st.result = child_cmd;
        st.done = true;
    } else {
        // Submenu dismissed (Esc / click outside): close the whole menu like Win11.
        st.done = true;
        st.result = 0;
    }
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
}

LRESULT CALLBACK menu_window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    MenuPopupState* st = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<MenuPopupState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
    } else {
        st = reinterpret_cast<MenuPopupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
    case WM_PAINT:
        menu_paint_window(hwnd, *st);
        return 0;
    case WM_TIMER: {
        if (wparam != 1 || !st->animating)
            return 0;
        const uint64_t elapsed = GetTickCount64() - st->anim_start;
        const double t = std::min(1.0, static_cast<double>(elapsed) / 150.0);
        const double ease = 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
        const int alpha = std::clamp(1 + static_cast<int>(254.0 * ease + 0.5), 1, 255);
        const int y = st->anim_from_y +
                      static_cast<int>((st->anim_to_y - st->anim_from_y) * ease + 0.5);
        RECT wr{};
        GetWindowRect(hwnd, &wr);
        SetWindowPos(hwnd, nullptr, wr.left, y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>(alpha), LWA_ALPHA);
        if (t >= 1.0) {
            KillTimer(hwnd, 1);
            st->animating = false;
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (st->child_open)
            return 0;
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        const int idx = st->item_at(pt);
        const int hover = (idx >= 0 && (*st->items)[idx].enabled) ? idx : -1;
        if (hover != st->hover) {
            st->hover = hover;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        if (st->child_open)
            return 0;
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        const int idx = st->item_at(pt);
        if (msg == WM_RBUTTONDOWN || idx < 0 || !(*st->items)[idx].enabled ||
            (*st->items)[idx].separator) {
            st->done = true;
            st->result = 0;
            DestroyWindow(hwnd);
            return 0;
        }
        st->pressed = idx;
        st->hover = idx;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (st->child_open)
            return 0;
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        const int idx = st->item_at(pt);
        if (st->pressed >= 0 && idx == st->pressed && idx >= 0 &&
            (*st->items)[idx].enabled) {
            if ((*st->items)[idx].has_submenu()) {
                menu_activate_submenu(hwnd, *st, idx);
                return 0;
            }
            st->result = static_cast<UINT>((*st->items)[idx].id);
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        st->pressed = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KEYDOWN:
        if (st->child_open)
            return 0;
        switch (wparam) {
        case VK_ESCAPE:
            st->done = true;
            st->result = 0;
            DestroyWindow(hwnd);
            return 0;
        case VK_UP:
        case VK_DOWN: {
            st->hover = st->step_enabled(st->hover, wparam == VK_DOWN ? 1 : -1);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case VK_RIGHT:
            if (st->hover >= 0 && st->hover < static_cast<int>(st->items->size()) &&
                (*st->items)[st->hover].has_submenu())
                menu_activate_submenu(hwnd, *st, st->hover);
            return 0;
        case VK_LEFT:
            st->done = true;
            st->result = 0;
            DestroyWindow(hwnd);
            return 0;
        case VK_RETURN:
            if (st->hover >= 0 && st->hover < static_cast<int>(st->items->size()) &&
                (*st->items)[st->hover].enabled) {
                if ((*st->items)[st->hover].has_submenu()) {
                    menu_activate_submenu(hwnd, *st, st->hover);
                } else {
                    st->result = static_cast<UINT>((*st->items)[st->hover].id);
                    st->done = true;
                    DestroyWindow(hwnd);
                }
            }
            return 0;
        default:
            return 0;
        }
    case WM_CAPTURECHANGED:
        if (!st->child_open && !st->done) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE && !st->child_open && !st->done) {
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CLOSE:
        st->done = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        st->done = true;
        st->hwnd = nullptr;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void ensure_menu_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSW wc{};
    wc.style = CS_DROPSHADOW;
    wc.lpfnWndProc = menu_window_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMenuClassName;
    RegisterClassW(&wc);
    registered = true;
}

bool system_animations_enabled()
{
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0))
        return enabled != FALSE;
    return true;
}

UINT run_menu(HWND owner, const Theme& theme, const UiFont& label_font, const UiFont& accel_font,
              const UiFont& icon_font, int dpi, const std::vector<ThemedMenuSpec>& specs,
              POINT screen_pt, int min_width)
{
    if (specs.empty())
        return 0;
    ensure_menu_class();
    std::vector<MenuEntry> entries;
    entries.reserve(specs.size());
    flatten_specs(specs, entries);
    if (entries.empty())
        return 0;
    MenuPopupState st;
    st.owner = owner;
    st.theme = &theme;
    st.label_font = &label_font;
    st.accel_font = &accel_font;
    st.icon_font = &icon_font;
    st.items = &entries;
    st.dpi = dpi > 0 ? dpi : 96;
    menu_layout(entries, st.dpi, label_font, accel_font, min_width, st.width, st.height,
                st.hit_rects);

    HMONITOR mon = MonitorFromPoint(screen_pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT bounds{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    if (mon && GetMonitorInfoW(mon, &mi))
        bounds = mi.rcMonitor;
    int x = screen_pt.x;
    int y = screen_pt.y;
    // Tray/near-edge popups open in front of the taskbar: use full monitor
    // bounds (not work area), flip left/up anchored at the cursor on overflow,
    // then clamp safely to the monitor.
    if (x + st.width > bounds.right)
        x = screen_pt.x - st.width;
    if (y + st.height > bounds.bottom)
        y = screen_pt.y - st.height;
    if (x + st.width > bounds.right)
        x = std::max(bounds.left, bounds.right - st.width);
    if (y + st.height > bounds.bottom)
        y = std::max(bounds.top, bounds.bottom - st.height);
    if (x < bounds.left)
        x = bounds.left;
    if (y < bounds.top)
        y = bounds.top;

    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, kMenuClassName, L"", WS_POPUP,
                                x, y, st.width, st.height, owner, nullptr, GetModuleHandleW(nullptr),
                                &st);
    if (!hwnd)
        return 0;
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    apply_window_theme(hwnd, theme);
    apply_rounded_corners(hwnd);
    if (system_animations_enabled()) {
        const LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        st.anim_to_y = y;
        st.anim_from_y = y - MulDiv(4, st.dpi, 96);
        st.anim_start = GetTickCount64();
        st.animating = true;
        SetWindowPos(hwnd, nullptr, x, st.anim_from_y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        SetLayeredWindowAttributes(hwnd, 0, 1, LWA_ALPHA);
        ShowWindow(hwnd, SW_SHOWNA);
        SetTimer(hwnd, 1, 15, nullptr);
    } else {
        ShowWindow(hwnd, SW_SHOWNA);
    }
    SetCapture(hwnd);
    SetFocus(hwnd);
    MSG msg{};
    while (!st.done && IsWindow(hwnd)) {
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0)
                PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (IsWindow(hwnd)) {
        if (st.animating)
            KillTimer(hwnd, 1);
        DestroyWindow(hwnd);
    }
    return st.result;
}

} // namespace

void set_themed_menu_test_hook(ThemedMenuTestHook hook)
{
    g_test_hook = hook;
}

int show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, POINT screen_pt,
                     const std::vector<ThemedMenuSpec>& specs)
{
    if (g_test_hook)
        return g_test_hook(specs);
    (void)fonts;
    if (specs.empty())
        return 0;
    const int ui_dpi = dpi > 0 ? dpi : 96;
    const UiFont label_font = make_ui_font(14, 400, L"Segoe UI Variable Text", ui_dpi);
    const UiFont accel_font = make_ui_font(14, 400, L"Segoe UI Variable Text", ui_dpi);
    const UiFont icon_font = make_icon_font(12, ui_dpi);
    SetForegroundWindow(owner);
    const int cmd = static_cast<int>(run_menu(owner, theme, label_font, accel_font, icon_font,
                                              ui_dpi, specs, screen_pt, kMenuMinWidth));
    PostMessageW(owner, WM_NULL, 0, 0);
    return cmd;
}

bool themed_menu_handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                const Theme& theme, const UiFonts& fonts, int dpi)
{
    (void)hwnd;
    (void)msg;
    (void)wparam;
    (void)lparam;
    (void)theme;
    (void)fonts;
    (void)dpi;
    // The popup renders itself; no owner-draw WM_MEASUREITEM/WM_DRAWITEM.
    return false;
}
