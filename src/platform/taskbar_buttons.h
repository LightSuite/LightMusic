#pragma once

#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shobjidl.h>

// Taskbar thumbnail toolbar (Windows 7+ ITaskbarList3): shows Previous,
// Play/Pause and Next under the taskbar thumbnail when hovering the app icon.
// Button clicks arrive as WM_COMMAND with HIWORD(wParam) == THBN_CLICKED and
// LOWORD(wParam) == the button id (1 = previous, 2 = play/pause, 3 = next).
class TaskbarButtons {
public:
    static constexpr UINT kIdPrevious = 1;
    static constexpr UINT kIdPlayPause = 2;
    static constexpr UINT kIdNext = 3;

    TaskbarButtons();
    ~TaskbarButtons();
    TaskbarButtons(const TaskbarButtons&) = delete;
    TaskbarButtons& operator=(const TaskbarButtons&) = delete;

    // Creates the taskbar COM object, renders the glyph icons from color and
    // attaches the three buttons. The window must already have a taskbar
    // button (be visible). Safe to call repeatedly; returns false gracefully.
    bool init(HWND owner, COLORREF icon_color, int icon_size_px);
    void shutdown();
    bool initialized() const { return added_ && taskbar_ != nullptr; }

    // Updates enabled states, Play/Pause glyph + tooltip. Rebuilds the icons
    // when icon_color/icon_size changes (or force_icons is true).
    void update(bool has_queue, bool playing, COLORREF icon_color, bool force_icons = false);

private:
    void rebuild_icons(COLORREF color);
    void destroy_active_icons();
    bool add_buttons();

    HWND owner_ = nullptr;
    ITaskbarList3* taskbar_ = nullptr;
    HICON icon_prev_ = nullptr;
    HICON icon_play_ = nullptr;
    HICON icon_pause_ = nullptr;
    HICON icon_next_ = nullptr;
    std::vector<HICON> retired_icons_;
    int icon_size_ = 16;
    COLORREF icon_color_ = 0;
    bool has_color_ = false;
    bool added_ = false;
    bool last_has_queue_ = false;
    bool last_playing_ = false;
    bool has_last_ = false;
};
