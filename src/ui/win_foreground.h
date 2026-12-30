#pragma once

#include <windows.h>

// Robust foreground activation: the window must already be visible/restored.
// Attaches the input queue to the current/foreground/target threads, brings
// the window to the top, toggles topmost to defeat Windows' foreground lock,
// and finishes with SwitchToThisWindow + SetFocus.
inline void force_window_foreground(HWND hwnd)
{
    if (!hwnd || !IsWindow(hwnd))
        return;
    const DWORD current = GetCurrentThreadId();
    const HWND fg = GetForegroundWindow();
    const DWORD fg_thread = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    const DWORD target = GetWindowThreadProcessId(hwnd, nullptr);
    const bool attach_fg =
        fg_thread && fg_thread != current && AttachThreadInput(current, fg_thread, TRUE) != FALSE;
    const bool attach_target = target && target != current && target != fg_thread &&
                               AttachThreadInput(current, target, TRUE) != FALSE;
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetFocus(hwnd);
    SwitchToThisWindow(hwnd, TRUE);
    if (attach_target)
        AttachThreadInput(current, target, FALSE);
    if (attach_fg)
        AttachThreadInput(current, fg_thread, FALSE);
}
