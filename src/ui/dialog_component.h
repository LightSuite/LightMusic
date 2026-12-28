#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "gfx.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"

namespace dialogui {
inline constexpr int kRadiusLogical = 8, kPaddingLogical = 20, kTitleRowLogical = 32, kTitleContentGapLogical = 16,
                     kContentButtonsGapLogical = 20, kButtonHLogical = 32, kButtonMinWLogical = 88, kButtonGapLogical = 8, kCloseSizeLogical = 32;
int px(int dpi, int logical);
UiFont title_font(int dpi);
std::vector<std::wstring> wrap_lines(const UiFont& font, const std::wstring& text, int max_width_px);
void apply_frame(HWND hwnd, int width_px, int height_px, int dpi, const Theme& theme);
void paint_surface(Canvas& canvas, const Theme& theme, int w, int h, int dpi);
void paint_title_row(Canvas& canvas, const Theme& theme, const UiFonts& fonts, const UiFont& title_font, int dpi, const RECT& title_rect,
                     const RECT& close_rect, const std::wstring& title, bool close_hot, bool close_pressed);
struct ButtonLayout { RECT action{}, cancel{}; bool has_cancel = false; };
ButtonLayout layout_buttons(int content_left, int content_right, int y, int dpi, const std::wstring& action_label, bool show_cancel);
void paint_action_button(Canvas& canvas, const Theme& theme, const UiFont& font, const RECT& rect, const std::wstring& label,
                         bool destructive, bool enabled, bool focused, bool hot, bool down, int radius);
void paint_cancel_button(Canvas& canvas, const Theme& theme, const UiFont& font, const RECT& rect, bool focused, bool hot, bool down, int radius);
void restore_owner_focus(HWND owner, HWND prev_focus);
} // namespace dialogui

using DialogPromptValidator = std::function<std::wstring(const std::wstring& value)>;
bool dialog_prompt(HWND owner, const Theme& theme, const std::wstring& title, const std::wstring& label, const std::wstring& placeholder,
                   const std::wstring& initial, const std::wstring& action_label, bool destructive, bool label_as_placeholder,
                   std::wstring& out_text, size_t max_chars = 80, const DialogPromptValidator& validate = {});
bool dialog_confirm(HWND owner, const Theme& theme, const std::wstring& title, const std::wstring& message, const std::wstring& action_label,
                    bool destructive = true);
void dialog_alert(HWND owner, const Theme& theme, const std::wstring& title, const std::wstring& message);
struct DialogPreviewSpec {
    int kind = 0; // 0 prompt, 1 confirm, 2 alert
    std::wstring title, body, label, initial, action_label, error_text, query;
    bool destructive = false, label_as_placeholder = false, has_error = false;
};
void dialog_render_preview(HDC dc, int w, int h, const Theme& theme, int dpi, const DialogPreviewSpec& spec);
void picker_render_preview(HDC dc, int w, int h, const Theme& theme, int dpi, const std::wstring& title,
                           const std::vector<std::wstring>& names, const std::wstring& query, bool allow_new);
