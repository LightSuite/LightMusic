#pragma once

#include "gfx.h"
#include "theme.h"

// Shared geometry and painter for the thin custom scrollbar used by the
// scrollable panes (track list, playlist sidebar, source sidebar). Callers keep
// their own row/scroll math and feed a Layout + Metrics to these helpers so
// thumb geometry, hit testing and theme states stay identical.
namespace scrollbar {

inline constexpr int kGutterLogical = 12;    // hit strip width from the right edge
inline constexpr int kThumbWidthLogical = 4; // painted thumb width
inline constexpr int kThumbInsetLogical = 8; // air between thumb and right edge
inline constexpr int kThumbEndInsetLogical = 6; // air above/below the thumb track
inline constexpr int kMinThumbLogical = 28;  // minimum thumb height

struct Layout {
    RECT view{};               // scroll viewport: top/bottom and right edge
    int gutter_px = 0;         // hit strip width from view.right
    int thumb_width_px = 0;    // painted thumb width
    int thumb_inset_px = 0;    // distance from view.right to the thumb's right edge
    int thumb_end_inset_px = 0; // air between view top/bottom and the thumb track
    int min_thumb_px = 0;      // minimum thumb height
};

struct Metrics {
    int total = 0;     // total content units (rows, or pixels for variable rows)
    int visible = 0;   // visible units in the same scale
    int first = 0;     // current first row / scroll offset
    int max_first = 0; // maximum first row
};

// Builds device-pixel geometry from a dpi and a viewport rect.
Layout make_layout(int dpi, const RECT& view, int gutter_logical = kGutterLogical,
                   int thumb_inset_logical = kThumbInsetLogical,
                   int thumb_end_inset_logical = kThumbEndInsetLogical);

// Fixed-height row metrics: total/visible rows and first row.
Metrics row_metrics(int total_rows, int visible_rows, int first_row);

// Pixel-extent metrics for variable-height lists (content height vs viewport).
Metrics pixel_metrics(int content_px, int view_px, int first, int max_first);

bool need_scrollbar(const Metrics& metrics);
RECT thumb_rect(const Layout& layout, const Metrics& metrics);

enum class Hit { None, Thumb, Track };

// Hit-test against the scrollbar strip (only active while a thumb is needed).
// grab_offset receives the pointer offset from the thumb top for Thumb hits.
Hit hit_test(const Layout& layout, const Metrics& metrics, POINT pt, int* grab_offset = nullptr);

// Row/index that corresponds to dragging the thumb top to thumb_top.
int scroll_from_thumb_top(const Layout& layout, const Metrics& metrics, int thumb_top);

// Paints the thumb when a scrollbar is needed, with idle/hot/drag states.
void paint(Canvas& canvas, const Theme& theme, const Layout& layout, const Metrics& metrics,
           bool hot, bool dragging);

} // namespace scrollbar
