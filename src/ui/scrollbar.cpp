#include "scrollbar.h"

#include <algorithm>
#include <cmath>

namespace scrollbar {

Layout make_layout(int dpi, const RECT& view, int gutter_logical, int thumb_inset_logical)
{
    const int d = dpi > 0 ? dpi : 96;
    Layout layout;
    layout.view = view;
    layout.gutter_px = MulDiv(gutter_logical, d, 96);
    layout.thumb_width_px = std::max(1, MulDiv(kThumbWidthLogical, d, 96));
    layout.thumb_inset_px = MulDiv(thumb_inset_logical, d, 96);
    layout.min_thumb_px = MulDiv(kMinThumbLogical, d, 96);
    return layout;
}

namespace {
Metrics make_metrics(int total, int visible, int first, int max_first)
{
    Metrics metrics;
    metrics.total = total;
    metrics.visible = visible;
    metrics.first = first;
    metrics.max_first = std::max(0, max_first);
    return metrics;
}
} // namespace

Metrics row_metrics(int total_rows, int visible_rows, int first_row)
{
    return make_metrics(total_rows, visible_rows, first_row, total_rows - visible_rows);
}

Metrics pixel_metrics(int content_px, int view_px, int first, int max_first)
{
    return make_metrics(content_px, view_px, first, max_first);
}

bool need_scrollbar(const Metrics& metrics)
{
    return metrics.total > metrics.visible;
}

RECT thumb_rect(const Layout& layout, const Metrics& metrics)
{
    const RECT view = layout.view;
    const int view_h = std::max<int>(0, view.bottom - view.top);
    const int total = std::max(1, metrics.total);
    const int vis = std::max(0, metrics.visible);
    int thumb_h = std::max(layout.min_thumb_px,
                           static_cast<int>(static_cast<long long>(view_h) *
                                            std::min(vis, total) / total));
    thumb_h = std::min(thumb_h, view_h);
    const int max_first = std::max(0, metrics.max_first);
    int top = view.top;
    if (max_first > 0 && view_h > thumb_h) {
        const int first = std::clamp(metrics.first, 0, max_first);
        top += static_cast<int>(static_cast<long long>(view_h - thumb_h) * first / max_first);
    }
    const int right = view.right - layout.thumb_inset_px;
    return RECT{ right - layout.thumb_width_px, top, right, top + thumb_h };
}

Hit hit_test(const Layout& layout, const Metrics& metrics, POINT pt, int* grab_offset)
{
    if (grab_offset)
        *grab_offset = 0;
    if (!need_scrollbar(metrics))
        return Hit::None;
    if (pt.x < layout.view.right - layout.gutter_px || pt.x >= layout.view.right)
        return Hit::None;
    if (pt.y < layout.view.top || pt.y >= layout.view.bottom)
        return Hit::None;
    const RECT thumb = thumb_rect(layout, metrics);
    if (pt.y >= thumb.top && pt.y < thumb.bottom) {
        if (grab_offset)
            *grab_offset = pt.y - thumb.top;
        return Hit::Thumb;
    }
    return Hit::Track;
}

int scroll_from_thumb_top(const Layout& layout, const Metrics& metrics, int thumb_top)
{
    const RECT thumb = thumb_rect(layout, metrics);
    const int travel = (layout.view.bottom - layout.view.top) - (thumb.bottom - thumb.top);
    const int max_first = std::max(0, metrics.max_first);
    if (travel <= 0 || max_first <= 0)
        return 0;
    const double frac =
        std::clamp(static_cast<double>(thumb_top - layout.view.top) / travel, 0.0, 1.0);
    return static_cast<int>(std::lround(frac * max_first));
}

void paint(Canvas& canvas, const Theme& theme, const Layout& layout, const Metrics& metrics,
           bool hot, bool dragging)
{
    if (!need_scrollbar(metrics))
        return;
    const RECT thumb = thumb_rect(layout, metrics);
    COLORREF color = theme.track;
    if (dragging)
        color = theme.accent;
    else if (hot)
        color = blend_color(theme.track, theme.text, 0.35);
    canvas.round_fill(thumb.left, thumb.top, thumb.right, thumb.bottom, canvas.s(2), color);
}

} // namespace scrollbar
