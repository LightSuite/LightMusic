#pragma once

#include <cstdint>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct IDWriteBitmapRenderTarget;

struct UiFont {
    std::wstring face;
    float pixel_size = 0.0f;
    int weight = 400;
};

bool text_init();
void text_shutdown();
// Drops the global text layout/glyph/measure/trim caches and this thread's
// scratch render target. Called when the window is hidden/minimized so a
// long-running background session does not keep old glyph buffers alive;
// the next paint rebuilds only what is visible.
void text_release_caches();

// Builds a DPI-scaled DirectWrite font descriptor, falling back to Segoe UI
// when the preferred variable family is unavailable (Windows 10).
UiFont make_ui_font(int logical_px, int weight, const wchar_t* preferred_face, int dpi);

// Icon font: Segoe Fluent Icons (Windows 11), then Segoe MDL2 Assets (Windows 10).
UiFont make_icon_font(int logical_px, int dpi);

IDWriteBitmapRenderTarget* text_create_render_target(HDC reference_dc, int width, int height);
void text_release_render_target(IDWriteBitmapRenderTarget* target);
// Releases the calling thread's small lazy DirectWrite glyph-capture target.
void text_release_thread_target();

// Draws a single-line string. DT_END_ELLIPSIS trims long text with an ellipsis;
// DT_LEFT / DT_CENTER / DT_RIGHT pick horizontal alignment, vertical is centered.
// canvas_pixels/canvas_stride expose the canvas DIB so the seed/copy-back can
// use direct memory copies instead of two GDI BitBlt calls per text cell.
// The DirectWrite capture target is a small per-thread scratch surface sized to
// the glyph box, not a full-window bitmap.
void text_draw(HDC canvas_dc, int canvas_width, int canvas_height, uint32_t* canvas_pixels,
               int canvas_stride, const UiFont& font, const std::wstring& value, const RECT& rect,
               UINT format, COLORREF color, const RECT* clip = nullptr);
SIZE text_measure(const UiFont& font, const std::wstring& value);

// Rasterization diagnostics (render test harness only): counts text draw calls
// that reached the glyph pipeline so a render mode can fail loudly when text
// silently stops rasterizing (missing factory/target, empty glyph coverage or
// .notdef glyph runs). Disabled in production: only text_stats_reset enables
// the counters, and the app never calls it.
struct TextDrawStats {
    unsigned long long draws = 0;          // text cells composited
    unsigned long long glyph_pixels = 0;   // covered glyph pixels composited
    unsigned long long zero_ink_draws = 0; // visible text drawn with no coverage
    unsigned long long missing_glyph_draws = 0; // draws containing .notdef glyphs
    unsigned long long rejected_draws = 0; // draws dropped before rasterizing
};
void text_stats_reset();
TextDrawStats text_stats();
