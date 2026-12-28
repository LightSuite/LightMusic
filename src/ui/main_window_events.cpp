#include "main_window.h"
#include "main_window_internal.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "themed_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include <windowsx.h>

#include "app.h"
#include "playlist_prompt.h"
#include "scan.h"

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
UINT taskbar_created_message()
{
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

} // namespace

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
    if (playlist_visible())
        invalidate_playlist();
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
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, pt, specs);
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

void MainWindow::update_hover(POINT pt)
{
    if (!app_)
        return;
    if (drag_ != DRAG_NONE || list_pressed_)
        return;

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
        hover_sidebar_ = sh;
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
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

    // Track list (rows, header, scrollbar).
    const size_t count = app_->row_count();
    const TrackListHit hit = track_list_.hit_test(pt, count);
    const int new_row = hit.kind == TrackListHit::Row ? hit.row : -1;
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
    if (new_row != hover_row_ || hot_scroll != scrollbar_hot_) {
        const int old_row = hover_row_;
        const bool old_hot_scroll = scrollbar_hot_;
        hover_row_ = new_row;
        scrollbar_hot_ = hot_scroll;
        track_list_.set_hover(new_row);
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
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE); // tooltip may overlap main pane
    }
    if (new_playlist_row != hover_playlist_row_ ||
        new_autoplay_row != playlist_.hover_autoplay() ||
        playlist_hot_scroll != playlist_scrollbar_hot_) {
        hover_playlist_row_ = new_playlist_row;
        playlist_scrollbar_hot_ = playlist_hot_scroll;
        playlist_.set_hover(new_playlist_row);
        playlist_.set_hover_autoplay(new_autoplay_row);
        playlist_.set_scrollbar_active(playlist_hot_scroll, drag_ == DRAG_PLAYLIST_THUMB);
        if (hwnd_ && playlist_visible()) {
            const RECT rows_r = playlist_.rows_rect();
            if (rows_r.right > rows_r.left && rows_r.bottom > rows_r.top)
                InvalidateRect(hwnd_, &rows_r, FALSE);
            else
                invalidate_playlist();
        } else {
            invalidate_playlist();
        }
    }

    ensure_mouse_tracking();
}

