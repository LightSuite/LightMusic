#include "app_icon.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <objidl.h>
#include <gdiplus.h>

#include "theme.h"
#include "ui_style.h"

namespace {
struct GdiplusScope {
    ULONG_PTR token = 0;
    GdiplusScope() { Gdiplus::GdiplusStartupInput input; Gdiplus::GdiplusStartup(&token, &input, nullptr); }
    ~GdiplusScope() { if (token) Gdiplus::GdiplusShutdown(token); }
};
GdiplusScope& gdiplus_scope() { static GdiplusScope scope; return scope; }
void add_rounded_rect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    const float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f); path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f); path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}
void draw_note(Gdiplus::Graphics& g, float s, COLORREF color) {
    using namespace Gdiplus;
    const Color fg(255, GetRValue(color), GetGValue(color), GetBValue(color));
    SolidBrush brush(fg);
    // Beamed pair of eighth notes, scaled relative to the icon box (fallback art).
    const float head_w = s * 0.25f, head_h = s * 0.19f;
    auto head = [&](float x, float y) {
        GraphicsState state = g.Save();
        g.TranslateTransform(s * x, s * y); g.RotateTransform(-22.0f);
        g.FillEllipse(&brush, -head_w * 0.5f, -head_h * 0.5f, head_w, head_h);
        g.Restore(state);
    };
    head(0.34f, 0.69f); head(0.66f, 0.61f);
    Pen stem(fg, std::max(1.0f, s * 0.075f));
    stem.SetStartCap(LineCapRound); stem.SetEndCap(LineCapRound);
    g.DrawLine(&stem, s * 0.435f, s * 0.665f, s * 0.435f, s * 0.265f);
    g.DrawLine(&stem, s * 0.755f, s * 0.585f, s * 0.755f, s * 0.19f);
    PointF beam[] = { PointF(s * 0.435f, s * 0.245f), PointF(s * 0.755f, s * 0.17f), PointF(s * 0.755f, s * 0.30f), PointF(s * 0.435f, s * 0.375f) };
    g.FillPolygon(&brush, beam, 4);
}
std::unique_ptr<Gdiplus::Bitmap> create_drawn_bitmap(const Theme& theme, int size_px) {
    app_icon::ensure_gdiplus();
    using namespace Gdiplus;
    const int size = std::clamp(size_px, 8, 256);
    auto bitmap = std::make_unique<Bitmap>(size, size, PixelFormat32bppARGB);
    Graphics g(bitmap.get());
    g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetPixelOffsetMode(PixelOffsetModeHighQuality); g.Clear(Color(0, 0, 0, 0));
    const float s = static_cast<float>(size), margin = s * 0.03f, side = s - margin * 2.0f;
    GraphicsPath shape;
    add_rounded_rect(shape, margin, margin, side, side, s * 0.22f);
    const COLORREF accent = theme.accent, glyph = style_icon_glyph(accent), shade = blend_color(accent, glyph, 0.16);
    LinearGradientBrush brush(PointF(margin, margin), PointF(s - margin, s - margin),
                              Color(255, GetRValue(accent), GetGValue(accent), GetBValue(accent)), Color(255, GetRValue(shade), GetGValue(shade), GetBValue(shade)));
    g.FillPath(&brush, &shape);
    draw_note(g, s, glyph);
    return bitmap;
}
struct SourceArt {
    int size = 0, grad_top_y = 0, grad_bottom_y = 0;
    std::vector<uint8_t> bgra; // top-down, 4 bytes per pixel
    double top_r = 0, top_g = 0, top_b = 0, bottom_r = 0, bottom_g = 0, bottom_b = 0;
    bool valid = false;
};
const SourceArt& load_source_art() {
    static SourceArt art;
    static bool attempted = false;
    if (attempted) return art;
    attempted = true;
    constexpr int kSize = 256;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!instance) return art;
    HICON source = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON, kSize, kSize, 0));
    if (!source) return art;
    ICONINFO info{};
    if (!GetIconInfo(source, &info)) { DestroyIcon(source); return art; }
    DestroyIcon(source);
    if (!info.hbmColor) { if (info.hbmMask) DeleteObject(info.hbmMask); return art; }
    std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4, 0);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bmi.bmiHeader.biWidth = kSize; bmi.bmiHeader.biHeight = -kSize;
    bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(nullptr);
    const int got = GetDIBits(dc, info.hbmColor, 0, kSize, pixels.data(), &bmi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (got != kSize) { DeleteObject(info.hbmColor); if (info.hbmMask) DeleteObject(info.hbmMask); return art; }
    bool has_alpha = false;
    for (size_t i = 3; i < pixels.size(); i += 4) { if (pixels[i] != 0) { has_alpha = true; break; } }
    if (!has_alpha && info.hbmMask) {
        std::vector<uint8_t> bits(static_cast<size_t>(kSize) * ((kSize + 31) / 32) * 4, 0);
        struct MaskBitmapInfo { BITMAPINFOHEADER header; RGBQUAD colors[2]; };
        MaskBitmapInfo obi{};
        obi.header.biSize = sizeof(BITMAPINFOHEADER); obi.header.biWidth = kSize; obi.header.biHeight = -kSize;
        obi.header.biPlanes = 1; obi.header.biBitCount = 1; obi.header.biCompression = BI_RGB;
        obi.colors[0].rgbBlue = obi.colors[0].rgbGreen = obi.colors[0].rgbRed = 0; obi.colors[0].rgbReserved = 0;
        obi.colors[1].rgbBlue = obi.colors[1].rgbGreen = obi.colors[1].rgbRed = 255; obi.colors[1].rgbReserved = 0;
        HDC odc = GetDC(nullptr);
        const int ogot = GetDIBits(odc, info.hbmMask, 0, kSize, bits.data(), reinterpret_cast<BITMAPINFO*>(&obi), DIB_RGB_COLORS);
        ReleaseDC(nullptr, odc);
        if (ogot == kSize) {
            const int stride = ((kSize + 31) / 32) * 4;
            for (int y = 0; y < kSize; ++y) for (int x = 0; x < kSize; ++x) {
                const bool transparent = ((bits[static_cast<size_t>(y) * stride + (x / 8)] >> (7 - (x % 8))) & 1) != 0;
                pixels[(static_cast<size_t>(y) * kSize + x) * 4 + 3] = transparent ? 0 : 255;
            }
        }
    }
    DeleteObject(info.hbmColor);
    if (info.hbmMask) DeleteObject(info.hbmMask);
    art.size = kSize; art.bgra = std::move(pixels); art.grad_top_y = kSize * 12 / 100; art.grad_bottom_y = kSize * 88 / 100;
    const int cx = kSize / 2;
    const size_t o = (static_cast<size_t>(art.grad_top_y) * art.size + cx) * 4, ob = (static_cast<size_t>(art.grad_bottom_y) * art.size + cx) * 4;
    art.top_b = art.bgra[o + 0]; art.top_g = art.bgra[o + 1]; art.top_r = art.bgra[o + 2];
    art.bottom_b = art.bgra[ob + 0]; art.bottom_g = art.bgra[ob + 1]; art.bottom_r = art.bgra[ob + 2];
    art.valid = true;
    return art;
}
std::unique_ptr<Gdiplus::Bitmap> create_recoloured_bitmap(const Theme& theme, int size_px) {
    const SourceArt& art = load_source_art();
    if (!art.valid) return nullptr;
    app_icon::ensure_gdiplus();
    using namespace Gdiplus;
    const int src = art.size, size = std::clamp(size_px, 8, 256);
    const COLORREF accent = theme.accent, glyph = style_icon_glyph(accent);
    const COLORREF grad_top = blend_color(accent, RGB(255, 255, 255), 0.10), grad_bottom = blend_color(accent, RGB(0, 0, 0), 0.28);
    const double nt_r = GetRValue(grad_top), nt_g = GetGValue(grad_top), nt_b = GetBValue(grad_top), nb_r = GetRValue(grad_bottom), nb_g = GetGValue(grad_bottom), nb_b = GetBValue(grad_bottom);
    const double gl_r = GetRValue(glyph), gl_g = GetGValue(glyph), gl_b = GetBValue(glyph);
    std::vector<uint8_t> out(static_cast<size_t>(src) * src * 4, 0);
    const double span = static_cast<double>(std::max(1, art.grad_bottom_y - art.grad_top_y));
    for (int y = 0; y < src; ++y) {
        const double t = std::clamp((y - art.grad_top_y) / span, 0.0, 1.0);
        const double sb_r = art.top_r + (art.bottom_r - art.top_r) * t, sb_g = art.top_g + (art.bottom_g - art.top_g) * t, sb_b = art.top_b + (art.bottom_b - art.top_b) * t;
        const double nb_r2 = nt_r + (nb_r - nt_r) * t, nb_g2 = nt_g + (nb_g - nt_g) * t, nb_b2 = nt_b + (nb_b - nt_b) * t;
        const double dr = 255.0 - sb_r, dg = 255.0 - sb_g, db = 255.0 - sb_b, denom = dr * dr + dg * dg + db * db;
        for (int x = 0; x < src; ++x) {
            const size_t o = (static_cast<size_t>(y) * src + x) * 4;
            const uint8_t alpha = art.bgra[o + 3];
            if (alpha == 0) continue;
            const double pr = art.bgra[o + 2], pg = art.bgra[o + 1], pb = art.bgra[o + 0];
            double g = denom > 1.0 ? ((pr - sb_r) * dr + (pg - sb_g) * dg + (pb - sb_b) * db) / denom : 0.0;
            g = std::clamp(g, 0.0, 1.0);
            out[o + 0] = static_cast<uint8_t>(std::lround(nb_b2 + (gl_b - nb_b2) * g));
            out[o + 1] = static_cast<uint8_t>(std::lround(nb_g2 + (gl_g - nb_g2) * g));
            out[o + 2] = static_cast<uint8_t>(std::lround(nb_r2 + (gl_r - nb_r2) * g));
            out[o + 3] = alpha;
        }
    }
    auto recoloured = std::make_unique<Bitmap>(src, src, PixelFormat32bppARGB);
    BitmapData data{}; Rect lock_rect(0, 0, src, src);
    if (recoloured->LockBits(&lock_rect, ImageLockModeWrite, PixelFormat32bppARGB, &data) != Ok) return nullptr;
    for (int y = 0; y < src; ++y)
        std::copy_n(out.data() + static_cast<size_t>(y) * src * 4, static_cast<size_t>(src) * 4, static_cast<uint8_t*>(data.Scan0) + static_cast<size_t>(y) * data.Stride);
    recoloured->UnlockBits(&data);
    if (size == src) return recoloured;
    auto scaled = std::make_unique<Bitmap>(size, size, PixelFormat32bppARGB);
    Graphics g(scaled.get());
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(PixelOffsetModeHighQuality); g.Clear(Color(0, 0, 0, 0));
    if (g.DrawImage(recoloured.get(), 0, 0, size, size) != Ok) return nullptr;
    return scaled;
}
std::unique_ptr<Gdiplus::Bitmap> create_themed_bitmap(const Theme& theme, int size_px) {
    if (auto bitmap = create_recoloured_bitmap(theme, size_px)) return bitmap;
    return create_drawn_bitmap(theme, size_px);
}
} // namespace

namespace app_icon { void ensure_gdiplus() { (void)gdiplus_scope(); } }
HICON create_themed_app_icon(const Theme& theme, int size_px) {
    auto bitmap = create_themed_bitmap(theme, size_px);
    if (!bitmap) return nullptr;
    HICON icon = nullptr;
    if (bitmap->GetHICON(&icon) != Gdiplus::Ok) return nullptr;
    return icon;
}
Theme fixed_blue_icon_theme() {
    Theme theme;
    theme.dark = false;
    theme.accent = RGB(0, 95, 184); // Fixed Windows blue for shell icon surfaces.
    theme.on_accent = RGB(255, 255, 255);
    return theme;
}
