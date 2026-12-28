#include "main_window.h"
#include "main_window_internal.h"
#include "app_icon.h"
#include "platform/util.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "app.h"
#include "app_version.h"

static_assert(kAllColumnsMask == kVisibleColumnsAllowed,
              "Track list allowed column mask must match persisted settings");
static_assert((kExplorerColumnsMask & ~kVisibleColumnsAllowed) == 0,
              "Explorer columns must fit in visible_columns");
static_assert(static_cast<int>(COL_NUMBER) == static_cast<int>(PlaylistSidebar::FCOL_NUMBER) &&
                  static_cast<int>(COL_TITLE) == static_cast<int>(PlaylistSidebar::FCOL_TITLE) &&
                  static_cast<int>(COL_ARTIST) == static_cast<int>(PlaylistSidebar::FCOL_ARTIST) &&
                  static_cast<int>(COL_ALBUM) == static_cast<int>(PlaylistSidebar::FCOL_ALBUM) &&
                  static_cast<int>(COL_DURATION) ==
                      static_cast<int>(PlaylistSidebar::FCOL_DURATION) &&
                  static_cast<int>(COL_FORMAT) == static_cast<int>(PlaylistSidebar::FCOL_FORMAT),
              "Playlist columns must match the shared visible_columns bit order");
static_assert(kPlaylistVisibleColumnsMask == 0x3Fu,
              "Playlist visible-column mask must cover the shared column bits");

const wchar_t* MainWindow::class_name()
{
    return lm_dev_mode() ? L"LightMusic-DEV.MainWindow" : L"LightMusic.MainWindow";
}

std::wstring MainWindow::window_title()
{
    return std::wstring(L"LightMusic v" LIGHTMUSIC_VERSION_WIDE) +
           (lm_dev_mode() ? L" (DEV)" : L"");
}

void MainWindow::create(App* app, HINSTANCE instance)
{
    app_ = app;
    instance_ = instance;
    if (hwnd_ && IsWindow(hwnd_))
        return;

    dpi_ = static_cast<int>(GetDpiForSystem());
    if (dpi_ <= 0)
        dpi_ = 96;

    // Register the class with the themed icons from the start: the Windows 11
    // taskbar snapshots the window/class icon when it creates the taskbar
    // button and does not reliably re-read WM_SETICON afterwards.
    const int class_small_px =
        std::max(16, static_cast<int>(GetSystemMetricsForDpi(SM_CXSMICON, static_cast<UINT>(dpi_))));
    const int class_big_px =
        std::max(32, static_cast<int>(GetSystemMetricsForDpi(SM_CXICON, static_cast<UINT>(dpi_))));
    themed_icon_small_ = create_themed_app_icon(fixed_blue_icon_theme(), class_small_px);
    themed_icon_big_ = create_themed_app_icon(fixed_blue_icon_theme(), class_big_px);
    themed_small_px_ = themed_icon_small_ ? class_small_px : 0;
    themed_big_px_ = themed_icon_big_ ? class_big_px : 0;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    // Full-client invalidation on resize/maximize/restore keeps every custom
    // surface (toolbar, sidebars, list, transport) in sync with the new size.
    wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.hIcon = themed_icon_big_ ? themed_icon_big_ : LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.hIconSm = themed_icon_small_ ? themed_icon_small_
                                    : static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                                    class_small_px, class_small_px, LR_DEFAULTCOLOR));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = class_name();
    RegisterClassExW(&wc);

    recreate_fonts();

    const DWORD style = WS_OVERLAPPEDWINDOW;
    const AppSettings& st = app_->settings();
    sidebar_w_logical_ =
        std::clamp(st.sidebar_width, kSidebarMinLogical, kSidebarMaxLogical);
    playlist_w_logical_ =
        std::clamp(st.playlist_sidebar_width, kPlaylistMinLogical, kPlaylistMaxLogical);
    const bool saved_pos = st.window_x != -32000 && st.window_y != -32000;
    const int caption_h = MulDiv(kCaptionLogicalHeight, dpi_, 96);

    // Custom caption: client area covers the whole window, so the outer size
    // is the desired client size plus the in-client caption strip.
    const int min_w_logical =
        st.player_mode ? kLogicalPlayerMinWidth : kLogicalMinWidth;
    const int min_h_logical =
        st.player_mode ? kLogicalPlayerMinHeight : kLogicalMinHeight;
    const int min_client_w = MulDiv(min_w_logical, dpi_, 96);
    const int min_client_h = MulDiv(min_h_logical, dpi_, 96) + caption_h;

    int outer_w = MulDiv(kLogicalDefaultWidth, dpi_, 96);
    int outer_h = MulDiv(kLogicalDefaultHeight, dpi_, 96) + caption_h;
    if (st.window_w > 0 && st.window_h > 0) {
        outer_w = st.window_w;
        outer_h = st.window_h;
    }
    outer_w = std::max<int>(outer_w, min_client_w);
    outer_h = std::max<int>(outer_h, min_client_h);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    HMONITOR mon = nullptr;
    if (saved_pos) {
        RECT saved{ st.window_x, st.window_y, st.window_x + outer_w, st.window_y + outer_h };
        mon = MonitorFromRect(&saved, MONITOR_DEFAULTTONULL);
    }
    if (mon) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi))
            work = mi.rcWork;
        else
            mon = nullptr;
    }
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    outer_w = std::min(outer_w, std::max<int>(work_w, min_client_w));
    outer_h = std::min(outer_h, std::max<int>(work_h, min_client_h));

    int x = work.left + (work_w - outer_w) / 2;
    int y = work.top + (work_h - outer_h) / 2;
    if (saved_pos && mon) {
        x = std::clamp<int>(st.window_x, work.left, work.right - outer_w);
        y = std::clamp<int>(st.window_y, work.top, work.bottom - outer_h);
    }

    hwnd_ = CreateWindowExW(0, class_name(), window_title().c_str(), style, x, y,
                            outer_w, outer_h, nullptr, nullptr, instance, this);
    if (!hwnd_) {
        destroy_fonts();
        return;
    }

    dpi_ = static_cast<int>(GetDpiForWindow(hwnd_));
    if (dpi_ <= 0)
        dpi_ = 96;
    recreate_fonts();
    DragAcceptFiles(hwnd_, TRUE);
    apply_rounded_corners(hwnd_);
    // Force a non-client recalculation now that the window exists so the
    // custom caption covers the whole outer window from the first frame.
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);

    RECT cr{};
    GetClientRect(hwnd_, &cr);
    client_w_ = cr.right - cr.left;
    client_h_ = cr.bottom - cr.top;
    track_list_.set_dpi(dpi_);
    sidebar_.set_dpi(dpi_);
    playlist_.set_dpi(dpi_);
    transport_.set_dpi(dpi_);
    layout();
    apply_themed_icons(app_->theme());
    init_artwork_ready_callback();
}

