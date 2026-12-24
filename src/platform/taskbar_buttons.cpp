#include "taskbar_buttons.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <objidl.h>
#include <gdiplus.h>

namespace {

struct GdiplusScope {
    ULONG_PTR token = 0;
    GdiplusScope()
    {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    ~GdiplusScope()
    {
        if (token)
            Gdiplus::GdiplusShutdown(token);
    }
};

void ensure_gdiplus()
{
    static GdiplusScope scope;
    (void)scope;
}

enum class Glyph { Previous, Play, Pause, Next };

HICON create_glyph_icon(Glyph glyph, COLORREF color, int size_px)
{
    ensure_gdiplus();
    using namespace Gdiplus;
    const int size = std::clamp(size_px, 12, 64);
    Bitmap bitmap(size, size, PixelFormat32bppARGB);
    Graphics g(&bitmap);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.Clear(Color(0, 0, 0, 0));

    const Color fg(255, GetRValue(color), GetGValue(color), GetBValue(color));
    SolidBrush brush(fg);
    Pen pen(fg, std::max(1.0f, size * 0.07f));
    pen.SetLineJoin(LineJoinRound);

    const float s = static_cast<float>(size);
    switch (glyph) {
    case Glyph::Play: {
        PointF pts[] = { PointF(s * 0.30f, s * 0.20f), PointF(s * 0.80f, s * 0.50f),
                         PointF(s * 0.30f, s * 0.80f) };
        g.FillPolygon(&brush, pts, 3);
        g.DrawPolygon(&pen, pts, 3);
        break;
    }
    case Glyph::Pause: {
        const float w = s * 0.16f;
        const float y0 = s * 0.21f;
        const float y1 = s * 0.79f;
        const float r = s * 0.04f;
        g.FillRectangle(&brush, s * 0.27f, y0, w, y1 - y0);
        g.FillRectangle(&brush, s * 0.57f, y0, w, y1 - y0);
        (void)r;
        break;
    }
    case Glyph::Previous: {
        const float y0 = s * 0.21f;
        const float y1 = s * 0.79f;
        g.FillRectangle(&brush, s * 0.19f, y0, s * 0.11f, y1 - y0);
        PointF pts[] = { PointF(s * 0.79f, s * 0.20f), PointF(s * 0.79f, s * 0.80f),
                         PointF(s * 0.35f, s * 0.50f) };
        g.FillPolygon(&brush, pts, 3);
        g.DrawPolygon(&pen, pts, 3);
        break;
    }
    case Glyph::Next: {
        const float y0 = s * 0.21f;
        const float y1 = s * 0.79f;
        g.FillRectangle(&brush, s * 0.70f, y0, s * 0.11f, y1 - y0);
        PointF pts[] = { PointF(s * 0.21f, s * 0.20f), PointF(s * 0.21f, s * 0.80f),
                         PointF(s * 0.65f, s * 0.50f) };
        g.FillPolygon(&brush, pts, 3);
        g.DrawPolygon(&pen, pts, 3);
        break;
    }
    }

    HICON icon = nullptr;
    if (bitmap.GetHICON(&icon) != Ok)
        return nullptr;
    return icon;
}

void fill_button(THUMBBUTTON& button, UINT id, HICON icon, const wchar_t* tip, bool enabled)
{
    button = {};
    button.dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
    button.iId = id;
    button.hIcon = icon;
    lstrcpynW(button.szTip, tip, ARRAYSIZE(button.szTip));
    button.dwFlags = enabled ? THBF_ENABLED : THBF_DISABLED;
}

} // namespace

TaskbarButtons::TaskbarButtons() = default;

TaskbarButtons::~TaskbarButtons()
{
    shutdown();
}

bool TaskbarButtons::init(HWND owner, COLORREF icon_color, int icon_size_px)
{
    shutdown();
    if (!owner || !IsWindow(owner))
        return false;

    owner_ = owner;
    icon_size_ = std::clamp(icon_size_px, 12, 64);
    icon_color_ = icon_color;
    has_color_ = true;
    rebuild_icons(icon_color);

    if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&taskbar_))) ||
        !taskbar_) {
        taskbar_ = nullptr;
        destroy_active_icons();
        return false;
    }
    if (FAILED(taskbar_->HrInit())) {
        shutdown();
        return false;
    }
    if (!add_buttons()) {
        shutdown();
        return false;
    }
    added_ = true;
    has_last_ = false;
    return true;
}

