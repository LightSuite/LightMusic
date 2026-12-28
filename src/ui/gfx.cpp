#include "gfx.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace {

/* Per-radius corner coverage LUT (0..16 per pixel, indexed by pixel offset
   from the corner center in [-radius, radius)^2). Rounded shapes are drawn
   for every row/button/chip on every repaint; supersampling each corner
   pixel with doubles per call was a measurable fraction of a full repaint.
   Radii above 64 (rare large circles) fall back to direct supersampling. */
const std::vector<uint8_t>* corner_cover_lut(int radius)
{
    if (radius <= 0 || radius > 64)
        return nullptr;
    thread_local std::unordered_map<int, std::vector<uint8_t>> cache;
    auto it = cache.find(radius);
    if (it != cache.end())
        return &it->second;
    const int n = 2 * radius;
    const double r2 = static_cast<double>(radius) * static_cast<double>(radius);
    std::vector<uint8_t> lut(static_cast<size_t>(n) * static_cast<size_t>(n), 0);
    for (int oy = -radius; oy < radius; ++oy) {
        for (int ox = -radius; ox < radius; ++ox) {
            int cover = 0;
            for (int i = 0; i < 4; ++i) {
                for (int j = 0; j < 4; ++j) {
                    const double dx = ox + (i + 0.5) / 4.0;
                    const double dy = oy + (j + 0.5) / 4.0;
                    if (dx * dx + dy * dy <= r2)
                        ++cover;
                }
            }
            lut[static_cast<size_t>(oy + radius) * static_cast<size_t>(n) +
                static_cast<size_t>(ox + radius)] = static_cast<uint8_t>(cover);
        }
    }
    auto inserted = cache.emplace(radius, std::move(lut));
    return &inserted.first->second;
}

inline int corner_cover(const std::vector<uint8_t>* lut, int radius, int ox, int oy)
{
    if (lut && ox >= -radius && ox < radius && oy >= -radius && oy < radius) {
        const int n = 2 * radius;
        return (*lut)[static_cast<size_t>(oy + radius) * static_cast<size_t>(n) +
                      static_cast<size_t>(ox + radius)];
    }
    const double r2 = static_cast<double>(radius) * static_cast<double>(radius);
    int cover = 0;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            const double dx = ox + (i + 0.5) / 4.0;
            const double dy = oy + (j + 0.5) / 4.0;
            if (dx * dx + dy * dy <= r2)
                ++cover;
        }
    }
    return cover;
}


inline uint32_t pixel_value(COLORREF color)
{
    return (static_cast<uint32_t>(GetRValue(color)) << 16) |
           (static_cast<uint32_t>(GetGValue(color)) << 8) |
           static_cast<uint32_t>(GetBValue(color));
}

void release_gdi(HDC& dc, HBITMAP& bitmap, HGDIOBJ& old_bitmap, uint32_t*& pixels,
                 IDWriteBitmapRenderTarget*& target)
{
    if (target) {
        text_release_render_target(target);
        target = nullptr;
    }
    if (dc) {
        if (old_bitmap)
            SelectObject(dc, old_bitmap);
        if (bitmap)
            DeleteObject(bitmap);
        DeleteDC(dc);
    }
    dc = nullptr;
    bitmap = nullptr;
    old_bitmap = nullptr;
    pixels = nullptr;
}

// Owns one GDI DIB surface and its DirectWrite render target. The thread-local
// cache keeps the common case alive across begin/end calls of the same size.
struct Surface {
    HDC dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old_bitmap = nullptr;
    uint32_t* pixels = nullptr;
    IDWriteBitmapRenderTarget* target = nullptr;
    int width = 0;
    int height = 0;

    void release()
    {
        release_gdi(dc, bitmap, old_bitmap, pixels, target);
        width = 0;
        height = 0;
    }

    bool create(HDC reference, int w, int h)
    {
        release();

        HDC new_dc = CreateCompatibleDC(reference);
        if (!new_dc)
            return false;

        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP new_bitmap = CreateDIBSection(reference, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!new_bitmap) {
            DeleteDC(new_dc);
            return false;
        }

        dc = new_dc;
        bitmap = new_bitmap;
        pixels = static_cast<uint32_t*>(bits);
        old_bitmap = SelectObject(dc, bitmap);
        target = text_create_render_target(dc, w, h);
        width = w;
        height = h;
        return true;
    }

