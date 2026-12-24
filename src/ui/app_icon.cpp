#include "app_icon.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <cstdint>
#include <vector>

#include <objidl.h>
#include <gdiplus.h>

#include "theme.h"

namespace {

struct GdiplusScope {
    ULONG_PTR token = 0;
    GdiplusScope()
    {
        Gdiplus::GdiplusStartupInput input;
        Gdiplus::GdiplusStartup(&token, &input, nullptr);
    }
    ~GdiplusScope()
    {
        if (token)
            Gdiplus::GdiplusShutdown(token);
    }
};

GdiplusScope& ensure_gdiplus()
{
    static GdiplusScope scope;
    return scope;
}

COLORREF mix_color(COLORREF a, COLORREF b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    auto mix = [t](int x, int y) {
        return static_cast<int>(std::lround(x * (1.0 - t) + y * t));
    };
    return RGB(mix(GetRValue(a), GetRValue(b)),
               mix(GetGValue(a), GetGValue(b)),
               mix(GetBValue(a), GetBValue(b)));
}

double luminance(COLORREF c)
{
    return (0.299 * GetRValue(c) + 0.587 * GetGValue(c) + 0.114 * GetBValue(c)) / 255.0;
}

void add_rounded_rect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r)
{
    if (r > w * 0.5f)
        r = w * 0.5f;
    if (r > h * 0.5f)
        r = h * 0.5f;
    const float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void draw_note(Gdiplus::Graphics& g, float s, COLORREF color)
{
    using namespace Gdiplus;
    const Color fg(255, GetRValue(color), GetGValue(color), GetBValue(color));
    SolidBrush brush(fg);

    // Beamed pair of eighth notes, scaled relative to the icon box (fallback art).
    const float head_w = s * 0.25f;
    const float head_h = s * 0.19f;
    // Left head.
    {
        GraphicsState state = g.Save();
        g.TranslateTransform(s * 0.34f, s * 0.69f);
        g.RotateTransform(-22.0f);
        g.FillEllipse(&brush, -head_w * 0.5f, -head_h * 0.5f, head_w, head_h);
        g.Restore(state);
    }
    // Right head.
    {
        GraphicsState state = g.Save();
        g.TranslateTransform(s * 0.66f, s * 0.61f);
        g.RotateTransform(-22.0f);
        g.FillEllipse(&brush, -head_w * 0.5f, -head_h * 0.5f, head_w, head_h);
        g.Restore(state);
    }

    const float stem_w = std::max(1.0f, s * 0.075f);
    Pen stem(fg, stem_w);
    stem.SetStartCap(LineCapRound);
    stem.SetEndCap(LineCapRound);
    // Stems rising from the right side of each head.
    g.DrawLine(&stem, s * 0.435f, s * 0.665f, s * 0.435f, s * 0.265f);
    g.DrawLine(&stem, s * 0.755f, s * 0.585f, s * 0.755f, s * 0.19f);

    // Slanted beam connecting the stem tops.
    PointF beam[] = {
        PointF(s * 0.435f, s * 0.245f),
        PointF(s * 0.755f, s * 0.17f),
        PointF(s * 0.755f, s * 0.30f),
        PointF(s * 0.435f, s * 0.375f),
    };
    g.FillPolygon(&brush, beam, 4);
}

std::unique_ptr<Gdiplus::Bitmap> create_drawn_bitmap(const Theme& theme, int size_px)
{
    ensure_gdiplus();
    using namespace Gdiplus;
    const int size = std::clamp(size_px, 8, 256);
    auto bitmap = std::make_unique<Bitmap>(size, size, PixelFormat32bppARGB);
    Graphics g(bitmap.get());
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.Clear(Color(0, 0, 0, 0));

    const float s = static_cast<float>(size);
    const float margin = s * 0.03f;
    const float side = s - margin * 2.0f;
    GraphicsPath shape;
    add_rounded_rect(shape, margin, margin, side, side, s * 0.22f);

    const COLORREF accent = theme.accent;
    const COLORREF glyph = luminance(accent) > 0.55 ? RGB(24, 24, 24) : RGB(255, 255, 255);
    const COLORREF shade = mix_color(accent, glyph, 0.16);

    LinearGradientBrush brush(
        PointF(margin, margin),
        PointF(s - margin, s - margin),
        Color(255, GetRValue(accent), GetGValue(accent), GetBValue(accent)),
        Color(255, GetRValue(shade), GetGValue(shade), GetBValue(shade)));
    g.FillPath(&brush, &shape);

    draw_note(g, s, glyph);

    return bitmap;
}

// --- Recolouring of the shipped artwork -------------------------------------
// The application icon (resource 101) is a vertical purple gradient with a
// white beamed-note glyph. To follow the Windows theme we recolour it at
// runtime: the gradient maps onto the system accent (lightened at the top,
// darkened at the bottom) and the glyph onto the contrast colour for that
// accent. The glyph factor per pixel comes from projecting the source pixel
// onto (white - gradient(y)), which also preserves the anti-aliased edges.

struct SourceArt {
    int size = 0;
    std::vector<uint8_t> bgra; // top-down, 4 bytes per pixel
    int grad_top_y = 0;
    int grad_bottom_y = 0;
    double top_r = 0, top_g = 0, top_b = 0;
    double bottom_r = 0, bottom_g = 0, bottom_b = 0;
    bool valid = false;
};

const SourceArt& load_source_art()
{
    static SourceArt art;
    static bool attempted = false;
    if (attempted)
        return art;
    attempted = true;

    constexpr int kSize = 256;
    HINSTANCE instance = GetModuleHandleW(nullptr);
    if (!instance)
        return art;
    HICON source = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                                 kSize, kSize, 0));
    if (!source)
        return art;

    ICONINFO info{};
    if (!GetIconInfo(source, &info)) {
        DestroyIcon(source);
        return art;
    }
    DestroyIcon(source);
    if (!info.hbmColor) {
        if (info.hbmMask)
            DeleteObject(info.hbmMask);
        return art;
    }

    std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4, 0);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kSize;
    bmi.bmiHeader.biHeight = -kSize; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(nullptr);
    const int got = GetDIBits(dc, info.hbmColor, 0, kSize, pixels.data(), &bmi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (got != kSize) {
        DeleteObject(info.hbmColor);
        if (info.hbmMask)
            DeleteObject(info.hbmMask);
        return art;
    }

    // Icons whose colour bitmap carries no alpha fall back to the AND mask.
    bool has_alpha = false;
    for (size_t i = 3; i < pixels.size(); i += 4) {
        if (pixels[i] != 0) {
            has_alpha = true;
            break;
        }
    }
    if (!has_alpha && info.hbmMask) {
        // 1bpp mask read.
        std::vector<uint8_t> bits(static_cast<size_t>(kSize) * ((kSize + 31) / 32) * 4, 0);
        struct MaskBitmapInfo {
            BITMAPINFOHEADER header;
            RGBQUAD colors[2];
        };
        MaskBitmapInfo obi{};
        obi.header.biSize = sizeof(BITMAPINFOHEADER);
        obi.header.biWidth = kSize;
        obi.header.biHeight = -kSize;
        obi.header.biPlanes = 1;
        obi.header.biBitCount = 1;
        obi.header.biCompression = BI_RGB;
        obi.colors[0].rgbBlue = obi.colors[0].rgbGreen = obi.colors[0].rgbRed = 0;
        obi.colors[0].rgbReserved = 0;
        obi.colors[1].rgbBlue = obi.colors[1].rgbGreen = obi.colors[1].rgbRed = 255;
        obi.colors[1].rgbReserved = 0;
        HDC odc = GetDC(nullptr);
        const int ogot = GetDIBits(odc, info.hbmMask, 0, kSize, bits.data(),
                                  reinterpret_cast<BITMAPINFO*>(&obi), DIB_RGB_COLORS);
        ReleaseDC(nullptr, odc);
        if (ogot == kSize) {
            const int stride = ((kSize + 31) / 32) * 4;
            for (int y = 0; y < kSize; ++y) {
                for (int x = 0; x < kSize; ++x) {
                    const uint8_t byte = bits[static_cast<size_t>(y) * stride + (x / 8)];
                    const bool transparent = ((byte >> (7 - (x % 8))) & 1) != 0;
                    pixels[(static_cast<size_t>(y) * kSize + x) * 4 + 3] = transparent ? 0 : 255;
                }
            }
        }
    }
    DeleteObject(info.hbmColor);
    if (info.hbmMask)
        DeleteObject(info.hbmMask);

    art.size = kSize;
    art.bgra = std::move(pixels);
    art.grad_top_y = kSize * 12 / 100;
    art.grad_bottom_y = kSize * 88 / 100;
    const int cx = kSize / 2;
    {
        const size_t o = (static_cast<size_t>(art.grad_top_y) * art.size + cx) * 4;
        art.top_b = art.bgra[o + 0];
        art.top_g = art.bgra[o + 1];
        art.top_r = art.bgra[o + 2];
        const size_t ob = (static_cast<size_t>(art.grad_bottom_y) * art.size + cx) * 4;
        art.bottom_b = art.bgra[ob + 0];
        art.bottom_g = art.bgra[ob + 1];
        art.bottom_r = art.bgra[ob + 2];
    }
    art.valid = true;
    return art;
}

