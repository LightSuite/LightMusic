#include "cover_art.h"

#include <algorithm>
#include <cmath>

namespace {

// AlphaBlend lives in msimg32.dll, which the build does not link directly;
// resolve it once so cover drawing never adds a link dependency. Falls back to
// an opaque StretchBlt if the export is somehow unavailable.
using AlphaBlendFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

AlphaBlendFn alpha_blend_fn()
{
    static AlphaBlendFn fn = []() -> AlphaBlendFn {
        HMODULE module = GetModuleHandleW(L"msimg32.dll");
        if (module == nullptr) {
            module = LoadLibraryW(L"msimg32.dll");
        }
        if (module == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<AlphaBlendFn>(
            reinterpret_cast<void*>(GetProcAddress(module, "AlphaBlend")));
    }();
    return fn;
}

int rect_width(const RECT& r)
{
    return static_cast<int>(r.right - r.left);
}

int rect_height(const RECT& r)
{
    return static_cast<int>(r.bottom - r.top);
}

} // namespace

bool CoverArt::has_art(const std::wstring& path, int edge_px)
{
    if (path.empty()) {
        return false;
    }
    return cache_.get_thumbnail_for_path(path, edge_px) != nullptr;
}

void CoverArt::clear()
{
    cache_.clear();
}

bool CoverArt::paint(Canvas& canvas, const Theme& theme, const std::wstring& path, const RECT& rect,
                     int corner_radius_logical)
{
    if (path.empty() || !canvas.dc()) {
        return false;
    }
    const int w = rect_width(rect);
    const int h = rect_height(rect);
    if (w <= 0 || h <= 0) {
        return false;
    }

    HBITMAP bitmap = cache_.get_thumbnail_for_path(path, std::min(w, h));
    if (bitmap == nullptr) {
        return false;
    }

    // Rounded card: border ring + card fill. Kept as the frame around the art.
    const int radius = std::max(0, canvas.s(corner_radius_logical));
    const int edge = std::max(1, canvas.s(1));
    canvas.ring(rect.left, rect.top, rect.right, rect.bottom, radius, edge, theme.border,
                theme.card);

    RECT inner{ rect.left + edge, rect.top + edge, rect.right - edge, rect.bottom - edge };
    const int avail_w = rect_width(inner);
    const int avail_h = rect_height(inner);
    if (avail_w <= 0 || avail_h <= 0) {
        return true;
    }

    BITMAP bm{};
    if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        return true;
    }

    // Center the thumbnail inside the inner rect, preserving its aspect ratio.
    const int bw = bm.bmWidth;
    const int bh = bm.bmHeight;
    const double scale =
        std::min(static_cast<double>(avail_w) / bw, static_cast<double>(avail_h) / bh);
    int dw = std::clamp(static_cast<int>(std::lround(bw * scale)), 1, avail_w);
    int dh = std::clamp(static_cast<int>(std::lround(bh * scale)), 1, avail_h);
    const int ox = canvas.origin_x();
    const int oy = canvas.origin_y();
    const int dx = inner.left + (avail_w - dw) / 2 - ox;
    const int dy = inner.top + (avail_h - dh) / 2 - oy;

    const int inner_radius = std::max(0, radius - edge);
    HRGN rgn = CreateRoundRectRgn(inner.left - ox, inner.top - oy, inner.right - ox,
                                  inner.bottom - oy, inner_radius * 2, inner_radius * 2);
    HDC target = canvas.dc();
    HDC mem = CreateCompatibleDC(target);
    if (mem != nullptr) {
        HGDIOBJ old_bitmap = SelectObject(mem, bitmap);
        // Flush the Canvas's direct pixel writes (card fill) before GDI draws.
        canvas.sync_gdi();
        int saved_dc = 0;
        if (rgn != nullptr) {
            saved_dc = SaveDC(target);
            SelectClipRgn(target, rgn);
        }
        IntersectClipRect(target, 0, 0, canvas.width(), canvas.height());
        const AlphaBlendFn blend = alpha_blend_fn();
        if (blend != nullptr) {
            BLENDFUNCTION bf{};
            bf.BlendOp = AC_SRC_OVER;
            bf.SourceConstantAlpha = 255;
            bf.AlphaFormat = AC_SRC_ALPHA; // premultiplied BGRA source
            blend(target, dx, dy, dw, dh, mem, 0, 0, bw, bh, bf);
        } else {
            StretchBlt(target, dx, dy, dw, dh, mem, 0, 0, bw, bh, SRCCOPY);
        }
        if (saved_dc != 0) {
            RestoreDC(target, saved_dc);
        }
        canvas.sync_gdi();
        SelectObject(mem, old_bitmap);
        DeleteDC(mem);
    }
    if (rgn != nullptr) {
        DeleteObject(rgn);
    }
    return true;
}
