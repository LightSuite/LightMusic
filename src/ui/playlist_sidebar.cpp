#include "playlist_sidebar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "format.h"

namespace {

bool point_in(const RECT& r, POINT pt)
{
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

void format_duration_buf(double seconds, wchar_t* out, size_t size)
{
    long total = static_cast<long>(std::llround(seconds > 0.0 ? seconds : 0.0));
    const long h = total / 3600;
    const long m = (total % 3600) / 60;
    const long s = total % 60;
    if (h > 0)
        swprintf(out, size, L"%ld:%02ld:%02ld", h, m, s);
    else
        swprintf(out, size, L"%ld:%02ld", m, s);
}

void format_ext_buf(const Track& track, wchar_t* out, size_t size)
{
    std::wstring ext = track.format_ext;
    if (ext.empty()) {
        const size_t slash = track.path.find_last_of(L"\\/");
        const size_t dot = track.path.find_last_of(L'.');
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash))
            ext = track.path.substr(dot + 1);
    }
    size_t n = std::min(ext.size(), size - 1);
    for (size_t i = 0; i < n; ++i) {
        wchar_t ch = ext[i];
        if (ch >= L'a' && ch <= L'z')
            ch = static_cast<wchar_t>(ch - L'a' + L'A');
        out[i] = ch;
    }
    out[n] = L'\0';
}

void fill_fallback_title(const Track& track, std::wstring& scratch)
{
    const size_t slash = track.path.find_last_of(L"\\/");
    const size_t start = slash == std::wstring::npos ? 0 : slash + 1;
    const size_t dot = track.path.find_last_of(L'.');
    size_t end = track.path.size();
    if (dot != std::wstring::npos && dot > start)
        end = dot;
    scratch.assign(track.path, start, end - start);
}

} // namespace

void PlaylistSidebar::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void PlaylistSidebar::set_bounds(const RECT& bounds)
{
    bounds_ = bounds;
    relayout();
}

void PlaylistSidebar::set_full_mode(bool on)
{
    if (full_mode_ == on)
        return;
    full_mode_ = on;
    relayout();
}

void PlaylistSidebar::relayout()
{
    row_h_ = MulDiv(full_mode_ ? kFullRowLogical : kRowLogical, dpi_, 96);
    header_h_ = MulDiv(kHeaderLogical, dpi_, 96);
    columns_h_ = full_mode_ ? MulDiv(kColumnsLogical, dpi_, 96) : 0;
    gutter_ = MulDiv(kGutterLogical, dpi_, 96);
    clear_rect_ = RECT{};
    columns_rect_ = RECT{};
    for (RECT& r : full_cols_)
        r = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    const int margin = MulDiv(full_mode_ ? 16 : 12, dpi_, 96);
    const int cy = bounds_.top + header_h_ / 2;
    const int bw = MulDiv(54, dpi_, 96);
    const int bh = MulDiv(26, dpi_, 96);
    clear_rect_ = { bounds_.right - margin - bw, cy - bh / 2,
                    bounds_.right - margin, cy + bh / 2 };
    if (!full_mode_)
        return;

    columns_rect_ = { bounds_.left, bounds_.top + header_h_, bounds_.right,
                      bounds_.top + header_h_ + columns_h_ };
    const int left = bounds_.left + MulDiv(12, dpi_, 96);
    const int right = bounds_.right - gutter_ - MulDiv(4, dpi_, 96);
    const int avail = right - left;
    if (avail <= 0)
        return;

    const bool compact = avail < MulDiv(560, dpi_, 96);
    static const int kFixedFull[FCOL_COUNT] = { 40, 0, 0, 0, 58, 56 };
    static const int kCompactFull[FCOL_COUNT] = { 34, 0, 0, 0, 52, 48 };
    static const int kWeight[FCOL_COUNT] = { 0, 30, 24, 20, 0, 0 };

    long fixed_total = 0;
    long weight_total = 0;
    int last_flex = -1;
    for (int i = 0; i < FCOL_COUNT; ++i) {
        if (kWeight[i] > 0) {
            weight_total += kWeight[i];
            last_flex = i;
        } else {
            fixed_total += MulDiv(compact ? kCompactFull[i] : kFixedFull[i], dpi_, 96);
        }
    }
    const int flex = std::max(0, avail - static_cast<int>(fixed_total));
    long used = 0;
    if (weight_total > 0) {
        for (int i = 0; i < FCOL_COUNT; ++i) {
            if (kWeight[i] > 0)
                used += flex * kWeight[i] / weight_total;
        }
    }
    const int remainder = weight_total > 0 ? flex - static_cast<int>(used) : 0;

    int x = left;
    for (int i = 0; i < FCOL_COUNT; ++i) {
        int w;
        if (kWeight[i] > 0) {
            w = flex * kWeight[i] / static_cast<int>(weight_total);
            if (i == last_flex)
                w += remainder;
        } else {
            w = MulDiv(compact ? kCompactFull[i] : kFixedFull[i], dpi_, 96);
        }
        full_cols_[i] = { x, columns_rect_.top, x + w, columns_rect_.bottom };
        x += w;
    }
}