bool TaskbarButtons::add_buttons()
{
    if (!taskbar_ || !owner_)
        return false;
    THUMBBUTTON buttons[3]{};
    fill_button(buttons[0], kIdPrevious, icon_prev_, L"Previous", false);
    fill_button(buttons[1], kIdPlayPause, icon_play_, L"Play", false);
    fill_button(buttons[2], kIdNext, icon_next_, L"Next", false);
    const HRESULT hr = taskbar_->ThumbBarAddButtons(owner_, 3, buttons);
    return SUCCEEDED(hr);
}

void TaskbarButtons::rebuild_icons(COLORREF color)
{
    HICON prev = create_glyph_icon(Glyph::Previous, color, icon_size_);
    HICON play = create_glyph_icon(Glyph::Play, color, icon_size_);
    HICON pause = create_glyph_icon(Glyph::Pause, color, icon_size_);
    HICON next = create_glyph_icon(Glyph::Next, color, icon_size_);
    if (!prev || !play || !pause || !next) {
        if (prev) DestroyIcon(prev);
        if (play) DestroyIcon(play);
        if (pause) DestroyIcon(pause);
        if (next) DestroyIcon(next);
        return;
    }
    // Keep the previous handles alive while the shell may still reference
    // them after an update; release everything on shutdown().
    if (icon_prev_) retired_icons_.push_back(icon_prev_);
    if (icon_play_) retired_icons_.push_back(icon_play_);
    if (icon_pause_) retired_icons_.push_back(icon_pause_);
    if (icon_next_) retired_icons_.push_back(icon_next_);
    icon_prev_ = prev;
    icon_play_ = play;
    icon_pause_ = pause;
    icon_next_ = next;
    icon_color_ = color;
    has_color_ = true;
}

void TaskbarButtons::destroy_active_icons()
{
    if (icon_prev_) { DestroyIcon(icon_prev_); icon_prev_ = nullptr; }
    if (icon_play_) { DestroyIcon(icon_play_); icon_play_ = nullptr; }
    if (icon_pause_) { DestroyIcon(icon_pause_); icon_pause_ = nullptr; }
    if (icon_next_) { DestroyIcon(icon_next_); icon_next_ = nullptr; }
}

void TaskbarButtons::update(bool has_queue, bool playing, COLORREF icon_color, bool force_icons)
{
    if (!taskbar_ || !owner_ || !added_)
        return;
    if (force_icons || !has_color_ || icon_color != icon_color_) {
        rebuild_icons(icon_color);
    }
    if (!force_icons && has_last_ && has_queue == last_has_queue_ && playing == last_playing_)
        return;
    last_has_queue_ = has_queue;
    last_playing_ = playing;
    has_last_ = true;

    THUMBBUTTON buttons[3]{};
    fill_button(buttons[0], kIdPrevious, icon_prev_, L"Previous", has_queue);
    fill_button(buttons[1], kIdPlayPause, playing ? icon_pause_ : icon_play_,
                playing ? L"Pause" : L"Play", has_queue);
    fill_button(buttons[2], kIdNext, icon_next_, L"Next", has_queue);
    taskbar_->ThumbBarUpdateButtons(owner_, 3, buttons);
}

void TaskbarButtons::shutdown()
{
    if (taskbar_) {
        taskbar_->Release();
        taskbar_ = nullptr;
    }
    destroy_active_icons();
    for (HICON icon : retired_icons_) {
        if (icon)
            DestroyIcon(icon);
    }
    retired_icons_.clear();
    owner_ = nullptr;
    added_ = false;
    has_color_ = false;
    has_last_ = false;
    last_has_queue_ = false;
    last_playing_ = false;
}
