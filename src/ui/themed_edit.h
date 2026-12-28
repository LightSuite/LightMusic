#pragma once

#include <functional>
#include <string>
#include <vector>

#include "theme.h"
#include "text.h"
#include "ui_style.h"

HFONT create_themed_edit_font(const UiFont& font);
int themed_edit_line_height(HFONT font);
struct ThemedEditCallbacks { std::function<void()> on_enter, on_escape, on_change, on_focus_lost; };
class ThemedEdit {
public:
    ThemedEdit() = default;
    ~ThemedEdit();
    ThemedEdit(const ThemedEdit&) = delete;
    ThemedEdit& operator=(const ThemedEdit&) = delete;
    void set_font(const UiFont& font);
    void set_theme(const Theme& theme);
    void set_callbacks(ThemedEditCallbacks callbacks);
    HWND create(HWND parent, int id, const std::wstring& text, int max_chars = -1);
    void destroy();
    HFONT font() const { return font_; }
    HBRUSH brush() const { return brush_; }
    int line_height() const { return line_height_; }
    bool handle_command(int notification_code);
    LRESULT handle_ctlcolor(HDC dc, const Theme& theme, bool enabled) const;
private:
    static LRESULT CALLBACK subclass_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR id, DWORD_PTR ref);
    HFONT font_ = nullptr;
    HBRUSH brush_ = nullptr;
    int line_height_ = 16;
    ThemedEditCallbacks callbacks_;
    std::vector<HWND> edits_;
};
