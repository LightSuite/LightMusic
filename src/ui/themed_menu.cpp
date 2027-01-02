#include "themed_menu.h"

#include <algorithm>
#include <cstdint>
#include <cwctype>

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
constexpr int kMenuSearchHeight = 40;
constexpr wchar_t kMenuClassName[] = L"LightThemedMenuPopupWindow";

struct MenuEntry {
    int id = 0;
    std::wstring label;
    std::wstring accel;
    bool enabled = true;
    bool checked = false;
    bool separator = false;
    bool is_default = false;
    bool searchable = false;
    bool keep_with_filter = false;
    const std::vector<ThemedMenuSpec>* submenu = nullptr;
    bool has_submenu() const { return submenu && !submenu->empty(); }
};

ThemedMenuTestHook g_test_hook = nullptr;
std::wstring g_last_filter;

std::wstring fold_filter_text(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s)
        out.push_back(static_cast<wchar_t>(towlower(ch)));
    return out;
}

void flatten_specs(const std::vector<ThemedMenuSpec>& specs, std::vector<MenuEntry>& out)
{
    for (const ThemedMenuSpec& spec : specs) {
        MenuEntry entry;
        entry.id = spec.id;
        entry.enabled = spec.enabled;
        entry.checked = spec.checked;
        entry.separator = spec.separator;
        entry.is_default = spec.is_default;
        entry.searchable = spec.searchable;
        entry.keep_with_filter = spec.keep_with_filter;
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
    const std::vector<MenuEntry>* source = nullptr; // unfiltered flattened specs
    const std::vector<MenuEntry>* items = nullptr;  // filtered view actually shown
    std::vector<MenuEntry> view;
    std::vector<RECT> hit_rects;
    int width = 0;
    int height = 0;
    int total_h = 0;
    int max_height = 0;
    int search_h = 0;
    RECT search_box{};
    bool searchable = false;
    std::wstring filter;
    int scroll_y = 0;
    int max_scroll = 0;
    RECT screen_bounds{};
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
    // Hover-submenu navigation: 1 = selected, 2 = dismissed (all), 3 = back.
    int close_reason = 0;
    int pending_submenu = -1;
    int open_submenu_index = -1;
    RECT parent_rect{};
    bool has_parent_rect = false;
    RECT anchor_rect{}; // parent row that opened this submenu (screen coords)
    POINT open_cursor{};
    bool mouse_moved = false;
    bool leave_armed = false;

    int scale(int logical) const { return MulDiv(logical, dpi, 96); }

    int item_at(POINT pt) const
    {
        if (!items)
            return -1;
        if (pt.y < search_h || pt.y >= height)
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

void menu_rebuild_filter(MenuPopupState& st)
{
    st.view.clear();
    if (!st.source)
        return;
    if (!st.searchable || st.filter.empty()) {
        st.view = *st.source;
    } else {
        // Keep matches plus pinned entries (e.g. New Playlist...), drop
        // separators that become leading, trailing or adjacent, then rebuild.
        std::vector<const MenuEntry*> raw;
        raw.reserve(st.source->size());
        for (const MenuEntry& e : *st.source) {
            if (e.separator)
                raw.push_back(&e);
            else if (e.keep_with_filter || themed_menu_filter_matches(e.label, st.filter))
                raw.push_back(&e);
        }
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i]->separator) {
                if (st.view.empty() || st.view.back().separator)
                    continue;
                bool have_after = false;
                for (size_t j = i + 1; j < raw.size(); ++j) {
                    if (!raw[j]->separator) {
                        have_after = true;
                        break;
                    }
                }
                if (!have_after)
                    continue;
            }
            st.view.push_back(*raw[i]);
        }
    }
    st.items = &st.view;
}

