#pragma once

#include <string>

#include "gfx.h"
#include "theme.h"
#include "ui_style.h"

enum class DialogChromeHit { None, Minimize, Close };

// Layout and metrics for a borderless dialog's custom caption strip. Every
// field is in device pixels so callers keep their own DPI / zoom scaling.
struct DialogChromeSpec {
    int caption_h = 0;       // caption height
    int button_w = 0;        // width of each caption button
    bool show_minimize = false;
    bool show_close = true;
    int icon_size = 0;       // themed app icon edge; 0 hides the icon
    int icon_left = 0;       // icon inset from the left edge
    int title_left = 0;      // title inset when no icon is shown
    int icon_title_gap = 0;  // gap between icon and title
    int title_right_gap = 0; // gap between title and the button cluster
    bool divider = false;    // 1px border under the caption strip
};

struct DialogChrome {
    RECT caption{};
    RECT icon{};
    RECT title{};
    RECT minimize{};
    RECT close{};
    int caption_h = 0;
    bool show_minimize = false;
    bool show_close = false;
    bool divider = false;
};

// Lays out the caption, icon, title and button rects for a client width.
DialogChrome layout_dialog_chrome(const DialogChromeSpec& spec, int client_w);

// Caption button under a client-space point.
DialogChromeHit dialog_chrome_hit_test(const DialogChrome& chrome, POINT pt);

// WM_NCHITTEST helper: HTCLIENT on caption buttons, HTCAPTION on the rest of the
// caption strip, HTCLIENT elsewhere.
LRESULT dialog_chrome_nchittest(const DialogChrome& chrome, HWND hwnd, LPARAM lparam);

// Paints the caption background, optional divider, themed app icon, title and
// minimize/close buttons with Theme tokens and shared glyph tokens.
void paint_dialog_chrome(Canvas& canvas, const Theme& theme, const UiFont& title_font,
                         const UiFont& icon_font, const DialogChrome& chrome,
                         const std::wstring& title, HICON icon, DialogChromeHit hover,
                         DialogChromeHit pressed);
