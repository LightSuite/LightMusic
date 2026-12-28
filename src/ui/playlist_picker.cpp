#include "playlist_picker.h"

#include <algorithm>
#include <cwchar>
#include <utility>
#include <vector>

#include "dialog_component.h"
#include "gfx.h"
#include "text.h"
#include "ui_style.h"

namespace {
constexpr wchar_t kPickerClass[] = L"LightMusic.PlaylistPicker";
constexpr int kPickerWidthLogical = 340, kMaxListHeightLogical = 380;
struct PickerRow { bool label = false; std::wstring text; int item_index = -1; RECT rect{}; };
struct PickerState {
    HWND hwnd = nullptr, owner = nullptr;
    Theme theme;
    UiFonts fonts;
    UiFont title_font;
    int dpi = 96;
    std::wstring title;
    std::vector<PlaylistPickerItem> items;
    bool allow_new = true;
    std::wstring query;
    int scroll_line = 0;
    bool search_focused = true, tracking = false, closing = false, activated = false, accepted = false, create_new = false;
    HWND prev_focus = nullptr;
    PlaylistPickerResult result;
    RECT rc_title{}, rc_close{}, rc_search{}, rc_new{}, rc_cancel{}, rc_done{};
    std::vector<PickerRow> rows;
    int hover_id = 0; // 1 new, 2 cancel, 3 done, 4 search, 5 close, >100 item row index+100
    int pressed_id = 0;
    int focus_id = 4; // 4 search (first field), 3 done, 2 cancel (Tab cycle)
    int preview_w = 0, preview_h = 0, content_top = 0, content_bottom = 0;
};
int S(const PickerState* state, int v) { return MulDiv(v, state->dpi, 96); }
bool contains_fold(const std::wstring& haystack, const std::wstring& needle) {
    if (needle.empty()) return true;
    std::wstring h = haystack, n = needle;
    auto lower = [](std::wstring& s) { for (wchar_t& c : s) { if (c >= L'A' && c <= L'Z') c = static_cast<wchar_t>(c - L'A' + L'a'); } };
    lower(h); lower(n);
    return h.find(n) != std::wstring::npos;
}
struct FilteredPlaylists { std::vector<int> liked, others; };
FilteredPlaylists collect_filtered(const PickerState* state) {
    FilteredPlaylists out;
    for (size_t i = 0; i < state->items.size(); ++i) {
        if (!contains_fold(state->items[i].name, state->query)) continue;
        (state->items[i].liked ? out.liked : out.others).push_back(static_cast<int>(i));
    }
    return out;
}
void client_size(const PickerState* state, int& w, int& h) {
    w = state->preview_w; h = state->preview_h;
    if (state->hwnd && IsWindow(state->hwnd)) { RECT cr{}; GetClientRect(state->hwnd, &cr); w = cr.right - cr.left; h = cr.bottom - cr.top; }
}
void build_visual_rows(PickerState* state) {
    state->rows.clear();
    int w = state->preview_w;
    if (state->hwnd) { RECT cr{}; GetClientRect(state->hwnd, &cr); w = static_cast<int>(cr.right - cr.left); }
    else if (w <= 0) w = S(state, kPickerWidthLogical);
    const int pad = dialogui::px(state->dpi, dialogui::kPaddingLogical), row_h = S(state, 48), label_h = S(state, 22);
    int y = state->content_top, line = 0;
    const int bottom = state->content_bottom;
    bool any = false;
    const FilteredPlaylists filtered = collect_filtered(state);
    auto push_label = [&](const wchar_t* text) {
        if (line++ < state->scroll_line || y + label_h > bottom) return;
        PickerRow row; row.label = true; row.text = text; row.rect = { pad, y, std::max(pad, w - pad), y + label_h };
        state->rows.push_back(std::move(row)); y += label_h;
    };
    auto push_item = [&](int index) {
        if (line++ < state->scroll_line || y + row_h > bottom) return;
        PickerRow row; row.item_index = index; row.rect = { pad, y, std::max(pad, w - pad), y + row_h };
        state->rows.push_back(std::move(row)); y += row_h;
    };
    if (!filtered.liked.empty()) { push_label(L"Saved in"); for (int i : filtered.liked) push_item(i); any = true; }
    if (!filtered.others.empty()) { push_label(L"Your playlists"); for (int i : filtered.others) push_item(i); any = true; }
    if (!any) {
        PickerRow row; row.label = true; row.text = L"No playlists found";
        row.rect = { pad, state->content_top + S(state, 8), std::max(pad, w - pad), state->content_top + S(state, 8) + S(state, 48) };
        state->rows.push_back(std::move(row));
    }
}
int visible_line_count(const PickerState* state) {
    const FilteredPlaylists f = collect_filtered(state);
    int lines = 0;
    if (!f.liked.empty()) lines += 1 + static_cast<int>(f.liked.size());
    if (!f.others.empty()) lines += 1 + static_cast<int>(f.others.size());
    return lines;
}
void clamp_scroll(PickerState* state) { state->scroll_line = std::clamp(state->scroll_line, 0, std::max(0, visible_line_count(state) - 1)); }
void layout_picker(PickerState* state) {
    if (!state) return;
    int w = state->preview_w, h = state->preview_h;
    if (state->hwnd && IsWindow(state->hwnd)) client_size(state, w, h); else if (w <= 0 || h <= 0) return;
    const int pad = dialogui::px(state->dpi, dialogui::kPaddingLogical), title_row = dialogui::px(state->dpi, dialogui::kTitleRowLogical), close_sz = dialogui::px(state->dpi, dialogui::kCloseSizeLogical);
    int y = pad;
    state->rc_close = { w - pad - close_sz, y, w - pad, y + close_sz };
    state->rc_title = { pad, y, state->rc_close.left - dialogui::px(state->dpi, 8), y + title_row };
    y += title_row + dialogui::px(state->dpi, dialogui::kTitleContentGapLogical);
    state->rc_search = { pad, y, std::max(pad, w - pad), y + S(state, 36) };
    y += S(state, 36) + S(state, 8);
    state->rc_new = RECT{};
    if (state->allow_new) { state->rc_new = { pad - S(state, 4), y, std::max(pad, w - pad + S(state, 4)), y + S(state, 36) }; y += S(state, 36) + S(state, 6); }
    else y += S(state, 2);
    state->content_top = y;
    const int btn_h = dialogui::px(state->dpi, dialogui::kButtonHLogical), btn_y = h - pad - btn_h;
    const dialogui::ButtonLayout buttons = dialogui::layout_buttons(pad, std::max(pad, w - pad), btn_y, state->dpi, L"Done", true);
    state->rc_done = buttons.action; state->rc_cancel = buttons.cancel;
    state->content_bottom = std::max(state->content_top, btn_y - dialogui::px(state->dpi, 16));
    clamp_scroll(state); build_visual_rows(state);
}
int hit_picker(PickerState* state, POINT pt) {
    if (point_in(state->rc_close, pt)) return 5;
    if (point_in(state->rc_new, pt)) return 1;
    if (point_in(state->rc_cancel, pt)) return 2;
    if (point_in(state->rc_done, pt)) return 3;
    if (point_in(state->rc_search, pt)) return 4;
    for (size_t i = 0; i < state->rows.size(); ++i) {
        const PickerRow& row = state->rows[i];
        if (!row.label && row.item_index >= 0 && point_in(row.rect, pt)) return 100 + static_cast<int>(i);
    }
    return 0;
}
void close_picker(PickerState* state, bool accepted) { state->accepted = accepted; state->closing = true; if (state->hwnd) PostMessageW(state->hwnd, WM_CLOSE, 0, 0); }
void confirm_picker(PickerState* state) {
    state->result.create_new = false; state->result.selected_ids.clear();
    for (const PlaylistPickerItem& item : state->items) { if (item.checked) state->result.selected_ids.push_back(item.id); }
    close_picker(state, true);
}
void paint_picker_canvas(PickerState* state, Canvas& canvas, int w, int h) {
    if (w <= 0 || h <= 0) return;
    const Theme& theme = state->theme;
    const UiFonts& fonts = state->fonts;
    auto P = [&canvas](int v) { return canvas.s(v); };
    dialogui::paint_surface(canvas, theme, w, h, state->dpi);
    dialogui::paint_title_row(canvas, theme, fonts, state->title_font, state->dpi, state->rc_title, state->rc_close, state->title, state->hover_id == 5, state->pressed_id == 5);
    const bool search_focus = state->search_focused && state->focus_id == 4;
    canvas.ring(state->rc_search.left, state->rc_search.top, state->rc_search.right, state->rc_search.bottom, P(8),
                search_focus ? std::max(1, P(2)) : 1, search_focus ? theme.accent : theme.border, theme.control);
    canvas.text(fonts.icons_small, glyph::kSearch, RECT{ state->rc_search.left + P(10), state->rc_search.top, state->rc_search.left + P(32), state->rc_search.bottom }, DT_CENTER, theme.text2);
    RECT str{ state->rc_search.left + P(36), state->rc_search.top, state->rc_search.right - P(10), state->rc_search.bottom };
    if (state->query.empty()) canvas.text(fonts.body, L"Find a playlist", str, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    else canvas.text(fonts.body, state->query, str, DT_LEFT | DT_END_ELLIPSIS, theme.text);
    if (search_focus) {
        const SIZE ts = state->query.empty() ? SIZE{ 0, 0 } : canvas.text_size(fonts.body, state->query);
        const int caret_x = str.left + std::min<int>(static_cast<int>(ts.cx) + P(1), std::max(0, static_cast<int>(str.right - str.left)));
        canvas.fill_rect(caret_x, state->rc_search.top + P(8), caret_x + std::max(1, P(1)), state->rc_search.bottom - P(8), theme.text);
    }
    if (state->allow_new && state->rc_new.bottom > state->rc_new.top) {
        if (state->hover_id == 1) canvas.round_fill(state->rc_new.left, state->rc_new.top, state->rc_new.right, state->rc_new.bottom, P(7), style_hover_fill(theme));
        canvas.text(fonts.icons, glyph::kAdd, RECT{ state->rc_new.left + P(8), state->rc_new.top, state->rc_new.left + P(30), state->rc_new.bottom }, DT_CENTER, theme.accent);
        canvas.text(fonts.body_strong, L"New playlist", RECT{ state->rc_new.left + P(34), state->rc_new.top, state->rc_new.right - P(8), state->rc_new.bottom }, DT_LEFT | DT_END_ELLIPSIS, theme.text);
    }
    for (const PickerRow& row : state->rows) {
        if (row.label) { canvas.text(fonts.small_strong, row.text, row.rect, DT_LEFT | DT_END_ELLIPSIS, theme.text2); continue; }
        if (row.item_index < 0 || static_cast<size_t>(row.item_index) >= state->items.size()) continue;
        const PlaylistPickerItem& item = state->items[static_cast<size_t>(row.item_index)];
        const int row_hit = 100 + static_cast<int>(&row - state->rows.data());
        if (state->hover_id == row_hit) canvas.round_fill(row.rect.left, row.rect.top + P(2), row.rect.right, row.rect.bottom - P(2), P(8), style_hover_card(theme));
        const int icon_sz = P(36), icon_left = row.rect.left + P(8), icon_top = row.rect.top + (row.rect.bottom - row.rect.top - icon_sz) / 2;
        const RECT ig{ icon_left, icon_top, icon_left + icon_sz, icon_top + icon_sz };
        if (item.liked) { canvas.round_fill(icon_left, icon_top, icon_left + icon_sz, icon_top + icon_sz, P(8), theme.accent); canvas.text(fonts.icons, glyph::kMusicNote, ig, DT_CENTER, theme.on_accent); }
        else { canvas.round_fill(icon_left, icon_top, icon_left + icon_sz, icon_top + icon_sz, P(8), blend_color(theme.card, theme.text, theme.dark ? 0.12 : 0.07)); canvas.text(fonts.icons, glyph::kMusicNote, ig, DT_CENTER, theme.text2); }
        RECT nr{ icon_left + icon_sz + P(10), row.rect.top + P(6), row.rect.right - P(42), row.rect.top + P(24) };
        canvas.text(fonts.body_strong, item.name, nr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
        const std::wstring count_text = std::to_wstring(item.song_count) + (item.song_count == 1 ? L" song" : L" songs");
        canvas.text(fonts.small, count_text, RECT{ nr.left, row.rect.top + P(24), nr.right, row.rect.bottom - P(6) }, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        const int chk_sz = P(20), chk_left = row.rect.right - P(12) - chk_sz, chk_top = row.rect.top + (row.rect.bottom - row.rect.top - chk_sz) / 2;
        const RECT cg{ chk_left, chk_top, chk_left + chk_sz, chk_top + chk_sz };
        if (item.checked) { canvas.round_fill(chk_left, chk_top, chk_left + chk_sz, chk_top + chk_sz, chk_sz / 2, theme.accent); canvas.text(fonts.icons_small, glyph::kCheck, cg, DT_CENTER, theme.on_accent); }
        else canvas.ring(chk_left, chk_top, chk_left + chk_sz, chk_top + chk_sz, chk_sz / 2, std::max(1, P(1)), theme.border, theme.card);
    }
    const int btn_r = P(ui_metrics::kRadiusControl);
    dialogui::paint_action_button(canvas, theme, fonts.button, state->rc_done, L"Done", false, true, state->focus_id == 3, state->hover_id == 3, state->pressed_id == 3 && state->hover_id == 3, btn_r);
    dialogui::paint_cancel_button(canvas, theme, fonts.button, state->rc_cancel, state->focus_id == 2, state->hover_id == 2, state->pressed_id == 2 && state->hover_id == 2, btn_r);
}
void paint_picker(PickerState* state, HDC dc) {
    int w = state->preview_w, h = state->preview_h;
    if (state->hwnd && IsWindow(state->hwnd)) client_size(state, w, h);
    Canvas canvas;
    if (!canvas.begin(dc, w, h, state->theme.card, state->dpi)) return;
    paint_picker_canvas(state, canvas, w, h);
    canvas.end(0, 0);
}
LRESULT CALLBACK picker_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    PickerState* state = reinterpret_cast<PickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        state = static_cast<PickerState*>(create->lpCreateParams);
        if (state) { state->hwnd = hwnd; SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state)); }
    }
    if (!state) return DefWindowProcW(hwnd, msg, wparam, lparam);
    auto pt_of = [&]() { return POINT{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) }; };
    switch (msg) {
    case WM_SIZE: layout_picker(state); InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps{}; HDC dc = BeginPaint(hwnd, &ps); paint_picker(state, dc); EndPaint(hwnd, &ps); return 0; }
    case WM_MOUSEMOVE: {
        const POINT pt = pt_of();
        const int hot = state->pressed_id == 0 ? hit_picker(state, pt) : state->hover_id;
        if (hot != state->hover_id) { state->hover_id = hot; InvalidateRect(hwnd, nullptr, FALSE); }
        if (!state->tracking) {
            TRACKMOUSEEVENT track{}; track.cbSize = sizeof(track); track.dwFlags = TME_LEAVE; track.hwndTrack = hwnd;
            if (TrackMouseEvent(&track)) state->tracking = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        state->tracking = false;
        if (state->hover_id != 0) { state->hover_id = 0; InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_LBUTTONDOWN: {
        const int id = hit_picker(state, pt_of());
        if (id == 4 || id == 2 || id == 3) { state->focus_id = id; state->search_focused = (id == 4); }
        state->pressed_id = id; state->hover_id = id; SetCapture(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONUP: {
        const POINT pt = pt_of(); const int pressed = state->pressed_id; state->pressed_id = 0;
        if (GetCapture() == hwnd) ReleaseCapture();
        const int id = hit_picker(state, pt);
        if (pressed != 0 && id == pressed) {
            if (pressed == 1) { state->create_new = true; state->result.create_new = true; close_picker(state, true); }
            else if (pressed == 2 || pressed == 5) close_picker(state, false);
            else if (pressed == 3) confirm_picker(state);
            else if (pressed >= 100) {
                const size_t row_index = static_cast<size_t>(pressed - 100);
                if (row_index < state->rows.size()) {
                    const PickerRow& row = state->rows[row_index];
                    if (!row.label && row.item_index >= 0 && static_cast<size_t>(row.item_index) < state->items.size()) {
                        state->items[static_cast<size_t>(row.item_index)].checked ^= true; InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            }
        }
        state->hover_id = id; InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED: if (state->pressed_id != 0) { state->pressed_id = 0; InvalidateRect(hwnd, nullptr, FALSE); } return 0;
    case WM_MOUSEWHEEL: {
        const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
        if (delta != 0) { state->scroll_line -= (delta > 0 ? 1 : -1); layout_picker(state); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    }
    case WM_CHAR:
        if (state->search_focused) {
            const wchar_t ch = static_cast<wchar_t>(wparam);
            if (ch >= 32 && ch != 127 && state->query.size() < 80) { state->query.push_back(ch); state->scroll_line = 0; layout_picker(state); InvalidateRect(hwnd, nullptr, FALSE); }
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) close_picker(state, false);
        else if (wparam == VK_RETURN) confirm_picker(state);
        else if (wparam == VK_BACK && state->search_focused && !state->query.empty()) {
            state->query.pop_back();
            if (!state->query.empty() && state->query.back() >= 0xD800 && state->query.back() <= 0xDBFF) state->query.pop_back();
            state->scroll_line = 0; layout_picker(state); InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_ACTIVATE: {
        const int action = LOWORD(wparam);
        if (action == WA_ACTIVE || action == WA_CLICKACTIVE) state->activated = true;
        else if (action == WA_INACTIVE && state->activated && !state->closing) { state->closing = true; return 0; }
        break;
    }
    case WM_CLOSE: state->closing = true; return 0;
    case WM_NCDESTROY: SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); state->hwnd = nullptr; return DefWindowProcW(hwnd, msg, wparam, lparam);
    default: break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}
void register_picker_class() {
    static bool registered = false;
    if (registered) return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc); wc.style = CS_DBLCLKS; wc.lpfnWndProc = picker_proc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.lpszClassName = kPickerClass;
    RegisterClassExW(&wc); registered = true;
}
int compute_window_height(const PickerState* state, int width) {
    (void)width;
    int liked = 0, others = 0;
    for (const PlaylistPickerItem& item : state->items) { if (item.liked) ++liked; else ++others; }
    const int per = S(state, 48), pad = dialogui::px(state->dpi, dialogui::kPaddingLogical), title_row = dialogui::px(state->dpi, dialogui::kTitleRowLogical), btn_h = dialogui::px(state->dpi, dialogui::kButtonHLogical);
    int y = pad + title_row + dialogui::px(state->dpi, dialogui::kTitleContentGapLogical) + S(state, 36) + S(state, 8);
    y += state->allow_new ? S(state, 36) + S(state, 6) : S(state, 2);
    const int top = y;
    if (liked > 0) y += S(state, 22) + liked * per;
    if (others > 0) y += S(state, 22) + others * per;
    int list_bottom = y;
    if (list_bottom - top > S(state, kMaxListHeightLogical)) list_bottom = top + S(state, kMaxListHeightLogical);
    return list_bottom + dialogui::px(state->dpi, 16) + btn_h + pad;
}
} // namespace

bool pick_playlists(HWND owner, const Theme& theme, int dpi, const std::wstring& title, const std::vector<PlaylistPickerItem>& items,
                    bool allow_new, POINT anchor, bool open_above_right, PlaylistPickerResult& out) {
    register_picker_class();
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (dpi <= 0) dpi = owner && IsWindow(owner) ? static_cast<int>(GetDpiForWindow(owner)) : 96;
    if (dpi <= 0) dpi = 96;
    PickerState state;
    state.theme = theme; state.fonts = make_ui_fonts(dpi); state.title_font = dialogui::title_font(dpi); state.dpi = dpi;
    state.title = title; state.prev_focus = GetFocus(); state.items = items; state.allow_new = allow_new;
    const int width = MulDiv(kPickerWidthLogical, dpi, 96), height = compute_window_height(&state, width);
    const bool has_owner = owner && IsWindow(owner);
    const int anchor_gap = MulDiv(10, dpi, 96), edge_margin = MulDiv(8, dpi, 96);
    RECT owner_rect{};
    if (has_owner) GetWindowRect(owner, &owner_rect);
    const bool owner_centered = anchor.x == 0 && anchor.y == 0;
    int x = 0, y = 0;
    if (!owner_centered) {
        if (open_above_right) { x = anchor.x; y = anchor.y - height - anchor_gap; }
        else { x = anchor.x - width / 2; y = anchor.y + anchor_gap; }
    } else if (has_owner) {
        x = owner_rect.left + ((owner_rect.right - owner_rect.left) - width) / 2;
        y = owner_rect.top + ((owner_rect.bottom - owner_rect.top) - height) / 2;
    } else {
        RECT work{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        x = work.left + ((work.right - work.left) - width) / 2; y = work.top + ((work.bottom - work.top) - height) / 2;
    }
    MONITORINFO mi{}; mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(MonitorFromWindow(has_owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST), &mi)) {
        const int work_left = static_cast<int>(mi.rcWork.left), work_top = static_cast<int>(mi.rcWork.top), work_right = static_cast<int>(mi.rcWork.right), work_bottom = static_cast<int>(mi.rcWork.bottom);
        // Keep inside the owner window when it fits; otherwise use the monitor work area.
        RECT place{ work_left, work_top, work_right, work_bottom };
        if (has_owner && owner_rect.right - owner_rect.left >= width + 2 * edge_margin && owner_rect.bottom - owner_rect.top >= height + 2 * edge_margin) place = owner_rect;
        const int min_x = static_cast<int>(place.left) + edge_margin, max_x = std::max(min_x, static_cast<int>(place.right) - width - edge_margin);
        const int min_y = static_cast<int>(place.top) + edge_margin, max_y = std::max(min_y, static_cast<int>(place.bottom) - height - edge_margin);
        x = std::clamp(x, min_x, max_x);
        if (!owner_centered) {
            const int below = anchor.y + anchor_gap, above = anchor.y - height - anchor_gap;
            const bool below_fits = below >= min_y && below <= max_y, above_fits = above >= min_y && above <= max_y;
            if (open_above_right && above_fits) y = above; else if (!open_above_right && below_fits) y = below;
            else if (above_fits) y = above; else if (below_fits) y = below;
            else y = static_cast<int>(place.top) + ((place.bottom - place.top) - height) / 2;
        }
        y = std::clamp(y, min_y, max_y);
    }
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, kPickerClass, title.c_str(), WS_POPUP, x, y, width, height, owner, nullptr, instance, &state);
    if (!hwnd) return false;
    state.hwnd = hwnd; state.owner = has_owner ? owner : nullptr;
    dialogui::apply_frame(hwnd, width, height, dpi, theme);
    layout_picker(&state);
    ShowWindow(hwnd, SW_SHOWNORMAL); UpdateWindow(hwnd); SetForegroundWindow(hwnd); SetFocus(hwnd);
    bool quit_requested = false;
    while (IsWindow(hwnd) && !quit_requested && !state.closing) {
        MSG msg{}; const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) { if (got == 0) PostQuitMessage(static_cast<int>(msg.wParam)); quit_requested = true; break; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_TAB) {
            const bool back = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (state.focus_id == 4) state.focus_id = back ? 2 : 3; else if (state.focus_id == 3) state.focus_id = back ? 4 : 2; else state.focus_id = back ? 3 : 4;
            state.search_focused = (state.focus_id == 4);
            if (IsWindow(hwnd)) InvalidateRect(hwnd, nullptr, FALSE);
            continue;
        }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    if (has_owner && IsWindow(owner) && !IsIconic(owner)) SetForegroundWindow(owner);
    if (IsWindow(hwnd)) DestroyWindow(hwnd);
    dialogui::restore_owner_focus(has_owner ? owner : nullptr, state.prev_focus);
    if (state.accepted) out = state.result;
    return state.accepted;
}
void picker_render_preview(HDC dc, int w, int h, const Theme& theme, int dpi, const std::wstring& title, const std::vector<std::wstring>& names, const std::wstring& query, bool allow_new) {
    PickerState state;
    state.theme = theme; state.fonts = make_ui_fonts(dpi); state.title_font = dialogui::title_font(dpi); state.dpi = dpi;
    state.title = title; state.allow_new = allow_new; state.query = query; state.focus_id = 4; state.search_focused = true;
    for (size_t i = 0; i < names.size(); ++i) {
        PlaylistPickerItem item;
        item.id = static_cast<int>(i); item.name = names[i]; item.song_count = 3 + static_cast<size_t>(i) * 4; item.liked = i == 0; item.checked = i == 1;
        state.items.push_back(std::move(item));
    }
    const int width = MulDiv(kPickerWidthLogical, dpi, 96);
    state.preview_w = width; state.preview_h = compute_window_height(&state, width);
    layout_picker(&state);
    Canvas bg;
    if (bg.begin(dc, w, h, theme.bg, dpi)) bg.end(0, 0);
    const int cx = std::max(0, (w - state.preview_w) / 2), cy = std::max(0, (h - state.preview_h) / 2);
    Canvas card;
    if (card.begin(dc, state.preview_w, state.preview_h, theme.card, dpi)) { paint_picker_canvas(&state, card, state.preview_w, state.preview_h); card.end(cx, cy); }
}
