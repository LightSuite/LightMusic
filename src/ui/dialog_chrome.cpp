#include "dialog_chrome.h"

#include <algorithm>

DialogChrome layout_dialog_chrome(const DialogChromeSpec& spec, int client_w)
{
    DialogChrome chrome;
    chrome.caption_h = spec.caption_h;
    chrome.show_minimize = spec.show_minimize;
    chrome.show_close = spec.show_close;
    chrome.divider = spec.divider;
    const int w = std::max(0, client_w);
    const int h = spec.caption_h;
    chrome.caption = { 0, 0, w, h };
    if (spec.show_close)
        chrome.close = { std::max(0, w - spec.button_w), 0, w, h };
    if (spec.show_minimize) {
        const int right = spec.show_close ? std::max(0, w - spec.button_w) : w;
        chrome.minimize = { std::max(0, right - spec.button_w), 0, right, h };
    }
    if (spec.icon_size > 0) {
        chrome.icon = { spec.icon_left, (h - spec.icon_size) / 2,
                        spec.icon_left + spec.icon_size, (h + spec.icon_size) / 2 };
    }
    const int title_left =
        spec.icon_size > 0 ? chrome.icon.right + spec.icon_title_gap : spec.title_left;
    int right_limit = w;
    if (spec.show_minimize)
        right_limit = chrome.minimize.left;
    else if (spec.show_close)
        right_limit = chrome.close.left;
    chrome.title = { title_left, 0, right_limit - spec.title_right_gap, h };
    return chrome;
}

DialogChromeHit dialog_chrome_hit_test(const DialogChrome& chrome, POINT pt)
{
    if (chrome.show_close && point_in(chrome.close, pt))
        return DialogChromeHit::Close;
    if (chrome.show_minimize && point_in(chrome.minimize, pt))
        return DialogChromeHit::Minimize;
    return DialogChromeHit::None;
}

LRESULT dialog_chrome_nchittest(const DialogChrome& chrome, HWND hwnd, LPARAM lparam)
{
    POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
    ScreenToClient(hwnd, &pt);
    if (dialog_chrome_hit_test(chrome, pt) != DialogChromeHit::None)
        return HTCLIENT;
    if (point_in(chrome.caption, pt))
        return HTCAPTION;
    return HTCLIENT;
}

void paint_dialog_chrome(Canvas& canvas, const Theme& theme, const UiFont& title_font,
                         const UiFont& icon_font, const DialogChrome& chrome,
                         const std::wstring& title, HICON icon, DialogChromeHit hover,
                         DialogChromeHit pressed)
{
    const int w = chrome.caption.right;
    const int h = chrome.caption.bottom;
    if (w <= 0 || h <= 0)
        return;
    canvas.fill_rect(0, 0, w, chrome.divider ? h - 1 : h, theme.bg);
    if (chrome.divider)
        canvas.fill_rect(0, h - 1, w, h, theme.border);
    if (icon && chrome.icon.right > chrome.icon.left) {
        canvas.sync_gdi();
        DrawIconEx(canvas.dc(), chrome.icon.left - canvas.origin_x(),
                   chrome.icon.top - canvas.origin_y(), icon,
                   chrome.icon.right - chrome.icon.left, chrome.icon.bottom - chrome.icon.top, 0,
                   nullptr, DI_NORMAL);
        GdiFlush();
    }
    if (chrome.title.right > chrome.title.left)
        canvas.text(title_font, title, chrome.title, DT_LEFT | DT_END_ELLIPSIS, theme.text);

    if (chrome.show_minimize) {
        const bool hot = hover == DialogChromeHit::Minimize;
        const bool down = hot && pressed == DialogChromeHit::Minimize;
        if (down || hot) {
            canvas.fill_rect(chrome.minimize.left, chrome.minimize.top, chrome.minimize.right,
                             chrome.minimize.bottom,
                             down ? style_press_fill(theme) : style_hover_fill(theme));
        }
        canvas.text(icon_font, glyph::kMinimize, chrome.minimize, DT_CENTER,
                    hot ? theme.text : theme.text2);
    }
    if (chrome.show_close) {
        const bool hot = hover == DialogChromeHit::Close;
        const bool down = hot && pressed == DialogChromeHit::Close;
        if (down) {
            canvas.fill_rect(chrome.close.left, chrome.close.top, chrome.close.right,
                             chrome.close.bottom, style_press_fill(theme));
        } else if (hot) {
            canvas.fill_rect(chrome.close.left, chrome.close.top, chrome.close.right,
                             chrome.close.bottom, theme.bad);
        }
        canvas.text(icon_font, glyph::kChromeClose, chrome.close, DT_CENTER,
                    hot ? theme.on_accent : theme.text2);
    }
}
