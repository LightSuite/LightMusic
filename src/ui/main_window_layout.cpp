#include "main_window.h"
#include "main_window_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "app.h"
#include "sections.h"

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
    const int caption_h = MulDiv(kCaptionLogicalHeight, dpi_, 96);
    const int cap_btn_w = MulDiv(kCaptionButtonLogicalWidth, dpi_, 96);
    const int icon_sz = MulDiv(kCaptionIconLogical, dpi_, 96);
    const int icon_left = MulDiv(kCaptionIconLeftLogical, dpi_, 96);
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
        rc_caption_icon_.right + MulDiv(kCaptionIconTitleGapLogical, dpi_, 96);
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
                     MulDiv(kCaptionTitleRightGapLogical, dpi_, 96),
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
    sidebar_.set_font_scale(ui_font_scale_from_fonts(fonts_, dpi_));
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

void MainWindow::refresh_header_actions()
{
    layout_pane_header();
    if (hwnd_ && rc_pane_header_.right > rc_pane_header_.left)
        InvalidateRect(hwnd_, &rc_pane_header_, FALSE);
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
