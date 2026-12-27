#pragma once

#include <cstddef>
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

// Shared dialog/popup component: one set of metrics, surface painting,
// buttons, close X, veil, focus handling and modal behaviour used by
// prompt_text, confirm_dialog, dialog_alert (import/export errors) and
// the anchored playlist picker.
namespace dialogui {

inline constexpr int kRadiusLogical = 8;
inline constexpr int kPaddingLogical = 20;
inline constexpr int kTitleRowLogical = 32;
inline constexpr int kTitleContentGapLogical = 16;
inline constexpr int kContentButtonsGapLogical = 20;
inline constexpr int kButtonHLogical = 32;
inline constexpr int kButtonMinWLogical = 88;
inline constexpr int kButtonGapLogical = 8;
inline constexpr int kCloseSizeLogical = 32;

int px(int dpi, int logical);
UiFont title_font(int dpi);
std::vector<std::wstring> wrap_lines(const UiFont& font, const std::wstring& text,
                                     int max_width_px);

// Window frame: theme, rounded region radius 8 and native drop shadow class.
void apply_frame(HWND hwnd, int width_px, int height_px, int dpi, const Theme& theme);
void paint_surface(Canvas& canvas, const Theme& theme, int w, int h, int dpi);
void paint_title_row(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                     const UiFont& title_font, int dpi, const RECT& title_rect,
                     const RECT& close_rect, const std::wstring& title, bool close_hot,
                     bool close_pressed);
struct ButtonLayout {
    RECT action{};
    RECT cancel{};
    bool has_cancel = false;
};
ButtonLayout layout_buttons(int content_left, int content_right, int y, int dpi,
                            const std::wstring& action_label, bool show_cancel);
void paint_action_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                         const RECT& rect, const std::wstring& label, bool destructive,
                         bool enabled, bool focused, bool hot, bool down, int radius);
void paint_cancel_button(Canvas& canvas, const Theme& theme, const UiFont& font,
                         const RECT& rect, bool focused, bool hot, bool down, int radius);

// Layered dark veil over the owner window; clicks are forwarded to
// `card_hwnd` as WM_APP_BACKDROP_CLOSE.
constexpr UINT kBackdropCloseMessage = WM_APP + 61;
void create_veil(HWND owner, const Theme& theme, HWND card_hwnd, HWND* veil_out);
void destroy_veil(HWND veil);
void restore_owner_focus(HWND owner, HWND prev_focus);

// Owner-painted backdrop dimming for modal dialogs: no layered overlay
// window is created over the app, so opening/closing cannot flash the
// owner surface. The owner repaints itself dimmed while a modal is open.
void set_backdrop(HWND owner, bool active);
bool backdrop_active(HWND hwnd);

} // namespace dialogui

// Full shared modal dialogs (owner-modal with veil, centered on owner).
bool dialog_prompt(HWND owner, const Theme& theme, const std::wstring& title,
                   const std::wstring& label, const std::wstring& placeholder,
                   const std::wstring& initial, const std::wstring& action_label,
                   bool destructive, bool label_as_placeholder, std::wstring& out_text,
                   size_t max_chars = 80);
bool dialog_confirm(HWND owner, const Theme& theme, const std::wstring& title,
                    const std::wstring& message, const std::wstring& action_label,
                    bool destructive = true);
void dialog_alert(HWND owner, const Theme& theme, const std::wstring& title,
                  const std::wstring& message);

// Windowless preview for render tests: draws the app-window veil background
// and the centered card for one modal variant into an image w x h.
struct DialogPreviewSpec {
    int kind = 0; // 0 prompt, 1 confirm, 2 alert
    std::wstring title;
    std::wstring body;
    std::wstring label;
    std::wstring initial;
    std::wstring action_label;
    std::wstring error_text;
    std::wstring query; // optional picker search text
    bool destructive = false;
    bool label_as_placeholder = false;
    bool has_error = false;
};
void dialog_render_preview(HDC dc, int w, int h, const Theme& theme, int dpi,
                           const DialogPreviewSpec& spec);
// Picker windowless preview (implemented in playlist_picker.cpp).
void picker_render_preview(HDC dc, int w, int h, const Theme& theme, int dpi,
                           const std::wstring& title, const std::vector<std::wstring>& names,
                           const std::wstring& query, bool allow_new);