void MainWindow::apply_themed_icons(const Theme& theme)
{
    const int toolbar_px = std::max(8, MulDiv(20, dpi_, 96));
    const int small_px = std::max(16, static_cast<int>(GetSystemMetricsForDpi(SM_CXSMICON, static_cast<UINT>(dpi_))));
    const int big_px = std::max(32, static_cast<int>(GetSystemMetricsForDpi(SM_CXICON, static_cast<UINT>(dpi_))));
    // Windows can broadcast both ImmersiveColorSet and DWM colorization for
    // one change. Reuse the toolbar HICON when neither its palette nor its
    // pixel size changed, avoiding duplicate GDI+ rasterization.
    HICON new_toolbar = nullptr;
    if (!app_icon_ || toolbar_icon_px_ != toolbar_px ||
        toolbar_icon_accent_ != theme.accent || toolbar_icon_dark_ != theme.dark) {
        new_toolbar = create_themed_app_icon(theme, toolbar_px);
    }
    // Taskbar/tray use the fixed violet artwork; only the in-app surfaces above
    // the toolbar icon follow the live system accent.
    const Theme external = fixed_blue_icon_theme();
    // The external icons are fixed artwork: regenerating them only matters
    // when the requested size changed (DPI), not on every theme change.
    HICON new_small = nullptr;
    HICON new_big = nullptr;
    if (small_px != themed_small_px_)
        new_small = create_themed_app_icon(external, small_px);
    if (big_px != themed_big_px_)
        new_big = create_themed_app_icon(external, big_px);

    if (hwnd_) {
        if (new_small) {
            SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(new_small));
            SetClassLongPtrW(hwnd_, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(new_small));
        }
        if (new_big) {
            SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(new_big));
            SetClassLongPtrW(hwnd_, GCLP_HICON, reinterpret_cast<LONG_PTR>(new_big));
        }
    }

    if (new_toolbar) {
        if (app_icon_)
            DestroyIcon(app_icon_);
        app_icon_ = new_toolbar;
        toolbar_icon_px_ = toolbar_px;
        toolbar_icon_accent_ = theme.accent;
        toolbar_icon_dark_ = theme.dark;
    } else if (!app_icon_ && instance_) {
        app_icon_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                  toolbar_px, toolbar_px, LR_DEFAULTCOLOR));
    }
    if (new_small) {
        if (themed_icon_small_)
            DestroyIcon(themed_icon_small_);
        themed_icon_small_ = new_small;
        themed_small_px_ = small_px;
    }
    if (new_big) {
        if (themed_icon_big_)
            DestroyIcon(themed_icon_big_);
        themed_icon_big_ = new_big;
        themed_big_px_ = big_px;
    }
}

