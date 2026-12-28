#pragma once
// Shared per-PNG guard for the windowless render modes (tests executable
// only). Fails loudly per image when the painted surface is blank/poor or
// when text did not rasterize (no draws, no glyph coverage, .notdef glyph runs, or draws rejected before reaching the glyph pipeline).
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "../ui/text.h"
/* Off-screen 32-bit BGRA DIB shared by render/QA capture helpers. */ struct TestDib {
    HDC mem = nullptr; HBITMAP dib = nullptr; void* bits = nullptr; bool create(int w, int h) {
        mem = CreateCompatibleDC(nullptr);
        if (!mem) return false;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib || !bits) {
            if (dib) DeleteObject(dib);
            DeleteDC(mem); mem = nullptr; dib = nullptr; bits = nullptr; return false;
        }
        return true;
    }
    HGDIOBJ select() const { return SelectObject(mem, dib); }
    void destroy(HGDIOBJ old) { SelectObject(mem, old); DeleteObject(dib); DeleteDC(mem); }
};
struct RenderTextGuard {
    unsigned long long draws = 0; unsigned long long glyph_pixels = 0; unsigned long long zero_ink = 0;
    unsigned long long missing_glyphs = 0; unsigned long long rejected = 0; bool ok() const {
        return draws > 0 && glyph_pixels > 0 && zero_ink == 0 && missing_glyphs == 0 && rejected == 0;
    }
};
inline RenderTextGuard render_text_guard_end() {
    const TextDrawStats s = text_stats(); RenderTextGuard g; g.draws = s.draws; g.glyph_pixels = s.glyph_pixels;
    g.zero_ink = s.zero_ink_draws; g.missing_glyphs = s.missing_glyph_draws; g.rejected = s.rejected_draws; return g;
}
inline void render_print_text_guard_fail(const wchar_t* path, const RenderTextGuard& g) {
    std::printf("RENDER_FAIL %ls text_guard: draws=%llu glyph_pixels=%llu zero_ink=%llu " "missing_glyphs=%llu rejected=%llu\n",
                path, g.draws, g.glyph_pixels, g.zero_ink, g.missing_glyphs, g.rejected);
}
struct RenderInkStats {
    double nonbg_ratio = 0.0;  // pixels differing from the bg corner color
    long long text_pixels = 0; // pixels far from bg luminance (either polarity)
    long long distinct = 0;    // distinct sampled colors
    bool empty() const { return nonbg_ratio < 0.008 || text_pixels < 400 || distinct < 24; }
};
inline RenderInkStats render_measure_ink(const uint8_t* bgra, int w, int h, int stride) {
    RenderInkStats s; const uint8_t* bg = bgra; const int bg_r = bg[2], bg_g = bg[1], bg_b = bg[0];
    const int bg_lum = (bg_r * 299 + bg_g * 587 + bg_b * 114) / 1000; long long nonbg = 0; std::vector<uint32_t> seen; seen.reserve(4096);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4; const int diff = std::abs(px[2] - bg_r) + std::abs(px[1] - bg_g) +
                             std::abs(px[0] - bg_b);
            if (diff > 24) ++nonbg;
            const int lum = (px[2] * 299 + px[1] * 587 + px[0] * 114) / 1000;
            if (std::abs(lum - bg_lum) > 80) ++s.text_pixels;
            if (((x + y) & 3) == 0) {
                const uint32_t key = (static_cast<uint32_t>(px[2]) << 16) | (static_cast<uint32_t>(px[1]) << 8) | px[0]; bool found = false;
                for (uint32_t v : seen) { if (v == key) { found = true; break; } }
                if (!found && seen.size() < 200000) seen.push_back(key);
            }
        }
    }
    s.distinct = static_cast<long long>(seen.size()); s.nonbg_ratio = static_cast<double>(nonbg) / (static_cast<double>(w) * h); return s;
}
// Negative control: proves the guards reject blank/poor/shape-only images and
// that the text guard rejects missing rasterization, zero-ink and .notdef
// draws. Run once per render mode; a failing self-test fails the mode.
inline bool render_guard_selftest(const char* mode) {
    bool ok = true; auto fail = [&](const char* what) {
        std::printf("RENDER_FAIL %s guard_selftest %s\n", mode, what); ok = false;
    };
    RenderTextGuard clean; clean.draws = 2; clean.glyph_pixels = 120;
    if (!clean.ok()) fail("clean_rejected");
    if (RenderTextGuard{}.ok()) fail("no_draws_accepted");
    RenderTextGuard g; g.draws = 1;
    if (g.ok()) fail("no_glyph_pixels_accepted");
    g.glyph_pixels = 100; g.zero_ink = 1;
    if (g.ok()) fail("zero_ink_accepted");
    g.zero_ink = 0; g.missing_glyphs = 1;
    if (g.ok()) fail("missing_glyph_accepted");
    g.missing_glyphs = 0; g.rejected = 1;
    if (g.ok()) fail("rejected_draw_accepted"); /* Blank surface: ink guard must reject. */
    const int w = 64, h = 48; std::vector<uint32_t> pixels(static_cast<size_t>(w) * h, 0xFF202020u); RenderInkStats blank =
        render_measure_ink(reinterpret_cast<const uint8_t*>(pixels.data()), w, h, w * 4);
    if (!blank.empty()) fail("blank_surface_accepted");
    /* Shape-only (no text) surface: pixel ink may pass, text guard must reject. */ for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (x < 32 && y < 24) pixels[static_cast<size_t>(y) * w + x] = 0xFF000000u | (static_cast<uint32_t>(x * 7) << 16) |
                    (static_cast<uint32_t>(y * 9) << 8) | static_cast<uint32_t>((x + y) * 5);
        }
    }
    RenderInkStats shapes = render_measure_ink(reinterpret_cast<const uint8_t*>(pixels.data()), w, h, w * 4); text_stats_reset();
    RenderTextGuard note = render_text_guard_end();
    if (shapes.empty()) fail("shape_surface_measure_off");
    if (note.ok()) fail("shape_only_text_guard_accepted");
    return ok;
}