RECT PlaylistSidebar::header_rect() const
{
    return RECT{ bounds_.left, bounds_.top, bounds_.right, bounds_.top + header_h_ };
}

RECT PlaylistSidebar::rows_rect() const
{
    return RECT{ bounds_.left, bounds_.top + header_h_ + columns_h_, bounds_.right,
                 bounds_.bottom };
}

RECT PlaylistSidebar::full_column_rect(int column) const
{
    if (column < 0 || column >= FCOL_COUNT)
        return RECT{};
    return full_cols_[column];
}

int PlaylistSidebar::visible_rows() const
{
    const RECT rows = rows_rect();
    const int h = rows.bottom - rows.top;
    if (h <= 0 || row_h_ <= 0)
        return 0;
    return h / row_h_;
}

void PlaylistSidebar::set_selected(int row, size_t count, bool ensure_visible)
{
    const int n = static_cast<int>(count);
    if (n <= 0 || row < 0) {
        selected_ = -1;
        return;
    }
    selected_ = std::clamp(row, 0, n - 1);
    if (ensure_visible)
        scroll_to_show(selected_, count);
}

void PlaylistSidebar::set_hover(int row)
{
    hover_ = row;
}

void PlaylistSidebar::set_scroll_row(int row, size_t count)
{
    const int n = static_cast<int>(count);
    const int max_first = std::max(0, n - visible_rows());
    first_row_ = std::clamp(row, 0, max_first);
}

void PlaylistSidebar::scroll_rows(int delta, size_t count)
{
    set_scroll_row(first_row_ + delta, count);
}

void PlaylistSidebar::scroll_to_show(int row, size_t count)
{
    const int vis = visible_rows();
    if (vis <= 0)
        return;
    if (row < first_row_)
        first_row_ = row;
    else if (row >= first_row_ + vis)
        first_row_ = row - vis + 1;
    set_scroll_row(first_row_, count);
}

void PlaylistSidebar::clamp(size_t count, bool reset_scroll)
{
    const int n = static_cast<int>(count);
    if (reset_scroll)
        first_row_ = 0;
    const int max_first = std::max(0, n - visible_rows());
    first_row_ = std::clamp(first_row_, 0, max_first);
    if (n == 0)
        selected_ = -1;
    else if (selected_ >= n)
        selected_ = n - 1;
    if (hover_ >= n)
        hover_ = -1;
}

void PlaylistSidebar::reset()
{
    selected_ = -1;
    hover_ = -1;
    first_row_ = 0;
    scrollbar_hot_ = false;
    scrollbar_drag_ = false;
}

PlaylistHit PlaylistSidebar::hit_test(POINT pt, size_t count) const
{
    PlaylistHit hit;
    if (!point_in(bounds_, pt))
        return hit;
    const RECT rows = rows_rect();
    if (pt.y < rows.top) {
        if (point_in(clear_rect_, pt)) {
            hit.kind = PlaylistHit::Clear;
        }
        return hit;
    }
    const int gutter_left = bounds_.right - gutter_;
    if (pt.x >= gutter_left) {
        if (!need_scrollbar(count))
            return hit;
        const RECT thumb = scrollbar_thumb_rect(count);
        if (pt.y >= thumb.top && pt.y < thumb.bottom) {
            hit.kind = PlaylistHit::Scrollbar;
            hit.row = pt.y - thumb.top;
        } else if (pt.y >= rows.top && pt.y < rows.bottom) {
            hit.kind = PlaylistHit::ScrollTrack;
            hit.row = pt.y;
        }
        return hit;
    }
    if (row_h_ <= 0)
        return hit;
    const int row = first_row_ + (pt.y - rows.top) / row_h_;
    if (row >= 0 && row < static_cast<int>(count)) {
        hit.kind = PlaylistHit::Row;
        hit.row = row;
    }
    return hit;
}

