#pragma once

#include <functional>
#include <string>
#include <vector>

#include "theme.h"
#include "text.h"
#include "ui_style.h"

// Shared GDI font and line-height helpers for single-line EDIT children.
HFONT create_themed_edit_font(const UiFont& font);
int themed_edit_line_height(HFONT font);

struct ThemedEditCallbacks {
    std::function<void()> on_enter;
    std::function<void()> on_escape;
    std::function<void()> on_change;     // EN_CHANGE
    std::function<void()> on_focus_lost; // EN_KILLFOCUS
};

// Owns the font, background brush and subclass shared by a dialog's EDIT
// children. The subclass swallows translated Enter/Escape characters, erases
// the background with the theme brush (visual-styles EDIT ignores
// WM_CTLCOLOREDIT in dark themes), repaints the parent on focus changes (focus
// ring support) and routes Enter/Escape/change/focus-lost through callbacks.
class ThemedEdit {
public:
    ThemedEdit() = default;
    ~ThemedEdit();
    ThemedEdit(const ThemedEdit&) = delete;
    ThemedEdit& operator=(const ThemedEdit&) = delete;

    // (Re)creates the EDIT font / theme.control brush and applies the font to
    // every child created through create().
    void set_font(const UiFont& font);
    void set_theme(const Theme& theme);
    void set_callbacks(ThemedEditCallbacks callbacks);

    // Creates a single-line EDIT child with the current font, optional char
    // limit (max_chars < 0 leaves the default limit) and the shared subclass.
    HWND create(HWND parent, int id, const std::wstring& text, int max_chars = -1);
    void destroy();

    HFONT font() const { return font_; }
    HBRUSH brush() const { return brush_; }
    int line_height() const { return line_height_; }

    // Dispatches EN_CHANGE / EN_KILLFOCUS from the parent's WM_COMMAND.
    bool handle_command(int notification_code);
    // Parent-window WM_CTLCOLOREDIT / WM_CTLCOLORSTATIC. `enabled` selects the
    // normal text colour; disabled (read-only/static) uses style_disabled().
    LRESULT handle_ctlcolor(HDC dc, const Theme& theme, bool enabled) const;

private:
    static LRESULT CALLBACK subclass_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                          UINT_PTR id, DWORD_PTR ref);

    HFONT font_ = nullptr;
    HBRUSH brush_ = nullptr;
    int line_height_ = 16;
    ThemedEditCallbacks callbacks_;
    std::vector<HWND> edits_;
};
