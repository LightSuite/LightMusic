#include "themed_menu.h"

#include <algorithm>

#include "gfx.h"
#include "text.h"

namespace {

struct MenuItemData {
    std::wstring text;
    bool separator = false;
    bool has_submenu = false;
};

HMENU build_recursive(const std::vector<ThemedMenuSpec>& specs, COLORREF background)
{
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return nullptr;
    MENUINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = MIM_BACKGROUND;
    info.hbrBack = CreateSolidBrush(background);
    SetMenuInfo(menu, &info);

    for (const ThemedMenuSpec& spec : specs) {
        auto* data = new MenuItemData{ spec.text, spec.separator, !spec.submenu.empty() };
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_ID | MIIM_DATA | MIIM_STATE | MIIM_FTYPE;
        item.dwItemData = reinterpret_cast<UINT_PTR>(data);
        if (spec.separator) {
            item.fType = MFT_SEPARATOR;
            item.wID = 0;
        } else {
            item.fType = MFT_OWNERDRAW;
            item.wID = static_cast<UINT>(spec.id);
            item.fState = spec.enabled ? MFS_ENABLED : (MFS_DISABLED | MFS_GRAYED);
            if (spec.checked)
                item.fState |= MFS_CHECKED;
            if (!spec.submenu.empty()) {
                HMENU sub = build_recursive(spec.submenu, background);
                if (!sub) {
                    delete data;
                    continue;
                }
                item.fMask |= MIIM_SUBMENU;
                item.hSubMenu = sub;
            }
        }
        if (!InsertMenuItemW(menu, UINT_MAX, TRUE, &item)) {
            if (item.hSubMenu)
                destroy_themed_menu(item.hSubMenu);
            delete data;
        }
    }
    return menu;
}

} // namespace

HMENU build_themed_menu(const std::vector<ThemedMenuSpec>& specs, COLORREF background)
{
    return build_recursive(specs, background);
}

void destroy_themed_menu(HMENU menu)
{
    if (!menu)
        return;
    const int count = GetMenuItemCount(menu);
    for (int i = 0; i < count; ++i) {
        MENUITEMINFOW item{};
        item.cbSize = sizeof(item);
        item.fMask = MIIM_DATA | MIIM_SUBMENU;
        if (GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &item)) {
            if (item.hSubMenu)
                destroy_themed_menu(item.hSubMenu);
            delete reinterpret_cast<MenuItemData*>(item.dwItemData);
        }
    }
    MENUINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = MIM_BACKGROUND;
    HBRUSH brush = nullptr;
    if (GetMenuInfo(menu, &info))
        brush = info.hbrBack;
    DestroyMenu(menu);
    if (brush)
        DeleteObject(brush);
}

namespace {
ThemedMenuTestHook g_test_hook = nullptr;
}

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
    (void)dpi;
    HMENU menu = build_themed_menu(specs, theme.card);
    if (!menu)
        return 0;
    for (const ThemedMenuSpec& spec : specs) {
        if (spec.is_default && spec.id != 0) {
            SetMenuDefaultItem(menu, static_cast<UINT>(spec.id), FALSE);
            break;
        }
    }
    SetForegroundWindow(owner);
    const int cmd = TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                     screen_pt.x, screen_pt.y, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    destroy_themed_menu(menu);
    return cmd;
}

bool themed_menu_handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                const Theme& theme, const UiFonts& fonts, int dpi)
{
    (void)hwnd;
    (void)wparam;
    auto S = [dpi](int v) { return MulDiv(v, dpi, 96); };

    if (msg == WM_MEASUREITEM) {
        auto* mis = reinterpret_cast<MEASUREITEMSTRUCT*>(lparam);
        if (!mis || mis->CtlType != ODT_MENU)
            return false;
        const auto* data = reinterpret_cast<const MenuItemData*>(mis->itemData);
        if (!data)
            return false;
        if (data->separator) {
            mis->itemHeight = static_cast<UINT>(std::max(1, S(9)));
            mis->itemWidth = static_cast<UINT>(std::max(0, S(24)));
        } else {
            const SIZE ts = text_measure(fonts.body, data->text);
            int w = S(36) + ts.cx + S(12);
            if (data->has_submenu)
                w += S(28);
            mis->itemWidth = static_cast<UINT>(std::max(0, w));
            mis->itemHeight = static_cast<UINT>(std::max(0, S(30)));
        }
        return true;
    }

    if (msg == WM_DRAWITEM) {
        auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lparam);
        if (!dis || dis->CtlType != ODT_MENU)
            return false;
        const auto* data = reinterpret_cast<const MenuItemData*>(dis->itemData);
        if (!data)
            return false;
        const int w = dis->rcItem.right - dis->rcItem.left;
        const int h = dis->rcItem.bottom - dis->rcItem.top;
        if (w <= 0 || h <= 0)
            return true;

        Canvas canvas;
        if (!canvas.begin(dis->hDC, w, h, theme.card, dpi))
            return true;
        auto CS = [&canvas](int v) { return canvas.s(v); };
        canvas.fill_rect(0, 0, w, h, theme.card);

        if (data->separator) {
            const int y = h / 2;
            canvas.fill_rect(CS(12), y, std::max(CS(12), w - CS(12)), y + 1, theme.border);
        } else {
            const bool selected = (dis->itemState & ODS_SELECTED) != 0;
            const bool disabled = (dis->itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
            if (selected) {
                // Full row height like LightExplorer/Windows hover, with only the
                // slight 4 px contour curve (no vertical inset/pill look).
                canvas.round_fill(CS(4), 0, std::max(CS(4), w - CS(4)), h,
                                  CS(ui_metrics::kRadiusHover), style_hover_fill(theme));
            }
            const COLORREF fg = disabled ? style_disabled(theme) : theme.text;
            if ((dis->itemState & ODS_CHECKED) != 0) {
                canvas.text(fonts.icons_small, glyph::kCheck, RECT{ 0, 0, CS(36), h }, DT_CENTER,
                            theme.accent);
            }
            // Windows draws the native submenu arrow for items with MIIM_SUBMENU;
            // keep the right margin clear and do not paint a second chevron.
            const int text_right = std::max(CS(36), w - (data->has_submenu ? CS(36) : CS(12)));
            canvas.text(fonts.body, data->text, RECT{ CS(36), 0, text_right, h },
                        DT_LEFT | DT_END_ELLIPSIS, fg);
        }
        canvas.end(dis->rcItem.left, dis->rcItem.top);
        return true;
    }
    return false;
}