void menu_layout(MenuPopupState& st)
{
    const int dpi = st.dpi;
    auto sc = [dpi](int v) { return MulDiv(v, dpi, 96); };
    const UiFont& label_font = *st.label_font;
    const UiFont& accel_font = *st.accel_font;
    const int row_h = sc(kMenuRowHeight);
    const int sep_h = sc(kMenuSepHeight);
    const int pad_y = sc(kMenuPadY);
    // Width is measured from the unfiltered source so typing never resizes.
    const std::vector<MenuEntry>& width_src = st.source ? *st.source : st.view;
    int max_w = sc(kMenuMinWidth);
    for (const MenuEntry& e : width_src) {
        if (e.separator)
            continue;
        int w = sc(kMenuLabelX) + text_measure(label_font, e.label).cx + sc(kMenuRightPad);
        if (!e.accel.empty())
            w += sc(24) + text_measure(accel_font, e.accel).cx;
        if (e.has_submenu())
            w += sc(20);
        max_w = std::max(max_w, w);
    }
    st.search_h = st.searchable ? sc(kMenuSearchHeight) : 0;
    if (st.searchable) {
        const int box_h = sc(28);
        const int box_top = (st.search_h - box_h) / 2;
        st.search_box = RECT{ sc(8), box_top, max_w - sc(8), box_top + box_h };
        const int search_w = sc(8) + sc(16) + sc(6) +
                             text_measure(label_font, L"Find a playlist").cx + sc(16);
        max_w = std::max(max_w, std::max(search_w, sc(220)));
        st.search_box.right = max_w - sc(8);
    } else {
        st.search_box = RECT{};
    }
    st.width = max_w;
    st.hit_rects.assign(st.view.size(), RECT{ 0, 0, 0, 0 });
    int y = pad_y;
    for (size_t i = 0; i < st.view.size(); ++i) {
        const MenuEntry& e = st.view[i];
        const int h = e.separator ? sep_h : row_h;
        if (!e.separator)
            st.hit_rects[i] = RECT{ sc(4), y, st.width - sc(4), y + h };
        y += h;
    }
    st.total_h = st.search_h + y + pad_y;
    const int max_h = st.max_height > 0 ? st.max_height : st.total_h;
    st.height = std::min(st.total_h, max_h);
    if (st.searchable)
        st.height = std::max(st.height, std::min(max_h, st.search_h + row_h + pad_y));
    st.max_scroll = std::max(0, st.total_h - st.height);
    st.scroll_y = std::clamp(st.scroll_y, 0, st.max_scroll);
    for (RECT& r : st.hit_rects) {
        if (r.right <= r.left)
            continue;
        r.top += st.search_h - st.scroll_y;
        r.bottom += st.search_h - st.scroll_y;
    }
}

void menu_ensure_visible(MenuPopupState& st, int index)
{
    if (index < 0 || index >= static_cast<int>(st.hit_rects.size()))
        return;
    const RECT r = st.hit_rects[static_cast<size_t>(index)];
    if (r.right <= r.left)
        return;
    int next = st.scroll_y;
    if (r.top < st.search_h)
        next -= st.search_h - r.top;
    else if (r.bottom > st.height)
        next += r.bottom - st.height;
    next = std::clamp(next, 0, st.max_scroll);
    if (next != st.scroll_y) {
        st.scroll_y = next;
        menu_layout(st);
    }
}

