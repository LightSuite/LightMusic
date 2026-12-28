#include "playlist_sidebar.h"

#include <algorithm>

#include "sections.h"

void PlaylistSidebar::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    relayout();
}

void PlaylistSidebar::set_fonts(const UiFonts& fonts)
{
    // layout() calls this on every splitter/resize step; skip the copy of 16
    // font descriptors when nothing changed.
    const UiFont* mine[] = { &fonts_.wordmark, &fonts_.title,  &fonts_.hero,
                             &fonts_.subtitle,  &fonts_.section, &fonts_.body,
                             &fonts_.body_strong, &fonts_.small, &fonts_.small_strong,
                             &fonts_.button,    &fonts_.column,  &fonts_.icons,
                             &fonts_.icons_small, &fonts_.icons_large, &fonts_.icons_play,
                             &fonts_.time };
    const UiFont* next[] = { &fonts.wordmark, &fonts.title,  &fonts.hero,
                             &fonts.subtitle,  &fonts.section, &fonts.body,
                             &fonts.body_strong, &fonts.small, &fonts.small_strong,
                             &fonts.button,    &fonts.column,  &fonts.icons,
                             &fonts.icons_small, &fonts.icons_large, &fonts.icons_play,
                             &fonts.time };
    bool same = true;
    for (size_t i = 0; i < 16 && same; ++i)
        same = mine[i]->pixel_size == next[i]->pixel_size &&
               mine[i]->weight == next[i]->weight && mine[i]->face == next[i]->face;
    if (same)
        return;
    const double next_scale = ui_font_scale_from_fonts(fonts, dpi_);
    const bool pixels_changed = fonts_.body.pixel_size != fonts.body.pixel_size ||
                                fonts_.column.pixel_size != fonts.column.pixel_size;
    fonts_ = fonts;
    font_scale_ = next_scale;
    if (pixels_changed)
        relayout();
}