void MainWindow::reset_interaction_state(unsigned flags)
{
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
        sidebar_start_logical_ = MulDiv(rc_sidebar_.right - rc_sidebar_.left, 96, dpi_);
        drag_start_x_ = pt.x;
        SetCapture(hwnd_);
        hover_id_ = ID_SPLITTER;
        invalidate_for_control(ID_SPLITTER);
        return;
    }
    if (id == ID_SPLITTER_RIGHT) {
        drag_ = DRAG_SPLITTER_RIGHT;
        playlist_start_logical_ = MulDiv(rc_playlist_.right - rc_playlist_.left, 96, dpi_);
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
        const SidebarRow sidebar_row = sidebar_row_from_hit(hit);
        const SidebarActionState sidebar_state = sidebar_action_state(hit);
        const SidebarAction sidebar_action =
            resolve_sidebar_action(sidebar_row, SidebarEvent::Click, sidebar_state);
        switch (sidebar_action.kind) {
        case SidebarActionKind::AddFolderDialog:
            app_->add_folder_dialog();
            return;
        case SidebarActionKind::AddRadioDialog:
            prompt_add_user_radio();
            return;
        case SidebarActionKind::ClearRecentSearches: {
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
        case SidebarActionKind::SwitchTab: {
            const SidebarTab tab = sidebar_action.tab;
            if (sidebar_action.cancel_pending)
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
            if (sidebar_action.focus_search)
                set_search_focus(true); // land ready to type
            hover_sidebar_ = sidebar_.hit_test(pt);
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            return;
        }
        case SidebarActionKind::YouTubeAddMenu: {
            POINT screen{ hit.rect.left, hit.rect.bottom + s(2) };
            ClientToScreen(hwnd_, &screen);
            show_youtube_add_menu(screen);
            return;
        }
        case SidebarActionKind::PlaylistsAddMenu: {
            POINT screen{ hit.rect.left, hit.rect.bottom + s(2) };
            ClientToScreen(hwnd_, &screen);
            show_playlists_header_menu(screen);
            return;
        }
        default: {
            if (sidebar_action.kind == SidebarActionKind::None)
                return;
            sidebar_key_active_ = true;
            sidebar_key_hit_ = hit;
            apply_sidebar_action(hit, sidebar_action);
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
            hover_row_ = -1;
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
        const SidebarRow row = sidebar_row_from_hit(hit);
        const SidebarActionState state = sidebar_action_state(hit);
        const SidebarAction action =
            resolve_sidebar_action(row, SidebarEvent::DoubleClick, state);
        if (action.kind == SidebarActionKind::None)
            return;
        sidebar_key_active_ = true;
        sidebar_key_hit_ = hit;
        apply_sidebar_action(hit, action);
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
        const TrackListHit hit = track_list_.hit_test(pt, count);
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
        const int delta_logical = MulDiv(pt.x - drag_start_x_, 96, dpi_);
        const int right_logical =
            (!app_->player_mode() && playlist_visible())
                ? MulDiv(rc_playlist_.right - rc_playlist_.left, 96, dpi_)
                : 0;
        const int max_logical =
            std::max(kSidebarMinLogical,
                     MulDiv(client_w_, 96, dpi_) - right_logical - kMainMinLogical);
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
        const int delta_logical = -MulDiv(pt.x - drag_start_x_, 96, dpi_);
        const int left_logical = MulDiv(rc_sidebar_.right - rc_sidebar_.left, 96, dpi_);
        const int max_logical =
            std::min(kPlaylistMaxLogical,
                     std::max(kPlaylistMinLogical,
                              MulDiv(client_w_, 96, dpi_) - left_logical - kMainMinLogical));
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
        // released (a plain middle click arms autoscroll).
        if (autoscroll_held_) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            return;
        }
        autoscroll_cur_x_ = pt.x;
        autoscroll_cur_y_ = pt.y;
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
            const int delta_logical = MulDiv(pt.x - drag_start_x_, 96, dpi_);
            const int right_logical =
                (!app_->player_mode() && playlist_visible())
                    ? MulDiv(rc_playlist_.right - rc_playlist_.left, 96, dpi_)
                    : 0;
            const int max_logical =
                std::max(kSidebarMinLogical,
                         MulDiv(client_w_, 96, dpi_) - right_logical - kMainMinLogical);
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
            const int delta_logical = -MulDiv(pt.x - drag_start_x_, 96, dpi_);
            const int left_logical = MulDiv(rc_sidebar_.right - rc_sidebar_.left, 96, dpi_);
            const int max_logical =
                std::min(kPlaylistMaxLogical,
                         std::max(kPlaylistMinLogical,
                                  MulDiv(client_w_, 96, dpi_) - left_logical - kMainMinLogical));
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
    if (!search_focused_ && sidebar_key_active_ && !ctrl) {
        const SidebarRow key_row = sidebar_row_from_hit(sidebar_key_hit_);
        const SidebarActionState key_state = sidebar_action_state(sidebar_key_hit_);
        const SidebarAction enter_action =
            resolve_sidebar_action(key_row, SidebarEvent::Enter, key_state);
        if (enter_action.kind != SidebarActionKind::None) {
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
        hover_row_ = -1;
        invalidate_list();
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
    if (drag_ != DRAG_NONE || list_pressed_)
        return IDC_HAND;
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
        if (sidebar_.thumb_hit(pt) || sidebar_.scrollbar_track_hit(pt))
            return IDC_HAND;
        return sidebar_.hit_test(pt).kind != SidebarHit::None ? IDC_HAND : IDC_ARROW;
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
            return IDC_HAND;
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
        if (track_list_.like_button_row_at(pt, app_->row_count()) >= 0 &&
            app_->visible_track(track_list_.like_button_row_at(pt, app_->row_count())) != nullptr) {
            return IDC_HAND;
        }
        const TrackListHit hit = track_list_.hit_test(pt, app_->row_count());
        if (hit.kind == TrackListHit::Header || hit.kind == TrackListHit::Scrollbar ||
            hit.kind == TrackListHit::ScrollTrack)
            return IDC_HAND;
        return IDC_ARROW;
    }
    return IDC_ARROW;
}

void MainWindow::on_dpi_changed(int dpi, const RECT* suggested)
{
    dpi_ = dpi > 0 ? dpi : 96;
    recreate_fonts();
    apply_themed_icons(app_->theme());
    if (app_)
        app_->update_tray_icon();
    track_list_.set_dpi(dpi_);
    sidebar_.set_dpi(dpi_);
    playlist_.set_dpi(dpi_);
    transport_.set_dpi(dpi_);
    if (suggested && hwnd_) {
        SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (hwnd_) {
        RECT cr{};
        GetClientRect(hwnd_, &cr);
        client_w_ = cr.right - cr.left;
        client_h_ = cr.bottom - cr.top;
    }
    layout();
    invalidate_all();
    if (hwnd_ && IsWindowVisible(hwnd_))
        UpdateWindow(hwnd_);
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
    if (msg == WM_APP_SCAN_DONE) {
        if (app_)
            app_->on_scan_done();
        return 0;
    }
    if (msg == WM_APP_ARTWORK_READY) {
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
            const int border = MulDiv(kCaptionResizeLogical, dpi_, 96);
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
        if (LOWORD(wparam) == WA_INACTIVE)
            cancel_list_press();
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_caption_, FALSE);
        break;

    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        const bool player = app_ && app_->player_mode();
        const int caption_h = MulDiv(kCaptionLogicalHeight, dpi_, 96);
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
                                               dpi_))
            return TRUE;
        break;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        RECT rect{};
        GetClientRect(hwnd_, &rect);
        RECT dirty = ps.rcPaint;
        if (dirty.right <= dirty.left || dirty.bottom <= dirty.top)
            dirty = rect;
        paint(dc, rect.right - rect.left, rect.bottom - rect.top, dirty);
        EndPaint(hwnd_, &ps);
        return 0;
    }

    case WM_SIZE:
        if (wparam == SIZE_MINIMIZED)
            Canvas::release_thread_cache();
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
            if (cds && cds->dwData == kLightMusicOpenPathsMagic && cds->cbData >= 8 && cds->lpData) {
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
                    app_->show_main();
                    app_->open_external_paths(paths);
                }
                return TRUE;
            }
        }
        break;
    }

    case WM_TIMER:
        if (wparam == 1 && app_) {
            app_->on_timer();
            consume_upnext_pending_click(GetTickCount64());
            app_->maybe_extend_search(track_list_.scroll_row() + track_list_.visible_rows() - 1);
            if (search_focused_ && search_caret_blink_deadline_ms_ != 0 &&
                GetTickCount64() >= search_caret_blink_deadline_ms_) {
                search_caret_visible_ = !search_caret_visible_;
                search_caret_blink_deadline_ms_ = GetTickCount64() + search_caret_interval_ms();
                InvalidateRect(hwnd_, &rc_search_, FALSE);
            }
            if (app_->scanning() && is_foreground_active()) {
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
                }
                if (playlist_visible()) {
                    const RECT pr = playlist_.queue_row_rect(app_->queue_current_index());
                    if (pr.bottom > pr.top)
                        InvalidateRect(hwnd_, &pr, FALSE);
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
            const uint64_t now = qpc_ticks();
            const uint64_t freq = qpc_ms_ticks(1000);
            double dt = freq > 0 ? static_cast<double>(now - autoscroll_last_qpc_) /
                                       static_cast<double>(freq)
                                 : 0.016;
            autoscroll_last_qpc_ = now;
            dt = std::clamp(dt, 0.0, 0.05);
            const int dead = s(10);
            const int dx = autoscroll_cur_x_ - drag_start_x_;
            const int dy = autoscroll_cur_y_ - drag_start_y_;
            const int adx = std::abs(dx);
            const int ady = std::abs(dy);
            SetCursor(LoadCursorW(nullptr, cursor_for_point(
                                              POINT{ autoscroll_cur_x_, autoscroll_cur_y_ })));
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

    case WM_SETTINGCHANGE:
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
            // Holding the wheel button and dragging is not a scroll drag; only
            // a plain click (small movement) arms autoscroll.
            if (dx * dx + dy * dy > 36) {
                cancel_list_autoscroll();
            } else {
                autoscroll_cur_x_ = drag_start_x_;
                autoscroll_cur_y_ = drag_start_y_;
                autoscroll_last_qpc_ = qpc_ticks();
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
                SetTimer(hwnd_, 8, 16, nullptr);
            }
        }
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
        if (reinterpret_cast<HWND>(lparam) != hwnd_) {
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