void menu_apply_filter(HWND hwnd, MenuPopupState& st)
{
    menu_rebuild_filter(st);
    st.hover = -1;
    st.pressed = -1;
    st.scroll_y = 0;
    st.pending_submenu = -1;
    KillTimer(hwnd, 2);
    menu_layout(st);
    if (IsWindow(hwnd))
        SetWindowPos(hwnd, nullptr, 0, 0, st.width, st.height,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (IsWindow(hwnd))
        InvalidateRect(hwnd, nullptr, FALSE);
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
    if (st.searchable) {
        // Fixed search row: rounded hairline box with magnifier glyph,
        // "Find a playlist" placeholder or typed text + caret, and a divider.
        const RECT box = st.search_box;
        canvas.boxed(box.left, box.top, box.right, box.bottom, sc(kMenuHoverRadius), th.menu_bg,
                     th.menu_sep);
        const int glyph_sz = sc(16);
        RECT gr{ box.left + sc(8), box.top, box.left + sc(8) + glyph_sz, box.bottom };
        canvas.text(icon_font, L"\uE721", gr, DT_CENTER, th.menu_shortcut);
        const int text_left = gr.right + sc(6);
        RECT tr{ text_left, box.top, std::max<int>(text_left, static_cast<int>(box.right) - sc(8)),
                 box.bottom };
        if (st.filter.empty()) {
            canvas.text(label_font, L"Find a playlist", tr,
                        DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS, th.menu_disabled);
        } else {
            canvas.text(label_font, st.filter, tr, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS,
                        th.menu_text);
            const int tw = text_measure(label_font, st.filter).cx;
            const int caret_x = std::min<int>(tr.right - sc(1), text_left + tw + sc(1));
            const int cy = (box.top + box.bottom) / 2;
            canvas.fill_rect(caret_x, cy - sc(8), caret_x + std::max(1, sc(1)), cy + sc(8),
                             th.menu_check);
        }
        const int line_h = std::max(1, sc(1));
        canvas.fill_rect(sc(8), st.search_h - line_h, st.width - sc(8), st.search_h, th.menu_sep);
    }
    const bool clipped = st.searchable || st.max_scroll > 0;
    if (clipped) {
        RECT clip{ 0, st.search_h, st.width, st.height };
        if (clip.bottom > clip.top)
            canvas.set_clip_rect(clip);
    }
    int y = st.search_h - st.scroll_y + sc(kMenuPadY);
    for (size_t i = 0; i < st.view.size(); ++i) {
        const MenuEntry& e = st.view[i];
        const int h = e.separator ? sc(kMenuSepHeight) : sc(kMenuRowHeight);
        if (e.separator) {
            const int mid = y + h / 2;
            const int line_h = std::max(1, sc(1));
            canvas.fill_rect(sc(8), mid, st.width - sc(8), mid + line_h, th.menu_sep);
            y += h;
            continue;
        }
        const RECT& row = st.hit_rects[i];
        y += h;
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
    if (clipped)
        canvas.clear_clip_rect();
    if (st.max_scroll > 0 && st.height > st.search_h) {
        const int view_top = st.search_h;
        const int view_h = st.height - view_top;
        const int content_h = std::max(1, st.total_h - st.search_h);
        const int bar_w = std::max(2, sc(4));
        const int bar_x = st.width - sc(8);
        const int inset = sc(6);
        canvas.round_fill(bar_x, view_top + inset, bar_x + bar_w, st.height - inset, bar_w / 2,
                          th.menu_hover);
        int thumb_h = std::max(sc(24), static_cast<int>(static_cast<long long>(view_h - 2 * inset) *
                                                        view_h / content_h));
        thumb_h = std::min(thumb_h, std::max(1, view_h - 2 * inset));
        const int travel = std::max(0, view_h - 2 * inset - thumb_h);
        const int thumb_top =
            view_top + inset +
            (st.max_scroll > 0
                 ? static_cast<int>(static_cast<long long>(travel) * st.scroll_y / st.max_scroll)
                 : 0);
        canvas.round_fill(bar_x, thumb_top, bar_x + bar_w, thumb_top + thumb_h, bar_w / 2,
                          th.menu_shortcut);
    }
    canvas.end(0, 0);
    EndPaint(hwnd, &ps);
}

UINT run_menu(HWND owner, const Theme& theme, const UiFont& label_font, const UiFont& accel_font,
              const UiFont& icon_font, int dpi, const std::vector<ThemedMenuSpec>& specs,
              POINT screen_pt, int min_width, const RECT* parent_rect, const RECT* anchor_rect,
              int* close_reason, bool searchable = false);

bool is_menu_window(HWND hwnd)
{
    wchar_t name[64]{};
    return hwnd && GetClassNameW(hwnd, name, 64) && lstrcmpW(name, kMenuClassName) == 0;
}

// True when the cursor is over an ancestor menu, away from the row that opened this one.
bool menu_cursor_left_branch(HWND hwnd, const MenuPopupState& st)
{
    POINT cur{};
    if (!st.has_parent_rect || !GetCursorPos(&cur) || PtInRect(&st.anchor_rect, cur))
        return false;
    const HWND under = WindowFromPoint(cur);
    return under != hwnd && is_menu_window(under);
}

void menu_activate_submenu(HWND hwnd, MenuPopupState& st, int index)
{
    if (!st.items || index < 0 || index >= static_cast<int>(st.items->size()))
        return;
    const MenuEntry& e = (*st.items)[index];
    if (!e.has_submenu() || !e.submenu)
        return;
    KillTimer(hwnd, 2);
    st.pending_submenu = -1;
    const RECT& row = st.hit_rects[index];
    POINT screen_left{ 0, 0 };
    ClientToScreen(hwnd, &screen_left);
    POINT anchor{ screen_left.x + st.width - st.scale(2),
                  screen_left.y + row.top - st.scale(4) };
    RECT parent_rect{};
    const bool has_parent = GetWindowRect(hwnd, &parent_rect) != FALSE;
    const RECT anchor_row{ parent_rect.left, screen_left.y + row.top, parent_rect.right,
                           screen_left.y + row.bottom };
    st.child_open = true;
    st.open_submenu_index = index;
    int child_reason = 2;
    const UINT child_cmd = run_menu(st.owner, *st.theme, *st.label_font, *st.accel_font,
                                    *st.icon_font, st.dpi, *e.submenu, anchor, kMenuMinWidth,
                                    has_parent ? &parent_rect : nullptr, &anchor_row, &child_reason,
                                    e.searchable);
    st.child_open = false;
    st.open_submenu_index = -1;
    if (child_reason == 3) {
        // Back to this parent (hover/Left/Esc in child): keep the chain open.
        if (IsWindow(hwnd)) {
            SetCapture(hwnd);
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            SetFocus(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            // Resync hover with the cursor, which may already be on another item.
            POINT cur{};
            if (!st.done && GetCursorPos(&cur)) {
                const HWND under = WindowFromPoint(cur);
                POINT pt = cur;
                ScreenToClient(hwnd, &pt);
                if (is_menu_window(under) && !(under == hwnd && st.item_at(pt) == index))
                    SendMessageW(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(pt.x, pt.y));
            }
        }
        return;
    }
    st.result = child_cmd;
    st.close_reason = child_reason == 1 ? 1 : 2;
    st.done = true;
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
        if (wparam == 2) {
            if (!st->child_open && st->pending_submenu >= 0 &&
                st->hover == st->pending_submenu) {
                const int idx = st->pending_submenu;
                KillTimer(hwnd, 2);
                st->pending_submenu = -1;
                if (idx >= 0 && idx < static_cast<int>(st->items->size()) &&
                    (*st->items)[idx].enabled && (*st->items)[idx].has_submenu())
                    menu_activate_submenu(hwnd, *st, idx);
            }
            return 0;
        }
        if (wparam == 3) {
            KillTimer(hwnd, 3);
            st->leave_armed = false;
            if (!st->child_open && menu_cursor_left_branch(hwnd, *st)) {
                st->close_reason = 3;
                st->done = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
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
        // Captured popups get no WM_SETCURSOR, so set the arrow on every move.
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        // Ignore the synthetic move Windows sends when a popup appears under a still cursor.
        POINT cur{};
        GetCursorPos(&cur);
        if (cur.x != st->open_cursor.x || cur.y != st->open_cursor.y)
            st->mouse_moved = true;
        // Short delay so a diagonal move toward the submenu does not close it.
        if (st->mouse_moved && menu_cursor_left_branch(hwnd, *st)) {
            if (!st->leave_armed) {
                st->leave_armed = true;
                SetTimer(hwnd, 3, 200, nullptr);
            }
        } else if (st->leave_armed) {
            st->leave_armed = false;
            KillTimer(hwnd, 3);
        }
        const int idx = st->item_at(pt);
        const int hover = (idx >= 0 && !(*st->items)[idx].separator &&
                           (*st->items)[idx].enabled)
                              ? idx
                              : -1;
        if (hover != st->hover) {
            st->hover = hover;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (hover >= 0 && (*st->items)[hover].has_submenu()) {
            if (st->pending_submenu != hover) {
                st->pending_submenu = hover;
                SetTimer(hwnd, 2, 150, nullptr);
            }
        } else {
            st->pending_submenu = -1;
            KillTimer(hwnd, 2);
        }
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (st->child_open || st->max_scroll <= 0)
            return 0;
        const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
        const int step = st->scale(3 * kMenuRowHeight);
        const int next = std::clamp(st->scroll_y - (delta * step) / WHEEL_DELTA, 0, st->max_scroll);
        if (next != st->scroll_y) {
            st->scroll_y = next;
            menu_layout(*st);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        if (st->child_open)
            return 0;
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        // A searchable submenu's header (search box) is not an item: a left
        // click inside it only keeps focus there.
        if (msg == WM_LBUTTONDOWN && st->searchable && pt.y < st->search_h)
            return 0;
        const int idx = st->item_at(pt);
        if (msg == WM_RBUTTONDOWN || idx < 0 || !(*st->items)[idx].enabled ||
            (*st->items)[idx].separator) {
            if (st->has_parent_rect) {
                POINT spt = pt;
                ClientToScreen(hwnd, &spt);
                if (PtInRect(&st->parent_rect, spt)) {
                    st->close_reason = 3;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                }
            }
            st->close_reason = 2;
            st->done = true;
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
            (*st->items)[idx].enabled && !(*st->items)[idx].separator) {
            if ((*st->items)[idx].has_submenu()) {
                menu_activate_submenu(hwnd, *st, idx);
                return 0;
            }
            st->result = static_cast<UINT>((*st->items)[idx].id);
            st->close_reason = 1;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        st->pressed = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CHAR: {
        if (!st->searchable || st->child_open)
            return 0;
        const wchar_t ch = static_cast<wchar_t>(wparam);
        if (ch >= 32 && ch != 127 && st->filter.size() < 64) {
            st->filter.push_back(ch);
            menu_apply_filter(hwnd, *st);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (st->child_open)
            return 0;
        switch (wparam) {
        case VK_BACK:
            if (st->searchable && !st->filter.empty()) {
                st->filter.pop_back();
                menu_apply_filter(hwnd, *st);
            }
            return 0;
        case VK_ESCAPE:
            if (st->searchable && !st->filter.empty()) {
                st->filter.clear();
                menu_apply_filter(hwnd, *st);
                return 0;
            }
            st->close_reason = st->has_parent_rect ? 3 : 2;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case VK_UP:
        case VK_DOWN:
            st->hover = st->step_enabled(st->hover, wparam == VK_DOWN ? 1 : -1);
            menu_ensure_visible(*st, st->hover);
            if (st->hover >= 0 && (*st->items)[st->hover].has_submenu()) {
                st->pending_submenu = st->hover;
                SetTimer(hwnd, 2, 150, nullptr);
            } else {
                st->pending_submenu = -1;
                KillTimer(hwnd, 2);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case VK_RIGHT:
            if (st->hover >= 0 && st->hover < static_cast<int>(st->items->size()) &&
                (*st->items)[st->hover].has_submenu())
                menu_activate_submenu(hwnd, *st, st->hover);
            return 0;
        case VK_LEFT:
            st->close_reason = st->has_parent_rect ? 3 : 2;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        case VK_RETURN:
            if (st->hover >= 0 && st->hover < static_cast<int>(st->items->size()) &&
                (*st->items)[st->hover].enabled && !(*st->items)[st->hover].separator) {
                if ((*st->items)[st->hover].has_submenu()) {
                    menu_activate_submenu(hwnd, *st, st->hover);
                } else {
                    st->result = static_cast<UINT>((*st->items)[st->hover].id);
                    st->close_reason = 1;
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
            st->close_reason = 2;
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE && !st->child_open && !st->done) {
            st->close_reason = 2;
            st->done = true;
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        return 0;
    case WM_CLOSE:
        if (!st->close_reason)
            st->close_reason = 2;
        st->done = true;
        KillTimer(hwnd, 2);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        KillTimer(hwnd, 3);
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
              POINT screen_pt, int min_width, const RECT* parent_rect, const RECT* anchor_rect,
              int* close_reason, bool searchable)
{
    if (specs.empty()) {
        if (close_reason)
            *close_reason = 2;
        return 0;
    }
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
    st.source = &entries;
    st.items = &st.view;
    st.searchable = searchable;
    st.dpi = dpi > 0 ? dpi : 96;
    if (parent_rect) {
        st.has_parent_rect = true;
        st.parent_rect = *parent_rect;
    }
    if (anchor_rect)
        st.anchor_rect = *anchor_rect;
    GetCursorPos(&st.open_cursor);
    menu_rebuild_filter(st);

    HMONITOR mon = MonitorFromPoint(screen_pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT bounds{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    if (mon && GetMonitorInfoW(mon, &mi))
        bounds = mi.rcMonitor;
    st.screen_bounds = bounds;
    // Popup height never exceeds the monitor with a small safety margin.
    const int margin = st.scale(8);
    st.max_height = std::max(st.scale(kMenuRowHeight * 2),
                             static_cast<int>(bounds.bottom - bounds.top) - 2 * margin);
    menu_layout(st);
    const int panel_w = std::max(st.width, st.scale(min_width));
    if (panel_w != st.width) {
        st.width = panel_w;
        menu_layout(st);
    }
    int x = screen_pt.x;
    int y = screen_pt.y;
    // Tray/near-edge popups open in front of the taskbar: use full monitor
    // bounds (not work area). A submenu that overflows right opens to the left
    // of its parent; one that overflows below aligns with its parent row.
    if (x + st.width > bounds.right)
        x = parent_rect ? parent_rect->left - st.width + st.scale(2) : screen_pt.x - st.width;
    if (y + st.height > bounds.bottom)
        y = anchor_rect ? anchor_rect->bottom + st.scale(4) - st.height : screen_pt.y - st.height;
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
    if (!hwnd) {
        if (close_reason)
            *close_reason = 2;
        return 0;
    }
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
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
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
        KillTimer(hwnd, 2);
        DestroyWindow(hwnd);
    }
    if (close_reason)
        *close_reason = st.close_reason ? st.close_reason : (st.result ? 1 : 2);
    if (searchable)
        g_last_filter = st.filter;
    return st.result;
}

} // namespace

bool themed_menu_filter_matches(const std::wstring& label, const std::wstring& filter)
{
    if (filter.empty())
        return true;
    if (label.empty())
        return false;
    return fold_filter_text(label).find(fold_filter_text(filter)) != std::wstring::npos;
}

std::wstring themed_menu_last_filter()
{
    return g_last_filter;
}

void set_themed_menu_test_hook(ThemedMenuTestHook hook)
{
    g_test_hook = hook;
}

int show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, POINT screen_pt,
                     const std::vector<ThemedMenuSpec>& specs)
{
    g_last_filter.clear();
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
    int reason = 2;
    const int cmd = static_cast<int>(run_menu(owner, theme, label_font, accel_font, icon_font,
                                              ui_dpi, specs, screen_pt, kMenuMinWidth, nullptr,
                                              nullptr, &reason, false));
    PostMessageW(owner, WM_NULL, 0, 0);
    return reason == 1 ? cmd : 0;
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
