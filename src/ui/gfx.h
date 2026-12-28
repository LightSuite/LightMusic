#pragma once

#include <cstdint>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "text.h"

// Off-screen 32-bit DIB surface with direct pixel access for anti-aliased
// rounded shapes and DirectWrite text. All drawing calls take pixel coordinates.
class Canvas {
public:
    Canvas() = default;
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    // width/height describe the off-screen surface; origin_x/origin_y let a
    // small surface cover a dirty sub-rect of the client while all draw calls
    // keep using absolute client coordinates (they are clipped to the surface).
    // full_surface marks a whole-client repaint: only then may the cached
    // surface shrink, so small dirty-rect repaints (equalizer row strips)
    // reuse the full-size DIB instead of recreating it on every tick.
    bool begin(HDC target, int width, int height, COLORREF background, int dpi,
               int origin_x = 0, int origin_y = 0, bool full_surface = false);
    void end(int x, int y);
    void discard();

    // Releases the calling thread's cached off-screen surface. Call before
    // DirectWrite shutdown (text_shutdown does this) so no render target
    // outlives the factory.
    static void release_thread_cache();

    int s(int logical) const { return MulDiv(logical, dpi_, 96); }
    int dpi() const { return dpi_; }
    int width() const { return w_; }
    int height() const { return h_; }
    int origin_x() const { return ox_; }
    int origin_y() const { return oy_; }
    // Optional scissor rectangle in absolute client coordinates (pixel
    // primitives, image blends and text are clipped to it).
    void set_clip_rect(const RECT& r) { clip_ = r; has_clip_ = true; }
    void clear_clip_rect() { has_clip_ = false; }
    HDC dc() const { return dc_; }
    void sync_gdi() { GdiFlush(); }

    // Alpha-blends a premultiplied 32bpp BGRA source (nearest-neighbor when
    // the destination size differs) into the surface with a rounded-corner
    // coverage mask. Pure pixel writes: no GDI DC/clip/flush overhead, which
    // matters for the per-row thumbnails repainted on every frame.
    void blend_premultiplied(const uint32_t* src, int src_stride, int src_w, int src_h, int l,
                             int t, int r, int b, int radius);

    void fill_rect(int l, int t, int r, int b, COLORREF color);
    void round_fill(int l, int t, int r, int b, int radius, COLORREF color);
    void boxed(int l, int t, int r, int b, int radius, COLORREF fill, COLORREF edge);
    void fill_circle(int cx, int cy, int radius, COLORREF color);
    // Rounded outline: outer rounded rect in edge, inner in fill.
    void ring(int l, int t, int r, int b, int radius, int thickness, COLORREF edge,
              COLORREF fill);

    void text(const UiFont& font, const std::wstring& value, RECT rect, UINT format,
              COLORREF color);
    SIZE text_size(const UiFont& font, const std::wstring& value);

private:
    void cleanup();

    HDC target_ = nullptr;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_bitmap_ = nullptr;
    uint32_t* pixels_ = nullptr;
    IDWriteBitmapRenderTarget* text_target_ = nullptr;
    int w_ = 0;
    int h_ = 0;
    int stride_ = 0;
    int ox_ = 0;
    int oy_ = 0;
    RECT clip_{};
    bool has_clip_ = false;
    int dpi_ = 96;
    bool using_cache_ = false;
    bool owns_surface_ = false;
};

// Inclusive top-left / exclusive bottom-right hit test shared by custom-drawn surfaces.
inline bool point_in(const RECT& r, POINT pt)
{
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

// True while the given virtual key (VK_*) is held down.
inline bool key_down(int vk)
{
    return (GetKeyState(vk) & 0x8000) != 0;
}