std::unique_ptr<Gdiplus::Bitmap> create_recoloured_bitmap(const Theme& theme, int size_px)
{
    const SourceArt& art = load_source_art();
    if (!art.valid)
        return nullptr;
    ensure_gdiplus();
    using namespace Gdiplus;
    const int src = art.size;
    const int size = std::clamp(size_px, 8, 256);

    const COLORREF accent = theme.accent;
    const COLORREF glyph = luminance(accent) > 0.55 ? RGB(24, 24, 24) : RGB(255, 255, 255);
    const COLORREF grad_top = mix_color(accent, RGB(255, 255, 255), 0.10);
    const COLORREF grad_bottom = mix_color(accent, RGB(0, 0, 0), 0.28);
    const double nt_r = GetRValue(grad_top), nt_g = GetGValue(grad_top), nt_b = GetBValue(grad_top);
    const double nb_r = GetRValue(grad_bottom), nb_g = GetGValue(grad_bottom), nb_b = GetBValue(grad_bottom);
    const double gl_r = GetRValue(glyph), gl_g = GetGValue(glyph), gl_b = GetBValue(glyph);

    std::vector<uint8_t> out(static_cast<size_t>(src) * src * 4, 0);
    const double span = static_cast<double>(std::max(1, art.grad_bottom_y - art.grad_top_y));
    for (int y = 0; y < src; ++y) {
        const double t = std::clamp((y - art.grad_top_y) / span, 0.0, 1.0);
        const double sb_r = art.top_r + (art.bottom_r - art.top_r) * t;
        const double sb_g = art.top_g + (art.bottom_g - art.top_g) * t;
        const double sb_b = art.top_b + (art.bottom_b - art.top_b) * t;
        const double nb_r2 = nt_r + (nb_r - nt_r) * t;
        const double nb_g2 = nt_g + (nb_g - nt_g) * t;
        const double nb_b2 = nt_b + (nb_b - nt_b) * t;
        const double dr = 255.0 - sb_r, dg = 255.0 - sb_g, db = 255.0 - sb_b;
        const double denom = dr * dr + dg * dg + db * db;
        for (int x = 0; x < src; ++x) {
            const size_t o = (static_cast<size_t>(y) * src + x) * 4;
            const uint8_t alpha = art.bgra[o + 3];
            if (alpha == 0)
                continue;
            const double pr = art.bgra[o + 2], pg = art.bgra[o + 1], pb = art.bgra[o + 0];
            double g = 0.0;
            if (denom > 1.0)
                g = ((pr - sb_r) * dr + (pg - sb_g) * dg + (pb - sb_b) * db) / denom;
            g = std::clamp(g, 0.0, 1.0);
            out[o + 0] = static_cast<uint8_t>(std::lround(nb_b2 + (gl_b - nb_b2) * g));
            out[o + 1] = static_cast<uint8_t>(std::lround(nb_g2 + (gl_g - nb_g2) * g));
            out[o + 2] = static_cast<uint8_t>(std::lround(nb_r2 + (gl_r - nb_r2) * g));
            out[o + 3] = alpha;
        }
    }

    auto recoloured =
        std::make_unique<Bitmap>(src, src, PixelFormat32bppARGB);
    BitmapData data{};
    Rect lock_rect(0, 0, src, src);
    if (recoloured->LockBits(&lock_rect, ImageLockModeWrite, PixelFormat32bppARGB, &data) != Ok)
        return nullptr;
    for (int y = 0; y < src; ++y) {
        uint8_t* dst = static_cast<uint8_t*>(data.Scan0) + static_cast<size_t>(y) * data.Stride;
        const uint8_t* src_row = out.data() + static_cast<size_t>(y) * src * 4;
        std::copy_n(src_row, static_cast<size_t>(src) * 4, dst);
    }
    recoloured->UnlockBits(&data);

    if (size == src)
        return recoloured;
    auto scaled = std::make_unique<Bitmap>(size, size, PixelFormat32bppARGB);
    Graphics g(scaled.get());
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
    g.Clear(Color(0, 0, 0, 0));
    if (g.DrawImage(recoloured.get(), 0, 0, size, size) != Ok)
        return nullptr;
    return scaled;
}