bool PlaylistSidebar::need_scrollbar(size_t count) const
{
    return static_cast<int>(count) > visible_rows();
}

RECT PlaylistSidebar::scrollbar_thumb_rect(size_t count) const
{
    const RECT rows = rows_rect();
    const int view_h = std::max<int>(0, rows.bottom - rows.top);
    const int n = std::max(1, static_cast<int>(count));
    const int vis = visible_rows();
    const int min_h = MulDiv(kMinThumbLogical, dpi_, 96);
    int thumb_h = std::max(min_h, static_cast<int>(static_cast<long long>(view_h) *
                                                   std::min(vis, n) / n));
    thumb_h = std::min(thumb_h, view_h);
    const int max_first = std::max(0, n - vis);
    int top = rows.top;
    if (max_first > 0 && view_h > thumb_h) {
        const int first = std::clamp(first_row_, 0, max_first);
        top += static_cast<int>(static_cast<long long>(view_h - thumb_h) * first / max_first);
    }
    const int width = MulDiv(4, dpi_, 96);
    const int right = bounds_.right - MulDiv(4, dpi_, 96);
    return RECT{ right - width, top, right, top + thumb_h };
}

int PlaylistSidebar::scroll_from_thumb_top(int thumb_top, size_t count) const
{
    const RECT rows = rows_rect();
    const RECT thumb = scrollbar_thumb_rect(count);
    const int travel = (rows.bottom - rows.top) - (thumb.bottom - thumb.top);
    const int n = static_cast<int>(count);
    const int max_first = std::max(0, n - visible_rows());
    if (travel <= 0 || max_first <= 0)
        return 0;
    const double frac = std::clamp(static_cast<double>(thumb_top - rows.top) / travel, 0.0, 1.0);
    return static_cast<int>(std::lround(frac * max_first));
}

void PlaylistSidebar::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
}