    bool prepare(HDC reference, int w, int h, bool allow_shrink = false)
    {
        // Grow-only surface: small dirty-rect repaints reuse the existing DIB
        // and DirectWrite render target instead of recreating them each paint.
        // A whole-client repaint (allow_shrink) recreates the surface at the
        // requested size when the area the grow-only path would retain (the
        // per-dimension max) is more than ~1.5x the requested area, so a
        // maximized or cross-dimension surface is not retained after the
        // window shrinks or swaps aspect; the recreation also drops the
        // DirectWrite target's own DIB.
        if (dc && allow_shrink) {
            const int64_t have =
                static_cast<int64_t>(std::max(w, width)) * std::max(h, height);
            const int64_t want = static_cast<int64_t>(w) * h;
            if (have * 2 > want * 3)
                return create(reference, w, h);
        }
        if (dc && width >= w && height >= h) {
            if (!target && pixels)
                target = text_create_render_target(dc, width, height);
            return true;
        }
        return create(reference, std::max(w, width), std::max(h, height));
    }
};

struct ThreadSurfaceCache {
    Surface surface;
    bool in_use = false;

    ~ThreadSurfaceCache() { surface.release(); }
};

ThreadSurfaceCache& thread_cache()
{
    thread_local ThreadSurfaceCache cache;
    return cache;
}

} // namespace

Canvas::~Canvas()
{
    cleanup();
}

void Canvas::release_thread_cache()
{
    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use)
        cache.surface.release();
}

void Canvas::cleanup()
{
    if (using_cache_) {
        thread_cache().in_use = false;
        using_cache_ = false;
    }
    if (owns_surface_) {
        release_gdi(dc_, bitmap_, old_bitmap_, pixels_, text_target_);
        owns_surface_ = false;
    }
    target_ = nullptr;
    dc_ = nullptr;
    bitmap_ = nullptr;
    old_bitmap_ = nullptr;
    pixels_ = nullptr;
    text_target_ = nullptr;
    w_ = 0;
    h_ = 0;
    stride_ = 0;
    ox_ = 0;
    oy_ = 0;
}

bool Canvas::begin(HDC target, int width, int height, COLORREF background, int dpi,
                   int origin_x, int origin_y, bool full_surface)
{
    if (width <= 0 || height <= 0)
        return false;

    cleanup();
    target_ = target;
    w_ = width;
    h_ = height;
    ox_ = origin_x;
    oy_ = origin_y;
    dpi_ = dpi > 0 ? dpi : 96;

    ThreadSurfaceCache& cache = thread_cache();
    if (!cache.in_use) {
        cache.in_use = true;
        using_cache_ = true;
        if (!cache.surface.prepare(target, width, height, full_surface)) {
            cleanup();
            return false;
        }
        dc_ = cache.surface.dc;
        bitmap_ = cache.surface.bitmap;
        old_bitmap_ = cache.surface.old_bitmap;
        pixels_ = cache.surface.pixels;
        text_target_ = cache.surface.target;
        stride_ = cache.surface.width;
    } else {
        // Nested begin on the same thread: keep a private surface so the
        // outer Canvas's cached surface is not overwritten.
        Surface surface;
        if (!surface.prepare(target, width, height)) {
            cleanup();
            return false;
        }
        dc_ = surface.dc;
        bitmap_ = surface.bitmap;
        old_bitmap_ = surface.old_bitmap;
        pixels_ = surface.pixels;
        text_target_ = surface.target;
        stride_ = surface.width;
        surface.dc = nullptr;
        surface.bitmap = nullptr;
        surface.old_bitmap = nullptr;
        surface.pixels = nullptr;
        surface.target = nullptr;
        owns_surface_ = true;
    }

    const uint32_t value = pixel_value(background);
    for (int y = 0; y < height; ++y)
        std::fill_n(pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_),
                    static_cast<size_t>(width), value);
    return true;
}

void Canvas::end(int x, int y)
{
    if (!dc_) {
        cleanup();
        return;
    }
    GdiFlush();
    BitBlt(target_, x, y, w_, h_, dc_, 0, 0, SRCCOPY);
    // Flush before the cached surface is reused by a later begin().
    GdiFlush();
    cleanup();
}

void Canvas::discard()
{
    cleanup();
}

void Canvas::fill_rect(int l, int t, int r, int b, COLORREF color)
{
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    const int ql = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.left) - ox_, 0, w_) : 0;
    const int qt = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.top) - oy_, 0, h_) : 0;
    const int qr = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.right) - ox_, 0, w_) : w_;
    const int qb = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.bottom) - oy_, 0, h_) : h_;
    l = std::max(l, ql);
    t = std::max(t, qt);
    r = std::min(r, qr);
    b = std::min(b, qb);
    if (r <= l || b <= t || !pixels_)
        return;

    const uint32_t value = pixel_value(color);
    const size_t span = static_cast<size_t>(r - l);
    for (int y = t; y < b; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        std::fill_n(row + l, span, value);
    }
}

