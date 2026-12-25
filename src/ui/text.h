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

// Builds a DPI-scaled DirectWrite font descriptor, falling back to Segoe UI
// when the preferred variable family is unavailable (Windows 10).
UiFont make_ui_font(int logical_px, int weight, const wchar_t* preferred_face, int dpi);

// Icon font: Segoe Fluent Icons (Windows 11), then Segoe MDL2 Assets (Windows 10).
UiFont make_icon_font(int logical_px, int dpi);

IDWriteBitmapRenderTarget* text_create_render_target(HDC reference_dc, int width, int height);
void text_release_render_target(IDWriteBitmapRenderTarget* target);

// Draws a single-line string. DT_END_ELLIPSIS trims long text with an ellipsis;
// DT_LEFT / DT_CENTER / DT_RIGHT pick horizontal alignment, vertical is centered.
// canvas_pixels/canvas_stride expose the canvas DIB so the seed/copy-back can
// use direct memory copies instead of two GDI BitBlt calls per text cell.
void text_draw(IDWriteBitmapRenderTarget* target, HDC canvas_dc, int canvas_width,
               int canvas_height, uint32_t* canvas_pixels, int canvas_stride,
               const UiFont& font, const std::wstring& value, const RECT& rect, UINT format,
               COLORREF color);
SIZE text_measure(const UiFont& font, const std::wstring& value);
