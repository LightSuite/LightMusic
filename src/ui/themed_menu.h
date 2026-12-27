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

// Classic Win32 popup menus render with pre-Windows-11 square styling that
// clashes with the rest of the custom-drawn UI. These helpers build
// owner-drawn menus painted from the active Theme (card background, rounded
// hover fill, Segoe UI text, accent checkmark) so every popup - track,
// playlist, column, sidebar and tray menus - matches the Windows 11 look
// of the app. Menu behaviour (keyboard, submenus, dismissal) stays with
// TrackPopupMenuEx; only measuring/painting is custom.
// The owner window must forward WM_MEASUREITEM/WM_DRAWITEM to
// themed_menu_handle_message().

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
    std::vector<ThemedMenuSpec> submenu; // non-empty: popup submenu
};

// Builds an owner-drawn HMENU from specs. Destroy with destroy_themed_menu().
HMENU build_themed_menu(const std::vector<ThemedMenuSpec>& specs, COLORREF background);

// Frees the per-item data (recursively for submenus) and destroys the menu.
void destroy_themed_menu(HMENU menu);

// Windowless QA seam: when set, show_themed_menu hands the item specs to the
// hook instead of creating/showing a modal popup and returns its result.
using ThemedMenuTestHook = int (*)(const std::vector<ThemedMenuSpec>& specs);
void set_themed_menu_test_hook(ThemedMenuTestHook hook);

// Builds, shows and destroys a themed popup menu; returns the chosen item id
// (0 when dismissed), mirroring TrackPopupMenuEx with TPM_RETURNCMD.
int show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, POINT screen_pt,
                     const std::vector<ThemedMenuSpec>& specs);

// Handles WM_MEASUREITEM/WM_DRAWITEM for themed menu items. Returns true when
// the message was consumed.
bool themed_menu_handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                const Theme& theme, const UiFonts& fonts, int dpi);