void Canvas::round_fill(int l, int t, int r, int b, int radius, COLORREF color)
{
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    if (r <= l || b <= t || !pixels_)
        return;
    if (radius < 0)
        radius = 0;
    radius = std::min(radius, std::min((r - l) / 2, (b - t) / 2));
    if (radius == 0) {
        // l/t/r/b are already origin-relative here; fill_rect subtracts the
        // origin again, so pass absolute coords to land in the local rect.
        fill_rect(l + ox_, t + oy_, r + ox_, b + oy_, color);
        return;
    }

    const int cr = GetRValue(color);
    const int cg = GetGValue(color);
    const int cb = GetBValue(color);

    const int ql = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.left) - ox_, 0, w_) : 0;
    const int qt = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.top) - oy_, 0, h_) : 0;
    const int qr = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.right) - ox_, 0, w_) : w_;
    const int qb = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.bottom) - oy_, 0, h_) : h_;
    const int y0 = std::max(t, qt);
    const int y1 = std::min(b, qb);
    const int x0 = std::max(l, ql);
    const int x1 = std::min(r, qr);
    // Rect entirely left/right of the canvas: spans below would underflow
    // to a huge size_t count (crash in the fill). The old per-pixel loop
    // simply executed zero iterations here; keep that behavior.
    if (x1 <= x0 || y1 <= y0)
        return;

    const uint32_t value = (static_cast<uint32_t>(cr) << 16) |
                           (static_cast<uint32_t>(cg) << 8) | static_cast<uint32_t>(cb);
    const std::vector<uint8_t>* lut = corner_cover_lut(radius);
    const int left_cx = l + radius;
    const int right_cx = r - radius;
    const int top_cy = t + radius;
    const int bottom_cy = b - radius;

    // Span-based fill: only the corner squares need per-pixel coverage math;
    // middle rows (and the middle span of corner rows) are solid fills. The
    // previous per-pixel loop with branches dominated full repaints.
    auto corner_pixel = [&](uint32_t* row, int x, int y, int cx, int cy) {
        const int cover = corner_cover(lut, radius, x - cx, y - cy);
        uint32_t& px = row[x];
        if (cover == 16) {
            px = value;
            return;
        }
        if (cover == 0)
            return;
        const uint32_t old = px;
        const int nr = (cr * cover + static_cast<int>((old >> 16) & 255) * (16 - cover)) / 16;
        const int ng = (cg * cover + static_cast<int>((old >> 8) & 255) * (16 - cover)) / 16;
        const int nb = (cb * cover + static_cast<int>(old & 255) * (16 - cover)) / 16;
        px = (static_cast<uint32_t>(nr) << 16) | (static_cast<uint32_t>(ng) << 8) |
             static_cast<uint32_t>(nb);
    };

    for (int y = y0; y < y1; ++y) {
        uint32_t* row = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        const bool top = y < top_cy;
        const bool bottom = y >= bottom_cy;
        if (!top && !bottom) {
            std::fill_n(row + x0, static_cast<size_t>(x1 - x0), value);
            continue;
        }
        const int cy = top ? top_cy : bottom_cy;
        const int mid_l = std::max(x0, left_cx);
        const int mid_r = std::min(x1, right_cx);
        if (mid_r > mid_l)
            std::fill_n(row + mid_l, static_cast<size_t>(mid_r - mid_l), value);
        for (int x = x0; x < std::min(x1, left_cx); ++x)
            corner_pixel(row, x, y, left_cx, cy);
        for (int x = std::max(x0, right_cx); x < x1; ++x)
            corner_pixel(row, x, y, right_cx, cy);
    }
}

void Canvas::boxed(int l, int t, int r, int b, int radius, COLORREF fill, COLORREF edge)
{
    ring(l, t, r, b, radius, 1, edge, fill);
}

void Canvas::fill_circle(int cx, int cy, int radius, COLORREF color)
{
    if (radius <= 0)
        return;
    round_fill(cx - radius, cy - radius, cx + radius, cy + radius, radius, color);
}

void Canvas::ring(int l, int t, int r, int b, int radius, int thickness, COLORREF edge,
                  COLORREF fill)
{
    if (r <= l || b <= t)
        return;
    if (thickness < 1)
        thickness = 1;
    round_fill(l, t, r, b, radius, edge);
    const int inner_radius = radius > thickness ? radius - thickness : 0;
    round_fill(l + thickness, t + thickness, r - thickness, b - thickness, inner_radius, fill);
}