void PlaylistSidebar::set_bounds(const RECT& bounds)
{
    if (bounds.left == bounds_.left && bounds.top == bounds_.top &&
        bounds.right == bounds_.right && bounds.bottom == bounds_.bottom)
        return;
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

void PlaylistSidebar::set_header_action(const std::wstring& label)
{
    if (header_action_label_ == label)
        return;
    header_action_label_ = label;
    relayout();
}

void PlaylistSidebar::set_header_trailing_reserve(int px)
{
    if (trailing_reserve_px_ == px)
        return;
    trailing_reserve_px_ = px;
    relayout();
}

void PlaylistSidebar::set_columns_mask(uint32_t mask)
{
    mask &= 0x3Fu;
    if (mask == columns_mask_)
        return;
    columns_mask_ = mask;
    relayout();
}

void PlaylistSidebar::set_sort_state(int column, bool descending)
{
    if (sort_column_ == column && sort_desc_ == descending)
        return;
    sort_column_ = column;
    sort_desc_ = descending;
}

void PlaylistSidebar::set_drag_state(bool active, int source_row, int drop_index)
{
    drag_active_ = active;
    drag_source_row_ = active ? source_row : -1;
    drag_drop_index_ = active ? drop_index : -1;
}

void PlaylistSidebar::set_column_widths(const std::vector<int>& logical_widths)
{
    if (logical_widths == custom_widths_)
        return;
    custom_widths_.clear();
    custom_widths_.reserve(logical_widths.size());
    for (int value : logical_widths)
        custom_widths_.push_back(std::clamp(value, 20, 2000));
    relayout();
}

void PlaylistSidebar::set_hover_action(ActionButton button, int row, bool autoplay)
{
    hover_action_ = button;
    hover_action_row_ = row;
    hover_action_autoplay_ = autoplay;
}

std::wstring PlaylistSidebar::hover_action_tooltip(const QueueRowModel& model) const
{
    if (hover_action_ == ActionButton::AddToQueue)
        return L"Add to queue";
    if (hover_action_ != ActionButton::Save || hover_action_row_ < 0)
        return std::wstring();
    bool liked = false;
    if (hover_action_autoplay_) {
        liked = model.autoplay_row_is_liked(static_cast<size_t>(hover_action_row_));
    } else {
        liked = model.queue_row_is_liked(static_cast<size_t>(hover_action_row_));
    }
    return liked ? L"Save to playlist" : L"Save to Liked Songs";
}

void PlaylistSidebar::sync_rows(const QueueRowModel& model, uint64_t revision)
{
    const size_t n = model.queue_size();
    const size_t pending_n = model.pending_queue_size();
    const size_t autoplay_n = model.autoplay_size();
    const std::wstring autoplay_seed = model.autoplay_seed_title();
    const bool autoplay_collapsed = model.autoplay_collapsed();
    if (synced_ && revision == synced_revision_ && n == synced_count_ &&
        pending_n == synced_pending_count_ && autoplay_n == synced_autoplay_count_ &&
        autoplay_seed == synced_autoplay_seed_ &&
        autoplay_collapsed == synced_autoplay_collapsed_)
        return;
    synced_ = true;
    synced_revision_ = revision;
    synced_count_ = n;
    synced_pending_count_ = pending_n;
    synced_autoplay_count_ = autoplay_n;
    synced_autoplay_seed_ = autoplay_seed;
    synced_autoplay_collapsed_ = autoplay_collapsed;
    display_rows_.clear();
    queue_to_display_.assign(n, -1);
    if (autoplay_collapsed || selected_autoplay_ >= static_cast<int>(autoplay_n))
        selected_autoplay_ = -1;
    if (autoplay_collapsed || hover_autoplay_ >= static_cast<int>(autoplay_n))
        hover_autoplay_ = -1;
    if (n == 0 && pending_n == 0 && autoplay_n == 0) {
        first_row_ = 0;
        return;
    }

    struct Group {
        std::wstring key;
        std::wstring label;
        bool show = false;
        int start = 0;
        int count = 0;
    };
    std::vector<Group> groups;
    size_t header_groups = 0;
    for (int i = 0; i < static_cast<int>(n); ++i) {
        const Track* track = model.queue_track(static_cast<size_t>(i));
        if (!track)
            continue;
        // Queue group headers: only a local track with a real album tag
        // shows one (see queue_group_for_track in core/sections). YouTube,
        // radio and untagged tracks merge into headerless runs.
        const QueueGroup qgroup = queue_group_for_track(*track);
        const std::wstring key = qgroup.show ? qgroup.key : std::wstring(L"\x1fnone");
        if (groups.empty() || groups.back().key != key || groups.back().show != qgroup.show) {
            Group g;
            g.key = key;
            g.label = qgroup.label;
            g.show = qgroup.show;
            g.start = i;
            g.count = 1;
            if (g.show)
                ++header_groups;
            groups.push_back(std::move(g));
        } else {
            groups.back().count++;
        }
    }
    // Show section headers for album-like queues (saved albums) but not for a
    // mixed "all tracks by title" queue where nearly every track would start
    // a new section. Only header-eligible groups count toward the heuristic;
    // a queue with none (all YouTube/radio/untagged) shows no headers at all.
    const bool show_headers =
        header_groups == 1 ||
        (header_groups >= 2 && (header_groups * 2 <= n || header_groups <= 8));
    display_rows_.reserve(n + pending_n + autoplay_n + (show_headers ? groups.size() : 0) + 2);
    size_t next_group = 0;
    for (int i = 0; i < static_cast<int>(n); ++i) {
        while (next_group < groups.size() && groups[next_group].start == i) {
            if (show_headers && groups[next_group].show) {
                DisplayRow header;
                header.header = true;
                header.label = groups[next_group].label;
                display_rows_.push_back(std::move(header));
            }
            ++next_group;
        }
        DisplayRow row;
        row.queue_index = i;
        queue_to_display_[static_cast<size_t>(i)] = static_cast<int>(display_rows_.size());
        display_rows_.push_back(std::move(row));
    }
    if (pending_n > 0) {
        // Themes enqueued during radio, waiting for Next: listed after
        // the live queue so the enqueue is visibly accepted.
        DisplayRow pending_header;
        pending_header.header = true;
        pending_header.label = L"Up Next (starts with Next)";
        display_rows_.push_back(std::move(pending_header));
        for (size_t i = 0; i < pending_n; ++i) {
            DisplayRow row;
            row.pending_index = static_cast<int>(i);
            display_rows_.push_back(std::move(row));
        }
    }
    // Autoplay recommendations: their own section below the user's queue
    // (not the radio pending-theme "Up Next" list above). The toggle header
    // stays in the playlist even with no recommendations loaded or autoplay
    // switched off, so the control never disappears.
    DisplayRow autoplay_header;
    autoplay_header.header = true;
    autoplay_header.autoplay_header = true;
    autoplay_header.label = autoplay_seed;
    display_rows_.push_back(std::move(autoplay_header));
    if (!autoplay_collapsed)
        for (size_t i = 0; i < autoplay_n; ++i) {
            DisplayRow row;
            row.autoplay_index = static_cast<int>(i);
            display_rows_.push_back(std::move(row));
        }
    first_row_ = std::clamp(first_row_, 0, max_first_row(n));
}

void PlaylistSidebar::set_selected(int row, size_t count, bool ensure_visible)
{
    const int n = static_cast<int>(count);
    if (n <= 0 || row < 0) {
        selected_ = -1;
        return;
    }
    selected_ = std::clamp(row, 0, n - 1);
    selected_autoplay_ = -1; // one selection across both zones
    if (ensure_visible)
        scroll_to_show(selected_, count);
}

void PlaylistSidebar::set_selected_autoplay(int index)
{
    selected_autoplay_ = index;
    if (index >= 0)
        selected_ = -1; // one selection across both zones
}

void PlaylistSidebar::set_hover(int row)
{
    hover_ = row;
}

void PlaylistSidebar::set_scroll_row(int row, size_t count)
{
    first_row_ = std::clamp(row, 0, max_first_row(count));
}

void PlaylistSidebar::reveal_autoplay(size_t count, int current_queue_row)
{
    if (display_rows_.empty())
        return;
    int header = -1;
    int first_rec = -1;
    for (int i = 0; i < static_cast<int>(display_rows_.size()); ++i) {
        const DisplayRow& dr = display_rows_[static_cast<size_t>(i)];
        if (dr.autoplay_header) {
            header = i;
        } else if (header >= 0 && dr.autoplay_index >= 0) {
            first_rec = i;
            break;
        }
    }
    if (header < 0 || first_rec < 0)
        return;
    if (row_fully_visible(first_rec))
        return; // recommended row already visible: do not scroll
    const int current_disp =
        current_queue_row >= 0 ? display_index_for_queue(current_queue_row) : -1;
    if (current_disp >= 0 && current_disp < first_rec) {
        const RECT rows = rows_rect();
        const int view_h = rows.bottom - rows.top;
        int span = 0;
        for (int d = current_disp; d <= first_rec; ++d)
            span += row_height_at(d);
        if (span <= view_h) {
            set_scroll_row(current_disp, count); // current visible at top, recommended below
            return;
        }
    }
    set_scroll_row(header, count); // long queue: go to recommended header
}

void PlaylistSidebar::scroll_rows(int delta, size_t count)
{
    set_scroll_row(first_row_ + delta, count);
}

void PlaylistSidebar::scroll_to_show(int row, size_t count)
{
    const int display_row = display_index_for_queue(row);
    const RECT rows = rows_rect();
    const int view_h = rows.bottom - rows.top;
    if (view_h <= 0 || row_h_ <= 0)
        return;
    if (row_fully_visible(display_row))
        return;
    const int top = row_top_at(display_row);
    if (top < rows.top) {
        set_scroll_row(display_row, count);
        return;
    }
    const int h = row_height_at(display_row);
    int first = display_row;
    int sum = h;
    while (first > 0 && sum + row_height_at(first - 1) <= view_h) {
        sum += row_height_at(first - 1);
        --first;
    }
    set_scroll_row(first, count);
}

void PlaylistSidebar::reveal_queue_row(int queue_row, size_t count)
{
    if (queue_row < 0 || static_cast<size_t>(queue_row) >= count)
        return;
    const int display_row = display_index_for_queue(queue_row);
    int anchor = display_row;
    if (!display_rows_.empty() && display_row > 0 &&
        display_row < static_cast<int>(display_rows_.size()) &&
        display_rows_[static_cast<size_t>(display_row - 1)].header) {
        anchor = display_row - 1; // keep the album/folder section header in view
    }
    const RECT rows = rows_rect();
    if (rows.bottom <= rows.top) {
        first_row_ = 0;
        return;
    }
    if (row_fully_visible(display_row) && row_fully_visible(anchor))
        return;
    const int top = row_top_at(display_row);
    if (top < rows.top) {
        set_scroll_row(anchor, count);
        return;
    }
    const int view_h = rows.bottom - rows.top;
    const int h = row_height_at(display_row);
    int first = display_row;
    int sum = h;
    while (first > 0 && sum + row_height_at(first - 1) <= view_h) {
        sum += row_height_at(first - 1);
        --first;
    }
    set_scroll_row(std::min(first, anchor), count);
}

void PlaylistSidebar::clamp(size_t count, bool reset_scroll)
{
    const int n = static_cast<int>(count);
    if (reset_scroll)
        first_row_ = 0;
    first_row_ = std::clamp(first_row_, 0, max_first_row(count));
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
