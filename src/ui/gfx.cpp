#include "gfx.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace {
int circle_cover(int ox, int oy, double r2) {
    int cover = 0;
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
        const double dx = ox + (i + 0.5) / 4.0, dy = oy + (j + 0.5) / 4.0;
        if (dx * dx + dy * dy <= r2) ++cover;
    }
    return cover;
}
// Per-radius corner coverage LUT (0..16 per pixel, indexed from the corner center in [-r, r)^2).
const std::vector<uint8_t>* corner_cover_lut(int radius) {
    if (radius <= 0 || radius > 64) return nullptr;
    thread_local std::unordered_map<int, std::vector<uint8_t>> cache;
    auto it = cache.find(radius);
    if (it != cache.end()) return &it->second;
    const int n = 2 * radius;
    const double r2 = static_cast<double>(radius) * static_cast<double>(radius);
    std::vector<uint8_t> lut(static_cast<size_t>(n) * static_cast<size_t>(n), 0);
    for (int oy = -radius; oy < radius; ++oy) for (int ox = -radius; ox < radius; ++ox)
        lut[static_cast<size_t>(oy + radius) * n + (ox + radius)] = static_cast<uint8_t>(circle_cover(ox, oy, r2));
    return &cache.emplace(radius, std::move(lut)).first->second;
}
inline int corner_cover(const std::vector<uint8_t>* lut, int radius, int ox, int oy) {
    if (lut && ox >= -radius && ox < radius && oy >= -radius && oy < radius) return (*lut)[static_cast<size_t>(oy + radius) * (2 * radius) + (ox + radius)];
    return circle_cover(ox, oy, static_cast<double>(radius) * static_cast<double>(radius));
}
inline uint32_t pixel_value(COLORREF color) {
    return (static_cast<uint32_t>(GetRValue(color)) << 16) | (static_cast<uint32_t>(GetGValue(color)) << 8) | static_cast<uint32_t>(GetBValue(color));
}
struct ClipBox { int l, t, r, b; };
inline ClipBox clip_box(bool has_clip, const RECT& clip, int ox, int oy, int w, int h) {
    if (!has_clip) return ClipBox{ 0, 0, w, h };
    return ClipBox{ std::clamp<int>(static_cast<int>(clip.left) - ox, 0, w), std::clamp<int>(static_cast<int>(clip.top) - oy, 0, h),
                    std::clamp<int>(static_cast<int>(clip.right) - ox, 0, w), std::clamp<int>(static_cast<int>(clip.bottom) - oy, 0, h) };
}
void release_gdi(HDC& dc, HBITMAP& bitmap, HGDIOBJ& old_bitmap, uint32_t*& pixels, IDWriteBitmapRenderTarget*& target) {
    if (target) { text_release_render_target(target); target = nullptr; }
    if (dc) { if (old_bitmap) SelectObject(dc, old_bitmap); if (bitmap) DeleteObject(bitmap); DeleteDC(dc); }
    dc = nullptr; bitmap = nullptr; old_bitmap = nullptr; pixels = nullptr;
}
// Owns one GDI DIB surface and its DirectWrite render target; cached per thread across begin/end.
struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old_bitmap = nullptr;
    uint32_t* pixels = nullptr;
    IDWriteBitmapRenderTarget* target = nullptr;
    int width = 0, height = 0;
    void release() { release_gdi(dc, bitmap, old_bitmap, pixels, target); width = 0; height = 0; }
    bool create(HDC reference, int w, int h) {
        release();
        HDC new_dc = CreateCompatibleDC(reference);
        if (!new_dc) return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); info.bmiHeader.biWidth = w; info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP new_bitmap = CreateDIBSection(reference, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!new_bitmap) { DeleteDC(new_dc); return false; }
        dc = new_dc; bitmap = new_bitmap; pixels = static_cast<uint32_t*>(bits); old_bitmap = SelectObject(dc, bitmap);
        target = text_create_render_target(dc, w, h); width = w; height = h;
        return true;
    }
    bool prepare(HDC reference, int w, int h, bool allow_shrink = false) {
        // Grow-only surface; a whole-client repaint recreates when retained area exceeds ~1.5x requested.
        if (dc && allow_shrink) {
            const int64_t have = static_cast<int64_t>(std::max(w, width)) * std::max(h, height), want = static_cast<int64_t>(w) * h;
            if (have * 2 > want * 3) return create(reference, w, h);
        }
        if (dc && width >= w && height >= h) { if (!target && pixels) target = text_create_render_target(dc, width, height); return true; }
        return create(reference, std::max(w, width), std::max(h, height));
    }
};
struct ThreadSurfaceCache { Surface surface; bool in_use = false; ~ThreadSurfaceCache() { surface.release(); } };
ThreadSurfaceCache& thread_cache() { thread_local ThreadSurfaceCache cache; return cache; }
} // namespace