// Builds the themed artwork as a GDI+ bitmap so callers that need raw pixels
// (PNG encoding for the .ico file) keep the alpha channel. Going through an
// HICON/HBITMAP instead would lose alpha (GdipCreateBitmapFromHBITMAP writes
// alpha=255), which shows up as a black outline in the saved .ico.
std::unique_ptr<Gdiplus::Bitmap> create_themed_bitmap(const Theme& theme, int size_px)
{
    if (auto bitmap = create_recoloured_bitmap(theme, size_px))
        return bitmap;
    return create_drawn_bitmap(theme, size_px);
}

} // namespace

HICON create_themed_app_icon(const Theme& theme, int size_px)
{
    auto bitmap = create_themed_bitmap(theme, size_px);
    if (!bitmap)
        return nullptr;
    HICON icon = nullptr;
    if (bitmap->GetHICON(&icon) != Gdiplus::Ok)
        return nullptr;
    return icon;
}

Theme fixed_blue_icon_theme()
{
    Theme theme;
    theme.dark = false;
    theme.accent = RGB(0, 95, 184); // Fixed Windows blue for shell icon surfaces.
    theme.on_accent = RGB(255, 255, 255);
    return theme;
}

namespace {

std::vector<uint8_t> bitmap_to_png(Gdiplus::Bitmap& bitmap)
{
    using namespace Gdiplus;
    std::vector<uint8_t> png;
    UINT num = 0, size = 0;
    if (GetImageEncodersSize(&num, &size) != Ok || size == 0)
        return png;
    std::vector<uint8_t> buffer(size);
    auto* encoders = reinterpret_cast<ImageCodecInfo*>(buffer.data());
    if (GetImageEncoders(num, size, encoders) != Ok)
        return png;
    const CLSID* png_clsid = nullptr;
    for (UINT i = 0; i < num; ++i) {
        if (encoders[i].MimeType && wcscmp(encoders[i].MimeType, L"image/png") == 0) {
            png_clsid = &encoders[i].Clsid;
            break;
        }
    }
    IStream* stream = nullptr;
    if (!png_clsid || CreateStreamOnHGlobal(nullptr, TRUE, &stream) != S_OK || !stream)
        return png;
    if (bitmap.Save(stream, png_clsid, nullptr) == Ok) {
        STATSTG stat{};
        LARGE_INTEGER zero{};
        stream->Seek(zero, STREAM_SEEK_SET, nullptr);
        if (stream->Stat(&stat, STATFLAG_NONAME) == S_OK && stat.cbSize.QuadPart > 0) {
            png.resize(static_cast<size_t>(stat.cbSize.QuadPart));
            ULONG read = 0;
            if (stream->Read(png.data(), static_cast<ULONG>(png.size()), &read) != S_OK)
                png.clear();
            else
                png.resize(read);
        }
    }
    stream->Release();
    return png;
}

} // namespace

