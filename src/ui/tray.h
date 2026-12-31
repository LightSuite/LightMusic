#pragma once

#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

constexpr UINT WM_TRAYICON = WM_APP + 1;

class Tray {
public:
    bool add(HWND owner, HICON icon, const std::wstring& tooltip);
    // Re-registers the icon after the shell restarts (explorer.exe TaskbarCreated).
    void recreate();
    void remove();
    void update_tooltip(const std::wstring& tooltip);
    void update_icon(HICON icon);
    bool added() const { return added_; }

private:
    HWND owner_ = nullptr;
    NOTIFYICONDATAW data_{};
    bool added_ = false;
    std::wstring tooltip_;
};
