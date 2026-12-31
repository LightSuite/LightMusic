#include "tray.h"

bool Tray::add(HWND owner, HICON icon, const std::wstring& tooltip)
{
    if (added_)
        remove();
    owner_ = owner;
    tooltip_ = tooltip;

    data_ = {};
    data_.cbSize = sizeof(data_);
    data_.hWnd = owner;
    data_.uID = 1;
    data_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data_.uCallbackMessage = WM_TRAYICON;
    data_.hIcon = icon;
    lstrcpynW(data_.szTip, tooltip.c_str(), ARRAYSIZE(data_.szTip));
    added_ = Shell_NotifyIconW(NIM_ADD, &data_) != FALSE;
    return added_;
}

void Tray::recreate()
{
    if (data_.hWnd == nullptr)
        return;
    data_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    added_ = Shell_NotifyIconW(NIM_ADD, &data_) != FALSE;
}

void Tray::remove()
{
    if (!added_)
        return;
    Shell_NotifyIconW(NIM_DELETE, &data_);
    added_ = false;
}

void Tray::update_tooltip(const std::wstring& tooltip)
{
    if (!added_ || tooltip == tooltip_)
        return;
    tooltip_ = tooltip;
    lstrcpynW(data_.szTip, tooltip.c_str(), ARRAYSIZE(data_.szTip));
    data_.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &data_);
}

void Tray::update_icon(HICON icon)
{
    if (!added_ || !icon)
        return;
    data_.hIcon = icon;
    data_.uFlags = NIF_ICON;
    Shell_NotifyIconW(NIM_MODIFY, &data_);
}