Canvas::~Canvas() { cleanup(); }
void Canvas::release_thread_cache() { ThreadSurfaceCache& cache = thread_cache(); if (!cache.in_use) cache.surface.release(); }
void Canvas::cleanup() {
    if (using_cache_) { thread_cache().in_use = false; using_cache_ = false; }
    if (owns_surface_) { release_gdi(dc_, bitmap_, old_bitmap_, pixels_, text_target_); owns_surface_ = false; }
    target_ = dc_ = nullptr; bitmap_ = nullptr; old_bitmap_ = nullptr; pixels_ = nullptr; text_target_ = nullptr;
    w_ = h_ = stride_ = ox_ = oy_ = 0;
}
bool Canvas::begin(HDC target, int width, int height, COLORREF background, int dpi, int origin_x, int origin_y, bool full_surface) {
    if (width <= 0 || height <= 0) return false;
    cleanup();
    target_ = target; w_ = width; h_ = height; ox_ = origin_x; oy_ = origin_y; dpi_ = dpi > 0 ? dpi : 96;
    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use) {
        cache.in_use = true; using_cache_ = true;
        if (!cache.surface.prepare(target, width, height, full_surface)) { cleanup(); return false; }
        dc_ = cache.surface.dc; bitmap_ = cache.surface.bitmap; old_bitmap_ = cache.surface.old_bitmap;
        pixels_ = cache.surface.pixels; text_target_ = cache.surface.target; stride_ = cache.surface.width;
    } else {
        // Nested begin on the same thread: keep a private surface so the outer cached one is not overwritten.
        Surface surface;
        if (!surface.prepare(target, width, height)) { cleanup(); return false; }
        dc_ = surface.dc; bitmap_ = surface.bitmap; old_bitmap_ = surface.old_bitmap; pixels_ = surface.pixels; text_target_ = surface.target; stride_ = surface.width;
        surface.dc = nullptr; surface.bitmap = nullptr; surface.old_bitmap = nullptr; surface.pixels = nullptr; surface.target = nullptr; owns_surface_ = true;
    }
    const uint32_t value = pixel_value(background);
    for (int y = 0; y < height; ++y) std::fill_n(pixels_ + static_cast<size_t>(y) * stride_, static_cast<size_t>(width), value);
    return true;
}
void Canvas::end(int x, int y) {
    if (!dc_) { cleanup(); return; }
    GdiFlush(); BitBlt(target_, x, y, w_, h_, dc_, 0, 0, SRCCOPY); GdiFlush(); // flush before the cached surface is reused
    cleanup();
}
void Canvas::discard() { cleanup(); }
void Canvas::fill_rect(int l, int t, int r, int b, COLORREF color) {
    l -= ox_; t -= oy_; r -= ox_; b -= oy_;
    const ClipBox q = clip_box(has_clip_, clip_, ox_, oy_, w_, h_);
    l = std::max(l, q.l); t = std::max(t, q.t); r = std::min(r, q.r); b = std::min(b, q.b);
    if (r <= l || b <= t || !pixels_) return;
    const uint32_t value = pixel_value(color);
    for (int y = t; y < b; ++y) std::fill_n(pixels_ + static_cast<size_t>(y) * stride_ + l, static_cast<size_t>(r - l), value);
}
void Canvas::round_fill(int l, int t, int r, int b, int radius, COLORREF color) {
    l -= ox_; t -= oy_; r -= ox_; b -= oy_;
    if (r <= l || b <= t || !pixels_) return;
    if (radius < 0) radius = 0;
    radius = std::min(radius, std::min((r - l) / 2, (b - t) / 2));
    if (radius == 0) { fill_rect(l + ox_, t + oy_, r + ox_, b + oy_, color); return; } // pass absolute coords back
    const int cr = GetRValue(color), cg = GetGValue(color), cb = GetBValue(color);
    const ClipBox q = clip_box(has_clip_, clip_, ox_, oy_, w_, h_);
    const int y0 = std::max(t, q.t), y1 = std::min(b, q.b), x0 = std::max(l, q.l), x1 = std::min(r, q.r);
    if (x1 <= x0 || y1 <= y0) return; // guard span underflow (old per-pixel loop did zero iterations)
    const uint32_t value = (static_cast<uint32_t>(cr) << 16) | (static_cast<uint32_t>(cg) << 8) | cb;
    const std::vector<uint8_t>* lut = corner_cover_lut(radius);
    const int left_cx = l + radius, right_cx = r - radius, top_cy = t + radius, bottom_cy = b - radius;
    auto corner_pixel = [&](uint32_t* row, int x, int y, int cx, int cy) {
        const int cover = corner_cover(lut, radius, x - cx, y - cy);
        uint32_t& px = row[x];
        if (cover == 16) { px = value; return; }
        if (cover == 0) return;
        const uint32_t old = px;
        const int nr = (cr * cover + static_cast<int>((old >> 16) & 255) * (16 - cover)) / 16, ng = (cg * cover + static_cast<int>((old >> 8) & 255) * (16 - cover)) / 16, nb = (cb * cover + static_cast<int>(old & 255) * (16 - cover)) / 16;
        px = (static_cast<uint32_t>(nr) << 16) | (static_cast<uint32_t>(ng) << 8) | static_cast<uint32_t>(nb);
    };
    for (int y = y0; y < y1; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * stride_;
        const bool top = y < top_cy, bottom = y >= bottom_cy;
        if (!top && !bottom) { std::fill_n(row + x0, static_cast<size_t>(x1 - x0), value); continue; }
        const int cy = top ? top_cy : bottom_cy, mid_l = std::max(x0, left_cx), mid_r = std::min(x1, right_cx);
        if (mid_r > mid_l) std::fill_n(row + mid_l, static_cast<size_t>(mid_r - mid_l), value);
        for (int x = x0; x < std::min(x1, left_cx); ++x) corner_pixel(row, x, y, left_cx, cy);
        for (int x = std::max(x0, right_cx); x < x1; ++x) corner_pixel(row, x, y, right_cx, cy);
    }
}
void Canvas::boxed(int l, int t, int r, int b, int radius, COLORREF fill, COLORREF edge) { ring(l, t, r, b, radius, 1, edge, fill); }
void Canvas::fill_circle(int cx, int cy, int radius, COLORREF color) { if (radius > 0) round_fill(cx - radius, cy - radius, cx + radius, cy + radius, radius, color); }
void Canvas::ring(int l, int t, int r, int b, int radius, int thickness, COLORREF edge, COLORREF fill) {
    if (r <= l || b <= t) return;
    if (thickness < 1) thickness = 1;
    round_fill(l, t, r, b, radius, edge);
    round_fill(l + thickness, t + thickness, r - thickness, b - thickness, radius > thickness ? radius - thickness : 0, fill);
}
void Canvas::blend_premultiplied(const uint32_t* src, int src_stride, int src_w, int src_h, int l, int t, int r, int b, int radius) {
    if (!src || !pixels_ || src_w <= 0 || src_h <= 0 || r <= l || b <= t) return;
    l -= ox_; t -= oy_; r -= ox_; b -= oy_;
    const ClipBox q = clip_box(has_clip_, clip_, ox_, oy_, w_, h_);
    const int x0 = std::max(l, q.l), y0 = std::max(t, q.t), x1 = std::min(r, q.r), y1 = std::min(b, q.b);
    if (x1 <= x0 || y1 <= y0) return;
    if (radius < 0) radius = 0;
    radius = std::min(radius, std::min((r - l) / 2, (b - t) / 2));
    const int dw = r - l, dh = b - t;
    const std::vector<uint8_t>* lut = corner_cover_lut(radius);
    for (int y = y0; y < y1; ++y) {
        const uint32_t* srow = src + static_cast<std::ptrdiff_t>(std::min(src_h - 1, (y - t) * src_h / dh)) * src_stride;
        uint32_t* drow = pixels_ + static_cast<size_t>(y) * stride_;
        const bool corner_y = radius > 0 && (y < t + radius || y >= b - radius);
        const int cy = y < t + radius ? t + radius : b - radius;
        for (int x = x0; x < x1; ++x) {
            int cover = 16;
            if (corner_y && (x < l + radius || x >= r - radius)) {
                const int cx = x < l + radius ? l + radius : r - radius;
                cover = corner_cover(lut, radius, x - cx, y - cy);
                if (cover == 0) continue;
            }
            uint32_t s = srow[std::min(src_w - 1, (x - l) * src_w / dw)];
            int sa = static_cast<int>(s >> 24);
            if (cover < 16) {
                sa = sa * cover / 16;
                if (sa == 0) continue;
                s = (static_cast<uint32_t>(sa) << 24) | (static_cast<uint32_t>(static_cast<int>((s >> 16) & 255) * cover / 16) << 16) |
                    (static_cast<uint32_t>(static_cast<int>((s >> 8) & 255) * cover / 16) << 8) | static_cast<uint32_t>(static_cast<int>(s & 255) * cover / 16);
            }
            uint32_t& d = drow[x];
            if (sa == 255) { d = s; continue; }
            if (sa == 0) continue;
            const int inv = 255 - sa, dr = (static_cast<int>((d >> 16) & 255) * inv) / 255, dg = (static_cast<int>((d >> 8) & 255) * inv) / 255, db = (static_cast<int>(d & 255) * inv) / 255;
            const int da = sa + (static_cast<int>(d >> 24) * inv) / 255, out_r = static_cast<int>((s >> 16) & 255) + dr, out_g = static_cast<int>((s >> 8) & 255) + dg, out_b = static_cast<int>(s & 255) + db;
            d = (static_cast<uint32_t>(da) << 24) | (static_cast<uint32_t>(std::min(out_r, 255)) << 16) | (static_cast<uint32_t>(std::min(out_g, 255)) << 8) | static_cast<uint32_t>(std::min(out_b, 255));
        }
    }
}
void Canvas::text(const UiFont& font, const std::wstring& value, RECT rect, UINT format, COLORREF color) {
    if (!dc_ || !pixels_ || !text_target_) return;
    RECT clip_local{};
    const RECT* clip_ptr = nullptr;
    if (has_clip_) {
        const RECT visible{ std::max<int>(rect.left, clip_.left), std::max<int>(rect.top, clip_.top), std::min<int>(rect.right, clip_.right), std::min<int>(rect.bottom, clip_.bottom) };
        if (visible.right <= visible.left || visible.bottom <= visible.top) return;
        clip_local = RECT{ static_cast<int>(clip_.left) - ox_, static_cast<int>(clip_.top) - oy_, static_cast<int>(clip_.right) - ox_, static_cast<int>(clip_.bottom) - oy_ };
        clip_ptr = &clip_local;
    }
    if (rect.right <= ox_ || rect.left >= ox_ + w_ || rect.bottom <= oy_ || rect.top >= oy_ + h_) return;
    rect.left -= ox_; rect.top -= oy_; rect.right -= ox_; rect.bottom -= oy_;
    text_draw(text_target_, dc_, w_, h_, pixels_, stride_, font, value, rect, format | DT_VCENTER | DT_SINGLELINE, color, clip_ptr);
}
SIZE Canvas::text_size(const UiFont& font, const std::wstring& value) { return text_measure(font, value); }
