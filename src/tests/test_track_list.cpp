// Pure layout tests for the main Library table (TrackList): responsive column
// widths keep Title/Album/Path readable at the default window size, and the
// Liked anchor box never overlaps the previous column (same box+gap rounding
// at every zoom/DPI).
#include "test_util.h"

#include "core/settings.h"
#include "text.h"
#include "track_list.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

void run_track_list_tests()
{
    const bool text_ok = text_init();
    CHECK(text_ok);
    if (!text_ok)
        return;

    struct Variant {
        int dpi;
        int zoom;
    };
    const Variant variants[] = {
        { 96, 100 }, { 144, 100 }, { 96, 90 }, { 96, 110 }, { 144, 110 }, { 144, 90 },
    };
    for (const Variant& v : variants) {
        TrackList tl;
        tl.set_dpi(v.dpi);
        const UiFonts fonts = make_ui_fonts(v.dpi, v.zoom);
        tl.set_fonts(fonts);
        const double scale =
            static_cast<double>(v.dpi) * ui_font_scale_from_fonts(fonts, v.dpi) / 96.0;
        tl.set_visible_columns(kVisibleColumnsDefault);
        tl.set_column_widths({});
        const int pane_w = MulDiv(610, v.dpi, 96); // 1120 - 230 sidebar - 280 queue
        const int pane_h = MulDiv(560, v.dpi, 96);
        tl.set_bounds(RECT{ MulDiv(240, v.dpi, 96), MulDiv(140, v.dpi, 96),
                            MulDiv(240, v.dpi, 96) + pane_w,
                            MulDiv(140, v.dpi, 96) + pane_h });

        auto width_of = [&](int c) { return tl.column_rect(c).right - tl.column_rect(c).left; };
        auto logical_of = [&](int c) { return static_cast<double>(width_of(c)) / scale; };

        // Default 1120x720 Library: Title/Album/Path visible and readable.
        CHECK(tl.visible_columns() == kVisibleColumnsDefault);
        CHECK(width_of(COL_TITLE) > 0);
        CHECK(width_of(COL_ALBUM) > 0);
        CHECK(width_of(COL_PATH) > 0);
        CHECK(width_of(COL_DURATION) > 0);
        CHECK(width_of(COL_FORMAT) == 0);
        CHECK(width_of(COL_BITRATE) == 0);
        CHECK(width_of(COL_SIZE) == 0);
        CHECK(logical_of(COL_TITLE) >= 140.0);
        CHECK(logical_of(COL_ALBUM) >= 90.0);
        CHECK(logical_of(COL_PATH) >= 75.0);
        CHECK(logical_of(COL_TITLE) > logical_of(COL_ALBUM));

        // Liked anchor box: right edge 8px (scaled) left of Duration, never
        // inside the preceding column's rect.
        const int anchor = tl.column_rect(COL_DURATION).right > tl.column_rect(COL_DURATION).left
                               ? COL_DURATION
                               : COL_FORMAT;
        const RECT anchor_col = tl.column_rect(anchor);
        RECT prev{};
        for (int c = 0; c < anchor; ++c) {
            if (tl.column_rect(c).right > tl.column_rect(c).left)
                prev = tl.column_rect(c);
        }
        const RECT like = tl.like_button_rect(0);
        CHECK(like.right > like.left);
        CHECK(like.left >= prev.right);
        CHECK(like.right < anchor_col.left);
        const int gap = std::max(1, static_cast<int>(std::lround(8.0 * scale)));
        CHECK(anchor_col.left - like.right >= gap);

        // Wide window (maximized ~1400 logical pane): all default columns stay.
        TrackList wide;
        wide.set_dpi(v.dpi);
        wide.set_fonts(fonts);
        wide.set_visible_columns(kVisibleColumnsDefault);
        wide.set_column_widths({});
        const int wide_w = MulDiv(1400, v.dpi, 96);
        wide.set_bounds(RECT{ MulDiv(240, v.dpi, 96), MulDiv(140, v.dpi, 96),
                              MulDiv(240, v.dpi, 96) + wide_w,
                              MulDiv(140, v.dpi, 96) + pane_h });
        CHECK(wide.column_rect(COL_FORMAT).right > wide.column_rect(COL_FORMAT).left);
        CHECK(wide.column_rect(COL_BITRATE).right > wide.column_rect(COL_BITRATE).left);
        CHECK(wide.column_rect(COL_SIZE).right > wide.column_rect(COL_SIZE).left);
        CHECK(wide.column_rect(COL_PATH).right > wide.column_rect(COL_PATH).left);
    }

    text_shutdown();
}
