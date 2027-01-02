#include "main_window.h"
#include "win_foreground.h"
#include "app_icon.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "themed_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include <windowsx.h>

#include "app.h"
#include "app_version.h"
#include "explorer.h"
#include "format.h"
#include "playlist_picker.h"
#include "playlist_prompt.h"
#include "sections.h"
#include "ui_scale.h"
#include "playlist_store.h"
#include "radio_catalog.h"
#include "scan.h"
#include "text_fold.h"

namespace {

// QPC-based timing for drag/resize coalescing. GetTickCount64 has ~15.6 ms
// granularity, which turned a 16 ms throttle into ~31 ms effective steps.
uint64_t qpc_ticks()
{
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return static_cast<uint64_t>(t.QuadPart);
}
uint64_t qpc_ms_ticks(int ms)
{
    static const uint64_t freq = []() {
        LARGE_INTEGER v{};
        QueryPerformanceFrequency(&v);
        return static_cast<uint64_t>(v.QuadPart);
    }();
    return freq * static_cast<uint64_t>(ms) / 1000;
}

// Half-phase of the system caret blink (GetCaretBlinkTime is the full
// on+off period, ~530 ms by default); floored so the 100 ms UI timer can
// still toggle crisply.
ULONGLONG search_caret_interval_ms()
{
    const UINT blink = GetCaretBlinkTime();
    if (blink == 0)
        return 265;
    return std::max<ULONGLONG>(200, blink / 2);
}

constexpr uint64_t kVolumeIndicatorMs = 1200;
constexpr int kMenuNewPlaylist = 100;
constexpr int kMenuNewYouTubePlaylist = 101;
constexpr int kMenuPlaylistBase = 200;
constexpr int kMenuYouTubePlaylistBase = 300;
constexpr int kMaxPlaylistMenuEntries = 700;
constexpr uint32_t kPlaylistVisibleColumnsMask =
    (uint32_t{ 1 } << PlaylistSidebar::FCOL_COUNT) - 1u;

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

int shown_playlist_count(const std::vector<SavedPlaylist>& playlists)
{
    return static_cast<int>(
        std::min(playlists.size(), static_cast<size_t>(kMaxPlaylistMenuEntries)));
}

bool is_add_to_playlist_command(int cmd, const std::vector<SavedPlaylist>& playlists)
{
    return cmd >= kMenuPlaylistBase && cmd < kMenuPlaylistBase + shown_playlist_count(playlists);
}

// Shared "Add to Playlist" submenu used by every track/folder/group menu so the
// wording, ordering and playlist list stay identical across the app.
ThemedMenuSpec make_add_to_playlist_spec(const std::vector<SavedPlaylist>& playlists)
{
    ThemedMenuSpec spec;
    spec.text = L"Add to Playlist";
    spec.searchable = true;
    const int shown = shown_playlist_count(playlists);
    for (int i = 0; i < shown; ++i) {
        ThemedMenuSpec sub;
        sub.text = playlists[static_cast<size_t>(i)].name;
        sub.id = kMenuPlaylistBase + i;
        spec.submenu.push_back(std::move(sub));
    }
    if (shown > 0)
        spec.submenu.push_back(ThemedMenuSpec{ L"", 0, true });
    ThemedMenuSpec new_playlist{ L"New Playlist...", kMenuNewPlaylist };
    new_playlist.keep_with_filter = true;
    spec.submenu.push_back(std::move(new_playlist));
    return spec;
}

// Only the user's own YouTube playlists (plus Liked Songs) are offered in the
// add-to-playlist menus/picker; the shipped curated catalogue stays anchored.
bool youtube_playlist_menu_included(const YouTubePlaylist& playlist)
{
    return playlist.id == kYouTubeLikedPlaylistId ||
           !is_curated_youtube_playlist_id(playlist.id);
}

int shown_youtube_playlist_count(const std::vector<YouTubePlaylist>& playlists)
{
    int count = 0;
    for (const YouTubePlaylist& playlist : playlists) {
        if (youtube_playlist_menu_included(playlist) && count < kMaxPlaylistMenuEntries)
            ++count;
    }
    return count;
}

bool is_add_to_youtube_playlist_command(int cmd,
                                        const std::vector<YouTubePlaylist>& playlists)
{
    return cmd >= kMenuYouTubePlaylistBase &&
           cmd < kMenuYouTubePlaylistBase + shown_youtube_playlist_count(playlists);
}

// Maps a menu command back to the real index in youtube_playlists().
int resolve_youtube_playlist_menu_index(const std::vector<YouTubePlaylist>& playlists, int cmd)
{
    const int pos = cmd - kMenuYouTubePlaylistBase;
    if (pos < 0 || pos >= shown_youtube_playlist_count(playlists))
        return -1;
    int seen = 0;
    for (size_t i = 0; i < playlists.size(); ++i) {
        if (!youtube_playlist_menu_included(playlists[i]))
            continue;
        if (seen == pos)
            return static_cast<int>(i);
        ++seen;
    }
    return -1;
}

ThemedMenuSpec make_add_to_youtube_playlist_spec(
    const std::vector<YouTubePlaylist>& playlists)
{
    ThemedMenuSpec spec;
    spec.text = L"Add to YouTube Playlist";
    spec.searchable = true;
    const int shown = shown_youtube_playlist_count(playlists);
    int seen = 0;
    for (size_t i = 0; i < playlists.size() && seen < shown; ++i) {
        if (!youtube_playlist_menu_included(playlists[i]))
            continue;
        ThemedMenuSpec sub;
        sub.text = playlists[i].title;
        sub.id = kMenuYouTubePlaylistBase + seen;
        spec.submenu.push_back(std::move(sub));
        ++seen;
    }
    if (shown > 0)
        spec.submenu.push_back(ThemedMenuSpec{ L"", 0, true });
    ThemedMenuSpec new_playlist{ L"New Playlist...", kMenuNewYouTubePlaylist };
    new_playlist.keep_with_filter = true;
    spec.submenu.push_back(std::move(new_playlist));
    return spec;
}

// Appends one non-empty spec group to a menu spec list, inserting a single
// separator before it when the menu already has items (never leading,
// trailing or doubled separators).
void append_menu_group(std::vector<ThemedMenuSpec>& specs,
                       std::vector<ThemedMenuSpec> group)
{
    if (group.empty())
        return;
    if (!specs.empty())
        specs.push_back({ L"", 0, true });
    specs.insert(specs.end(), std::make_move_iterator(group.begin()),
                 std::make_move_iterator(group.end()));
}

// Builds a single-level submenu spec (e.g. "Go to ▸", "Share ▸").
ThemedMenuSpec make_submenu_spec(const wchar_t* label,
                                 std::vector<ThemedMenuSpec> items)
{
    ThemedMenuSpec spec;
    spec.text = label;
    spec.submenu = std::move(items);
    return spec;
}

// Interaction state groups reset by MainWindow::reset_interaction_state. Keep
// the per-site differences (drag, capture, list press/marquee) explicit.
constexpr unsigned kResetMouseTracking = 1u << 0;
constexpr unsigned kResetHoverId = 1u << 1;
constexpr unsigned kResetTransportHover = 1u << 2;
constexpr unsigned kResetSidebarRowHover = 1u << 3;
constexpr unsigned kResetPlaylistRowHover = 1u << 4;
constexpr unsigned kResetCrumbAndScrollHot = 1u << 5;
constexpr unsigned kResetPressed = 1u << 6;
constexpr unsigned kResetPressedId = 1u << 7;
constexpr unsigned kResetDrag = 1u << 8;
constexpr unsigned kResetDragMode = 1u << 9;
constexpr unsigned kResetListPress = 1u << 10;
constexpr unsigned kResetReleaseCapture = 1u << 11;
constexpr unsigned kResetListPressFlags = 1u << 12;
constexpr unsigned kResetWidgetHover = 1u << 13;
constexpr unsigned kResetPlaylistHover = 1u << 14;
constexpr unsigned kResetWidgetScrollbars = 1u << 15;
constexpr unsigned kResetSidebarHot = 1u << 16;
constexpr unsigned kResetPlaylistDragVisual = 1u << 17;
constexpr unsigned kResetHoverAll = kResetHoverId | kResetTransportHover |
                                    kResetSidebarRowHover | kResetPlaylistRowHover |
                                    kResetCrumbAndScrollHot;

std::wstring prefixed_dir(const std::wstring& dir)
{
    if (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/'))
        return dir;
    return dir + L"\\";
}

UINT taskbar_created_message()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

} // namespace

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

    const DWORD style = WS_OVERLAPPEDWINDOW;
    const AppSettings& st = app_->settings();
    sidebar_w_logical_ =
        std::clamp(st.sidebar_width, kSidebarMinLogical, kSidebarMaxLogical);
    playlist_w_logical_ =
        std::clamp(st.playlist_sidebar_width, kPlaylistMinLogical, kPlaylistMaxLogical);
    const bool saved_pos = st.window_x != -32000 && st.window_y != -32000;

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    HMONITOR mon = nullptr;
    if (saved_pos) {
        RECT saved{ st.window_x, st.window_y,
                    st.window_x + std::max(1, st.window_w),
                    st.window_y + std::max(1, st.window_h) };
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
    ui_dpi_ = resolve_ui_dpi(dpi_, work_w, work_h, kLogicalDefaultWidth,
                             kLogicalDefaultHeight);
    recreate_fonts();

    // Custom caption: client area covers the whole window, so the outer size
    // is the desired client size plus the in-client caption strip.
    const int caption_h = s(kCaptionLogicalHeight);
    const int min_w_logical =
        st.player_mode ? kLogicalPlayerMinWidth : kLogicalMinWidth;
    const int min_h_logical =
        st.player_mode ? kLogicalPlayerMinHeight : kLogicalMinHeight;
    const int min_client_w = s(min_w_logical);
    const int min_client_h = s(min_h_logical) + caption_h;

    int outer_w = s(kLogicalDefaultWidth);
    int outer_h = s(kLogicalDefaultHeight) + caption_h;
    if (st.window_w > 0 && st.window_h > 0) {
        outer_w = st.window_w;
        outer_h = st.window_h;
    }
    outer_w = std::max<int>(outer_w, min_client_w);
    outer_h = std::max<int>(outer_h, min_client_h);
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

    DragAcceptFiles(hwnd_, TRUE);
    apply_rounded_corners(hwnd_);
    dpi_ = static_cast<int>(GetDpiForWindow(hwnd_));
    if (dpi_ <= 0)
        dpi_ = 96;
    last_monitor_ = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    sync_ui_scale(nullptr, false);
    // Force a non-client recalculation now that the window exists so the
    // custom caption covers the whole outer window from the first frame.
    SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED);
    init_artwork_ready_callback();
}

void MainWindow::apply_themed_icons(const Theme& theme)
{
    const int toolbar_px = std::max(8, MulDiv(20, ui_dpi(), 96));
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

void MainWindow::reassert_window_icon()
{
    if (!hwnd_)
        return;
    if (themed_icon_small_) {
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL,
                     reinterpret_cast<LPARAM>(themed_icon_small_));
        SetClassLongPtrW(hwnd_, GCLP_HICONSM,
                         reinterpret_cast<LONG_PTR>(themed_icon_small_));
    }
    if (themed_icon_big_) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(themed_icon_big_));
        SetClassLongPtrW(hwnd_, GCLP_HICON, reinterpret_cast<LONG_PTR>(themed_icon_big_));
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
    fonts_ = make_ui_fonts(ui_dpi(), app_ ? app_->settings().zoom_percent : kZoomDefaultPercent);
    caption_font_ = make_ui_font(12, 400, L"Segoe UI Variable Text", ui_dpi());
}

void MainWindow::on_font_scale_changed()
{
    recreate_fonts();
    layout();
    invalidate_all();
    if (hwnd_ && IsWindowVisible(hwnd_))
        UpdateWindow(hwnd_);
}

void MainWindow::reload_settings_layout()
{
    if (!app_)
        return;
    const AppSettings& st = app_->settings();
    sidebar_w_logical_ =
        std::clamp(st.sidebar_width, kSidebarMinLogical, kSidebarMaxLogical);
    playlist_w_logical_ =
        std::clamp(st.playlist_sidebar_width, kPlaylistMinLogical, kPlaylistMaxLogical);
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
    lm_startup_mark(L"show: before Invalidate/ShowWindow");
    // Cold start: the window must not be composited until its first frame is
    // painted. Cloak it in DWM while ShowWindow/UpdateWindow synchronously
    // paint the full theme UI, then reveal the already-rendered frame.
    // Reopening an already-visible window skips the cloak to avoid flicker.
    const bool cloaked = !IsWindowVisible(hwnd_) && apply_window_cloak(hwnd_, true);
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (IsIconic(hwnd_))
        ShowWindow(hwnd_, SW_RESTORE);
    else
        ShowWindow(hwnd_, maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    lm_startup_mark(L"show: ShowWindow returned");
    UpdateWindow(hwnd_);
    lm_startup_mark(L"show: UpdateWindow returned");
    if (cloaked)
        apply_window_cloak(hwnd_, false);
    force_window_foreground(hwnd_);
}

void MainWindow::release_transient_caches()
{
    Canvas::release_thread_cache();
    text_release_caches();
    track_list_.release_caches();
    sidebar_.release_caches();
    transport_.release_caches();
    player_art_.clear();
}

void MainWindow::hide()
{
    if (hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
        // Hidden in the tray: drop the retained full-window DIB, DirectWrite
        // scratch target, text caches and decoded thumbnails instead of
        // holding them through a long background session.
        release_transient_caches();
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

void MainWindow::layout()
{
    if (!app_ || client_w_ <= 0 || client_h_ <= 0 || fonts_.button.pixel_size <= 0.0f)
        return;

    const bool player = app_->player_mode();
    const int W = client_w_;
    const int H = client_h_;
    rc_yt_toggle_ = RECT{};
    rc_yt_songs_ = RECT{};
    rc_yt_playlists_ = RECT{};
    rc_options_ = RECT{};
    const int caption_h = s(kCaptionLogicalHeight);
    const int cap_btn_w = s(kCaptionButtonLogicalWidth);
    const int icon_sz = s(kCaptionIconLogical);
    const int icon_left = s(kCaptionIconLeftLogical);
    rc_caption_ = { 0, 0, W, caption_h };
    rc_caption_icon_ = { icon_left, (caption_h - icon_sz) / 2, icon_left + icon_sz,
                         (caption_h + icon_sz) / 2 };
    rc_caption_close_ = { std::max(0, W - cap_btn_w), 0, W, caption_h };
    rc_caption_max_ = { std::max(0, W - 2 * cap_btn_w), 0, std::max(0, W - cap_btn_w),
                        caption_h };
    rc_caption_min_ = { std::max(0, W - 3 * cap_btn_w), 0, std::max(0, W - 2 * cap_btn_w),
                        caption_h };
    // Player / Library switch in the caption, left of minimize with a wide
    // 32 logical px gap so window buttons are hard to hit by mistake.
    const int switch_gap = s(32);
    const int switch_h = s(24);
    const SIZE player_sz = text_measure(fonts_.button, L"Player");
    const SIZE library_sz = text_measure(fonts_.button, L"Library");
    const int switch_w = std::max<int>(player_sz.cx, library_sz.cx) + s(28);
    const int switch_right = std::max(0, static_cast<int>(rc_caption_min_.left) - switch_gap);
    const int switch_left = std::max(s(8), switch_right - switch_w);
    rc_caption_mode_ = { switch_left, (caption_h - switch_h) / 2, switch_right,
                         (caption_h + switch_h) / 2 };
    const int cap_title_left =
        rc_caption_icon_.right + s(kCaptionIconTitleGapLogical);
    // Optional LightAPO chip in the caption bar, left of the Player/Library
    // switch (only when LightAPO is installed; hidden when the caption has
    // no room for it). The chip uses the switch font (fonts_.button). At
    // narrow widths (<= 960 logical px) or when the full label does not fit
    // beside the title, the chip shortens to its EQ state before it can
    // crowd the title or the caption buttons.
    rc_chip_ = RECT{};
    chip_text_.clear();
    {
        const int caption_gap = s(12);
        const int chip_right = static_cast<int>(rc_caption_mode_.left) - caption_gap;
        if (app_->lightapo().installed) {
            const bool narrow = W <= s(960);
            std::wstring full_text = app_->lightapo_chip_text();
            const std::wstring short_text =
                app_->lightapo_chip_active() ? L"EQ On" : L"EQ Off";
            auto chip_desired_w = [this](const std::wstring& text) {
                const SIZE chip_sz = text_measure(fonts_.button, text);
                return std::clamp<int>(static_cast<int>(chip_sz.cx) + s(24), s(48), s(320));
            };
            const int full_w = chip_desired_w(full_text);
            const int short_w = chip_desired_w(short_text);
            const int avail_w = chip_right - cap_title_left - s(12);
            std::wstring chosen;
            int chosen_w = 0;
            if (!narrow && full_w <= avail_w) {
                chosen = full_text;
                chosen_w = full_w;
            } else if (short_w <= avail_w) {
                chosen = short_text;
                chosen_w = short_w;
            }
            if (!chosen.empty()) {
                chip_text_ = chosen;
                rc_chip_ = { chip_right - chosen_w, (caption_h - switch_h) / 2, chip_right,
                             (caption_h + switch_h) / 2 };
            }
        }
    }
    const int caption_controls_left =
        rc_chip_.right > rc_chip_.left ? rc_chip_.left : rc_caption_mode_.left;
    const int cap_title_right = std::max(
        static_cast<int>(cap_title_left),
        std::min(static_cast<int>(rc_caption_min_.left) -
                     s(kCaptionTitleRightGapLogical),
                 caption_controls_left - s(12)));
    rc_caption_title_ = { cap_title_left, 0, std::max(cap_title_left, cap_title_right),
                          caption_h };
    // Player mode has no toolbar contents any more: drop the empty strip so
    // the body starts at the caption (the Options gear then lives in the
    // queue panel's header row, see below).
    rc_toolbar_ = { 0, caption_h, W, caption_h + (player ? 0 : s(56)) };
    rc_transport_ = { 0, H - s(92), W, H };
    const int body_top = rc_toolbar_.bottom;
    const int body_bottom = std::max<int>(body_top, rc_transport_.top);

    rc_now_playing_ = RECT{};
    rc_player_art_ = RECT{};
    rc_player_title_ = RECT{};
    rc_player_meta_ = RECT{};
    rc_player_liked_ = RECT{};
    player_stacked_ = false;

    if (player) {
        rc_sidebar_ = RECT{};
        rc_splitter_ = RECT{};
        rc_pane_ = RECT{};
        rc_pane_header_ = RECT{};
        rc_toggle_ = RECT{};
        rc_toggle_library_ = RECT{};
        rc_toggle_explorer_ = RECT{};
        rc_yt_toggle_ = RECT{};
        rc_yt_songs_ = RECT{};
        rc_yt_playlists_ = RECT{};
        rc_back_ = RECT{};
        rc_forward_ = RECT{};
        rc_header_crumbs_ = RECT{};
        rc_header_count_ = RECT{};
        rc_header_scan_ = RECT{};
        header_count_text_.clear();
        header_scan_text_.clear();
        rc_crumb_ellipsis_ = RECT{};
        rc_header_action1_ = RECT{};
        rc_header_action2_ = RECT{};
        crumbs_.clear();
        rc_empty_action_ = RECT{};
        rc_playlist_splitter_ = RECT{};
        player_stacked_ = W < s(860);
        if (player_stacked_) {
            const int body_h = body_bottom - body_top;
            int strip_h = std::clamp(body_h * 34 / 100, s(104), s(168));
            strip_h = std::min(strip_h, std::max(s(88), body_h - s(80)));
            rc_now_playing_ = { 0, body_top, W, body_top + strip_h };
            rc_playlist_ = { 0, rc_now_playing_.bottom + 1, W, body_bottom };
        } else {
            const int left_w = std::clamp(W * 42 / 100, s(330), s(560));
            rc_now_playing_ = { 0, body_top, left_w, body_bottom };
            rc_playlist_ = { left_w + 1, body_top, W, body_bottom };
        }
    } else {
        const int main_min = s(kMainMinLogical);
        int left_w = std::clamp(s(sidebar_w_logical_), s(kSidebarMinLogical), s(kSidebarMaxLogical));
        int right_w = 0;
        if (playlist_visible()) {
            right_w = std::clamp(s(playlist_w_logical_), s(kPlaylistMinLogical),
                                 s(kPlaylistMaxLogical));
        }
        // Keep the main pane usable: shrink the right playlist first, then the
        // left sidebar, when the window is too narrow for all three.
        int overflow = left_w + right_w + main_min - W;
        if (overflow > 0 && right_w > 0) {
            const int can = std::max(0, right_w - s(kPlaylistMinLogical));
            const int cut = std::min(overflow, can);
            right_w -= cut;
            overflow -= cut;
        }
        if (overflow > 0) {
            const int can = std::max(0, left_w - s(kSidebarMinLogical));
            const int cut = std::min(overflow, can);
            left_w -= cut;
            overflow -= cut;
        }
        if (overflow > 0 && right_w > 0)
            right_w = std::max(0, right_w - overflow);

        rc_sidebar_ = { 0, body_top, left_w, body_bottom };
        rc_splitter_ = { left_w - s(3), body_top, left_w + s(3), body_bottom };
        rc_playlist_ = RECT{};
        rc_playlist_splitter_ = RECT{};
        if (right_w > 0) {
            rc_playlist_ = { W - right_w, body_top, W, body_bottom };
            rc_playlist_splitter_ = { rc_playlist_.left - s(3), body_top, rc_playlist_.left + s(3),
                                      body_bottom };
        }
        rc_pane_ = { left_w, body_top, W - right_w, body_bottom };
        rc_pane_header_ = { rc_pane_.left, rc_pane_.top, rc_pane_.right, rc_pane_.top + s(40) };
    }

    // Toolbar: Full has Add Folder + Rescan on the left and the Player button
    // on the right; Player swaps the left group for a Library back button.
    const int cy = rc_toolbar_.top + s(28);
    const int btn_h = s(32);
    const int btn_top = cy - btn_h / 2;
    rc_btn_add_ = RECT{};
    rc_btn_rescan_ = RECT{};
    rc_search_ = RECT{};
    rc_search_clear_ = RECT{};
    rc_search_go_ = RECT{};
    rc_search_divider_ = RECT{};
    int left_group_right = s(16);
    if (!player) {
        const SIZE add_sz = text_measure(fonts_.button, L"Add Folder");
        rc_btn_add_ = { s(16), btn_top, s(16) + add_sz.cx + s(28), btn_top + btn_h };
        const SIZE rescan_sz = text_measure(fonts_.button, L"Rescan");
        rc_btn_rescan_ = { rc_btn_add_.right + s(8), btn_top,
                           rc_btn_add_.right + s(8) + rescan_sz.cx + s(28), btn_top + btn_h };
        left_group_right = rc_btn_rescan_.right;
    }

    // Options gear (UI §1/§9): never in the caption bar. Library: far right
    // of the toolbar strip (24px square, 16px right margin, centered on the
    // 56px strip); the search field keeps its previous right anchor so it
    // always clears the gear by 20px+. Player: far right of the queue
    // panel header row (computed after the queue panel is laid out, with
    // the header's Clear button shifted left by a 32px reserve).
    if (!player)
        rc_options_ = { W - s(16) - s(24), cy - s(12), W - s(16), cy + s(12) };
    playlist_.set_header_trailing_reserve(player ? s(32) : 0);
    const int gap = s(12);
    const int right_cursor = W - s(16) - s(32) - gap;

    if (!player) {
        const auto scale = [this](int logical) { return s(logical); };
        const int search_gap = s(16);
        const int min_search = s(120);
        // Final search-field placement (all views): fixed length, centered
        // in the free toolbar space between the left button group and the
        // toolbar's right edge. It deliberately does NOT follow the resizable
        // side panes — sidebar drags never move it; only window resizes do.
        const int avail_left = left_group_right + search_gap;
        const int avail_w = std::max(0, right_cursor - avail_left);
        const int want_w = std::min(avail_w, s(560));
        const int search_left = avail_left + std::max(0, (avail_w - want_w) / 2);
        int search_right = search_left + want_w;
        const int action_sz = s(32);
        const int action_gap = s(4);
        const int right_pad = s(4);
        auto place_field_buttons = [&](int field_right) {
            const int go_left = field_right - right_pad - action_sz;
            if (go_left > search_left + s(8)) {
                rc_search_go_ = { go_left, cy - action_sz / 2, field_right - right_pad,
                                  cy + action_sz / 2 };
                rc_search_clear_ = { rc_search_go_.left - action_gap - action_sz,
                                     rc_search_go_.top, rc_search_go_.left - action_gap,
                                     rc_search_go_.bottom };
            } else {
                rc_search_go_ = RECT{};
                rc_search_clear_ = { field_right - right_pad - action_sz, cy - action_sz / 2,
                                     field_right - right_pad, cy + action_sz / 2 };
            }
        };
        if (app_ && app_->youtube_view_active()) {
            const SIZE songs_sz = text_measure(fonts_.body_strong, L"Songs");
            const SIZE playlists_sz = text_measure(fonts_.body_strong, L"Playlists");
            const int tog_h =
                segmented_control_height(scale, std::max<int>(songs_sz.cy, playlists_sz.cy));
            // Songs/Playlists selector inside the search field at the left,
            // separated from the text by one 1px divider with 12px spacing
            // on each side. Outside fallback when the field is too narrow.
            const int yt_w = std::max<int>(songs_sz.cx, playlists_sz.cx) + s(12) + s(22) + s(8);
            const int tog_left_in = search_left + s(10);
            const int tog_right_in = tog_left_in + yt_w;
            const int divider_left = tog_right_in + s(12);
            const int divider_w = std::max(1, s(1));
            const int text_left = divider_left + divider_w + s(12);
            const int go_left_min = search_right - right_pad - action_sz;
            const int clear_left_min = go_left_min - action_gap - action_sz;
            if (text_left + min_search <= clear_left_min - s(8)) {
                rc_yt_toggle_ = { tog_left_in, cy - tog_h / 2, tog_right_in,
                                  cy - tog_h / 2 + tog_h };
                rc_search_divider_ = { divider_left, cy - s(10), divider_left + divider_w,
                                       cy + s(10) };
            } else if (search_right - yt_w - search_gap - search_left >= min_search) {
                rc_yt_toggle_ = { search_right - yt_w, cy - tog_h / 2, search_right,
                                  cy - tog_h / 2 + tog_h };
                search_right = rc_yt_toggle_.left - search_gap;
            }
        }
        if (search_right - search_left < min_search)
            search_right = std::min(W - s(16), search_left + min_search);
        rc_search_ = { search_left, btn_top, std::max(search_left + s(80), search_right),
                       btn_top + btn_h };
        place_field_buttons(rc_search_.right);
    }

    track_list_.set_fonts(fonts_);
    playlist_.set_fonts(fonts_);
    sidebar_.set_font_scale(ui_font_scale_from_fonts(fonts_, ui_dpi()));
    sidebar_.set_bounds(rc_sidebar_);
    playlist_.set_full_mode(player);
    // Playlist columns share the first six visible_columns bits (same order
    // in TrackListColumn and PlaylistSidebar::FullColumn).
    if (app_) {
        uint32_t queue_mask =
            app_->settings().visible_columns & kPlaylistVisibleColumnsMask;
        // Format makes no sense for YouTube tracks: hide the column
        // while the loaded queue is all YouTube.
        queue_all_youtube_ = false;
        if (app_->queue_count() > 0) {
            queue_all_youtube_ = true;
            for (size_t i = 0; i < app_->queue_count(); ++i) {
                const Track* qt = app_->queue_track(i);
                if (!qt || !is_youtube_track_path(qt->path)) {
                    queue_all_youtube_ = false;
                    break;
                }
            }
        }
        if (queue_all_youtube_) {
            // Format and the (repeating) playlist-title Album column
            // both make no sense for all-YouTube queues.
            queue_mask &= ~(1u << PlaylistSidebar::FCOL_FORMAT);
            queue_mask &= ~(1u << PlaylistSidebar::FCOL_ALBUM);
        }
        playlist_.set_columns_mask(queue_mask);
    }
    playlist_.set_column_widths(app_->settings().playlist_column_widths);
    playlist_.set_header_action(
        app_->view_mode() == ViewMode::YouTubePlaylist && app_->youtube_preview_active()
            ? L"Save Playlist"
            : L"");
    playlist_.set_bounds(rc_playlist_);
    if (player && rc_playlist_.right > rc_playlist_.left) {
        const int qh = playlist_.header_height();
        const int top = rc_playlist_.top + std::max(0, (qh - s(24)) / 2);
        rc_options_ = { rc_playlist_.right - s(16) - s(24), top,
                        rc_playlist_.right - s(16), top + s(24) };
    }
    if (app_) {
        playlist_.set_queue_title(app_->queue_header_title());
        playlist_.sync_rows(*app_, app_->queue_revision());
    }
    if (app_)
        playlist_.set_sort_state(app_->playlist_sort_column(), app_->playlist_sort_descending());
    if (!player) {
        layout_pane_header();
        const bool radio_view = app_->view_mode() == ViewMode::Radio ||
                                app_->view_mode() == ViewMode::RadioSearch;
        const bool youtube_playlist_view = app_->view_mode() == ViewMode::YouTubePlaylist;
        const bool recommended_view = app_->view_mode() == ViewMode::Recommended;
        const bool youtube_search_view = app_->view_mode() == ViewMode::YouTubeSearch;
        const bool youtube_song_search = youtube_search_view && app_->youtube_search_songs();
        const bool youtube_playlist_search = youtube_search_view && !app_->youtube_search_songs();
        const bool youtube_list_view = youtube_playlist_view || recommended_view;
        track_list_.set_list_mode(app_->view_mode() == ViewMode::SmartList ||
                                  app_->view_mode() == ViewMode::CollectionList);
        track_list_.set_explorer_mode(app_->explorer_mode() && !radio_view);
        {
            bool folders_only = false;
            if (app_->explorer_mode()) {
                const std::vector<ExplorerEntry>& entries = app_->explorer_entries();
                folders_only = !entries.empty();
                for (const ExplorerEntry& entry : entries) {
                    if (!entry.is_folder) {
                        folders_only = false;
                        break;
                    }
                }
            }
            track_list_.set_explorer_folders_only(folders_only);
        }
        track_list_.set_radio_mode(radio_view);
        track_list_.set_youtube_mode(
            youtube_list_view ? 1 : (youtube_playlist_search ? 2 : (youtube_song_search ? 3 : 0)));
        {
            // The Playlist column only earns its place in mixed lists
            // (Liked Songs with at least one row carrying playlist data);
            // inside one playlist and in song search it just repeats.
            bool hide_playlist_col = false;
            if (youtube_song_search) {
                hide_playlist_col = true;
            } else if (youtube_playlist_view) {
                const int active = app_->active_youtube_playlist();
                const bool liked =
                    active >= 0 &&
                    static_cast<size_t>(active) < app_->youtube_playlists().size() &&
                    app_->youtube_playlists()[static_cast<size_t>(active)].id ==
                        kYouTubeLikedPlaylistId;
                bool any_data = false;
                if (liked) {
                    const size_t n = app_->row_count();
                    for (size_t i = 0; i < n; ++i) {
                        const Track* t = app_->visible_track(static_cast<int>(i));
                        if (t && !t->album.empty()) {
                            any_data = true;
                            break;
                        }
                    }
                }
                hide_playlist_col = !(liked && any_data);
            }
            track_list_.set_hide_playlist_column(hide_playlist_col);
        }
        if (radio_view)
            track_list_.set_visible_columns(app_->settings().radio_visible_columns);
        else if (youtube_list_view)
            track_list_.set_visible_columns(app_->settings().youtube_visible_columns);
        else if (youtube_song_search)
            track_list_.set_visible_columns(app_->settings().youtube_song_search_visible_columns);
        else if (youtube_playlist_search)
            track_list_.set_visible_columns(app_->settings().youtube_search_visible_columns);
        else
            track_list_.set_visible_columns(app_->settings().visible_columns);
        if (radio_view)
            track_list_.set_column_widths(app_->settings().radio_column_widths);
        else if (youtube_list_view)
            track_list_.set_column_widths(app_->settings().youtube_column_widths);
        else if (youtube_song_search)
            track_list_.set_column_widths(app_->settings().youtube_song_search_column_widths);
        else if (youtube_playlist_search)
            track_list_.set_column_widths(app_->settings().youtube_search_column_widths);
        else
            track_list_.set_column_widths(app_->explorer_mode()
                                              ? app_->settings().explorer_column_widths
                                              : app_->settings().library_column_widths);
        track_list_.set_sections(current_track_sections(), app_->row_count());
        sync_track_list_autoplay();
        track_list_.set_bounds(RECT{ rc_pane_.left, rc_pane_header_.bottom, rc_pane_.right,
                                     rc_pane_.bottom });
        rc_empty_action_ = track_list_.empty_action_rect();
    } else {
        track_list_.set_bounds(RECT{});
        rc_empty_action_ = RECT{};
    }
    if (player)
        layout_player_pane();
    transport_.set_live(app_->transport_state().live);
    transport_.set_player_mode(player);
    transport_.set_bounds(rc_transport_);
}

void MainWindow::sync_track_list_autoplay()
{
    if (!app_) {
        track_list_.set_autoplay_section(false, false, false, std::wstring(), 0, 0);
        return;
    }
    const bool visible = app_->main_autoplay_section_visible();
    const bool enabled = app_->autoplay_enabled();
    const bool collapsed = app_->autoplay_collapsed();
    std::wstring subtitle;
    if (!enabled) {
        subtitle = L"Autoplay is off";
    } else {
        const std::wstring seed = app_->autoplay_seed_title();
        subtitle = seed.empty() ? L"Plays when your queue ends" : L"Based on " + seed;
    }
    const size_t count = visible && enabled ? app_->autoplay_row_count() : 0;
    track_list_.set_autoplay_section(visible, enabled, collapsed, subtitle, count,
                                     app_->row_count());
}

void MainWindow::layout_player_pane()
{
    rc_player_art_ = RECT{};
    rc_player_title_ = RECT{};
    rc_player_meta_ = RECT{};
    rc_player_liked_ = RECT{};
    if (!app_ || rc_now_playing_.right <= rc_now_playing_.left ||
        rc_now_playing_.bottom <= rc_now_playing_.top) {
        return;
    }
    const RECT pane = rc_now_playing_;
    const int pane_w = static_cast<int>(pane.right - pane.left);
    const int pane_h = static_cast<int>(pane.bottom - pane.top);
    // The liked chip only exists for a current track (empty Player hides it).
    const bool has_track = app_->transport_state().has_track;
    if (player_stacked_) {
        const int pad = s(16);
        const int art = std::clamp(std::min(pane_h - 2 * pad, s(104)), s(48), s(104));
        const int art_left = pane.left + s(24);
        const int art_top = pane.top + (pane_h - art) / 2;
        rc_player_art_ = { art_left, art_top, art_left + art, art_top + art };
        const int text_left = rc_player_art_.right + s(16);
        int text_right = pane.right - s(24);
        const int liked_w = s(190);
        const int liked_h = s(30);
        if (has_track && text_right - text_left >= liked_w + s(220)) {
            rc_player_liked_ = { text_right - liked_w, pane.top + (pane_h - liked_h) / 2,
                                 text_right, pane.top + (pane_h + liked_h) / 2 };
            text_right = rc_player_liked_.left - s(16);
        }
        const int text_h = s(70);
        const int y0 = pane.top + std::max(s(4), (pane_h - text_h) / 2);
        rc_player_title_ = RECT{ text_left, y0, text_right, y0 + s(28) };
        const int meta_bottom =
            std::max<int>(y0 + s(42), static_cast<int>(pane.bottom) - s(6));
        rc_player_meta_ = RECT{ text_left, y0 + s(26), text_right, meta_bottom };
        if (has_track && rc_player_liked_.right <= rc_player_liked_.left) {
            const int chip_top = rc_player_meta_.bottom - s(30);
            if (chip_top >= rc_player_meta_.top + s(28) &&
                text_right - text_left >= s(150)) {
                rc_player_liked_ = { text_left, chip_top, text_left + liked_w, chip_top + liked_h };
            }
        }
        return;
    }

    const int pad_x = s(28);
    const int pad_top = s(18);
    const int text_h = s(132);
    const int art_gap = s(18);
    const int avail_w = std::max(s(80), pane_w - 2 * pad_x);
    const int avail_h = std::max(s(80), pane_h - 2 * pad_top - text_h - art_gap);
    const int art = std::clamp(std::min(s(360), std::min(avail_w, avail_h)), s(80), s(360));
    const int group_h = art + art_gap + text_h;
    const int top = pane.top + std::max(pad_top, (pane_h - group_h) / 2);
    const int art_left = pane.left + (pane_w - art) / 2;
    rc_player_art_ = { art_left, top, art_left + art, top + art };
    const int text_top = rc_player_art_.bottom + art_gap;
    // Title/artist/origin/liked align with the cover's left edge and
    // share its width as the maximum (long text ellipsizes).
    const int text_left = rc_player_art_.left;
    const int text_right = rc_player_art_.right;
    rc_player_title_ = { text_left, text_top, text_right, text_top + s(38) };
    rc_player_meta_ = { text_left, text_top + s(40), text_right, text_top + s(98) };
    if (has_track) {
        rc_player_liked_ = { text_left, text_top + s(100),
                             std::min(text_right, text_left + s(190)), text_top + s(130) };
    }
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

void MainWindow::ensure_mode_min_size()
{
    if (!app_ || !hwnd_ || IsIconic(hwnd_) || IsZoomed(hwnd_))
        return;
    RECT rc{};
    GetWindowRect(hwnd_, &rc);
    const int min_w_logical =
        app_->player_mode() ? kLogicalPlayerMinWidth : kLogicalMinWidth;
    const int min_h_logical =
        app_->player_mode() ? kLogicalPlayerMinHeight : kLogicalMinHeight;
    RECT min_outer{ 0, 0, s(min_w_logical), s(min_h_logical) };
    AdjustWindowRectExForDpi(&min_outer, WS_OVERLAPPEDWINDOW, FALSE, 0, static_cast<UINT>(dpi_));
    const int min_w = min_outer.right - min_outer.left;
    const int min_h = min_outer.bottom - min_outer.top;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w >= min_w && h >= min_h)
        return;

    w = std::max(w, min_w);
    h = std::max(h, min_h);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    const HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    if (mon && GetMonitorInfoW(mon, &mi))
        work = mi.rcWork;
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    w = std::min(w, work_w);
    h = std::min(h, work_h);
    int x = rc.left;
    int y = rc.top;
    x = std::clamp<int>(x, work.left, std::max<int>(work.left, work.right - w));
    y = std::clamp<int>(y, work.top, std::max<int>(work.top, work.bottom - h));
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void MainWindow::on_player_mode_changed()
{
    if (!app_ || !hwnd_)
        return;
    set_search_focus(false);
    reset_interaction_state(kResetListPress | kResetHoverId | kResetPressedId |
                            kResetPlaylistRowHover | kResetPlaylistHover);
    playlist_active_ = app_->player_mode();
    if (playlist_active_)
        reset_interaction_state(kResetSidebarRowHover);
    ensure_mode_min_size();
    RECT cr{};
    GetClientRect(hwnd_, &cr);
    client_w_ = cr.right - cr.left;
    client_h_ = cr.bottom - cr.top;
    layout();
    playlist_.clamp(app_->queue_count(), false);
    sync_sidebar();
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (IsWindowVisible(hwnd_))
        UpdateWindow(hwnd_);
}

std::vector<TrackListSection> MainWindow::current_track_sections() const
{
    std::vector<TrackListSection> sections;
    if (!app_)
        return sections;
    // Radio group view: one folder-like header naming the group over its
    // stations ("Argentina" over all Argentine radios).
    if (app_->view_mode() == ViewMode::Radio && app_->radio_group_view()) {
        if (app_->row_count() > 1) {
            TrackListSection out;
            out.row_start = 0;
            out.label = app_->radio_view_group_name();
            sections.push_back(std::move(out));
        }
        return sections;
    }
    if (app_->explorer_mode() || app_->view_mode() != ViewMode::Folder)
        return sections;
    const size_t count = app_->row_count();
    if (count <= 1)
        return sections;

    // Cache keyed by the App view revision (bumped on every visible rebuild)
    // plus row count and library roots. Rebuilding sections iterates every
    // row with per-row allocations, and layout() calls this on every
    // splitter-drag/resize step; with a long list that dominated the step.
    {
        const std::hash<std::wstring> hash_str;
        uint64_t stamp = 1469598103934665603ULL;
        auto mix = [](uint64_t h, uint64_t v) {
            h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            return h;
        };
        stamp = mix(stamp, count);
        stamp = mix(stamp, app_->view_revision());
        for (const std::wstring& root : app_->settings().library_roots)
            stamp = mix(stamp, hash_str(root));
        if (sections_cache_valid_ && stamp == sections_cache_stamp_)
            return sections_cache_;
        sections_cache_stamp_ = stamp;
        sections_cache_valid_ = true;
    }
    const SmartViewOptions options{ &app_->settings().library_roots, true };
    std::wstring last_key;
    bool has_last = false;
    for (size_t row = 0; row < count; ++row) {
        const Track* track = app_->visible_track(static_cast<int>(row));
        if (!track)
            continue;
        TrackSection section = track_section_for_track(*track, options);
        // Folder view sections are folders: show the folder leaf so section
        // headers match the filesystem grouping even when tags differ.
        const std::wstring folder = parent_folder_path(track->path);
        if (!folder.empty()) {
            const std::wstring leaf = path_display_name(folder);
            if (!leaf.empty())
                section.label = leaf;
        }
        if (has_last && section.key == last_key)
            continue;
        last_key = section.key;
        has_last = true;
        TrackListSection out;
        out.row_start = static_cast<int>(row);
        out.label = section.label;
        sections.push_back(std::move(out));
    }
    sections_cache_ = sections;
    return sections;
}

void MainWindow::layout_pane_header()
{
    crumbs_.clear();
    rc_back_ = RECT{};
    rc_forward_ = RECT{};
    rc_header_crumbs_ = RECT{};
    rc_header_count_ = RECT{};
    rc_header_scan_ = RECT{};
    header_count_text_.clear();
    header_scan_text_.clear();
    rc_crumb_ellipsis_ = RECT{};
    if (!app_)
        return;

    const int top = rc_pane_header_.top;
    const int bottom = rc_pane_header_.bottom;
    const int cy = (top + bottom) / 2;

    // Segmented Library | Explorer toggle, right aligned in the pane header
    // for local library views only.
    const ViewMode header_mode = app_->view_mode();
    const bool local_view = header_mode != ViewMode::Radio &&
                            header_mode != ViewMode::RadioSearch &&
                            header_mode != ViewMode::YouTubePlaylist &&
                            header_mode != ViewMode::YouTubeSearch &&
                            header_mode != ViewMode::Recommended;
    if (local_view) {
        const auto scale = [this](int logical) { return s(logical); };
        const SIZE lib_sz = text_measure(fonts_.button, L"Library");
        const SIZE exp_sz = text_measure(fonts_.button, L"Explorer");
        const int tog_h = s(26); // view-switch pill: 26px, 12px label
        int lib_w = segmented_control_width(scale, lib_sz.cx, 64);
        int exp_w = segmented_control_width(scale, exp_sz.cx, 72);
        const int tog_right = rc_pane_header_.right - s(16);
        rc_toggle_ = { tog_right - (lib_w + exp_w), cy - tog_h / 2, tog_right,
                       cy - tog_h / 2 + tog_h };
        rc_toggle_library_ = { rc_toggle_.left, rc_toggle_.top, rc_toggle_.left + lib_w,
                               rc_toggle_.bottom };
        rc_toggle_explorer_ = { rc_toggle_library_.right, rc_toggle_.top, rc_toggle_.right,
                                rc_toggle_.bottom };
    } else {
        rc_toggle_ = RECT{};
        rc_toggle_library_ = RECT{};
        rc_toggle_explorer_ = RECT{};
    }
    layout_header_actions();

    // Breadcrumb trail: Explorer segments in Explorer mode, otherwise the
    // active view's navigation path. Back/forward buttons (history)
    // always sit left of the crumbs, greyed at the stack ends.
    const bool explorer = app_->explorer_mode();
    const std::vector<std::wstring> segments = app_->breadcrumb_segments();
    rc_back_ = { rc_pane_header_.left + s(16), cy - s(14),
                 rc_pane_header_.left + s(16) + s(28), cy + s(14) };
    rc_forward_ = { rc_back_.right + s(4), cy - s(14), rc_back_.right + s(4) + s(28),
                    cy + s(14) };
    int crumb_start = rc_forward_.right + s(8);
    int header_right = rc_pane_header_.right - s(16);
    if (rc_toggle_.right > rc_toggle_.left)
        header_right = std::min(header_right, static_cast<int>(rc_toggle_.left));
    if (rc_header_action1_.right > rc_header_action1_.left)
        header_right = std::min(header_right, static_cast<int>(rc_header_action1_.left));
    if (rc_header_action2_.right > rc_header_action2_.left)
        header_right = std::min(header_right, static_cast<int>(rc_header_action2_.left));
    if (rc_header_refresh_.right > rc_header_refresh_.left)
        header_right = std::min(header_right, static_cast<int>(rc_header_refresh_.left));
    int crumb_limit = header_right - s(12);

    // Optional scanning/searching indicator and item count, reserved to the
    // right of the breadcrumb when there is room for a readable path.
    const std::pair<std::wstring, std::wstring> meta_texts = pane_header_meta_texts();
    const std::wstring& count_text = meta_texts.first;
    const std::wstring& scan_text = meta_texts.second;
    // Stored verbatim (even when dropped for width) so paint can detect a
    // stale header by comparing against pane_header_meta_texts().
    header_count_text_ = count_text;
    header_scan_text_ = scan_text;
    const int count_w =
        count_text.empty() ? 0 : static_cast<int>(text_measure(fonts_.subtitle, count_text).cx);
    const int scan_w =
        scan_text.empty() ? 0 : static_cast<int>(text_measure(fonts_.small_strong, scan_text).cx);
    const int meta_gap = s(12);
    const int meta_full = count_w + (scan_w > 0 ? scan_w + meta_gap : 0);
    const int avail_all = crumb_limit - crumb_start;
    int reserved = 0;
    bool show_count = false;
    bool show_scan = false;
    if (meta_full > 0 && avail_all - meta_full >= s(120)) {
        reserved = meta_full;
        show_count = count_w > 0;
        show_scan = scan_w > 0;
    } else if (count_w > 0 && avail_all - count_w >= s(120)) {
        reserved = count_w;
        show_count = true;
    } else if (!explorer && scan_w > 0 && avail_all - scan_w >= s(120)) {
        // Keep the scanning/searching indicator when the count text does
        // not fit next to a readable breadcrumb.
        reserved = scan_w;
        show_scan = true;
    }
    int meta_left = crumb_limit - reserved;
    if (show_scan) {
        rc_header_scan_ = { meta_left, top, meta_left + scan_w, bottom };
        header_scan_text_ = scan_text;
        meta_left += scan_w + meta_gap;
    }
    if (show_count) {
        rc_header_count_ = { meta_left, top, meta_left + count_w, bottom };
        header_count_text_ = count_text;
        meta_left += count_w;
    }
    if (reserved > 0)
        crumb_limit -= reserved + meta_gap;
    const int crumb_right = std::max(crumb_start, crumb_limit);
    rc_header_crumbs_ = { crumb_start, top, crumb_right, bottom };
    const size_t n = segments.size();
    if (n == 0)
        return; // top-level root list: static "Music Folders" label
    const int avail = rc_header_crumbs_.right - rc_header_crumbs_.left;
    if (avail <= s(24))
        return;

    const int seg_pad = s(12);
    const int sep_w = s(14);
    std::vector<int> widths(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const bool current = i + 1 == n;
        const UiFont& font = current ? fonts_.body_strong : fonts_.body;
        widths[i] = std::max<int>(s(24), static_cast<int>(text_measure(font, segments[i]).cx) + seg_pad);
    }

    long long total = 0;
    for (size_t i = 0; i < n; ++i)
        total += widths[i];
    if (n > 1)
        total += static_cast<long long>(sep_w) * static_cast<long long>(n - 1);

    size_t first_shown = 0;
    bool with_ellipsis = false;
    const int ell_w = s(18);
    if (total > avail) {
        with_ellipsis = true;
        const int budget = std::max<int>(s(24), avail - ell_w);
        long long used = 0;
        size_t first = n;
        for (size_t i = n; i-- > 0;) {
            const long long add = widths[i] + (first < n ? sep_w : 0);
            if (used + add <= budget) {
                used += add;
                first = i;
            } else {
                break;
            }
        }
        if (first == n) {
            first = n - 1;
            widths[first] = budget;
        }
        first_shown = first;
        if (with_ellipsis) {
            rc_crumb_ellipsis_ = { rc_header_crumbs_.left, cy - s(12),
                                   rc_header_crumbs_.left + ell_w - s(4), cy + s(12) };
        }
    }

    int x = rc_header_crumbs_.left + (with_ellipsis ? ell_w : 0);
    const int pill_top = cy - s(12);
    const int pill_bottom = cy + s(12);
    for (size_t i = first_shown; i < n; ++i) {
        if (i > first_shown)
            x += sep_w;
        const int remaining = static_cast<int>(rc_header_crumbs_.right - x);
        if (remaining <= 0)
            break;
        const int w = std::min(widths[i], remaining);
        CrumbRect crumb;
        crumb.index = i;
        crumb.text = segments[i];
        crumb.current = i + 1 == n;
        crumb.rect = { x, pill_top, x + w, pill_bottom };
        crumbs_.push_back(std::move(crumb));
        x += w;
    }
}

SidebarSelection MainWindow::current_sidebar_selection() const
{
    SidebarSelection sel;
    if (!app_)
        return sel;
    if (app_->view_mode() == ViewMode::YouTubeSearch) {
        const int idx = app_->active_last_search_index();
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = app_->youtube_search_songs() ? 0 : 1;
            sel.last_index = static_cast<size_t>(idx);
            return sel;
        }
        sel.kind = SidebarSelection::YouTubeSearch;
        return sel;
    }

    if (app_->explorer_mode()) {
        if (app_->explorer_root().empty()) {
            sel.kind = SidebarSelection::None;
            return sel;
        }
        const std::vector<std::wstring>& roots = app_->settings().library_roots;
        int root = -1;
        for (size_t i = 0; i < roots.size() && i < sidebar_.root_count(); ++i) {
            if (path_equals(roots[i], app_->explorer_root()) ||
                path_equals(sidebar_.root_path(i), app_->explorer_root())) {
                root = static_cast<int>(i);
                break;
            }
        }
        if (root >= 0) {
            const std::wstring& folder = app_->explorer_folder();
            for (size_t c = 0; c < sidebar_.child_count(static_cast<size_t>(root)); ++c) {
                const std::wstring& child_path = sidebar_.child_path(static_cast<size_t>(root), c);
                if (path_equals(child_path, folder) || path_is_within_folder(folder, child_path)) {
                    sel.kind = SidebarSelection::Child;
                    sel.root = static_cast<size_t>(root);
                    sel.child = c;
                    return sel;
                }
            }
            sel.kind = SidebarSelection::Root;
            sel.root = static_cast<size_t>(root);
            return sel;
        }
        sel.kind = SidebarSelection::None;
        return sel;
    }
    if (app_->view_mode() == ViewMode::SmartList) {
        sel.kind = SidebarSelection::SmartList;
        sel.smart_kind = app_->smart_view_kind();
        return sel;
    }
    if (view_mode_is_smart(app_->view_mode())) {
        sel.kind = SidebarSelection::SmartGroup;
        sel.smart_kind = app_->smart_view_kind();
        sel.smart_name = app_->smart_view_name();
        sel.smart_artist = app_->smart_view_artist();
        return sel;
    }
    if (app_->view_mode() == ViewMode::RadioSearch) {
        const int idx = app_->active_last_search_index();
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = 2;
            sel.last_index = static_cast<size_t>(idx);
            return sel;
        }
        sel.kind = SidebarSelection::RadioSearch;
        return sel;
    }
    if (app_->view_mode() == ViewMode::Radio) {
        if (app_->radio_user_view()) {
            sel.kind = SidebarSelection::RadioUser;
        } else if (active_radio_station_ >= 0) {
            sel.kind = SidebarSelection::RadioDefault;
            sel.root = static_cast<size_t>(active_radio_station_);
        } else {
            // Catalog opened without picking a station row: no row stands in.
            sel.kind = SidebarSelection::None;
        }
        return sel;
    }
    if (app_->view_mode() == ViewMode::YouTubePlaylist) {
        if (app_->youtube_preview_active()) {
            sel.kind = SidebarSelection::None;
            return sel;
        }
        const int index = app_->active_youtube_playlist();
        if (index >= 0) {
            sel.kind = SidebarSelection::YouTubePlaylist;
            sel.youtube = static_cast<size_t>(index);
            return sel;
        }
    }
    if (app_->view_mode() == ViewMode::SavedPlaylist) {
        const int index = app_->active_saved_playlist();
        if (index >= 0 && static_cast<size_t>(index) < app_->saved_playlists().size()) {
            sel.kind = SidebarSelection::Playlist;
            sel.playlist = static_cast<size_t>(index);
            return sel;
        }
    }
    if (app_->view_mode() == ViewMode::Folder) {
        const int root = static_cast<int>(app_->folder_root_id());
        if (root >= 0 && root < static_cast<int>(sidebar_.root_count())) {
            const std::wstring prefix = app_->folder_prefix();
            for (size_t c = 0; c < sidebar_.child_count(static_cast<size_t>(root)); ++c) {
                // Folded containment, like the Explorer branch above: sidebar
                // children are only IMMEDIATE subfolders, so a nested folder
                // view (root\A\B via Open Folder) must resolve to its
                // immediate ancestor child, not fall back to Root. Exact
                // wstring equality also missed case/slash variants.
                const std::wstring child = sidebar_.child_path(static_cast<size_t>(root), c);
                if (path_is_within_folder(prefix, child)) {
                    sel.kind = SidebarSelection::Child;
                    sel.root = static_cast<size_t>(root);
                    sel.child = c;
                    return sel;
                }
            }
            sel.kind = SidebarSelection::Root;
            sel.root = static_cast<size_t>(root);
            return sel;
        }
    }
    sel.kind = SidebarSelection::AllTracks;
    return sel;
}

SidebarSelection MainWindow::current_playing_source() const
{
    SidebarSelection sel;
    sel.kind = SidebarSelection::None;
    if (!app_ || app_->player_state() == PlayerState::Stopped)
        return sel;
    if (app_->radio_active()) {
        const Track* radio = app_->current_radio_track();
        if (radio) {
            const std::wstring key = path_fold_key(radio->path);
            for (const UserRadio& item : app_->settings().user_radios) {
                if (path_fold_key(item.url) == key) {
                    sel.kind = SidebarSelection::RadioUser;
                    return sel;
                }
            }
            if (!app_->is_default_radio_url(radio->path)) {
                for (const Track& hit : app_->radio_search_tracks()) {
                    if (path_fold_key(hit.path) == key) {
                        const SidebarSelection origin = app_->queue_origin_selection();
                        if (origin.kind == SidebarSelection::LastSearch &&
                            origin.last_source == 2)
                            return origin;
                        sel.kind = SidebarSelection::RadioSearch;
                        return sel;
                    }
                }
            }
        }
        sel.kind = SidebarSelection::RadioDefault;
        if (radio) {
            const int station = app_->radio_default_index_for_url(radio->path);
            if (station >= 0)
                sel.root = static_cast<size_t>(station);
        }
        return sel;
    }
    const int qi = app_->queue_current_index();
    const Track* current = qi >= 0 ? app_->queue_track(static_cast<size_t>(qi)) : nullptr;
    if (!current)
        return sel;
    if (is_youtube_track_path(current->path)) {
        const SidebarSelection origin = app_->queue_origin_selection();
        if (origin.kind == SidebarSelection::LastSearch &&
            (origin.last_source == 0 || origin.last_source == 1))
            return origin;
        if (origin.kind == SidebarSelection::YouTubePlaylist ||
            origin.kind == SidebarSelection::YouTubeSearch)
            return origin;
        const std::wstring video = youtube_video_id_from_path(current->path);
        const std::vector<YouTubePlaylist>& lists = app_->youtube_playlists();
        for (size_t i = 0; i < lists.size(); ++i) {
            for (const YouTubeEntry& entry : lists[i].entries) {
                if (entry.id == video) {
                    sel.kind = SidebarSelection::YouTubePlaylist;
                    sel.youtube = i;
                    return sel;
                }
            }
        }
        if (app_->youtube_preview_active()) {
            for (const YouTubeEntry& entry : app_->youtube_preview_playlist().entries) {
                if (entry.id == video) {
                    sel.kind = SidebarSelection::YouTubeSearch;
                    return sel;
                }
            }
        }
        return sel;
    }
    if (current->root_id >= 0) {
        const size_t root = static_cast<size_t>(current->root_id);
        if (root < app_->settings().library_roots.size() && root < sidebar_.root_count()) {
            for (size_t child = 0; child < sidebar_.child_count(root); ++child) {
                if (path_is_within_folder(current->path, sidebar_.child_path(root, child)) ||
                    path_equals(current->path, sidebar_.child_path(root, child))) {
                    sel.kind = SidebarSelection::Child;
                    sel.root = root;
                    sel.child = child;
                    return sel;
                }
            }
            sel.kind = SidebarSelection::Root;
            sel.root = root;
            return sel;
        }
    }
    return sel;
}

void MainWindow::sync_sidebar()
{
    if (!app_)
        return;
    // Tab follows the concrete view kind (collection lists included):
    // a YouTube breadcrumb jump to a FavGroups/FavGroupPlaylists list must
    // keep the YouTube tab, not fall back to Local.
    const TabViewMemory snap = app_->snapshot_current_view();
    const int wanted_idx = tab_index_for_kind(snap.kind, snap.collection_kind);
    if (!has_last_sidebar_tab_ || wanted_idx != last_sidebar_tab_) {
        has_last_sidebar_tab_ = true;
        last_sidebar_tab_ = wanted_idx;
        const SidebarTab wanted = static_cast<SidebarTab>(wanted_idx);
        if (sidebar_.tab() != wanted) {
            sidebar_playlist_anchor_valid_ = false;
            sidebar_folder_anchor_path_.clear();
        }
        sidebar_.set_tab(wanted);
    }
    sidebar_.set_roots(app_->settings().library_roots);
    sidebar_.set_counts(app_->library_count());
    std::vector<std::wstring> names;
    std::vector<size_t> counts;
    std::vector<std::wstring> art_paths;
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    names.reserve(playlists.size());
    counts.reserve(playlists.size());
    art_paths.reserve(playlists.size());
    int liked_local_index = -1;
    for (const SavedPlaylist& playlist : playlists) {
        if (liked_local_index < 0 && text_fold_equals(playlist.name, kLikedSongsName))
            liked_local_index = static_cast<int>(names.size());
        names.push_back(playlist.name);
        counts.push_back(playlist.tracks.size());
        art_paths.push_back(playlist.tracks.empty() ? std::wstring()
                                                    : playlist.tracks.front().path);
    }
    sidebar_.set_playlists(names, counts, art_paths, liked_local_index);
    {
        std::vector<std::wstring> radio_names;
        std::vector<std::wstring> radio_formats;
        const std::vector<Track>& defaults = app_->radio_default_tracks();
        radio_names.reserve(defaults.size());
        radio_formats.reserve(defaults.size());
        for (const Track& track : defaults) {
            radio_names.push_back(track.title);
            radio_formats.push_back(track.format_ext);
        }
        // Catalog subgroups in display order: countries first
        // (Argentina, USA, Germany, Netherlands, Russia, England), then
        // the genre categories. Starts are flat indices into defaults
        // (the catalog order App built the tracks from).
        std::vector<std::wstring> group_names;
        std::vector<size_t> group_starts;
        std::vector<size_t> group_counts;
        const RadioCatalogSidebarOrder order = radio_catalog_sidebar_order();
        const int country_count = static_cast<int>(order.country_count);
        {
            const std::vector<RadioCategory>& catalog = radio_catalog();
            std::vector<size_t> starts(catalog.size(), 0);
            size_t flat = 0;
            for (size_t i = 0; i < catalog.size(); ++i) {
                starts[i] = flat;
                flat += catalog[i].stations.size();
            }
            for (const size_t i : order.indices) {
                if (i >= catalog.size())
                    continue;
                group_names.push_back(catalog[i].name);
                group_starts.push_back(starts[i]);
                group_counts.push_back(catalog[i].stations.size());
            }
        }
        sidebar_.set_radio_counts(app_->radio_default_count(), app_->radio_user_count(),
                                  radio_names, radio_formats, group_names,
                                  group_starts, group_counts, country_count);
    }
    {
        const std::vector<YouTubePlaylist>& youtube = app_->youtube_playlists();
        std::vector<std::wstring> yt_names;
        std::vector<size_t> yt_counts;
        std::vector<std::wstring> yt_art_paths;
        yt_names.reserve(youtube.size());
        yt_counts.reserve(youtube.size());
        yt_art_paths.reserve(youtube.size());
        int liked_yt_index = -1;
        int home_yt_index = -1;
        int hidden_yt_index = -1;
        std::vector<int> mtv_yt_indices;
        std::vector<int> tatw_yt_indices;
        std::vector<int> numetal_yt_indices;
        std::vector<int> pop_yt_indices;
        std::vector<int> dnb_yt_indices;
        std::vector<int> liquid_yt_indices;
        for (const YouTubePlaylist& playlist : youtube) {
            if (liked_yt_index < 0 && playlist.id == kYouTubeLikedPlaylistId)
                liked_yt_index = static_cast<int>(yt_names.size());
            if (home_yt_index < 0 && playlist.id == kYouTubeHomePlaylistId)
                home_yt_index = static_cast<int>(yt_names.size());
            if (hidden_yt_index < 0 && playlist.id == kYouTubeLegacyFavsPlaylistId)
                hidden_yt_index = static_cast<int>(yt_names.size());
            if (is_default_youtube_playlist_id(playlist.id))
                mtv_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_tatw_playlist_id(playlist.id))
                tatw_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_numetal_playlist_id(playlist.id))
                numetal_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_pop_playlist_id(playlist.id))
                pop_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_dnb_playlist_id(playlist.id))
                dnb_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_liquid_playlist_id(playlist.id))
                liquid_yt_indices.push_back(static_cast<int>(yt_names.size()));
            yt_names.push_back(playlist.title);
            yt_counts.push_back(playlist.entries.size());
            if (playlist.id.rfind(L"OLAK", 0) == 0) {
                yt_art_paths.push_back(youtube_playlist_thumb_path(playlist.id));
            } else if (!playlist.entries.empty()) {
                yt_art_paths.push_back(youtube_track_path(playlist.entries.front().id));
            } else {
                yt_art_paths.push_back(std::wstring());
            }
        }
        sidebar_.set_youtube_playlists(yt_names, yt_counts, yt_art_paths,
                                       liked_yt_index, mtv_yt_indices,
                                       tatw_yt_indices, numetal_yt_indices,
                                       pop_yt_indices, dnb_yt_indices, liquid_yt_indices,
                                       hidden_yt_index, home_yt_index);
    }
    {
        // RECENT shows merged newest-first entries (labels resolved
        // here; sidebar rows keep source+index into the stored lists).
        auto to_entries = [this](const std::vector<RecentSearchItem>& items) {
            std::vector<SidebarRecentEntry> out;
            out.reserve(items.size());
            for (const RecentSearchItem& item : items) {
                SidebarRecentEntry entry;
                entry.source = item.source;
                entry.index = item.index;
                entry.label = app_->last_search_label(item.source, item.index);
                out.push_back(std::move(entry));
            }
            return out;
        };
        sidebar_.set_recent_searches(
            to_entries(merge_recent_searches(app_->last_youtube_song_searches(), 0,
                                             app_->last_youtube_playlist_searches(), 1, 5)),
            to_entries(merge_recent_searches(app_->last_radio_searches(), 2, {}, 2, 5)));
    }
    // The playlist Shift-range anchor is index-based (in this class); a
    // replaced list makes it point at a different playlist — invalidate it
    // here, where the sidebar already clears the multi-selection itself.
    const int lists_changed = sidebar_.consume_playlist_lists_changed();
    if (sidebar_playlist_anchor_valid_ &&
        (((lists_changed & 1) != 0 && !sidebar_playlist_anchor_youtube_) ||
         ((lists_changed & 2) != 0 && sidebar_playlist_anchor_youtube_))) {
        sidebar_playlist_anchor_valid_ = false;
    }
    sidebar_.set_selection(current_sidebar_selection());
    if (sidebar_.set_playing_source(current_playing_source()) && hwnd_ &&
        rc_sidebar_.right > rc_sidebar_.left) {
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
    }
    // Persistent "playing from" marker follows the loaded queue's
    // origin collection, independent of the current selection.
    sidebar_.set_queue_origin(app_->queue_origin_selection(),
                              app_->has_queue_origin() && app_->queue_count() > 0);
}

// ---------------------------------------------------------------------------
// Selection helpers
// ---------------------------------------------------------------------------

void MainWindow::capture_selection_paths()
{
    selected_paths_.clear();
    focus_path_.clear();
    if (!app_)
        return;
    for (int row : track_list_.selected_rows()) {
        const std::wstring path = app_->visible_path(row);
        if (!path.empty())
            selected_paths_.push_back(path);
    }
    const int focus = track_list_.focus_row();
    if (focus >= 0)
        focus_path_ = app_->visible_path(focus);
}

std::vector<Track> MainWindow::selected_visible_tracks() const
{
    std::vector<Track> out;
    if (!app_)
        return out;
    for (int row : track_list_.selected_rows()) {
        const Track* track = app_->visible_track(row);
        if (track)
            out.push_back(*track);
    }
    return out;
}

void MainWindow::cancel_list_press()
{
    if (!list_pressed_ && !marquee_active_ && !track_list_.marquee_active())
        return;
    // A cancelled press keeps whatever selection it already applied (e.g. a
    // partial marquee); snapshot its paths so a later by-path restore does
    // not resurrect the pre-drag selection instead.
    if (marquee_active_ || track_list_.marquee_active())
        capture_selection_paths();
    list_pressed_ = false;
    marquee_active_ = false;
    track_list_.set_marquee(false, RECT{});
}

void MainWindow::begin_list_press(POINT pt, int row)
{
    list_pressed_ = true;
    marquee_active_ = false;
    list_press_row_ = row;
    list_press_pt_ = pt;
    press_ctrl_ = key_down(VK_CONTROL);
    press_shift_ = key_down(VK_SHIFT);
    pre_drag_rows_ = track_list_.selected_rows();
    SetCapture(hwnd_);
}

RECT MainWindow::marquee_rect_for(POINT pt, const RECT& rows) const
{
    const int x1 = std::clamp(list_press_pt_.x, rows.left, rows.right);
    const int y1 = std::clamp(list_press_pt_.y, rows.top, rows.bottom);
    const int x2 = std::clamp(pt.x, rows.left, rows.right);
    const int y2 = std::clamp(pt.y, rows.top, rows.bottom);
    return RECT{ std::min(x1, x2), std::min(y1, y2), std::max(x1, x2), std::max(y1, y2) };
}

void MainWindow::update_marquee(POINT pt)
{
    if (!app_)
        return;
    const size_t count = app_->row_count();
    if (count == 0)
        return;
    RECT rows = track_list_.rows_content_rect();
    if (rows.bottom <= rows.top || rows.right <= rows.left)
        return;

    // Auto-scroll when dragging near the top/bottom edge of the rows area.
    const int edge = s(10);
    if (pt.x >= rows.left && pt.x < rows.right) {
        if (pt.y < rows.top + edge) {
            const int before = track_list_.scroll_row();
            track_list_.scroll_rows(-1, count);
            if (track_list_.scroll_row() != before)
                rows = track_list_.rows_content_rect();
        } else if (pt.y >= rows.bottom - edge) {
            const int before = track_list_.scroll_row();
            track_list_.scroll_rows(1, count);
            if (track_list_.scroll_row() != before)
                rows = track_list_.rows_content_rect();
        }
    }

    const RECT m = marquee_rect_for(pt, rows);
    track_list_.set_marquee(true, m);

    std::vector<int> sel;
    if (press_ctrl_)
        sel = pre_drag_rows_;

    const int y_first = std::clamp(m.top, rows.top, std::max(rows.top, rows.bottom - 1));
    const int y_last =
        std::clamp(std::max(m.top, m.bottom - 1), rows.top, std::max(rows.top, rows.bottom - 1));
    // row_at_y returns -1 over section headers; that is a sentinel, not
    // row 0. Resolve each edge to the nearest data row inside the rect
    // (first at-or-below the top edge, last at-or-above the bottom edge);
    // clamping -1 to 0 selected from the first row when crossing a header.
    int r_first = -1;
    for (int y = y_first; y < rows.bottom && r_first < 0; ++y)
        r_first = track_list_.row_at_y(y);
    int r_last = -1;
    for (int y = y_last; y >= rows.top && r_last < 0; --y)
        r_last = track_list_.row_at_y(y);
    if (r_first >= 0 && r_last >= 0) {
        if (r_first > r_last)
            std::swap(r_first, r_last);
        r_first = std::max(0, r_first);
        r_last = std::min(static_cast<int>(count) - 1, r_last);
        for (int r = r_first; r <= r_last; ++r)
            sel.push_back(r);
    }
    std::sort(sel.begin(), sel.end());
    sel.erase(std::unique(sel.begin(), sel.end()), sel.end());

    int focus = list_press_row_;
    if (focus < 0 || focus >= static_cast<int>(count)) {
        focus = sel.empty() ? -1 : sel.front();
    }
    int anchor = list_press_row_;
    if (anchor < 0 || anchor >= static_cast<int>(count))
        anchor = focus;
    track_list_.set_selection(sel, focus, anchor, count);
    // Keep the by-path snapshot in sync with the live marquee selection so
    // a concurrent sort/rescan restores THIS selection, not the pre-drag one.
    capture_selection_paths();
    refresh_header_actions();
    invalidate_list();
}

void MainWindow::finish_list_press(POINT pt)
{
    if (!list_pressed_)
        return;
    const bool was_marquee = marquee_active_;
    // Finalize with the release point (mouse-move coalescing can skip the
    // last row entered before the button goes up) — same fix as folders.
    if (was_marquee)
        update_marquee(pt);
    const bool ctrl = press_ctrl_;
    const bool shift = press_shift_;
    const int row = list_press_row_;
    list_pressed_ = false;
    marquee_active_ = false;
    if (GetCapture() == hwnd_)
        ReleaseCapture();
    track_list_.set_marquee(false, RECT{});

    if (!was_marquee && app_) {
        const size_t count = app_->row_count();
        if (count == 0) {
            track_list_.clear_selection();
        } else if (row < 0) {
            if (!ctrl)
                track_list_.clear_selection();
        } else if (shift) {
            int anchor = track_list_.anchor_row();
            if (anchor < 0)
                anchor = track_list_.focus_row();
            if (anchor < 0)
                anchor = row;
            track_list_.select_range(anchor, row, ctrl, count);
        } else if (ctrl) {
            track_list_.toggle_row(row, count);
        } else {
            track_list_.select_single(row, count, false);
        }
        if ((app_->view_mode() == ViewMode::SmartList ||
             app_->view_mode() == ViewMode::CollectionList) &&
            row >= 0 && !ctrl && !shift) {
            // List rows: a plain click opens the entry in main.
            app_->activate_list_row(static_cast<size_t>(row));
            return;
        }
    }
    capture_selection_paths();
    refresh_header_actions();
    invalidate_list();
}

bool MainWindow::go_history(int direction)
{
    if (!app_ || history_.empty() || history_index_ < 0)
        return false;
    // Save the outgoing entry's scroll/selection first.
    {
        TabUiMemory& ui = history_[static_cast<size_t>(history_index_)].ui;
        ui.first_row = track_list_.scroll_row();
        ui.selected = track_list_.selected_rows();
        ui.focus = track_list_.focus_row();
        ui.anchor = track_list_.anchor_row();
    }
    int target = history_index_ + direction;
    while (target >= 0 && target < static_cast<int>(history_.size())) {
        const TabViewMemory view = history_[static_cast<size_t>(target)].view;
        history_suppressed_ = true;
        const bool restored = app_->restore_view_snapshot(view);
        history_suppressed_ = false;
        if (restored) {
            history_index_ = target;
            const TabUiMemory& ui = history_[static_cast<size_t>(target)].ui;
            const size_t count = app_->row_count();
            if (ui.first_row >= 0)
                track_list_.set_scroll_row(ui.first_row, count);
            if (!ui.selected.empty()) {
                const int focus = ui.focus >= 0 ? ui.focus : ui.selected.front();
                const int anchor = ui.anchor >= 0 ? ui.anchor : focus;
                track_list_.set_selection(ui.selected, focus, anchor, count);
                capture_selection_paths();
            }
            return true;
        }
        // View no longer exists: skip it and keep going that way.
        history_.erase(history_.begin() + target);
        if (target < history_index_)
            --history_index_;
        if (direction < 0)
            --target;
    }
    return false;
}

void MainWindow::on_view_changed(bool keep_selection_by_path, bool reset_scroll)
{
    if (!app_)
        return;
    if (!history_suppressed_) {
        // Save the outgoing view's list UI state, then push the new
        // view when it differs from the current history entry.
        if (history_index_ >= 0 &&
            history_index_ < static_cast<int>(history_.size())) {
            TabUiMemory& ui = history_[static_cast<size_t>(history_index_)].ui;
            ui.first_row = track_list_.scroll_row();
            ui.selected = track_list_.selected_rows();
            ui.focus = track_list_.focus_row();
            ui.anchor = track_list_.anchor_row();
        }
        const TabViewMemory now = app_->snapshot_current_view();
        if (history_.empty() || history_index_ < 0 ||
            !tab_view_equal(history_[static_cast<size_t>(history_index_)].view, now)) {
            history_.resize(static_cast<size_t>(history_index_ + 1));
            history_.push_back({ now, TabUiMemory{} });
            history_index_ = static_cast<int>(history_.size()) - 1;
            if (history_.size() > 100) {
                history_.erase(history_.begin());
                --history_index_;
            }
        }
    }
    layout();
    cancel_list_press();
    const size_t count = app_->row_count();

    if (keep_selection_by_path && !selected_paths_.empty()) {
        std::vector<int> rows;
        int focus = -1;
        for (const std::wstring& path : selected_paths_) {
            const int row = app_->find_visible_row_by_path(path);
            if (row >= 0)
                rows.push_back(row);
            if (!focus_path_.empty() && path == focus_path_)
                focus = row;
        }
        std::sort(rows.begin(), rows.end());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        track_list_.clamp(count, reset_scroll);
        if (rows.empty()) {
            track_list_.clear_selection();
            selected_paths_.clear();
            focus_path_.clear();
        } else {
            if (focus < 0)
                focus = rows.front();
            track_list_.set_selection(rows, focus, focus, count);
            track_list_.scroll_to_show(focus, count);
            capture_selection_paths();
        }
    } else if (reset_scroll) {
        track_list_.set_hover(-1);
        hover_row_ = -1;
        hover_header_col_ = -1;
        track_list_.clear_selection();
        selected_paths_.clear();
        focus_path_.clear();
        track_list_.clamp(count, true);
    } else {
        track_list_.clamp(count, false);
        // Selection survives this refresh in place; re-snapshot its paths so
        // a later by-path restore cannot resurrect the previous view's rows.
        capture_selection_paths();
    }
    sync_sidebar();
    if (reset_scroll)
        sidebar_.ensure_visible();
    refresh_header_actions();
    painted_current_row_ = app_->current_row();
    painted_playing_ = app_->player_state() == PlayerState::Playing;
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::on_queue_changed()
{
    if (!app_)
        return;
    layout();
    track_list_.clamp(app_->row_count(), false);

    // Keep the playlist selection on the same track when rows shift.
    std::wstring keep;
    if (playlist_.selected() >= 0) {
        if (const Track* t = app_->queue_track(static_cast<size_t>(playlist_.selected())))
            keep = t->path;
    }
    const size_t qcount = app_->queue_count();
    playlist_.clamp(qcount, false);
    if (!keep.empty()) {
        for (size_t i = 0; i < qcount; ++i) {
            const Track* t = app_->queue_track(i);
            if (t && t->path == keep) {
                playlist_.set_selected(static_cast<int>(i), qcount, false);
                break;
            }
        }
    }
    if (app_->player_mode() && playlist_visible())
        playlist_active_ = true;
    else if (!playlist_visible())
        playlist_active_ = false;
    sync_sidebar();
    painted_current_row_ = app_->current_row();
    painted_playing_ = app_->player_state() == PlayerState::Playing;
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::reveal_playlist_track(int queue_row)
{
    if (!app_ || queue_row < 0)
        return;
    playlist_.reveal_queue_row(queue_row, app_->queue_count());
    invalidate_playlist();
}

void MainWindow::reveal_youtube_favs_path(int playlist_index)
{
    if (!app_ || playlist_index < 0 ||
        playlist_index >= static_cast<int>(app_->youtube_playlists().size()))
        return;
    const std::wstring& id =
        app_->youtube_playlists()[static_cast<size_t>(playlist_index)].id;
    int group = -1;
    if (is_default_youtube_playlist_id(id))
        group = 0;
    else if (is_tatw_playlist_id(id))
        group = 1;
    else if (is_numetal_playlist_id(id))
        group = 2;
    else if (is_pop_playlist_id(id))
        group = 3;
    else if (is_dnb_playlist_id(id))
        group = 4;
    else if (is_liquid_playlist_id(id))
        group = 5;
    if (group < 0)
        return;
    sidebar_.expand_youtube_favs_group(group);
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::reveal_radio_favs()
{
    sidebar_.expand_radio_favs();
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::reveal_queue_origin()
{
    if (!app_)
        return;
    const SidebarSelection sel = app_->queue_origin_selection();
    switch (sel.kind) {
    case SidebarSelection::Playlist:
        if (!sidebar_.is_section_expanded(SidebarSection::Playlists))
            sidebar_.toggle_section(SidebarSection::Playlists);
        break;
    case SidebarSelection::YouTubePlaylist: {
        const int idx = static_cast<int>(sel.youtube);
        const std::wstring& id =
            idx >= 0 && static_cast<size_t>(idx) < app_->youtube_playlists().size()
                ? app_->youtube_playlists()[static_cast<size_t>(idx)].id
                : std::wstring();
        const bool in_favs = is_default_youtube_playlist_id(id) ||
                             is_tatw_playlist_id(id) || is_numetal_playlist_id(id) ||
                             is_pop_playlist_id(id) || is_dnb_playlist_id(id) ||
                             is_liquid_playlist_id(id);
        if (in_favs)
            reveal_youtube_favs_path(idx);
        else if (!sidebar_.is_section_expanded(SidebarSection::MyYouTube))
            sidebar_.toggle_section(SidebarSection::MyYouTube);
        break;
    }
    case SidebarSelection::RadioDefault:
        if (!app_->radio_view_group_name().empty())
            sidebar_.expand_radio_group(app_->radio_view_group_name());
        else
            reveal_radio_favs();
        break;
    case SidebarSelection::Root:
    case SidebarSelection::Child:
        if (!sidebar_.is_section_expanded(SidebarSection::Folders))
            sidebar_.toggle_section(SidebarSection::Folders);
        sidebar_.set_expanded(sel.root, true);
        break;
    default:
        break;
    }
    sidebar_.ensure_visible();
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

bool MainWindow::go_to_playing_origin()
{
    if (!app_ || !app_->can_go_to_playing_origin())
        return false;
    if (app_->player_mode())
        app_->set_player_mode(false);
    if (!app_->queue_origin_view_is_current() && !app_->restore_queue_origin_view())
        return false;
    reveal_queue_origin();
    // F5c: mark the origin row in the sidebar (when the origin has one) and
    // center it in the sidebar viewport; skip gracefully for transient
    // origins without a sidebar row (search query, preview without saving).
    const SidebarSelection view_sel = current_sidebar_selection();
    sidebar_.set_selection(view_sel);
    bool sidebar_marked = sidebar_.center_selected_row();
    if (!sidebar_marked) {
        const SidebarSelection origin_sel = app_->queue_origin_selection();
        sidebar_.set_selection(origin_sel);
        sidebar_marked = sidebar_.center_selected_row();
        if (!sidebar_marked)
            sidebar_.set_selection(view_sel);
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
    const Track* current = app_->radio_active() ? app_->current_radio_track()
                                                : app_->current_playback_track();
    if (current) {
        layout();
        int row = app_->find_visible_row_by_path(current->path);
        if (row < 0 && !app_->radio_active() &&
            app_->current_belongs_to_recommendations()) {
            // Promoting an autoplay recommendation moves it out of the
            // origin collection: show it in the main list together with
            // the following recommendations.
            app_->open_recommended_view();
            layout();
            row = app_->find_visible_row_by_path(current->path);
        }
        const size_t count = app_->row_count();
        if (row >= 0) {
            track_list_.set_selection({ row }, row, row, count);
            track_list_.scroll_to_show(row, count);
            capture_selection_paths();
        }
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void MainWindow::reveal_radio_group(const std::wstring& category_id)
{
    for (const RadioCategory& category : radio_catalog()) {
        if (category.id == category_id) {
            sidebar_.expand_radio_group(category.name);
            break;
        }
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::sync_timer_interval()
{
    if (!hwnd_ || !app_)
        return;
    const bool foreground = is_foreground_active();
    const bool playing = app_->player_state() == PlayerState::Playing;
    const bool scanning = app_->scanning();
    int desired = 1000;
    if (playing || scanning)
        desired = foreground ? 100 : 250;
    if (volume_indicator_until_ms_ != 0)
        desired = 100;
    if (autoplay_flash_until_ms_ != 0)
        desired = 100;
    if (upnext_click_deadline_ms_ != 0)
        desired = 100;
    if (tooltip_has_target_ || tooltip_visible_)
        desired = 100;
    if (desired != timer_interval_ms_) {
        timer_interval_ms_ = desired;
        SetTimer(hwnd_, 1, static_cast<UINT>(desired), nullptr);
    }
}

void MainWindow::on_playback_changed()
{
    if (!app_ || !hwnd_)
        return;
    sync_timer_interval();
    sync_sidebar();
    transport_.set_live(app_->transport_state().live);
    invalidate_transport();
    if (app_->player_mode()) {
        InvalidateRect(hwnd_, &rc_now_playing_, FALSE);
    } else if (app_->view_mode() != ViewMode::Radio &&
               app_->view_mode() != ViewMode::RadioSearch && !app_->explorer_mode()) {
        const int cur = app_->current_row();
        const bool playing = app_->player_state() == PlayerState::Playing;
        if (cur != painted_current_row_ || playing != painted_playing_) {
            for (int row : { painted_current_row_, cur }) {
                if (row < 0)
                    continue;
                const RECT rr = track_list_.row_rect(row);
                InvalidateRect(hwnd_, &rr, FALSE);
            }
            painted_current_row_ = cur;
            painted_playing_ = playing;
        }
    } else {
        invalidate_list();
    }
    if (app_->main_autoplay_section_visible())
        invalidate_list();
    if (playlist_visible())
        invalidate_playlist();
}

void MainWindow::on_roots_changed()
{
    if (!app_ || !hwnd_)
        return;
    sidebar_.set_roots(app_->settings().library_roots);
    if (app_->youtube_view_active() || app_->radio_view_active()) {
        // A library change (Add Folder / remove root / rescan) must never reset
        // scroll or selection while the user is in the YouTube or Radio tab;
        // only refresh the sidebar counts/roots and the scanning indicator.
        layout();
        sync_sidebar();
        refresh_header_actions();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // Local views (including All Tracks / playlists / folders) keep their
    // scroll and path-based selection across a background rescan/Add Folder.
    on_view_changed(true, false);
}

void MainWindow::rewrite_history_playlist_key(const std::wstring& old_name,
                                              const std::wstring& new_name)
{
    for (HistoryEntry& entry : history_) {
        TabViewMemory& view = entry.view;
        if (view.kind == TabViewKind::SavedPlaylist && !view.playlist_key.empty() &&
            text_fold_equals(view.playlist_key, old_name))
            view.playlist_key = new_name;
    }
}

void MainWindow::on_saved_playlists_changed()
{
    if (!app_ || !hwnd_)
        return;
    layout();
    sync_sidebar();
    sidebar_.ensure_visible();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::sidebar_playlist_protected(bool youtube, size_t index) const
{
    if (!app_)
        return true;
    if (youtube) {
        if (index >= app_->youtube_playlists().size())
            return true;
        const std::wstring& id = app_->youtube_playlists()[index].id;
        return id == kYouTubeLikedPlaylistId || id == kYouTubeHomePlaylistId;
    }
    if (index >= app_->saved_playlists().size())
        return true;
    return text_fold_equals(app_->saved_playlists()[index].name, kLikedSongsName);
}

void MainWindow::clear_sidebar_playlist_selection()
{
    const bool had =
        !sidebar_.playlist_multi_selection(false).empty() ||
        !sidebar_.playlist_multi_selection(true).empty();
    if (sidebar_playlist_anchor_valid_)
        sidebar_playlist_anchor_valid_ = false;
    sidebar_.set_playlist_multi_selection(false, {});
    sidebar_.set_playlist_multi_selection(true, {});
    if (had && hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

std::wstring MainWindow::sidebar_folder_path(const SidebarHit& hit) const
{
    if (hit.kind == SidebarHit::Child)
        return sidebar_.child_path(hit.root, hit.child);
    if (hit.kind == SidebarHit::Root)
        return sidebar_.root_path(hit.root);
    return std::wstring();
}

void MainWindow::clear_sidebar_folder_selection()
{
    sidebar_folder_anchor_path_.clear();
    if (sidebar_.folder_multi_selection().empty())
        return;
    sidebar_.set_folder_multi_selection({});
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

std::vector<std::wstring> MainWindow::sidebar_folder_seed() const
{
    if (!sidebar_.folder_multi_selection().empty())
        return sidebar_.folder_multi_selection();
    // Seed from the REAL open folder path, not the sidebar derivation: when
    // the root is collapsed/unloaded the derivation falls back to Root,
    // which would seed the whole root instead of the folder actually open.
    if (app_) {
        std::wstring view_path;
        if (app_->explorer_mode())
            view_path = app_->explorer_folder();
        else if (app_->view_mode() == ViewMode::Folder)
            view_path = app_->folder_prefix();
        while (!view_path.empty() &&
               (view_path.back() == L'\\' || view_path.back() == L'/'))
            view_path.pop_back();
        if (!view_path.empty())
            return { view_path };
    }
    const SidebarSelection sel = current_sidebar_selection();
    if (sel.kind == SidebarSelection::Root && sel.root < sidebar_.root_count())
        return { sidebar_.root_path(sel.root) };
    if (sel.kind == SidebarSelection::Child && sel.root < sidebar_.root_count() &&
        sel.child < sidebar_.child_count(sel.root))
        return { sidebar_.child_path(sel.root, sel.child) };
    return {};
}

void MainWindow::toggle_sidebar_folder(const std::wstring& path)
{
    std::vector<std::wstring> selection = sidebar_folder_seed();
    bool present = false;
    for (const std::wstring& kept : selection) {
        if (path_equals(kept, path)) {
            present = true;
            break;
        }
    }
    if (present) {
        selection.erase(std::remove_if(selection.begin(), selection.end(),
                                       [&path](const std::wstring& kept) {
                                           return path_equals(kept, path);
                                       }),
                        selection.end());
    } else {
        selection.push_back(path);
    }
    sidebar_.set_folder_multi_selection(selection);
    sidebar_folder_anchor_path_ = path;
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::select_sidebar_folder_range(const std::wstring& anchor,
                                             const std::wstring& target, bool additive,
                                             const std::vector<std::wstring>& base)
{
    const std::vector<std::wstring> ordered = sidebar_.folder_paths_in_order();
    int lo = -1;
    int hi = -1;
    for (int i = 0; i < static_cast<int>(ordered.size()); ++i) {
        if (path_equals(ordered[static_cast<size_t>(i)], anchor) ||
            path_equals(ordered[static_cast<size_t>(i)], target)) {
            if (lo < 0)
                lo = i;
            hi = i;
        }
    }
    if (lo < 0 || hi < lo)
        return;
    std::vector<std::wstring> selection = additive ? base : std::vector<std::wstring>();
    for (int i = lo; i <= hi; ++i)
        selection.push_back(ordered[static_cast<size_t>(i)]);
    sidebar_.set_folder_multi_selection(selection);
    sidebar_folder_anchor_path_ = anchor;
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

std::vector<std::wstring> MainWindow::selected_sidebar_folder_paths() const
{
    const std::vector<std::wstring>& stored = sidebar_.folder_multi_selection();
    std::vector<std::wstring> out;
    // Tree order first (what the user sees), then any stored paths whose
    // row is currently collapsed/hidden.
    for (const std::wstring& path : sidebar_.folder_paths_in_order()) {
        if (sidebar_.is_folder_multi_selected(path))
            out.push_back(path);
    }
    for (const std::wstring& path : stored) {
        bool listed = false;
        for (const std::wstring& kept : out) {
            if (path_equals(kept, path)) {
                listed = true;
                break;
            }
        }
        if (!listed)
            out.push_back(path);
    }
    return out;
}

std::vector<Track> MainWindow::tracks_for_sidebar_folders(
    const std::vector<std::wstring>& folders) const
{
    std::vector<Track> out;
    if (!app_)
        return out;
    std::vector<std::wstring> seen;
    for (const std::wstring& folder : folders) {
        for (const Track& track : app_->tracks_under_folder(folder)) {
            bool duplicate = false;
            for (const std::wstring& kept : seen) {
                if (path_equals(kept, track.path)) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                seen.push_back(track.path);
                out.push_back(track);
            }
        }
    }
    return out;
}

bool MainWindow::delete_sidebar_playlist_selection()
{
    if (!app_)
        return false;
    const bool youtube = sidebar_.tab() == SidebarTab::YouTube;
    const std::vector<size_t> selection = sidebar_.playlist_multi_selection(youtube);
    if (!selection.empty()) {
        confirm_delete_sidebar_playlists(youtube, selection);
        return true;
    }
    // Single selected playlist row (no batch selection): Delete asks to
    // remove/delete it too, like the context menu (protected rows excluded).
    const SidebarSelection current = current_sidebar_selection();
    if (youtube && current.kind == SidebarSelection::YouTubePlaylist &&
        !sidebar_playlist_protected(true, current.youtube)) {
        confirm_delete_sidebar_playlists(true, { current.youtube });
        return true;
    }
    if (!youtube && current.kind == SidebarSelection::Playlist &&
        !sidebar_playlist_protected(false, current.playlist)) {
        confirm_delete_sidebar_playlists(false, { current.playlist });
        return true;
    }
    return false;
}

void MainWindow::confirm_delete_sidebar_playlists(bool youtube,
                                                  const std::vector<size_t>& indices)
{
    if (!app_)
        return;
    std::vector<int> targets;
    for (size_t index : indices) {
        if (sidebar_playlist_protected(youtube, index))
            continue;
        const int value = static_cast<int>(index);
        if (std::find(targets.begin(), targets.end(), value) == targets.end())
            targets.push_back(value);
    }
    if (targets.empty())
        return;
    std::wstring title;
    std::wstring message;
    if (targets.size() == 1) {
        const size_t index = static_cast<size_t>(targets.front());
        if (youtube) {
            title = L"Remove Playlist";
            message = L"Remove playlist \"" +
                      app_->youtube_playlists()[index].title +
                      L"\"?\n\nIt will be removed from LightMusic.";
        } else {
            title = L"Delete Playlist";
            message = L"Delete playlist \"" +
                      app_->saved_playlists()[index].name +
                      L"\"?\n\nThe audio files will not be deleted.";
        }
    } else {
        const std::wstring count = std::to_wstring(targets.size());
        if (youtube) {
            title = L"Remove Playlists";
            message = L"Remove " + count +
                      L" playlists?\n\nThey will be removed from LightMusic.";
        } else {
            title = L"Delete Playlists";
            message = L"Delete " + count +
                      L" playlists?\n\nThe audio files will not be deleted.";
        }
    }
    if (!confirm_dialog(hwnd_, app_->theme(), title, message))
        return;
    if (youtube)
        app_->remove_youtube_playlists(targets);
    else
        app_->delete_saved_playlists(targets);
    clear_sidebar_playlist_selection();
}

void MainWindow::on_columns_changed()
{
    if (!app_ || !hwnd_)
        return;
    layout();
    invalidate_list();
    invalidate_playlist();
}

void MainWindow::on_sort_mode_changed()
{
    if (!app_ || !hwnd_)
        return;
    sidebar_.resort_children();
    sidebar_.ensure_visible();
    on_view_changed(true, false);
    if (IsWindowVisible(hwnd_))
        UpdateWindow(hwnd_);
}

void MainWindow::on_playlist_sidebar_changed()
{
    if (!app_ || !hwnd_)
        return;
    layout();
    if (!playlist_visible()) {
        playlist_active_ = false;
    } else {
        playlist_.clamp(app_->queue_count(), false);
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::invalidate_all()
{
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::invalidate_transport()
{
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_transport_, FALSE);
}

void MainWindow::show_volume_indicator()
{
    volume_indicator_until_ms_ = GetTickCount64() + kVolumeIndicatorMs;
    sync_timer_interval();
    invalidate_transport();
}

void MainWindow::invalidate_transport_progress()
{
    if (!hwnd_)
        return;
    const RECT progress = transport_.progress_rect();
    if (progress.right <= progress.left || progress.bottom <= progress.top) {
        InvalidateRect(hwnd_, &rc_transport_, FALSE);
        return;
    }
    RECT clipped{ std::max(progress.left, rc_transport_.left),
                  std::max(progress.top, rc_transport_.top),
                  std::min(progress.right, rc_transport_.right),
                  std::min(progress.bottom, rc_transport_.bottom) };
    if (clipped.right > clipped.left && clipped.bottom > clipped.top)
        InvalidateRect(hwnd_, &clipped, FALSE);
    else
        InvalidateRect(hwnd_, &rc_transport_, FALSE);
}

void MainWindow::invalidate_toolbar(bool relayout)
{
    if (!hwnd_)
        return;
    if (relayout)
        layout();
    if (rc_toolbar_.bottom > rc_toolbar_.top)
        InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
    else
        InvalidateRect(hwnd_, &rc_caption_, FALSE); // Player: scanning bar rides the caption edge
}

void MainWindow::invalidate_caption()
{
    if (!hwnd_)
        return;
    layout();
    InvalidateRect(hwnd_, &rc_caption_, FALSE);
}

void MainWindow::invalidate_header()
{
    if (!hwnd_)
        return;
    layout();
    InvalidateRect(hwnd_, &rc_pane_header_, FALSE);
}

void MainWindow::invalidate_list()
{
    if (!hwnd_)
        return;
    const RECT r = track_list_.bounds();
    InvalidateRect(hwnd_, &r, FALSE);
}

void MainWindow::invalidate_playlist()
{
    if (!hwnd_ || !playlist_visible())
        return;
    InvalidateRect(hwnd_, &rc_playlist_, FALSE);
}

void MainWindow::invalidate_for_control(int id)
{
    if (!hwnd_)
        return;
    switch (id) {
    case ID_ADD_FOLDER:
    case ID_RESCAN:
    case ID_SEARCH_CLEAR:
    case ID_YOUTUBE_SONGS:
    case ID_YOUTUBE_PLAYLISTS:
        InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
        break;
    case ID_OPTIONS: {
        if (rc_options_.right > rc_options_.left) {
            RECT r{ rc_options_.left - s(4), rc_options_.top - s(4), rc_options_.right + s(4),
                    rc_options_.bottom + s(4) };
            InvalidateRect(hwnd_, &r, FALSE);
        }
        break;
    }
    case ID_CHIP:
    case ID_TOGGLE_PLAYER:
        InvalidateRect(hwnd_, &rc_caption_, FALSE);
        break;
    case ID_TOGGLE_LIBRARY:
    case ID_TOGGLE_EXPLORER:
    case ID_HEADER_ACTION1:
    case ID_HEADER_ACTION2:
    case ID_SEARCH_REFRESH:
    case ID_BACK:
    case ID_FORWARD:
        InvalidateRect(hwnd_, &rc_pane_header_, FALSE);
        break;
    case ID_CLEAR_PLAYLIST:
    case ID_SAVE_YOUTUBE_PREVIEW:
        InvalidateRect(hwnd_, &rc_playlist_, FALSE);
        break;
    case ID_EMPTY_ACTION:
        InvalidateRect(hwnd_, &rc_pane_, FALSE);
        break;
    case ID_SPLITTER: {
        RECT r{ rc_splitter_.left - s(2), rc_splitter_.top, rc_splitter_.right + s(2),
                rc_splitter_.bottom };
        InvalidateRect(hwnd_, &r, FALSE);
        break;
    }
    case ID_SPLITTER_RIGHT: {
        RECT r{ rc_playlist_splitter_.left - s(2), rc_playlist_splitter_.top,
                rc_playlist_splitter_.right + s(2), rc_playlist_splitter_.bottom };
        InvalidateRect(hwnd_, &r, FALSE);
        break;
    }
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------

int MainWindow::caption_button_at(POINT pt) const
{
    if (point_in(rc_caption_min_, pt))
        return 1;
    if (point_in(rc_caption_max_, pt))
        return 2;
    if (point_in(rc_caption_close_, pt))
        return 3;
    return 0;
}

void MainWindow::paint_caption(Canvas& canvas, const Theme& theme)
{
    if (rc_caption_.right <= rc_caption_.left || rc_caption_.bottom <= rc_caption_.top)
        return;
    canvas.fill_rect(rc_caption_.left, rc_caption_.top, rc_caption_.right,
                     rc_caption_.bottom - 1, theme.bg);
    canvas.fill_rect(rc_caption_.left, rc_caption_.bottom - 1, rc_caption_.right,
                     rc_caption_.bottom, theme.border);
    HICON icon = app_icon_ ? app_icon_ : themed_icon_small_;
    if (icon) {
        canvas.sync_gdi();
        DrawIconEx(canvas.dc(), rc_caption_icon_.left - canvas.origin_x(),
                   rc_caption_icon_.top - canvas.origin_y(), icon,
                   rc_caption_icon_.right - rc_caption_icon_.left,
                   rc_caption_icon_.bottom - rc_caption_icon_.top, 0, nullptr, DI_NORMAL);
        GdiFlush();
    }
    const bool active = hwnd_ && GetActiveWindow() == hwnd_;
    if (rc_caption_title_.right > rc_caption_title_.left) {
        canvas.text(caption_font_, window_title().c_str(), rc_caption_title_,
                    DT_LEFT | DT_END_ELLIPSIS, active ? theme.text : theme.text2);
    }
    if (rc_caption_mode_.right > rc_caption_mode_.left) {
        const auto S = [&canvas](int v) { return canvas.s(v); };
        const bool hot = hover_id_ == ID_TOGGLE_PLAYER;
        const bool down = pressed_id_ == ID_TOGGLE_PLAYER;
        const COLORREF fill = style_neutral_fill(theme, hot, down);
        canvas.boxed(rc_caption_mode_.left, rc_caption_mode_.top, rc_caption_mode_.right,
                     rc_caption_mode_.bottom, S(ui_metrics::kRadiusControl), fill,
                     hot ? theme.accent : theme.border);
        canvas.text(fonts_.button, app_->player_mode() ? L"Library" : L"Player",
                    rc_caption_mode_, DT_CENTER, theme.text);
    }
    // Optional LightAPO chip (only when LightAPO is installed), left of the
    // Player/Library switch: same button chrome and font as that switch;
    // the only difference is the label color (accent while EQ is on). The
    // label is the one layout() chose (full text, or short EQ state when
    // the caption is narrow), so paint never re-derives it.
    if (app_->lightapo().installed && rc_chip_.right > rc_chip_.left && !chip_text_.empty()) {
        const auto S = [&canvas](int v) { return canvas.s(v); };
        const bool on = app_->lightapo_chip_active();
        const bool hot = hover_id_ == ID_CHIP;
        canvas.boxed(rc_chip_.left, rc_chip_.top, rc_chip_.right, rc_chip_.bottom,
                     S(ui_metrics::kRadiusControl), style_neutral_fill(theme, hot, false),
                     hot ? theme.accent : theme.border);
        RECT tr = rc_chip_;
        const int pad_x = canvas.s(10);
        tr.left += pad_x;
        tr.right -= pad_x;
        canvas.text(fonts_.button, chip_text_, tr, DT_CENTER | DT_END_ELLIPSIS,
                    on ? theme.accent : theme.text);
    }
    auto paint_button = [&](const RECT& r, int id, const wchar_t* glyph, bool close) {
        if (r.right <= r.left)
            return;
        const bool hot = caption_hover_ == id;
        const bool down = hot && caption_pressed_ == id;
        if (hot) {
            if (close)
                canvas.fill_rect(r.left, r.top, r.right, r.bottom,
                                 down ? style_accent_pressed(theme) : theme.bad);
            else
                canvas.fill_rect(r.left, r.top, r.right, r.bottom,
                                 down ? style_press_fill(theme) : style_hover_fill(theme));
        }
        canvas.text(fonts_.icons_small, glyph, r, DT_CENTER,
                    close && hot ? theme.on_accent : (hot ? theme.text : theme.text2));
    };
    paint_button(rc_caption_min_, 1, glyph::kMinimize, false);
    paint_button(rc_caption_max_, 2, hwnd_ && IsZoomed(hwnd_) ? glyph::kRestore : glyph::kMaximize,
                 false);
    paint_button(rc_caption_close_, 3, glyph::kChromeClose, true);
}

void MainWindow::paint_options_gear(Canvas& canvas, const Theme& theme) const
{
    if (rc_options_.right <= rc_options_.left || rc_options_.bottom <= rc_options_.top)
        return;
    const auto S = [&canvas](int v) { return canvas.s(v); };
    const bool hot = hover_id_ == ID_OPTIONS;
    const bool down = pressed_id_ == ID_OPTIONS && hot;
    paint_ghost_icon_button(canvas, theme, fonts_.icons, rc_options_, glyph::kSettings, hot, down,
                            true, S(ui_metrics::kRadiusControl), true);
}

void MainWindow::paint_toolbar(Canvas& canvas, const Theme& theme)
{
    auto S = [&canvas](int v) { return canvas.s(v); };
    // Player mode has no toolbar strip (zero height at the caption bottom);
    // only the scanning bar below still paints, on that same edge.
    if (rc_toolbar_.bottom > rc_toolbar_.top) {
        canvas.fill_rect(rc_toolbar_.left, rc_toolbar_.top, rc_toolbar_.right,
                         rc_toolbar_.bottom - 1, theme.bg);
        canvas.fill_rect(rc_toolbar_.left, rc_toolbar_.bottom - 1, rc_toolbar_.right,
                         rc_toolbar_.bottom, theme.border);
    }

    // Primary button: Add Folder (accent), Full workspace only.
    if (!app_->player_mode() && rc_btn_add_.right > rc_btn_add_.left) {
        const bool hot = hover_id_ == ID_ADD_FOLDER;
        const bool down = pressed_id_ == ID_ADD_FOLDER && hot;
        paint_primary_button(canvas, theme, fonts_.button, rc_btn_add_, L"Add Folder", hot, down,
                             S(ui_metrics::kRadiusControl));
    }

    // Neutral button: Rescan, Full workspace only.
    if (!app_->player_mode() && rc_btn_rescan_.right > rc_btn_rescan_.left) {
        const bool hot = hover_id_ == ID_RESCAN;
        const bool down = pressed_id_ == ID_RESCAN && hot;
        paint_neutral_button(canvas, theme, fonts_.button, rc_btn_rescan_, L"Rescan", hot, down,
                             S(ui_metrics::kRadiusControl));
    }

    // Search field (Full workspace). The YouTube Songs|Playlists toggle is
    // painted after the field so it sits on top when placed inside it.
    if (rc_search_.right > rc_search_.left) {
        const bool focused = search_focused_;
        const COLORREF edge = focused ? theme.accent : theme.border;
        canvas.ring(rc_search_.left, rc_search_.top, rc_search_.right, rc_search_.bottom,
                    S(ui_metrics::kRadiusControl), focused ? std::max(1, S(2)) : 1, edge,
                    theme.control);
        // Single separator between the YouTube selector and the text:
        // 1px wide, 20px tall, border color, 12px clear on each side.
        if (rc_search_divider_.right > rc_search_divider_.left)
            canvas.fill_rect(rc_search_divider_.left, rc_search_divider_.top,
                             rc_search_divider_.right, rc_search_divider_.bottom, theme.border);
        // In-field layout (all views): magnifier button at the right end;
        // YouTube additionally has the borderless mode selector at the left.
        // Without the right magnifier, keep the classic left search icon.
        const bool go_field = rc_search_go_.right > rc_search_go_.left;
        if (!go_field) {
            RECT gr{ rc_search_.left + S(10), rc_search_.top, rc_search_.left + S(34),
                     rc_search_.bottom };
            canvas.text(fonts_.icons, glyph::kSearch, gr, DT_CENTER,
                        focused ? theme.accent : theme.text2);
        }
        RECT tr = search_text_rect();
        const bool youtube_search = app_->youtube_view_active();
        const bool radio_search = app_->radio_view_active();
        const std::wstring& filter = search_box_text();
        if (filter.empty()) {
            const wchar_t* placeholder =
                youtube_search ? (app_->youtube_search_songs() ? L"Search YouTube songs"
                                                               : L"Search YouTube playlists")
                               : (radio_search ? L"Search radio stations"
                                               : (app_->explorer_mode()
                                                      ? L"Search current folder"
                                                      : L"Search library"));
            canvas.text(fonts_.subtitle, placeholder, tr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        } else {
            int sel_lo = 0, sel_hi = 0;
            if (focused && search_selection(sel_lo, sel_hi)) {
                const SIZE fs_lo = sel_lo == 0
                                       ? SIZE{ 0, 0 }
                                       : canvas.text_size(fonts_.subtitle,
                                                          filter.substr(0, static_cast<size_t>(sel_lo)));
                const SIZE fs_hi = canvas.text_size(fonts_.subtitle,
                                                    filter.substr(0, static_cast<size_t>(sel_hi)));
                const int avail_w =
                    std::max(0, static_cast<int>(tr.right - tr.left));
                const int sel_left = tr.left + std::min(static_cast<int>(fs_lo.cx), avail_w);
                const int sel_right =
                    tr.left + std::min(static_cast<int>(fs_hi.cx) + S(2), avail_w);
                if (sel_right > sel_left)
                    canvas.fill_rect(sel_left, rc_search_.top + S(5), sel_right,
                                     rc_search_.bottom - S(5),
                                     blend_color(theme.control, theme.accent, 0.45));
            }
            canvas.text(fonts_.subtitle, filter, tr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
        }

        if (focused && search_caret_visible_) {
            const int caret = std::clamp(search_caret_, 0,
                                         static_cast<int>(filter.size()));
            SIZE fs = caret == 0 ? SIZE{ 0, 0 }
                                 : canvas.text_size(fonts_.subtitle,
                                                    filter.substr(0, static_cast<size_t>(caret)));
            int caret_x = tr.left + std::min<int>(static_cast<int>(fs.cx) + S(1),
                                                 std::max<int>(0, tr.right - tr.left));
            canvas.fill_rect(caret_x, rc_search_.top + S(8), caret_x + std::max(1, S(1)),
                             rc_search_.bottom - S(8), theme.text);
        }

        if (!filter.empty()) {
            canvas.text(fonts_.icons, glyph::kCancel, rc_search_clear_, DT_CENTER,
                        theme.text2);
        }

        if (rc_search_go_.right > rc_search_go_.left) {
            canvas.text(fonts_.icons, glyph::kSearch, rc_search_go_, DT_CENTER, theme.text2);
        }
    }

    paint_youtube_toggle(canvas, theme);

    // Indeterminate loading bar along the toolbar's bottom edge: always
    // visible while a background scan or For you fetch runs (the header text
    // alone is too easy to miss on a large library).
    if (app_ && (app_->scanning() || app_->youtube_home_loading())) {
        const int bar_h = std::max(2, S(3));
        const int y0 = rc_toolbar_.bottom - bar_h;
        const int left = rc_toolbar_.left;
        const int right = rc_toolbar_.right;
        const int width = std::max(0, right - left);
        canvas.fill_rect(left, y0, right, rc_toolbar_.bottom, theme.border);
        if (width > 0) {
            const int seg = std::max(S(24), width / 5);
            const int travel = width + seg;
            const int phase = ((scan_tick_ % 40) + 40) % 40;
            const int x0 = left + (phase * travel) / 40 - seg;
            const int x1 = x0 + seg;
            const int cx0 = std::max(left, x0);
            const int cx1 = std::min(right, x1);
            if (cx1 > cx0)
                canvas.fill_rect(cx0, y0, cx1, rc_toolbar_.bottom, theme.accent);
        }
    }
}

void MainWindow::paint_mode_toggle(Canvas& canvas, const Theme& theme) const
{
    if (rc_toggle_.right <= rc_toggle_.left)
        return;
    const bool exp = app_->explorer_mode();
    const SegmentButton library{ rc_toggle_library_, L"Library", !exp, ID_TOGGLE_LIBRARY };
    const SegmentButton explorer{ rc_toggle_explorer_, L"Explorer", exp, ID_TOGGLE_EXPLORER };
    paint_segmented_control(canvas, theme, fonts_.button, rc_toggle_, library, explorer,
                            hover_id_, pressed_id_, true);
}

void MainWindow::paint_youtube_toggle(Canvas& canvas, const Theme& theme) const
{
    if (!app_ || rc_yt_toggle_.right <= rc_yt_toggle_.left)
        return;
    // Borderless dropdown label: current mode text + chevron, no box/outline.
    // Clicking opens the themed Songs/Playlists menu (ID_YOUTUBE_KIND).
    const bool songs = app_->youtube_search_songs();
    // No hover background on the in-field selector (only the opened dropdown
    // menu highlights items).
    RECT tr{ rc_yt_toggle_.left + canvas.s(2), rc_yt_toggle_.top,
             rc_yt_toggle_.right - canvas.s(20), rc_yt_toggle_.bottom };
    canvas.text(fonts_.body_strong, songs ? L"Songs" : L"Playlists", tr, DT_LEFT, theme.text);
    RECT cr{ rc_yt_toggle_.right - canvas.s(20), rc_yt_toggle_.top,
             rc_yt_toggle_.right - canvas.s(2), rc_yt_toggle_.bottom };
    canvas.text(fonts_.icons_small, glyph::kChevronDown, cr, DT_CENTER, theme.text2);
}

void MainWindow::paint_player_pane(Canvas& canvas, const Theme& theme)
{
    if (!app_)
        return;
    const RECT pane = rc_now_playing_;
    if (pane.right <= pane.left || pane.bottom <= pane.top)
        return;
    const auto S = [&canvas](int v) { return canvas.s(v); };
    canvas.fill_rect(pane.left, pane.top, pane.right, pane.bottom, theme.card);
    const TransportState& st = app_->transport_state();

    if (rc_player_art_.right > rc_player_art_.left) {
        bool drew = false;
        if (st.has_track && !st.now_art_path.empty()) {
            drew = player_art_.paint(canvas, theme, st.now_art_path, rc_player_art_,
                                     player_stacked_ ? 6 : 12);
        }
        if (!drew) {
            const int radius_r = S(player_stacked_ ? 6 : 12);
            const COLORREF fill = blend_color(theme.card, theme.bg, 0.7);
            canvas.round_fill(rc_player_art_.left, rc_player_art_.top, rc_player_art_.right,
                              rc_player_art_.bottom, radius_r, fill);
            canvas.ring(rc_player_art_.left, rc_player_art_.top, rc_player_art_.right,
                        rc_player_art_.bottom, radius_r, std::max(1, S(1)), theme.border, fill);
            RECT ir = rc_player_art_;
            // Placeholder glyph scales with the cover tile (UI §9: 28% of the
            // tile edge, floor 18 logical px) instead of the 18px transport icon.
            const int art_edge = static_cast<int>(rc_player_art_.right - rc_player_art_.left);
            const int glyph_px = std::max(
                S(18), static_cast<int>(std::lround(art_edge * 28 / 100.0)));
            UiFont note_font = fonts_.icons_large;
            note_font.pixel_size = static_cast<float>(glyph_px);
            canvas.text(note_font, glyph::kMusicNote, ir, DT_CENTER,
                        st.has_track ? theme.text2 : style_disabled_glyph(theme));
        }
    }

    // A YouTube track's "album" is the synthetic playlist title: hide
    // it as an album line and show the origin as "From: <origin>".
    const std::wstring player_origin_title = app_->queue_origin_title();
    const bool synthetic_album =
        is_youtube_track_path(st.now_path) && !st.now_album.empty() &&
        !player_origin_title.empty() && st.now_album == player_origin_title;
    const bool stacked = player_stacked_;
    if (st.now_title.empty()) {
        canvas.text(stacked ? fonts_.title : fonts_.hero, L"Nothing playing", rc_player_title_,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        RECT mr = rc_player_meta_;
        mr.bottom = std::min<int>(mr.bottom, mr.top + (stacked ? S(20) : S(58)));
        canvas.text(fonts_.body, L"Pick a track in Library or drop files into the queue", mr,
                    DT_LEFT | DT_END_ELLIPSIS, style_secondary_text(theme));
    } else {
        canvas.text(stacked ? fonts_.title : fonts_.hero, st.now_title, rc_player_title_,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text);
        if (stacked) {
            RECT ar{ rc_player_meta_.left, rc_player_meta_.top, rc_player_meta_.right,
                     rc_player_meta_.top + S(22) };
            if (!st.now_artist.empty()) {
                canvas.text(fonts_.body, st.now_artist, ar, DT_LEFT | DT_END_ELLIPSIS,
                            theme.text2);
            }
            std::wstring third =
                synthetic_album ? L"From: " + player_origin_title : st.now_album;
            if (!st.info_line.empty()) {
                if (!third.empty())
                    third += L" \u00B7 ";
                third += st.info_line;
            }
            if (!third.empty()) {
                RECT mr{ rc_player_meta_.left, rc_player_meta_.top + S(18),
                         rc_player_meta_.right, rc_player_meta_.bottom };
                canvas.text(fonts_.small, third, mr, DT_LEFT | DT_END_ELLIPSIS,
                            style_secondary_text(theme));
            }
        } else {
            int y = rc_player_meta_.top;
            if (!st.now_artist.empty()) {
                RECT ar{ rc_player_meta_.left, y, rc_player_meta_.right, y + S(24) };
                canvas.text(fonts_.body, st.now_artist, ar, DT_LEFT | DT_END_ELLIPSIS, theme.text);
                y += S(24);
            }
            {
                const std::wstring album_line =
                    synthetic_album ? L"From: " + player_origin_title : st.now_album;
                if (!album_line.empty()) {
                    RECT alr{ rc_player_meta_.left, y, rc_player_meta_.right, y + S(20) };
                    canvas.text(fonts_.body, album_line, alr, DT_LEFT | DT_END_ELLIPSIS,
                                theme.text2);
                    y += S(22);
                }
            }
            if (!st.info_line.empty() && y + S(16) <= rc_player_meta_.bottom) {
                RECT ir{ rc_player_meta_.left, y, rc_player_meta_.right, y + S(18) };
                canvas.text(fonts_.small, st.info_line, ir, DT_LEFT | DT_END_ELLIPSIS,
                            style_secondary_text(theme));
            }
        }
    }

    if (st.has_track && rc_player_liked_.right > rc_player_liked_.left &&
        rc_player_liked_.bottom > rc_player_liked_.top) {
        const RECT chip = rc_player_liked_;
        const int h = static_cast<int>(chip.bottom - chip.top);
        const int radius = h / 2;
        const bool liked = st.has_track && st.now_liked;
        const int sz = std::min(S(18), h - S(6));
        const int cx = chip.left + S(10);
        const int top = chip.top + (h - sz) / 2;
        RECT icon_rect{ cx, top, cx + sz, top + sz };
        const int label_left = icon_rect.right + S(8);
        RECT label_rect{ label_left, chip.top, chip.right - S(10), chip.bottom };
        if (liked) {
            const COLORREF fill = style_chip_bg(theme);
            canvas.round_fill(chip.left, chip.top, chip.right, chip.bottom, radius, fill);
            canvas.ring(chip.left, chip.top, chip.right, chip.bottom, radius, std::max(1, S(1)),
                        blend_color(theme.accent, theme.card, 0.45), fill);
            canvas.round_fill(icon_rect.left, icon_rect.top, icon_rect.right, icon_rect.bottom,
                              sz / 2, theme.accent);
            canvas.text(fonts_.icons_small, glyph::kCheck, icon_rect, DT_CENTER, theme.on_accent);
            canvas.text(fonts_.button, L"Liked", label_rect, DT_LEFT | DT_END_ELLIPSIS, theme.text);
        } else {
            const COLORREF edge = blend_color(theme.card, theme.text, theme.dark ? 0.38 : 0.30);
            const COLORREF fill = blend_color(theme.card, theme.text, theme.dark ? 0.10 : 0.05);
            canvas.ring(chip.left, chip.top, chip.right, chip.bottom, radius, std::max(1, S(1)),
                        edge, fill);
            canvas.round_fill(icon_rect.left, icon_rect.top, icon_rect.right, icon_rect.bottom,
                              sz / 2, edge);
            canvas.text(fonts_.icons_small, glyph::kAdd, icon_rect, DT_CENTER, theme.card);
            canvas.text(fonts_.button,
                        app_->radio_active() ? L"Add to Liked Radios" : L"Add to Liked Songs",
                        label_rect, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        }
    }

    if (player_stacked_) {
        canvas.fill_rect(pane.left, pane.bottom, pane.right, pane.bottom + 1, theme.border);
    } else {
        canvas.fill_rect(pane.right, pane.top, pane.right + 1, pane.bottom, theme.border);
    }
}

std::wstring MainWindow::explorer_count_text() const
{
    if (!app_ || !app_->explorer_mode())
        return std::wstring();
    auto count_label = [](size_t n, const wchar_t* one, const wchar_t* many) {
        return format_number(n) + L" " + (n == 1 ? one : many);
    };
    if (!app_->filter_text().empty()) {
        const size_t n = app_->explorer_entries().size();
        if (n == 0)
            return std::wstring();
        return count_label(n, L"result", L"results");
    }
    if (!app_->has_roots())
        return std::wstring();
    if (app_->explorer_root().empty()) {
        const size_t n = app_->explorer_entries().size();
        if (n == 0)
            return std::wstring();
        return count_label(n, L"folder", L"folders");
    }
    const size_t folders = app_->explorer_folder_count();
    const size_t files = app_->explorer_file_count();
    if (folders == 0 && files == 0)
        return std::wstring();
    if (folders > 0 && files > 0) {
        return format_number(folders) + L" " + (folders == 1 ? L"folder" : L"folders") +
               L" \u00B7 " + format_number(files) + L" " + (files == 1 ? L"track" : L"tracks");
    }
    if (folders > 0)
        return count_label(folders, L"folder", L"folders");
    return count_label(files, L"track", L"tracks");
}

std::pair<std::wstring, std::wstring> MainWindow::pane_header_meta_texts() const
{
    if (!app_)
        return {};
    if (app_->explorer_mode()) {
        return { explorer_count_text(), app_->scanning() ? L"Scanning..." : std::wstring() };
    }
    const std::wstring subtitle =
        app_->view_mode() == ViewMode::Radio
            ? format_number(app_->view_count()) +
                  (app_->view_count() == 1 ? L" station" : L" stations")
        : app_->view_mode() == ViewMode::RadioSearch
            ? format_number(app_->view_count()) +
                  (app_->view_count() == 1 ? L" station" : L" stations")
        : app_->view_mode() == ViewMode::YouTubeSearch
            ? format_number(app_->view_count()) +
                  (app_->youtube_search_songs()
                       ? (app_->view_count() == 1 ? L" song" : L" songs")
                       : (app_->view_count() == 1 ? L" playlist" : L" playlists"))
            : format_number(app_->view_count()) + L" tracks \u00B7 " +
                  format_total_duration(app_->view_duration_sec());
    const std::wstring scan = app_->youtube_search_running() ? L"Searching YouTube..."
                                : app_->radio_search_running() ? L"Searching radio..."
                                : app_->scanning()             ? L"Scanning..."
                                                               : std::wstring();
    return { subtitle, scan };
}

void MainWindow::paint_pane_header(Canvas& canvas, const Theme& theme)
{
    auto S = [&canvas](int v) { return canvas.s(v); };

    // The count/scanning texts can change without a layout pass (search or
    // scan start/stop); relayout the header so paint and hit-testing keep
    // consuming the same stored rects.
    {
        const std::pair<std::wstring, std::wstring> meta = pane_header_meta_texts();
        if (meta.first != header_count_text_ || meta.second != header_scan_text_)
            layout_pane_header();
    }

    const bool explorer = app_->explorer_mode();
    auto paint_crumbs = [&]() {
        if (rc_crumb_ellipsis_.right > rc_crumb_ellipsis_.left)
            canvas.text(fonts_.body, L"\u2026", rc_crumb_ellipsis_, DT_CENTER, theme.text2);
        for (size_t i = 0; i < crumbs_.size(); ++i) {
            const CrumbRect& crumb = crumbs_[i];
            if (i > 0 || rc_crumb_ellipsis_.right > rc_crumb_ellipsis_.left) {
                const int sep_left =
                    i > 0 ? crumbs_[i - 1].rect.right : rc_crumb_ellipsis_.right;
                RECT sep{ sep_left, rc_pane_header_.top, crumb.rect.left,
                          rc_pane_header_.bottom };
                canvas.text(fonts_.icons_small, glyph::kChevronRight, sep, DT_CENTER, theme.text2);
            }
            const bool hot = hover_crumb_ == static_cast<int>(crumb.index);
            if (hot)
                canvas.round_fill(crumb.rect.left, crumb.rect.top, crumb.rect.right,
                                  crumb.rect.bottom, S(ui_metrics::kRadiusSmall),
                                  style_crumb_hover(theme));
            RECT tr = crumb.rect;
            tr.left += S(6);
            tr.right -= S(6);
            if (tr.right <= tr.left)
                continue;
            const UiFont& font = crumb.current ? fonts_.body_strong : fonts_.body;
            const COLORREF color = crumb.current ? theme.text : (hot ? theme.text : theme.text2);
            canvas.text(font, crumb.text, tr, DT_CENTER | DT_END_ELLIPSIS, color);
            if (hot) {
                const int y = crumb.rect.bottom - S(3);
                canvas.round_fill(crumb.rect.left + S(6), y, crumb.rect.right - S(6), y + S(1),
                                  S(1), theme.accent);
            }
        }
    };

    if (rc_back_.right > rc_back_.left) {
        const bool back_enabled = can_go_back();
        const bool back_hot = back_enabled && hover_id_ == ID_BACK;
        paint_ghost_icon_button(canvas, theme, fonts_.icons, rc_back_, glyph::kChevronLeft,
                                back_hot, back_hot && pressed_id_ == ID_BACK, back_enabled,
                                S(ui_metrics::kRadiusSmall));
    }
    if (rc_forward_.right > rc_forward_.left) {
        const bool fwd_enabled = can_go_forward();
        const bool fwd_hot = fwd_enabled && hover_id_ == ID_FORWARD;
        paint_ghost_icon_button(canvas, theme, fonts_.icons, rc_forward_, glyph::kChevronRight,
                                fwd_hot, fwd_hot && pressed_id_ == ID_FORWARD, fwd_enabled,
                                S(ui_metrics::kRadiusSmall));
    }

    if (explorer && app_->explorer_breadcrumb_segments().empty()) {
        // Top-level configured roots list.
        RECT tr = rc_header_crumbs_;
        canvas.text(fonts_.title, L"Music Folders", tr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
    } else if (!crumbs_.empty()) {
        paint_crumbs();
    } else if (!explorer && rc_header_crumbs_.right > rc_header_crumbs_.left) {
        // Degenerate narrow header: keep the view title readable.
        canvas.text(fonts_.title, app_->view_title(), rc_header_crumbs_,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text);
    }

    if (rc_header_scan_.right > rc_header_scan_.left && !header_scan_text_.empty())
        canvas.text(fonts_.small_strong, header_scan_text_, rc_header_scan_, DT_RIGHT,
                    theme.accent);
    if (rc_header_count_.right > rc_header_count_.left && !header_count_text_.empty())
        canvas.text(fonts_.subtitle, header_count_text_, rc_header_count_, DT_RIGHT, theme.text2);
    paint_header_actions(canvas, theme);
    paint_mode_toggle(canvas, theme);
}

void MainWindow::layout_header_actions()
{
    rc_header_action1_ = RECT{};
    rc_header_action2_ = RECT{};
    rc_header_refresh_ = RECT{};
    header_action1_label_.clear();
    header_action2_label_.clear();
    if (!app_)
        return;
    const int cy = (rc_pane_header_.top + rc_pane_header_.bottom) / 2;
    int toggle_left =
        rc_toggle_.right > rc_toggle_.left ? static_cast<int>(rc_toggle_.left)
                                            : static_cast<int>(rc_pane_header_.right) - s(16);
    int right = toggle_left - s(12);
    // Results-header refresh for online search views (fresh network query):
    // icon button with tooltip; F5 triggers the same action.
    const bool online = app_->youtube_view_active() || app_->radio_view_active();
    if (online && !search_box_text().empty()) {
        const int sz = s(28);
        rc_header_refresh_ = { right - sz, cy - sz / 2, right, cy + sz / 2 };
        right = rc_header_refresh_.left - s(8);
    }
    std::wstring action1;
    std::wstring action2;
    const ViewMode mode = app_->view_mode();
    if (mode == ViewMode::Radio && app_->radio_user_view()) {
        const int focus = track_list_.focus_row();
        // Derive from the SELECTION, not the focus alone: Ctrl+click can
        // leave focus on a deselected row, which showed Rename/Delete
        // buttons acting on a row that is not selected.
        if (focus >= 0 && track_list_.is_selected(focus) && app_->visible_track(focus)) {
            action1 = L"Rename...";
            action2 = L"Delete";
        }
    }
    auto place = [&](const std::wstring& label, RECT& out) {
        const int w = static_cast<int>(text_measure(fonts_.button, label).cx) + s(24);
        const int h = s(28);
        out = { right - w, cy - h / 2, right, cy + h / 2 };
        right = out.left - s(8);
    };
    if (!action2.empty())
        place(action2, rc_header_action2_);
    if (!action1.empty())
        place(action1, rc_header_action1_);
    header_action1_label_ = action1;
    header_action2_label_ = action2;
}

void MainWindow::paint_header_actions(Canvas& canvas, const Theme& theme) const
{
    auto paint = [&](const RECT& rect, const std::wstring& label, int id) {
        if (rect.right <= rect.left || label.empty())
            return;
        const bool hot = hover_id_ == id;
        const bool down = hot && pressed_id_ == id;
        paint_neutral_button(canvas, theme, fonts_.button, rect, label, hot, down,
                             canvas.s(ui_metrics::kRadiusControl));
    };
    paint(rc_header_action1_, header_action1_label_, ID_HEADER_ACTION1);
    paint(rc_header_action2_, header_action2_label_, ID_HEADER_ACTION2);
    if (rc_header_refresh_.right > rc_header_refresh_.left) {
        // Static glyph: no hover fill or tooltip; only the click press shows.
        paint_ghost_icon_button(canvas, theme, fonts_.icons, rc_header_refresh_,
                                glyph::kRefresh, false,
                                pressed_id_ == ID_SEARCH_REFRESH, true,
                                canvas.s(ui_metrics::kRadiusControl), true);
    }
}

void MainWindow::refresh_header_actions()
{
    layout_pane_header();
    if (hwnd_ && rc_pane_header_.right > rc_pane_header_.left)
        InvalidateRect(hwnd_, &rc_pane_header_, FALSE);
}

TrackListEmptyState MainWindow::compute_empty_state() const
{
    TrackListEmptyState empty;
    if (!app_)
        return empty;

    const std::wstring view_error = app_->main_view_error();
    if (!view_error.empty()) {
        empty.title = view_error;
        empty.hide_rows = true;
        return empty;
    }
    if (app_->main_view_loading()) {
        std::wstring title = app_->view_title();
        if (app_->view_mode() == ViewMode::YouTubeSearch && !app_->youtube_query().empty())
            title = L"YouTube: " + app_->youtube_query();
        else if (app_->view_mode() == ViewMode::RadioSearch && !app_->radio_query().empty())
            title = L"Radio: " + app_->radio_query();
        empty.title = title;
        empty.hint = L"Loading\u2026";
        empty.hide_rows = true;
        return empty;
    }

    auto set = [&empty](const wchar_t* title, const wchar_t* hint) {
        empty.title = title;
        empty.hint = hint;
    };
    auto no_folders = [&set]() {
        set(L"No music folders yet", L"Add a folder to build your library.");
    };
    auto scanning = [&set]() {
        set(L"Scanning your music folders...",
            L"Tracks will appear here as soon as the scan finishes.");
    };
    auto library_empty = [&set]() {
        set(L"Library is empty", L"No supported audio files were found in your music folders.");
    };
    auto no_search_match = [&set]() {
        set(L"No tracks match your search", L"Try a different search, or press Esc to clear.");
    };
    auto playlist_empty = [&set]() {
        set(L"This playlist is empty", L"Right-click tracks and choose Add to Playlist.");
    };

    if (app_->explorer_mode()) {
        if (!app_->has_roots()) {
            no_folders();
        } else if (app_->library_count() == 0) {
            if (app_->scanning())
                scanning();
            else
                library_empty();
        } else if (!app_->filter_text().empty()) {
            no_search_match();
        } else if (app_->explorer_entries().empty()) {
            if (app_->explorer_root().empty())
                no_folders();
            else
                set(L"This folder has no audio files",
                    L"Try another folder or switch to Library.");
        }
        return empty;
    }
    if (view_mode_is_smart(app_->view_mode())) {
        if (!app_->filter_text().empty())
            no_search_match();
        else
            set(L"No tracks in this group", L"Pick another group on the left.");
        return empty;
    }
    if (app_->view_mode() == ViewMode::Radio) {
        if (app_->radio_user_view() && app_->row_count() == 0)
            set(L"No liked radios yet",
                L"Click + on a station or right-click and choose Add to Liked Radios.");
        return empty;
    }
    if (app_->view_mode() == ViewMode::YouTubePlaylist) {
        const int active = app_->active_youtube_playlist();
        const bool home =
            !app_->youtube_preview_active() && active >= 0 &&
            static_cast<size_t>(active) < app_->youtube_playlists().size() &&
            app_->youtube_playlists()[static_cast<size_t>(active)].id ==
                kYouTubeHomePlaylistId;
        if (home) {
            if (!app_->youtube_home_has_history())
                set(L"No recommendations yet",
                    L"Play YouTube or local tracks and For you will suggest similar music.");
            else
                set(L"No recommendations right now",
                    L"Play YouTube or local tracks to refresh For you.");
            return empty;
        }
        const bool raw_empty =
            !app_->youtube_preview_active() && active >= 0 &&
            static_cast<size_t>(active) < app_->youtube_playlists().size() &&
            app_->youtube_playlists()[static_cast<size_t>(active)].entries.empty();
        if (raw_empty) {
            const std::wstring active_id =
                active >= 0 && static_cast<size_t>(active) < app_->youtube_playlists().size()
                    ? app_->youtube_playlists()[static_cast<size_t>(active)].id
                    : std::wstring();
            if (is_youtube_local_playlist_id(active_id))
                set(L"This playlist is empty",
                    L"Right-click a song and choose Add to YouTube Playlist.");
            else
                set(L"This playlist is empty",
                    L"Search YouTube songs and choose Add to YouTube Playlist.");
        } else
            set(L"No tracks in this playlist", L"Refresh it from the sidebar menu.");
        return empty;
    }
    if (app_->view_mode() == ViewMode::YouTubeSearch) {
        const bool songs = app_->youtube_search_songs();
        if (app_->youtube_query().empty())
            songs ? set(L"Search YouTube songs",
                        L"Type a query in the search box and press Enter.")
                  : set(L"Search YouTube playlists",
                        L"Type a query in the search box and press Enter.");
        else
            songs ? set(L"No songs found", L"Use the refresh icon to search again.")
                  : set(L"No playlists found", L"Use the refresh icon to search again.");
        return empty;
    }
    if (app_->view_mode() == ViewMode::RadioSearch) {
        if (app_->radio_query().empty())
            set(L"Search radio stations", L"Type a query in the search box and press Enter.");
        else
            set(L"No stations found", L"Use the refresh icon to search again.");
        return empty;
    }
    if (app_->view_mode() == ViewMode::SavedPlaylist) {
        const int active = app_->active_saved_playlist();
        const bool raw_empty = active >= 0 &&
                               static_cast<size_t>(active) < app_->saved_playlists().size() &&
                               app_->saved_playlists()[static_cast<size_t>(active)].tracks.empty();
        if (!raw_empty && !app_->filter_text().empty())
            no_search_match();
        else
            playlist_empty();
        return empty;
    }
    if (app_->view_mode() == ViewMode::Recommended) {
        set(L"No recommendations right now", L"Play a YouTube track to get recommendations.");
        return empty;
    }
    if (!app_->has_roots()) {
        no_folders();
    } else if (app_->library_count() == 0) {
        if (app_->scanning())
            scanning();
        else
            library_empty();
    } else if (!app_->filter_text().empty()) {
        no_search_match();
    } else if (app_->view_mode() == ViewMode::Folder) {
        set(L"No tracks in this folder",
            L"Pick another folder on the left, or add music to it.");
    } else {
        set(L"Library is empty", L"Add a folder to build your library.");
    }
    return empty;
}

void MainWindow::paint_empty_action(Canvas& canvas, const Theme& theme) const
{
    auto S = [&canvas](int v) { return canvas.s(v); };
    const bool hot = hover_id_ == ID_EMPTY_ACTION;
    const bool down = pressed_id_ == ID_EMPTY_ACTION && hot;
    const bool retry = app_ && !app_->main_view_error().empty();
    paint_primary_button(canvas, theme, fonts_.button, rc_empty_action_,
                         retry ? L"Retry" : L"Add Folder", hot, down,
                         S(ui_metrics::kRadiusControl));
}

void MainWindow::paint(HDC target, int width, int height, const RECT& dirty)
{
    if (!app_ || width <= 0 || height <= 0)
        return;
    RECT clip = dirty;
    clip.left = std::max<int>(clip.left, 0);
    clip.top = std::max<int>(clip.top, 0);
    clip.right = std::min<int>(clip.right, width);
    clip.bottom = std::min<int>(clip.bottom, height);
    if (clip.right <= clip.left || clip.bottom <= clip.top)
        return;
    // Never paint with rects from a previous size: if WM_PAINT arrives before
    // or without a matching WM_SIZE update, relayout for the real client size.
    if (width != client_w_ || height != client_h_) {
        client_w_ = width;
        client_h_ = height;
        layout();
    }
    const Theme& theme = app_->theme();

    const int dw = static_cast<int>(clip.right - clip.left);
    const int dh = static_cast<int>(clip.bottom - clip.top);
    Canvas canvas;
    if (!canvas.begin(target, dw, dh, theme.bg, ui_dpi(), clip.left, clip.top,
                      dw == width && dh == height))
        return;

    auto hits = [&](const RECT& r) {
        return r.right > clip.left && r.left < clip.right && r.bottom > clip.top &&
               r.top < clip.bottom;
    };

    const bool player = app_->player_mode();
    const bool show_library = !player;

    if (show_library && hits(rc_pane_)) {
        // Main pane background.
        canvas.fill_rect(rc_pane_.left, rc_pane_.top, rc_pane_.right, rc_pane_.bottom,
                         theme.card);
    }

    if (hits(rc_caption_))
        paint_caption(canvas, theme);

    // In Player mode the toolbar strip is gone; paint_toolbar then only
    // draws the scanning bar on the caption's bottom edge.
    if (hits(rc_toolbar_) || (player && app_->scanning() && hits(rc_caption_)))
        paint_toolbar(canvas, theme);

    if (show_library) {
        // Pane header + track list.
        if (hits(rc_pane_header_))
            paint_pane_header(canvas, theme);
        const RECT list_bounds = track_list_.bounds();
        if (hits(list_bounds)) {
            const TrackListEmptyState empty = compute_empty_state();
            const PlayerState player_state = app_->player_state();
            const bool exp = app_->explorer_mode();
            const bool radio = app_->view_mode() == ViewMode::Radio;
            const bool radio_search = app_->view_mode() == ViewMode::RadioSearch;
            const bool youtube = app_->view_mode() == ViewMode::YouTubePlaylist;
            const bool youtube_search = app_->view_mode() == ViewMode::YouTubeSearch;
            const bool recommended_view = app_->view_mode() == ViewMode::Recommended;
            const bool saved_playlist_view =
                app_->view_mode() == ViewMode::SavedPlaylist && !exp;
            const int sort_column =
                radio ? app_->radio_sort_column()
                      : (radio_search || recommended_view
                             ? -1
                             : (youtube
                                    ? app_->youtube_sort_column()
                                    : (youtube_search
                                           ? -1
                                           : (exp ? app_->explorer_sort_column()
                                                  : (saved_playlist_view
                                                         ? app_->active_saved_playlist_sort_column()
                                                         : app_->settings().sort_column)))));
            const bool sort_desc =
                radio ? app_->radio_sort_desc()
                      : (radio_search || recommended_view
                             ? false
                             : (youtube
                                    ? app_->youtube_sort_desc()
                                    : (youtube_search
                                           ? false
                                           : (exp ? app_->explorer_sort_desc()
                                                  : (saved_playlist_view
                                                         ? app_->active_saved_playlist_sort_descending()
                                                         : app_->settings().sort_descending)))));
            track_list_.set_playing_phase(playing_phase_);
            track_list_.paint(canvas, theme, fonts_, *app_, sort_column, sort_desc,
                              hover_header_col_, player_state == PlayerState::Playing, empty,
                              app_, app_);
            if (show_empty_action())
                paint_empty_action(canvas, theme);
        }
    }

    if (player && hits(rc_now_playing_))
        paint_player_pane(canvas, theme);

    // Right playlist sidebar (full-width queue table in Player mode), then
    // left sidebar on top of the pane edge so its border stays crisp.
    if (playlist_visible() && hits(rc_playlist_)) {
        const bool queue_playing = app_->player_state() == PlayerState::Playing;
        int flash_index = -1;
        double flash_strength = 0.0;
        if (autoplay_flash_index_ >= 0 && autoplay_flash_until_ms_ != 0) {
            const ULONGLONG now = GetTickCount64();
            if (now < autoplay_flash_until_ms_) {
                flash_index = autoplay_flash_index_;
                flash_strength =
                    std::min(1.0, static_cast<double>(autoplay_flash_until_ms_ - now) / 1000.0);
            }
        }
        playlist_.paint(canvas, theme, fonts_, *app_, hover_id_ == ID_CLEAR_PLAYLIST,
                        pressed_id_ == ID_CLEAR_PLAYLIST && hover_id_ == ID_CLEAR_PLAYLIST,
                        queue_playing, playing_phase_,
                        hover_id_ == ID_SAVE_YOUTUBE_PREVIEW,
                        pressed_id_ == ID_SAVE_YOUTUBE_PREVIEW &&
                            hover_id_ == ID_SAVE_YOUTUBE_PREVIEW,
                        flash_index, flash_strength);
    }
    if (rc_sidebar_.right > rc_sidebar_.left && hits(rc_sidebar_)) {
        sidebar_.paint(canvas, theme, fonts_, hover_sidebar_);
    }
    // Options gear (UI §1/§9): on top of the toolbar strip (Library) or of
    // the queue panel header row (Player).
    if (rc_options_.right > rc_options_.left && hits(rc_options_))
        paint_options_gear(canvas, theme);
    // Right-splitter accent line lives outside the sidebar block: during a
    // right drag the dirty rect starts at the sidebar edge, so the sidebar
    // itself is not repainted but the line still must draw.
    if (playlist_visible() &&
        (hover_id_ == ID_SPLITTER_RIGHT || drag_ == DRAG_SPLITTER_RIGHT)) {
        canvas.round_fill(rc_playlist_.left - canvas.s(1), rc_playlist_.top,
                          rc_playlist_.left + canvas.s(1), rc_playlist_.bottom, canvas.s(1),
                          theme.accent);
    }
    // Left-splitter accent line, same treatment as the right one and also
    // outside the sidebar block so drag dirty rects keep drawing it.
    if (rc_sidebar_.right > rc_sidebar_.left &&
        (hover_id_ == ID_SPLITTER || drag_ == DRAG_SPLITTER)) {
        canvas.round_fill(rc_sidebar_.right - canvas.s(1), rc_sidebar_.top,
                          rc_sidebar_.right + canvas.s(1), rc_sidebar_.bottom, canvas.s(1),
                          theme.accent);
    }

    if (hits(rc_transport_)) {
        const bool show_volume_indicator =
            drag_ == DRAG_VOLUME ||
            (volume_indicator_until_ms_ != 0 && GetTickCount64() < volume_indicator_until_ms_);
        transport_.paint(canvas, theme, fonts_, app_->transport_state(), hover_transport_,
                         pressed_transport_, drag_ == DRAG_SEEK, drag_ == DRAG_VOLUME,
                         show_volume_indicator,
                         seek_drag_fraction_);
    }

    // Row-action tooltip on queue/recommended buttons (button hover only).
    bool drew_action_tip = false;
    if (playlist_visible() &&
        playlist_.hover_action() != PlaylistSidebar::ActionButton::None) {
        const std::wstring tip = playlist_.hover_action_tooltip(*app_);
        const RECT anchor = playlist_.hover_action_rect(*app_);
        if (!tip.empty() && anchor.right > anchor.left) {
            drew_action_tip = true;
            const SIZE ts = canvas.text_size(fonts_.small, tip);
            const int pad_x = canvas.s(8);
            const int pad_y = canvas.s(4);
            const int tw = static_cast<int>(ts.cx) + pad_x * 2;
            const int th = static_cast<int>(ts.cy) + pad_y * 2;
            // Position against the full client area (never the dirty clip):
            // a partial repaint under the tooltip (row hover / playback tick)
            // must redraw the tooltip at the same window position, not clamp
            // a relocated copy into the dirty band (duplicate/stale tooltip).
            const int min_left = canvas.s(4);
            const int max_left = std::max(min_left, width - tw - canvas.s(4));
            const int anchor_cx = (anchor.left + anchor.right) / 2;
            const int left = std::clamp(anchor_cx - tw / 2, min_left, max_left);
            int top = static_cast<int>(anchor.bottom) + canvas.s(4);
            if (top + th > height - canvas.s(4))
                top = static_cast<int>(anchor.top) - canvas.s(4) - th;
            top = std::max(top, canvas.s(4));
            canvas.boxed(left, top, left + tw, top + th, canvas.s(6), theme.card,
                         theme.border);
            RECT tt{ left + pad_x, top, left + tw - pad_x, top + th };
            canvas.text(fonts_.small, tip, tt, DT_LEFT | DT_VCENTER, theme.text);
        }
    }

    // Full song title tooltip: delayed show, hides on mouse movement/leave.
    if (tooltip_visible_ && !tooltip_text_.empty() && drag_ == DRAG_NONE &&
        !list_pressed_ && app_) {
        const std::wstring& row_title = tooltip_text_;
        if (!row_title.empty()) {
            const int pad_x = canvas.s(8);
            const int pad_y = canvas.s(4);
            const int max_w = std::max(canvas.s(100),
                                       std::min(width - canvas.s(24), canvas.s(520)));
            std::vector<std::wstring> lines;
            size_t start = 0;
            while (start < row_title.size() && lines.size() < 6) {
                while (start < row_title.size() && row_title[start] == L' ')
                    ++start;
                if (start >= row_title.size())
                    break;
                size_t end = start;
                size_t last_break = std::wstring::npos;
                while (end < row_title.size()) {
                    if (row_title[end] == L' ')
                        last_break = end;
                    const std::wstring candidate = row_title.substr(start, end - start + 1);
                    if (end > start &&
                        canvas.text_size(fonts_.small, candidate).cx > max_w)
                        break;
                    ++end;
                }
                if (end < row_title.size() && last_break != std::wstring::npos &&
                    last_break > start)
                    end = last_break + 1;
                lines.push_back(row_title.substr(start, end - start));
                while (!lines.back().empty() && lines.back().back() == L' ')
                    lines.back().pop_back();
                start = end;
            }
            int text_w = 0;
            for (const std::wstring& line : lines)
                text_w = std::max(text_w, static_cast<int>(
                                               canvas.text_size(fonts_.small, line).cx));
            const SIZE line_sz = canvas.text_size(fonts_.small, L"Ag");
            const int line_h = static_cast<int>(line_sz.cy) + canvas.s(2);
            const int tw = text_w + pad_x * 2;
            const int th = line_h * static_cast<int>(lines.size()) + pad_y * 2;
            // Same window-anchored positioning as the action tooltip: dirty
            // rects only clip the redraw; they never move the popup.
            const int min_left = canvas.s(4);
            const int max_left = std::max(min_left, width - tw - canvas.s(4));
            const int left =
                std::clamp(static_cast<int>(tooltip_cursor_pt_.x) + canvas.s(14), min_left,
                           max_left);
            int top = static_cast<int>(tooltip_cursor_pt_.y) + canvas.s(20);
            if (top + th > height - canvas.s(4))
                top = static_cast<int>(tooltip_cursor_pt_.y) - th - canvas.s(10);
            top = std::clamp(top, canvas.s(4),
                             std::max(canvas.s(4), height - th - canvas.s(4)));
            canvas.boxed(left, top, left + tw, top + th, canvas.s(6), theme.card,
                         theme.border);
            for (size_t i = 0; i < lines.size(); ++i) {
                RECT tr{ left + pad_x, top + pad_y + static_cast<int>(i) * line_h,
                         left + tw - pad_x,
                         top + pad_y + static_cast<int>(i + 1) * line_h };
                canvas.text(fonts_.small, lines[i], tr, DT_LEFT | DT_VCENTER, theme.text);
            }
        }
    }

    canvas.end(static_cast<int>(clip.left), static_cast<int>(clip.top));
}

// ---------------------------------------------------------------------------
// Hit testing and input
// ---------------------------------------------------------------------------

int MainWindow::control_at(POINT pt) const
{
    if (!app_)
        return ID_NONE;
    if (rc_caption_mode_.right > rc_caption_mode_.left && point_in(rc_caption_mode_, pt))
        return ID_TOGGLE_PLAYER;
    if (point_in(rc_splitter_, pt))
        return ID_SPLITTER;
    if (playlist_visible() && point_in(rc_playlist_splitter_, pt))
        return ID_SPLITTER_RIGHT;
    if (point_in(rc_btn_add_, pt))
        return ID_ADD_FOLDER;
    if (point_in(rc_btn_rescan_, pt))
        return ID_RESCAN;
    // YouTube mode dropdown / magnifier inside the search field win over
    // the search-field hit test below.
    if (point_in(rc_yt_toggle_, pt))
        return ID_YOUTUBE_KIND;
    if (point_in(rc_search_go_, pt))
        return ID_SEARCH_GO;
    if (point_in(rc_search_, pt)) {
        if (!search_box_text().empty() && point_in(rc_search_clear_, pt))
            return ID_SEARCH_CLEAR;
        return ID_NONE;
    }
    if (point_in(rc_options_, pt))
        return ID_OPTIONS;
    if (app_->lightapo().installed && rc_chip_.right > rc_chip_.left && point_in(rc_chip_, pt))
        return ID_CHIP;
    if (playlist_visible() && playlist_.header_action_rect().right >
                                     playlist_.header_action_rect().left &&
        point_in(playlist_.header_action_rect(), pt)) {
        return ID_SAVE_YOUTUBE_PREVIEW;
    }
    if (can_go_back() && point_in(rc_back_, pt))
        return ID_BACK;
    if (can_go_forward() && point_in(rc_forward_, pt))
        return ID_FORWARD;
    if (point_in(rc_header_refresh_, pt))
        return ID_SEARCH_REFRESH;
    if (point_in(rc_header_action1_, pt))
        return ID_HEADER_ACTION1;
    if (point_in(rc_header_action2_, pt))
        return ID_HEADER_ACTION2;
    if (point_in(rc_toggle_library_, pt))
        return ID_TOGGLE_LIBRARY;
    if (point_in(rc_toggle_explorer_, pt))
        return ID_TOGGLE_EXPLORER;
    if (playlist_visible() && app_->queue_count() > 0 && point_in(playlist_.clear_rect(), pt))
        return ID_CLEAR_PLAYLIST;
    if (show_empty_action() && point_in(rc_empty_action_, pt))
        return ID_EMPTY_ACTION;
    return ID_NONE;
}

int MainWindow::crumb_at_point(POINT pt) const
{
    if (!app_ || crumbs_.empty() || !point_in(rc_pane_header_, pt))
        return -1;
    for (const CrumbRect& crumb : crumbs_) {
        if (point_in(crumb.rect, pt))
            return static_cast<int>(crumb.index);
    }
    return -1;
}

void MainWindow::activate_control(int id)
{
    if (!app_)
        return;
    lm_log(L"ui", L"command id=" + std::to_wstring(id));
    switch (id) {
    case ID_ADD_FOLDER:
        app_->add_folder_dialog();
        break;
    case ID_EMPTY_ACTION:
        if (!app_->main_view_error().empty())
            app_->retry_current_view();
        else
            app_->add_folder_dialog();
        break;
    case ID_RESCAN:
        app_->rescan();
        break;
    case ID_SEARCH_CLEAR:
        set_search_focus(true);
        if (app_->youtube_view_active()) {
            app_->set_youtube_query(std::wstring());
            on_filter_edited();
        } else if (app_->radio_view_active()) {
            app_->set_radio_query(std::wstring());
            on_filter_edited();
        } else {
            app_->clear_filter();
        }
        search_anchor_ = -1;
        search_caret_ = 0;
        break;
    case ID_CHIP:
        app_->open_lightapo();
        break;
    case ID_OPTIONS:
        app_->flush_pending_saves();
        app_->show_options_dialog();
        break;
    case ID_TOGGLE_PLAYER:
        app_->set_player_mode(!app_->player_mode());
        return;
    case ID_HEADER_ACTION1: {
        const ViewMode mode = app_->view_mode();
        if (mode == ViewMode::Radio && app_->radio_user_view()) {
            const int focus = track_list_.focus_row();
            const Track* track = (focus >= 0 && track_list_.is_selected(focus))
                                     ? app_->visible_track(focus)
                                     : nullptr;
            if (track) {
                std::wstring name;
                if (prompt_text(hwnd_, app_->theme(), L"Rename Radio", L"Station name",
                                track->title, L"Save", name)) {
                    app_->rename_user_radio(track->path, name);
                }
            }
        }
        break;
    }
    case ID_HEADER_ACTION2: {
        const ViewMode mode = app_->view_mode();
        if (mode == ViewMode::Radio && app_->radio_user_view()) {
            const int focus = track_list_.focus_row();
            const Track* track = (focus >= 0 && track_list_.is_selected(focus))
                                     ? app_->visible_track(focus)
                                     : nullptr;
            if (track &&
                confirm_dialog(hwnd_, app_->theme(), L"Remove from Liked Radios",
                               L"Remove \"" + track->title + L"\" from Liked Radios?")) {
                app_->remove_user_radio(track->path);
            }
        }
        break;
    }
    case ID_CLEAR_PLAYLIST:
        app_->clear_queue();
        break;
    case ID_SAVE_YOUTUBE_PREVIEW:
        if (app_->view_mode() == ViewMode::YouTubePlaylist && app_->youtube_preview_active())
            app_->save_youtube_preview();
        break;
    case ID_TOGGLE_LIBRARY:
        if (app_->view_mode() == ViewMode::Radio || app_->radio_active()) {
            app_->open_radio_all();
            break;
        }
        if (app_->view_mode() == ViewMode::YouTubePlaylist ||
            app_->view_mode() == ViewMode::YouTubeSearch) {
            app_->set_view_all();
            break;
        }
        if (app_->explorer_mode())
            app_->set_explorer_view(false);
        break;
    case ID_TOGGLE_EXPLORER:
        if (app_->view_mode() == ViewMode::Radio || app_->radio_active()) {
            app_->open_radio_all();
            break;
        }
        if (!app_->explorer_mode())
            app_->set_explorer_view(true);
        break;
    case ID_SEARCH_GO:
        if (app_->youtube_view_active()) {
            const std::wstring query = app_->youtube_query();
            set_search_focus(false);
            app_->start_youtube_search(query);
        } else if (app_->radio_view_active()) {
            set_search_focus(false);
            app_->start_radio_search(app_->radio_query());
        } else {
            play_selected();
        }
        break;
    case ID_SEARCH_REFRESH:
        // Search again with a fresh network query (bypasses the
        // last-search result cache); focus stays in the search box.
        if (app_->youtube_view_active())
            app_->start_youtube_search(app_->youtube_query());
        else if (app_->radio_view_active())
            app_->start_radio_search(app_->radio_query());
        break;
    case ID_YOUTUBE_KIND: {
        const bool songs_now = app_->youtube_search_songs();
        std::vector<ThemedMenuSpec> specs = {
            { L"Songs", ID_YOUTUBE_SONGS, false, songs_now },
            { L"Playlists", ID_YOUTUBE_PLAYLISTS, false, !songs_now },
        };
        POINT pt{ rc_yt_toggle_.left, rc_yt_toggle_.bottom + s(4) };
        ClientToScreen(hwnd_, &pt);
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), pt, specs);
        if (cmd == ID_YOUTUBE_SONGS || cmd == ID_YOUTUBE_PLAYLISTS) {
            app_->set_youtube_search_kind(cmd == ID_YOUTUBE_SONGS
                                              ? YouTubeSearchKind::Songs
                                              : YouTubeSearchKind::Playlists);
            refresh_header_actions();
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    }
    case ID_YOUTUBE_SONGS:
        app_->set_youtube_search_kind(YouTubeSearchKind::Songs);
        refresh_header_actions();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case ID_YOUTUBE_PLAYLISTS:
        app_->set_youtube_search_kind(YouTubeSearchKind::Playlists);
        refresh_header_actions();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case ID_BACK:
        go_history(-1);
        break;
    case ID_FORWARD:
        go_history(1);
        break;
    default:
        break;
    }
}

void MainWindow::perform_upnext_reveal()
{
    if (!app_)
        return;
    app_->show_queue_sidebar();
    if (app_->autoplay_size() > 0 && app_->autoplay_collapsed())
        app_->set_autoplay_collapsed(false);
    playlist_.reveal_autoplay(app_->queue_count(), app_->queue_current_index());
    autoplay_flash_index_ = 0;
    autoplay_flash_until_ms_ = GetTickCount64() + 1000;
    sync_timer_interval();
    invalidate_playlist();
}

bool MainWindow::consume_upnext_pending_click(ULONGLONG now)
{
    if (!app_ || upnext_click_deadline_ms_ == 0 || now < upnext_click_deadline_ms_)
        return false;
    upnext_click_deadline_ms_ = 0;
    if (!app_->transport_state().up_next.empty())
        perform_upnext_reveal();
    sync_timer_interval();
    return true;
}

void MainWindow::activate_transport(TransportControl control, POINT pt)
{
    (void)pt;
    if (!app_)
        return;
    if (control != TransportControl::UpNext)
        upnext_click_deadline_ms_ = 0;
    switch (control) {
    case TransportControl::Prev: app_->prev_track(); break;
    case TransportControl::PlayPause: app_->toggle_play_pause(); break;
    case TransportControl::Next: app_->next_track(); break;
    case TransportControl::Shuffle: app_->toggle_shuffle(); break;
    case TransportControl::Repeat: app_->cycle_repeat(); break;
    case TransportControl::Queue:
        if (!app_->player_mode())
            app_->toggle_playlist_sidebar();
        break;
    case TransportControl::UpNext: {
        if (app_->autoplay_size() == 0) {
            perform_upnext_reveal();
            break;
        }
        // Defer the single-click reveal until the double-click window closes
        // so a double click plays the recommendation without flashing first.
        const DWORD dbl = std::max<DWORD>(200, GetDoubleClickTime());
        upnext_click_deadline_ms_ = GetTickCount64() + dbl;
        sync_timer_interval();
        break;
    }
    default: break;
    }
}

void MainWindow::ensure_mouse_tracking()
{
    if (mouse_tracking_ || !hwnd_)
        return;
    TRACKMOUSEEVENT track{};
    track.cbSize = sizeof(track);
    track.dwFlags = TME_LEAVE;
    track.hwndTrack = hwnd_;
    if (TrackMouseEvent(&track))
        mouse_tracking_ = true;
}

void MainWindow::hide_song_tooltip()
{
    if (tooltip_visible_ && hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
    tooltip_visible_ = false;
    tooltip_hide_at_ms_ = 0;
}

void MainWindow::clear_song_tooltip()
{
    hide_song_tooltip();
    tooltip_has_target_ = false;
    tooltip_key_.clear();
    tooltip_text_.clear();
    tooltip_show_at_ms_ = 0;
    tooltip_anchor_pt_ = POINT{};
}

void MainWindow::update_song_tooltip_target(POINT pt)
{
    if (!app_ || drag_ != DRAG_NONE || list_pressed_ ||
        (playlist_visible() &&
         playlist_.hover_action() != PlaylistSidebar::ActionButton::None)) {
        clear_song_tooltip();
        return;
    }
    const Track* track = nullptr;
    const wchar_t* prefix = L"";
    if (playlist_visible() && hover_playlist_row_ >= 0 &&
        static_cast<size_t>(hover_playlist_row_) < app_->queue_count()) {
        track = app_->queue_track(static_cast<size_t>(hover_playlist_row_));
        prefix = L"q:";
    } else if (playlist_visible() && playlist_.hover_autoplay() >= 0 &&
               static_cast<size_t>(playlist_.hover_autoplay()) < app_->autoplay_size()) {
        track = app_->autoplay_track_at(static_cast<size_t>(playlist_.hover_autoplay()));
        prefix = L"qa:";
    } else if (hover_row_ >= 0 && static_cast<size_t>(hover_row_) < app_->row_count()) {
        track = app_->visible_track(hover_row_);
        prefix = L"m:";
    } else if (hover_autoplay_row_ >= 0 &&
               static_cast<size_t>(hover_autoplay_row_) < app_->autoplay_size()) {
        track = app_->autoplay_track_at(static_cast<size_t>(hover_autoplay_row_));
        prefix = L"ma:";
    }
    if (!track || track->path.empty()) {
        clear_song_tooltip();
        return;
    }
    const std::wstring title = track_display_title(*track);
    if (title.empty()) {
        clear_song_tooltip();
        return;
    }
    const std::wstring key = std::wstring(prefix) + track->path;
    const ULONGLONG now = GetTickCount64();
    constexpr int kTooltipDelayMs = 450;
    if (!tooltip_has_target_ || key != tooltip_key_) {
        hide_song_tooltip();
        tooltip_has_target_ = true;
        tooltip_key_ = key;
        tooltip_text_ = title;
        tooltip_anchor_pt_ = pt;
        tooltip_show_at_ms_ = now + kTooltipDelayMs;
        sync_timer_interval();
        return;
    }
    // Same row: any actual mouse movement hides the tooltip and restarts the
    // delay; a stationary cursor shows it after the standard delay.
    const int dx = std::abs(static_cast<int>(pt.x) - static_cast<int>(tooltip_anchor_pt_.x));
    const int dy = std::abs(static_cast<int>(pt.y) - static_cast<int>(tooltip_anchor_pt_.y));
    if (dx > 3 || dy > 3) {
        if (tooltip_visible_)
            hide_song_tooltip();
        tooltip_anchor_pt_ = pt;
        tooltip_show_at_ms_ = now + kTooltipDelayMs;
        sync_timer_interval();
    }
}

void MainWindow::tick_song_tooltip(ULONGLONG now)
{
    if (!tooltip_has_target_ || tooltip_text_.empty()) {
        if (tooltip_visible_)
            hide_song_tooltip();
        return;
    }
    if (tooltip_visible_) {
        if (tooltip_hide_at_ms_ != 0 && now >= tooltip_hide_at_ms_) {
            // Auto-hide after the standard display window; re-hover/move shows
            // it again after a fresh delay.
            clear_song_tooltip();
        }
        return;
    }
    if (tooltip_show_at_ms_ != 0 && now >= tooltip_show_at_ms_ && drag_ == DRAG_NONE &&
        !list_pressed_) {
        tooltip_visible_ = true;
        tooltip_cursor_pt_ = tooltip_anchor_pt_;
        tooltip_hide_at_ms_ = now + 6000;
        tooltip_show_at_ms_ = 0;
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::update_hover(POINT pt)
{
    if (!app_)
        return;
    hover_pt_ = pt;
    if (drag_ != DRAG_NONE || list_pressed_) {
        clear_song_tooltip();
        return;
    }

    const int new_caption = caption_button_at(pt);
    if (new_caption != caption_hover_) {
        caption_hover_ = new_caption;
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_caption_, FALSE);
    }

    const int new_id = control_at(pt);
    if (new_id != hover_id_) {
        invalidate_for_control(hover_id_);
        invalidate_for_control(new_id);
        hover_id_ = new_id;
    }

    // Header breadcrumb segments.
    const int new_crumb = crumb_at_point(pt);
    if (new_crumb != hover_crumb_) {
        hover_crumb_ = new_crumb;
        InvalidateRect(hwnd_, &rc_pane_header_, FALSE);
        if (hover_crumb_ != -1) {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd_;
            TrackMouseEvent(&track);
        }
    }

    // Sidebar.
    SidebarHit sh = sidebar_.hit_test(pt);
    if (sh.kind != hover_sidebar_.kind || sh.root != hover_sidebar_.root ||
        sh.child != hover_sidebar_.child || sh.playlist != hover_sidebar_.playlist ||
        sh.youtube != hover_sidebar_.youtube || sh.last_source != hover_sidebar_.last_source ||
        sh.last_index != hover_sidebar_.last_index || sh.fav_group != hover_sidebar_.fav_group ||
        sh.smart_kind != hover_sidebar_.smart_kind || sh.smart_index != hover_sidebar_.smart_index) {
        const SidebarHit old_hover = hover_sidebar_;
        hover_sidebar_ = sh;
        if (hwnd_) {
            const RECT old_rect = sidebar_.row_rect_for_hit(old_hover);
            const RECT new_rect = sidebar_.row_rect_for_hit(sh);
            const bool old_row = old_rect.right > old_rect.left && old_rect.bottom > old_rect.top;
            const bool new_row = new_rect.right > new_rect.left && new_rect.bottom > new_rect.top;
            const bool tab_or_button =
                sh.kind == SidebarHit::TabLocal || sh.kind == SidebarHit::TabRadio ||
                sh.kind == SidebarHit::TabYouTube || sh.kind == SidebarHit::YouTubeAdd ||
                sh.kind == SidebarHit::PlaylistsAdd || sh.kind == SidebarHit::AddFolder ||
                sh.kind == SidebarHit::RadioAdd || sh.kind == SidebarHit::LastSearchClear ||
                old_hover.kind == SidebarHit::TabLocal || old_hover.kind == SidebarHit::TabRadio ||
                old_hover.kind == SidebarHit::TabYouTube ||
                old_hover.kind == SidebarHit::YouTubeAdd ||
                old_hover.kind == SidebarHit::PlaylistsAdd ||
                old_hover.kind == SidebarHit::AddFolder || old_hover.kind == SidebarHit::RadioAdd ||
                old_hover.kind == SidebarHit::LastSearchClear;
            if (tab_or_button || (old_hover.kind != SidebarHit::None && !old_row) ||
                (sh.kind != SidebarHit::None && !new_row)) {
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            } else {
                if (old_row)
                    InvalidateRect(hwnd_, &old_rect, FALSE);
                if (new_row)
                    InvalidateRect(hwnd_, &new_rect, FALSE);
            }
        }
    }
    const bool sidebar_scroll_hot =
        point_in(rc_sidebar_, pt) && (sidebar_.thumb_hit(pt) || sidebar_.scrollbar_track_hit(pt));
    if (sidebar_scroll_hot != sidebar_scrollbar_hot_ ||
        drag_ == DRAG_SIDEBAR_THUMB) {
        sidebar_scrollbar_hot_ = sidebar_scroll_hot;
        sidebar_.set_scrollbar_active(sidebar_scroll_hot,
                                       drag_ == DRAG_SIDEBAR_THUMB);
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
    }

    // Transport.
    const TransportControl tc = transport_.hit_test(pt, app_->transport_state());
    if (tc != hover_transport_) {
        hover_transport_ = tc;
        invalidate_transport();
    }

    // Track list (rows, header, scrollbar, trailing autoplay section).
    const size_t count = app_->row_count();
    const TrackListHit hit = track_list_.hit_test(pt, count);
    const int new_row = hit.kind == TrackListHit::Row ? hit.row : -1;
    const int new_list_autoplay_row = hit.kind == TrackListHit::AutoplayRow ? hit.row : -1;
    const bool new_list_autoplay_header =
        hit.kind == TrackListHit::AutoplayHeader || hit.kind == TrackListHit::AutoplayToggle;
    const bool new_list_autoplay_like =
        new_list_autoplay_row >= 0 && track_list_.autoplay_like_button_at(pt) >= 0;
    const bool hot_scroll =
        hit.kind == TrackListHit::Scrollbar || hit.kind == TrackListHit::ScrollTrack;
    const bool hot_hscroll =
        hit.kind == TrackListHit::HScrollbar || hit.kind == TrackListHit::HScrollTrack;
    if (hot_hscroll != hscroll_hot_) {
        hscroll_hot_ = hot_hscroll;
        track_list_.set_hscroll_active(hot_hscroll, drag_ == DRAG_LIST_HSCROLL);
        if (hwnd_)
            invalidate_list();
    }
    const bool autoplay_hover_changed =
        new_list_autoplay_row != hover_autoplay_row_ ||
        new_list_autoplay_header != hover_autoplay_header_ ||
        new_list_autoplay_like != hover_autoplay_like_;
    if (new_row != hover_row_ || hot_scroll != scrollbar_hot_ || autoplay_hover_changed) {
        const int old_row = hover_row_;
        const bool old_hot_scroll = scrollbar_hot_;
        hover_row_ = new_row;
        scrollbar_hot_ = hot_scroll;
        hover_autoplay_row_ = new_list_autoplay_row;
        hover_autoplay_header_ = new_list_autoplay_header;
        hover_autoplay_like_ = new_list_autoplay_like;
        track_list_.set_hover(new_row);
        track_list_.set_hover_autoplay(new_list_autoplay_row);
        track_list_.set_hover_autoplay_header(new_list_autoplay_header);
        track_list_.set_scrollbar_active(hot_scroll, drag_ == DRAG_LIST_THUMB);
        if (new_row != old_row) {
            for (int row : { old_row, new_row }) {
                if (row < 0)
                    continue;
                const RECT rr = track_list_.row_rect(row);
                if (hwnd_)
                    InvalidateRect(hwnd_, &rr, FALSE);
            }
            if (old_row < 0 && new_row < 0)
                invalidate_list();
        }
        if (autoplay_hover_changed)
            invalidate_list();
        if (hot_scroll != old_hot_scroll && hwnd_) {
            const RECT rows_r = track_list_.rows_rect();
            const RECT content = track_list_.rows_content_rect();
            const RECT gutter{ content.right, rows_r.top, rows_r.right, rows_r.bottom };
            InvalidateRect(hwnd_, &gutter, FALSE);
        }
    }
    const int resize_target =
        fixed_columns_view() ? -1 : track_list_.column_resize_target_at(pt);
    const int new_col =
        hit.kind == TrackListHit::Header && resize_target < 0 ? hit.column : -1;
    if (new_col != hover_header_col_) {
        hover_header_col_ = new_col;
        if (hwnd_) {
            const RECT head = track_list_.header_rect();
            InvalidateRect(hwnd_, &head, FALSE);
        }
    }

    // Playlist sidebar (rows, scrollbar, row-action buttons).
    int new_playlist_row = -1;
    int new_autoplay_row = -1;
    bool playlist_hot_scroll = false;
    PlaylistSidebar::ActionButton new_action = PlaylistSidebar::ActionButton::None;
    int new_action_row = -1;
    bool new_action_autoplay = false;
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        const PlaylistHit ph = playlist_.hit_test(pt, app_->queue_count());
        if (ph.kind == PlaylistHit::Row)
            new_playlist_row = ph.row;
        else if (ph.kind == PlaylistHit::AutoplayRow)
            new_autoplay_row = ph.row;
        playlist_hot_scroll =
            ph.kind == PlaylistHit::Scrollbar || ph.kind == PlaylistHit::ScrollTrack;
        const size_t qcount = app_->queue_count();
        const int add_auto = playlist_.autoplay_add_button_at(pt, *app_);
        const int save_auto = playlist_.autoplay_like_button_at(pt, *app_);
        const int save_queue = playlist_.like_button_row_at(pt, *app_, qcount);
        if (add_auto >= 0) {
            new_action = PlaylistSidebar::ActionButton::AddToQueue;
            new_action_row = add_auto;
            new_action_autoplay = true;
        } else if (save_auto >= 0) {
            new_action = PlaylistSidebar::ActionButton::Save;
            new_action_row = save_auto;
            new_action_autoplay = true;
        } else if (save_queue >= 0) {
            new_action = PlaylistSidebar::ActionButton::Save;
            new_action_row = save_queue;
            new_action_autoplay = false;
        }
    }
    const bool action_changed =
        new_action != playlist_.hover_action() ||
        new_action_row != playlist_.hover_action_row() ||
        new_action_autoplay != playlist_.hover_action_autoplay();
    if (action_changed) {
        playlist_.set_hover_action(new_action, new_action_row, new_action_autoplay);
        if (hwnd_ && playlist_visible()) {
            // Repaint only the queue rows plus the tooltip band below them
            // instead of the whole window on every action-button hover move.
            const RECT rows_r = playlist_.rows_rect();
            if (rows_r.right > rows_r.left && rows_r.bottom > rows_r.top) {
                RECT dirty = rows_r;
                dirty.bottom = std::min<LONG>(rc_playlist_.bottom, rows_r.bottom + s(34));
                InvalidateRect(hwnd_, &dirty, FALSE);
            } else {
                invalidate_playlist();
            }
        } else {
            invalidate_playlist();
        }
    }
    if (new_playlist_row != hover_playlist_row_ ||
        new_autoplay_row != playlist_.hover_autoplay() ||
        playlist_hot_scroll != playlist_scrollbar_hot_) {
        const int old_row = hover_playlist_row_;
        const int old_autoplay = playlist_.hover_autoplay();
        const bool old_hot_scroll = playlist_scrollbar_hot_;
        hover_playlist_row_ = new_playlist_row;
        playlist_scrollbar_hot_ = playlist_hot_scroll;
        playlist_.set_hover(new_playlist_row);
        playlist_.set_hover_autoplay(new_autoplay_row);
        playlist_.set_scrollbar_active(playlist_hot_scroll, drag_ == DRAG_PLAYLIST_THUMB);
        if (hwnd_ && playlist_visible()) {
            const RECT old_q = playlist_.queue_row_rect(old_row);
            const RECT new_q = playlist_.queue_row_rect(new_playlist_row);
            const RECT old_a = playlist_.autoplay_row_rect(old_autoplay);
            const RECT new_a = playlist_.autoplay_row_rect(new_autoplay_row);
            auto valid = [](const RECT& r) { return r.right > r.left && r.bottom > r.top; };
            const bool old_q_missing = old_row >= 0 && !valid(old_q);
            const bool new_q_missing = new_playlist_row >= 0 && !valid(new_q);
            const bool old_a_missing = old_autoplay >= 0 && !valid(old_a);
            const bool new_a_missing = new_autoplay_row >= 0 && !valid(new_a);
            if (old_q_missing || new_q_missing || old_a_missing || new_a_missing) {
                const RECT rows_r = playlist_.rows_rect();
                if (valid(rows_r))
                    InvalidateRect(hwnd_, &rows_r, FALSE);
                else
                    invalidate_playlist();
            } else {
                for (const RECT& r : { old_q, new_q, old_a, new_a })
                    if (valid(r))
                        InvalidateRect(hwnd_, &r, FALSE);
                if (old_hot_scroll != playlist_hot_scroll) {
                    const RECT rows_r = playlist_.rows_rect();
                    if (valid(rows_r))
                        InvalidateRect(hwnd_, &rows_r, FALSE);
                }
            }
        } else {
            invalidate_playlist();
        }
    }

    update_song_tooltip_target(pt);
    ensure_mouse_tracking();
}

void MainWindow::reset_interaction_state(unsigned flags)
{
    if (flags & (kResetHoverAll | kResetWidgetHover | kResetPlaylistHover |
                 kResetSidebarRowHover | kResetListPress))
        clear_song_tooltip();
    if (flags & kResetPressed) {
        if (caption_pressed_ != 0 && hwnd_) {
            caption_pressed_ = 0;
            InvalidateRect(hwnd_, &rc_caption_, FALSE);
        }
    }
    if (flags & kResetHoverAll) {
        if (caption_hover_ != 0 && hwnd_) {
            caption_hover_ = 0;
            InvalidateRect(hwnd_, &rc_caption_, FALSE);
        }
    }
    if (flags & kResetListPress)
        cancel_list_press();
    if (flags & kResetReleaseCapture) {
        if (GetCapture() == hwnd_)
            ReleaseCapture();
    }
    if (flags & kResetListPressFlags) {
        list_pressed_ = false;
        marquee_active_ = false;
    }
    if (flags & kResetMouseTracking)
        mouse_tracking_ = false;
    if (flags & kResetHoverId)
        hover_id_ = ID_NONE;
    if (flags & kResetTransportHover)
        hover_transport_ = TransportControl::None;
    if (flags & kResetSidebarRowHover) {
        hover_sidebar_ = SidebarHit{};
        hover_row_ = -1;
        hover_autoplay_row_ = -1;
        hover_autoplay_header_ = false;
        hover_autoplay_like_ = false;
        track_list_.set_hover_autoplay(-1);
        track_list_.set_hover_autoplay_header(false);
        hover_header_col_ = -1;
    }
    if (flags & kResetPlaylistRowHover) {
        hover_playlist_row_ = -1;
        playlist_.set_hover_action(PlaylistSidebar::ActionButton::None, -1, false);
    }
    if (flags & kResetCrumbAndScrollHot) {
        hover_crumb_ = -1;
        scrollbar_hot_ = false;
        playlist_scrollbar_hot_ = false;
        sidebar_scrollbar_hot_ = false;
    }
    if (flags & kResetPressed) {
        pressed_id_ = ID_NONE;
        pressed_transport_ = TransportControl::None;
    }
    if (flags & kResetPressedId)
        pressed_id_ = ID_NONE;
    if (flags & (kResetDrag | kResetDragMode)) {
        if (drag_ == DRAG_SPLITTER && app_)
            app_->set_sidebar_width(sidebar_w_logical_);
        else if (drag_ == DRAG_SPLITTER_RIGHT && app_)
            app_->set_playlist_sidebar_width(playlist_w_logical_);
    }
    if (flags & kResetDrag) {
        if (hwnd_)
            KillTimer(hwnd_, 8);
        autoscroll_held_ = false;
        if (drag_ == DRAG_SIDEBAR_PLAYLIST)
            sidebar_.set_playlist_drag(false, false, -1, -1);
        search_select_dragging_ = false;
        drag_ = DRAG_NONE;
        drag_column_ = -1;
        playlist_drag_started_ = false;
        playlist_drop_index_ = -1;
        sidebar_playlist_drag_started_ = false;
        sidebar_playlist_drag_from_ = -1;
        sidebar_playlist_drag_drop_ = -1;
        sidebar_folder_drag_started_ = false;
        sidebar_folder_press_ctrl_ = false;
        sidebar_folder_press_hit_ = SidebarHit{};
        sidebar_folder_press_path_.clear();
        sidebar_folder_pre_drag_.clear();
    }
    if (flags & kResetDragMode)
        drag_ = DRAG_NONE;
    if (flags & kResetPlaylistDragVisual)
        playlist_.set_drag_state(false, -1, -1);
    if (flags & kResetSidebarHot)
        sidebar_scrollbar_hot_ = false;
    if (flags & kResetWidgetHover) {
        track_list_.set_hover(-1);
        track_list_.set_hover_autoplay(-1);
        track_list_.set_hover_autoplay_header(false);
        hover_autoplay_row_ = -1;
        hover_autoplay_header_ = false;
        hover_autoplay_like_ = false;
        playlist_.set_hover(-1);
        playlist_.set_hover_action(PlaylistSidebar::ActionButton::None, -1, false);
    }
    if (flags & kResetPlaylistHover) {
        playlist_.set_hover(-1);
        playlist_.set_hover_action(PlaylistSidebar::ActionButton::None, -1, false);
    }
    if (flags & kResetWidgetScrollbars) {
        track_list_.set_scrollbar_active(false, false);
        track_list_.set_hscroll_active(false, false);
        playlist_.set_scrollbar_active(false, false);
        sidebar_.set_scrollbar_active(false, false);
    }
}

// Text area inside the search field, shared by paint (text + caret) and
// click hit-testing so the caret lands where the user clicked.
RECT MainWindow::search_text_rect() const
{
    RECT tr{ rc_search_.left + s(38), rc_search_.top, rc_search_.right - s(34),
             rc_search_.bottom };
    const bool go_field = rc_search_go_.right > rc_search_go_.left;
    if (go_field) {
        if (rc_search_divider_.right > rc_search_divider_.left)
            tr.left = rc_search_divider_.right + s(12);
        else
            tr.left = rc_search_.left + s(16);
        tr.right = rc_search_clear_.right > rc_search_.left
                       ? rc_search_clear_.left - s(8)
                       : rc_search_go_.left - s(8);
        tr.right = std::max(tr.right, tr.left);
    }
    return tr;
}

int MainWindow::search_caret_at(POINT pt) const
{
    const RECT tr = search_text_rect();
    const std::wstring& text = search_box_text();
    const int size = static_cast<int>(text.size());
    const int rel = pt.x - tr.left;
    if (rel <= 0 || size == 0)
        return 0;
    int caret = size;
    int prev_w = 0;
    for (int i = 1; i <= size; ++i) {
        const int w = text_measure(fonts_.subtitle, text.substr(0, static_cast<size_t>(i))).cx;
        if (w >= rel) {
            caret = (rel - prev_w) < (w - rel) ? i - 1 : i;
            break;
        }
        prev_w = w;
    }
    // Keep the caret on a UTF-16 boundary (never between surrogate halves).
    if (caret > 0 && caret < size && text[caret] >= 0xDC00 && text[caret] <= 0xDFFF &&
        text[caret - 1] >= 0xD800 && text[caret - 1] <= 0xDBFF)
        --caret;
    return caret;
}

bool MainWindow::search_selection(int& lo, int& hi) const
{
    lo = hi = 0;
    if (search_anchor_ < 0)
        return false;
    const int size = static_cast<int>(search_box_text().size());
    const int a = std::clamp(search_anchor_, 0, size);
    const int c = std::clamp(search_caret_, 0, size);
    lo = std::min(a, c);
    hi = std::max(a, c);
    return hi > lo;
}

void MainWindow::set_search_focus(bool focused)
{
    if (!focused)
        search_anchor_ = -1;
    if (search_focused_ == focused)
        return;
    search_focused_ = focused;
    if (focused) {
        search_caret_ = static_cast<int>(search_box_text().size());
        search_anchor_ = -1;
        search_caret_visible_ = true;
        search_caret_blink_deadline_ms_ = GetTickCount64() + search_caret_interval_ms();
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
}

void MainWindow::on_mouse_leave()
{
    clear_song_tooltip();
    if (drag_ == DRAG_LIST_MIDDLE && !autoscroll_held_) {
        cancel_list_autoscroll();
        return;
    }
    if (list_pressed_ || marquee_active_) {
        reset_interaction_state(kResetListPress | kResetReleaseCapture);
        invalidate_list();
    }
    reset_interaction_state(kResetMouseTracking);
    if (drag_ != DRAG_NONE)
        return;
    const bool had_caption = caption_hover_ != 0;
    const int had_id = hover_id_;
    const TransportControl had_transport = hover_transport_;
    const bool had_sidebar = hover_sidebar_.kind != SidebarHit::None;
    const int had_row = hover_row_;
    const bool had_autoplay_hover =
        hover_autoplay_row_ >= 0 || hover_autoplay_header_ || hover_autoplay_like_;
    const int had_header_col = hover_header_col_;
    const int had_playlist_row = hover_playlist_row_;
    const bool had_crumb = hover_crumb_ != -1;
    const bool had_list_scroll_hot = scrollbar_hot_;
    const bool had_playlist_scroll_hot = playlist_scrollbar_hot_;
    const bool had_sidebar_scroll_hot = sidebar_scrollbar_hot_;
    reset_interaction_state(kResetHoverAll | kResetWidgetHover | kResetWidgetScrollbars);
    if (!hwnd_)
        return;
    if (had_caption)
        InvalidateRect(hwnd_, &rc_caption_, FALSE);
    if (had_id != ID_NONE)
        invalidate_for_control(had_id);
    if (had_transport != TransportControl::None)
        invalidate_transport();
    if (had_sidebar || had_sidebar_scroll_hot)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
    if (had_crumb)
        InvalidateRect(hwnd_, &rc_pane_header_, FALSE);
    if (had_row >= 0) {
        const RECT rr = track_list_.row_rect(had_row);
        InvalidateRect(hwnd_, &rr, FALSE);
    }
    if (had_autoplay_hover)
        invalidate_list();
    if (had_header_col >= 0) {
        const RECT head = track_list_.header_rect();
        InvalidateRect(hwnd_, &head, FALSE);
    }
    if (had_list_scroll_hot) {
        const RECT rows_r = track_list_.rows_rect();
        const RECT content = track_list_.rows_content_rect();
        const RECT gutter{ content.right, rows_r.top, rows_r.right, rows_r.bottom };
        InvalidateRect(hwnd_, &gutter, FALSE);
    }
    if (had_playlist_row >= 0 || had_playlist_scroll_hot) {
        if (playlist_visible()) {
            const RECT rows_r = playlist_.rows_rect();
            if (rows_r.right > rows_r.left && rows_r.bottom > rows_r.top)
                InvalidateRect(hwnd_, &rows_r, FALSE);
            else
                invalidate_playlist();
        }
    }
}

MainWindow::SidebarRowKind MainWindow::classify_sidebar_row(const SidebarHit& hit) const
{
    switch (hit.kind) {
    case SidebarHit::AllTracks:
    case SidebarHit::Playlist:
    case SidebarHit::Root:
    case SidebarHit::Child:
    case SidebarHit::RadioUser:
    case SidebarHit::YouTubePlaylist:
        return SidebarRowKind::Playable;
    case SidebarHit::LastSearch:
        // YouTube playlist-search recent rows are content-only (B); YouTube
        // song-search and radio-search recent rows stay playable (A).
        return hit.last_source == 1 ? SidebarRowKind::ContentOnly
                                    : SidebarRowKind::Playable;
    case SidebarHit::SmartList:
    case SidebarHit::RadioGroupHeader:
        return SidebarRowKind::ContentOnly;
    case SidebarHit::LibraryHeader:
    case SidebarHit::PlaylistsHeader:
    case SidebarHit::FoldersHeader:
    case SidebarHit::MyRadiosHeader:
    case SidebarHit::RecentHeader:
    case SidebarHit::CountriesHeader:
    case SidebarHit::CategoriesHeader:
    case SidebarHit::FavsHeader:
    case SidebarHit::FavsGroupHeader:
    case SidebarHit::YouTubeHeader:
        return SidebarRowKind::Group;
    case SidebarHit::RadioDefault:
        return SidebarRowKind::Station;
    default:
        return SidebarRowKind::None;
    }
}

void MainWindow::open_sidebar_row(const SidebarHit& hit)
{
    if (!app_)
        return;
    playlist_active_ = false;
    switch (hit.kind) {
    case SidebarHit::AllTracks:
        if (app_->explorer_mode())
            app_->set_explorer_view(false);
        app_->set_view_all();
        break;
    case SidebarHit::Playlist:
        app_->open_saved_playlist(static_cast<int>(hit.playlist));
        break;
    case SidebarHit::Root:
        if (app_->explorer_mode()) {
            app_->explorer_open_root(hit.root);
        } else {
            app_->set_view_folder(static_cast<int64_t>(hit.root),
                                  prefixed_dir(sidebar_.root_path(hit.root)),
                                  sidebar_.root_name(hit.root));
        }
        break;
    case SidebarHit::Child:
        if (app_->explorer_mode()) {
            app_->explorer_enter_folder(sidebar_.child_path(hit.root, hit.child));
        } else {
            app_->set_view_folder(static_cast<int64_t>(hit.root),
                                  prefixed_dir(sidebar_.child_path(hit.root, hit.child)),
                                  sidebar_.child_name(hit.root, hit.child));
        }
        break;
    case SidebarHit::RadioUser:
        app_->open_user_radios();
        break;
    case SidebarHit::YouTubePlaylist:
        app_->open_youtube_playlist(static_cast<int>(hit.youtube));
        break;
    case SidebarHit::LastSearch:
        app_->open_last_search(hit.last_source, hit.last_index);
        set_search_focus(true);
        break;
    case SidebarHit::SmartList:
        app_->open_smart_list(hit.smart_kind);
        break;
    case SidebarHit::RadioGroupHeader:
        app_->open_radio_group_by_index(hit.fav_group);
        break;
    default:
        break;
    }
}

void MainWindow::play_sidebar_row_all(const SidebarHit& hit)
{
    if (!app_)
        return;
    const bool loading = app_->main_view_loading();
    const std::wstring error = app_->main_view_error();
    switch (hit.kind) {
    case SidebarHit::AllTracks: {
        const std::shared_ptr<const std::vector<Track>> snapshot = app_->library_snapshot();
        if (snapshot && !snapshot->empty()) {
            TabViewMemory origin;
            origin.kind = TabViewKind::AllTracks;
            origin.title = L"All Tracks";
            const int start = app_->settings().shuffle && snapshot->size() > 1
                                  ? app_->random_start_index(static_cast<int>(snapshot->size()))
                                  : 0;
            app_->play_tracks(*snapshot, start, &origin);
        }
        break;
    }
    case SidebarHit::Playlist: {
        app_->open_saved_playlist(static_cast<int>(hit.playlist));
        const int count = static_cast<int>(app_->row_count());
        if (count > 0) {
            const int start = app_->settings().shuffle && count > 1
                                  ? app_->random_start_index(count)
                                  : 0;
            app_->play_visible_rows({ start }, start);
        }
        break;
    }
    case SidebarHit::Root:
        app_->play_folder(sidebar_.root_path(hit.root));
        break;
    case SidebarHit::Child:
        app_->play_folder(sidebar_.child_path(hit.root, hit.child));
        break;
    case SidebarHit::RadioUser:
        app_->play_liked_radios();
        break;
    case SidebarHit::YouTubePlaylist: {
        app_->open_youtube_playlist(static_cast<int>(hit.youtube));
        const int count = static_cast<int>(app_->row_count());
        if (!loading && error.empty() && count > 0) {
            const int start = app_->settings().shuffle && count > 1
                                  ? app_->random_start_index(count)
                                  : 0;
            app_->play_visible_rows({ start }, start);
        }
        break;
    }
    case SidebarHit::LastSearch:
        if (hit.last_source != 1)
            app_->play_last_search(hit.last_source, hit.last_index);
        break;
    default:
        break;
    }
}

void MainWindow::toggle_sidebar_group(const SidebarHit& hit)
{
    if (!app_)
        return;
    switch (hit.kind) {
    case SidebarHit::LibraryHeader:
        sidebar_.toggle_section(SidebarSection::Library);
        break;
    case SidebarHit::PlaylistsHeader:
        sidebar_.toggle_section(SidebarSection::Playlists);
        break;
    case SidebarHit::FoldersHeader:
        sidebar_.toggle_section(SidebarSection::Folders);
        break;
    case SidebarHit::MyRadiosHeader:
        sidebar_.toggle_section(SidebarSection::MyRadios);
        break;
    case SidebarHit::RecentHeader:
        sidebar_.toggle_section(hit.last_source == 2 ? SidebarSection::RecentRadio
                                                     : SidebarSection::RecentYouTube);
        break;
    case SidebarHit::CountriesHeader:
        sidebar_.toggle_section(SidebarSection::Countries);
        break;
    case SidebarHit::CategoriesHeader:
        sidebar_.toggle_section(SidebarSection::Categories);
        break;
    case SidebarHit::FavsHeader:
        sidebar_.toggle_section(SidebarSection::Favs);
        break;
    case SidebarHit::FavsGroupHeader:
        sidebar_.toggle_section(hit.fav_group == 0   ? SidebarSection::FavsMtv
                                : hit.fav_group == 1 ? SidebarSection::FavsTatw
                                : hit.fav_group == 2 ? SidebarSection::FavsNumetal
                                : hit.fav_group == 3 ? SidebarSection::FavsPop
                                : hit.fav_group == 4 ? SidebarSection::FavsDnb
                                                     : SidebarSection::FavsLiquid);
        break;
    case SidebarHit::YouTubeHeader:
        sidebar_.toggle_section(SidebarSection::MyYouTube);
        break;
    default:
        return;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::expand_collapse_sidebar_row(const SidebarHit& hit, bool expand)
{
    if (!app_)
        return;
    auto set_section = [this, expand](SidebarSection section) {
        if (sidebar_.is_section_expanded(section) != expand)
            sidebar_.toggle_section(section);
    };
    switch (hit.kind) {
    case SidebarHit::LibraryHeader:
        set_section(SidebarSection::Library);
        break;
    case SidebarHit::PlaylistsHeader:
        set_section(SidebarSection::Playlists);
        break;
    case SidebarHit::FoldersHeader:
        set_section(SidebarSection::Folders);
        break;
    case SidebarHit::MyRadiosHeader:
        set_section(SidebarSection::MyRadios);
        break;
    case SidebarHit::RecentHeader:
        set_section(hit.last_source == 2 ? SidebarSection::RecentRadio
                                         : SidebarSection::RecentYouTube);
        break;
    case SidebarHit::CountriesHeader:
        set_section(SidebarSection::Countries);
        break;
    case SidebarHit::CategoriesHeader:
        set_section(SidebarSection::Categories);
        break;
    case SidebarHit::FavsHeader:
        set_section(SidebarSection::Favs);
        break;
    case SidebarHit::FavsGroupHeader:
        set_section(hit.fav_group == 0   ? SidebarSection::FavsMtv
                    : hit.fav_group == 1 ? SidebarSection::FavsTatw
                    : hit.fav_group == 2 ? SidebarSection::FavsNumetal
                    : hit.fav_group == 3 ? SidebarSection::FavsPop
                    : hit.fav_group == 4 ? SidebarSection::FavsDnb
                                         : SidebarSection::FavsLiquid);
        break;
    case SidebarHit::YouTubeHeader:
        set_section(SidebarSection::MyYouTube);
        break;
    case SidebarHit::RadioGroupHeader:
        if (sidebar_.is_radio_group_expanded(hit.fav_group) != expand)
            sidebar_.toggle_radio_group(hit.fav_group);
        break;
    case SidebarHit::Root:
        if (sidebar_.is_expanded(hit.root) != expand)
            sidebar_.set_expanded(hit.root, expand);
        break;
    case SidebarHit::Child:
        if (!expand && sidebar_.is_expanded(hit.root))
            sidebar_.set_expanded(hit.root, false);
        break;
    default:
        return;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::activate_sidebar_row(const SidebarHit& hit, bool double_click)
{
    if (!app_)
        return;
    app_->cancel_pending_sidebar_play();
    if (hit.kind == SidebarHit::Root && hit.chevron) {
        if (!double_click && hit.root < sidebar_.root_count()) {
            sidebar_.toggle_expanded(hit.root);
            if (hwnd_)
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        }
        return;
    }
    if (hit.kind == SidebarHit::RadioGroupHeader && hit.chevron) {
        if (!double_click) {
            sidebar_.toggle_radio_group(hit.fav_group);
            if (hwnd_)
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        }
        return;
    }
    switch (classify_sidebar_row(hit)) {
    case SidebarRowKind::Playable:
        open_sidebar_row(hit);
        if (double_click)
            play_sidebar_row_all(hit);
        break;
    case SidebarRowKind::ContentOnly:
        open_sidebar_row(hit);
        break;
    case SidebarRowKind::Group:
        if (!double_click)
            toggle_sidebar_group(hit);
        break;
    case SidebarRowKind::Station: {
        // Click selects the station row only; main view, scroll, selection,
        // history and playback stay untouched. Double click adds playback.
        active_radio_station_ = static_cast<int>(hit.root);
        SidebarSelection station_sel;
        station_sel.kind = SidebarSelection::RadioDefault;
        station_sel.root = hit.root;
        sidebar_.set_selection(station_sel);
        if (double_click)
            app_->play_radio_station_from_sidebar(static_cast<int>(hit.root));
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        break;
    }
    case SidebarRowKind::None:
        break;
    }
}

void MainWindow::cancel_list_autoscroll()
{
    if (drag_ != DRAG_LIST_MIDDLE)
        return;
    drag_ = DRAG_NONE;
    autoscroll_held_ = false;
    autoscroll_rows_acc_ = 0.0;
    autoscroll_x_acc_ = 0.0;
    if (hwnd_)
        KillTimer(hwnd_, 8);
    if (GetCapture() == hwnd_)
        ReleaseCapture();
    if (hwnd_)
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
}

void MainWindow::on_middle_down(POINT pt)
{
    if (!app_)
        return;
    if (drag_ == DRAG_LIST_MIDDLE) {
        cancel_list_autoscroll();
        return;
    }
    if (!point_in(track_list_.bounds(), pt))
        return;
    const TrackListHit hit = track_list_.hit_test(pt, app_->row_count());
    if (hit.kind == TrackListHit::Header || hit.kind == TrackListHit::Scrollbar ||
        hit.kind == TrackListHit::ScrollTrack || hit.kind == TrackListHit::HScrollbar ||
        hit.kind == TrackListHit::HScrollTrack)
        return;
    // Browser-style middle-click autoscroll: a plain click (no hold-drag)
    // arms continuous scrolling; the next click or Escape disarms it.
    drag_ = DRAG_LIST_MIDDLE;
    drag_start_x_ = pt.x;
    drag_start_y_ = pt.y;
    autoscroll_cur_x_ = pt.x;
    autoscroll_cur_y_ = pt.y;
    drag_grab_offset_ = track_list_.scroll_row();
    drag_middle_scroll_x_ = track_list_.scroll_x();
    autoscroll_held_ = true;
    autoscroll_rows_acc_ = 0.0;
    autoscroll_x_acc_ = 0.0;
    SetCapture(hwnd_);
    SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
    track_list_.set_hover(-1);
    hover_row_ = -1;
    invalidate_list();
}

void MainWindow::on_mouse_down(POINT pt)
{
    if (!app_)
        return;
    clear_song_tooltip();
    if (upnext_click_deadline_ms_ != 0) {
        const TransportState tst = app_->transport_state();
        const bool on_upnext = point_in(rc_transport_, pt) &&
                               transport_.hit_test(pt, tst) == TransportControl::UpNext;
        if (!on_upnext)
            upnext_click_deadline_ms_ = 0;
    }

    if (!point_in(rc_sidebar_, pt)) {
        clear_sidebar_playlist_selection();
        clear_sidebar_folder_selection();
        sidebar_key_active_ = false;
    }

    const int caption = caption_button_at(pt);
    if (caption != 0) {
        SetFocus(hwnd_);
        caption_pressed_ = caption;
        caption_hover_ = caption;
        SetCapture(hwnd_);
        InvalidateRect(hwnd_, &rc_caption_, FALSE);
        return;
    }

    const int id = control_at(pt);
    if (id == ID_SPLITTER) {
        drag_ = DRAG_SPLITTER;
        sidebar_start_logical_ = MulDiv(rc_sidebar_.right - rc_sidebar_.left, 96, ui_dpi());
        drag_start_x_ = pt.x;
        SetCapture(hwnd_);
        hover_id_ = ID_SPLITTER;
        invalidate_for_control(ID_SPLITTER);
        return;
    }
    if (id == ID_SPLITTER_RIGHT) {
        drag_ = DRAG_SPLITTER_RIGHT;
        playlist_start_logical_ = MulDiv(rc_playlist_.right - rc_playlist_.left, 96, ui_dpi());
        drag_start_x_ = pt.x;
        SetCapture(hwnd_);
        hover_id_ = ID_SPLITTER_RIGHT;
        invalidate_for_control(ID_SPLITTER_RIGHT);
        return;
    }
    if (id != ID_NONE) {
        if (id == ID_SEARCH_CLEAR)
            set_search_focus(true);
        if (id == ID_CLEAR_PLAYLIST)
            playlist_active_ = true;
        pressed_id_ = id;
        SetCapture(hwnd_);
        invalidate_for_control(id);
        return;
    }

    if (point_in(rc_search_, pt)) {
        // Press places the caret/selection anchor; holding and dragging
        // extends the selection (handled in on_mouse_move).
        set_search_focus(true);
        search_caret_ = search_anchor_ = search_caret_at(pt);
        search_caret_visible_ = true;
        search_caret_blink_deadline_ms_ = GetTickCount64() + search_caret_interval_ms();
        search_select_dragging_ = true;
        SetCapture(hwnd_);
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
        return;
    }

    // Breadcrumb segments in the pane header.
    const int crumb = crumb_at_point(pt);
    if (crumb >= 0) {
        set_search_focus(false);
        hover_crumb_ = -1;
        app_->open_breadcrumb_segment(static_cast<size_t>(crumb));
        return;
    }

    // Player workspace: big cover toggles playback, liked chip mirrors row "+".
    if (app_->player_mode() && point_in(rc_now_playing_, pt)) {
        if (app_->transport_state().has_track && point_in(rc_player_liked_, pt)) {
            POINT anchor{ rc_player_liked_.left, rc_player_liked_.top };
            ClientToScreen(hwnd_, &anchor);
            toggle_current_liked(anchor);
            return;
        }
        if (point_in(rc_player_art_, pt))
            app_->toggle_play_pause();
        return;
    }

    // Sidebar.
    if (point_in(rc_sidebar_, pt)) {
        set_search_focus(false);
        if (sidebar_.thumb_hit(pt)) {
            drag_ = DRAG_SIDEBAR_THUMB;
            drag_grab_offset_ = pt.y - sidebar_.thumb_rect().top;
            SetCapture(hwnd_);
            sidebar_scrollbar_hot_ = true;
            sidebar_.set_scrollbar_active(true, true);
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
        if (sidebar_.scrollbar_track_hit(pt)) {
            drag_ = DRAG_SIDEBAR_THUMB;
            drag_grab_offset_ = (sidebar_.thumb_rect().bottom - sidebar_.thumb_rect().top) / 2;
            SetCapture(hwnd_);
            sidebar_.scroll_from_thumb_top(pt.y - drag_grab_offset_);
            sidebar_scrollbar_hot_ = true;
            sidebar_.set_scrollbar_active(true, true);
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
        sidebar_key_active_ = false;
        const SidebarHit hit = sidebar_.hit_test(pt);
        if (hit.kind == SidebarHit::Playlist || hit.kind == SidebarHit::YouTubePlaylist) {
            const bool youtube = hit.kind == SidebarHit::YouTubePlaylist;
            const size_t index = youtube ? hit.youtube : hit.playlist;
            const size_t count = youtube ? app_->youtube_playlists().size()
                                         : app_->saved_playlists().size();
            if (index >= count)
                return;
            const bool ctrl = (mouse_button_state_ & MK_CONTROL) != 0 || key_down(VK_CONTROL);
            const bool shift = (mouse_button_state_ & MK_SHIFT) != 0 || key_down(VK_SHIFT);
            const bool protected_row = sidebar_playlist_protected(youtube, index);
            const bool range_source =
                shift && sidebar_playlist_anchor_valid_ &&
                sidebar_playlist_anchor_youtube_ == youtube &&
                sidebar_playlist_anchor_index_ < count;
            if (ctrl || range_source) {
                std::vector<size_t> selection = sidebar_.playlist_multi_selection(youtube);
                if (range_source) {
                    if (!ctrl)
                        selection.clear();
                    // Range over VISIBLE rows in display order: a raw
                    // store-index range would sweep in rows hidden in
                    // other sections (FAVS groups) between the endpoints.
                    const std::vector<size_t> visible =
                        sidebar_.visible_playlist_indices(youtube);
                    const auto anchor_pos = std::find(
                        visible.begin(), visible.end(), sidebar_playlist_anchor_index_);
                    const auto click_pos = std::find(visible.begin(), visible.end(), index);
                    if (anchor_pos != visible.end() && click_pos != visible.end()) {
                        auto it = std::min(anchor_pos, click_pos);
                        const auto end = std::max(anchor_pos, click_pos);
                        for (;;) {
                            const size_t i = *it;
                            if (!sidebar_playlist_protected(youtube, i) &&
                                std::find(selection.begin(), selection.end(), i) ==
                                    selection.end()) {
                                selection.push_back(i);
                            }
                            if (it == end)
                                break;
                            ++it;
                        }
                    } else if (!protected_row) {
                        selection.push_back(index);
                    }
                } else if (!protected_row) {
                    // Seed from the single open playlist when no batch exists
                    // yet (same rule as folders): Ctrl+click ADDS to the open
                    // row instead of replacing it with a one-item batch.
                    if (selection.empty()) {
                        const SidebarSelection cur = current_sidebar_selection();
                        const bool has_single =
                            youtube ? cur.kind == SidebarSelection::YouTubePlaylist
                                    : cur.kind == SidebarSelection::Playlist;
                        const size_t single = youtube ? cur.youtube : cur.playlist;
                        if (has_single && single < count && single != index &&
                            !sidebar_playlist_protected(youtube, single)) {
                            selection.push_back(single);
                        }
                    }
                    const auto found = std::find(selection.begin(), selection.end(), index);
                    if (found == selection.end())
                        selection.push_back(index);
                    else
                        selection.erase(found);
                }
                sidebar_.set_playlist_multi_selection(youtube, selection);
                if (!protected_row) {
                    sidebar_playlist_anchor_valid_ = true;
                    sidebar_playlist_anchor_youtube_ = youtube;
                    sidebar_playlist_anchor_index_ = index;
                }
                hover_sidebar_ = sidebar_.hit_test(pt);
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
                return;
            }
            if (shift) {
                std::vector<size_t> selection;
                if (!protected_row)
                    selection.push_back(index);
                sidebar_.set_playlist_multi_selection(youtube, selection);
                if (!protected_row) {
                    sidebar_playlist_anchor_valid_ = true;
                    sidebar_playlist_anchor_youtube_ = youtube;
                    sidebar_playlist_anchor_index_ = index;
                }
                hover_sidebar_ = sidebar_.hit_test(pt);
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
                return;
            }
            clear_sidebar_playlist_selection();
            sidebar_playlist_anchor_valid_ = true;
            sidebar_playlist_anchor_youtube_ = youtube;
            sidebar_playlist_anchor_index_ = index;
        } else {
            clear_sidebar_playlist_selection();
            if (hit.kind != SidebarHit::Root && hit.kind != SidebarHit::Child)
                clear_sidebar_folder_selection();
        }
        // MUSIC FOLDERS: hold-and-drag selects a contiguous range of folder
        // rows (the user asked to "hold click and select several folders").
        // Plain/short presses fall through to mouse-up, which activates the
        // single folder view exactly as before; Ctrl+click toggles one row
        // and Shift+click ranges from the last clicked folder.
        if (hit.kind == SidebarHit::Child ||
            (hit.kind == SidebarHit::Root && !hit.chevron)) {
            const std::wstring folder = sidebar_folder_path(hit);
            if (!folder.empty()) {
                const bool ctrl = (mouse_button_state_ & MK_CONTROL) != 0 ||
                                  key_down(VK_CONTROL);
                const bool shift = (mouse_button_state_ & MK_SHIFT) != 0 ||
                                   key_down(VK_SHIFT);
                if (shift && !sidebar_folder_anchor_path_.empty()) {
                    select_sidebar_folder_range(sidebar_folder_anchor_path_, folder, ctrl,
                                                ctrl ? sidebar_folder_seed()
                                                     : std::vector<std::wstring>());
                    hover_sidebar_ = sidebar_.hit_test(pt);
                    InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
                    return;
                }
                drag_ = DRAG_SIDEBAR_FOLDER;
                sidebar_folder_drag_started_ = false;
                sidebar_folder_press_ctrl_ = ctrl;
                sidebar_folder_press_hit_ = hit;
                sidebar_folder_press_path_ = folder;
                // Ctrl presses add to the seeded selection (current multi,
                // or the single open folder when no multi exists yet).
                sidebar_folder_pre_drag_ = ctrl ? sidebar_folder_seed()
                                                : sidebar_.folder_multi_selection();
                drag_start_x_ = pt.x;
                drag_start_y_ = pt.y;
                SetCapture(hwnd_);
                return;
            }
        }
        switch (hit.kind) {
        case SidebarHit::AddFolder:
            app_->add_folder_dialog();
            return;
        case SidebarHit::RadioAdd:
            prompt_add_user_radio();
            return;
        case SidebarHit::LastSearchClear: {
            const wchar_t* message =
                hit.last_source == 3   ? L"Clear your recent YouTube searches?"
                : hit.last_source == 2 ? L"Clear your recent radio searches?"
                                       : L"Clear your recent searches?";
            if (confirm_dialog(hwnd_, app_->theme(), L"Clear Recent Searches", message)) {
                if (hit.last_source == 3) {
                    app_->clear_last_searches(0);
                    app_->clear_last_searches(1);
                } else {
                    app_->clear_last_searches(hit.last_source);
                }
            }
            hover_sidebar_ = sidebar_.hit_test(pt);
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
        case SidebarHit::TabLocal:
        case SidebarHit::TabRadio:
        case SidebarHit::TabYouTube: {
            const SidebarTab tab = hit.kind == SidebarHit::TabRadio
                                       ? SidebarTab::Radio
                                       : (hit.kind == SidebarHit::TabYouTube ? SidebarTab::YouTube
                                                                             : SidebarTab::Local);
            if (tab == sidebar_.tab()) {
                // Clicking the already-active tab must never restore an old
                // remembered view or reset scroll/selection; just land in the
                // search box (same as landing on a fresh tab).
                if (tab != SidebarTab::Local)
                    set_search_focus(true);
                return;
            }
            app_->cancel_pending_sidebar_play();
            // Tab switch clears every multi-selection inside the sidebar;
            // invalidate the owners' anchors here too (sync_sidebar only
            // sees it when the derived tab differs, which a direct tab
            // click has already made equal).
            sidebar_playlist_anchor_valid_ = false;
            sidebar_folder_anchor_path_.clear();
            // Remember the outgoing tab's main-list scroll/selection,
            // then restore the target tab's last view (never a blank
            // panel): remembered view first, then the loaded queue's
            // origin collection, else the tab default. Switching tabs
            // never touches playback or the queue itself.
            const int outgoing = sidebar_.tab() == SidebarTab::Radio     ? 1
                                 : sidebar_.tab() == SidebarTab::YouTube ? 2
                                                                          : 0;
            const int target = tab == SidebarTab::Radio     ? 1
                               : tab == SidebarTab::YouTube ? 2
                                                            : 0;
            TabUiMemory& outgoing_ui = tab_ui_[outgoing];
            outgoing_ui.first_row = track_list_.scroll_row();
            outgoing_ui.selected = track_list_.selected_rows();
            outgoing_ui.focus = track_list_.focus_row();
            outgoing_ui.anchor = track_list_.anchor_row();
            sidebar_.set_tab(tab);
            const TabRestoreAction action = decide_tab_restore(
                app_->has_tab_memory(target), app_->has_queue_origin(),
                app_->queue_origin_tab(), target);
            bool restored = false;
            if (action == TabRestoreAction::RestoreMemory) {
                restored = app_->restore_tab_view(target);
            } else if (action == TabRestoreAction::OpenQueueOrigin) {
                restored = app_->restore_queue_origin_view();
            }
            // A stale/unresolvable memory must never leave the sidebar on one
            // tab while the main pane still shows another tab's view.
            if (restored) {
                const bool on_target = tab == SidebarTab::Local
                                           ? (!app_->radio_view_active() &&
                                              !app_->youtube_view_active())
                                       : tab == SidebarTab::Radio ? app_->radio_view_active()
                                                                  : app_->youtube_view_active();
                if (!on_target)
                    restored = false;
            }
            if (!restored) {
                const ViewMode mode = app_->view_mode();
                if (tab == SidebarTab::Local) {
                    if (!view_mode_allows_explorer(mode))
                        app_->set_view_all();
                } else if (tab == SidebarTab::Radio) {
                    if (mode != ViewMode::Radio && mode != ViewMode::RadioSearch &&
                        app_->radio_search_has_query())
                        app_->restore_radio_search();
                    else if (mode != ViewMode::Radio && mode != ViewMode::RadioSearch)
                        app_->open_user_radios();
                } else {
                    if (mode != ViewMode::YouTubePlaylist &&
                        mode != ViewMode::YouTubeSearch) {
                        const int liked = app_->ensure_youtube_liked_playlist();
                        if (liked >= 0)
                            app_->open_youtube_playlist(liked);
                        else
                            app_->open_youtube_search();
                    }
                }
            } else {
                const TabUiMemory& saved = tab_ui_[target];
                const size_t count = app_->row_count();
                if (saved.first_row >= 0)
                    track_list_.set_scroll_row(saved.first_row, count);
                if (!saved.selected.empty()) {
                    const int focus =
                        saved.focus >= 0 ? saved.focus : saved.selected.front();
                    const int anchor =
                        saved.anchor >= 0 ? saved.anchor : focus;
                    track_list_.set_selection(saved.selected, focus, anchor, count);
                    capture_selection_paths();
                }
            }
            if (tab != SidebarTab::Local)
                set_search_focus(true); // land ready to type
            hover_sidebar_ = sidebar_.hit_test(pt);
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
        case SidebarHit::YouTubeAdd: {
            POINT screen{ hit.rect.left, hit.rect.bottom + s(2) };
            ClientToScreen(hwnd_, &screen);
            show_youtube_add_menu(screen);
            return;
        }
        case SidebarHit::PlaylistsAdd: {
            POINT screen{ hit.rect.left, hit.rect.bottom + s(2) };
            ClientToScreen(hwnd_, &screen);
            show_playlists_header_menu(screen);
            return;
        }
        default: {
            if (classify_sidebar_row(hit) == SidebarRowKind::None)
                return;
            sidebar_key_active_ = true;
            sidebar_key_hit_ = hit;
            activate_sidebar_row(hit, false);
            if (hit.kind == SidebarHit::Playlist || hit.kind == SidebarHit::YouTubePlaylist) {
                drag_ = DRAG_SIDEBAR_PLAYLIST;
                sidebar_playlist_drag_started_ = false;
                sidebar_playlist_drag_youtube_ = hit.kind == SidebarHit::YouTubePlaylist;
                sidebar_playlist_drag_from_ =
                    static_cast<int>(hit.kind == SidebarHit::YouTubePlaylist ? hit.youtube
                                                                             : hit.playlist);
                sidebar_playlist_drag_drop_ = -1;
                drag_start_x_ = pt.x;
                drag_start_y_ = pt.y;
                SetCapture(hwnd_);
            }
            hover_sidebar_ = sidebar_.hit_test(pt);
            if (hwnd_)
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
        }
    }

    // Track list.
    if (point_in(track_list_.bounds(), pt)) {
        set_search_focus(false);
        playlist_active_ = false;
        if (app_->main_view_loading() || !app_->main_view_error().empty())
            return;
        const int resize_col = fixed_columns_view()
                                   ? -1
                                   : track_list_.column_resize_target_at(pt);
        if (resize_col >= 0) {
            drag_ = DRAG_LIST_COLUMN;
            drag_column_ = resize_col;
            drag_start_x_ = pt.x;
            drag_column_start_px_ = track_list_.column_rect(resize_col).right;
            track_list_.begin_column_resize(resize_col);
            SetCapture(hwnd_);
            return;
        }
        const size_t count = app_->row_count();
        const int autoplay_like = track_list_.autoplay_like_button_at(pt);
        if (autoplay_like >= 0) {
            if (const Track* track =
                    app_->autoplay_row_track(static_cast<size_t>(autoplay_like))) {
                if (app_->autoplay_row_is_liked(static_cast<size_t>(autoplay_like))) {
                    const RECT b = track_list_.autoplay_like_rect(autoplay_like);
                    POINT anchor{ (b.left + b.right) / 2, b.bottom };
                    ClientToScreen(hwnd_, &anchor);
                    open_playlist_picker(*track, anchor);
                } else {
                    app_->add_tracks_to_liked_songs({ *track });
                }
                return;
            }
        }
        const int like_row = track_list_.like_button_row_at(pt, count);
        if (like_row >= 0) {
            if (const Track* track = app_->visible_track(like_row)) {
                const bool yt_playlist_search =
                    app_->view_mode() == ViewMode::YouTubeSearch &&
                    !app_->youtube_search_songs();
                if (yt_playlist_search) {
                    const int saved_index =
                        app_->youtube_playlist_index_for_url(track->path);
                    if (saved_index >= 0) {
                        app_->open_youtube_playlist(saved_index);
                    } else {
                        std::wstring error;
                        if (!app_->add_youtube_playlist(track->path, &error, false) &&
                            !error.empty()) {
                            app_->report_status_error(error);
                        }
                    }
                    return;
                }
                if (app_->is_track_liked(*track)) {
                    const RECT b = track_list_.like_button_rect(like_row);
                    POINT anchor{ (b.left + b.right) / 2, b.bottom };
                    ClientToScreen(hwnd_, &anchor);
                    open_playlist_picker(*track, anchor);
                } else {
                    app_->add_tracks_to_liked_songs({ *track });
                }
                return;
            }
        }
        const TrackListHit hit = track_list_.hit_test(pt, count);
        switch (hit.kind) {
        case TrackListHit::Header:
            if (hit.column >= 0 && !track_list_.list_mode()) {
                if (app_->explorer_mode()) {
                    if (hit.column != COL_NUMBER)
                        app_->explorer_toggle_sort(hit.column);
                } else {
                    app_->toggle_sort(hit.column);
                }
            }
            return;
        case TrackListHit::Row:
            begin_list_press(pt, hit.row);
            return;
        case TrackListHit::Scrollbar:
            drag_ = DRAG_LIST_THUMB;
            drag_grab_offset_ = hit.row;
            SetCapture(hwnd_);
            track_list_.set_scrollbar_active(true, true);
            invalidate_list();
            return;
        case TrackListHit::ScrollTrack: {
            const RECT th = track_list_.scrollbar_thumb_rect(count);
            drag_ = DRAG_LIST_THUMB;
            drag_grab_offset_ = (th.bottom - th.top) / 2;
            SetCapture(hwnd_);
            const int row = track_list_.scroll_from_thumb_top(pt.y - drag_grab_offset_, count);
            track_list_.set_scroll_row(row, count);
            track_list_.set_hover(-1);
            track_list_.set_hover_autoplay(-1);
            track_list_.set_hover_autoplay_header(false);
            hover_row_ = -1;
            hover_autoplay_row_ = -1;
            hover_autoplay_header_ = false;
            hover_autoplay_like_ = false;
            track_list_.set_scrollbar_active(true, true);
            invalidate_list();
            return;
        }
        case TrackListHit::HScrollbar:
        case TrackListHit::HScrollTrack:
            // Pressing the bar never moves the list by itself: only a drag
            // while held updates the horizontal offset.
            drag_ = DRAG_LIST_HSCROLL;
            drag_start_x_ = pt.x;
            drag_grab_offset_ = track_list_.scroll_x();
            SetCapture(hwnd_);
            track_list_.set_hover(-1);
            hover_row_ = -1;
            track_list_.set_hscroll_active(true, true);
            invalidate_list();
            return;
        case TrackListHit::AutoplayToggle:
            app_->set_autoplay_enabled(!app_->autoplay_enabled());
            return;
        case TrackListHit::AutoplayHeader:
            app_->set_autoplay_collapsed(!app_->autoplay_collapsed());
            return;
        case TrackListHit::AutoplayRow:
            // Display-only row: never starts track selection/marquee/drag.
            return;
        default:
            // Blank space inside the rows area starts a rubber-band marquee.
            if (point_in(track_list_.rows_content_rect(), pt))
                begin_list_press(pt, -1);
            return;
        }
    }

    // Right playlist sidebar.
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        set_search_focus(false);
        playlist_active_ = true;
        const int resize_col = playlist_.column_resize_target_at(pt);
        if (resize_col >= 0) {
            drag_ = DRAG_PLAYLIST_COLUMN;
            drag_column_ = resize_col;
            drag_start_x_ = pt.x;
            drag_column_start_px_ = playlist_.column_rect(resize_col).right;
            playlist_.begin_column_resize(resize_col);
            SetCapture(hwnd_);
            return;
        }
        const size_t count = app_->queue_count();
        const int autoplay_add = playlist_.autoplay_add_button_at(pt, *app_);
        if (autoplay_add >= 0) {
            app_->promote_autoplay_row(autoplay_add);
            return;
        }
        const int autoplay_like = playlist_.autoplay_like_button_at(pt, *app_);
        if (autoplay_like >= 0) {
            if (const Track* track =
                    app_->autoplay_track_at(static_cast<size_t>(autoplay_like))) {
                if (app_->is_track_liked(*track)) {
                    POINT anchor{ pt.x, pt.y + s(12) };
                    ClientToScreen(hwnd_, &anchor);
                    open_playlist_picker(*track, anchor);
                } else {
                    app_->add_tracks_to_liked_songs({ *track });
                }
                return;
            }
        }
        const int like_row = playlist_.like_button_row_at(pt, *app_, count);
        if (like_row >= 0) {
            if (const Track* track = app_->queue_track(static_cast<size_t>(like_row))) {
                if (app_->is_track_liked(*track)) {
                    const RECT b = playlist_.like_rect(like_row, *app_);
                    POINT anchor{ (b.left + b.right) / 2, b.bottom };
                    ClientToScreen(hwnd_, &anchor);
                    open_playlist_picker(*track, anchor);
                } else {
                    app_->add_tracks_to_liked_songs({ *track });
                }
                return;
            }
        }
        if (point_in(playlist_.title_rect(), pt)) {
            // Queue title click: jump to the collection the queue came
            // from (tab switch + sidebar reveal handled by the restore).
            if (app_->has_queue_origin()) {
                app_->restore_queue_origin_view();
                reveal_queue_origin();
            }
            return;
        }
        const PlaylistHit hit = playlist_.hit_test(pt, count);
        switch (hit.kind) {
        case PlaylistHit::Header:
            if (hit.column >= 0)
                app_->sort_playlist_by_column(hit.column);
            return;
        case PlaylistHit::Row:
            playlist_.set_selected(hit.row, count, false);
            drag_ = DRAG_PLAYLIST_ROW;
            drag_column_ = hit.row;
            playlist_drag_autoplay_ = false;
            drag_start_x_ = pt.x;
            drag_start_y_ = pt.y;
            playlist_drag_started_ = false;
            playlist_drop_index_ = -1;
            SetCapture(hwnd_);
            invalidate_playlist();
            return;
        case PlaylistHit::AutoplayRow:
            playlist_.set_selected_autoplay(hit.row);
            drag_ = DRAG_PLAYLIST_ROW;
            drag_column_ = hit.row;
            playlist_drag_autoplay_ = true;
            drag_start_x_ = pt.x;
            drag_start_y_ = pt.y;
            playlist_drag_started_ = false;
            playlist_drop_index_ = -1;
            SetCapture(hwnd_);
            invalidate_playlist();
            return;
        case PlaylistHit::AutoplaySwitch:
            app_->set_autoplay_enabled(!app_->autoplay_enabled());
            return;
        case PlaylistHit::AutoplayHeader:
            app_->set_autoplay_collapsed(!app_->autoplay_collapsed());
            return;
        case PlaylistHit::Scrollbar:
            drag_ = DRAG_PLAYLIST_THUMB;
            drag_grab_offset_ = hit.row;
            SetCapture(hwnd_);
            playlist_.set_scrollbar_active(true, true);
            invalidate_playlist();
            return;
        case PlaylistHit::ScrollTrack: {
            const RECT th = playlist_.scrollbar_thumb_rect(count);
            drag_ = DRAG_PLAYLIST_THUMB;
            drag_grab_offset_ = (th.bottom - th.top) / 2;
            SetCapture(hwnd_);
            const int row = playlist_.scroll_from_thumb_top(pt.y - drag_grab_offset_, count);
            playlist_.set_scroll_row(row, count);
            playlist_.set_hover(-1);
            hover_playlist_row_ = -1;
            playlist_.set_scrollbar_active(true, true);
            invalidate_playlist();
            return;
        }
        default:
            return;
        }
    }

    // Transport bar.
    if (point_in(rc_transport_, pt)) {
        set_search_focus(false);
        const TransportState st = app_->transport_state();
        const TransportControl c = transport_.hit_test(pt, st);
        if (c == TransportControl::SeekTrack) {
            if (st.player_state != PlayerState::Stopped && st.duration_sec > 0.0) {
                // Preview only: the real seek commits once on mouse up.
                // Seeking on press (and repeatedly while dragging) relaunches
                // the decoder again and again, favouring upstream 403s.
                drag_ = DRAG_SEEK;
                seek_drag_fraction_ = transport_.seek_fraction_at(pt.x);
                SetCapture(hwnd_);
                hover_transport_ = c;
                invalidate_transport();
            }
            return;
        }
        if (c == TransportControl::VolumeTrack) {
            drag_ = DRAG_VOLUME;
            SetCapture(hwnd_);
            const int vol = Transport::snap_volume(transport_.volume_at_x(pt.x));
            if (vol != app_->settings().volume) {
                app_->set_volume(vol, false);
                volume_indicator_until_ms_ = GetTickCount64() + kVolumeIndicatorMs;
            }
            hover_transport_ = c;
            invalidate_transport();
            return;
        }
        if (c == TransportControl::VolumeIcon) {
            app_->toggle_mute();
            invalidate_transport();
            return;
        }
        if (c != TransportControl::None) {
            pressed_transport_ = c;
            hover_transport_ = c;
            SetCapture(hwnd_);
            invalidate_transport();
        }
        return;
    }
}

void MainWindow::on_mouse_dblclk(POINT pt)
{
    if (!app_)
        return;
    if (point_in(rc_transport_, pt)) {
        const TransportState st = app_->transport_state();
        if (transport_.hit_test(pt, st) == TransportControl::UpNext) {
            upnext_click_deadline_ms_ = 0;
            if (app_->autoplay_size() > 0) {
                autoplay_flash_index_ = -1;
                autoplay_flash_until_ms_ = 0;
                app_->play_autoplay_row(0);
                playlist_.set_selected_autoplay(-1);
                invalidate_playlist();
                invalidate_transport();
            } else {
                perform_upnext_reveal();
            }
            sync_timer_interval();
            return;
        }
    }
    if (point_in(rc_search_, pt)) {
        set_search_focus(true);
        // Double-click selects the whole query (this is a search bar, not
        // a text editor): typing replaces it, Backspace/Delete clear it.
        if (!search_box_text().empty()) {
            search_anchor_ = 0;
            search_caret_ = static_cast<int>(search_box_text().size());
            if (hwnd_)
                InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
        }
        return;
    }
    if (point_in(rc_sidebar_, pt)) {
        const SidebarHit hit = sidebar_.hit_test(pt);
        if (classify_sidebar_row(hit) == SidebarRowKind::None)
            return;
        sidebar_key_active_ = true;
        sidebar_key_hit_ = hit;
        activate_sidebar_row(hit, true);
        hover_sidebar_ = sidebar_.hit_test(pt);
        if (hwnd_ && rc_sidebar_.right > rc_sidebar_.left)
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        return;
    }
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        playlist_active_ = true;
        const size_t count = app_->queue_count();
        if (playlist_.like_button_row_at(pt, *app_, count) >= 0)
            return;
        if (playlist_.autoplay_add_button_at(pt, *app_) >= 0 ||
            playlist_.autoplay_like_button_at(pt, *app_) >= 0)
            return; // already acted on the first press
        const PlaylistHit hit = playlist_.hit_test(pt, count);
        if (hit.kind == PlaylistHit::AutoplayRow) {
            playlist_.set_selected_autoplay(hit.row);
            app_->play_autoplay_row(hit.row); // moves to my queue and plays
            invalidate_playlist();
        } else if (hit.kind == PlaylistHit::Row) {
            playlist_.set_selected(hit.row, count, false);
            app_->play_queue_row(hit.row);
            invalidate_playlist();
        }
        return;
    }
    if (point_in(track_list_.bounds(), pt)) {
        if (app_->main_view_loading() || !app_->main_view_error().empty())
            return;
        const size_t count = app_->row_count();
        if (app_->view_mode() == ViewMode::SmartList ||
            app_->view_mode() == ViewMode::CollectionList) {
            const TrackListHit hit = track_list_.hit_test(pt, count);
            if (hit.kind == TrackListHit::Row)
                app_->play_list_row(static_cast<size_t>(hit.row));
            return;
        }
        const int like_row = track_list_.like_button_row_at(pt, count);
        if (like_row >= 0 && app_->visible_track(like_row) != nullptr)
            return;
        if (track_list_.autoplay_like_button_at(pt) >= 0)
            return; // already acted on the first press
        const TrackListHit hit = track_list_.hit_test(pt, count);
        if (hit.kind == TrackListHit::AutoplayRow) {
            playlist_active_ = false;
            cancel_list_press();
            app_->play_autoplay_row(hit.row);
            return;
        }
        if (hit.kind == TrackListHit::AutoplayHeader ||
            hit.kind == TrackListHit::AutoplayToggle)
            return;
        if (hit.kind == TrackListHit::Row) {
            playlist_active_ = false;
            cancel_list_press();
            if (app_->explorer_mode()) {
                const ExplorerEntry& entry = app_->explorer_entry(static_cast<size_t>(hit.row));
                if (entry.is_folder) {
                    select_row(hit.row, false);
                    app_->explorer_enter_folder(entry.full_path);
                    return;
                }
            }
            std::vector<int> play_rows;
            const std::vector<int>& previous = pre_drag_rows_;
            if (previous.size() > 1 &&
                std::find(previous.begin(), previous.end(), hit.row) != previous.end()) {
                play_rows = previous;
                std::sort(play_rows.begin(), play_rows.end());
                play_rows.erase(std::unique(play_rows.begin(), play_rows.end()), play_rows.end());
                track_list_.set_selection(play_rows, hit.row, hit.row, count);
                capture_selection_paths();
                invalidate_list();
            } else {
                select_row(hit.row, false);
                play_rows = { hit.row };
            }
            app_->play_visible_rows(play_rows, hit.row);
        }
        return;
    }
    on_mouse_down(pt);
}

void MainWindow::on_mouse_move(POINT pt)
{
    if (!app_)
        return;

    if (search_select_dragging_) {
        search_caret_ = search_caret_at(pt);
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
        return;
    }

    if (list_pressed_) {
        if (!marquee_active_) {
            const int threshold = std::max(1, s(4));
            if (std::abs(pt.x - list_press_pt_.x) >= threshold ||
                std::abs(pt.y - list_press_pt_.y) >= threshold) {
                marquee_active_ = true;
                update_marquee(pt);
            }
        } else {
            update_marquee(pt);
        }
        return;
    }

    switch (drag_) {
    case DRAG_SPLITTER: {
        const int delta_logical = MulDiv(pt.x - drag_start_x_, 96, ui_dpi());
        const int right_logical =
            (!app_->player_mode() && playlist_visible())
                ? MulDiv(rc_playlist_.right - rc_playlist_.left, 96, ui_dpi())
                : 0;
        const int max_logical =
            std::max(kSidebarMinLogical,
                     MulDiv(client_w_, 96, ui_dpi()) - right_logical - kMainMinLogical);
        const int next = std::clamp(sidebar_start_logical_ + delta_logical,
                                    kSidebarMinLogical,
                                    std::min(kSidebarMaxLogical, max_logical));
        if (next != sidebar_w_logical_) {
            // Coalesce raw mouse moves to ~6 ms (QPC-based): a relayout per
            // raw move stutters on high-rate mice, but a 16 ms cap feels
            // like low FPS on high-refresh displays. Mouse-up applies the
            // exact release position.
            const uint64_t now = qpc_ticks();
            if (last_splitter_layout_ms_ != 0 && now - last_splitter_layout_ms_ < qpc_ms_ticks(6))
                return;
            last_splitter_layout_ms_ = now;
            sidebar_w_logical_ = next;
            layout();
            // No ensure_visible() here: a width-only change cannot change
            // which rows fit vertically, and it rebuilds the sidebar a second
            // time per drag step (layout() already rebuilt it via set_bounds).
            // Invalidate only what moves: sidebar + pane. The right playlist
            // keeps its geometry/content during a left drag and is skipped.
            const int dirty_right = playlist_visible() ? rc_playlist_.left : client_w_;
            RECT body{ 0, rc_toolbar_.bottom, dirty_right, rc_transport_.top };
            InvalidateRect(hwnd_, &body, FALSE);
        }
        return;
    }
    case DRAG_SPLITTER_RIGHT: {
        const int delta_logical = -MulDiv(pt.x - drag_start_x_, 96, ui_dpi());
        const int left_logical = MulDiv(rc_sidebar_.right - rc_sidebar_.left, 96, ui_dpi());
        const int max_logical =
            std::min(kPlaylistMaxLogical,
                     std::max(kPlaylistMinLogical,
                              MulDiv(client_w_, 96, ui_dpi()) - left_logical - kMainMinLogical));
        const int next = std::clamp(playlist_start_logical_ + delta_logical,
                                    kPlaylistMinLogical, max_logical);
        if (next != playlist_w_logical_) {
            const uint64_t now = qpc_ticks();
            if (last_splitter_layout_ms_ != 0 && now - last_splitter_layout_ms_ < qpc_ms_ticks(6))
                return;
            last_splitter_layout_ms_ = now;
            playlist_w_logical_ = next;
            layout();
            // Only pane + playlist move during a right drag; skip the left
            // sidebar (caption/toolbar/transport also unchanged).
            RECT body{ rc_sidebar_.right, rc_toolbar_.bottom, client_w_, rc_transport_.top };
            InvalidateRect(hwnd_, &body, FALSE);
        }
        return;
    }
    case DRAG_SEEK: {
        const TransportState st = app_->transport_state();
        if (st.player_state != PlayerState::Stopped && st.duration_sec > 0.0) {
            // Preview only while dragging; seek once on mouse up.
            seek_drag_fraction_ = transport_.seek_fraction_at(pt.x);
            hover_transport_ = TransportControl::SeekTrack;
            invalidate_transport();
        }
        return;
    }
    case DRAG_VOLUME: {
        const int vol = Transport::snap_volume(transport_.volume_at_x(pt.x));
        if (vol != app_->settings().volume) {
            app_->set_volume(vol, false);
            volume_indicator_until_ms_ = GetTickCount64() + kVolumeIndicatorMs;
        }
        hover_transport_ = TransportControl::VolumeTrack;
        invalidate_transport();
        return;
    }
    case DRAG_LIST_THUMB: {
        const size_t count = app_->row_count();
        const int row = track_list_.scroll_from_thumb_top(pt.y - drag_grab_offset_, count);
        track_list_.set_scroll_row(row, count);
        track_list_.set_hover(-1);
        hover_row_ = -1;
        invalidate_list();
        return;
    }
    case DRAG_LIST_HSCROLL: {
        track_list_.set_scroll_x(
            track_list_.scroll_x_from_drag(drag_grab_offset_, pt.x - drag_start_x_));
        invalidate_list();
        return;
    }
    case DRAG_LIST_MIDDLE: {
        // No hold-drag: ignore pointer motion until the wheel button has been
        // released (a plain middle click arms autoscroll). Cursor feedback is
        // limited to the track list so it never leaks over other windows/tray.
        const bool in_list = point_in(track_list_.bounds(), pt);
        if (autoscroll_held_) {
            if (in_list)
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return;
        }
        autoscroll_cur_x_ = pt.x;
        autoscroll_cur_y_ = pt.y;
        if (in_list)
            SetCursor(LoadCursorW(nullptr, cursor_for_point(pt)));
        return;
    }
    case DRAG_PLAYLIST_THUMB: {
        const size_t count = app_->queue_count();
        const int row = playlist_.scroll_from_thumb_top(pt.y - drag_grab_offset_, count);
        playlist_.set_scroll_row(row, count);
        playlist_.set_hover(-1);
        hover_playlist_row_ = -1;
        invalidate_playlist();
        return;
    }
    case DRAG_SIDEBAR_THUMB:
        sidebar_.scroll_from_thumb_top(pt.y - drag_grab_offset_);
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        return;
    case DRAG_LIST_COLUMN: {
        const RECT cr = track_list_.column_rect(drag_column_);
        if (cr.right > cr.left) {
            const int new_right = drag_column_start_px_ + (pt.x - drag_start_x_);
            track_list_.resize_column_to_px(drag_column_, new_right - cr.left);
            invalidate_list();
        }
        return;
    }
    case DRAG_PLAYLIST_COLUMN: {
        const RECT cr = playlist_.column_rect(drag_column_);
        if (cr.right > cr.left) {
            const int new_right = drag_column_start_px_ + (pt.x - drag_start_x_);
            playlist_.resize_column_to_px(drag_column_, new_right - cr.left);
            invalidate_playlist();
        }
        return;
    }
    case DRAG_PLAYLIST_ROW: {
        const int threshold = std::max(1, s(4));
        if (!playlist_drag_started_ &&
            (std::abs(pt.x - drag_start_x_) >= threshold ||
             std::abs(pt.y - drag_start_y_) >= threshold)) {
            playlist_drag_started_ = true;
        }
        if (playlist_drag_started_) {
            const size_t count = app_->queue_count();
            const int drop = playlist_.drop_index_at_y(pt.y, count);
            playlist_drop_index_ = drop;
            playlist_.set_drag_state(true, drag_column_, drop);
            invalidate_playlist();
        }
        return;
    }
    case DRAG_SIDEBAR_PLAYLIST: {
        const int threshold = std::max(1, s(4));
        if (!sidebar_playlist_drag_started_ &&
            (std::abs(pt.x - drag_start_x_) >= threshold ||
             std::abs(pt.y - drag_start_y_) >= threshold)) {
            sidebar_playlist_drag_started_ = true;
        }
        if (sidebar_playlist_drag_started_) {
            int drop = sidebar_.playlist_drop_index(pt.y, sidebar_playlist_drag_youtube_);
            if (drop >= 0) {
                const int count = sidebar_playlist_drag_youtube_
                                      ? static_cast<int>(app_->youtube_playlists().size())
                                      : static_cast<int>(app_->saved_playlists().size());
                drop = std::clamp(drop, 0, count);
            }
            if (drop != sidebar_playlist_drag_drop_) {
                sidebar_playlist_drag_drop_ = drop;
                sidebar_.set_playlist_drag(drop >= 0, sidebar_playlist_drag_youtube_,
                                           sidebar_playlist_drag_from_, drop);
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            }
        }
        return;
    }
    case DRAG_SIDEBAR_FOLDER: {
        const int threshold = std::max(1, s(4));
        if (!sidebar_folder_drag_started_ &&
            (std::abs(pt.x - drag_start_x_) >= threshold ||
             std::abs(pt.y - drag_start_y_) >= threshold)) {
            sidebar_folder_drag_started_ = true;
        }
        if (sidebar_folder_drag_started_) {
            // Edge auto-scroll so a held drag can select past the viewport.
            const int edge = s(12);
            if (point_in(rc_sidebar_, pt)) {
                if (pt.y < rc_sidebar_.top + s(54))
                    sidebar_.scroll_rows(-1);
                else if (pt.y > rc_sidebar_.bottom - edge)
                    sidebar_.scroll_rows(1);
            }
            const SidebarHit hit = sidebar_.hit_test(pt);
            if ((hit.kind == SidebarHit::Root || hit.kind == SidebarHit::Child) &&
                !sidebar_folder_press_path_.empty()) {
                select_sidebar_folder_range(sidebar_folder_press_path_,
                                            sidebar_folder_path(hit),
                                            sidebar_folder_press_ctrl_,
                                            sidebar_folder_pre_drag_);
            }
            hover_sidebar_ = hit;
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        }
        return;
    }
    default:
        break;
    }

    update_hover(pt);
}

void MainWindow::on_mouse_up(POINT pt)
{
    if (!app_)
        return;

    if (search_select_dragging_) {
        // End of a search-box select drag; the selection itself stays.
        search_select_dragging_ = false;
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        return;
    }

    if (caption_pressed_ != 0) {
        const int pressed = caption_pressed_;
        caption_pressed_ = 0;
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        if (caption_button_at(pt) == pressed) {
            if (pressed == 1) {
                ShowWindow(hwnd_, SW_MINIMIZE);
            } else if (pressed == 2) {
                ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
            } else {
                PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            }
        }
        caption_hover_ = caption_button_at(pt);
        InvalidateRect(hwnd_, &rc_caption_, FALSE);
        mouse_tracking_ = false;
        update_hover(pt);
        return;
    }

    if (list_pressed_) {
        finish_list_press(pt);
        mouse_tracking_ = false;
        update_hover(pt);
        return;
    }

    if (drag_ != DRAG_NONE) {
        const DragMode finished = drag_;
        const int drag_column_saved = drag_column_;
        const bool playlist_started_saved = playlist_drag_started_;
        const int playlist_drop_saved = playlist_drop_index_;
        const bool sidebar_started_saved = sidebar_playlist_drag_started_;
        const int sidebar_from_saved = sidebar_playlist_drag_from_;
        const int sidebar_drop_saved = sidebar_playlist_drag_drop_;
        // ReleaseCapture below fires WM_CAPTURECHANGED synchronously, which
        // clears the folder-press members; snapshot them first (same reason
        // the playlist drag values are saved above).
        const bool folder_started_saved = sidebar_folder_drag_started_;
        const bool folder_ctrl_saved = sidebar_folder_press_ctrl_;
        const SidebarHit folder_press_hit_saved = sidebar_folder_press_hit_;
        const std::wstring folder_press_path_saved = sidebar_folder_press_path_;
        const std::vector<std::wstring> folder_pre_drag_saved =
            sidebar_folder_pre_drag_;
        drag_ = DRAG_NONE;
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        if (finished == DRAG_VOLUME) {
            const TransportState st = app_->transport_state();
            app_->set_volume(st.volume, true);
            volume_indicator_until_ms_ = GetTickCount64() + kVolumeIndicatorMs;
        } else if (finished == DRAG_SEEK) {
            const TransportState st = app_->transport_state();
            if (st.player_state != PlayerState::Stopped && st.duration_sec > 0.0) {
                // Keep painting the committed target until the reported
                // position catches up (timer clears it); clearing here made
                // the thumb jump back to the pre-seek position mid-relaunch.
                seek_drag_fraction_ = transport_.seek_fraction_at(pt.x);
                seek_preview_duration_ = st.duration_sec;
                seek_preview_deadline_ms_ = GetTickCount64() + 10000;
                app_->seek_to(seek_drag_fraction_ * st.duration_sec);
            }
            app_->persist_session();
        } else if (finished == DRAG_LIST_THUMB) {
            track_list_.set_scrollbar_active(false, false);
        } else if (finished == DRAG_LIST_HSCROLL) {
            track_list_.set_hscroll_active(hscroll_hot_, false);
        } else if (finished == DRAG_PLAYLIST_THUMB) {
            playlist_.set_scrollbar_active(false, false);
        } else if (finished == DRAG_SIDEBAR_THUMB) {
            sidebar_.set_scrollbar_active(false, false);
            sidebar_scrollbar_hot_ = false;
        } else if (finished == DRAG_SPLITTER) {
            // Apply the release position (coalesced drag steps may lag it by
            // up to one frame) before persisting.
            const int delta_logical = MulDiv(pt.x - drag_start_x_, 96, ui_dpi());
            const int right_logical =
                (!app_->player_mode() && playlist_visible())
                    ? MulDiv(rc_playlist_.right - rc_playlist_.left, 96, ui_dpi())
                    : 0;
            const int max_logical =
                std::max(kSidebarMinLogical,
                         MulDiv(client_w_, 96, ui_dpi()) - right_logical - kMainMinLogical);
            const int next = std::clamp(sidebar_start_logical_ + delta_logical,
                                        kSidebarMinLogical,
                                        std::min(kSidebarMaxLogical, max_logical));
            if (next != sidebar_w_logical_) {
                sidebar_w_logical_ = next;
                layout();
                const int dirty_right = playlist_visible() ? rc_playlist_.left : client_w_;
                RECT body{ 0, rc_toolbar_.bottom, dirty_right, rc_transport_.top };
                InvalidateRect(hwnd_, &body, FALSE);
            }
            last_splitter_layout_ms_ = 0;
            app_->set_sidebar_width(sidebar_w_logical_);
        } else if (finished == DRAG_SPLITTER_RIGHT) {
            const int delta_logical = -MulDiv(pt.x - drag_start_x_, 96, ui_dpi());
            const int left_logical = MulDiv(rc_sidebar_.right - rc_sidebar_.left, 96, ui_dpi());
            const int max_logical =
                std::min(kPlaylistMaxLogical,
                         std::max(kPlaylistMinLogical,
                                  MulDiv(client_w_, 96, ui_dpi()) - left_logical - kMainMinLogical));
            const int next = std::clamp(playlist_start_logical_ + delta_logical,
                                        kPlaylistMinLogical, max_logical);
            if (next != playlist_w_logical_) {
                playlist_w_logical_ = next;
                layout();
                RECT body{ rc_sidebar_.right, rc_toolbar_.bottom, client_w_, rc_transport_.top };
                InvalidateRect(hwnd_, &body, FALSE);
            }
            last_splitter_layout_ms_ = 0;
            app_->set_playlist_sidebar_width(playlist_w_logical_);
        } else if (finished == DRAG_LIST_COLUMN) {
            if (!fixed_columns_view()) {
                if (app_->view_mode() == ViewMode::YouTubePlaylist)
                    app_->set_youtube_column_widths(track_list_.column_widths());
                else if (app_->view_mode() == ViewMode::YouTubeSearch && app_->youtube_search_songs())
                    app_->set_youtube_song_search_column_widths(track_list_.column_widths());
                else if (app_->view_mode() == ViewMode::YouTubeSearch)
                    app_->set_youtube_search_column_widths(track_list_.column_widths());
                else if (app_->view_mode() == ViewMode::Radio ||
                         app_->view_mode() == ViewMode::RadioSearch)
                    app_->set_radio_column_widths(track_list_.column_widths());
                else if (app_->explorer_mode())
                    app_->set_explorer_column_widths(track_list_.column_widths());
                else
                    app_->set_library_column_widths(track_list_.column_widths());
            }
        } else if (finished == DRAG_PLAYLIST_COLUMN) {
            app_->set_playlist_column_widths(playlist_.column_widths());
        } else if (finished == DRAG_PLAYLIST_ROW) {
            playlist_.set_drag_state(false, -1, -1);
            if (playlist_drag_autoplay_) {
                // Dropping an autoplay row over my queue promotes it there
                // (at the drop position); releasing over the Autoplay
                // section itself cancels.
                const int count = static_cast<int>(app_->queue_count());
                const RECT ah = playlist_.autoplay_header_rect();
                const bool over_mine =
                    playlist_drop_saved >= 0 &&
                    (playlist_drop_saved < count ||
                     (ah.right > ah.left && pt.y < ah.top));
                if (playlist_started_saved && drag_column_saved >= 0 && over_mine) {
                    const int qi = app_->promote_autoplay_row(drag_column_saved);
                    if (qi >= 0 && playlist_drop_saved >= 0 && playlist_drop_saved < count &&
                        playlist_drop_saved != qi)
                        app_->move_queue_row(qi, playlist_drop_saved);
                }
                playlist_drag_autoplay_ = false;
            } else if (playlist_started_saved && drag_column_saved >= 0 &&
                       playlist_drop_saved >= 0) {
                const int from = drag_column_saved;
                const int drop = playlist_drop_saved;
                const int to = drop > from ? drop - 1 : drop;
                const int count = static_cast<int>(app_->queue_count());
                if (to >= 0 && to < count && to != from)
                    app_->move_queue_row(from, to);
            }
            playlist_drag_started_ = false;
            playlist_drop_index_ = -1;
        } else if (finished == DRAG_SIDEBAR_FOLDER) {
            if (!folder_started_saved && !folder_press_path_saved.empty()) {
                if (folder_ctrl_saved) {
                    toggle_sidebar_folder(folder_press_path_saved);
                } else {
                    // Short plain click: clear the batch selection and open
                    // the folder through the single sidebar dispatch path.
                    clear_sidebar_folder_selection();
                    sidebar_folder_anchor_path_ = folder_press_path_saved;
                    sidebar_key_active_ = true;
                    sidebar_key_hit_ = folder_press_hit_saved;
                    activate_sidebar_row(folder_press_hit_saved, false);
                }
            } else if (folder_started_saved) {
                // Finalize the range with the RELEASE point: WM_MOUSEMOVE
                // coalescing can skip the last row entered before the
                // button goes up, which dropped it from the selection
                // ("selected 4 rows, menu said Play 3 Folders").
                const SidebarHit hit = sidebar_.hit_test(pt);
                if ((hit.kind == SidebarHit::Root || hit.kind == SidebarHit::Child) &&
                    !folder_press_path_saved.empty()) {
                    select_sidebar_folder_range(folder_press_path_saved,
                                                sidebar_folder_path(hit),
                                                folder_ctrl_saved,
                                                folder_pre_drag_saved);
                }
                sidebar_folder_anchor_path_ = folder_press_path_saved;
            }
            sidebar_folder_drag_started_ = false;
            sidebar_folder_press_ctrl_ = false;
            sidebar_folder_press_hit_ = SidebarHit{};
            sidebar_folder_press_path_.clear();
            sidebar_folder_pre_drag_.clear();
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        } else if (finished == DRAG_SIDEBAR_PLAYLIST) {
            sidebar_.set_playlist_drag(false, false, -1, -1);
            if (sidebar_started_saved && sidebar_drop_saved >= 0) {
                const int from = sidebar_from_saved;
                const int drop = sidebar_drop_saved;
                const int to = drop > from ? drop - 1 : drop;
                const int count = sidebar_playlist_drag_youtube_
                                      ? static_cast<int>(app_->youtube_playlists().size())
                                      : static_cast<int>(app_->saved_playlists().size());
                if (to >= 0 && to < count && to != from) {
                    if (sidebar_playlist_drag_youtube_)
                        app_->move_youtube_playlist(from, to);
                    else
                        app_->move_saved_playlist(from, to);
                }
            }
            sidebar_playlist_drag_started_ = false;
            sidebar_playlist_drag_from_ = -1;
            sidebar_playlist_drag_drop_ = -1;
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        }
        drag_column_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        mouse_tracking_ = false;
        update_hover(pt);
        return;
    }

    if (pressed_id_ != ID_NONE) {
        const int id = pressed_id_;
        pressed_id_ = ID_NONE;
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        const int now = control_at(pt);
        if (now == id)
            activate_control(id);
        invalidate_for_control(id);
        invalidate_for_control(now);
        hover_id_ = control_at(pt);
        invalidate_for_control(hover_id_);
        mouse_tracking_ = false;
        ensure_mouse_tracking();
        return;
    }

    if (pressed_transport_ != TransportControl::None) {
        const TransportControl c = pressed_transport_;
        pressed_transport_ = TransportControl::None;
        if (GetCapture() == hwnd_)
            ReleaseCapture();
        const TransportState st = app_->transport_state();
        if (transport_.hit_test(pt, st) == c)
            activate_transport(c, pt);
        hover_transport_ = transport_.hit_test(pt, app_->transport_state());
        invalidate_transport();
    }
}

void MainWindow::select_row(int row, bool ensure_visible)
{
    if (!app_)
        return;
    const size_t count = app_->row_count();
    if (count == 0)
        track_list_.clear_selection();
    else
        track_list_.select_single(row, count, ensure_visible);
    capture_selection_paths();
    invalidate_list();
    refresh_header_actions();
}

void MainWindow::move_selection(int delta, bool extend)
{
    if (!app_)
        return;
    const int count = static_cast<int>(app_->row_count());
    if (count <= 0)
        return;
    const int current = track_list_.focus_row();
    int next;
    if (current < 0)
        next = delta >= 0 ? 0 : count - 1;
    else
        next = std::clamp(current + delta, 0, count - 1);
    if (extend) {
        int anchor = track_list_.anchor_row();
        if (anchor < 0)
            anchor = current >= 0 ? current : next;
        track_list_.select_range(anchor, next, false, app_->row_count());
    } else {
        track_list_.select_single(next, app_->row_count(), true);
    }
    capture_selection_paths();
    invalidate_list();
    refresh_header_actions();
}

void MainWindow::select_to(int row, bool extend)
{
    if (!app_)
        return;
    const size_t count = app_->row_count();
    if (count <= 0)
        return;
    const int target = std::clamp(row, 0, static_cast<int>(count) - 1);
    if (extend) {
        int anchor = track_list_.anchor_row();
        if (anchor < 0) {
            anchor = track_list_.focus_row();
            if (anchor < 0)
                anchor = target;
        }
        track_list_.select_range(anchor, target, false, count);
    } else {
        track_list_.select_single(target, count, true);
    }
    capture_selection_paths();
    refresh_header_actions();
    invalidate_list();
}

void MainWindow::play_selected()
{
    if (!app_)
        return;
    const int count = static_cast<int>(app_->row_count());
    if (count <= 0)
        return;
    int row = track_list_.focus_row();
    if (row < 0 || !track_list_.is_selected(row)) {
        const std::vector<int> rows = track_list_.selected_rows();
        row = rows.empty() ? 0 : rows.front();
    }
    row = std::clamp(row, 0, count - 1);
    if (app_->view_mode() == ViewMode::SmartList ||
        app_->view_mode() == ViewMode::CollectionList) {
        app_->play_list_row(static_cast<size_t>(row));
        return;
    }
    if (app_->explorer_mode()) {
        const ExplorerEntry& entry = app_->explorer_entry(static_cast<size_t>(row));
        if (entry.is_folder)
            app_->explorer_enter_folder(entry.full_path);
        else
            app_->play_visible_rows({ row }, row);
        return;
    }
    std::vector<int> rows = track_list_.selected_rows();
    if (rows.empty())
        rows.push_back(row);
    const int focus = track_list_.focus_row();
    const int current = std::find(rows.begin(), rows.end(), focus) != rows.end() ? focus : row;
    app_->play_visible_rows(rows, current);
}

void MainWindow::seek_by(double delta_seconds)
{
    if (!app_)
        return;
    const TransportState st = app_->transport_state();
    if (st.player_state == PlayerState::Stopped || st.duration_sec <= 0.0)
        return;
    const double target = std::clamp(st.position_sec + delta_seconds, 0.0, st.duration_sec);
    app_->seek_to(target);
    invalidate_transport();
}

void MainWindow::on_filter_edited()
{
    if (!app_)
        return;
    invalidate_toolbar(false);
}

void MainWindow::playlist_move_selection(int delta)
{
    if (!app_)
        return;
    const int count = static_cast<int>(app_->queue_count());
    if (count <= 0)
        return;
    const int current = playlist_.selected();
    int next;
    if (current < 0)
        next = delta >= 0 ? 0 : count - 1;
    else
        next = std::clamp(current + delta, 0, count - 1);
    playlist_.set_selected(next, static_cast<size_t>(count), true);
    invalidate_playlist();
}

void MainWindow::playlist_remove_selected()
{
    if (!app_)
        return;
    if (playlist_.selected_autoplay() >= 0) {
        app_->discard_autoplay_row(playlist_.selected_autoplay());
        return;
    }
    const int row = playlist_.selected();
    if (row >= 0 && row < static_cast<int>(app_->queue_count()))
        app_->remove_queue_row(row);
}

void MainWindow::on_key_down(WPARAM vk)
{
    if (!app_)
        return;
    const bool ctrl = key_down(VK_CONTROL);
    const bool shift = key_down(VK_SHIFT);

    if (ctrl) {
        if (vk == 'L' && shift) {
            if (const Track* current = current_playback_track())
                app_->toggle_track_liked_songs(*current);
            return;
        }
        if (vk == 'M') {
            app_->set_player_mode(!app_->player_mode());
            return;
        }
        if (vk == 'Q') {
            if (shift) {
                app_->toggle_playlist_sidebar();
            } else {
                app_->request_quit();
            }
            return;
        }
        if (vk == 'F' && !app_->player_mode()) {
            set_search_focus(true);
            return;
        }
        if (app_->player_mode())
            return; // library shortcuts are inactive in Player workspace
        if (vk == 'O') {
            app_->add_folder_dialog();
            return;
        }
        if (vk == 'A') {
            if (search_focused_) {
                if (!search_box_text().empty()) {
                    search_anchor_ = 0;
                    search_caret_ = static_cast<int>(search_box_text().size());
                    if (hwnd_)
                        InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
                }
            } else if (!(playlist_active_ && playlist_visible())) {
                track_list_.select_all(app_->row_count());
                capture_selection_paths();
                refresh_header_actions();
                invalidate_list();
            }
            return;
        }
        return;
    }

    if (vk == VK_F5) {
        // Results refresh: fresh network query for the active online search.
        if (app_->youtube_view_active() && !app_->youtube_query().empty()) {
            set_search_focus(false);
            app_->start_youtube_search(app_->youtube_query());
        } else if (app_->radio_view_active() && !app_->radio_query().empty()) {
            set_search_focus(false);
            app_->start_radio_search(app_->radio_query());
        }
        return;
    }

    if (vk == VK_F2 && !search_focused_ && sidebar_.tab() == SidebarTab::Local) {
        const SidebarSelection sel = current_sidebar_selection();
        if (sel.kind == SidebarSelection::Playlist &&
            sel.playlist < app_->saved_playlists().size() &&
            !sidebar_playlist_protected(false, sel.playlist)) {
            prompt_rename_saved_playlist(static_cast<int>(sel.playlist));
        }
        return;
    }

    if (app_->player_mode() && playlist_visible())
        playlist_active_ = true;

    // History shortcuts win over caret/seek arrows (plain ←/→ keep
    // their caret/seek meanings below).
    if ((GetKeyState(VK_MENU) & 0x8000) && (vk == VK_LEFT || vk == VK_RIGHT)) {
        go_history(vk == VK_LEFT ? -1 : 1);
        return;
    }

    // Sidebar keyboard focus: Enter = click, Left/Right = collapse/expand.
    if (!search_focused_ && sidebar_key_active_ && !ctrl &&
        classify_sidebar_row(sidebar_key_hit_) != SidebarRowKind::None) {
        if (vk == VK_RETURN) {
            const SidebarHit hit = sidebar_key_hit_;
            activate_sidebar_row(hit, false);
            return;
        }
        if (vk == VK_LEFT || vk == VK_RIGHT) {
            expand_collapse_sidebar_row(sidebar_key_hit_, vk == VK_RIGHT);
            return;
        }
    }

    if (search_focused_) {
        const bool youtube_search = app_->youtube_view_active();
        const bool radio_search = app_->radio_view_active();
        auto set_search_text = [&](const std::wstring& text) {
            search_anchor_ = -1;
            if (youtube_search) {
                app_->set_youtube_query(text);
                on_filter_edited();
            } else if (radio_search) {
                app_->set_radio_query(text);
                on_filter_edited();
            } else {
                app_->set_filter(text);
                on_filter_edited();
            }
        };
        search_caret_ = std::clamp(search_caret_, 0,
                                   static_cast<int>(search_box_text().size()));
        search_caret_visible_ = true;
        search_caret_blink_deadline_ms_ = GetTickCount64() + search_caret_interval_ms();
        if (vk == VK_ESCAPE) {
            if (!search_box_text().empty()) {
                set_search_text(std::wstring());
                search_caret_ = 0;
            } else {
                set_search_focus(false);
            }
            return;
        }
        if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_HOME || vk == VK_END) {
            const int size = static_cast<int>(search_box_text().size());
            const bool extend = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            const int caret_before = search_caret_;
            int sel_lo = 0, sel_hi = 0;
            const bool sel = search_selection(sel_lo, sel_hi);
            if (vk == VK_HOME) {
                search_caret_ = 0;
            } else if (vk == VK_END) {
                search_caret_ = size;
            } else if (sel && !extend) {
                search_caret_ = vk == VK_LEFT ? sel_lo : sel_hi;
            } else if (vk == VK_LEFT && search_caret_ > 0) {
                const std::wstring& t = search_box_text();
                search_caret_ -= (search_caret_ >= 2 && t[search_caret_ - 1] >= 0xDC00 &&
                                  t[search_caret_ - 1] <= 0xDFFF &&
                                  t[search_caret_ - 2] >= 0xD800 &&
                                  t[search_caret_ - 2] <= 0xDBFF)
                                     ? 2
                                     : 1;
            } else if (vk == VK_RIGHT && search_caret_ < size) {
                const std::wstring& t = search_box_text();
                search_caret_ += (search_caret_ + 1 < size &&
                                  t[search_caret_] >= 0xD800 && t[search_caret_] <= 0xDBFF &&
                                  t[search_caret_ + 1] >= 0xDC00 &&
                                  t[search_caret_ + 1] <= 0xDFFF)
                                     ? 2
                                     : 1;
            }
            search_anchor_ =
                extend ? (search_anchor_ >= 0 ? search_anchor_ : caret_before) : -1;
            if (hwnd_)
                InvalidateRect(hwnd_, &rc_toolbar_, FALSE);
            return;
        }
        if (vk == VK_BACK) {
            int sel_lo = 0, sel_hi = 0;
            if (search_selection(sel_lo, sel_hi)) {
                std::wstring text = search_box_text();
                text.erase(static_cast<size_t>(sel_lo), static_cast<size_t>(sel_hi - sel_lo));
                search_caret_ = sel_lo;
                set_search_text(text);
                return;
            }
            if (search_caret_ > 0) {
                std::wstring text = search_box_text();
                int erase = 1;
                if (search_caret_ >= 2 && text[search_caret_ - 1] >= 0xDC00 &&
                    text[search_caret_ - 1] <= 0xDFFF &&
                    text[search_caret_ - 2] >= 0xD800 && text[search_caret_ - 2] <= 0xDBFF)
                    erase = 2;
                text.erase(static_cast<size_t>(search_caret_ - erase),
                           static_cast<size_t>(erase));
                search_caret_ -= erase;
                set_search_text(text);
            }
            return;
        }
        if (vk == VK_DELETE) {
            int sel_lo = 0, sel_hi = 0;
            if (search_selection(sel_lo, sel_hi)) {
                std::wstring text = search_box_text();
                text.erase(static_cast<size_t>(sel_lo), static_cast<size_t>(sel_hi - sel_lo));
                search_caret_ = sel_lo;
                set_search_text(text);
            } else if (search_caret_ < static_cast<int>(search_box_text().size())) {
                std::wstring text = search_box_text();
                int erase = 1;
                if (search_caret_ + 1 < static_cast<int>(text.size()) &&
                    text[search_caret_] >= 0xD800 && text[search_caret_] <= 0xDBFF &&
                    text[search_caret_ + 1] >= 0xDC00 && text[search_caret_ + 1] <= 0xDFFF)
                    erase = 2;
                text.erase(static_cast<size_t>(search_caret_), static_cast<size_t>(erase));
                set_search_text(text);
            }
            return;
        }
        if (vk == VK_RETURN) {
            if (youtube_search) {
                const std::wstring query = app_->youtube_query();
                set_search_focus(false);
                app_->start_youtube_search(query);
            } else if (radio_search) {
                const std::wstring query = app_->radio_query();
                set_search_focus(false);
                app_->start_radio_search(query);
            } else {
                set_search_focus(false);
                play_selected();
            }
            return;
        }
        if (vk != VK_UP && vk != VK_DOWN && vk != VK_PRIOR && vk != VK_NEXT && vk != VK_HOME &&
            vk != VK_END)
            return;
    }

    // Delete on selected main-list rows removes them from the playlist being
    // viewed (local saved playlist or user YouTube playlist; never the For you
    // feed). Sidebar-keyboard focus keeps Delete for deleting playlists.
    if (!search_focused_ && vk == VK_DELETE && !sidebar_key_active_ &&
        track_list_.selected_count() > 0) {
        std::vector<std::wstring> paths;
        for (int row : track_list_.selected_rows()) {
            if (const Track* track = app_->visible_track(row))
                paths.push_back(track->path);
        }
        bool handled = false;
        if (!paths.empty() && app_->view_mode() == ViewMode::SavedPlaylist &&
            app_->active_saved_playlist() >= 0) {
            app_->remove_tracks_from_saved_playlist(app_->active_saved_playlist(), paths);
            handled = true;
        } else if (!paths.empty() && app_->view_mode() == ViewMode::YouTubePlaylist &&
                   !app_->youtube_preview_active() &&
                   app_->active_youtube_playlist() >= 0) {
            const int index = app_->active_youtube_playlist();
            const bool feed =
                static_cast<size_t>(index) < app_->youtube_playlists().size() &&
                app_->youtube_playlists()[static_cast<size_t>(index)].id ==
                    kYouTubeHomePlaylistId;
            if (!feed) {
                app_->remove_tracks_from_youtube_playlist(index, paths);
                handled = true;
            }
        }
        if (handled)
            return;
    }
    if (!search_focused_ && vk == VK_DELETE && delete_sidebar_playlist_selection())
        return;
    if (!search_focused_ && vk == VK_ESCAPE) {
        const bool youtube = sidebar_.tab() == SidebarTab::YouTube;
        if (!sidebar_.playlist_multi_selection(youtube).empty()) {
            clear_sidebar_playlist_selection();
            return;
        }
    }

    // Keyboard navigation inside the playlist queue (always active in Player).
    if (playlist_visible() && !search_focused_ &&
        (playlist_active_ || app_->player_mode())) {
        const int qcount = static_cast<int>(app_->queue_count());
        const int page = std::max(1, playlist_.visible_rows());
        switch (vk) {
        case VK_UP:
            playlist_move_selection(-1);
            return;
        case VK_DOWN:
            playlist_move_selection(1);
            return;
        case VK_PRIOR:
            playlist_move_selection(-page);
            return;
        case VK_NEXT:
            playlist_move_selection(page);
            return;
        case VK_HOME:
            playlist_move_selection(-std::max(1, qcount));
            return;
        case VK_END:
            playlist_move_selection(std::max(1, qcount));
            return;
        case VK_RETURN:
            if (playlist_.selected_autoplay() >= 0)
                app_->play_autoplay_row(playlist_.selected_autoplay());
            else if (playlist_.selected() >= 0)
                app_->play_queue_row(playlist_.selected());
            return;
        case VK_DELETE:
            playlist_remove_selected();
            return;
        default:
            break;
        }
    }

    if (app_->player_mode() && !search_focused_) {
        switch (vk) {
        case VK_SPACE:
            app_->toggle_play_pause();
            return;
        case VK_LEFT:
            seek_by(-5.0);
            return;
        case VK_RIGHT:
            seek_by(5.0);
            return;
        default:
            break;
        }
    }

    if (!search_focused_ && hover_autoplay_row_ >= 0 &&
        app_->main_autoplay_section_visible() && track_list_.selected_count() == 0) {
        if (vk == VK_RETURN) {
            app_->play_autoplay_row(hover_autoplay_row_);
            return;
        }
        if (vk == VK_DELETE) {
            app_->discard_autoplay_row(hover_autoplay_row_);
            return;
        }
    }

    const int page = std::max(1, track_list_.visible_rows());
    switch (vk) {
    case VK_SPACE:
        if (!search_focused_)
            app_->toggle_play_pause();
        break;
    case VK_RETURN:
        play_selected();
        break;
    case VK_UP:
        move_selection(-1, shift);
        break;
    case VK_DOWN:
        move_selection(1, shift);
        break;
    case VK_PRIOR:
        move_selection(-page, shift);
        break;
    case VK_NEXT:
        move_selection(page, shift);
        break;
    case VK_HOME:
        select_to(0, shift);
        break;
    case VK_END:
        if (app_->row_count() > 0)
            select_to(static_cast<int>(app_->row_count()) - 1, shift);
        break;
    case VK_LEFT:
        seek_by(-5.0);
        break;
    case VK_RIGHT:
        seek_by(5.0);
        break;
    case VK_ESCAPE:
        if (!app_->filter_text().empty()) {
            app_->clear_filter();
            on_filter_edited();
        }
        break;
    case VK_BACK:
        if (app_->explorer_mode() && app_->explorer_can_go_up())
            app_->explorer_go_up();
        break;
    default:
        break;
    }
}

void MainWindow::on_char(WPARAM ch)
{
    if (!app_ || !search_focused_)
        return;
    const wchar_t c = static_cast<wchar_t>(ch);
    if (c < 32 || c == 127)
        return;
    const bool youtube_search = app_->youtube_view_active();
    const bool radio_search = app_->radio_view_active();
    std::wstring text = search_box_text();
    int sel_lo = 0, sel_hi = 0;
    if (search_selection(sel_lo, sel_hi)) {
        // Typing replaces the selection.
        text.erase(static_cast<size_t>(sel_lo), static_cast<size_t>(sel_hi - sel_lo));
        search_caret_ = sel_lo;
        search_anchor_ = -1;
    }
    if (text.size() >= 160)
        return;
    search_caret_ = std::clamp(search_caret_, 0, static_cast<int>(text.size()));
    text.insert(static_cast<size_t>(search_caret_), 1, c);
    ++search_caret_;
    search_anchor_ = -1; // typing always ends with a collapsed caret
    search_caret_visible_ = true;
    search_caret_blink_deadline_ms_ = GetTickCount64() + search_caret_interval_ms();
    if (youtube_search) {
        app_->set_youtube_query(text);
    } else if (radio_search) {
        app_->set_radio_query(text);
    } else {
        app_->set_filter(text);
    }
    on_filter_edited();
}

void MainWindow::on_wheel(POINT screen_pt, int delta)
{
    if (!app_ || delta == 0)
        return;
    clear_song_tooltip();
    POINT pt = screen_pt;
    ScreenToClient(hwnd_, &pt);
    int steps = delta / WHEEL_DELTA;
    if (steps == 0)
        steps = delta > 0 ? 1 : -1;

    if (point_in(rc_sidebar_, pt)) {
        sidebar_.scroll_rows(-steps * 3);
        hover_sidebar_ = sidebar_.hit_test(pt);
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        return;
    }
    if (point_in(rc_transport_, pt) && transport_.in_volume_hit(pt)) {
        const int old = app_->settings().volume;
        const int next = volume_after_wheel_delta(old, delta);
        if (next != old) {
            app_->set_volume(next, true);
            show_volume_indicator();
        }
        hover_transport_ = transport_.hit_test(pt, app_->transport_state());
        invalidate_transport();
        return;
    }
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        const size_t count = app_->queue_count();
        playlist_.scroll_rows(-steps * 3, count);
        playlist_.set_hover(-1);
        hover_playlist_row_ = -1;
        invalidate_playlist();
        return;
    }
    if (point_in(track_list_.bounds(), pt)) {
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
            track_list_.scroll_x_by(-steps * s(56));
            invalidate_list();
            return;
        }
        const size_t count = app_->row_count();
        track_list_.scroll_rows(-steps * 3, count);
        track_list_.set_hover(-1);
        track_list_.set_hover_autoplay(-1);
        track_list_.set_hover_autoplay_header(false);
        hover_row_ = -1;
        hover_autoplay_row_ = -1;
        hover_autoplay_header_ = false;
        hover_autoplay_like_ = false;
        invalidate_list();
    }
}

void MainWindow::on_rbutton_up(POINT pt)
{
    if (!app_)
        return;
    POINT screen = pt;
    ClientToScreen(hwnd_, &screen);
    if (!point_in(rc_sidebar_, pt)) {
        clear_sidebar_playlist_selection();
        clear_sidebar_folder_selection();
    }

    if (point_in(rc_transport_, pt) && point_in(transport_.now_playing_rect(), pt)) {
        show_now_playing_menu(screen);
        return;
    }
    if (app_->player_mode() && point_in(rc_now_playing_, pt)) {
        show_now_playing_menu(screen);
        return;
    }

    if (point_in(rc_sidebar_, pt)) {
        const SidebarHit hit = sidebar_.hit_test(pt);
        if (hit.kind == SidebarHit::Playlist || hit.kind == SidebarHit::YouTubePlaylist) {
            const bool youtube = hit.kind == SidebarHit::YouTubePlaylist;
            const size_t index = youtube ? hit.youtube : hit.playlist;
            const std::vector<size_t>& selection =
                sidebar_.playlist_multi_selection(youtube);
            const bool in_selection =
                !sidebar_playlist_protected(youtube, index) &&
                std::find(selection.begin(), selection.end(), index) != selection.end();
            if (!in_selection)
                clear_sidebar_playlist_selection();
            if (!sidebar_playlist_protected(youtube, index)) {
                sidebar_playlist_anchor_valid_ = true;
                sidebar_playlist_anchor_youtube_ = youtube;
                sidebar_playlist_anchor_index_ = index;
            }
        } else {
            clear_sidebar_playlist_selection();
            if (hit.kind == SidebarHit::Root || hit.kind == SidebarHit::Child) {
                const std::wstring folder = sidebar_folder_path(hit);
                if (!folder.empty() && !sidebar_.is_folder_multi_selected(folder)) {
                    sidebar_.set_folder_multi_selection({ folder });
                    sidebar_folder_anchor_path_ = folder;
                    InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
                }
            } else {
                clear_sidebar_folder_selection();
            }
        }
        show_sidebar_menu(screen, hit);
        return;
    }
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        if (playlist_.full_mode() && point_in(playlist_.columns_rect(), pt)) {
            show_playlist_column_menu(screen);
            return;
        }
        const size_t count = app_->queue_count();
        const PlaylistHit hit = playlist_.hit_test(pt, count);
        if (hit.kind == PlaylistHit::AutoplayRow) {
            playlist_active_ = true;
            playlist_.set_selected_autoplay(hit.row);
            invalidate_playlist();
            show_autoplay_menu(screen, hit.row);
        } else if (hit.kind == PlaylistHit::Row) {
            playlist_active_ = true;
            if (playlist_.selected() != hit.row)
                playlist_.set_selected(hit.row, count, false);
            invalidate_playlist();
            show_playlist_menu(screen, hit.row);
        }
        return;
    }
    if (point_in(track_list_.header_rect(), pt)) {
        const ViewMode mode = app_->view_mode();
        if (!fixed_columns_view()) {
            if (mode == ViewMode::YouTubePlaylist || mode == ViewMode::YouTubeSearch)
                show_youtube_column_menu(screen);
            else if (mode == ViewMode::Radio || mode == ViewMode::RadioSearch)
                show_radio_column_menu(screen);
            else
                show_column_menu(screen);
        }
        return;
    }
    if (point_in(track_list_.bounds(), pt)) {
        const TrackListHit hit = track_list_.hit_test(pt, app_->row_count());
        if (hit.kind == TrackListHit::AutoplayRow) {
            playlist_active_ = false;
            show_autoplay_menu(screen, hit.row);
            return;
        }
        if (hit.kind == TrackListHit::AutoplayHeader ||
            hit.kind == TrackListHit::AutoplayToggle)
            return;
        if (hit.kind == TrackListHit::Row) {
            playlist_active_ = false;
            if (!track_list_.is_selected(hit.row))
                select_row(hit.row, false);
            if (app_->view_mode() == ViewMode::SmartList) {
                const SmartGroup& group =
                    app_->smart_list_group(static_cast<size_t>(hit.row));
                show_smart_group_menu(screen, app_->smart_view_kind(), group.name,
                                      group.artist);
            } else if (app_->view_mode() == ViewMode::CollectionList) {
                const CollectionEntry& entry =
                    app_->list_entry(static_cast<size_t>(hit.row));
                switch (app_->collection_kind()) {
                case CollectionKind::FavGroupPlaylists:
                case CollectionKind::YTSavedPlaylists:
                    show_youtube_playlist_menu(screen, entry.action_id);
                    break;
                case CollectionKind::LocalSavedPlaylists:
                    show_saved_playlist_row_menu(screen, entry.action_id);
                    break;
                case CollectionKind::RecentYT:
                    show_recent_search_menu(screen, entry.action_id,
                                            static_cast<size_t>(entry.action_index));
                    break;
                case CollectionKind::RecentRadio:
                    show_recent_search_menu(screen, 2,
                                            static_cast<size_t>(entry.action_index));
                    break;
                default:
                    break; // group lists have no row menu
                }
            } else if (app_->view_mode() == ViewMode::Radio ||
                app_->view_mode() == ViewMode::RadioSearch) {
                show_radio_row_menu(screen, hit.row);
            } else if (app_->explorer_mode()) {
                const ExplorerEntry& entry = app_->explorer_entry(static_cast<size_t>(hit.row));
                if (entry.is_folder)
                    show_explorer_folder_menu(screen, hit.row);
                else
                    show_track_menu(screen, hit.row);
            } else {
                show_track_menu(screen, hit.row);
            }
        }
    }
}

void MainWindow::show_explorer_folder_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    if (row < 0 || static_cast<size_t>(row) >= app_->explorer_entries().size())
        return;
    const ExplorerEntry entry = app_->explorer_entries()[static_cast<size_t>(row)];

    enum {
        CMD_OPEN = 1,
        CMD_PLAY_ALL,
        CMD_REVEAL,
        CMD_COPY_PATH,
        CMD_ADD_QUEUE_FOLDER,
    };
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Open", CMD_OPEN },
                        { L"Play All", CMD_PLAY_ALL },
                        { L"Add to Queue", CMD_ADD_QUEUE_FOLDER } });
    append_menu_group(specs, { make_add_to_playlist_spec(playlists) });
    append_menu_group(specs,
                      { make_submenu_spec(L"Share",
                                          { { L"Copy Path", CMD_COPY_PATH },
                                            { L"Reveal in Explorer", CMD_REVEAL } }) });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_OPEN:
        app_->explorer_enter_folder(entry.full_path);
        break;
    case CMD_PLAY_ALL:
        app_->explorer_play_all(entry.full_path);
        break;
    case CMD_REVEAL:
        app_->reveal_in_explorer(entry.full_path);
        break;
    case CMD_COPY_PATH:
        app_->copy_to_clipboard(entry.full_path);
        break;
    case CMD_ADD_QUEUE_FOLDER:
        app_->add_folder_to_queue(entry.full_path);
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_folder_to_saved_playlist(index, entry.full_path);
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists))
            app_->add_folder_to_saved_playlist(cmd - kMenuPlaylistBase, entry.full_path);
        break;
    }
}

void MainWindow::show_radio_row_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->visible_track(row);
    if (!track)
        return;
    const Track copy = *track;
    const bool liked = app_->is_track_liked(copy);
    enum { CMD_PLAY = 1, CMD_COPY_URL, CMD_REMOVE, CMD_ADD_USER };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs, { { L"Play", CMD_PLAY } });
    append_menu_group(specs,
                      { { liked ? L"Remove from Liked Radios" : L"Add to Liked Radios",
                          liked ? CMD_REMOVE : CMD_ADD_USER } });
    append_menu_group(specs,
                      { make_submenu_spec(L"Share",
                                          { { L"Copy Stream URL", CMD_COPY_URL } }) });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    switch (cmd) {
    case CMD_PLAY:
        app_->play_visible_row(row);
        break;
    case CMD_COPY_URL:
        app_->copy_to_clipboard(copy.path);
        break;
    case CMD_REMOVE:
        app_->remove_user_radio(copy.path);
        break;
    case CMD_ADD_USER: {
        std::wstring error;
        if (!app_->add_radio_to_liked_songs(copy, &error) && !error.empty())
            app_->report_status_error(error);
        break;
    }
    default:
        break;
    }
}

void MainWindow::show_now_playing_menu(POINT screen_pt)
{
    if (!app_)
        return;
    const Track* current = current_playback_track();
    if (!current)
        return;
    const Track copy = *current;
    const bool youtube_track = is_youtube_track_path(copy.path);
    const std::wstring lower_path = to_lower_ascii(copy.path);
    const bool radio_track =
        !youtube_track && (lower_path.rfind(L"http://", 0) == 0 ||
                           lower_path.rfind(L"https://", 0) == 0);
    const bool local_track = !youtube_track && !radio_track;
    const bool can_open_folder = app_->can_open_track_folder(copy.path);
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();
    enum {
        CMD_PLAY = 1,
        CMD_PLAY_NEXT,
        CMD_ADD_QUEUE,
        CMD_ADD_LIKED,
        CMD_GO_ARTIST,
        CMD_GO_ALBUM,
        CMD_OPEN_FOLDER,
        CMD_COPY,
        CMD_REVEAL,
        CMD_GO_ORIGIN
    };
    const bool now_liked = app_->is_track_liked(copy);
    const wchar_t* go_label = app_->go_to_playing_origin_label();
    std::vector<ThemedMenuSpec> specs;
    if (radio_track) {
        // Radio current item: the radio menu (no queue/play-next for stations).
        append_menu_group(specs, { { L"Play", CMD_PLAY } });
        append_menu_group(specs,
                          { { now_liked ? L"Remove from Liked Radios"
                                        : L"Add to Liked Radios",
                              CMD_ADD_LIKED } });
        if (go_label)
            append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Stream URL", CMD_COPY } }) });
    } else {
        append_menu_group(specs,
                          { { L"Play", CMD_PLAY },
                            { L"Play Next", CMD_PLAY_NEXT },
                            { L"Add to Queue", CMD_ADD_QUEUE } });
        std::vector<ThemedMenuSpec> liked_group;
        liked_group.push_back(
            { now_liked ? L"Remove from Liked Songs" : L"Add to Liked Songs",
              CMD_ADD_LIKED });
        liked_group.push_back(youtube_track
                                  ? make_add_to_youtube_playlist_spec(youtube_playlists)
                                  : make_add_to_playlist_spec(playlists));
        append_menu_group(specs, std::move(liked_group));
        if (local_track) {
            std::vector<ThemedMenuSpec> go_items = {
                { L"Artist", CMD_GO_ARTIST },
                { L"Album", CMD_GO_ALBUM },
            };
            if (can_open_folder)
                go_items.push_back({ L"Folder", CMD_OPEN_FOLDER });
            std::vector<ThemedMenuSpec> go_group = {
                make_submenu_spec(L"Go to", std::move(go_items)) };
            if (go_label)
                go_group.push_back({ go_label, CMD_GO_ORIGIN });
            append_menu_group(specs, std::move(go_group));
        } else if (go_label) {
            append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
        }
        std::vector<ThemedMenuSpec> share_items = {
            { youtube_track ? L"Copy Link" : L"Copy Path", CMD_COPY },
        };
        if (local_track)
            share_items.push_back({ L"Reveal in Explorer", CMD_REVEAL });
        append_menu_group(specs, { make_submenu_spec(L"Share", std::move(share_items)) });
    }

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    switch (cmd) {
    case CMD_PLAY:
        if (radio_track) {
            if (app_->radio_group_queue() && app_->queue_current_index() >= 0)
                app_->play_queue_row(app_->queue_current_index());
            else
                app_->play_radio_station(copy);
        } else if (app_->queue_current_index() >= 0) {
            app_->play_queue_row(app_->queue_current_index());
        }
        break;
    case CMD_PLAY_NEXT:
        if (!radio_track)
            app_->play_next_tracks({ copy });
        break;
    case CMD_ADD_LIKED:
        app_->toggle_track_liked_songs(copy);
        break;
    case CMD_ADD_QUEUE:
        if (!radio_track)
            app_->add_to_queue_tracks({ copy });
        break;
    case CMD_GO_ARTIST:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_artist(copy);
        }
        break;
    case CMD_GO_ALBUM:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_album(copy);
        }
        break;
    case CMD_OPEN_FOLDER:
        if (local_track && can_open_folder) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_folder(copy.path);
        }
        break;
    case CMD_COPY:
        if (youtube_track)
            app_->copy_to_clipboard(
                youtube_watch_url(youtube_video_id_from_path(copy.path)));
        else
            app_->copy_to_clipboard(copy.path);
        break;
    case CMD_REVEAL:
        if (local_track)
            app_->reveal_in_explorer(copy.path);
        break;
    case CMD_GO_ORIGIN:
        go_to_playing_origin();
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, std::vector<Track>{ copy });
        break;
    }
    case kMenuNewYouTubePlaylist: {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists))
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase,
                                               std::vector<Track>{ copy });
        else if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            const int index = resolve_youtube_playlist_menu_index(youtube_playlists, cmd);
            if (index >= 0)
                app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        }
        break;
    }
}

void MainWindow::show_track_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->visible_track(row);
    if (!track)
        return;
    const Track copy = *track;
    auto action_tracks = [this, &copy]() {
        std::vector<Track> tracks = selected_visible_tracks();
        if (tracks.empty())
            tracks.push_back(copy);
        return tracks;
    };
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();
    if (app_->view_mode() == ViewMode::YouTubeSearch) {
        if (app_->youtube_search_songs()) {
            enum {
                CMD_PLAY = 1,
                CMD_PLAY_NEXT,
                CMD_ADD_QUEUE,
                CMD_ADD_LIKED,
                CMD_COPY_LINK,
            };
            const bool yt_liked = app_->is_track_liked(copy);
            std::vector<ThemedMenuSpec> specs;
            {
                std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
                if (app_->queue_count() > 0 || app_->radio_active())
                    play_group.push_back({ L"Play Next", CMD_PLAY_NEXT });
                play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
                append_menu_group(specs, std::move(play_group));
            }
            append_menu_group(specs,
                              { { yt_liked ? L"Remove from Liked Songs"
                                           : L"Add to Liked Songs",
                                  CMD_ADD_LIKED },
                                make_add_to_youtube_playlist_spec(youtube_playlists) });
            append_menu_group(specs,
                              { make_submenu_spec(L"Share",
                                                  { { L"Copy Link", CMD_COPY_LINK } }) });
            const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
            switch (cmd) {
            case CMD_PLAY: {
                const std::vector<int> selected = track_list_.selected_rows();
                if (selected.size() > 1 &&
                    std::find(selected.begin(), selected.end(), row) != selected.end()) {
                    app_->play_visible_rows(selected, row);
                } else {
                    app_->play_visible_rows({ row }, row);
                }
                break;
            }
            case CMD_PLAY_NEXT:
                app_->play_next_tracks(action_tracks());
                break;
            case CMD_ADD_QUEUE:
                app_->add_to_queue_tracks(action_tracks());
                break;
            case CMD_ADD_LIKED:
                if (yt_liked) {
                    for (const Track& t : action_tracks())
                        app_->remove_track_from_liked_songs(t);
                } else {
                    app_->add_tracks_to_liked_songs(action_tracks());
                }
                break;
            case kMenuNewYouTubePlaylist: {
                const int index = prompt_create_youtube_playlist();
                if (index >= 0)
                    app_->add_tracks_to_youtube_playlist(index, action_tracks());
                break;
            }
            case CMD_COPY_LINK: {
                const std::wstring link =
                    youtube_watch_url(youtube_video_id_from_path(copy.path));
                app_->copy_to_clipboard(link.empty() ? copy.path : link);
                break;
            }
            default:
                if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
                    const int target =
                        resolve_youtube_playlist_menu_index(youtube_playlists, cmd);
                    if (target >= 0)
                        app_->add_tracks_to_youtube_playlist(target, action_tracks());
                }
                break;
            }
            return;
        }
        enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_SAVE, CMD_COPY_LINK };
        const bool saved = app_->youtube_playlist_index_for_url(copy.path) >= 0;
        std::vector<ThemedMenuSpec> specs;
        {
            std::vector<ThemedMenuSpec> play_group = {
                { L"Play", CMD_PLAY },
                { L"Add to Queue", CMD_ADD_QUEUE },
            };
            if (!saved)
                play_group.push_back({ L"Save Playlist", CMD_SAVE });
            append_menu_group(specs, std::move(play_group));
        }
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Link", CMD_COPY_LINK } }) });
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
        if (cmd == CMD_PLAY)
            app_->play_youtube_search_playlist(row);
        else if (cmd == CMD_ADD_QUEUE)
            app_->queue_youtube_search_playlist(row);
        else if (cmd == CMD_SAVE) {
            std::wstring error;
            if (!app_->add_youtube_playlist(copy.path, &error, false) && !error.empty())
                app_->report_status_error(error);
        } else if (cmd == CMD_COPY_LINK) {
            app_->copy_to_clipboard(copy.path);
        }
        return;
    }
    const bool youtube_track = is_youtube_track_path(copy.path);
    const std::wstring lower_path = to_lower_ascii(copy.path);
    const bool local_track =
        !youtube_track && lower_path.rfind(L"http://", 0) != 0 &&
        lower_path.rfind(L"https://", 0) != 0;
    const bool in_saved_playlist =
        app_->view_mode() == ViewMode::SavedPlaylist && !app_->explorer_mode();
    const bool in_youtube_playlist =
        app_->view_mode() == ViewMode::YouTubePlaylist && !app_->youtube_preview_active();
    const bool in_playlist_view =
        in_saved_playlist ||
        (app_->view_mode() == ViewMode::YouTubePlaylist && !app_->explorer_mode());
    const wchar_t* go_label =
        in_playlist_view ? app_->go_to_playing_origin_label() : nullptr;
    const bool can_open_folder = app_->can_open_track_folder(copy.path);
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();

    enum {
        CMD_PLAY = 1,
        CMD_PLAY_NEXT,
        CMD_ADD_QUEUE,
        CMD_ADD_LIKED,
        CMD_REMOVE_FROM_PLAYLIST,
        CMD_GO_ARTIST,
        CMD_GO_ALBUM,
        CMD_OPEN_FOLDER,
        CMD_COPY_PATH,
        CMD_REVEAL,
        CMD_GO_ORIGIN,
    };

    const bool liked = app_->is_track_liked(copy);
    std::vector<ThemedMenuSpec> specs;
    {
        std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
        if (app_->queue_count() > 0 || app_->radio_active())
            play_group.push_back({ L"Play Next", CMD_PLAY_NEXT });
        play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
        append_menu_group(specs, std::move(play_group));
    }
    std::vector<ThemedMenuSpec> liked_group = {
        { liked ? L"Remove from Liked Songs" : L"Add to Liked Songs", CMD_ADD_LIKED },
    };
    liked_group.push_back(youtube_track
                              ? make_add_to_youtube_playlist_spec(youtube_playlists)
                              : make_add_to_playlist_spec(playlists));
    append_menu_group(specs, std::move(liked_group));
    if (local_track) {
        std::vector<ThemedMenuSpec> go_items = {
            { L"Artist", CMD_GO_ARTIST },
            { L"Album", CMD_GO_ALBUM },
        };
        if (can_open_folder)
            go_items.push_back({ L"Folder", CMD_OPEN_FOLDER });
        std::vector<ThemedMenuSpec> go_group = {
            make_submenu_spec(L"Go to", std::move(go_items)) };
        if (go_label)
            go_group.push_back({ go_label, CMD_GO_ORIGIN });
        append_menu_group(specs, std::move(go_group));
    } else if (go_label) {
        append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
    }
    std::vector<ThemedMenuSpec> share_items = {
        { youtube_track ? L"Copy Link" : L"Copy Path", CMD_COPY_PATH },
    };
    if (local_track)
        share_items.push_back({ L"Reveal in Explorer", CMD_REVEAL });
    append_menu_group(specs, { make_submenu_spec(L"Share", std::move(share_items)) });
    if (in_saved_playlist || in_youtube_playlist)
        append_menu_group(specs,
                          { { L"Remove from Playlist", CMD_REMOVE_FROM_PLAYLIST } });

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY: {
        std::vector<int> rows = track_list_.selected_rows();
        if (rows.size() > 1 &&
            std::find(rows.begin(), rows.end(), row) != rows.end()) {
            app_->play_visible_rows(rows, row);
        } else {
            app_->play_visible_rows({ row }, row);
        }
        break;
    }
    case CMD_PLAY_NEXT:
        app_->play_next_tracks(action_tracks());
        break;
    case CMD_ADD_QUEUE:
        app_->add_to_queue_tracks(action_tracks());
        break;
    case CMD_ADD_LIKED:
        if (liked) {
            for (const Track& t : action_tracks())
                app_->remove_track_from_liked_songs(t);
        } else {
            app_->add_tracks_to_liked_songs(action_tracks());
        }
        break;
    case CMD_GO_ARTIST:
        if (local_track)
            app_->open_track_artist(copy);
        break;
    case CMD_GO_ALBUM:
        if (local_track)
            app_->open_track_album(copy);
        break;
    case CMD_OPEN_FOLDER:
        if (can_open_folder)
            app_->open_track_folder(copy.path);
        break;
    case CMD_REMOVE_FROM_PLAYLIST: {
        std::vector<std::wstring> paths;
        for (int r : track_list_.selected_rows()) {
            const std::wstring path = app_->visible_path(r);
            if (!path.empty())
                paths.push_back(path);
        }
        if (paths.empty())
            paths.push_back(copy.path);
        if (in_youtube_playlist)
            app_->remove_tracks_from_youtube_playlist(app_->active_youtube_playlist(), paths);
        else
            app_->remove_tracks_from_current_playlist(paths);
        break;
    }
    case CMD_COPY_PATH: {
        std::wstring text;
        for (int r : track_list_.selected_rows()) {
            const std::wstring path = app_->visible_path(r);
            if (path.empty())
                continue;
            if (!text.empty())
                text += L"\r\n";
            text += youtube_track ? youtube_watch_url(youtube_video_id_from_path(path)) : path;
        }
        if (text.empty())
            text = youtube_track ? youtube_watch_url(youtube_video_id_from_path(copy.path))
                                 : copy.path;
        app_->copy_to_clipboard(text);
        break;
    }
    case CMD_REVEAL: {
        const std::vector<int> rows = track_list_.selected_rows();
        const std::wstring path =
            rows.empty() ? copy.path : app_->visible_path(rows.front());
        app_->reveal_in_explorer(path.empty() ? copy.path : path);
        break;
    }
    case CMD_GO_ORIGIN:
        go_to_playing_origin();
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, action_tracks());
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists)) {
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase, action_tracks());
        } else if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            const int target = resolve_youtube_playlist_menu_index(youtube_playlists, cmd);
            if (target >= 0)
                app_->add_tracks_to_youtube_playlist(target, action_tracks());
        } else if (cmd == kMenuNewYouTubePlaylist) {
            const int index = prompt_create_youtube_playlist();
            if (index >= 0)
                app_->add_tracks_to_youtube_playlist(index, action_tracks());
        }
        break;
    }
}

void MainWindow::show_playlist_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->queue_track(static_cast<size_t>(row));
    if (!track)
        return;
    const Track copy = *track;
    const std::wstring path = copy.path;
    const bool youtube_track = is_youtube_track_path(path);
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();

    enum {
        CMD_PLAY = 1,
        CMD_PLAY_NEXT,
        CMD_ADD_QUEUE,
        CMD_ADD_LIKED,
        CMD_REMOVE,
        CMD_COPY_PATH,
        CMD_REVEAL,
        CMD_OPEN_FOLDER,
        CMD_OPEN_ARTIST,
        CMD_OPEN_ALBUM,
        CMD_GO_ORIGIN
    };
    const std::wstring lower_path = to_lower_ascii(path);
    const bool local_track =
        !youtube_track && lower_path.rfind(L"http://", 0) != 0 &&
        lower_path.rfind(L"https://", 0) != 0;
    const bool radio_track =
        !youtube_track && (lower_path.rfind(L"http://", 0) == 0 ||
                           lower_path.rfind(L"https://", 0) == 0);
    const bool can_open_folder = app_->can_open_track_folder(path);
    const bool liked = app_->is_track_liked(copy);
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();
    const wchar_t* go_label = app_->go_to_playing_origin_label();
    std::vector<ThemedMenuSpec> specs;
    if (radio_track) {
        append_menu_group(specs, { { L"Play", CMD_PLAY } });
        append_menu_group(specs,
                          { { liked ? L"Remove from Liked Radios"
                                    : L"Add to Liked Radios",
                              CMD_ADD_LIKED } });
        if (go_label)
            append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
        append_menu_group(specs,
                          { make_submenu_spec(
                              L"Share", { { L"Copy Stream URL", CMD_COPY_PATH } }) });
        append_menu_group(specs, { { L"Remove from Queue", CMD_REMOVE } });
    } else {
        // Same track-row menu as its row type (UI 5): Play, Play Next (with a
        // queue target), Add to Queue first; Remove from Queue closes it.
        std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
        if (app_->queue_count() > 0 || app_->radio_active())
            play_group.push_back({ L"Play Next", CMD_PLAY_NEXT });
        play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
        append_menu_group(specs, std::move(play_group));
        std::vector<ThemedMenuSpec> liked_group = {
            { liked ? L"Remove from Liked Songs" : L"Add to Liked Songs", CMD_ADD_LIKED },
        };
        liked_group.push_back(youtube_track
                                  ? make_add_to_youtube_playlist_spec(youtube_playlists)
                                  : make_add_to_playlist_spec(playlists));
        append_menu_group(specs, std::move(liked_group));
        if (local_track) {
            std::vector<ThemedMenuSpec> go_items = {
                { L"Artist", CMD_OPEN_ARTIST },
                { L"Album", CMD_OPEN_ALBUM },
            };
            if (can_open_folder)
                go_items.push_back({ L"Folder", CMD_OPEN_FOLDER });
            std::vector<ThemedMenuSpec> go_group = {
                make_submenu_spec(L"Go to", std::move(go_items)) };
            if (go_label)
                go_group.push_back({ go_label, CMD_GO_ORIGIN });
            append_menu_group(specs, std::move(go_group));
        } else if (go_label) {
            append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
        }
        std::vector<ThemedMenuSpec> share_items = {
            { youtube_track ? L"Copy Link" : L"Copy Path", CMD_COPY_PATH },
        };
        if (local_track)
            share_items.push_back({ L"Reveal in Explorer", CMD_REVEAL });
        append_menu_group(specs, { make_submenu_spec(L"Share", std::move(share_items)) });
        append_menu_group(specs, { { L"Remove from Queue", CMD_REMOVE } });
    }
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_queue_row(row);
        break;
    case CMD_PLAY_NEXT:
        app_->play_next_tracks(std::vector<Track>{ copy });
        break;
    case CMD_ADD_QUEUE:
        app_->add_to_queue_tracks(std::vector<Track>{ copy });
        break;
    case CMD_ADD_LIKED:
        app_->toggle_track_liked_songs(copy);
        break;
    case CMD_OPEN_FOLDER:
        if (can_open_folder) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_folder(path);
        }
        break;
    case CMD_OPEN_ARTIST:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_artist(copy);
        }
        break;
    case CMD_OPEN_ALBUM:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_album(copy);
        }
        break;
    case CMD_REMOVE:
        app_->remove_queue_row(row);
        break;
    case CMD_COPY_PATH:
        app_->copy_to_clipboard(youtube_track
                                    ? youtube_watch_url(youtube_video_id_from_path(path))
                                    : path);
        break;
    case CMD_REVEAL:
        app_->reveal_in_explorer(path);
        break;
    case CMD_GO_ORIGIN:
        go_to_playing_origin();
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, std::vector<Track>{ copy });
        break;
    }
    case kMenuNewYouTubePlaylist: {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists)) {
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase,
                                               std::vector<Track>{ copy });
        } else if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            const int target = resolve_youtube_playlist_menu_index(youtube_playlists, cmd);
            if (target >= 0)
                app_->add_tracks_to_youtube_playlist(target, std::vector<Track>{ copy });
        }
        break;
    }
}

void MainWindow::show_autoplay_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->autoplay_track_at(static_cast<size_t>(row));
    if (!track)
        return;
    const Track copy = *track;
    const bool liked = app_->is_track_liked(copy);
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();

    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_ADD_LIKED, CMD_COPY_LINK, CMD_DISCARD };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs, { { L"Play", CMD_PLAY }, { L"Add to Queue", CMD_ADD_QUEUE } });
    std::vector<ThemedMenuSpec> liked_group = {
        { liked ? L"Remove from Liked Songs" : L"Add to Liked Songs", CMD_ADD_LIKED },
    };
    liked_group.push_back(make_add_to_youtube_playlist_spec(youtube_playlists));
    append_menu_group(specs, std::move(liked_group));
    append_menu_group(specs,
                      { make_submenu_spec(L"Share", { { L"Copy Link", CMD_COPY_LINK } }) });
    append_menu_group(specs, { { L"Remove from Recommended", CMD_DISCARD } });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_autoplay_row(row);
        break;
    case CMD_ADD_QUEUE:
        app_->promote_autoplay_row(row);
        break;
    case CMD_ADD_LIKED:
        app_->toggle_track_liked_songs(copy);
        break;
    case CMD_COPY_LINK:
        app_->copy_to_clipboard(
            youtube_watch_url(youtube_video_id_from_path(copy.path)));
        break;
    case CMD_DISCARD:
        app_->discard_autoplay_row(row);
        break;
    case kMenuNewYouTubePlaylist: {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        break;
    }
    default:
        if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            const int target = resolve_youtube_playlist_menu_index(youtube_playlists, cmd);
            if (target >= 0)
                app_->add_tracks_to_youtube_playlist(target, std::vector<Track>{ copy });
        }
        break;
    }
}

void MainWindow::show_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    if (track_list_.list_mode())
        return; // group-list rows have only the Title column
    const bool exp = app_->explorer_mode();
    const int ncols = COL_COUNT;
    const uint32_t mask = app_->settings().visible_columns;
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001, CMD_DEFAULT_SORT = 1002 };
    std::vector<ThemedMenuSpec> specs;
    for (int c = 0; c < ncols; ++c) {
        const bool checked = (mask & track_list_column_bit(c)) != 0;
        ThemedMenuSpec spec;
        spec.text = track_list_column_label(c);
        spec.id = c + 1;
        spec.checked = checked;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    specs.push_back({ L"Default sort order", CMD_DEFAULT_SORT });

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    if (cmd == CMD_DEFAULT_SORT)
        app_->reset_view_sort_default();
    else if (cmd == CMD_AUTOFIT) {
        const std::vector<int> widths = track_list_.auto_fit_widths(*app_, exp ? app_ : nullptr);
        if (exp)
            app_->set_explorer_column_widths(widths);
        else
            app_->set_library_column_widths(widths);
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        if (exp)
            app_->set_explorer_column_widths({});
        else
            app_->set_library_column_widths({});
    } else if (cmd >= 1 && cmd <= ncols) {
        const uint32_t bit = track_list_column_bit(cmd - 1);
        const uint32_t next = mask ^ bit;
        // At least one column always stays visible.
        if (next != 0)
            app_->set_visible_columns(next);
    }
}

void MainWindow::show_playlist_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    static const wchar_t* const kLabels[PlaylistSidebar::FCOL_COUNT] = {
        L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format",
    };
    const uint32_t mask = app_->settings().visible_columns;
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001, CMD_DEFAULT_ORDER = 1002 };
    std::vector<ThemedMenuSpec> specs;
    for (int c = 0; c < PlaylistSidebar::FCOL_COUNT; ++c) {
        if (queue_all_youtube_ &&
            (c == PlaylistSidebar::FCOL_FORMAT || c == PlaylistSidebar::FCOL_ALBUM))
            continue; // Format/Album columns are hidden for YouTube queues
        ThemedMenuSpec spec;
        spec.text = kLabels[c];
        spec.id = c + 1;
        spec.checked = (mask & track_list_column_bit(c)) != 0;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    specs.push_back({ L"Default order", CMD_DEFAULT_ORDER });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    if (cmd == CMD_DEFAULT_ORDER) {
        app_->reset_playlist_order();
        invalidate_playlist();
    } else if (cmd == CMD_AUTOFIT) {
        app_->set_playlist_column_widths(playlist_.auto_fit_widths(*app_));
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        app_->set_playlist_column_widths({});
    } else if (cmd >= 1 && cmd <= PlaylistSidebar::FCOL_COUNT) {
        const uint32_t next = mask ^ track_list_column_bit(cmd - 1);
        if ((next & kPlaylistVisibleColumnsMask) != 0)
            app_->set_visible_columns(next);
    }
}

void MainWindow::show_youtube_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    const bool playlist_search = app_->view_mode() == ViewMode::YouTubeSearch &&
                                 !app_->youtube_search_songs();
    const bool song_search = app_->view_mode() == ViewMode::YouTubeSearch &&
                             app_->youtube_search_songs();
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001 };
    struct ColumnSpec {
        int column;
        const wchar_t* label;
    };
    static const ColumnSpec kPlaylistColumns[] = {
        { COL_NUMBER, L"#" },       { COL_TITLE, L"Title" }, { COL_ARTIST, L"Channel" },
        { COL_ALBUM, L"Playlist" }, { COL_DURATION, L"Duration" },
    };
    static const ColumnSpec kSearchColumns[] = {
        { COL_NUMBER, L"#" },     { COL_TITLE, L"Playlist" },
        { COL_ARTIST, L"Channel" }, { COL_PATH, L"Link" },
    };
    static const ColumnSpec kSongSearchColumns[] = {
        { COL_NUMBER, L"#" }, { COL_TITLE, L"Title" }, { COL_ARTIST, L"Channel" },
        { COL_DURATION, L"Duration" },
    };
    const uint32_t mask = playlist_search
                              ? app_->settings().youtube_search_visible_columns
                              : (song_search
                                     ? app_->settings().youtube_song_search_visible_columns
                                     : app_->settings().youtube_visible_columns);
    const uint32_t allowed = playlist_search
                                 ? kYouTubeSearchColumnsAllowed
                                 : (song_search ? kYouTubeSongSearchColumnsAllowed
                                                : kYouTubeColumnsAllowed);
    const ColumnSpec* columns = playlist_search
                                    ? kSearchColumns
                                    : (song_search ? kSongSearchColumns : kPlaylistColumns);
    const int column_count = playlist_search ? 4 : (song_search ? 4 : 5);
    std::vector<ThemedMenuSpec> specs;
    for (int i = 0; i < column_count; ++i) {
        const ColumnSpec& col = columns[i];
        if (track_list_.hide_playlist_column() && col.column == COL_ALBUM)
            continue; // Playlist column is force-hidden in this view
        ThemedMenuSpec spec;
        spec.text = col.label;
        spec.id = col.column + 1;
        spec.checked = (mask & track_list_column_bit(col.column)) != 0;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    if (cmd == CMD_AUTOFIT) {
        const std::vector<int> widths = track_list_.auto_fit_widths(*app_, nullptr);
        if (playlist_search)
            app_->set_youtube_search_column_widths(widths);
        else if (song_search)
            app_->set_youtube_song_search_column_widths(widths);
        else
            app_->set_youtube_column_widths(widths);
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        if (playlist_search)
            app_->set_youtube_search_column_widths({});
        else if (song_search)
            app_->set_youtube_song_search_column_widths({});
        else
            app_->set_youtube_column_widths({});
    } else if (cmd >= 1) {
        const int column = cmd - 1;
        if (column < 0 || column >= COL_COUNT)
            return;
        const uint32_t bit = track_list_column_bit(column);
        if ((bit & allowed) == 0)
            return;
        const uint32_t next = mask ^ bit;
        if ((next & allowed) == 0)
            return; // keep at least one column visible
        if (playlist_search)
            app_->set_youtube_search_visible_columns(next);
        else if (song_search)
            app_->set_youtube_song_search_visible_columns(next);
        else
            app_->set_youtube_visible_columns(next);
    }
}

void MainWindow::show_radio_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    struct RadioColumnSpec {
        int column;
        const wchar_t* label;
    };
    static const RadioColumnSpec kColumns[] = {
        { COL_NUMBER, L"#" },       { COL_TITLE, L"Station" }, { COL_ARTIST, L"Tags" },
        { COL_ALBUM, L"Country" },  { COL_FORMAT, L"Format" },
    };
    const uint32_t mask = app_->settings().radio_visible_columns;
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001 };
    std::vector<ThemedMenuSpec> specs;
    for (const RadioColumnSpec& col : kColumns) {
        ThemedMenuSpec spec;
        spec.text = col.label;
        spec.id = col.column + 1;
        spec.checked = (mask & track_list_column_bit(col.column)) != 0;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    if (cmd == CMD_AUTOFIT) {
        app_->set_radio_column_widths(track_list_.auto_fit_widths(*app_, nullptr));
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        app_->set_radio_column_widths({});
    } else if (cmd >= 1) {
        const int column = cmd - 1;
        if (column < 0 || column >= COL_COUNT)
            return;
        const uint32_t bit = track_list_column_bit(column);
        if ((bit & kRadioColumnsAllowed) == 0)
            return;
        const uint32_t next = mask ^ bit;
        if ((next & kRadioColumnsAllowed) == 0)
            return;
        app_->set_radio_visible_columns(next);
    }
}

void MainWindow::show_playlists_header_menu(POINT screen_pt)
{
    if (!app_)
        return;
    enum { CMD_NEW = 1, CMD_IMPORT };
    const std::vector<ThemedMenuSpec> specs = {
        { L"New Playlist...", CMD_NEW },
        { L"Import M3U8...", CMD_IMPORT },
    };
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_NEW:
        prompt_new_saved_playlist();
        break;
    case CMD_IMPORT:
        app_->import_saved_playlist_dialog();
        break;
    default:
        break;
    }
}

int MainWindow::prompt_create_saved_playlist()
{
    if (!app_)
        return -1;
    std::wstring name;
    if (!prompt_text(hwnd_, app_->theme(), L"New Playlist", L"Playlist name",
                     themed_menu_last_filter(), L"Create", name)) {
        return -1;
    }
    return app_->create_saved_playlist(name);
}

void MainWindow::prompt_add_user_radio()
{
    if (!app_)
        return;
    std::wstring name;
    if (!prompt_text(hwnd_, app_->theme(), L"Add Radio", L"Station name", L"", L"Next",
                     name)) {
        return;
    }
    std::wstring label = L"Stream URL (http:// or https://)";
    for (int attempt = 0; attempt < 4; ++attempt) {
        std::wstring url;
        if (!prompt_text(hwnd_, app_->theme(), L"Add Radio", label, std::wstring(), L"Add",
                         url, 512)) {
            return;
        }
        std::wstring error;
        if (app_->add_user_radio(name, url, &error))
            return;
        label = error.empty() ? L"Stream URL (http:// or https://)" : error;
    }
}

void MainWindow::prompt_add_youtube_playlist()
{
    if (!app_)
        return;
    std::wstring label = L"Playlist link (YouTube or YouTube Music)";
    for (int attempt = 0; attempt < 4; ++attempt) {
        std::wstring url;
        if (!prompt_text(hwnd_, app_->theme(), L"Add YouTube Playlist", label, std::wstring(),
                         L"Add", url, 512))
            return;
        std::wstring error;
        if (app_->add_youtube_playlist(url, &error))
            return;
        label = error.empty() ? L"Playlist link (YouTube or YouTube Music)" : error;
    }
}

int MainWindow::prompt_create_youtube_playlist()
{
    if (!app_)
        return -1;
    std::wstring name;
    if (!prompt_text(hwnd_, app_->theme(), L"New YouTube Playlist", L"Playlist name",
                     themed_menu_last_filter(), L"Create", name, 80, true)) {
        return -1;
    }
    return app_->create_youtube_playlist(name);
}

void MainWindow::show_youtube_add_menu(POINT screen_pt)
{
    if (!app_)
        return;
    enum { CMD_NEW = 1, CMD_URL };
    const std::vector<ThemedMenuSpec> specs = {
        { L"New Playlist...", CMD_NEW },
        { L"", 0, true },
        { L"Add Playlist by URL...", CMD_URL },
    };
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    if (cmd == CMD_NEW) {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->open_youtube_playlist(index);
    } else if (cmd == CMD_URL) {
        prompt_add_youtube_playlist();
    }
}

void MainWindow::show_youtube_playlist_menu(POINT screen_pt, int index)
{
    if (!app_)
        return;
    if (index < 0 || index >= static_cast<int>(app_->youtube_playlists().size()))
        return;
    const YouTubePlaylist& playlist = app_->youtube_playlists()[static_cast<size_t>(index)];
    const std::wstring title = playlist.title;
    const std::wstring url = playlist.url;
    const bool local = is_youtube_local_playlist_id(playlist.id);
    const bool liked = playlist.id == kYouTubeLikedPlaylistId;
    const bool home = playlist.id == kYouTubeHomePlaylistId;
    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_REFRESH, CMD_RENAME, CMD_REMOVE, CMD_COPY_LINK };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Play", CMD_PLAY }, { L"Add to Queue", CMD_ADD_QUEUE } });
    if (!local && !url.empty())
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Link", CMD_COPY_LINK } }) });
    if (!local || home)
        append_menu_group(specs, { { L"Refresh", CMD_REFRESH } });
    if (!liked && !home) {
        append_menu_group(specs, { { L"Rename...", CMD_RENAME } });
        append_menu_group(specs, { { L"Remove", CMD_REMOVE } });
    }
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    switch (cmd) {
    case CMD_PLAY:
        // "Play" must play (like the saved-playlist and search-playlist
        // menus), not just open the view.
        app_->open_youtube_playlist(index);
        if (app_->row_count() > 0)
            app_->play_visible_rows({ 0 }, 0);
        break;
    case CMD_ADD_QUEUE:
        app_->queue_youtube_playlist(index);
        break;
    case CMD_COPY_LINK:
        app_->copy_to_clipboard(url);
        break;
    case CMD_REFRESH:
        if (home)
            app_->refresh_youtube_home();
        else
            app_->refresh_youtube_playlist(index);
        break;
    case CMD_RENAME: {
        std::wstring value;
        if (prompt_text(hwnd_, app_->theme(), L"Rename Playlist", L"Playlist name", title,
                        L"Rename", value, 80, false,
                        [this, index](const std::wstring& candidate) {
                            return app_->youtube_playlist_rename_error(index, candidate);
                        })) {
            app_->rename_youtube_playlist(index, value);
        }
        break;
    }
    case CMD_REMOVE:
        confirm_delete_sidebar_playlists(true, { static_cast<size_t>(index) });
        break;
    default:
        break;
    }
}

void MainWindow::prompt_new_saved_playlist()
{
    const int index = prompt_create_saved_playlist();
    if (index >= 0)
        app_->open_saved_playlist(index);
}

void MainWindow::prompt_rename_saved_playlist(int index)
{
    if (!app_)
        return;
    if (index < 0 || index >= static_cast<int>(app_->saved_playlists().size()))
        return;
    if (sidebar_playlist_protected(false, static_cast<size_t>(index)))
        return;
    const std::wstring name = app_->saved_playlists()[static_cast<size_t>(index)].name;
    std::wstring value;
    if (prompt_text(hwnd_, app_->theme(), L"Rename Playlist", L"Playlist name", name,
                    L"Rename", value, 80, false,
                    [this, index](const std::wstring& candidate) {
                        return app_->saved_playlist_rename_error(index, candidate);
                    })) {
        if (app_->rename_saved_playlist(index, value))
            rewrite_history_playlist_key(name, normalize_playlist_name(value));
    }
}

const Track* MainWindow::current_playback_track() const
{
    if (!app_)
        return nullptr;
    if (app_->radio_active())
        return app_->current_radio_track();
    if (const Track* active = app_->current_playback_track())
        return active;
    const int current = app_->queue_current_index();
    return current >= 0 ? app_->queue_track(static_cast<size_t>(current)) : nullptr;
}

void MainWindow::toggle_current_liked(POINT screen_chip_anchor)
{
    if (!app_)
        return;
    const Track* current = current_playback_track();
    if (!current)
        return;
    if (app_->is_track_liked(*current)) {
        // Open above the liked chip, left-aligned so the popover extends
        // right over the empty player pane instead of dropping over the
        // album art/bottom edge.
        open_playlist_picker(*current, screen_chip_anchor, true);
    } else {
        app_->add_tracks_to_liked_songs({ *current });
    }
}

void MainWindow::open_playlist_picker(const Track& track, POINT screen_anchor,
                                      bool open_above_right)
{
    if (!app_)
        return;
    const PlaylistChoiceData data = app_->playlist_choice_data(track);
    std::vector<PlaylistPickerItem> items;
    items.reserve(data.entries.size());
    for (const PlaylistChoiceEntry& entry : data.entries) {
        PlaylistPickerItem item;
        item.id = entry.id;
        item.name = entry.name;
        item.song_count = entry.song_count;
        item.checked = entry.checked;
        item.liked = entry.liked;
        items.push_back(std::move(item));
    }
    PlaylistPickerResult result;
    const bool allow_new = data.source != PlaylistChoiceSource::Radio;
    if (!pick_playlists(hwnd_, app_->theme(), ui_dpi(), L"Add to playlist", items, allow_new,
                        screen_anchor, open_above_right, result)) {
        return;
    }
    apply_playlist_picker_result(track, data.source == PlaylistChoiceSource::YouTube,
                                 result.create_new, result.selected_ids);
}

void MainWindow::apply_playlist_picker_result(const Track& track, bool youtube, bool create_new,
                                              const std::vector<int>& selected_ids)
{
    if (!app_)
        return;
    if (create_new) {
        const Track copy = track;
        const int index =
            youtube ? prompt_create_youtube_playlist() : prompt_create_saved_playlist();
        if (index >= 0) {
            if (youtube)
                app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
            else
                app_->add_tracks_to_saved_playlist(index, std::vector<Track>{ copy });
        }
        return;
    }
    app_->apply_playlist_choice(track, selected_ids);
}

void MainWindow::show_saved_playlist_row_menu(POINT screen_pt, int index)
{
    if (!app_)
        return;
    if (index < 0 || index >= static_cast<int>(app_->saved_playlists().size()))
        return;
    const std::wstring name = app_->saved_playlists()[static_cast<size_t>(index)].name;
    const bool liked = text_fold_equals(name, kLikedSongsName);

    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_RENAME, CMD_DUPLICATE, CMD_EXPORT, CMD_DELETE, CMD_REVEAL };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Play", CMD_PLAY }, { L"Add to Queue", CMD_ADD_QUEUE } });
    if (!liked) {
        // System Liked Songs keeps only Play / Add to Queue.
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Reveal in Explorer", CMD_REVEAL },
                                                { L"Export M3U8...", CMD_EXPORT } }) });
        append_menu_group(specs, { { L"Rename...", CMD_RENAME }, { L"Duplicate", CMD_DUPLICATE } });
        append_menu_group(specs, { { L"Delete", CMD_DELETE } });
    }
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_saved_playlist(index);
        break;
    case CMD_ADD_QUEUE:
        if (index >= 0 && index < static_cast<int>(app_->saved_playlists().size()))
            app_->add_to_queue_tracks(app_->saved_playlists()[static_cast<size_t>(index)].tracks);
        break;
    case CMD_RENAME:
        prompt_rename_saved_playlist(index);
        break;
    case CMD_DUPLICATE:
        app_->duplicate_saved_playlist(index);
        break;
    case CMD_EXPORT:
        app_->export_saved_playlist_dialog(index);
        break;
    case CMD_DELETE:
        confirm_delete_sidebar_playlists(false, { static_cast<size_t>(index) });
        break;
    case CMD_REVEAL: {
        const std::wstring path = playlist_file_path(name);
        if (!path.empty())
            app_->reveal_in_explorer(path);
        break;
    }
    default:
        break;
    }
}

void MainWindow::show_sidebar_playlist_multi_menu(POINT screen_pt, bool youtube,
                                                  const std::vector<size_t>& indices)
{
    if (!app_)
        return;
    std::vector<size_t> targets;
    for (size_t index : indices) {
        if (!sidebar_playlist_protected(youtube, index))
            targets.push_back(index);
    }
    if (targets.empty())
        return;
    enum { CMD_DELETE = 1 };
    const std::wstring label =
        (youtube ? L"Remove " : L"Delete ") + std::to_wstring(targets.size()) +
        (targets.size() == 1 ? L" Playlist" : L" Playlists");
    const std::vector<ThemedMenuSpec> specs = {
        { label, CMD_DELETE },
    };
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);
    if (cmd == CMD_DELETE)
        confirm_delete_sidebar_playlists(youtube, targets);
}

void MainWindow::show_recent_search_menu(POINT screen_pt, int source, size_t index)
{
    if (!app_)
        return;
    const std::wstring label = app_->last_search_label(source, index);
    if (label.empty())
        return;
    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_REFRESH, CMD_RENAME, CMD_REMOVE };
    std::vector<ThemedMenuSpec> specs;
    {
        std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
        // Stations never enter a theme queue: no Add to Queue for radio.
        if (source != 2)
            play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
        append_menu_group(specs, std::move(play_group));
    }
    append_menu_group(specs,
                      { { L"Refresh", CMD_REFRESH }, { L"Rename...", CMD_RENAME } });
    append_menu_group(specs, { { L"Remove", CMD_REMOVE } });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(),
                                     screen_pt, specs);
    switch (cmd) {
    case CMD_PLAY:
        // Plays now when cached; when the search must load first,
        // App defers the play until results land (unless the user
        // chooses something else meanwhile).
        app_->play_last_search(source, index);
        break;
    case CMD_ADD_QUEUE:
        app_->queue_last_search(source, index);
        break;
    case CMD_REFRESH:
        app_->refresh_last_search(source, index);
        break;
    case CMD_RENAME: {
        std::wstring value;
        if (prompt_text(hwnd_, app_->theme(), L"Rename Recent Search",
                        L"Search name", label, L"Rename", value))
            app_->rename_last_search(source, index, value);
        break;
    }
    case CMD_REMOVE:
        if (confirm_dialog(hwnd_, app_->theme(), L"Remove Recent Search",
                           L"Remove this recent search?"))
            app_->remove_last_search(source, index);
        break;
    default:
        break;
    }
}

void MainWindow::show_sidebar_menu(POINT screen_pt, const SidebarHit& hit)
{
    if (!app_)
        return;
    // Section headers (LIBRARY, MY RADIOS, RECENT, PLAYLISTS) and the bare
    // add action buttons have no context menu; only the four tree headers
    // (MUSIC FOLDERS / COUNTRIES / CATEGORIES / LIGHTMUSIC FAVS) do.
    if (hit.kind == SidebarHit::None || hit.kind == SidebarHit::PlaylistsHeader ||
        hit.kind == SidebarHit::LibraryHeader || hit.kind == SidebarHit::MyRadiosHeader ||
        hit.kind == SidebarHit::RecentHeader || hit.kind == SidebarHit::RadioAdd ||
        hit.kind == SidebarHit::AddFolder) {
        return;
    }
    if (hit.kind == SidebarHit::PlaylistsAdd) {
        show_playlists_header_menu(screen_pt);
        return;
    }
    if (hit.kind == SidebarHit::RadioDefault) {
        const std::vector<Track>& defaults = app_->radio_default_tracks();
        if (hit.root >= defaults.size())
            return;
        active_radio_station_ = static_cast<int>(hit.root);
        const Track station = defaults[hit.root];
        const bool liked = app_->is_track_liked(station);
        enum { CMD_PLAY = 1, CMD_COPY_URL, CMD_REMOVE, CMD_ADD_USER };
        std::vector<ThemedMenuSpec> specs;
        append_menu_group(specs, { { L"Play", CMD_PLAY } });
        append_menu_group(specs,
                          { { liked ? L"Remove from Liked Radios"
                                    : L"Add to Liked Radios",
                              liked ? CMD_REMOVE : CMD_ADD_USER } });
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Stream URL", CMD_COPY_URL } }) });
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(),
                                         screen_pt, specs);
        if (cmd == CMD_PLAY)
            app_->play_radio_station_group(static_cast<int>(hit.root));
        else if (cmd == CMD_COPY_URL)
            app_->copy_to_clipboard(station.path);
        else if (cmd == CMD_REMOVE)
            app_->remove_user_radio(station.path);
        else if (cmd == CMD_ADD_USER) {
            std::wstring error;
            if (!app_->add_radio_to_liked_songs(station, &error) && !error.empty())
                app_->report_status_error(error);
        }
        return;
    }
    if (hit.kind == SidebarHit::RadioUser) {
        // Liked Radios row: Play only.
        enum { CMD_PLAY = 1 };
        const std::vector<ThemedMenuSpec> specs = {
            { L"Play", CMD_PLAY },
        };
        if (show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt,
                             specs) == CMD_PLAY) {
            app_->open_user_radios();
            app_->play_liked_radios();
        }
        return;
    }
    if (hit.kind == SidebarHit::AllTracks) {
        const std::shared_ptr<const std::vector<Track>> snapshot =
            app_->library_snapshot();
        if (!snapshot || snapshot->empty())
            return;
        enum { CMD_PLAY = 1, CMD_ADD_QUEUE };
        const std::vector<ThemedMenuSpec> specs = {
            { L"Play", CMD_PLAY },
            { L"Add to Queue", CMD_ADD_QUEUE },
        };
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(),
                                         screen_pt, specs);
        if (cmd == CMD_PLAY) {
            TabViewMemory origin;
            origin.kind = TabViewKind::AllTracks;
            origin.title = L"All Tracks";
            app_->play_tracks(*snapshot, 0, &origin);
        } else if (cmd == CMD_ADD_QUEUE) {
            app_->add_to_queue_tracks(*snapshot);
        }
        return;
    }
    if (hit.kind == SidebarHit::LastSearch) {
        show_recent_search_menu(screen_pt, hit.last_source, hit.last_index);
        return;
    }
    {
        // Exception to "section headers have no menu": MUSIC FOLDERS,
        // COUNTRIES, CATEGORIES and LIGHTMUSIC FAVS open a menu holding
        // only Collapse All / Expand All for their subtree (no visible
        // collapse-all icon; right-click alone never folds anything).
        SidebarTree tree = SidebarTree::Folders;
        bool has_tree = true;
        if (hit.kind == SidebarHit::FoldersHeader)
            tree = SidebarTree::Folders;
        else if (hit.kind == SidebarHit::CountriesHeader)
            tree = SidebarTree::Countries;
        else if (hit.kind == SidebarHit::CategoriesHeader)
            tree = SidebarTree::Categories;
        else if (hit.kind == SidebarHit::FavsHeader)
            tree = SidebarTree::Favs;
        else
            has_tree = false;
        if (has_tree) {
            enum { CMD_COLLAPSE_ALL = 1, CMD_EXPAND_ALL };
            const std::vector<ThemedMenuSpec> specs = {
                { L"Collapse All", CMD_COLLAPSE_ALL },
                { L"Expand All", CMD_EXPAND_ALL },
            };
            const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(),
                                             screen_pt, specs);
            if (cmd == CMD_COLLAPSE_ALL)
                sidebar_.set_tree_expanded(tree, false);
            else if (cmd == CMD_EXPAND_ALL)
                sidebar_.set_tree_expanded(tree, true);
            hover_sidebar_ = SidebarHit{};
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
    }
    if (hit.kind == SidebarHit::SmartList ||
        hit.kind == SidebarHit::RadioGroupHeader ||
        hit.kind == SidebarHit::YouTubeHeader ||
        hit.kind == SidebarHit::FavsGroupHeader ||
        hit.kind == SidebarHit::LastSearchClear ||
        hit.kind == SidebarHit::TabLocal ||
        hit.kind == SidebarHit::TabRadio || hit.kind == SidebarHit::TabYouTube) {
        return;
    }
    if (hit.kind == SidebarHit::YouTubePlaylist) {
        const std::vector<size_t>& selection = sidebar_.playlist_multi_selection(true);
        if (selection.size() > 1 &&
            std::find(selection.begin(), selection.end(), hit.youtube) != selection.end()) {
            show_sidebar_playlist_multi_menu(screen_pt, true, selection);
            return;
        }
        show_youtube_playlist_menu(screen_pt, static_cast<int>(hit.youtube));
        return;
    }
    if (hit.kind == SidebarHit::YouTubeAdd) {
        show_youtube_add_menu(screen_pt);
        return;
    }
    if (hit.kind == SidebarHit::Playlist) {
        const std::vector<size_t>& selection = sidebar_.playlist_multi_selection(false);
        if (selection.size() > 1 &&
            std::find(selection.begin(), selection.end(), hit.playlist) != selection.end()) {
            show_sidebar_playlist_multi_menu(screen_pt, false, selection);
            return;
        }
        show_saved_playlist_row_menu(screen_pt, static_cast<int>(hit.playlist));
        return;
    }

    if (hit.kind == SidebarHit::Root || hit.kind == SidebarHit::Child) {
        const std::vector<std::wstring> folders = selected_sidebar_folder_paths();
        const std::wstring clicked = sidebar_folder_path(hit);
        if (folders.size() > 1 && sidebar_.is_folder_multi_selected(clicked)) {
            enum { CMD_PLAY_SELECTED = 1, CMD_QUEUE_SELECTED };
            const std::wstring count = std::to_wstring(folders.size());
            const std::vector<ThemedMenuSpec> specs = {
                { L"Play " + count + L" Folders", CMD_PLAY_SELECTED },
                { L"Add to Queue", CMD_QUEUE_SELECTED },
            };
            const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(),
                                             screen_pt, specs);
            if (cmd == CMD_PLAY_SELECTED) {
                std::vector<Track> tracks = tracks_for_sidebar_folders(folders);
                if (!tracks.empty())
                    app_->play_tracks(std::move(tracks), 0);
            } else if (cmd == CMD_QUEUE_SELECTED) {
                app_->add_to_queue_tracks(tracks_for_sidebar_folders(folders));
            }
            return;
        }
    }
    enum {
        CMD_PLAY_FOLDER = 1,
        CMD_ADD_QUEUE_FOLDER,
        CMD_RESCAN,
        CMD_REVEAL,
        CMD_REMOVE_ROOT,
        CMD_ADD_FOLDER,
    };
    const bool on_root = hit.kind == SidebarHit::Root;
    const bool on_child = hit.kind == SidebarHit::Child;
    const bool on_folder = on_root || on_child;
    const std::wstring folder_path =
        on_child ? sidebar_.child_path(hit.root, hit.child)
        : on_root ? sidebar_.root_path(hit.root)
                  : std::wstring();
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    std::vector<ThemedMenuSpec> specs;
    if (on_folder) {
        append_menu_group(specs,
                          { { L"Play", CMD_PLAY_FOLDER },
                            { L"Add to Queue", CMD_ADD_QUEUE_FOLDER } });
        append_menu_group(specs, { make_add_to_playlist_spec(playlists) });
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Reveal in Explorer", CMD_REVEAL } }) });
        if (on_root)
            append_menu_group(specs, { { L"Rescan", CMD_RESCAN } });
        if (on_root)
            append_menu_group(specs, { { L"Remove from Library", CMD_REMOVE_ROOT } });
    } else {
        specs = {
            { L"Add Folder", CMD_ADD_FOLDER },
        };
    }

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY_FOLDER:
        if (on_folder)
            app_->play_folder(folder_path);
        break;
    case CMD_ADD_QUEUE_FOLDER:
        if (on_folder)
            app_->add_folder_to_queue(folder_path);
        break;
    case CMD_RESCAN:
        if (on_root)
            app_->rescan();
        break;
    case CMD_REVEAL:
        if (on_folder)
            app_->reveal_in_explorer(folder_path);
        break;
    case CMD_REMOVE_ROOT:
        if (on_root)
            app_->remove_root(hit.root);
        break;
    case CMD_ADD_FOLDER:
        app_->add_folder_dialog();
        break;
    case kMenuNewPlaylist: {
        if (on_folder) {
            const int index = prompt_create_saved_playlist();
            if (index >= 0)
                app_->add_folder_to_saved_playlist(index, folder_path);
        }
        break;
    }
    default:
        if (on_folder && is_add_to_playlist_command(cmd, playlists))
            app_->add_folder_to_saved_playlist(cmd - kMenuPlaylistBase, folder_path);
        break;
    }
}

void MainWindow::show_smart_group_menu(POINT screen_pt, SmartGroupKind kind,
                                       const std::wstring& name,
                                       const std::wstring& artist)
{
    if (!app_)
        return;
    if (name.empty())
        return;
    const std::vector<Track> tracks = app_->smart_group_tracks(kind, name, artist);
    if (tracks.empty())
        return;
    const std::wstring sample_path = tracks.front().path;

    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_REVEAL };
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Play", CMD_PLAY },
                        { L"Add to Queue", CMD_ADD_QUEUE },
                        make_add_to_playlist_spec(playlists) });
    if (!sample_path.empty())
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Reveal in Explorer", CMD_REVEAL } }) });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, ui_dpi(), screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_smart_group(kind, name, artist);
        break;
    case CMD_ADD_QUEUE:
        app_->add_smart_group_to_queue(kind, name, artist);
        break;
    case CMD_REVEAL:
        if (!sample_path.empty())
            app_->reveal_in_explorer(sample_path);
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, tracks);
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists))
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase, tracks);
        break;
    }
}

void MainWindow::on_drop(HDROP drop)
{
    if (!app_ || !drop)
        return;
    // Resolve the drop target from the client point before DragFinish invalidates
    // the drop handle.
    POINT drop_pt{};
    const BOOL has_point = DragQueryPoint(drop, &drop_pt);

    std::vector<std::wstring> folders;
    std::vector<std::wstring> files;
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    for (UINT i = 0; i < count; ++i) {
        const UINT length = DragQueryFileW(drop, i, nullptr, 0);
        if (length == 0)
            continue;
        std::wstring path(length, L'\0');
        if (DragQueryFileW(drop, i, &path[0], length + 1) == 0)
            continue;
        const DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES)
            continue;
        if (attrs & FILE_ATTRIBUTE_DIRECTORY) {
            folders.push_back(path);
        } else if (is_supported_audio_ext(extension_of(path))) {
            files.push_back(path);
        }
    }
    DragFinish(drop);
    if (folders.empty() && files.empty())
        return;

    DropTarget target;
    target.kind = DropTargetKind::Queue;
    if (has_point && !app_->player_mode()) {
        if (playlist_visible() && point_in(rc_playlist_, drop_pt)) {
            target.kind = DropTargetKind::Queue;
        } else if (point_in(rc_sidebar_, drop_pt)) {
            const SidebarHit hit = sidebar_.hit_test(drop_pt);
            if (hit.kind == SidebarHit::Playlist) {
                target.kind = DropTargetKind::SavedPlaylist;
                target.saved_playlist = static_cast<int>(hit.playlist);
            } else {
                target.kind = DropTargetKind::Library;
            }
        } else if (point_in(rc_pane_, drop_pt)) {
            target.kind = DropTargetKind::Library;
        } else {
            target.kind = DropTargetKind::Queue;
        }
    }
    app_->on_files_dropped(target, folders, files);
}

const wchar_t* MainWindow::cursor_for_point(POINT pt) const
{
    if (!app_)
        return IDC_ARROW;
    if (hwnd_) {
        RECT client{};
        if (GetClientRect(hwnd_, &client) && !point_in(client, pt))
            return IDC_ARROW;
    }
    if (rc_caption_mode_.right > rc_caption_mode_.left && point_in(rc_caption_mode_, pt))
        return IDC_HAND;
    if (rc_chip_.right > rc_chip_.left && point_in(rc_chip_, pt))
        return IDC_HAND;
    if (rc_options_.right > rc_options_.left && point_in(rc_options_, pt))
        return IDC_HAND;
    if (point_in(rc_caption_, pt))
        return IDC_ARROW;
    if (app_->player_mode() && point_in(rc_now_playing_, pt)) {
        if ((app_->transport_state().has_track && point_in(rc_player_liked_, pt)) ||
            point_in(rc_player_art_, pt))
            return IDC_HAND;
        return IDC_ARROW;
    }
    if (drag_ == DRAG_SPLITTER || drag_ == DRAG_SPLITTER_RIGHT ||
        drag_ == DRAG_LIST_COLUMN || drag_ == DRAG_PLAYLIST_COLUMN) {
        return IDC_SIZEWE;
    }
    if (drag_ == DRAG_LIST_MIDDLE) {
        // System scroll cursors: 4-way at rest, axis cursor while autoscrolling.
        if (!point_in(track_list_.bounds(), pt))
            return IDC_ARROW;
        if (autoscroll_held_)
            return IDC_SIZEALL;
        const int dx = pt.x - drag_start_x_;
        const int dy = pt.y - drag_start_y_;
        const int adx = std::abs(dx);
        const int ady = std::abs(dy);
        if (adx <= s(10) && ady <= s(10))
            return IDC_SIZEALL;
        return adx > ady ? IDC_SIZEWE : IDC_SIZENS;
    }
    if (drag_ == DRAG_PLAYLIST_ROW)
        return playlist_drag_started_ ? IDC_SIZEALL : IDC_HAND;
    if (drag_ == DRAG_SIDEBAR_PLAYLIST)
        return sidebar_playlist_drag_started_ ? IDC_SIZEALL : IDC_HAND;
    if (drag_ != DRAG_NONE)
        return IDC_HAND;
    if (list_pressed_)
        return IDC_ARROW; // selection press/marquee keeps the standard arrow
    const int id = control_at(pt);
    if (id == ID_SPLITTER || id == ID_SPLITTER_RIGHT)
        return IDC_SIZEWE;
    if (id != ID_NONE)
        return IDC_HAND;
    if (crumb_at_point(pt) >= 0)
        return IDC_HAND;
    if (point_in(rc_search_, pt))
        return IDC_IBEAM;
    if (point_in(rc_sidebar_, pt)) {
        // Sidebar rows are navigation targets, not links: hover keeps the
        // standard arrow cursor over the pane (drag/splitter handled above).
        return IDC_ARROW;
    }
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        if (playlist_.full_mode() && point_in(playlist_.columns_rect(), pt)) {
            return playlist_.column_resize_target_at(pt) >= 0 ? IDC_SIZEWE : IDC_HAND;
        }
        const size_t qcount = app_->queue_count();
        if (playlist_.like_button_row_at(pt, *app_, qcount) >= 0)
            return IDC_HAND;
        if (playlist_.autoplay_like_button_at(pt, *app_) >= 0 ||
            playlist_.autoplay_add_button_at(pt, *app_) >= 0)
            return IDC_HAND;
        const PlaylistHit hit = playlist_.hit_test(pt, qcount);
        if (hit.kind == PlaylistHit::AutoplaySwitch ||
            hit.kind == PlaylistHit::AutoplayHeader)
            return IDC_HAND;
        if (hit.kind == PlaylistHit::Scrollbar || hit.kind == PlaylistHit::ScrollTrack)
            return IDC_ARROW;
        return IDC_ARROW;
    }
    if (point_in(rc_transport_, pt)) {
        return transport_.hit_test(pt, app_->transport_state()) != TransportControl::None
                   ? IDC_HAND
                   : IDC_ARROW;
    }
    if (point_in(track_list_.bounds(), pt)) {
        if (!fixed_columns_view() && track_list_.column_resize_target_at(pt) >= 0)
            return IDC_SIZEWE;
        if (track_list_.autoplay_like_button_at(pt) >= 0)
            return IDC_HAND;
        if (track_list_.like_button_row_at(pt, app_->row_count()) >= 0 &&
            app_->visible_track(track_list_.like_button_row_at(pt, app_->row_count())) != nullptr) {
            return IDC_HAND;
        }
        const TrackListHit hit = track_list_.hit_test(pt, app_->row_count());
        if (hit.kind == TrackListHit::Header || hit.kind == TrackListHit::AutoplayToggle ||
            hit.kind == TrackListHit::AutoplayHeader)
            return IDC_HAND;
        if (hit.kind == TrackListHit::Scrollbar || hit.kind == TrackListHit::ScrollTrack ||
            hit.kind == TrackListHit::HScrollbar || hit.kind == TrackListHit::HScrollTrack)
            return IDC_ARROW;
        return IDC_ARROW;
    }
    return IDC_ARROW;
}

void MainWindow::sync_ui_scale(const RECT* suggested, bool recenter)
{
    if (!hwnd_)
        return;
    const int window_dpi = static_cast<int>(GetDpiForWindow(hwnd_));
    if (window_dpi > 0)
        dpi_ = window_dpi;
    const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (monitor) {
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(monitor, &mi))
            work = mi.rcWork;
    }
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    const int old_ui = ui_dpi();
    const int new_ui = resolve_ui_dpi(dpi_, work_w, work_h, kLogicalDefaultWidth,
                                      kLogicalDefaultHeight);
    const bool scale_changed = new_ui != old_ui;
    ui_dpi_ = new_ui;
    last_monitor_ = monitor;
    recreate_fonts();
    apply_themed_icons(app_->theme());
    if (app_)
        app_->update_tray_icon();
    track_list_.set_dpi(ui_dpi());
    sidebar_.set_dpi(ui_dpi());
    playlist_.set_dpi(ui_dpi());
    transport_.set_dpi(ui_dpi());

    if (!IsZoomed(hwnd_) && !IsIconic(hwnd_)) {
        RECT current{};
        GetWindowRect(hwnd_, &current);
        int w = current.right - current.left;
        int h = current.bottom - current.top;
        int x = suggested ? suggested->left : current.left;
        int y = suggested ? suggested->top : current.top;
        if (scale_changed && old_ui > 0) {
            w = MulDiv(w, new_ui, old_ui);
            h = MulDiv(h, new_ui, old_ui);
        }
        const bool player = app_ && app_->player_mode();
        const int min_w = s(player ? kLogicalPlayerMinWidth : kLogicalMinWidth);
        const int min_h = s(player ? kLogicalPlayerMinHeight : kLogicalMinHeight) +
                          s(kCaptionLogicalHeight);
        w = std::max(w, min_w);
        h = std::max(h, min_h);
        w = std::min(w, std::max(work_w, min_w));
        h = std::min(h, std::max(work_h, min_h));
        if (recenter) {
            x = work.left + (work_w - w) / 2;
            y = work.top + (work_h - h) / 2;
        }
        x = std::clamp<int>(x, work.left, std::max<int>(work.left, work.right - w));
        y = std::clamp<int>(y, work.top, std::max<int>(work.top, work.bottom - h));
        adjusting_window_ = true;
        SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
        adjusting_window_ = false;
    }
    RECT cr{};
    GetClientRect(hwnd_, &cr);
    client_w_ = cr.right - cr.left;
    client_h_ = cr.bottom - cr.top;
    layout();
    invalidate_all();
    if (IsWindowVisible(hwnd_))
        UpdateWindow(hwnd_);
}

void MainWindow::on_dpi_changed(int dpi, const RECT* suggested)
{
    if (dpi > 0)
        dpi_ = dpi;
    sync_ui_scale(suggested, false);
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------

LRESULT CALLBACK MainWindow::window_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        self = static_cast<MainWindow*>(create->lpCreateParams);
        if (self) {
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self)
        return self->handle(msg, wparam, lparam);
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT MainWindow::handle(UINT msg, WPARAM wparam, LPARAM lparam)
{
    static const UINT taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    if (taskbar_created_msg != 0 && msg == taskbar_created_msg) {
        // Explorer restarted: re-assert the window/class icons and recreate the
        // taskbar thumb buttons so the taskbar button never falls back to the
        // generic file icon or loses its quick controls.
        reassert_window_icon();
        if (app_)
            app_->on_taskbar_recreated();
        return 0;
    }
    if (msg == WM_APP_SCAN_DONE) {
        if (app_)
            app_->on_scan_done();
        return 0;
    }
    if (msg == WM_APP_VOLUME_WHEEL) {
        if (app_)
            app_->adjust_volume_by_wheel_delta(static_cast<int>(static_cast<short>(static_cast<INT_PTR>(wparam))));
        return 0;
    }
    if (msg == WM_APP_ARTWORK_READY) {
        if (hwnd_ && rc_sidebar_.right > rc_sidebar_.left)
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        if (is_foreground_active()) {
            invalidate_transport();
            invalidate_list();
            if (app_ && app_->player_mode())
                InvalidateRect(hwnd_, &rc_now_playing_, FALSE);
        }
        return 0;
    }
    if (msg == app_show_main_message()) {
        if (app_)
            app_->show_main();
        return 0;
    }
    if (msg == taskbar_created_message()) {
        if (app_)
            app_->on_taskbar_created();
        return 0;
    }

    switch (msg) {
    case WM_NCCALCSIZE: {
        if (wparam) {
            auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
            // Client area covers the whole window (custom caption); keep the
            // maximized window inside the monitor work area instead of the
            // invisible resize-border overflow.
            if (params && IsZoomed(hwnd_)) {
                const UINT dpi = static_cast<UINT>(dpi_ > 0 ? dpi_ : 96);
                const int pad_x = GetSystemMetricsForDpi(SM_CXFRAME, dpi) +
                                  GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                const int pad_y = GetSystemMetricsForDpi(SM_CYFRAME, dpi) +
                                  GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                params->rgrc[0].left += pad_x;
                params->rgrc[0].right -= pad_x;
                params->rgrc[0].top += pad_y;
                params->rgrc[0].bottom -= pad_y;
            }
            return 0;
        }
        break;
    }

    case WM_NCHITTEST: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        ScreenToClient(hwnd_, &pt);
        if (!IsZoomed(hwnd_)) {
            RECT cr{};
            GetClientRect(hwnd_, &cr);
            const int border = s(kCaptionResizeLogical);
            const bool left = pt.x < border;
            const bool right = pt.x >= cr.right - border;
            const bool top = pt.y < border;
            const bool bottom = pt.y >= cr.bottom - border;
            if (left && top)
                return HTTOPLEFT;
            if (right && top)
                return HTTOPRIGHT;
            if (left && bottom)
                return HTBOTTOMLEFT;
            if (right && bottom)
                return HTBOTTOMRIGHT;
            if (left)
                return HTLEFT;
            if (right)
                return HTRIGHT;
            if (top)
                return HTTOP;
            if (bottom)
                return HTBOTTOM;
        }
        if (point_in(rc_caption_, pt)) {
            if (caption_button_at(pt) != 0 || point_in(rc_caption_mode_, pt) ||
                point_in(rc_chip_, pt))
                return HTCLIENT;
            return HTCAPTION;
        }
        break;
    }

    case WM_NCACTIVATE:
        // Custom caption is painted in the client area: never let the default
        // non-client activation path repaint a frame over the whole window.
        return TRUE;

    case WM_ACTIVATE:
        if (LOWORD(wparam) == WA_INACTIVE) {
            cancel_list_autoscroll();
            cancel_list_press();
            // Hidden/background windows stop animating the progress strip:
            // drop the full-window paint DIB instead of keeping ~6 MB alive.
            Canvas::release_thread_cache();
        } else if (hwnd_ && !IsWindowEnabled(hwnd_)) {
            // A modal dialog (folder picker, Options, prompts) owns the app
            // and has disabled this window. Alt+Tab back may target this
            // disabled owner instead of the dialog, leaving the dialog behind
            // and the seemingly frozen app ignoring every click: hand
            // activation/focus to the active popup instead.
            if (HWND popup = GetLastActivePopup(hwnd_)) {
                if (popup != hwnd_ && IsWindow(popup) && IsWindowVisible(popup)) {
                    BringWindowToTop(popup);
                    SetForegroundWindow(popup);
                    SetActiveWindow(popup);
                    if (hwnd_)
                        InvalidateRect(hwnd_, &rc_caption_, FALSE);
                    return 0;
                }
            }
        }
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_caption_, FALSE);
        break;

    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        const bool player = app_ && app_->player_mode();
        const int caption_h = s(kCaptionLogicalHeight);
        info->ptMinTrackSize.x = s(player ? kLogicalPlayerMinWidth : kLogicalMinWidth);
        info->ptMinTrackSize.y =
            s(player ? kLogicalPlayerMinHeight : kLogicalMinHeight) + caption_h;
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_MEASUREITEM:
    case WM_DRAWITEM:
        if (app_ && themed_menu_handle_message(hwnd_, msg, wparam, lparam, app_->theme(), fonts_,
                                               ui_dpi()))
            return TRUE;
        break;

    case WM_PAINT: {
        static bool first_paint = true;
        if (first_paint)
            lm_startup_mark(L"WM_PAINT first enter");
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        RECT rect{};
        GetClientRect(hwnd_, &rect);
        RECT dirty = ps.rcPaint;
        if (dirty.right <= dirty.left || dirty.bottom <= dirty.top)
            dirty = rect;
        const bool full_paint = dirty.left <= rect.left && dirty.top <= rect.top &&
                                dirty.right >= rect.right && dirty.bottom >= rect.bottom;
        paint(dc, rect.right - rect.left, rect.bottom - rect.top, dirty);
        EndPaint(hwnd_, &ps);
        // Full-window repaints (startup/view change/resize) would otherwise
        // keep a window-sized DIB in the thread cache forever while steady
        // playback only repaints the transport strip.
        if (full_paint)
            Canvas::release_thread_cache();
        if (first_paint) {
            first_paint = false;
            lm_startup_mark(L"WM_PAINT first done");
        }
        return 0;
    }

    case WM_SHOWWINDOW:
        if (!wparam)
            cancel_list_autoscroll();
        return 0;

    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED) {
            cancel_list_autoscroll();
            release_transient_caches();
        }
        if (wparam != SIZE_MINIMIZED) {
            // A marquee rect is in old coordinates; resize invalidates it.
            cancel_list_press();
            client_w_ = LOWORD(lparam);
            client_h_ = HIWORD(lparam);
            // Coalesce edge-drag resizes: a synchronous layout+repaint per
            // raw WM_SIZE (125+ Hz mice) blocks the input queue and stutters,
            // while a 16 ms cap feels like low FPS on high-refresh displays.
            // First step and maximize/restore apply immediately; intermediate
            // steps defer to an 8 ms timer that applies the final size
            // synchronously. paint() also relayouts if a paint arrives with a
            // newer size in between.
            const uint64_t now = qpc_ticks();
            const bool immediate = wparam == SIZE_MAXIMIZED || wparam == SIZE_RESTORED ||
                                   last_resize_paint_ms_ == 0 ||
                                   now - last_resize_paint_ms_ >= qpc_ms_ticks(8);
            if (immediate) {
                last_resize_paint_ms_ = now;
                KillTimer(hwnd_, 7);
                layout();
                InvalidateRect(hwnd_, nullptr, FALSE);
                if (IsWindowVisible(hwnd_))
                    UpdateWindow(hwnd_);
            } else {
                SetTimer(hwnd_, 7, 8, nullptr);
            }
        }
        return 0;

    case WM_COPYDATA: {
        if (app_) {
            const auto* cds = reinterpret_cast<COPYDATASTRUCT*>(lparam);
            if (cds && (cds->dwData == kLightMusicOpenPathsMagic ||
                        cds->dwData == kLightMusicEnqueuePathsMagic) &&
                cds->cbData >= 8 && cds->lpData) {
                const bool enqueue = cds->dwData == kLightMusicEnqueuePathsMagic;
                const wchar_t* base = static_cast<const wchar_t*>(cds->lpData);
                const size_t total_chars = cds->cbData / sizeof(wchar_t);
                const DWORD count = reinterpret_cast<const DWORD*>(base)[1];
                std::vector<std::wstring> paths;
                size_t pos = sizeof(DWORD) * 2 / sizeof(wchar_t);
                for (DWORD i = 0; i < count && pos < total_chars; ++i) {
                    const wchar_t* begin = base + pos;
                    size_t len = 0;
                    while (pos + len < total_chars && begin[len] != L'\0')
                        ++len;
                    if (len > 0)
                        paths.emplace_back(begin, len);
                    pos += len + 1;
                }
                if (!paths.empty()) {
                    if (enqueue) {
                        app_->enqueue_external_paths(paths);
                    } else {
                        app_->show_main();
                        app_->open_external_paths(paths);
                    }
                }
                return TRUE;
            }
        }
        break;
    }

    case WM_TIMER:
        if (wparam == 1 && app_) {
            app_->on_timer();
            tick_song_tooltip(GetTickCount64());
            consume_upnext_pending_click(GetTickCount64());
            app_->maybe_extend_search(track_list_.scroll_row() + track_list_.visible_rows() - 1);
            if (search_focused_ && search_caret_blink_deadline_ms_ != 0 &&
                GetTickCount64() >= search_caret_blink_deadline_ms_) {
                search_caret_visible_ = !search_caret_visible_;
                search_caret_blink_deadline_ms_ = GetTickCount64() + search_caret_interval_ms();
                InvalidateRect(hwnd_, &rc_search_, FALSE);
            }
            if ((app_->scanning() || app_->youtube_home_loading()) &&
                is_foreground_active()) {
                ++scan_tick_;
                invalidate_toolbar(false);
            }
            if (app_->player_state() == PlayerState::Playing && is_foreground_active()) {
                ++playing_phase_;
                if (!app_->player_mode()) {
                    const int cur = app_->current_row();
                    if (cur >= 0) {
                        const RECT rr = track_list_.row_rect(cur);
                        if (rr.bottom > rr.top)
                            InvalidateRect(hwnd_, &rr, FALSE);
                    }
                    const int rec = app_->autoplay_current_row();
                    if (rec >= 0) {
                        const RECT rr = track_list_.autoplay_row_rect(rec);
                        if (rr.bottom > rr.top)
                            InvalidateRect(hwnd_, &rr, FALSE);
                    }
                }
                if (playlist_visible()) {
                    const int rec = app_->autoplay_current_row();
                    if (rec >= 0) {
                        const RECT pr = playlist_.autoplay_row_rect(rec);
                        if (pr.bottom > pr.top)
                            InvalidateRect(hwnd_, &pr, FALSE);
                    } else {
                        const RECT pr = playlist_.queue_row_rect(app_->queue_current_index());
                        if (pr.bottom > pr.top)
                            InvalidateRect(hwnd_, &pr, FALSE);
                    }
                }
            }
            if (autoplay_flash_until_ms_ != 0) {
                if (GetTickCount64() >= autoplay_flash_until_ms_) {
                    autoplay_flash_until_ms_ = 0;
                    autoplay_flash_index_ = -1;
                }
                if (playlist_visible())
                    invalidate_playlist();
            }
            if (volume_indicator_until_ms_ != 0 && drag_ != DRAG_VOLUME &&
                GetTickCount64() >= volume_indicator_until_ms_) {
                volume_indicator_until_ms_ = 0;
                invalidate_transport();
            }
            if (seek_drag_fraction_ >= 0.0 && drag_ != DRAG_SEEK) {
                // Post-commit seek preview: drop it once the reported
                // position reaches the committed target (decoder relaunched),
                // on track change/stop, or after the failsafe deadline.
                const TransportState st = app_->transport_state();
                bool clear = st.player_state == PlayerState::Stopped ||
                             st.duration_sec <= 0.0 ||
                             GetTickCount64() >= seek_preview_deadline_ms_;
                if (!clear && seek_preview_duration_ > 0.0) {
                    double ddur = st.duration_sec - seek_preview_duration_;
                    if (ddur < 0.0)
                        ddur = -ddur;
                    clear = ddur > 0.05;
                }
                if (!clear && seek_preview_duration_ > 0.0) {
                    double diff = st.position_sec -
                                  seek_drag_fraction_ * seek_preview_duration_;
                    if (diff < 0.0)
                        diff = -diff;
                    clear = diff <= 1.5;
                }
                if (clear) {
                    seek_drag_fraction_ = -1.0;
                    seek_preview_duration_ = 0.0;
                    seek_preview_deadline_ms_ = 0;
                    invalidate_transport();
                }
            }
            sync_timer_interval();
        } else if (wparam == 7) {
            // Deferred WM_SIZE step from an edge drag: apply the final size
            // synchronously (layout + full repaint), then stop.
            KillTimer(hwnd_, 7);
            RECT cr{};
            GetClientRect(hwnd_, &cr);
            client_w_ = cr.right - cr.left;
            client_h_ = cr.bottom - cr.top;
            last_resize_paint_ms_ = qpc_ticks();
            layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            if (IsWindowVisible(hwnd_))
                UpdateWindow(hwnd_);
        } else if (wparam == 8) {
            // Middle-click autoscroll tick: continuous scroll while the
            // pointer is displaced from the click point (deadzone around it).
            if (drag_ != DRAG_LIST_MIDDLE || autoscroll_held_ || !app_) {
                KillTimer(hwnd_, 8);
                return 0;
            }
            const POINT cur{ autoscroll_cur_x_, autoscroll_cur_y_ };
            if (!hwnd_ || !point_in(track_list_.bounds(), cur)) {
                autoscroll_rows_acc_ = 0.0;
                autoscroll_x_acc_ = 0.0;
                return 0;
            }
            const uint64_t now = qpc_ticks();
            const uint64_t freq = qpc_ms_ticks(1000);
            double dt = freq > 0 ? static_cast<double>(now - autoscroll_last_qpc_) /
                                       static_cast<double>(freq)
                                 : 0.016;
            autoscroll_last_qpc_ = now;
            dt = std::clamp(dt, 0.0, 0.05);
            const int dead = s(10);
            const int dx = cur.x - drag_start_x_;
            const int dy = cur.y - drag_start_y_;
            const int adx = std::abs(dx);
            const int ady = std::abs(dy);
            SetCursor(LoadCursorW(nullptr, cursor_for_point(cur)));
            bool scrolled = false;
            if (ady > dead) {
                const double rows_per_sec = std::min(60.0, 2.0 + (ady - dead) * 0.10);
                autoscroll_rows_acc_ += (dy > 0 ? 1.0 : -1.0) * rows_per_sec * dt;
                const int step = static_cast<int>(autoscroll_rows_acc_);
                if (step != 0) {
                    track_list_.scroll_rows(step, app_->row_count());
                    autoscroll_rows_acc_ -= step;
                    scrolled = true;
                }
            } else {
                autoscroll_rows_acc_ = 0.0;
            }
            if (adx > dead) {
                const double px_per_sec = std::min(4000.0, 60.0 + (adx - dead) * 8.0);
                autoscroll_x_acc_ += (dx > 0 ? 1.0 : -1.0) * px_per_sec * dt;
                const int step = static_cast<int>(autoscroll_x_acc_);
                if (step != 0) {
                    track_list_.scroll_x_by(step);
                    autoscroll_x_acc_ -= step;
                    scrolled = true;
                }
            } else {
                autoscroll_x_acc_ = 0.0;
            }
            if (scrolled) {
                track_list_.set_hover(-1);
                hover_row_ = -1;
                invalidate_list();
            }
        } else if (wparam == kTrayClickTimerId && app_) {
            app_->on_tray_click_timer();
        }
        return 0;

    case WM_TRAYICON:
        if (app_)
            app_->on_tray_message(wparam, lparam);
        return 0;

    case WM_CLOSE:
        if (app_)
            app_->on_close_requested();
        return 0;

    case WM_DESTROY:
        if (app_)
            app_->on_main_destroyed();
        return 0;

    case WM_QUERYENDSESSION:
        return TRUE;

    case WM_ENDSESSION:
        if (wparam && app_)
            app_->request_quit();
        return 0;

    case WM_MOVE:
        if (!adjusting_window_ && last_monitor_ && hwnd_) {
            const HMONITOR monitor = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            if (monitor && monitor != last_monitor_)
                sync_ui_scale(nullptr, false);
        }
        return 0;

    case WM_DISPLAYCHANGE:
        sync_ui_scale(nullptr, true);
        return 0;

    case WM_SETTINGCHANGE:
        if (lparam && lstrcmpiW(reinterpret_cast<LPCWSTR>(lparam), L"WorkArea") == 0) {
            sync_ui_scale(nullptr, false);
            return 0;
        }
        // Windows uses different setting names for a manually selected
        // accent and an accent derived from the desktop wallpaper. Reload on
        // the broadcast and let App discard it when the effective theme did
        // not change.
        if (app_) {
            app_->on_system_theme_changed();
            // The accent palette registry write can land after the
            // broadcast, so schedule one deferred re-read: a posted message
            // is processed later in this queue, never a timer or polling
            // loop, and the reload itself is discarded when nothing changed.
            PostMessageW(hwnd_, WM_APP_THEME_RECHECK, 0, 0);
        }
        return 0;

    case WM_THEMECHANGED:
    case WM_SYSCOLORCHANGE:
        if (app_)
            app_->on_system_theme_changed();
        return 0;

    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (app_)
            app_->on_system_theme_changed();
        return 0;

    case WM_APP_THEME_RECHECK:
        if (app_)
            app_->on_system_theme_changed();
        return 0;

    case WM_DPICHANGED:
        on_dpi_changed(static_cast<int>(HIWORD(wparam)), reinterpret_cast<const RECT*>(lparam));
        return 0;

    case WM_EXITSIZEMOVE:
        if (app_)
            app_->on_window_moved_or_resized();
        return 0;

    case WM_SETFOCUS:
        // Focus returning from a popup must not repaint the whole window; only
        // the search box caret depends on focus and WM_KILLFOCUS already
        // invalidated the toolbar.
        return 0;

    case WM_KILLFOCUS:
        cancel_list_autoscroll();
        cancel_list_press();
        set_search_focus(false);
        return 0;

    case WM_COMMAND:
        if (app_ && HIWORD(wparam) == THBN_CLICKED) {
            app_->on_taskbar_command(static_cast<int>(LOWORD(wparam)));
            return 0;
        }
        break;

    case WM_HOTKEY: {
        if (!app_)
            return 0;
        switch (static_cast<int>(wparam)) {
        case kHotkeyPlayPause:
            app_->toggle_play_pause();
            return 0;
        case kHotkeyNext:
            app_->next_track();
            return 0;
        case kHotkeyPrev:
            app_->prev_track();
            return 0;
        default:
            break;
        }
        return 0;
    }

    case WM_APPCOMMAND: {
        if (!app_)
            break;
        const int cmd = GET_APPCOMMAND_LPARAM(lparam);
        switch (cmd) {
        case APPCOMMAND_MEDIA_PLAY_PAUSE:
            app_->toggle_play_pause();
            return TRUE;
        case APPCOMMAND_MEDIA_PLAY:
            if (app_->transport_state().player_state != PlayerState::Playing)
                app_->toggle_play_pause();
            return TRUE;
        case APPCOMMAND_MEDIA_PAUSE:
            if (app_->transport_state().player_state == PlayerState::Playing)
                app_->toggle_play_pause();
            return TRUE;
        case APPCOMMAND_MEDIA_NEXTTRACK:
            app_->next_track();
            return TRUE;
        case APPCOMMAND_MEDIA_PREVIOUSTRACK:
            app_->prev_track();
            return TRUE;
        case APPCOMMAND_MEDIA_STOP:
            app_->stop_playback();
            return TRUE;
        default:
            break;
        }
        return 0;
    }

    case WM_DROPFILES:
        on_drop(reinterpret_cast<HDROP>(wparam));
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lparam) == HTCLIENT && hwnd_) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd_, &pt);
            SetCursor(LoadCursorW(nullptr, cursor_for_point(pt)));
            return TRUE;
        }
        break;

    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE && drag_ == DRAG_LIST_MIDDLE) {
            cancel_list_autoscroll();
            return 0;
        }
        on_key_down(wparam);
        return 0;

    case WM_CHAR:
        on_char(wparam);
        return 0;

    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        on_mouse_move(pt);
        return 0;
    }

    case WM_XBUTTONDOWN: {
        const WORD xbutton = GET_XBUTTON_WPARAM(wparam);
        if (xbutton == XBUTTON1)
            go_history(-1);
        else if (xbutton == XBUTTON2)
            go_history(1);
        return TRUE;
    }
    case WM_LBUTTONDOWN: {
        if (drag_ == DRAG_LIST_MIDDLE) {
            cancel_list_autoscroll();
            return 0;
        }
        SetFocus(hwnd_);
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        mouse_button_state_ = static_cast<unsigned>(wparam);
        on_mouse_down(pt);
        return 0;
    }

    case WM_RBUTTONDOWN:
        if (drag_ == DRAG_LIST_MIDDLE) {
            cancel_list_autoscroll();
            return 0;
        }
        break;

    case WM_LBUTTONDBLCLK: {
        SetFocus(hwnd_);
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        mouse_button_state_ = static_cast<unsigned>(wparam);
        on_mouse_dblclk(pt);
        return 0;
    }

    case WM_MBUTTONDOWN: {
        SetFocus(hwnd_);
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        on_middle_down(pt);
        return 0;
    }

    case WM_MBUTTONUP: {
        if (drag_ == DRAG_LIST_MIDDLE && autoscroll_held_) {
            autoscroll_held_ = false;
            const int dx = GET_X_LPARAM(lparam) - drag_start_x_;
            const int dy = GET_Y_LPARAM(lparam) - drag_start_y_;
            const POINT up{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            // Holding the wheel button and dragging is not a scroll drag; only
            // a plain click (small movement) inside the list arms autoscroll.
            if (dx * dx + dy * dy > 36 || !point_in(track_list_.bounds(), up)) {
                cancel_list_autoscroll();
            } else {
                autoscroll_cur_x_ = drag_start_x_;
                autoscroll_cur_y_ = drag_start_y_;
                autoscroll_last_qpc_ = qpc_ticks();
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                SetTimer(hwnd_, 8, 16, nullptr);
            }
        }
        // Autoscroll works inside the list without holding global capture.
        if (drag_ == DRAG_LIST_MIDDLE && GetCapture() == hwnd_)
            ReleaseCapture();
        return 0;
    }

    case WM_MOUSEHWHEEL: {
        if (app_) {
            POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            ScreenToClient(hwnd_, &pt);
            if (point_in(track_list_.bounds(), pt)) {
                int steps = GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA;
                if (steps == 0)
                    steps = GET_WHEEL_DELTA_WPARAM(wparam) > 0 ? 1 : -1;
                track_list_.scroll_x_by(steps * s(56));
                invalidate_list();
            }
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        on_mouse_up(pt);
        return 0;
    }

    case WM_RBUTTONUP: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        on_rbutton_up(pt);
        return 0;
    }

    case WM_MOUSEWHEEL:
        on_wheel(POINT{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) },
                 GET_WHEEL_DELTA_WPARAM(wparam));
        return 0;

    case WM_CAPTURECHANGED:
        // Releasing capture on middle-button up intentionally keeps the armed
        // autoscroll alive; any other loss cancels the interaction state.
        if (drag_ == DRAG_LIST_MIDDLE && !autoscroll_held_) {
        } else if (reinterpret_cast<HWND>(lparam) != hwnd_) {
            reset_interaction_state(kResetDrag | kResetPlaylistDragVisual | kResetPressed |
                                    kResetWidgetScrollbars | kResetSidebarHot | kResetListPress);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return 0;

    case WM_MOUSELEAVE:
        on_mouse_leave();
        return 0;

    case WM_NCDESTROY: {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        const LRESULT result = DefWindowProcW(hwnd_, msg, wparam, lparam);
        hwnd_ = nullptr;
        reset_interaction_state(kResetMouseTracking | kResetHoverId | kResetTransportHover |
                                kResetSidebarRowHover | kResetPlaylistRowHover | kResetPressed |
                                kResetDragMode | kResetListPressFlags);
        return result;
    }
    }

    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}
