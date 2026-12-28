#pragma once

#include "gfx.h"
#include "theme.h"

namespace scrollbar {
inline constexpr int kGutterLogical = 12, kThumbWidthLogical = 4, kThumbInsetLogical = 4, kMinThumbLogical = 28;
struct Layout { RECT view{}; int gutter_px = 0, thumb_width_px = 0, thumb_inset_px = 0, min_thumb_px = 0; };
struct Metrics { int total = 0, visible = 0, first = 0, max_first = 0; };
Layout make_layout(int dpi, const RECT& view, int gutter_logical = kGutterLogical, int thumb_inset_logical = kThumbInsetLogical);
Metrics row_metrics(int total_rows, int visible_rows, int first_row);
Metrics pixel_metrics(int content_px, int view_px, int first, int max_first);
bool need_scrollbar(const Metrics& metrics);
RECT thumb_rect(const Layout& layout, const Metrics& metrics);
enum class Hit { None, Thumb, Track };
Hit hit_test(const Layout& layout, const Metrics& metrics, POINT pt, int* grab_offset = nullptr);
int scroll_from_thumb_top(const Layout& layout, const Metrics& metrics, int thumb_top);
void paint(Canvas& canvas, const Theme& theme, const Layout& layout, const Metrics& metrics, bool hot, bool dragging);
} // namespace scrollbar
