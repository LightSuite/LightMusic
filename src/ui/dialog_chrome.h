#pragma once

#include <string>

#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

enum class DialogChromeHit { None, Minimize, Close };
struct DialogChromeSpec {
    int caption_h = 0, button_w = 0;
    bool show_minimize = false, show_close = true;
    int icon_size = 0, icon_left = 0, title_left = 0, icon_title_gap = 0, title_right_gap = 0;
    bool divider = false;
};
struct DialogChrome {
    RECT caption{}, icon{}, title{}, minimize{}, close{};
    int caption_h = 0;
    bool show_minimize = false, show_close = false, divider = false;
};
DialogChrome layout_dialog_chrome(const DialogChromeSpec& spec, int client_w);
DialogChromeHit dialog_chrome_hit_test(const DialogChrome& chrome, POINT pt);
LRESULT dialog_chrome_nchittest(const DialogChrome& chrome, HWND hwnd, LPARAM lparam);
void paint_dialog_chrome(Canvas& canvas, const Theme& theme, const UiFont& title_font, const UiFont& icon_font, const DialogChrome& chrome,
                         const std::wstring& title, HICON icon, DialogChromeHit hover, DialogChromeHit pressed);