void Canvas::blend_premultiplied(const uint32_t* src, int src_stride, int src_w, int src_h, int l,
                                 int t, int r, int b, int radius)
{
    if (!src || !pixels_ || src_w <= 0 || src_h <= 0 || r <= l || b <= t)
        return;
    l -= ox_;
    t -= oy_;
    r -= ox_;
    b -= oy_;
    const int ql = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.left) - ox_, 0, w_) : 0;
    const int qt = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.top) - oy_, 0, h_) : 0;
    const int qr = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.right) - ox_, 0, w_) : w_;
    const int qb = has_clip_ ? std::clamp<int>(static_cast<int>(clip_.bottom) - oy_, 0, h_) : h_;
    const int x0 = std::max(l, ql);
    const int y0 = std::max(t, qt);
    const int x1 = std::min(r, qr);
    const int y1 = std::min(b, qb);
    if (x1 <= x0 || y1 <= y0)
        return;
    if (radius < 0)
        radius = 0;
    radius = std::min(radius, std::min((r - l) / 2, (b - t) / 2));
    const int dw = r - l;
    const int dh = b - t;
    const std::vector<uint8_t>* lut = corner_cover_lut(radius);

    for (int y = y0; y < y1; ++y) {
        const int sy = std::min(src_h - 1, (y - t) * src_h / dh);
        const uint32_t* srow = src + static_cast<std::ptrdiff_t>(sy) * src_stride;
        uint32_t* drow = pixels_ + static_cast<size_t>(y) * static_cast<size_t>(stride_);
        const bool corner_y = radius > 0 && (y < t + radius || y >= b - radius);
        const int cy = y < t + radius ? t + radius : b - radius;
        for (int x = x0; x < x1; ++x) {
            int cover = 16;
            if (corner_y && (x < l + radius || x >= r - radius)) {
                const int cx = x < l + radius ? l + radius : r - radius;
                cover = corner_cover(lut, radius, x - cx, y - cy);
                if (cover == 0)
                    continue;
            }
            const int sx = std::min(src_w - 1, (x - l) * src_w / dw);
            uint32_t s = srow[sx];
            int sa = static_cast<int>(s >> 24);
            if (cover < 16) {
                sa = sa * cover / 16;
                if (sa == 0)
                    continue;
                const int sr = static_cast<int>((s >> 16) & 255) * cover / 16;
                const int sg = static_cast<int>((s >> 8) & 255) * cover / 16;
                const int sb = static_cast<int>(s & 255) * cover / 16;
                s = (static_cast<uint32_t>(sa) << 24) | (static_cast<uint32_t>(sr) << 16) |
                    (static_cast<uint32_t>(sg) << 8) | static_cast<uint32_t>(sb);
            }
            uint32_t& d = drow[x];
            if (sa == 255) {
                d = s;
                continue;
            }
            if (sa == 0)
                continue;
            const int inv = 255 - sa;
            const int dr = (static_cast<int>((d >> 16) & 255) * inv) / 255;
            const int dg = (static_cast<int>((d >> 8) & 255) * inv) / 255;
            const int db = (static_cast<int>(d & 255) * inv) / 255;
            const int da = sa + (static_cast<int>(d >> 24) * inv) / 255;
            const int out_r = static_cast<int>((s >> 16) & 255) + dr;
            const int out_g = static_cast<int>((s >> 8) & 255) + dg;
            const int out_b = static_cast<int>(s & 255) + db;
            d = (static_cast<uint32_t>(da) << 24) |
                (static_cast<uint32_t>(std::min(out_r, 255)) << 16) |
                (static_cast<uint32_t>(std::min(out_g, 255)) << 8) |
                static_cast<uint32_t>(std::min(out_b, 255));
        }
    }
}

void Canvas::text(const UiFont& font, const std::wstring& value, RECT rect, UINT format,
                  COLORREF color)
{
    if (!dc_ || !pixels_ || !text_target_)
        return;
    RECT clip_local{};
    const RECT* clip_ptr = nullptr;
    if (has_clip_) {
        const RECT visible{ std::max<int>(rect.left, clip_.left),
                            std::max<int>(rect.top, clip_.top),
                            std::min<int>(rect.right, clip_.right),
                            std::min<int>(rect.bottom, clip_.bottom) };
        if (visible.right <= visible.left || visible.bottom <= visible.top)
            return;
        clip_local = RECT{ static_cast<int>(clip_.left) - ox_, static_cast<int>(clip_.top) - oy_,
                           static_cast<int>(clip_.right) - ox_,
                           static_cast<int>(clip_.bottom) - oy_ };
        clip_ptr = &clip_local;
    }
    if (rect.right <= ox_ || rect.left >= ox_ + w_ || rect.bottom <= oy_ ||
        rect.top >= oy_ + h_)
        return;
    rect.left -= ox_;
    rect.top -= oy_;
    rect.right -= ox_;
    rect.bottom -= oy_;
    text_draw(text_target_, dc_, w_, h_, pixels_, stride_, font, value, rect,
              format | DT_VCENTER | DT_SINGLELINE, color, clip_ptr);
}

SIZE Canvas::text_size(const UiFont& font, const std::wstring& value)
{
    return text_measure(font, value);
}
