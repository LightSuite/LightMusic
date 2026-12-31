#pragma once

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "theme.h"
#include "ui_style.h"

// Custom Windows 11 popup menus painted from the active Theme (flat near-white
// light / dark surface, 1 px hairline border, rounded corners, soft shadow,
// 32 px rows, accent check/chevron, 150 ms fade/slide) so every popup - track,
// playlist, column, sidebar and tray menus - matches the Windows 11 look of
// the app. The popup is a self-contained WS_POPUP window with its own message
// loop (keyboard, submenus, capture/focus dismissal); no native
// TrackPopupMenu is used.
// themed_menu_handle_message() is kept as a no-op compatibility seam for
// owners that still forward WM_MEASUREITEM/WM_DRAWITEM.

struct ThemedMenuSpec {
    ThemedMenuSpec() = default;
    ThemedMenuSpec(std::wstring item_text, int item_id, bool item_separator = false,
                   bool item_checked = false, bool item_enabled = true)
        : text(std::move(item_text)), id(item_id), separator(item_separator),
          checked(item_checked), enabled(item_enabled)
    {
    }

    std::wstring text;
    int id = 0;
    bool separator = false;
    bool checked = false;
    bool enabled = true;
    bool is_default = false;
    // Submenu opened with a fixed "Find a playlist" search box at the top
    // (typing filters the items case-insensitively).
    bool searchable = false;
    // Item stays visible in a searchable submenu even when the filter hides
    // everything else (e.g. "New Playlist...").
    bool keep_with_filter = false;
    std::vector<ThemedMenuSpec> submenu; // non-empty: popup submenu
};

// Case-insensitive folded substring match used by searchable popups.
bool themed_menu_filter_matches(const std::wstring& label, const std::wstring& filter);
// Filter text left in the most recently closed searchable submenu (empty
// when the last menu was not a searchable popup).
std::wstring themed_menu_last_filter();

// Windowless QA seam: when set, show_themed_menu hands the item specs to the
// hook instead of creating/showing a modal popup and returns its result.
using ThemedMenuTestHook = int (*)(const std::vector<ThemedMenuSpec>& specs);
void set_themed_menu_test_hook(ThemedMenuTestHook hook);

// Shows a themed popup menu at screen_pt; returns the chosen item id (0 when
// dismissed).
int show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, POINT screen_pt,
                     const std::vector<ThemedMenuSpec>& specs);

// Compatibility seam for owners forwarding WM_MEASUREITEM/WM_DRAWITEM; the
// custom popup renders itself, so this returns false.
bool themed_menu_handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                const Theme& theme, const UiFonts& fonts, int dpi);
