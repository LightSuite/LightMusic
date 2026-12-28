#pragma once

#include <cstdint>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct IDWriteBitmapRenderTarget;
struct UiFont { std::wstring face; float pixel_size = 0.0f; int weight = 400; };
bool text_init();
void text_shutdown();
UiFont make_ui_font(int logical_px, int weight, const wchar_t* preferred_face, int dpi);
UiFont make_icon_font(int logical_px, int dpi);
IDWriteBitmapRenderTarget* text_create_render_target(HDC reference_dc, int width, int height);
void text_release_render_target(IDWriteBitmapRenderTarget* target);
void text_draw(IDWriteBitmapRenderTarget* target, HDC canvas_dc, int canvas_width, int canvas_height, uint32_t* canvas_pixels,
               int canvas_stride, const UiFont& font, const std::wstring& value, const RECT& rect, UINT format, COLORREF color, const RECT* clip = nullptr);
SIZE text_measure(const UiFont& font, const std::wstring& value);
struct TextDrawStats {
    unsigned long long draws = 0, glyph_pixels = 0, zero_ink_draws = 0, missing_glyph_draws = 0, rejected_draws = 0;
};
void text_stats_reset();
TextDrawStats text_stats();
