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

struct ThemedMenuSpec {
    ThemedMenuSpec() = default;
    ThemedMenuSpec(std::wstring item_text, int item_id, bool item_separator = false, bool item_checked = false, bool item_enabled = true)
        : text(std::move(item_text)), id(item_id), separator(item_separator), checked(item_checked), enabled(item_enabled) {}
    std::wstring text;
    int id = 0;
    bool separator = false, checked = false, enabled = true, is_default = false;
    std::vector<ThemedMenuSpec> submenu;
};
HMENU build_themed_menu(const std::vector<ThemedMenuSpec>& specs, COLORREF background);
void destroy_themed_menu(HMENU menu);
using ThemedMenuTestHook = int (*)(const std::vector<ThemedMenuSpec>& specs);
void set_themed_menu_test_hook(ThemedMenuTestHook hook);
int show_themed_menu(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, POINT screen_pt, const std::vector<ThemedMenuSpec>& specs);
bool themed_menu_handle_message(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, const Theme& theme, const UiFonts& fonts, int dpi);