bool write_themed_icon_file(const wchar_t* path, const Theme& theme)
{
    if (!path || !*path)
        return false;
    ensure_gdiplus();
    constexpr int sizes[] = {256, 48, 32};
    constexpr int count = static_cast<int>(std::size(sizes));

    std::vector<std::vector<uint8_t>> entries;
    entries.reserve(count);
    for (int size : sizes) {
        auto bitmap = create_themed_bitmap(theme, size);
        std::vector<uint8_t> png =
            bitmap ? bitmap_to_png(*bitmap) : std::vector<uint8_t>{};
        if (png.empty())
            return false;
        entries.push_back(std::move(png));
    }

    std::vector<uint8_t> ico;
    auto put16 = [&ico](uint16_t v) {
        ico.push_back(static_cast<uint8_t>(v & 0xFF));
        ico.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    };
    auto put32 = [&](uint32_t v) {
        put16(static_cast<uint16_t>(v & 0xFFFF));
        put16(static_cast<uint16_t>((v >> 16) & 0xFFFF));
    };
    put16(0); // reserved
    put16(1); // type: icon
    put16(static_cast<uint16_t>(count));
    uint32_t offset = static_cast<uint32_t>(6 + 16 * count);
    for (int i = 0; i < count; ++i) {
        const uint8_t dim = sizes[i] >= 256 ? 0 : static_cast<uint8_t>(sizes[i]);
        ico.push_back(dim);
        ico.push_back(dim);
        ico.push_back(0); // colour count (unused for 32bpp)
        ico.push_back(0); // reserved
        put16(1);         // planes
        put16(32);        // bits per pixel
        put32(static_cast<uint32_t>(entries[i].size()));
        put32(offset);
        offset += static_cast<uint32_t>(entries[i].size());
    }
    for (const auto& entry : entries)
        ico.insert(ico.end(), entry.begin(), entry.end());

    const std::wstring tmp_path = std::wstring(path) + L".tmp";
    HANDLE file = CreateFileW(tmp_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, ico.data(), static_cast<DWORD>(ico.size()), &written, nullptr) &&
                    written == ico.size();
    CloseHandle(file);
    if (!ok || !MoveFileExW(tmp_path.c_str(), path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp_path.c_str());
        return false;
    }
    return true;
}
