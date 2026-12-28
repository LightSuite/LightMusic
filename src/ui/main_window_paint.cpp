#include "main_window.h"
#include "main_window_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "app.h"
#include "format.h"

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

    // Indeterminate scanning bar along the toolbar's bottom edge: always
    // visible while a background scan runs (the "Scanning..." header text
    // alone is too easy to miss on a large library).
    if (app_ && app_->scanning()) {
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
    const std::wstring player_origin_line = resolve_player_origin_line(
        is_youtube_track_path(st.now_path), st.now_album, player_origin_title);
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
            std::wstring third = player_origin_line;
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
                const std::wstring album_line = player_origin_line;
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
                  (app_->view_count() == 1 ? L" station" : L" stations") +
                  L" \u00B7 Press Enter to search again"
        : app_->view_mode() == ViewMode::YouTubeSearch
            ? format_number(app_->view_count()) +
                  (app_->youtube_search_songs()
                       ? (app_->view_count() == 1 ? L" song" : L" songs")
                       : (app_->view_count() == 1 ? L" playlist" : L" playlists")) +
                  L" \u00B7 Press Enter to search again"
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
        const bool hot = hover_id_ == ID_SEARCH_REFRESH;
        const bool down = hot && pressed_id_ == ID_SEARCH_REFRESH;
        paint_ghost_icon_button(canvas, theme, fonts_.icons, rc_header_refresh_,
                                glyph::kRefresh, hot, down, true,
                                canvas.s(ui_metrics::kRadiusControl), true);
    }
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
        const bool raw_empty =
            !app_->youtube_preview_active() && active >= 0 &&
            static_cast<size_t>(active) < app_->youtube_playlists().size() &&
            app_->youtube_playlists()[static_cast<size_t>(active)].entries.empty();
        if (raw_empty)
            set(L"This playlist is empty",
                L"Search YouTube songs and choose Add to YouTube Playlist.");
        else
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
            songs ? set(L"No songs found", L"Press Enter in the search box to search again.")
                  : set(L"No playlists found",
                        L"Press Enter in the search box to search again.");
        return empty;
    }
    if (app_->view_mode() == ViewMode::RadioSearch) {
        if (app_->radio_query().empty())
            set(L"Search radio stations", L"Type a query in the search box and press Enter.");
        else
            set(L"No stations found", L"Press Enter in the search box to search again.");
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
    if (!canvas.begin(target, dw, dh, theme.bg, dpi_, clip.left, clip.top,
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
    if (playlist_visible() &&
        playlist_.hover_action() != PlaylistSidebar::ActionButton::None) {
        const std::wstring tip = playlist_.hover_action_tooltip(*app_);
        const RECT anchor = playlist_.hover_action_rect(*app_);
        if (!tip.empty() && anchor.right > anchor.left) {
            const SIZE ts = canvas.text_size(fonts_.small, tip);
            const int pad_x = canvas.s(8);
            const int pad_y = canvas.s(4);
            const int tw = static_cast<int>(ts.cx) + pad_x * 2;
            const int th = static_cast<int>(ts.cy) + pad_y * 2;
            const int min_left = static_cast<int>(clip.left) + canvas.s(4);
            const int max_left = std::max(min_left, width - tw - canvas.s(4));
            const int anchor_cx = (anchor.left + anchor.right) / 2;
            const int left = std::clamp(anchor_cx - tw / 2, min_left, max_left);
            int top = static_cast<int>(anchor.bottom) + canvas.s(4);
            if (top + th > height - canvas.s(4))
                top = static_cast<int>(anchor.top) - canvas.s(4) - th;
            top = std::max(top, static_cast<int>(clip.top) + canvas.s(4));
            canvas.boxed(left, top, left + tw, top + th, canvas.s(6), theme.card,
                         theme.border);
            RECT tt{ left + pad_x, top, left + tw - pad_x, top + th };
            canvas.text(fonts_.small, tip, tt, DT_LEFT | DT_VCENTER, theme.text);
        }
    }

    // Simple hover tooltip for the results-header refresh button.
    if (hover_id_ == ID_SEARCH_REFRESH && rc_header_refresh_.right > rc_header_refresh_.left) {
        const std::wstring tip = L"Refresh results (F5)";
        const SIZE ts = canvas.text_size(fonts_.small, tip);
        const int pad_x = canvas.s(8);
        const int pad_y = canvas.s(4);
        const int tw = static_cast<int>(ts.cx) + pad_x * 2;
        const int th = static_cast<int>(ts.cy) + pad_y * 2;
        const int min_left = static_cast<int>(clip.left) + canvas.s(4);
        const int max_left = std::max(min_left, width - tw - canvas.s(4));
        int left = std::clamp(static_cast<int>(rc_header_refresh_.left) +
                                  (static_cast<int>(rc_header_refresh_.right - rc_header_refresh_.left) - tw) / 2,
                              min_left, max_left);
        int top = static_cast<int>(rc_header_refresh_.bottom) + canvas.s(4);
        if (top + th > height - canvas.s(4))
            top = static_cast<int>(rc_header_refresh_.top) - canvas.s(4) - th;
        canvas.boxed(left, top, left + tw, top + th, canvas.s(6), theme.card, theme.border);
        RECT tt{ left + pad_x, top, left + tw - pad_x, top + th };
        canvas.text(fonts_.small, tip, tt, DT_LEFT | DT_VCENTER, theme.text);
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
