#pragma once

#include <cstdint>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "text.h"

// Off-screen 32-bit DIB surface with direct pixel access for anti-aliased rounded shapes and DirectWrite text.
class Canvas {
public:
    Canvas() = default;
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;
    bool begin(HDC target, int width, int height, COLORREF background, int dpi, int origin_x = 0, int origin_y = 0, bool full_surface = false);
    void end(int x, int y);
    void discard();
    static void release_thread_cache();
    int s(int logical) const { return MulDiv(logical, dpi_, 96); }
    int dpi() const { return dpi_; }
    int width() const { return w_; }
    int height() const { return h_; }
    int origin_x() const { return ox_; }
    int origin_y() const { return oy_; }
    void set_clip_rect(const RECT& r) { clip_ = r; has_clip_ = true; }
    void clear_clip_rect() { has_clip_ = false; }
    HDC dc() const { return dc_; }
    void sync_gdi() { GdiFlush(); }
    void blend_premultiplied(const uint32_t* src, int src_stride, int src_w, int src_h, int l, int t, int r, int b, int radius);
    void fill_rect(int l, int t, int r, int b, COLORREF color);
    void round_fill(int l, int t, int r, int b, int radius, COLORREF color);
    void boxed(int l, int t, int r, int b, int radius, COLORREF fill, COLORREF edge);
    void fill_circle(int cx, int cy, int radius, COLORREF color);
    void ring(int l, int t, int r, int b, int radius, int thickness, COLORREF edge, COLORREF fill);
    void text(const UiFont& font, const std::wstring& value, RECT rect, UINT format, COLORREF color);
    SIZE text_size(const UiFont& font, const std::wstring& value);
private:
    void cleanup();
    HDC target_ = nullptr, dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_bitmap_ = nullptr;
    uint32_t* pixels_ = nullptr;
    IDWriteBitmapRenderTarget* text_target_ = nullptr;
    int w_ = 0, h_ = 0, stride_ = 0, ox_ = 0, oy_ = 0;
    RECT clip_{};
    bool has_clip_ = false;
    int dpi_ = 96;
    bool using_cache_ = false, owns_surface_ = false;
};
// Inclusive top-left / exclusive bottom-right hit test.
inline bool point_in(const RECT& r, POINT pt) { return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom; }
inline bool key_down(int vk) { return (GetKeyState(vk) & 0x8000) != 0; }
