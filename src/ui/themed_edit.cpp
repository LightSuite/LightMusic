#include "themed_edit.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <commctrl.h>

namespace {

constexpr UINT_PTR kEditSubclassId = 1;

} // namespace

HFONT create_themed_edit_font(const UiFont& font)
{
    const int font_px = std::max(9, static_cast<int>(std::lround(font.pixel_size)));
    return CreateFontW(-font_px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, font.face.c_str());
}

int themed_edit_line_height(HFONT font)
{
    if (!font)
        return 16;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return 16;
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    DeleteDC(dc);
    return tm.tmHeight;
}

ThemedEdit::~ThemedEdit()
{
    destroy();
}

void ThemedEdit::destroy()
{
    if (font_) {
        DeleteObject(font_);
        font_ = nullptr;
    }
    if (brush_) {
        DeleteObject(brush_);
        brush_ = nullptr;
    }
    line_height_ = 16;
    callbacks_ = {};
    edits_.clear();
}

void ThemedEdit::set_font(const UiFont& font)
{
    if (font_) {
        DeleteObject(font_);
        font_ = nullptr;
    }
    font_ = create_themed_edit_font(font);
    line_height_ = themed_edit_line_height(font_);
    edits_.erase(std::remove_if(edits_.begin(), edits_.end(),
                                [](HWND edit) { return !edit || !IsWindow(edit); }),
                 edits_.end());
    for (HWND edit : edits_) {
        if (font_)
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
}

void ThemedEdit::set_theme(const Theme& theme)
{
    if (brush_) {
        DeleteObject(brush_);
        brush_ = nullptr;
    }
    brush_ = CreateSolidBrush(theme.control);
}

void ThemedEdit::set_callbacks(ThemedEditCallbacks callbacks)
{
    callbacks_ = std::move(callbacks);
}

HWND ThemedEdit::create(HWND parent, int id, const std::wstring& text, int max_chars)
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    HWND edit = CreateWindowExW(0, L"EDIT", text.c_str(),
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT, 0,
                                0, 10, 10, parent,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance,
                                nullptr);
    if (!edit)
        return nullptr;
    // Classic (unthemed) EDIT painting honours WM_CTLCOLOREDIT for both the
    // background brush and colours, and paints background+text in one pass.
    // Themed EDIT ignores the brush (needs an extra erase pass that flickers
    // on every typed character / caret blink).
    if (HMODULE uxtheme = LoadLibraryW(L"uxtheme.dll")) {
        using SetWindowThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
        auto set_window_theme = reinterpret_cast<SetWindowThemeFn>(
            reinterpret_cast<void*>(GetProcAddress(uxtheme, "SetWindowTheme")));
        if (set_window_theme)
            set_window_theme(edit, L"", L"");
    }
    if (font_)
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    if (max_chars >= 0)
        SendMessageW(edit, EM_LIMITTEXT, static_cast<WPARAM>(max_chars), 0);
    edits_.push_back(edit);
    SetWindowSubclass(edit, subclass_proc, kEditSubclassId, reinterpret_cast<DWORD_PTR>(this));
    return edit;
}

bool ThemedEdit::handle_command(int notification_code)
{
    if (notification_code == EN_CHANGE) {
        if (callbacks_.on_change)
            callbacks_.on_change();
        return true;
    }
    if (notification_code == EN_KILLFOCUS) {
        if (callbacks_.on_focus_lost)
            callbacks_.on_focus_lost();
        return true;
    }
    return false;
}

LRESULT ThemedEdit::handle_ctlcolor(HDC dc, const Theme& theme, bool enabled) const
{
    if (dc) {
        SetBkColor(dc, theme.control);
        SetTextColor(dc, enabled ? theme.text : style_disabled(theme));
        SetBkMode(dc, OPAQUE);
    }
    return reinterpret_cast<LRESULT>(brush_);
}

LRESULT CALLBACK ThemedEdit::subclass_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                           UINT_PTR id, DWORD_PTR ref)
{
    auto* self = reinterpret_cast<ThemedEdit*>(ref);
    if (msg == WM_KEYDOWN && self) {
        if (wparam == VK_RETURN) {
            if (self->callbacks_.on_enter)
                self->callbacks_.on_enter();
            return 0;
        }
        if (wparam == VK_ESCAPE) {
            if (self->callbacks_.on_escape)
                self->callbacks_.on_escape();
            return 0;
        }
    } else if (msg == WM_CHAR) {
        // Swallow the translated Enter/Esc characters so the edit does not beep.
        if (wparam == L'\r' || wparam == L'\n' || wparam == 27)
            return 0;
    } else if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (HWND parent = GetParent(hwnd))
            InvalidateRect(parent, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, subclass_proc, id);
        if (self) {
            auto& edits = self->edits_;
            edits.erase(std::remove(edits.begin(), edits.end(), hwnd), edits.end());
        }
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}