void PlaylistSidebar::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                            const QueueRowModel& model, bool clear_hover, bool clear_pressed) const
{
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    auto S = [&canvas](int v) { return canvas.s(v); };
    const RECT header = header_rect();
    const RECT rows = rows_rect();

    // Shell: background, border, header and card rows area.
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right, bounds_.bottom, theme.bg);
    if (!full_mode_) {
        canvas.fill_rect(bounds_.left, bounds_.top, bounds_.left + std::max(1, S(1)),
                         bounds_.bottom, theme.border);
        canvas.fill_rect(header.left + 1, header.top, header.right, header.bottom, theme.bg);
        canvas.fill_rect(header.left + 1, header.bottom - 1, header.right, header.bottom,
                         theme.border);
        canvas.fill_rect(rows.left + 1, rows.top, rows.right, rows.bottom, theme.card);
    } else {
        canvas.fill_rect(header.left, header.top, header.right, header.bottom, theme.bg);
        canvas.fill_rect(header.left, header.bottom - 1, header.right, header.bottom, theme.border);
        if (columns_rect_.right > columns_rect_.left) {
            canvas.fill_rect(columns_rect_.left, columns_rect_.top, columns_rect_.right,
                             columns_rect_.bottom, style_header_bg(theme));
            canvas.fill_rect(columns_rect_.left, columns_rect_.bottom - 1, columns_rect_.right,
                             columns_rect_.bottom, theme.border);
            static const wchar_t* const kLabels[FCOL_COUNT] = {
                L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format"
            };
            for (int c = 0; c < FCOL_COUNT; ++c) {
                RECT tr = full_cols_[c];
                if (tr.right <= tr.left)
                    continue;
                UINT fmt = DT_LEFT | DT_END_ELLIPSIS;
                if (c == FCOL_NUMBER) {
                    tr.right -= S(10);
                    fmt = DT_RIGHT;
                } else if (c == FCOL_DURATION) {
                    tr.right -= S(8);
                    fmt = DT_RIGHT;
                } else {
                    tr.left += S(8);
                }
                canvas.text(fonts.column, kLabels[c], tr, fmt, theme.text2);
            }
        }
        canvas.fill_rect(rows.left, rows.top, rows.right, rows.bottom, theme.card);
    }

    const int count = static_cast<int>(model.queue_size());
    const int current = model.queue_current_index();

    // Header: small uppercase title, count, Clear text button.
    {
        const int left = header.left + S(full_mode_ ? 16 : 14);
        const SIZE title_sz = canvas.text_size(fonts.section, L"PLAYLIST");
        RECT tr{ left, header.top, left + title_sz.cx + S(4), header.bottom };
        canvas.text(fonts.section, L"PLAYLIST", tr, DT_LEFT, theme.text2);

        const std::wstring count_text =
            format_number(static_cast<uint64_t>(count)) + (count == 1 ? L" track" : L" tracks");
        const int count_left = left + title_sz.cx + S(10);
        const int count_right = clear_rect_.left - S(8);
        if (count_right - count_left > S(28)) {
            RECT cr{ count_left, header.top, count_right, header.bottom };
            canvas.text(fonts.small, count_text, cr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
        }

        const bool enabled = count > 0;
        const COLORREF fill = !enabled ? theme.bg
                              : clear_pressed ? style_press_fill(theme)
                              : clear_hover ? style_hover_fill(theme)
                                            : theme.bg;
        if (enabled && (clear_pressed || clear_hover)) {
            canvas.round_fill(clear_rect_.left, clear_rect_.top, clear_rect_.right,
                              clear_rect_.bottom, S(6), fill);
        }
        canvas.text(fonts.button, L"Clear", clear_rect_, DT_CENTER,
                    enabled ? (clear_hover ? theme.text : theme.accent) : style_disabled(theme));
    }

    if (count == 0) {
        if (full_mode_) {
            const int cx = (rows.left + rows.right) / 2;
            const int cy = (rows.top + rows.bottom) / 2;
            const int half = std::max<int>(0, (rows.right - rows.left) / 2 - S(24));
            RECT tr{ cx - half, cy - S(48), cx + half, cy - S(20) };
            canvas.text(fonts.title, L"Playlist is empty", tr, DT_CENTER | DT_END_ELLIPSIS,
                        theme.text);
            RECT h1{ cx - half, cy - S(8), cx + half, cy + S(12) };
            canvas.text(fonts.subtitle, L"Drop audio files or folders", h1,
                        DT_CENTER | DT_END_ELLIPSIS, theme.text2);
            RECT h2{ cx - half, cy + S(12), cx + half, cy + S(32) };
            canvas.text(fonts.subtitle, L"here to play.", h2, DT_CENTER | DT_END_ELLIPSIS,
                        theme.text2);
            return;
        }
        const int cx = (rows.left + 1 + rows.right - gutter_) / 2;
        const int cy = (rows.top + rows.bottom) / 2;
        const int half = std::max<int>(0, (rows.right - gutter_ - rows.left) / 2 - S(14));
        RECT tr{ cx - half, cy - S(42), cx + half, cy - S(18) };
        canvas.text(fonts.body_strong, L"Playlist is empty", tr, DT_CENTER | DT_END_ELLIPSIS,
                    theme.text);
        RECT h1{ cx - half, cy - S(10), cx + half, cy + S(10) };
        canvas.text(fonts.small, L"Double-click a track or right-click >", h1,
                    DT_CENTER | DT_END_ELLIPSIS, theme.text2);
        RECT h2{ cx - half, cy + S(10), cx + half, cy + S(30) };
        canvas.text(fonts.small, L"Add to Queue", h2, DT_CENTER | DT_END_ELLIPSIS, theme.text2);
        return;
    }

    const int vis = visible_rows();
    const int first = std::clamp(first_row_, 0, std::max(0, count - vis));
    const int content_left = rows.left + S(full_mode_ ? 12 : 6);
    const int content_right = rows.right - gutter_ - S(4);
    const int pad = S(8);

    std::wstring scratch_title;
    wchar_t buf_duration[32];
    wchar_t buf_number[24];
    wchar_t buf_ext[16];

    for (int r = first; r < count && r - first < vis; ++r) {
        const int y0 = rows.top + (r - first) * row_h_;
        const int y1 = y0 + row_h_;
        const Track* track = model.queue_track(static_cast<size_t>(r));
        if (!track)
            continue;
        const bool is_sel = (r == selected_);
        const bool is_current = (r == current);
        const bool is_hover = (r == hover_);

        COLORREF fill = theme.card;
        bool has_fill = false;
        if (is_sel) {
            fill = style_selected_card(theme);
            has_fill = true;
        } else if (is_current) {
            fill = style_current_row(theme);
            has_fill = true;
        } else if (is_hover) {
            fill = style_hover_card(theme);
            has_fill = true;
        } else if ((r & 1) != 0) {
            fill = style_alt_row(theme);
            has_fill = true;
        }
        if (full_mode_ || has_fill) {
            canvas.round_fill(content_left, y0 + S(1), content_right, y1 - S(1), S(6),
                              full_mode_ && !has_fill ? theme.card : fill);
        }
        if (is_current) {
            canvas.fill_rect(content_left + S(3), y0 + S(6),
                             content_left + S(3) + S(2), y1 - S(6), theme.accent);
        }

        const std::wstring* title = &track->title;
        if (title->empty()) {
            fill_fallback_title(*track, scratch_title);
            title = &scratch_title;
        }

        auto col_rect = [&](int column) {
            RECT rr = full_cols_[column];
            rr.top = y0;
            rr.bottom = y1;
            return rr;
        };

        if (full_mode_) {
            swprintf(buf_number, 24, L"%d", r + 1);
            RECT nr = col_rect(FCOL_NUMBER);
            nr.right -= S(10);
            canvas.text(fonts.small, buf_number, nr, DT_RIGHT,
                        is_current ? theme.accent : theme.text2);

            RECT tr = col_rect(FCOL_TITLE);
            tr.left += S(8);
            canvas.text(is_current ? fonts.body_strong : fonts.body, *title, tr,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text);

            RECT ar = col_rect(FCOL_ARTIST);
            ar.left += S(8);
            canvas.text(fonts.small, track->artist, ar, DT_LEFT | DT_END_ELLIPSIS, theme.text2);

            RECT alr = col_rect(FCOL_ALBUM);
            alr.left += S(8);
            canvas.text(fonts.small, track->album, alr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);

            format_ext_buf(*track, buf_ext, 16);
            RECT fr = col_rect(FCOL_FORMAT);
            fr.left += S(8);
            canvas.text(fonts.small, buf_ext, fr, DT_LEFT | DT_END_ELLIPSIS, theme.text2);

            format_duration_buf(track->duration_sec, buf_duration, 32);
            RECT dr = col_rect(FCOL_DURATION);
            dr.right -= S(8);
            canvas.text(fonts.small, buf_duration, dr, DT_RIGHT, theme.text2);
            continue;
        }

        // Narrow sidebar: position, title + artist, duration.
        const int num_left = content_left + pad;
        const int num_w = S(24);
        swprintf(buf_number, 24, L"%d", r + 1);
        RECT nr{ num_left, y0, num_left + num_w, y1 };
        canvas.text(fonts.small, buf_number, nr, DT_RIGHT,
                    is_current ? theme.accent : theme.text2);

        const int dur_w = S(40);
        const int dur_right = content_right - pad;
        RECT dr{ dur_right - dur_w, y0, dur_right, y1 };
        format_duration_buf(track->duration_sec, buf_duration, 32);
        canvas.text(fonts.small, buf_duration, dr, DT_RIGHT, theme.text2);

        const int mid_left = num_left + num_w + S(6);
        const int mid_right = dr.left - S(6);
        const int mid_w = mid_right - mid_left;
        if (mid_w < S(24))
            continue;

        const bool show_artist = mid_w >= S(132) && !track->artist.empty();
        int title_right = mid_right;
        if (show_artist) {
            const int title_w = std::max(S(36), mid_w * 58 / 100);
            title_right = mid_left + title_w;
        }
        RECT title_rect{ mid_left, y0, title_right, y1 };
        canvas.text(is_current ? fonts.body_strong : fonts.body, *title, title_rect,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text);

        if (show_artist && mid_right - (title_right + S(6)) > S(20)) {
            RECT artist_rect{ title_right + S(6), y0, mid_right, y1 };
            canvas.text(fonts.small, track->artist, artist_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text2);
        }
    }

    // Scrollbar thumb.
    if (need_scrollbar(model.queue_size())) {
        const RECT thumb = scrollbar_thumb_rect(model.queue_size());
        COLORREF thumb_color = theme.track;
        if (scrollbar_drag_)
            thumb_color = theme.accent;
        else if (scrollbar_hot_)
            thumb_color = blend_color(theme.track, theme.text, 0.35);
        canvas.round_fill(thumb.left, thumb.top, thumb.right, thumb.bottom, S(2), thumb_color);
    }
}