void MainWindow::destroy()
{
    if (hwnd_ && IsWindow(hwnd_))
        DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    destroy_fonts();
}

void MainWindow::recreate_fonts()
{
    fonts_ = make_ui_fonts(dpi_, app_ ? app_->settings().zoom_percent : kZoomDefaultPercent);
    caption_font_ = make_ui_font(12, 400, L"Segoe UI Variable Text", dpi_);
}

void MainWindow::on_font_scale_changed()
{
    recreate_fonts();
    layout();
    invalidate_all();
    if (hwnd_ && IsWindowVisible(hwnd_))
        UpdateWindow(hwnd_);
}

void MainWindow::destroy_fonts()
{
    fonts_ = UiFonts{};
    caption_font_ = UiFont{};
    if (app_icon_) {
        DestroyIcon(app_icon_);
        app_icon_ = nullptr;
    }
    toolbar_icon_px_ = 0;
    if (themed_icon_small_) {
        DestroyIcon(themed_icon_small_);
        themed_icon_small_ = nullptr;
    }
    if (themed_icon_big_) {
        DestroyIcon(themed_icon_big_);
        themed_icon_big_ = nullptr;
    }
    themed_small_px_ = 0;
    themed_big_px_ = 0;
}

void MainWindow::show(bool maximized)
{
    if (!hwnd_)
        return;
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (IsIconic(hwnd_))
        ShowWindow(hwnd_, SW_RESTORE);
    else
        ShowWindow(hwnd_, maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    UpdateWindow(hwnd_);
    SetForegroundWindow(hwnd_);
}

void MainWindow::hide()
{
    if (hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
        // Hidden in the tray: drop the retained full-window DIB and its
        // DirectWrite target instead of holding them until the next show.
        Canvas::release_thread_cache();
    }
}

bool MainWindow::is_visible() const
{
    return hwnd_ && IsWindowVisible(hwnd_);
}

bool MainWindow::is_foreground_active() const
{
    if (!hwnd_ || !IsWindowVisible(hwnd_) || IsIconic(hwnd_))
        return false;
    const HWND fg = GetForegroundWindow();
    if (!fg)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

RECT MainWindow::window_rect() const
{
    RECT r{};
    if (hwnd_)
        GetWindowRect(hwnd_, &r);
    return r;
}

bool MainWindow::playlist_visible() const
{
    if (!app_)
        return false;
    if (app_->player_mode())
        return true;
    return app_->settings().playlist_sidebar;
}

bool MainWindow::show_empty_action() const
{
    if (!app_ || app_->player_mode())
        return false;
    if (!app_->main_view_error().empty())
        return true;
    if (app_->main_view_loading() || app_->row_count() != 0 || app_->has_roots())
        return false;
    // A saved playlist stays empty on its own terms; never offer "Add Folder" there.
    return app_->explorer_mode() ||
           (app_->view_mode() != ViewMode::SavedPlaylist &&
            app_->view_mode() != ViewMode::Radio &&
            app_->view_mode() != ViewMode::RadioSearch &&
            app_->view_mode() != ViewMode::YouTubePlaylist &&
            app_->view_mode() != ViewMode::YouTubeSearch &&
            app_->view_mode() != ViewMode::Recommended);
}

const std::wstring& MainWindow::search_box_text() const
{
    static const std::wstring empty;
    if (!app_)
        return empty;
    if (app_->youtube_view_active())
        return app_->youtube_query();
    if (app_->radio_view_active())
        return app_->radio_query();
    return app_->filter_text();
}

bool MainWindow::fixed_columns_view() const
{
    return false;
}

void MainWindow::init_artwork_ready_callback()
{
    auto ready = [this]() {
        if (hwnd_)
            PostMessageW(hwnd_, WM_APP_ARTWORK_READY, 0, 0);
    };
    transport_.set_artwork_ready_callback(ready);
    track_list_.set_artwork_ready_callback(ready);
    player_art_.set_on_ready(ready);
    sidebar_.set_artwork_ready_callback(ready);
}
