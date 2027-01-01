// Windowless UX flow QA (tests executable only): drives the real
// MainWindow/App handlers (hit-tests, clicks, double-clicks, right-click
// menu builders via the themed-menu test hook, tab switches, history,
// breadcrumbs, queue/playback state) with fake in-memory state. No window is
// created, App::init is never called, the player worker is neutralized so no
// decoder/network open can start, and nothing touches %APPDATA% live data
// (DEV mode is set first). PNG per step goes to out_dir.
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <gdiplus.h>

#define private public
#include "app.h"
#undef private

#include "dialog_component.h"
#include "platform/util.h"
#include "playlist_prompt.h"
#include "render_guard.h"
#include "themed_menu.h"
#include "tray_panel.h"

// Test-only ODR-compatible view of Player::Impl (same prefix as
// render_main_window.cpp: enough to neutralize the worker and poke state).
struct Player::Impl {
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::thread worker_;
    std::thread async_thread_;
    bool quit_ = false;
    PlayerState state_ = PlayerState::Stopped;
    double position_ = 0.0;
    double duration_ = 0.0;
};

namespace {

int g_failures = 0;
int g_section_pass[5] = {};
int g_section_fail[5] = {};

std::string to_utf8(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(0, n)), '\0');
    if (n > 0)
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n,
                            nullptr, nullptr);
    return out;
}

void qc(const std::string& step, bool cond, const std::string& detail)
{
    const char sec = step.empty() ? '?' : step[0];
    const int idx = sec >= 'A' && sec <= 'E' ? sec - 'A' : -1;
    std::printf("%s %s %s\n", cond ? "QA_PASS" : "QA_FAIL", step.c_str(), detail.c_str());
    if (idx >= 0) {
        if (cond)
            ++g_section_pass[idx];
        else
            ++g_section_fail[idx];
    }
    if (!cond)
        ++g_failures;
}

// ---------------------------------------------------------------------------
// PNG writer + paint assertion (same shape as render_main_window.cpp)
// ---------------------------------------------------------------------------

// Lossless PNG writer (GDI+ PNG encoder): real DEFLATE compression in a valid
// PNG, same RGB pixels as the old stored-block writer. Input BGRA, top-down.
bool write_png_bgra(const std::wstring& path, int w, int h, const uint8_t* bgra, int stride)
{
    if (w <= 0 || h <= 0 || !bgra || stride < w * 4)
        return false;
    static const bool gdi_ok = [] {
        Gdiplus::GdiplusStartupInput input;
        ULONG_PTR token = 0;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    if (!gdi_ok)
        return false;
    std::vector<uint8_t> argb(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    for (int y = 0; y < h; ++y) {
        const uint8_t* src = bgra + static_cast<size_t>(y) * stride;
        uint8_t* dst = argb.data() + static_cast<size_t>(y) * w * 4;
        for (int x = 0; x < w; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 0];
            dst[x * 4 + 1] = src[x * 4 + 1];
            dst[x * 4 + 2] = src[x * 4 + 2];
            dst[x * 4 + 3] = 255; // opaque: the old PNG was 24-bit RGB
        }
    }
    Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppARGB, argb.data());
    if (bmp.GetLastStatus() != Gdiplus::Ok)
        return false;
    static const CLSID png_clsid = { 0x557cf406, 0x1a04, 0x11d3,
                                     { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    return bmp.Save(path.c_str(), &png_clsid, nullptr) == Gdiplus::Ok;
}

struct InkStats {
    double nonbg_ratio = 0.0;
    long long text_pixels = 0;
    long long distinct = 0;
    bool empty() const { return nonbg_ratio < 0.008 || text_pixels < 400 || distinct < 24; }
};

InkStats measure_ink(const uint8_t* bgra, int w, int h, int stride)
{
    InkStats s;
    const uint8_t* bg = bgra;
    const int bg_r = bg[2], bg_g = bg[1], bg_b = bg[0];
    const int bg_lum = (bg_r * 299 + bg_g * 587 + bg_b * 114) / 1000;
    long long nonbg = 0;
    std::vector<uint32_t> seen;
    seen.reserve(4096);
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * stride;
        for (int x = 0; x < w; ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4;
            const int diff = std::abs(px[2] - bg_r) + std::abs(px[1] - bg_g) +
                             std::abs(px[0] - bg_b);
            if (diff > 24)
                ++nonbg;
            const int lum = (px[2] * 299 + px[1] * 587 + px[0] * 114) / 1000;
            if (std::abs(lum - bg_lum) > 80)
                ++s.text_pixels;
            if (((x + y) & 3) == 0) {
                const uint32_t key = (static_cast<uint32_t>(px[2]) << 16) |
                                     (static_cast<uint32_t>(px[1]) << 8) | px[0];
                bool found = false;
                for (uint32_t v : seen) {
                    if (v == key) {
                        found = true;
                        break;
                    }
                }
                if (!found && seen.size() < 200000)
                    seen.push_back(key);
            }
        }
    }
    s.distinct = static_cast<long long>(seen.size());
    s.nonbg_ratio = static_cast<double>(nonbg) / (static_cast<double>(w) * h);
    return s;
}

bool qa_paint_current(MainWindow& mw, const std::wstring& path)
{
    const int w = mw.client_w_;
    const int h = mw.client_h_;
    if (w <= 0 || h <= 0)
        return false;
    HDC mem = CreateCompatibleDC(nullptr);
    if (!mem)
        return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib)
            DeleteObject(dib);
        DeleteDC(mem);
        return false;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    RECT full{ 0, 0, w, h };
    text_stats_reset();
    mw.paint(mem, w, h, full);
    const RenderTextGuard text_guard = render_text_guard_end();
    const InkStats ink = measure_ink(reinterpret_cast<const uint8_t*>(bits), w, h, w * 4);
    bool ok = false;
    if (!ink.empty() && text_guard.ok()) {
        ok = write_png_bgra(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
    } else if (!text_guard.ok()) {
        std::printf("QA_FAIL paint_text_guard %ls draws=%llu glyph_pixels=%llu zero_ink=%llu "
                    "missing_glyphs=%llu rejected=%llu\n",
                    path.c_str(), text_guard.draws, text_guard.glyph_pixels, text_guard.zero_ink,
                    text_guard.missing_glyphs, text_guard.rejected);
    } else {
        std::printf("QA_FAIL paint_ink %ls nonbg=%.4f textpx=%lld distinct=%lld\n",
                    path.c_str(), ink.nonbg_ratio, ink.text_pixels, ink.distinct);
    }
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    return ok;
}

// Repaints a dirty rect onto an already full-painted surface (exactly what
// WM_PAINT does on screen) and counts pixels inside `dirty` that differ from
// the full-paint baseline. Overlays like song tooltips must be clipped to the
// dirty rect at their window position, never relocated/clamped into it.
int qa_dirty_repaint_diff(MainWindow& mw, const RECT& dirty)
{
    const int w = mw.client_w_;
    const int h = mw.client_h_;
    if (w <= 0 || h <= 0)
        return -1;
    HDC mem = CreateCompatibleDC(nullptr);
    if (!mem)
        return -1;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib)
            DeleteObject(dib);
        DeleteDC(mem);
        return -1;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    RECT full{ 0, 0, w, h };
    text_stats_reset();
    mw.paint(mem, w, h, full);
    (void)render_text_guard_end();
    const int l = std::clamp<int>(dirty.left, 0, w);
    const int t = std::clamp<int>(dirty.top, 0, h);
    const int r = std::clamp<int>(dirty.right, 0, w);
    const int b = std::clamp<int>(dirty.bottom, 0, h);
    const uint32_t* px = reinterpret_cast<const uint32_t*>(bits);
    std::vector<uint32_t> before(static_cast<size_t>(r - l) * static_cast<size_t>(b - t));
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x)
            before[static_cast<size_t>(y - t) * static_cast<size_t>(r - l) +
                   static_cast<size_t>(x - l)] =
                px[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
    RECT d{ l, t, r, b };
    text_stats_reset();
    mw.paint(mem, w, h, d);
    (void)render_text_guard_end();
    int diff = 0;
    for (int y = t; y < b; ++y)
        for (int x = l; x < r; ++x) {
            const uint32_t now = px[static_cast<size_t>(y) * static_cast<size_t>(w) + x];
            if (now != before[static_cast<size_t>(y - t) * static_cast<size_t>(r - l) +
                              static_cast<size_t>(x - l)])
                ++diff;
        }
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    return diff;
}

// Paints the current window state into an off-screen DIB (no window) and
// measures `area`: `ink` = pixels differing from the local background sampled
// 3px left of the area at its vertical center; `accent` = pixels close to the
// theme accent color (the EQ-bars marker). Used for negative paint assertions
// (right-edge zone has no accent ink while the leading slot has the bars and
// the label still rasterizes).
struct QaRectStats {
    int ink = -1;
    int accent = -1;
};

QaRectStats qa_rect_stats(MainWindow& mw, const RECT& area, COLORREF accent_color)
{
    QaRectStats out;
    const int w = mw.client_w_;
    const int h = mw.client_h_;
    if (w <= 0 || h <= 0 || area.right <= area.left || area.bottom <= area.top)
        return out;
    HDC mem = CreateCompatibleDC(nullptr);
    if (!mem)
        return out;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib)
            DeleteObject(dib);
        DeleteDC(mem);
        return out;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    RECT full{ 0, 0, w, h };
    text_stats_reset();
    mw.paint(mem, w, h, full);
    (void)render_text_guard_end();
    const uint8_t* bgra = reinterpret_cast<const uint8_t*>(bits);
    const int l = std::clamp<int>(area.left, 0, w);
    const int r = std::clamp<int>(area.right, 0, w);
    const int t = std::clamp<int>(area.top, 0, h);
    const int b = std::clamp<int>(area.bottom, 0, h);
    const int sx = std::clamp<int>(static_cast<int>(area.left) - 3, 0, w - 1);
    const int sy = std::clamp<int>((area.top + area.bottom) / 2, 0, h - 1);
    const uint8_t* bg = bgra + static_cast<size_t>(sy) * w * 4 + static_cast<size_t>(sx) * 4;
    const int br = bg[2], bg_g = bg[1], bg_b = bg[0];
    const int ar = static_cast<int>(accent_color & 0xFF);
    const int ag = static_cast<int>((accent_color >> 8) & 0xFF);
    const int ab = static_cast<int>((accent_color >> 16) & 0xFF);
    int ink = 0;
    int accent = 0;
    for (int y = t; y < b; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * w * 4;
        for (int x = l; x < r; ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4;
            if (std::abs(px[2] - br) + std::abs(px[1] - bg_g) + std::abs(px[0] - bg_b) > 24)
                ++ink;
            // Strict accent match (solid EQ-bars pixels): the threshold must
            // stay well below anti-aliased label/count text blends, whose
            // distance to the accent depends on the live Windows accent hue.
            if (std::abs(px[2] - ar) + std::abs(px[1] - ag) + std::abs(px[0] - ab) <= 8)
                ++accent;
        }
    }
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    out.ink = ink;
    out.accent = accent;
    return out;
}

int qa_ink_in_rect(MainWindow& mw, const RECT& area)
{
    return qa_rect_stats(mw, area, 0).ink;
}

// Paints the current window state and returns the RGB color at client `pt`.
COLORREF qa_pixel_at(MainWindow& mw, POINT pt)
{
    const int w = mw.client_w_;
    const int h = mw.client_h_;
    if (w <= 0 || h <= 0 || pt.x < 0 || pt.y < 0 || pt.x >= w || pt.y >= h)
        return CLR_INVALID;
    HDC mem = CreateCompatibleDC(nullptr);
    if (!mem)
        return CLR_INVALID;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib)
            DeleteObject(dib);
        DeleteDC(mem);
        return CLR_INVALID;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    RECT full{ 0, 0, w, h };
    text_stats_reset();
    mw.paint(mem, w, h, full);
    (void)render_text_guard_end();
    const uint8_t* px = reinterpret_cast<const uint8_t*>(bits) +
                        static_cast<size_t>(pt.y) * w * 4 + static_cast<size_t>(pt.x) * 4;
    const COLORREF color = RGB(px[2], px[1], px[0]);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    return color;
}

// ---------------------------------------------------------------------------
// Fake data
// ---------------------------------------------------------------------------

const wchar_t* kLongPlaylistName =
    L"An Extremely Long Playlist Name That Keeps Going And Going Forever 2025 Deluxe Edition";

std::vector<std::wstring> g_fake_cache_files;

void ensure_fake_youtube_file(const std::wstring& id)
{
    const std::wstring dir = youtube_cache_dir();
    if (dir.empty())
        return;
    const std::wstring path = dir + L"\\" + id + L".m4a";
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (f) {
        const unsigned char bytes[16] = {};
        std::fwrite(bytes, 1, sizeof(bytes), f);
        std::fclose(f);
        g_fake_cache_files.push_back(path);
    }
}

void cleanup_fake_youtube_files()
{
    for (const std::wstring& path : g_fake_cache_files)
        DeleteFileW(path.c_str());
    g_fake_cache_files.clear();
}

Track fake_track(int n, const wchar_t* title, const wchar_t* artist,
                 const wchar_t* album, const wchar_t* ext, double duration_sec,
                 uint32_t bitrate_kbps, uint64_t file_size)
{
    Track t;
    wchar_t path[160];
    swprintf(path, 160, L"C:\\__lm_render__\\music\\%02d - %s.%s", n, title, ext);
    t.path = path;
    t.title = title;
    t.artist = artist;
    t.album = album;
    t.format_ext = ext;
    t.duration_sec = duration_sec;
    t.bitrate_kbps = bitrate_kbps;
    t.file_size = file_size;
    t.sample_rate = 44100;
    t.bits_per_sample = 16;
    t.year = 2024;
    t.track_no = static_cast<uint32_t>(n);
    t.root_id = 0;
    return t;
}

std::vector<Track> populated_library()
{
    return {
        fake_track(1, L"Midnight City Lights", L"Neon Coast", L"Afterglow", L"mp3", 214.0, 320, 8400000),
        fake_track(2, L"Paper Boats", L"June Harbor", L"Slow Rivers", L"flac", 187.5, 902, 24100000),
        fake_track(3, L"Electric Meadow", L"The Velvet Static", L"Greenhouse", L"ogg", 243.0, 256, 9200000),
        fake_track(4, L"Under a Violet Sky", L"Aurora Lane", L"Night Bloom", L"mp3", 199.0, 320, 7700000),
        fake_track(5, L"Concrete Garden", L"Urban Botanist", L"City Roots", L"flac", 312.0, 1050, 38800000),
        fake_track(6, L"Second Hand Halo", L"Glass Parade", L"Saints & Sinners", L"mp3", 176.0, 320, 6900000),
        fake_track(7, L"Long Way Home", L"Marlowe Brothers", L"Highway Songs", L"aac", 264.0, 256, 10100000),
        fake_track(8, L"Cafe Sessions", L"Selune", L"Live at the Blue Note", L"flac", 421.0, 980, 51200000),
        fake_track(9, L"Winter Static", L"Polar Circuit", L"Low Sun", L"mp3", 158.0, 320, 6100000),
        fake_track(10, L"Golden Hour Drive", L"Coastline Radio", L"Summer Static", L"mp3", 205.0, 320, 8000000),
        fake_track(11, L"One Hour Symphony (Live)", L"Orchestra Nova", L"Hall Sessions", L"flac", 3725.0, 1100, 146000000),
        fake_track(12, L"Whisper Network", L"Silent Frequency", L"Signals", L"ogg", 231.0, 192, 6600000),
        fake_track(13, L"Untitled Demo 03", L"", L"", L"wav", 96.0, 1411, 26000000),
        fake_track(14, L"Final Transmission", L"Omega Relay", L"Last Broadcast", L"mp3", 289.0, 320, 11200000),
    };
}

std::vector<Track> long_library()
{
    return {
        fake_track(1,
                   L"Some Extremely Long Track Title That Keeps Going 2025 Remastered Extended Club Mix",
                   L"A Very Long Artist Name Featuring Another Artist And Someone Else Entirely",
                   L"The Album Title That Also Exceeds The Available Column Width By Far (Deluxe Edition)",
                   L"mp3", 7543.0, 320, 290000000),
        fake_track(2,
                   L"Another Exceptionally Long Song Title With Parenthetical Subtitle (feat. Guest Vocalist) [2025 Remix]",
                   L"Short Artist", L"Short Album", L"flac", 312.0, 950, 38000000),
        fake_track(3, L"A", L"B", L"C", L"mp3", 61.0, 128, 2400000),
        fake_track(4,
                   L"AAAAAAAAAA BBBBBBBBBB CCCCCCCCCC DDDDDDDDDD EEEEEEEEEE FFFFFFFFFF GGGGGGGGGG",
                   L"XXXXXXXXXXXXXXXXXXXX YYYYYYYYYYYYYYYYYYYY ZZZZZZZZZZZZZZZZZZZZ",
                   L"Album", L"ogg", 180.0, 256, 7000000),
    };
}

std::wstring g_out_dir;

const wchar_t* const kYtA1 = L"qaytA000001";
const wchar_t* const kYtA2 = L"qaytA000002";
const wchar_t* const kYtB1 = L"qaytB000001";
const wchar_t* const kYtB2 = L"qaytB000002";
const wchar_t* const kYtB3 = L"qaytB000003";
const wchar_t* const kYtC1 = L"qaytC000001";
const wchar_t* const kYtC2 = L"qaytC000002";
const wchar_t* const kYtD1 = L"qaytD000001";
const wchar_t* const kYtD2 = L"qaytD000002";
const wchar_t* const kYtS1 = L"qaytS000001";
const wchar_t* const kYtS2 = L"qaytS000002";
const wchar_t* const kYtS3 = L"qaytS000003";
const wchar_t* const kYtR1 = L"qaytR000001";
const wchar_t* const kYtR2 = L"qaytR000002";
const wchar_t* const kYtR3 = L"qaytR000003";

YouTubeEntry yt_entry(const wchar_t* id, const wchar_t* title, const wchar_t* channel,
                      double dur)
{
    YouTubeEntry e;
    e.id = id;
    e.title = title;
    e.channel = channel;
    e.duration_sec = dur;
    return e;
}

Track yt_track(const wchar_t* id, const wchar_t* title, const wchar_t* channel, double dur,
               const wchar_t* playlist_title = L"")
{
    return youtube_entry_to_track(yt_entry(id, title, channel, dur), playlist_title);
}

void ensure_all_fake_youtube_cached()
{
    for (const wchar_t* id : { kYtA1, kYtA2, kYtB1, kYtB2, kYtB3, kYtC1, kYtC2,
                               kYtD1, kYtD2, kYtS1, kYtS2, kYtS3, kYtR1, kYtR2, kYtR3 })
        ensure_fake_youtube_file(id);
}

// ---------------------------------------------------------------------------
// Menu test hook
// ---------------------------------------------------------------------------

std::vector<ThemedMenuSpec> g_menu;
std::wstring g_pick_text;
bool g_pick_active = false;

std::wstring g_prompt_title;
std::wstring g_prompt_initial;
std::wstring g_prompt_result;
std::wstring g_prompt_empty_error;
std::wstring g_prompt_duplicate_error;
bool g_prompt_accept = false;

bool prompt_text_test_hook(const std::wstring& title, const std::wstring& label,
                           const std::wstring& initial, std::wstring& out_text,
                           const PromptTextValidator& validate)
{
    (void)label;
    g_prompt_title = title;
    g_prompt_initial = initial;
    g_prompt_empty_error = validate ? validate(L"   ") : std::wstring();
    g_prompt_duplicate_error = validate ? validate(L"Temp Mix") : std::wstring();
    if (g_prompt_accept) {
        out_text = g_prompt_result;
        return true;
    }
    return false;
}

int menu_test_hook(const std::vector<ThemedMenuSpec>& specs)
{
    g_menu = specs;
    if (g_pick_active) {
        for (const ThemedMenuSpec& spec : specs) {
            if (!spec.separator && spec.text == g_pick_text)
                return spec.id;
        }
    }
    return 0;
}

std::string describe_menu(const std::vector<ThemedMenuSpec>& specs)
{
    std::string out;
    bool first = true;
    for (const ThemedMenuSpec& spec : specs) {
        if (spec.separator) {
            out += " / ";
            first = true;
            continue;
        }
        if (!first)
            out += " | ";
        out += to_utf8(spec.text);
        if (!spec.submenu.empty()) {
            out += " > (";
            bool sfirst = true;
            for (const ThemedMenuSpec& sub : spec.submenu) {
                if (sub.separator) {
                    if (!sfirst)
                        out += ", ";
                    out += "---";
                    sfirst = false;
                } else {
                    if (!sfirst)
                        out += ", ";
                    out += to_utf8(sub.text);
                    sfirst = false;
                }
            }
            out += ")";
        }
        first = false;
    }
    return out;
}

bool menu_has(const std::vector<ThemedMenuSpec>& specs, const wchar_t* text)
{
    for (const ThemedMenuSpec& spec : specs) {
        if (!spec.separator && spec.text == text)
            return true;
        for (const ThemedMenuSpec& sub : spec.submenu) {
            if (!sub.separator && sub.text == text)
                return true;
        }
    }
    return false;
}

bool menu_no_grey(const std::vector<ThemedMenuSpec>& specs)
{
    for (const ThemedMenuSpec& spec : specs) {
        if (!spec.separator && !spec.enabled)
            return false;
        if (!menu_no_grey(spec.submenu))
            return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Fixture with fake App state
// ---------------------------------------------------------------------------

struct Fixture {
    App app;
    MainWindow& mw;
    std::vector<Track> lib;
    bool long_texts = false;

    explicit Fixture(bool use_long = false)
        : mw(app.main_window_), long_texts(use_long)
    {
        // Neutralize the player worker before anything can request a decode
        // or a network stream open.
        if (app.player_.impl_) {
            std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
            app.player_.impl_->quit_ = true;
            app.player_.impl_->cv_.notify_all();
        }
        ensure_all_fake_youtube_cached();
        app.theme_ = load_theme(1);
        app.settings_ = AppSettings{};
        app.settings_.volume = 55;
        app.settings_.playlist_sidebar = true;
        app.settings_.library_roots = { L"C:\\__lm_render__\\music" };
        lib = long_texts ? long_library() : populated_library();
        app.library_.set_tracks(std::vector<Track>(lib));

        SavedPlaylist liked;
        liked.name = kLikedSongsName;
        liked.tracks = long_texts ? std::vector<Track>{ lib[0] }
                                  : std::vector<Track>{ lib[0], lib[2] };
        SavedPlaylist road;
        road.name = long_texts ? kLongPlaylistName : L"Road Trip 2025";
        road.tracks = long_texts ? std::vector<Track>{ lib[1], lib[2], lib[3] }
                                 : std::vector<Track>{ lib[1], lib[3], lib[5] };
        SavedPlaylist empty;
        empty.name = L"Empty List";
        SavedPlaylist temp;
        temp.name = L"Temp Mix";
        temp.tracks = long_texts ? std::vector<Track>{ lib[2] }
                                 : std::vector<Track>{ lib[6], lib[7] };
        app.saved_playlists_ = { liked, road, empty, temp };

        YouTubePlaylist yliked;
        yliked.id = kYouTubeLikedPlaylistId;
        yliked.url = kYouTubeLocalPlaylistUrl;
        yliked.title = kLikedSongsName;
        yliked.entries = { yt_entry(kYtA1, L"Liked Clip One", L"Chan L", 120.0),
                           yt_entry(kYtA2, L"Liked Clip Two", L"Chan L", 130.0) };
        YouTubePlaylist synth;
        synth.id = L"PLsaved0001";
        synth.url = L"https://www.youtube.com/playlist?list=PLsaved0001";
        synth.title = long_texts
                          ? L"This Is An Extremely Long YouTube Playlist Title That Goes On And On Forever"
                          : L"Synth Mix 2025";
        synth.entries = { yt_entry(kYtB1, L"Neon Synth One", L"Synth Wave", 180.0),
                          yt_entry(kYtB2, L"Neon Synth Two", L"Synth Wave", 200.0),
                          yt_entry(kYtB3, L"Neon Synth Three", L"Synth Wave", 220.0) };
        YouTubePlaylist local_list;
        local_list.id = L"local_qa1";
        local_list.url = kYouTubeLocalPlaylistUrl;
        local_list.title = L"My Local List";
        local_list.entries = { yt_entry(kYtC1, L"Local Clip One", L"Me", 100.0),
                               yt_entry(kYtC2, L"Local Clip Two", L"Me", 120.0) };
        YouTubePlaylist fav;
        fav.id = L"local_mtv2000";
        fav.url = kYouTubeLocalPlaylistUrl;
        fav.title = L"MTV 2000 Hits";
        fav.entries = { yt_entry(kYtD1, L"MTV Hit One", L"MTV", 190.0),
                        yt_entry(kYtD2, L"MTV Hit Two", L"MTV", 210.0) };
        app.youtube_playlists_ = { yliked, synth, local_list, fav };

        app.settings_.user_radios = {
            UserRadio{ long_texts
                           ? L"A Very Long Radio Station Name That Keeps Going Without Any Break At All"
                           : L"QA Radio One",
                       L"https://fake.invalid/one.mp3", L"mp3" },
            UserRadio{ L"QA Radio Two", L"https://fake.invalid/two.mp3", L"mp3" },
        };
        app.build_radio_catalog_tracks();
        app.settings_.youtube_last_song_searches = { L"synthwave" };
        app.settings_.youtube_last_playlist_searches = { L"mixes" };
        app.settings_.radio_last_searches = { L"jazz fm" };

        app.recompute_view();
        app.update_current_row();

        mw.app_ = &app;
        mw.dpi_ = 96;
        mw.client_w_ = 1120;
        mw.client_h_ = 720;
        mw.recreate_fonts();
        mw.track_list_.set_dpi(96);
        mw.sidebar_.set_dpi(96);
        mw.playlist_.set_dpi(96);
        mw.transport_.set_dpi(96);
        mw.on_view_changed(false, true);
    }

    void paint(const char* step, const wchar_t* suffix)
    {
        mw.layout();
        const std::wstring path = g_out_dir + L"\\" + suffix;
        const bool ok = qa_paint_current(mw, path);
        qc(step, ok, "png=" + to_utf8(path));
    }

    void setup_youtube_song_search()
    {
        const std::wstring q = L"synthwave";
        std::vector<Track> results = {
            yt_track(kYtS1, L"Search Song One", L"Search Chan", 150.0),
            yt_track(kYtS2, L"Search Song Two", L"Search Chan", 160.0),
            yt_track(kYtS3, L"Search Song Three", L"Other Chan", 170.0),
        };
        app.youtube_search_kind_ = YouTubeSearchKind::Songs;
        app.youtube_query_ = q;
        app.youtube_search_title_ = q;
        app.youtube_search_tracks_ = results;
        app.youtube_search_shown_ = 25;
        app.youtube_has_more_[0] = false;
        app.youtube_song_result_cache_.clear();
        app.youtube_song_result_cache_.push_back({ q, results });
        app.youtube_song_search_cache_ = results;
        app.youtube_song_search_cache_query_ = q;
        app.restore_youtube_search();
    }

    void setup_youtube_playlist_search()
    {
        const std::wstring q = L"mixes";
        std::vector<Track> results;
        Track saved;
        saved.path = L"https://www.youtube.com/playlist?list=PLsaved0001";
        saved.title = L"Synth Mix 2025";
        saved.artist = L"Channel Saved";
        results.push_back(saved);
        Track unsaved;
        unsaved.path = L"https://www.youtube.com/playlist?list=PLunsaved999";
        unsaved.title = L"Unsaveable Mix";
        unsaved.artist = L"Channel Other";
        results.push_back(unsaved);
        app.youtube_search_kind_ = YouTubeSearchKind::Playlists;
        app.youtube_query_ = q;
        app.youtube_search_title_ = q;
        app.youtube_search_tracks_ = results;
        app.youtube_search_shown_ = 25;
        app.youtube_has_more_[1] = false;
        app.youtube_playlist_result_cache_.clear();
        app.youtube_playlist_result_cache_.push_back({ q, results });
        app.youtube_playlist_search_cache_ = results;
        app.youtube_playlist_search_cache_query_ = q;
        app.restore_youtube_search();
    }

    std::vector<Track> fake_radio_search_tracks()
    {
        std::vector<Track> out;
        Track a;
        a.path = L"https://fake.invalid/radio/jazz-one";
        a.title = L"Jazz One FM";
        a.artist = L"jazz,smooth";
        a.album = L"US";
        a.format_ext = L"mp3";
        out.push_back(a);
        Track b;
        b.path = L"https://fake.invalid/radio/jazz-two";
        b.title = L"Jazz Two Radio";
        b.artist = L"jazz";
        b.album = L"UK";
        b.format_ext = L"aac";
        out.push_back(b);
        return out;
    }

    void setup_radio_search()
    {
        const std::wstring q = L"jazz fm";
        std::vector<Track> results = fake_radio_search_tracks();
        app.radio_query_ = q;
        app.radio_search_title_ = q;
        app.radio_search_tracks_ = results;
        app.radio_search_shown_ = 25;
        app.radio_has_more_ = false;
        app.radio_result_cache_.clear();
        app.radio_result_cache_.push_back({ q, results });
        app.restore_radio_search();
    }

    void simulate_unsaved_playlist_preview()
    {
        auto state = std::make_shared<App::YouTubePendingImport>();
        state->id = L"PLunsaved999";
        state->save = false;
        state->open_after = true;
        state->playlist.id = L"PLunsaved999";
        state->playlist.url = L"https://www.youtube.com/playlist?list=PLunsaved999";
        state->playlist.title = L"Unsaveable Mix";
        state->playlist.entries = { yt_entry(kYtS1, L"Search Song One", L"Search Chan", 150.0),
                                    yt_entry(kYtS2, L"Search Song Two", L"Search Chan", 160.0) };
        state->ok = true;
        state->done = true;
        app.youtube_imports_.push_back(state);
        app.drain_youtube_imports();
    }

    void set_player_state(PlayerState state, double position = 0.0, double duration = 0.0)
    {
        if (!app.player_.impl_)
            return;
        std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
        app.player_.impl_->state_ = state;
        app.player_.impl_->position_ = position;
        app.player_.impl_->duration_ = duration;
    }

    std::vector<std::wstring> queue_paths() const
    {
        std::vector<std::wstring> paths;
        for (size_t i = 0; i < app.queue_.size(); ++i) {
            const Track* t = app.queue_.track_at(i);
            paths.push_back(t ? t->path : std::wstring());
        }
        return paths;
    }

    int playlist_index(const wchar_t* name) const
    {
        for (size_t i = 0; i < app.saved_playlists().size(); ++i) {
            if (app.saved_playlists()[i].name == name)
                return static_cast<int>(i);
        }
        return -1;
    }

    int yt_index(const wchar_t* id) const
    {
        for (size_t i = 0; i < app.youtube_playlists().size(); ++i) {
            if (app.youtube_playlists()[i].id == id)
                return static_cast<int>(i);
        }
        return -1;
    }
};

// ---------------------------------------------------------------------------
// Hit-test / click helpers
// ---------------------------------------------------------------------------

POINT rect_center(const RECT& r)
{
    return POINT{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
}

POINT row_point(MainWindow& mw, int row)
{
    const RECT col = mw.track_list_.column_rect(COL_TITLE);
    const RECT rr = mw.track_list_.row_rect(row);
    return POINT{ (col.left + col.right) / 2, (rr.top + rr.bottom) / 2 };
}

bool hit_is_row(MainWindow& mw, POINT pt, int row, size_t count)
{
    const TrackListHit hit = mw.track_list_.hit_test(pt, count);
    return hit.kind == TrackListHit::Row && hit.row == row &&
           mw.track_list_.like_button_row_at(pt, count) < 0;
}

void qa_click(MainWindow& mw, POINT pt, bool ctrl, bool shift)
{
    mw.mouse_button_state_ = MK_LBUTTON | (ctrl ? MK_CONTROL : 0u) |
                             (shift ? MK_SHIFT : 0u);
    mw.on_mouse_down(pt);
    mw.press_ctrl_ = ctrl;
    mw.press_shift_ = shift;
    mw.on_mouse_up(pt);
    mw.mouse_button_state_ = 0;
}

void qa_dblclick(MainWindow& mw, POINT pt)
{
    qa_click(mw, pt, false, false);
    mw.mouse_button_state_ = MK_LBUTTON;
    mw.on_mouse_dblclk(pt);
    mw.mouse_button_state_ = 0;
}

void qa_rclick(MainWindow& mw, POINT pt, const wchar_t* pick = nullptr)
{
    g_menu.clear();
    g_pick_text = pick ? pick : L"";
    g_pick_active = pick != nullptr;
    mw.on_rbutton_up(pt);
    g_pick_active = false;
    g_pick_text.clear();
}

// Finds a clickable point inside the sidebar that hit-tests to pred,
// scrolling the sidebar when the row is below the fold.
POINT find_sidebar(MainWindow& mw, const std::function<bool(const SidebarHit&)>& pred)
{
    auto scan = [&]() -> POINT {
        for (const auto& row : mw.sidebar_.visible_rows_) {
            const RECT r = row.rect;
            if (r.right <= r.left || r.bottom <= r.top)
                continue;
            const int cy = (r.top + r.bottom) / 2;
            if (cy < mw.sidebar_.bounds_.top || cy >= mw.sidebar_.bounds_.bottom)
                continue;
            const int xs[] = { (r.left + r.right) / 2, r.left + 10, r.right - 16,
                               r.left + 60, r.left + 26 };
            for (int x : xs) {
                const POINT pt{ x, cy };
                if (pred(mw.sidebar_.hit_test(pt)))
                    return pt;
            }
        }
        for (int t = 0; t < 3; ++t) {
            const RECT r = mw.sidebar_.rc_tabs_[t];
            if (r.right <= r.left || r.bottom <= r.top)
                continue;
            const POINT pt = rect_center(r);
            if (pred(mw.sidebar_.hit_test(pt)))
                return pt;
        }
        return POINT{ -1, -1 };
    };
    POINT p = scan();
    if (p.x >= 0)
        return p;
    const int saved_first = mw.sidebar_.first_row_;
    mw.sidebar_.scroll_rows(-10000);
    for (int step = 0; step < 1000; ++step) {
        p = scan();
        if (p.x >= 0)
            return p;
        const int before = mw.sidebar_.first_row_;
        mw.sidebar_.scroll_rows(1);
        if (mw.sidebar_.first_row_ == before)
            break;
    }
    mw.sidebar_.scroll_rows(saved_first);
    return POINT{ -1, -1 };
}

bool click_sidebar(MainWindow& mw, const std::function<bool(const SidebarHit&)>& pred)
{
    const POINT pt = find_sidebar(mw, pred);
    if (pt.x < 0)
        return false;
    qa_click(mw, pt, false, false);
    return true;
}

// Queue row point verified through playlist_.hit_test.
POINT find_queue_point(App& app, MainWindow& mw, int row)
{
    const RECT r = mw.playlist_.queue_row_rect(row);
    if (r.right <= r.left || r.bottom <= r.top)
        return POINT{ -1, -1 };
    const size_t count = app.queue_count();
    const int cy = (r.top + r.bottom) / 2;
    const int xs[] = { r.left + (r.right - r.left) / 4,
                       (r.left + r.right) / 2,
                       r.left + (r.right - r.left) / 8,
                       r.left + (r.right - r.left) * 3 / 8 };
    for (int x : xs) {
        const POINT pt{ x, cy };
        const PlaylistHit hit = mw.playlist_.hit_test(pt, count);
        if (hit.kind == PlaylistHit::Row && hit.row == row &&
            mw.playlist_.like_button_row_at(pt, app, count) < 0 &&
            mw.playlist_.autoplay_like_button_at(pt, app) < 0 &&
            mw.playlist_.autoplay_add_button_at(pt, app) < 0) {
            return pt;
        }
    }
    return POINT{ -1, -1 };
}

const wchar_t* tab_name(SidebarTab tab)
{
    return tab == SidebarTab::Local ? L"Local" : (tab == SidebarTab::Radio ? L"Radio" : L"YouTube");
}

std::string local_track_menu_expected(bool liked, bool play_next, bool in_playlist)
{
    std::string s = "Play";
    if (play_next)
        s += " | Play Next";
    s += " | Add to Queue / ";
    s += liked ? "Remove from Liked Songs" : "Add to Liked Songs";
    s += " | Add to Playlist > (Liked Songs, Road Trip 2025, Empty List, Temp Mix, ---, New Playlist...)";
    s += " / Go to > (Artist, Album, Folder)";
    if (in_playlist)
        s += " | Go to song"; // (b) playlist-view row menu: queue origin is Road Trip
    s += " / Share > (Copy Path, Reveal in Explorer)";
    if (in_playlist)
        s += " / Remove from Playlist";
    return s;
}

std::string yt_song_menu_expected(bool liked, bool play_next, bool remove_from_playlist)
{
    std::string s = "Play";
    if (play_next)
        s += " | Play Next";
    s += " | Add to Queue / ";
    s += liked ? "Remove from Liked Songs" : "Add to Liked Songs";
    s += " | Add to YouTube Playlist > (Liked Songs, Synth Mix 2025, My Local List, ---, New Playlist...)";
    if (remove_from_playlist)
        s += " / Go to song"; // playlist-view row menu: queue origin is Synth Mix 2025
    s += " / Share > (Copy Link)";
    if (remove_from_playlist)
        s += " / Remove from Playlist";
    return s;
}

std::string saved_playlist_menu_expected(bool liked_system)
{
    if (liked_system)
        return "Play | Add to Queue";
    return "Play | Add to Queue / Share > (Reveal in Explorer, Export M3U8...) / Rename... | Duplicate / Delete";
}

std::string yt_playlist_menu_expected(int kind) // 0 = non-local saved, 1 = local, 2 = liked
{
    if (kind == 0)
        return "Play | Add to Queue / Share > (Copy Link) / Refresh / Rename... / Remove";
    if (kind == 1)
        return "Play | Add to Queue / Rename... / Remove";
    return "Play | Add to Queue";
}

std::string folder_menu_expected(bool root)
{
    std::string s =
        "Play | Add to Queue / Add to Playlist > (Liked Songs, Road Trip 2025, Empty List, Temp Mix, ---, New Playlist...) / Share > (Reveal in Explorer)";
    if (root)
        s += " / Rescan / Remove from Library";
    return s;
}

std::string radio_row_menu_expected(bool liked)
{
    return std::string("Play / ") + (liked ? "Remove from Liked Radios" : "Add to Liked Radios") +
           " / Share > (Copy Stream URL)";
}

int category_for_flat(int flat_index, const RadioCategory*& category_out)
{
    category_out = nullptr;
    if (flat_index < 0)
        return -1;
    int base = 0;
    for (const RadioCategory& category : radio_catalog()) {
        const int count = static_cast<int>(category.stations.size());
        if (flat_index < base + count) {
            category_out = &category;
            return flat_index - base;
        }
        base += count;
    }
    return -1;
}

std::string recent_menu_expected(bool radio)
{
    if (radio)
        return "Play / Refresh | Rename... / Remove";
    return "Play | Add to Queue / Refresh | Rename... / Remove";
}

std::string now_playing_local_expected(bool liked, bool can_folder)
{
    std::string s = "Play | Play Next | Add to Queue / ";
    s += liked ? "Remove from Liked Songs" : "Add to Liked Songs";
    s += " | Add to Playlist > (Liked Songs, Road Trip 2025, Empty List, Temp Mix, ---, New Playlist...)";
    s += " / Go to > (Artist, Album";
    if (can_folder)
        s += ", Folder";
    s += ") | Go to song / Share > (Copy Path, Reveal in Explorer)";
    return s;
}

std::string now_playing_yt_expected(bool liked)
{
    std::string s = "Play | Play Next | Add to Queue / ";
    s += liked ? "Remove from Liked Songs" : "Add to Liked Songs";
    s += " | Add to YouTube Playlist > (Liked Songs, Synth Mix 2025, My Local List, ---, New Playlist...)";
    s += " / Go to song / Share > (Copy Link)";
    return s;
}

// ===========================================================================
// Area A: click / double-click / right-click behavior per source
// ===========================================================================

void test_area_a()
{
    // ---- A1: local library rows ------------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const size_t count = app.row_count();

        // Visible-row hit rects must map back to the same on-screen row
        // rectangles used for hover repaint invalidation.
        bool hover_rects_ok = true;
        for (const auto& row : mw.sidebar_.visible_rows_) {
            const POINT pt{ (row.rect.left + row.rect.right) / 2,
                            (row.rect.top + row.rect.bottom) / 2 };
            const SidebarHit hit = mw.sidebar_.hit_test(pt);
            if (hit.kind == SidebarHit::None)
                continue;
            const RECT mapped = mw.sidebar_.row_rect_for_hit(hit);
            if (mapped.left != row.rect.left || mapped.top != row.rect.top ||
                mapped.right != row.rect.right || mapped.bottom != row.rect.bottom)
                hover_rects_ok = false;
        }
        qc("A.sidebar_visible_row_hover_rects", hover_rects_ok,
           hover_rects_ok ? "" : "row_rect_for_hit mismatch");

        const POINT p2 = row_point(mw, 2);
        const bool geom2 = hit_is_row(mw, p2, 2, count);
        const std::wstring row2_path = app.visible_track(2) ? app.visible_track(2)->path : L"";
        qa_click(mw, p2, false, false);
        qc("A.local_click_selects_only", geom2 &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               app.queue_.empty() && app.view_mode() == ViewMode::AllTracks &&
               app.player_state() == PlayerState::Stopped,
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()) +
               " queue=" + std::to_string(app.queue_.size()));
        f.paint("A.local_click_png", L"a_local_click.png");

        // Double-click row 2 -> queue only that track.
        qa_dblclick(mw, p2);
        qc("A.local_dblclick_single_track",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == row2_path &&
               app.view_mode() == ViewMode::AllTracks &&
               app.queue_origin_title() == L"All Tracks" &&
               app.queue_header_title() == L"Queue \u00B7 All Tracks",
           "queue=" + std::to_string(app.queue_.size()) +
               " cur_path=" + (app.queue_.current() ? to_utf8(app.queue_.current()->path) : "null") +
               " origin=" + to_utf8(app.queue_header_title()));
        f.paint("A.local_dblclick_png", L"a_local_dblclick.png");

        // Multi-selection preserved; double-click plays selection only.
        qa_click(mw, row_point(mw, 1), false, false);
        qa_click(mw, row_point(mw, 4), true, false);
        const std::vector<int> pre = mw.track_list_.selected_rows();
        const bool sel_ok = pre == std::vector<int>({ 1, 4 });
        const std::wstring p1 = app.visible_track(1) ? app.visible_track(1)->path : L"";
        const std::wstring p4 = app.visible_track(4) ? app.visible_track(4)->path : L"";
        qa_dblclick(mw, row_point(mw, 4));
        const auto qp = f.queue_paths();
        const bool ok = sel_ok && app.queue_.size() == 2 && qp.size() == 2 &&
                        qp[0] == p1 && qp[1] == p4 &&
                        app.queue_.current_index() == 1 &&
                        mw.track_list_.selected_rows() == pre;
        qc("A.local_dblclick_multi_preserves_selection", ok,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()));
        f.paint("A.local_multi_png", L"a_local_multi.png");

        // Enter agrees with double-click for the same selection.
        qa_click(mw, row_point(mw, 1), false, false);
        qa_click(mw, row_point(mw, 4), true, false);
        mw.playlist_active_ = false;
        mw.search_focused_ = false;
        mw.on_key_down(VK_RETURN);
        const auto qp_enter = f.queue_paths();
        qc("A.local_enter_matches_dblclick",
           qp_enter == qp && app.queue_.current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()));

        // Right-click outside the selection selects only that row, never
        // navigates/plays; menu items == local track row contract.
        const std::vector<std::wstring> before_q = f.queue_paths();
        const int before_cur = app.queue_.current_index();
        qa_rclick(mw, row_point(mw, 6));
        const std::string desc = describe_menu(g_menu);
        const bool row6_liked =
            app.visible_track(6) && app.is_track_liked(*app.visible_track(6));
        qc("A.local_rclick_outside_selects_row_and_menu",
           mw.track_list_.selected_rows() == std::vector<int>{ 6 } &&
               f.queue_paths() == before_q && app.queue_.current_index() == before_cur &&
               app.view_mode() == ViewMode::AllTracks && menu_no_grey(g_menu) &&
               desc == local_track_menu_expected(row6_liked, true, false),
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()) + " menu=" + desc);
        f.paint("A.local_rclick_png", L"a_local_rclick.png");

        // Right-click inside the selection keeps it; context Play plays the
        // selection only (same helper as double-click/Enter).
        qa_click(mw, row_point(mw, 1), false, false);
        qa_click(mw, row_point(mw, 4), true, false);
        qa_rclick(mw, row_point(mw, 4), L"Play");
        const auto qp_ctx = f.queue_paths();
        qc("A.local_rclick_selection_context_play",
           qp_ctx.size() == 2 && qp_ctx == qp && app.queue_.current_index() == 1 &&
               mw.track_list_.selected_rows() == std::vector<int>({ 1, 4 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // Liked labels derive from live state.
        const int liked_row = app.find_visible_row_by_path(app.saved_playlists()[0].tracks[0].path);
        if (liked_row >= 0) {
            qa_rclick(mw, row_point(mw, liked_row));
            const std::string liked_desc = describe_menu(g_menu);
            qc("A.local_menu_liked_label_dynamic",
               liked_desc == local_track_menu_expected(true, true, false),
               "menu=" + liked_desc);
        } else {
            qc("A.local_menu_liked_label_dynamic", false, "liked row not visible");
        }
        // Row 1 is unliked; right-click with empty queue + not radio hides Play Next.
        app.clear_queue();
        mw.layout();
        qa_rclick(mw, row_point(mw, 1));
        const std::string no_next_desc = describe_menu(g_menu);
        qc("A.local_menu_play_next_hidden_no_queue",
           no_next_desc == local_track_menu_expected(false, false, false) &&
               !menu_has(g_menu, L"Play Next"),
           "menu=" + no_next_desc);

        // Local saved playlist view: whole playlist current = clicked.
        const int road = f.playlist_index(L"Road Trip 2025");
        qc("A.local_playlist_open_sidebar",
           click_sidebar(mw, [](const SidebarHit& h) {
               return h.kind == SidebarHit::Playlist && h.playlist == 1; // Road Trip 2025
           }) && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("A.local_playlist_png", L"a_local_playlist.png");

        const std::wstring pl0 = app.visible_track(0) ? app.visible_track(0)->path : L"";
        const std::wstring pl1 = app.visible_track(1) ? app.visible_track(1)->path : L"";
        const std::wstring pl2 = app.visible_track(2) ? app.visible_track(2)->path : L"";
        qc("A.local_playlist_click_selects_only",
           (qa_click(mw, row_point(mw, 1), false, false),
            mw.track_list_.selected_rows() == std::vector<int>{ 1 } && app.queue_.empty()),
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()));
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.local_playlist_dblclick_whole_playlist",
           app.queue_.size() == 3 && f.queue_paths() == std::vector<std::wstring>({ pl0, pl1, pl2 }) &&
               app.queue_.current_index() == 1 &&
               app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               app.queue_origin_title() == L"Road Trip 2025",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " header=" +
               to_utf8(app.queue_header_title()));
        f.paint("A.local_playlist_playing_png", L"a_local_playlist_playing.png");

        // Multi-selection inside playlist -> selected only.
        qa_click(mw, row_point(mw, 0), false, false);
        qa_click(mw, row_point(mw, 2), true, false);
        qa_dblclick(mw, row_point(mw, 2));
        const auto qp_pl_multi = f.queue_paths();
        qc("A.local_playlist_multi_queues_selected_only",
           qp_pl_multi == std::vector<std::wstring>({ pl0, pl2 }) &&
               app.queue_.current_index() == 1 &&
               mw.track_list_.selected_rows() == std::vector<int>({ 0, 2 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // Single row context Play / Enter also queue the whole playlist.
        qa_click(mw, row_point(mw, 1), false, false);
        qa_rclick(mw, row_point(mw, 1), L"Play");
        qc("A.local_playlist_context_play_whole",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
               f.queue_paths() == std::vector<std::wstring>({ pl0, pl1, pl2 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Menu inside editable saved playlist has Remove from Playlist last.
        qa_rclick(mw, row_point(mw, 1));
        const std::string pl_desc = describe_menu(g_menu);
        qc("A.local_playlist_menu_remove_last",
           pl_desc == local_track_menu_expected(false, true, true),
           "menu=" + pl_desc);
        mw.playlist_active_ = false;
        mw.search_focused_ = false;
        qa_click(mw, row_point(mw, 0), false, false);
        mw.on_key_down(VK_RETURN);
        qc("A.local_playlist_enter_whole",
           app.queue_.size() == 3 && app.queue_.current_index() == 0,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
    }

    // ---- A2: radio rows / groups -----------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;

        // First visit to the Radio tab shows the tab default (Liked Radios),
        // never a blank main pane.
        const POINT tab_radio_f = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabRadio;
        });
        if (tab_radio_f.x >= 0)
            qa_click(mw, tab_radio_f, false, false);
        qc("A.radio_tab_first_visit_default",
           tab_radio_f.x >= 0 && mw.sidebar_.tab() == SidebarTab::Radio &&
               app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
               app.row_count() == 2 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));

        // Liked Radios sidebar row: click opens the view, double-click plays
        // the collection, right-click menu is Play only.
        qc("A.radio_sidebar_liked_radios_click",
           click_sidebar(mw, [](const SidebarHit& h) { return h.kind == SidebarHit::RadioUser; }) &&
               app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
               app.row_count() == 2 && app.queue_.empty(),
           "rows=" + std::to_string(app.row_count()));
        f.paint("A.radio_liked_view_png", L"a_radio_liked_view.png");

        // Row inside Liked Radios view: single click selects only; double-click
        // queues ONLY that station (UI 3 table: Radio search / Liked Radios).
        const size_t user_rows = app.row_count();
        const std::wstring user_row1_path =
            app.visible_track(1) ? app.visible_track(1)->path : L"";
        qa_click(mw, row_point(mw, 1), false, false);
        qc("A.radio_liked_click_selects_only",
           mw.track_list_.selected_rows() == std::vector<int>{ 1 } && app.queue_.empty(),
           "rows=" + std::to_string(user_rows));
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.radio_liked_dblclick_single_station",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == user_row1_path &&
               app.radio_active() && !app.radio_group_queue() &&
               app.queue_header_title() == L"Queue \u00B7 Liked Radios",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " group=" +
               std::to_string(app.radio_group_queue()) + " header=" +
               to_utf8(app.queue_header_title()));
        f.paint("A.radio_liked_dblclick_png", L"a_radio_liked_dblclick.png");

        // Sidebar Liked Radios double-click plays the whole liked list context.
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        {
            const POINT tab_r2 = find_sidebar(mw2, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabRadio;
            });
            if (tab_r2.x >= 0)
                qa_click(mw2, tab_r2, false, false);
            const POINT rp = find_sidebar(mw2, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioUser;
            });
            if (rp.x >= 0) {
                mw2.mouse_button_state_ = MK_LBUTTON;
                mw2.on_mouse_down(rp);
                mw2.on_mouse_up(rp);
                mw2.mouse_button_state_ = 0;
                mw2.mouse_button_state_ = MK_LBUTTON;
                mw2.on_mouse_dblclk(rp);
                mw2.mouse_button_state_ = 0;
            }
            qc("A.radio_sidebar_liked_radios_dblclick_flow",
               rp.x >= 0 && app2.view_mode() == ViewMode::Radio && app2.radio_user_view() &&
                   app2.queue_.size() == 2 && app2.queue_.current_index() == 0 &&
                   app2.radio_active() && app2.radio_group_queue() &&
                   app2.queue_header_title() == L"Queue \u00B7 Liked Radios",
               "queue=" + std::to_string(app2.queue_.size()) + " cur=" +
                   std::to_string(app2.queue_.current_index()) + " header=" +
                   to_utf8(app2.queue_header_title()));
            f2.paint("A.radio_liked_collection_png", L"a_radio_liked_collection.png");
        }

        // Expand COUNTRIES then first group to reach RadioDefault rows.
        qc("A.radio_sidebar_countries_expand",
           click_sidebar(mw, [](const SidebarHit& h) {
               return h.kind == SidebarHit::CountriesHeader;
           }) && mw.sidebar_.is_section_expanded(SidebarSection::Countries),
           "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Countries)));
        const POINT gh = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RadioGroupHeader && h.fav_group == 0;
        });
        const bool gh_ok = gh.x >= 0;
        if (gh_ok)
            qa_click(mw, gh, false, false);
        const SidebarHit gh_hit = gh_ok ? mw.sidebar_.hit_test(gh) : SidebarHit{};
        qc("A.radio_sidebar_group_expand",
           gh_ok && gh_hit.kind == SidebarHit::RadioGroupHeader && gh_hit.fav_group == 0 &&
               app.view_mode() == ViewMode::Radio && app.radio_group_view() &&
               app.radio_view_group_name() == L"Argentina" &&
               app.queue_.size() == 1, // queue untouched by sidebar group click
           "hit=" + std::to_string(static_cast<int>(gh_hit.kind)) + " group=" +
               to_utf8(app.radio_view_group_name()));

        // Chevron still expands/collapses the inline station list.
        const POINT gh2 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RadioGroupHeader && h.fav_group == 0;
        });
        const SidebarHit gh2_hit = gh2.x >= 0 ? mw.sidebar_.hit_test(gh2) : SidebarHit{};
        if (gh2.x >= 0) {
            const POINT chevron{ gh2_hit.rect.left + 10, (gh2_hit.rect.top + gh2_hit.rect.bottom) / 2 };
            qa_click(mw, chevron, false, false);
            mw.layout();
        }
        const POINT station_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RadioDefault;
        });
        const SidebarHit station_hit = station_pt.x >= 0 ? mw.sidebar_.hit_test(station_pt) : SidebarHit{};
        const int station_flat = static_cast<int>(station_hit.root);
        qc("A.radio_sidebar_station_found",
           station_pt.x >= 0 && station_flat >= 0 &&
               station_flat < static_cast<int>(app.radio_default_count()),
           "flat=" + std::to_string(station_flat) + " title=" +
               (station_flat >= 0 && station_flat < static_cast<int>(app.radio_default_count())
                    ? to_utf8(app.radio_default_tracks()[static_cast<size_t>(station_flat)].title)
                    : std::string()));
        if (station_pt.x >= 0) {
            // Left click selects only: main view/scroll/selection/queue stay
            // untouched.
            app.open_user_radios();
            mw.layout();
            const POINT sp_click = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioDefault;
            });
            const size_t q_before = app.queue_.size();
            const int scroll_before = mw.track_list_.scroll_row();
            const std::vector<int> sel_before = mw.track_list_.selected_rows();
            if (sp_click.x >= 0)
                qa_click(mw, sp_click, false, false);
            qc("A.radio_sidebar_station_click_selects_only",
               sp_click.x >= 0 && app.view_mode() == ViewMode::Radio &&
                   app.radio_user_view() && app.queue_.size() == q_before &&
                   mw.sidebar_.selection_.kind == SidebarSelection::RadioDefault &&
                   mw.sidebar_.selection_.root == static_cast<size_t>(station_flat) &&
                   mw.track_list_.scroll_row() == scroll_before &&
                   mw.track_list_.selected_rows() == sel_before,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
                   std::to_string(static_cast<int>(mw.sidebar_.selection_.kind)) +
                   " queue=" + std::to_string(app.queue_.size()));

            // Back on sidebar station row: right-click menu, no navigation.
            const POINT sp2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioDefault;
            });
            qa_rclick(mw, sp2);
            const std::string sd = describe_menu(g_menu);
            qc("A.radio_sidebar_station_rclick_menu",
               sp2.x >= 0 && sd == radio_row_menu_expected(false) && menu_no_grey(g_menu),
               "menu=" + sd);

            // Double-click plays the station with its group context without
            // changing the main view.
            const RadioCategory* cat = nullptr;
            const int pos = category_for_flat(station_flat, cat);
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(sp2);
            mw.on_mouse_up(sp2);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(sp2);
            mw.mouse_button_state_ = 0;
            const size_t expected_group = cat ? cat->stations.size() : 0;
            qc("A.radio_sidebar_station_dblclick_group_context",
               sp2.x >= 0 && pos >= 0 && cat != nullptr &&
                   app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
                   app.queue_.size() == expected_group && app.radio_active() &&
                   app.radio_group_queue() &&
                   app.queue_.current_index() == pos &&
                   app.queue_.current() && app.queue_.current()->path == cat->stations[pos].url &&
                   app.queue_.track_at(0) &&
                   app.queue_.track_at(0)->path == cat->stations[0].url &&
                   app.queue_origin_title() == cat->name,
               "queue=" + std::to_string(app.queue_.size()) + " expected=" +
                   std::to_string(expected_group) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " expected_cur=" +
                   std::to_string(pos) + " origin=" + to_utf8(app.queue_origin_title()));
            f.paint("A.radio_group_play_png", L"a_radio_group_play.png");
        } else {
            qc("A.radio_sidebar_station_flows", false, "no RadioDefault row found");
        }

        // Sidebar radio group row (type B): double-click opens the group in
        // main only; never downloads or touches the queue.
        {
            const POINT gh_play = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::RadioGroupHeader && h.fav_group == 0;
            });
            const bool gh_play_ok = gh_play.x >= 0;
            const std::vector<std::wstring> q_before_group_row = f.queue_paths();
            const int cur_before_group_row = app.queue_.current_index();
            if (gh_play_ok) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(gh_play);
                mw.on_mouse_up(gh_play);
                mw.mouse_button_state_ = 0;
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_dblclk(gh_play);
                mw.mouse_button_state_ = 0;
            }
            qc("A.radio_sidebar_group_dblclick_no_play",
               gh_play_ok && app.view_mode() == ViewMode::Radio &&
                   app.radio_group_view() && app.radio_view_group_name() == L"Argentina" &&
                   f.queue_paths() == q_before_group_row &&
                   app.queue_.current_index() == cur_before_group_row,
               "group=" + to_utf8(app.radio_view_group_name()) + " queue=" +
                   std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()));
        }

        // Catalog group view: double-click a station row queues the visible
        // group list, current = clicked; menu Play/Add-Liked/Share.
        app.open_radio_group(L"80s");
        const size_t group_rows = app.row_count();
        mw.layout();
        const std::wstring grp_row2_path =
            (group_rows > 2 && app.visible_track(2)) ? app.visible_track(2)->path : L"";
        qc("A.radio_group_view_open",
           app.view_mode() == ViewMode::Radio && app.radio_group_view() && group_rows == 11,
           "rows=" + std::to_string(group_rows));
        if (group_rows > 2) {
            qa_click(mw, row_point(mw, 2), false, false);
            const size_t q_pre = app.queue_.size();
            qc("A.radio_group_click_selects_only",
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
                   app.queue_.size() == q_pre,
               "sel_rows=" + std::to_string(mw.track_list_.selected_rows().size()));
            qa_rclick(mw, row_point(mw, 2));
            const std::string rmenu = describe_menu(g_menu);
            const std::vector<std::wstring> q_before_group = f.queue_paths();
            qc("A.radio_group_station_rclick_menu",
               rmenu == radio_row_menu_expected(false) && f.queue_paths() == q_before_group,
               "menu=" + rmenu);
            qa_dblclick(mw, row_point(mw, 2));
            const auto qp = f.queue_paths();
            qc("A.radio_group_dblclick_visible_group",
               app.queue_.size() == group_rows && app.queue_.current_index() == 2 &&
                   qp.size() == group_rows && qp[2] == grp_row2_path &&
                   app.radio_active() && app.radio_group_queue() &&
                   app.queue_origin_title() == L"80s",
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " origin=" +
                   to_utf8(app.queue_origin_title()));
            f.paint("A.radio_group_view_png", L"a_radio_group_view.png");
        } else {
            qc("A.radio_group_flows", false, "group rows too small");
        }

        // Radio catalog view: visible list is the whole catalog.
        app.open_radio_all();
        const size_t cat_rows = app.row_count();
        mw.layout();
        if (cat_rows > 3) {
            const std::wstring cat_row3_path =
                app.visible_track(3) ? app.visible_track(3)->path : L"";
            qa_dblclick(mw, row_point(mw, 3));
            qc("A.radio_catalog_dblclick_visible_catalog",
               app.queue_.size() == cat_rows && app.queue_.current_index() == 3 &&
                   app.queue_.current() && app.queue_.current()->path == cat_row3_path &&
                   app.radio_active() && app.radio_group_queue() &&
                   app.queue_origin_title() == L"LightMusic Radios",
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " origin=" +
                   to_utf8(app.queue_origin_title()));
        } else {
            qc("A.radio_catalog_dblclick_visible_catalog", false, "catalog too small");
        }

        // Radio search view: play replaces queue with that one station.
        f.setup_radio_search();
        const size_t sr_rows = app.row_count();
        mw.layout();
        const std::wstring sr_row1_path =
            (sr_rows > 1 && app.visible_track(1)) ? app.visible_track(1)->path : L"";
        qa_click(mw, row_point(mw, 1), false, false);
        const size_t q_before_sr = app.queue_.size();
        qc("A.radio_search_click_selects_only",
           mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               app.queue_.size() == q_before_sr,
           "rows=" + std::to_string(sr_rows));
        qa_rclick(mw, row_point(mw, 1));
        const std::string sr_menu = describe_menu(g_menu);
        qc("A.radio_search_rclick_menu",
           sr_menu == radio_row_menu_expected(false), "menu=" + sr_menu);
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.radio_search_dblclick_single_station",
           sr_rows == 2 && app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == sr_row1_path &&
               app.radio_active() && !app.radio_group_queue() &&
               app.queue_header_title() == L"Queue \u00B7 Radio: jazz fm",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " header=" +
               to_utf8(app.queue_header_title()));
        f.paint("A.radio_search_play_png", L"a_radio_search_play.png");

        // Radio collection list (breadcrumb section children): single click
        // opens the group, double-click plays the group context.
        app.open_collection_list(CollectionKind::RadioCountries);
        const size_t cl_rows = app.row_count();
        mw.layout();
        qc("A.radio_collection_list_rows",
           app.view_mode() == ViewMode::CollectionList && cl_rows > 0,
           "rows=" + std::to_string(cl_rows));
        if (cl_rows > 0) {
            qa_click(mw, row_point(mw, 0), false, false);
            const bool opened = app.view_mode() == ViewMode::Radio && app.radio_group_view();
            const std::wstring opened_group = app.radio_view_group_id_;
            const size_t opened_rows = app.row_count();
            // On the collection list the double-click handler (play_list_row)
            // is the play trigger; exercise the handler directly on the list
            // view (a real first click already activated the child row).
            app.open_collection_list(CollectionKind::RadioCountries);
            mw.layout();
            {
                const POINT pt = row_point(mw, 0);
                const TrackListHit hit = mw.track_list_.hit_test(pt, app.row_count());
                mw.on_mouse_dblclk(pt);
                qc("A.radio_collection_row_dblclk_play_list_row",
                   opened && hit.kind == TrackListHit::Row && hit.row == 0 &&
                       app.view_mode() == ViewMode::Radio && app.radio_group_view() &&
                       app.queue_.size() > 1 && app.radio_active() && app.radio_group_queue() &&
                       app.queue_.current_index() == 0,
                   "opened=" + std::to_string(opened) + " group=" + to_utf8(opened_group) +
                       " opened_rows=" + std::to_string(opened_rows) + " view=" +
                       std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
                       std::to_string(app.queue_.size()) + " active=" +
                       std::to_string(app.radio_active()) + " gq=" +
                       std::to_string(app.radio_group_queue()) + " cur=" +
                       std::to_string(app.queue_.current_index()));
            }
        }
    }

    // ---- A3: YouTube song search / playlist search / saved playlist ------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;

        // YouTube song search rows.
        f.setup_youtube_song_search();
        const size_t yt_rows = app.row_count();
        const size_t saved_before = app.youtube_playlists().size();
        mw.layout();
        const std::wstring ys1 =
            app.visible_track(1) ? app.visible_track(1)->path : L"";
        qa_click(mw, row_point(mw, 1), false, false);
        qc("A.yt_song_click_selects_only",
           yt_rows == 3 && mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               app.queue_.empty() && app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_search_songs(),
           "rows=" + std::to_string(yt_rows));
        f.paint("A.yt_song_search_png", L"a_yt_song_search.png");
        qa_rclick(mw, row_point(mw, 1));
        const std::string ys_menu = describe_menu(g_menu);
        qc("A.yt_song_rclick_menu",
           ys_menu == yt_song_menu_expected(false, false, false) && menu_no_grey(g_menu),
           "menu=" + ys_menu);
        qa_dblclick(mw, row_point(mw, 1));
        qc("A.yt_song_dblclick_queues_only_that_song",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.queue_.current() && app.queue_.current()->path == ys1 &&
               app.youtube_playlists().size() == saved_before &&
               app.queue_header_title() == L"Queue \u00B7 YouTube: synthwave",
           "queue=" + std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));

        // Multi-selection in YouTube song search queues selected only.
        qa_click(mw, row_point(mw, 0), false, false);
        qa_click(mw, row_point(mw, 2), true, false);
        const std::wstring ys0 = app.visible_track(0) ? app.visible_track(0)->path : L"";
        const std::wstring ys2 = app.visible_track(2) ? app.visible_track(2)->path : L"";
        qa_dblclick(mw, row_point(mw, 2));
        qc("A.yt_song_multi_queues_selected_only",
           f.queue_paths() == std::vector<std::wstring>({ ys0, ys2 }) &&
               app.queue_.current_index() == 1 &&
               app.youtube_playlists().size() == saved_before &&
               mw.track_list_.selected_rows() == std::vector<int>({ 0, 2 }),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        qa_rclick(mw, row_point(mw, 2), L"Play");
        qc("A.yt_song_context_play_selection",
           f.queue_paths() == std::vector<std::wstring>({ ys0, ys2 }) &&
               app.queue_.current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // YouTube playlist search rows.
        f.setup_youtube_playlist_search();
        const size_t ytp_rows = app.row_count();
        mw.layout();
        const size_t pls_before = app.youtube_playlists().size();
        const std::vector<std::wstring> q_pls_before = f.queue_paths();
        const int q_pls_cur_before = app.queue_.current_index();
        qc("A.yt_playlist_search_view",
           ytp_rows == 2 && app.view_mode() == ViewMode::YouTubeSearch &&
               !app.youtube_search_songs(),
           "rows=" + std::to_string(ytp_rows));
        f.paint("A.yt_playlist_search_png", L"a_yt_playlist_search.png");
        qa_click(mw, row_point(mw, 1), false, false);
        qc("A.yt_playlist_search_click_selects_only",
           mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.view_mode() == ViewMode::YouTubeSearch,
           "sel=" + std::to_string(mw.track_list_.selected_rows().size()) + " queue=" +
               std::to_string(app.queue_.size()));
        qa_rclick(mw, row_point(mw, 1));
        const std::string pls_menu = describe_menu(g_menu);
        qc("A.yt_playlist_search_unsaved_rclick_menu",
           pls_menu == "Play | Add to Queue | Save Playlist / Share > (Copy Link)" &&
               menu_no_grey(g_menu) && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_playlists().size() == pls_before,
           "menu=" + pls_menu + " view=" + std::to_string(static_cast<int>(app.view_mode())));
        qa_rclick(mw, row_point(mw, 0));
        const std::string pls_saved_menu = describe_menu(g_menu);
        qc("A.yt_playlist_search_saved_rclick_menu_no_save",
           pls_saved_menu == "Play | Add to Queue / Share > (Copy Link)" &&
               !menu_has(g_menu, L"Save Playlist") && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.view_mode() == ViewMode::YouTubeSearch,
           "menu=" + pls_saved_menu + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()));

        // Double-click on the saved playlist result opens the saved playlist
        // view (no preview, nothing saved, nothing played).
        qa_dblclick(mw, row_point(mw, 0));
        qc("A.yt_playlist_search_saved_dblclick_opens_saved",
           app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == f.yt_index(L"PLsaved0001") &&
               !app.youtube_preview_active() && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.youtube_playlists().size() == pls_before,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " preview=" +
               std::to_string(app.youtube_preview_active()) + " queue_paths_same=" +
               std::to_string(f.queue_paths() == q_pls_before) + " queue=" +
               std::to_string(app.queue_.size()) + " pls=" +
               std::to_string(app.youtube_playlists().size()));

        // Unsaved playlist result: simulated import completion opens the
        // temporary preview, never saves, never queues/plays.
        f.setup_youtube_playlist_search();
        mw.layout();
        f.simulate_unsaved_playlist_preview();
        mw.layout();
        f.paint("A.yt_preview_png", L"a_yt_preview.png");
        qc("A.yt_playlist_search_unsaved_preview",
           app.view_mode() == ViewMode::YouTubePlaylist && app.youtube_preview_active() &&
               app.active_youtube_playlist() < 0 &&
               app.youtube_preview_playlist().title == L"Unsaveable Mix" &&
               app.row_count() == 2 && f.queue_paths() == q_pls_before &&
               app.queue_.current_index() == q_pls_cur_before &&
               app.youtube_playlists().size() == pls_before &&
               mw.playlist_.header_action_label_ == L"Save Playlist" &&
               mw.playlist_.header_action_rect().right > mw.playlist_.header_action_rect().left,
           "preview=" + std::to_string(app.youtube_preview_active()) + " rows=" +
               std::to_string(app.row_count()) + " saved=" +
               std::to_string(app.youtube_playlists().size()) + " queue_paths_same=" +
               std::to_string(f.queue_paths() == q_pls_before) + " save_label=" +
               to_utf8(mw.playlist_.header_action_label_) + " save_rect=" +
               std::to_string(mw.playlist_.header_action_rect().right >
                              mw.playlist_.header_action_rect().left));

        // Saved YouTube playlist view (via sidebar click).
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        const int synth_idx = f2.yt_index(L"PLsaved0001");
        // Switch to the YouTube tab first.
        const POINT tab_yt = find_sidebar(mw2, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabYouTube;
        });
        if (tab_yt.x >= 0)
            qa_click(mw2, tab_yt, false, false);
        const int liked_idx = f2.yt_index(kYouTubeLikedPlaylistId);
        qc("A.yt_sidebar_tab_first_visit",
           mw2.sidebar_.tab() == SidebarTab::YouTube &&
               app2.view_mode() == ViewMode::YouTubePlaylist &&
               app2.active_youtube_playlist() == liked_idx && app2.row_count() == 2 &&
               app2.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app2.view_mode())) + " active=" +
               std::to_string(app2.active_youtube_playlist()) + " rows=" +
               std::to_string(app2.row_count()));
        f2.paint("A.yt_tab_default_png", L"a_yt_tab_default.png");

        const POINT ytrow2 = find_sidebar(mw2, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth_idx;
        });
        qc("A.yt_sidebar_playlist_click_opens",
           ytrow2.x >= 0 && (qa_click(mw2, ytrow2, false, false), true) &&
               app2.view_mode() == ViewMode::YouTubePlaylist &&
               app2.active_youtube_playlist() == synth_idx && app2.row_count() == 3 &&
               !app2.youtube_preview_active() && app2.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app2.view_mode())) + " rows=" +
               std::to_string(app2.row_count()));
        f2.paint("A.yt_saved_playlist_png", L"a_yt_saved_playlist.png");

        const std::wstring yt_e0 =
            app2.visible_track(0) ? app2.visible_track(0)->path : L"";
        const std::wstring yt_e1 =
            app2.visible_track(1) ? app2.visible_track(1)->path : L"";
        const std::wstring yt_e2 =
            app2.visible_track(2) ? app2.visible_track(2)->path : L"";
        qa_click(mw2, row_point(mw2, 1), false, false);
        qc("A.yt_saved_playlist_click_selects_only",
           mw2.track_list_.selected_rows() == std::vector<int>{ 1 } && app2.queue_.empty(),
           "sel=" + std::to_string(mw2.track_list_.selected_rows().size()));
        qa_dblclick(mw2, row_point(mw2, 1));
        qc("A.yt_saved_playlist_dblclick_whole_playlist",
           app2.queue_.size() == 3 &&
               f2.queue_paths() == std::vector<std::wstring>({ yt_e0, yt_e1, yt_e2 }) &&
               app2.queue_.current_index() == 1 &&
               app2.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
           "queue=" + std::to_string(app2.queue_.size()) + " cur=" +
               std::to_string(app2.queue_.current_index()) + " header=" +
               to_utf8(app2.queue_header_title()));
        f2.paint("A.yt_saved_playlist_playing_png", L"a_yt_saved_playing.png");
        qa_click(mw2, row_point(mw2, 0), false, false);
        qa_click(mw2, row_point(mw2, 2), true, false);
        qa_dblclick(mw2, row_point(mw2, 2));
        qc("A.yt_saved_playlist_multi_selected_only",
           f2.queue_paths() == std::vector<std::wstring>({ yt_e0, yt_e2 }) &&
               app2.queue_.current_index() == 1 &&
               mw2.track_list_.selected_rows() == std::vector<int>({ 0, 2 }),
           "queue=" + std::to_string(app2.queue_.size()) + " cur=" +
               std::to_string(app2.queue_.current_index()));
        qa_rclick(mw2, row_point(mw2, 1));
        const std::string yt_pl_row_menu = describe_menu(g_menu);
        qc("A.yt_saved_playlist_row_rclick_menu",
           yt_pl_row_menu == yt_song_menu_expected(false, true, true) && menu_no_grey(g_menu),
           "menu=" + yt_pl_row_menu);

        // Sidebar YouTube playlist rows: right-click menus + double-click play.
        Fixture f3;
        App& app3 = f3.app;
        MainWindow& mw3 = f3.mw;
        const POINT tab_yt3 = find_sidebar(mw3, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabYouTube;
        });
        if (tab_yt3.x >= 0)
            qa_click(mw3, tab_yt3, false, false);
        const int synth3 = f3.yt_index(L"PLsaved0001");
        const int local3 = f3.yt_index(L"local_qa1");
        const int liked3 = f3.yt_index(kYouTubeLikedPlaylistId);
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == synth3;
            });
            qa_rclick(mw3, p);
            const std::string d = describe_menu(g_menu);
            qc("A.yt_sidebar_saved_rclick_menu",
               p.x >= 0 && d == yt_playlist_menu_expected(0) && menu_no_grey(g_menu) &&
                   app3.queue_.empty(),
               "menu=" + d);
        }
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == local3;
            });
            qa_rclick(mw3, p);
            const std::string d = describe_menu(g_menu);
            qc("A.yt_sidebar_local_rclick_menu",
               p.x >= 0 && d == yt_playlist_menu_expected(1), "menu=" + d);
        }
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == liked3;
            });
            qa_rclick(mw3, p);
            const std::string d = describe_menu(g_menu);
            qc("A.yt_sidebar_liked_rclick_menu",
               p.x >= 0 && d == yt_playlist_menu_expected(2), "menu=" + d);
        }
        {
            const POINT p = find_sidebar(mw3, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubePlaylist &&
                       static_cast<int>(h.youtube) == synth3;
            });
            const bool ok = p.x >= 0;
            if (ok) {
                mw3.mouse_button_state_ = MK_LBUTTON;
                mw3.on_mouse_down(p);
                mw3.on_mouse_up(p);
                mw3.mouse_button_state_ = 0;
                mw3.mouse_button_state_ = MK_LBUTTON;
                mw3.on_mouse_dblclk(p);
                mw3.mouse_button_state_ = 0;
            }
            qc("A.yt_sidebar_playlist_dblclick_plays_from_start",
               ok && app3.queue_.size() == 3 && app3.queue_.current_index() == 0 &&
                   app3.view_mode() == ViewMode::YouTubePlaylist &&
                   app3.active_youtube_playlist() == synth3 &&
                   app3.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
               "queue=" + std::to_string(app3.queue_.size()) + " header=" +
                   to_utf8(app3.queue_header_title()));
        }
    }

    // ---- A4: sidebar rows (playlists/folders/radio/recent) ----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;

        // Right-click sidebar saved playlist: never navigates; menu matches.
        const int road = f.playlist_index(L"Road Trip 2025");
        const POINT rp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
        });
        qa_rclick(mw, rp);
        const std::string d = describe_menu(g_menu);
        qc("A.sidebar_playlist_rclick_no_nav_menu",
           rp.x >= 0 && app.view_mode() == ViewMode::AllTracks && app.queue_.empty() &&
               d == saved_playlist_menu_expected(false) && menu_no_grey(g_menu),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " menu=" + d);

        // Liked Songs system row: Play/Add to Queue only.
        const int liked = f.playlist_index(kLikedSongsName);
        const POINT lp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == liked;
        });
        qa_rclick(mw, lp);
        const std::string dl = describe_menu(g_menu);
        qc("A.sidebar_liked_rclick_menu",
           lp.x >= 0 && dl == saved_playlist_menu_expected(true), "menu=" + dl);

        // Left click opens the playlist view; queue untouched.
        const POINT lp2 = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
        });
        qa_click(mw, lp2, false, false);
        qc("A.sidebar_playlist_left_click_opens",
           app.view_mode() == ViewMode::SavedPlaylist && app.active_saved_playlist() == road &&
               app.row_count() == 3 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));

        // Sidebar folder: right-click menu, no navigation; left click opens.
        const POINT fp = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        qa_rclick(mw, fp);
        const std::string df = describe_menu(g_menu);
        qc("A.sidebar_folder_rclick_no_nav_menu",
           fp.x >= 0 && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road &&
               df == folder_menu_expected(true) && menu_no_grey(g_menu),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " menu=" + df);
        const POINT fp2 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        qa_click(mw, fp2, false, false);
        qc("A.sidebar_folder_left_click_opens",
           app.view_mode() == ViewMode::Folder && app.folder_root_id() == 0 &&
               app.row_count() == 14 && app.queue_.empty(),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("A.sidebar_folder_view_png", L"a_sidebar_folder_view.png");

        // Folder chevron (type C): double-click toggles once; main view,
        // scroll and selection stay untouched.
        {
            const POINT rf = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
            });
            const SidebarHit rh = rf.x >= 0 ? mw.sidebar_.hit_test(rf) : SidebarHit{};
            const POINT chev{ rh.rect.left + 10, (rh.rect.top + rh.rect.bottom) / 2 };
            const bool chev_hit = rh.rect.right > rh.rect.left &&
                                  mw.sidebar_.hit_test(chev).kind == SidebarHit::Root &&
                                  mw.sidebar_.hit_test(chev).chevron;
            const bool expanded_before = mw.sidebar_.is_expanded(0);
            const int scroll_before = mw.track_list_.scroll_row();
            const std::vector<int> sel_before = mw.track_list_.selected_rows();
            if (chev_hit) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(chev);
                mw.on_mouse_up(chev);
                mw.mouse_button_state_ = 0;
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_dblclk(chev);
                mw.mouse_button_state_ = 0;
            }
            qc("A.sidebar_chevron_dblclick_toggles_once",
               chev_hit && mw.sidebar_.is_expanded(0) != expanded_before &&
                   app.view_mode() == ViewMode::Folder && app.folder_root_id() == 0 &&
                   mw.track_list_.scroll_row() == scroll_before &&
                   mw.track_list_.selected_rows() == sel_before,
               "expanded=" + std::to_string(mw.sidebar_.is_expanded(0)) +
                   " view=" + std::to_string(static_cast<int>(app.view_mode())));
            mw.sidebar_.set_expanded(0, expanded_before);
            mw.layout();
        }

        // Section header (type C): click toggles only the sidebar; main view,
        // scroll and selection are unchanged and pending sidebar play cancels.
        {
            const POINT ph = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::PlaylistsHeader;
            });
            const bool exp_before = mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            const int scroll_before = mw.track_list_.scroll_row();
            const std::vector<int> sel_before = mw.track_list_.selected_rows();
            app.pending_search_action_ = App::PendingSearchAction::Play;
            app.pending_search_query_ = L"pending-row";
            if (ph.x >= 0)
                qa_click(mw, ph, false, false);
            qc("A.sidebar_section_click_main_unchanged",
               ph.x >= 0 &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Playlists) != exp_before &&
                   app.view_mode() == ViewMode::Folder && app.folder_root_id() == 0 &&
                   mw.track_list_.scroll_row() == scroll_before &&
                   mw.track_list_.selected_rows() == sel_before &&
                   app.pending_search_action_ == App::PendingSearchAction::None,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) + " pending=" +
                   std::to_string(static_cast<int>(app.pending_search_action_)));
            if (mw.sidebar_.is_section_expanded(SidebarSection::Playlists) != exp_before)
                mw.sidebar_.toggle_section(SidebarSection::Playlists);
            mw.layout();
        }

        // Sidebar All Tracks menu: Play plays whole library; origin = All Tracks
        // even when another view is open. No navigation.
        app.open_saved_playlist(road);
        mw.layout();
        const POINT ap = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        qa_rclick(mw, ap);
        const std::string da = describe_menu(g_menu);
        qc("A.sidebar_all_tracks_rclick_menu_no_nav",
           ap.x >= 0 && da == "Play | Add to Queue" &&
               app.view_mode() == ViewMode::SavedPlaylist && app.queue_.empty(),
           "menu=" + da);
        const POINT ap2 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        qa_rclick(mw, ap2, L"Play");
        qc("A.sidebar_all_tracks_context_play_whole_library_origin",
           app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_origin_title() == L"All Tracks" &&
               app.queue_header_title() == L"Queue \u00B7 All Tracks" &&
               app.has_queue_origin() &&
               app.queue_origin_selection().kind == SidebarSelection::AllTracks,
           "queue=" + std::to_string(app.queue_.size()) + " origin=" +
               to_utf8(app.queue_header_title()));

        // Sidebar All Tracks double-click: plays whole library from row 0.
        app.open_saved_playlist(road);
        mw.layout();
        const POINT ap3 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        if (ap3.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(ap3);
            mw.on_mouse_up(ap3);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(ap3);
            mw.mouse_button_state_ = 0;
        }
        qc("A.sidebar_all_tracks_dblclick_whole_library",
           ap3.x >= 0 && app.view_mode() == ViewMode::AllTracks &&
               app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_origin_title() == L"All Tracks",
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " origin=" +
               to_utf8(app.queue_origin_title()));

        // Sidebar folder double-click: plays folder, origin = folder leaf.
        app.open_saved_playlist(road);
        mw.layout();
        const POINT fp3 = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        if (fp3.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(fp3);
            mw.on_mouse_up(fp3);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(fp3);
            mw.mouse_button_state_ = 0;
        }
        const std::wstring folder_leaf = path_display_name(L"C:\\__lm_render__\\music");
        qc("A.sidebar_folder_dblclick_plays_folder_origin",
           fp3.x >= 0 && app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_origin_title() == folder_leaf &&
               app.queue_header_title() == L"Queue \u00B7 " + folder_leaf &&
               app.queue_origin_selection().kind == SidebarSelection::Root,
           "queue=" + std::to_string(app.queue_.size()) + " origin=" +
               to_utf8(app.queue_origin_title()) + " expected=" + to_utf8(folder_leaf));

        // Sidebar saved playlist double-click (including the name label):
        // opens + plays whole playlist from the start.
        const POINT rp3 = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road &&
                   h.on_name;
        });
        if (rp3.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(rp3);
            mw.on_mouse_up(rp3);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(rp3);
            mw.mouse_button_state_ = 0;
        }
        qc("A.sidebar_playlist_dblclick_whole_from_start",
           rp3.x >= 0 && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.queue_.size() == 3 &&
               app.queue_.current_index() == 0 &&
               app.queue_origin_title() == L"Road Trip 2025",
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " origin=" +
               to_utf8(app.queue_origin_title()));

        // Shuffle on: double-clicking a playlist starts from a random track
        // (not always the first one), while the queue still holds the whole
        // playlist.
        {
            app.settings_.shuffle = true;
            const POINT sp_shuf = find_sidebar(mw, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::Playlist &&
                       static_cast<int>(h.playlist) == road && h.on_name;
            });
            std::unordered_set<int> starts;
            bool queue_ok = true;
            for (int i = 0; i < 24; ++i) {
                if (sp_shuf.x >= 0)
                    qa_dblclick(mw, sp_shuf);
                starts.insert(app.queue_.current_index());
                if (app.queue_.size() != 3 || app.queue_.current_index() < 0 ||
                    app.queue_.current_index() >= 3)
                    queue_ok = false;
            }
            qc("A.sidebar_playlist_shuffle_random_start",
               sp_shuf.x >= 0 && queue_ok && starts.size() >= 2 &&
                   app.view_mode() == ViewMode::SavedPlaylist &&
                   app.active_saved_playlist() == road,
               "starts=" + std::to_string(starts.size()) + " queue=" +
                   std::to_string(app.queue_.size()));
            app.settings_.shuffle = false;
        }

        // Sidebar smart list double-click (type B): opens list only; never
        // plays or touches the queue.
        const POINT sp = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::SmartList &&
                   h.smart_kind == SmartGroupKind::Artist;
        });
        const std::vector<std::wstring> q_before_smart = f.queue_paths();
        const int cur_before_smart = app.queue_.current_index();
        if (sp.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(sp);
            mw.on_mouse_up(sp);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(sp);
            mw.mouse_button_state_ = 0;
        }
        qc("A.sidebar_smart_list_dblclick_no_play",
           sp.x >= 0 && app.view_mode() == ViewMode::SmartList &&
               f.queue_paths() == q_before_smart &&
               app.queue_.current_index() == cur_before_smart,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));

        // Sidebar RECENT rows (YouTube songs + radio): click reopens cached
        // results, right-click menu matches contract, never touches queue.
        const POINT tab_yt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabYouTube;
        });
        qa_click(mw, tab_yt, false, false);
        // Inject cached song result for the recent entry.
        app.youtube_song_result_cache_ = { { L"synthwave",
            { yt_track(kYtS1, L"Search Song One", L"Search Chan", 150.0),
              yt_track(kYtS2, L"Search Song Two", L"Search Chan", 160.0) } } };
        mw.layout();
        // RECENT is collapsible and starts collapsed; expand it first.
        const POINT yt_recent_hdr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RecentHeader && h.last_source != 2;
        });
        qa_click(mw, yt_recent_hdr, false, false);
        mw.layout();
        const POINT yr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::LastSearch && h.last_source == 0 && h.last_index == 0;
        });
        const std::vector<std::wstring> q_before_recent = f.queue_paths();
        qa_rclick(mw, yr);
        const std::string dry = describe_menu(g_menu);
        qc("A.sidebar_recent_yt_rclick_menu",
           yr.x >= 0 && dry == recent_menu_expected(false) && menu_no_grey(g_menu) &&
               f.queue_paths() == q_before_recent &&
               app.view_mode() != ViewMode::YouTubeSearch,
           "menu=" + dry);
        qa_click(mw, yr, false, false);
        qc("A.sidebar_recent_yt_click_reopens_cached",
           yr.x >= 0 && app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_search_songs() && app.row_count() == 2 &&
               app.youtube_query() == L"synthwave" && !app.youtube_search_running() &&
               f.queue_paths() == q_before_recent && mw.search_focused_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " query=" + to_utf8(app.youtube_query()));

        const POINT tab_radio = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::TabRadio;
        });
        qa_click(mw, tab_radio, false, false);
        app.radio_result_cache_ = { { L"jazz fm", f.fake_radio_search_tracks() } };
        mw.layout();
        const POINT radio_recent_hdr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RecentHeader && h.last_source == 2;
        });
        qa_click(mw, radio_recent_hdr, false, false);
        mw.layout();
        const POINT rr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::LastSearch && h.last_source == 2 && h.last_index == 0;
        });
        const std::vector<std::wstring> q_before_rr = f.queue_paths();
        qa_rclick(mw, rr);
        const std::string drr = describe_menu(g_menu);
        qc("A.sidebar_recent_radio_rclick_menu",
           rr.x >= 0 && drr == recent_menu_expected(true) && menu_no_grey(g_menu) &&
               f.queue_paths() == q_before_rr &&
               app.view_mode() != ViewMode::RadioSearch,
           "menu=" + drr);
        qa_click(mw, rr, false, false);
        qc("A.sidebar_recent_radio_click_reopens_cached",
           rr.x >= 0 && app.view_mode() == ViewMode::RadioSearch &&
               app.row_count() == 2 && app.radio_query() == L"jazz fm" &&
               !app.radio_search_running() && f.queue_paths() == q_before_rr &&
               mw.search_focused_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));

        // YouTube playlist-search recent row is type B: click shows results;
        // double-click does not open the first playlist, change view or touch
        // the queue. Song-search recent rows stay A.
        {
            const POINT tab_yt2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabYouTube;
            });
            qa_click(mw, tab_yt2, false, false);
            Track mix;
            mix.path = L"https://www.youtube.com/playlist?list=PLsaved0001";
            mix.title = L"Synth Mix 2025";
            mix.artist = L"Channel Saved";
            app.youtube_playlist_result_cache_ = { { L"mixes", { mix } } };
            mw.layout();
            const POINT ypr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::LastSearch && h.last_source == 1 &&
                       h.last_index == 0;
            });
            const std::vector<std::wstring> q_before_ypr = f.queue_paths();
            qa_click(mw, ypr, false, false);
            const bool open_ok = ypr.x >= 0 && app.view_mode() == ViewMode::YouTubeSearch &&
                                 !app.youtube_search_songs() &&
                                 app.youtube_query() == L"mixes" && app.row_count() == 1;
            qa_dblclick(mw, ypr);
            qc("A.sidebar_recent_yt_playlist_dblclick_no_play",
               open_ok && app.view_mode() == ViewMode::YouTubeSearch &&
                   !app.youtube_search_songs() && app.youtube_query() == L"mixes" &&
                   f.queue_paths() == q_before_ypr,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) +
                   " queue=" + std::to_string(app.queue_.size()) +
                   " query=" + to_utf8(app.youtube_query()));
            const POINT tab_radio_back = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabRadio;
            });
            qa_click(mw, tab_radio_back, false, false);
            mw.layout();
        }

        // Headers: only the four tree headers have Collapse/Expand All; the
        // other section headers and tabs have no menu and never fold/play.
        {
            // Radio tab: MY RADIOS header / RECENT header no menu.
            const POINT my_radio = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::None;
            });
            // Use direct header rects via rows to probe coordinates when the
            // hit kind deliberately maps to None.
            auto row_header_point = [&](int row_type_int) -> POINT {
                for (const auto& row : mw.sidebar_.visible_rows_) {
                    if (static_cast<int>(row.type) == row_type_int) {
                        const POINT pt{ row.rect.left + 80,
                                        (row.rect.top + row.rect.bottom) / 2 };
                        if (pt.y >= mw.sidebar_.bounds_.top &&
                            pt.y < mw.sidebar_.bounds_.bottom)
                            return pt;
                    }
                }
                return POINT{ -1, -1 };
            };
            (void)my_radio;
            const POINT myrad_hdr = row_header_point(9); // SectionMyRadios
            if (myrad_hdr.x >= 0) {
                qa_rclick(mw, myrad_hdr);
                qc("A.sidebar_my_radios_header_no_menu", g_menu.empty(),
                   "menu_items=" + std::to_string(g_menu.size()) + " message=" +
                       describe_menu(g_menu));
            } else {
                qc("A.sidebar_my_radios_header_no_menu", false, "header not found");
            }
            const POINT rec_hdr = row_header_point(11); // SectionRecent
            if (rec_hdr.x >= 0) {
                qa_rclick(mw, rec_hdr);
                qc("A.sidebar_recent_header_no_menu", g_menu.empty(),
                   "menu_items=" + std::to_string(g_menu.size()) + " message=" +
                       describe_menu(g_menu));
            } else {
                qc("A.sidebar_recent_header_no_menu", false, "header not found");
            }
            // COUNTRIES/CATEGORIES headers: only Collapse All / Expand All.
            const POINT countries = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::CountriesHeader;
            });
            const bool exp_before = mw.sidebar_.is_section_expanded(SidebarSection::Countries);
            qa_rclick(mw, countries);
            const std::string dtree = describe_menu(g_menu);
            qc("A.sidebar_countries_header_menu",
               countries.x >= 0 && dtree == "Collapse All | Expand All" && menu_no_grey(g_menu) &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Countries) == exp_before,
               "menu=" + dtree);
            const POINT countries2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::CountriesHeader;
            });
            qa_rclick(mw, countries2, L"Expand All");
            qc("A.sidebar_countries_expand_all_action",
               mw.sidebar_.is_section_expanded(SidebarSection::Countries),
               "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Countries)));
            const POINT categories = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::CategoriesHeader;
            });
            qa_rclick(mw, categories);
            qc("A.sidebar_categories_header_menu",
               categories.x >= 0 && describe_menu(g_menu) == "Collapse All | Expand All",
               "menu=" + describe_menu(g_menu));
            // Tabs have no menu.
            const POINT t_yt = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabYouTube;
            });
            qa_rclick(mw, t_yt);
            qc("A.sidebar_tabs_no_menu", t_yt.x >= 0 && g_menu.empty(),
               "menu_items=" + std::to_string(g_menu.size()));
            // YouTube tab headers.
            qa_click(mw, t_yt, false, false);
            const POINT yt_hdr = row_header_point(17); // SectionYouTube
            if (yt_hdr.x >= 0) {
                qa_rclick(mw, yt_hdr);
                qc("A.sidebar_youtube_header_no_menu", g_menu.empty(),
                   "menu=" + describe_menu(g_menu));
            } else {
                qc("A.sidebar_youtube_header_no_menu", false, "header not found");
            }
            const POINT favs_hdr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FavsHeader;
            });
            const bool favs_before = mw.sidebar_.is_section_expanded(SidebarSection::Favs);
            qa_rclick(mw, favs_hdr);
            const std::string dfav = describe_menu(g_menu);
            qc("A.sidebar_favs_header_menu",
               favs_hdr.x >= 0 && dfav == "Collapse All | Expand All" &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Favs) == favs_before,
               "menu=" + dfav);
        }
        // Local tab: PLAYLISTS header has no menu; FOLDERS header has the
        // Collapse/Expand menu.
        {
            const POINT tab_local = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::TabLocal;
            });
            qa_click(mw, tab_local, false, false);
            mw.layout();
            auto local_header_point = [&](int row_type_int) -> POINT {
                for (const auto& row : mw.sidebar_.visible_rows_) {
                    if (static_cast<int>(row.type) == row_type_int) {
                        const POINT pt{ row.rect.left + 80,
                                        (row.rect.top + row.rect.bottom) / 2 };
                        if (pt.y >= mw.sidebar_.bounds_.top &&
                            pt.y < mw.sidebar_.bounds_.bottom)
                            return pt;
                    }
                }
                return POINT{ -1, -1 };
            };
            const POINT lib_hdr = local_header_point(0); // SectionLibrary
            const bool pl_expanded_before =
                mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            qa_rclick(mw, lib_hdr);
            qc("A.sidebar_library_header_no_menu",
               lib_hdr.x >= 0 && g_menu.empty() &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Playlists) ==
                       pl_expanded_before,
               "menu=" + describe_menu(g_menu));
            const POINT pl_hdr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::PlaylistsHeader;
            });
            const bool expanded_before = mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            qa_rclick(mw, pl_hdr);
            qc("A.sidebar_playlists_header_no_menu",
               pl_hdr.x >= 0 && g_menu.empty() &&
                   mw.sidebar_.is_section_expanded(SidebarSection::Playlists) == expanded_before,
               "menu=" + describe_menu(g_menu));
            const POINT folders_hdr = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FoldersHeader;
            });
            qa_rclick(mw, folders_hdr);
            const std::string dfold = describe_menu(g_menu);
            qc("A.sidebar_folders_header_menu",
               folders_hdr.x >= 0 && dfold == "Collapse All | Expand All",
               "menu=" + dfold);
            const POINT folders_hdr2 = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FoldersHeader;
            });
            qa_rclick(mw, folders_hdr2, L"Collapse All");
            qc("A.sidebar_folders_collapse_all_action",
               !mw.sidebar_.is_section_expanded(SidebarSection::Folders),
               "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Folders)));
        }
    }
}

// Sidebar row type values (SourceSidebar::Row::Type order).
enum SidebarRowTypeInt {
    SR_SectionLibrary = 0,
    SR_AllTracks = 1,
    SR_SmartListRow = 2,
    SR_SectionPlaylists = 3,
    SR_PlaylistsEmpty = 4,
    SR_PlaylistRow = 5,
    SR_SectionFolders = 6,
    SR_RootRow = 7,
    SR_ChildRow = 8,
    SR_SectionMyRadios = 9,
    SR_RadioUser = 10,
    SR_SectionRecent = 11,
    SR_LastSearchRow = 12,
    SR_SectionCountries = 13,
    SR_SectionCategories = 14,
    SR_SectionRadioGroup = 15,
    SR_RadioDefault = 16,
    SR_SectionYouTube = 17,
    SR_YouTubePlaylistRow = 18,
    SR_SectionFavs = 19,
    SR_SectionFavsGroup = 20,
};

int sidebar_origin_click_row(MainWindow& mw, int want_type, size_t playlist = 0,
                             bool check_playlist = false)
{
    mw.layout();
    const int r = mw.sidebar_.queue_origin_row();
    if (r < 0 || r >= static_cast<int>(mw.sidebar_.visible_rows_.size()))
        return -1;
    const auto& row = mw.sidebar_.visible_rows_[static_cast<size_t>(r)];
    if (static_cast<int>(row.type) != want_type)
        return -1;
    if (check_playlist && row.playlist != playlist)
        return -1;
    return r;
}

bool sidebar_row_is_header(int type_int)
{
    return type_int == SR_SectionLibrary || type_int == SR_SectionPlaylists ||
           type_int == SR_SectionFolders || type_int == SR_SectionMyRadios ||
           type_int == SR_SectionRecent || type_int == SR_SectionCountries ||
           type_int == SR_SectionCategories || type_int == SR_SectionYouTube ||
           type_int == SR_SectionFavs || type_int == SR_SectionFavsGroup ||
           type_int == SR_SectionRadioGroup;
}

// Region where the removed right-edge queue-origin speaker glyph used to be
// painted (UI §2): palette row right-82..-66, collapsed header right-52..-36.
// The new left marker must never paint accent ink here.
RECT sidebar_old_speaker_rect(MainWindow& mw, int row_index, bool header_row)
{
    mw.layout();
    if (row_index < 0 || row_index >= static_cast<int>(mw.sidebar_.visible_rows_.size()))
        return RECT{};
    const RECT r = mw.sidebar_.visible_rows_[static_cast<size_t>(row_index)].rect;
    const int dpi = mw.dpi_;
    const int mx = header_row ? r.right - MulDiv(52, dpi, 96) : r.right - MulDiv(82, dpi, 96);
    const int mid = (r.top + r.bottom) / 2;
    const int half = MulDiv(8, dpi, 96);
    return RECT{ mx, mid - half, mx + MulDiv(16, dpi, 96), mid + half };
}

// Leading slot that carries the left EQ-bars marker (UI §2/§9): the row's
// leading tile / glyph rect, or the header bars slot at left+28..+46
// (left+44..+62 for the FAVS/radio subgroup headers).
RECT sidebar_marker_slot(MainWindow& mw, int row_index)
{
    mw.layout();
    if (row_index < 0 || row_index >= static_cast<int>(mw.sidebar_.visible_rows_.size()))
        return RECT{};
    const auto& row = mw.sidebar_.visible_rows_[static_cast<size_t>(row_index)];
    const RECT r = row.rect;
    const int dpi = mw.dpi_;
    auto S = [dpi](int v) { return MulDiv(v, dpi, 96); };
    const int type = static_cast<int>(row.type);
    if (sidebar_row_is_header(type)) {
        const int left = (type == SR_SectionFavsGroup || type == SR_SectionRadioGroup)
                             ? r.left + S(44)
                             : r.left + S(28);
        return RECT{ left, r.top, left + S(102), r.bottom };
    }
    // Current marker (UI §2): 3px accent rail at the row's left edge.
    return RECT{ r.left + S(2), r.top + S(6), r.left + S(7), r.bottom - S(6) };
}

// Left EQ-bars marker present: accent ink in the leading slot AND no accent
// ink in the old right-edge speaker zone (never overlaps the label).
struct SidebarMarkerProbe {
    bool present = false;
    int slot_accent = -1;
    int right_accent = -1;
};

SidebarMarkerProbe sidebar_marker_probe(MainWindow& mw, int row_index, COLORREF accent)
{
    SidebarMarkerProbe out;
    if (row_index < 0 || row_index >= static_cast<int>(mw.sidebar_.visible_rows_.size()))
        return out;
    const RECT slot = sidebar_marker_slot(mw, row_index);
    const bool header = sidebar_row_is_header(
        static_cast<int>(mw.sidebar_.visible_rows_[static_cast<size_t>(row_index)].type));
    const RECT right = sidebar_old_speaker_rect(mw, row_index, header);
    out.slot_accent = qa_rect_stats(mw, slot, accent).accent;
    out.right_accent = qa_rect_stats(mw, right, accent).accent;
    out.present = out.slot_accent >= 16 && out.right_accent == 0;
    return out;
}

// Negative paint assertion for a non-marked row: no accent ink in its slot
// (plain glyph/icon) and none in the old right-edge zone.
bool sidebar_marker_absent(MainWindow& mw, int row_index, COLORREF accent)
{
    if (row_index < 0 || row_index >= static_cast<int>(mw.sidebar_.visible_rows_.size()))
        return false;
    const RECT slot = sidebar_marker_slot(mw, row_index);
    const bool header = sidebar_row_is_header(
        static_cast<int>(mw.sidebar_.visible_rows_[static_cast<size_t>(row_index)].type));
    const RECT right = sidebar_old_speaker_rect(mw, row_index, header);
    return qa_rect_stats(mw, slot, accent).accent == 0 &&
           qa_rect_stats(mw, right, accent).accent == 0;
}

int sidebar_row_of_type(MainWindow& mw, int type_int, int occurrence = 0)
{
    int seen = 0;
    for (int i = 0; i < static_cast<int>(mw.sidebar_.visible_rows_.size()); ++i) {
        if (static_cast<int>(mw.sidebar_.visible_rows_[static_cast<size_t>(i)].type) == type_int) {
            if (seen == occurrence)
                return i;
            ++seen;
        }
    }
    return -1;
}

// F5c: sidebar origin mark state after "Go to song": selection matches the
// expected origin row, the row is fully visible in the sidebar viewport and,
// when the scroll range allows (not clamped at the ends), centered within
// one row height of the viewport center.
struct SidebarMark {
    bool selected = false;
    bool visible = false;
    bool centered = false;
    int row_index = -1;
    int center_delta = -1;
};

SidebarMark sidebar_mark_state(MainWindow& mw, SidebarSelection::Kind kind, size_t playlist = 0,
                               size_t root = 0, size_t child = 0, size_t youtube = 0)
{
    SidebarMark out;
    mw.layout();
    SourceSidebar& sb = mw.sidebar_;
    const SidebarSelection& sel = sb.selection_;
    out.selected = sel.kind == kind &&
                   (kind != SidebarSelection::Playlist || sel.playlist == playlist) &&
                   (kind != SidebarSelection::Root || sel.root == root) &&
                   (kind != SidebarSelection::Child ||
                    (sel.root == root && sel.child == child)) &&
                   (kind != SidebarSelection::YouTubePlaylist || sel.youtube == youtube);
    const int idx = sb.selected_row_index();
    out.row_index = idx;
    if (idx < 0 || idx < sb.first_row_ ||
        idx - sb.first_row_ >= static_cast<int>(sb.visible_rows_.size()))
        return out;
    const RECT r = sb.visible_rows_[static_cast<size_t>(idx - sb.first_row_)].rect;
    const int rows_top = static_cast<int>(sb.bounds_.top) + sb.tabs_total_height();
    out.visible = r.bottom > r.top && r.top >= rows_top && r.bottom <= sb.bounds_.bottom;
    const int row_center = (r.top + r.bottom) / 2;
    const int view_center = rows_top + (static_cast<int>(sb.bounds_.bottom) - rows_top) / 2;
    out.center_delta = std::abs(row_center - view_center);
    const bool clamped = sb.first_row_ == 0 || sb.first_row_ >= sb.max_first_row_;
    out.centered = out.visible && (clamped || out.center_delta <= (r.bottom - r.top));
    return out;
}

POINT find_playlist_point(App& app, MainWindow& mw, PlaylistHit::Kind kind, int row)
{
    const RECT area = mw.rc_playlist_;
    if (area.right <= area.left || area.bottom <= area.top)
        return POINT{ -1, -1 };
    for (int y = area.top; y < area.bottom; y += 3) {
        for (int x = area.left + 16; x < area.right; x += 16) {
            const POINT p{ x, y };
            const PlaylistHit h = mw.playlist_.hit_test(p, app.queue_count());
            if (h.kind == kind && h.row == row &&
                mw.playlist_.like_button_row_at(p, app, app.queue_count()) < 0 &&
                mw.playlist_.autoplay_like_button_at(p, app) < 0 &&
                mw.playlist_.autoplay_add_button_at(p, app) < 0)
                return p;
        }
    }
    return POINT{ -1, -1 };
}

bool click_tab(Fixture& f, int idx)
{
    MainWindow& mw = f.mw;
    if (idx < 0 || idx > 2)
        return false;
    const RECT r = mw.sidebar_.rc_tabs_[idx];
    if (r.right <= r.left || r.bottom <= r.top)
        return false;
    const POINT p = rect_center(r);
    const SidebarHit::Kind want = idx == 0   ? SidebarHit::TabLocal
                                  : idx == 1 ? SidebarHit::TabRadio
                                             : SidebarHit::TabYouTube;
    if (mw.sidebar_.hit_test(p).kind != want)
        return false;
    qa_click(mw, p, false, false);
    return true;
}

bool click_crumb(Fixture& f, size_t index, const wchar_t* expected_text = nullptr)
{
    MainWindow& mw = f.mw;
    mw.layout();
    for (const auto& crumb : mw.crumbs_) {
        if (crumb.index != index)
            continue;
        if (expected_text && crumb.text != expected_text)
            return false;
        const POINT p = rect_center(crumb.rect);
        if (mw.crumb_at_point(p) < 0)
            return false;
        qa_click(mw, p, false, false);
        return true;
    }
    return false;
}

bool crumbs_are(MainWindow& mw, const std::vector<std::wstring>& expected)
{
    mw.layout();
    if (mw.crumbs_.size() != expected.size())
        return false;
    for (size_t i = 0; i < expected.size(); ++i) {
        if (mw.crumbs_[i].index != i || mw.crumbs_[i].text != expected[i])
            return false;
    }
    return true;
}

void key_with_alt(MainWindow& mw, WPARAM vk)
{
    BYTE ks[256] = {};
    ks[VK_MENU] = 0x80;
    SetKeyboardState(ks);
    mw.on_key_down(vk);
    BYTE clear[256] = {};
    SetKeyboardState(clear);
}

void key_with_ctrl_shift(MainWindow& mw, WPARAM vk)
{
    BYTE ks[256] = {};
    ks[VK_CONTROL] = 0x80;
    ks[VK_SHIFT] = 0x80;
    SetKeyboardState(ks);
    mw.on_key_down(vk);
    BYTE clear[256] = {};
    SetKeyboardState(clear);
}

bool player_state_is(App& app, PlayerState st)
{
    return app.player_state() == st;
}

// ===========================================================================
// Area B: what is shown when playing (markers, header, transport, tray)
// ===========================================================================

void test_area_b()
{
    // ---- B1: local saved playlist playback --------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        if (!click_sidebar(mw, [&](const SidebarHit& h) {
                return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
            })) {
            qc("B.local_open_playlist", false, "sidebar playlist row not found");
            return;
        }
        mw.layout();
        const Track expected =
            (app.row_count() > 1 && app.visible_track(1)) ? *app.visible_track(1) : Track{};
        f.set_player_state(PlayerState::Playing, 30.0, expected.duration_sec);
        qa_dblclick(mw, row_point(mw, 1));

        const TransportState st = app.transport_state();
        const TrayPanelState tp = app.tray_panel_state();
        const bool current_ok = app.queue_.current() &&
                                app.queue_.current()->path == expected.path;
        qc("B.local_queue_state",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 && current_ok &&
               app.queue_count() == 3 && app.queue_current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        qc("B.local_playing_row_model",
           app.view_mode() == ViewMode::SavedPlaylist && app.current_row() == 1 &&
               app.row_is_current(1) && !app.row_is_current(0) &&
               mw.painted_current_row_ == 1 && mw.painted_playing_,
           "current_row=" + std::to_string(app.current_row()) +
               " painted=" + std::to_string(mw.painted_current_row_) + " playing=" +
               std::to_string(mw.painted_playing_));
        qc("B.local_transport_now_playing",
           st.has_track && st.has_queue && st.player_state == PlayerState::Playing &&
               st.now_title == expected.title && st.now_artist == expected.artist &&
               st.now_album == expected.album && !st.live && !st.now_liked,
           "title=" + to_utf8(st.now_title) + " artist=" + to_utf8(st.now_artist) +
               " album=" + to_utf8(st.now_album));
        qc("B.local_tray_snapshot_playing",
           tp.has_track && tp.title == expected.title && tp.artist == expected.artist &&
               tp.player_state == PlayerState::Playing && tp.status_label == L"Playing" &&
               tp.status_kind == 1 && tp.has_origin &&
               tp.origin_text == L"From: Road Trip 2025" && !tp.live && !tp.liked &&
               tp.can_play && tp.can_prev && tp.can_next && tp.duration_sec > 0.0,
           "tray_title=" + to_utf8(tp.title) + " tray_artist=" + to_utf8(tp.artist) +
               " origin=" + to_utf8(tp.origin_text) + " status=" + to_utf8(tp.status_label));
        qc("B.local_queue_header_origin",
           app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               mw.playlist_.queue_title_ == L"Queue \u00B7 Road Trip 2025",
           "header=" + to_utf8(app.queue_header_title()) + " sidebar_title=" +
               to_utf8(mw.playlist_.queue_title_));
        // UI §2 (F1'): the sidebar marker is the LEFT EQ bars (3 accent bars
        // in the row's leading tile/glyph slot) for the playing source and
        // the queue origin; nothing is painted at the old right-edge speaker
        // zone. Positive control: the row's label still has ink.
        const COLORREF accent = app.theme_.accent;
        const int origin_row =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe origin_probe =
            sidebar_marker_probe(mw, origin_row, accent);
        const RECT row_rect = origin_row >= 0
            ? mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].rect : RECT{};
        const int dpi = mw.dpi_;
        const RECT label_probe{ row_rect.left + MulDiv(62, dpi, 96),
                                row_rect.top + MulDiv(8, dpi, 96),
                                row_rect.right - MulDiv(66, dpi, 96),
                                row_rect.bottom - MulDiv(8, dpi, 96) };
        const int label_ink = label_probe.right > label_probe.left
                                  ? qa_ink_in_rect(mw, label_probe) : -1;
        qc("B.local_origin_left_bars_row",
           origin_row >= 0 && mw.sidebar_.has_queue_origin_ &&
               mw.sidebar_.queue_origin_.kind == SidebarSelection::Playlist &&
               mw.sidebar_.queue_origin_.playlist == static_cast<size_t>(road) &&
               origin_probe.present && label_ink > 0,
           "origin_row=" + std::to_string(origin_row) + " slot_accent=" +
               std::to_string(origin_probe.slot_accent) + " right_accent=" +
               std::to_string(origin_probe.right_accent) + " label_ink=" +
               std::to_string(label_ink));
        // Playing-source row (folder root holding the current track) carries
        // the same left bars; a non-marked row (All Tracks) shows no bars.
        // The root row sits below the fold at 1120x720, so scroll it into
        // the viewport first and restore the top afterwards.
        const int saved_first_row = mw.sidebar_.first_row_;
        mw.sidebar_.scroll_rows(100);
        const int root_row = sidebar_row_of_type(mw, SR_RootRow);
        const SidebarMarkerProbe root_probe = sidebar_marker_probe(mw, root_row, accent);
        mw.sidebar_.scroll_rows(-100);
        mw.sidebar_.scroll_rows(saved_first_row - mw.sidebar_.first_row_);
        const int all_row = sidebar_row_of_type(mw, SR_AllTracks);
        qc("B.local_playing_source_marker",
           mw.sidebar_.playing_source_.kind == SidebarSelection::Root &&
               mw.sidebar_.playing_source_.root == 0 && root_row >= 0 && root_probe.present,
           "playing_source_kind=" +
               std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)) +
               " root_row=" + std::to_string(root_row) + " root_slot_accent=" +
               std::to_string(root_probe.slot_accent) + " root_right_accent=" +
               std::to_string(root_probe.right_accent));
        qc("B.local_non_marked_row_no_bars",
           all_row >= 0 && sidebar_marker_absent(mw, all_row, accent),
           "all_row=" + std::to_string(all_row));
        std::printf("QA_NOTE B sidebar marker: LEFT EQ bars on the playing-source "
                    "and queue-origin rows; the right-edge speaker glyph is removed "
                    "(UI §2)\n");
        f.paint("B.local_playing_png", L"b_local_playing.png");

        // Narrow sidebar (minimum app width kSidebarWidthMin): left bars stay in
        // the leading slot, the label still rasterizes and the right-edge zone
        // stays free of accent ink (no overlap, nothing clipped).
        {
            const int saved_sidebar_w = mw.sidebar_w_logical_;
            mw.sidebar_w_logical_ = kSidebarWidthMin;
            mw.layout();
            const int narrow_origin =
                sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
            const SidebarMarkerProbe np = sidebar_marker_probe(mw, narrow_origin, accent);
            const RECT nr = narrow_origin >= 0
                ? mw.sidebar_.visible_rows_[static_cast<size_t>(narrow_origin)].rect : RECT{};
            const RECT nlabel{ nr.left + MulDiv(62, dpi, 96), nr.top + MulDiv(8, dpi, 96),
                               nr.right - MulDiv(66, dpi, 96),
                               nr.bottom - MulDiv(8, dpi, 96) };
            const int nlabel_ink = nlabel.right > nlabel.left ? qa_ink_in_rect(mw, nlabel) : -1;
            const int narrow_width = static_cast<int>(mw.rc_sidebar_.right - mw.rc_sidebar_.left);
            f.paint("B.local_narrow_sidebar_png", L"b_local_playing_narrow_sidebar.png");
            qc("B.local_narrow_sidebar_left_bars_no_overlap",
               narrow_width == mw.s(kSidebarWidthMin) && narrow_origin >= 0 && np.present &&
                   nlabel_ink > 0 && np.right_accent == 0,
               "sidebar_w=" + std::to_string(narrow_width) + " slot_accent=" +
                   std::to_string(np.slot_accent) + " right_accent=" +
                   std::to_string(np.right_accent) + " label_ink=" +
                   std::to_string(nlabel_ink));
            // Animation: a different playing phase changes the bars' pixels
            // (heights), same slot; still no right-edge accent ink.
            const int before_accent = np.slot_accent;
            const int saved_phase = mw.playing_phase_;
            mw.playing_phase_ = saved_phase + 2;
            const SidebarMarkerProbe np2 = sidebar_marker_probe(mw, narrow_origin, accent);
            qc("B.local_marker_static_phase",
               np2.present && np2.slot_accent == before_accent,
               "phase0_accent=" + std::to_string(before_accent) + " phase2_accent=" +
                   std::to_string(np2.slot_accent));
            mw.playing_phase_ = saved_phase;
            mw.sidebar_w_logical_ = saved_sidebar_w;
            mw.layout();
        }

        // Paused: bars stay (frozen phase = same pixels across repaints),
        // header/origin model and playing-source marker survive.
        f.set_player_state(PlayerState::Paused, 30.0, expected.duration_sec);
        mw.on_playback_changed();
        const TransportState stp = app.transport_state();
        const TrayPanelState tpp = app.tray_panel_state();
        const int paused_origin =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe pp1 = sidebar_marker_probe(mw, paused_origin, accent);
        const SidebarMarkerProbe pp2 = sidebar_marker_probe(mw, paused_origin, accent);
        qc("B.local_paused_markers_survive",
           app.queue_.current_index() == 1 && stp.player_state == PlayerState::Paused &&
               app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               paused_origin >= 0 && pp1.present && pp2.slot_accent == pp1.slot_accent &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::Root &&
               tpp.status_label == L"Paused" && tpp.status_kind == 0 &&
               tpp.player_state == PlayerState::Paused,
           "tray_status=" + to_utf8(tpp.status_label) + " header=" +
               to_utf8(app.queue_header_title()) + " paused_slot_accent=" +
               std::to_string(pp1.slot_accent) + " right_accent=" +
               std::to_string(pp1.right_accent));
        f.paint("B.local_paused_png", L"b_local_paused.png");

        // Collapsed PLAYLISTS section: origin model resolves to the section
        // header, which carries the same left bars (+28..+46) with the label
        // shifted to +48; nothing at the right edge.
        if (click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::PlaylistsHeader;
            })) {
            const bool collapsed = !mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            const int hdr = sidebar_origin_click_row(mw, SR_SectionPlaylists);
            const RECT hdr_rect = hdr >= 0
                ? mw.sidebar_.visible_rows_[static_cast<size_t>(hdr)].rect : RECT{};
            const RECT hlabel{ hdr_rect.left + MulDiv(48, dpi, 96),
                               hdr_rect.top + MulDiv(8, dpi, 96),
                               hdr_rect.left + MulDiv(130, dpi, 96),
                               hdr_rect.bottom - MulDiv(8, dpi, 96) };
            const int hlabel_ink = hlabel.right > hlabel.left ? qa_ink_in_rect(mw, hlabel) : -1;
            const SidebarMarkerProbe hp = sidebar_marker_probe(mw, hdr, accent);
            qc("B.origin_left_bars_collapsed_section_header",
               collapsed && hdr >= 0 && app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
                   hp.present && hlabel_ink > 0,
               "collapsed=" + std::to_string(collapsed) + " hdr_row=" + std::to_string(hdr) +
                   " slot_accent=" + std::to_string(hp.slot_accent) + " right_accent=" +
                   std::to_string(hp.right_accent) + " label_ink=" + std::to_string(hlabel_ink));
        } else {
            qc("B.origin_left_bars_collapsed_section_header", false, "header click failed");
        }
        // Expand back: origin row model restored with the left bars again.
        click_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::PlaylistsHeader;
        });
        const int restored_origin =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe rp = sidebar_marker_probe(mw, restored_origin, accent);
        qc("B.origin_left_bars_row_after_expand",
           restored_origin >= 0 && rp.present,
           "expanded=" + std::to_string(mw.sidebar_.is_section_expanded(SidebarSection::Playlists)) +
               " slot_accent=" + std::to_string(rp.slot_accent) + " right_accent=" +
               std::to_string(rp.right_accent));

        // Tab switch (paused): header/origin survive; Local restores view.
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        click_tab(f, 2);
        const bool yt_ok = mw.sidebar_.tab() == SidebarTab::YouTube &&
                           app.view_mode() == ViewMode::YouTubePlaylist;
        const std::wstring header_on_yt = app.queue_header_title();
        const PlayerState state_on_yt = app.player_state();
        click_tab(f, 0);
        const bool local_back = mw.sidebar_.tab() == SidebarTab::Local &&
                                app.view_mode() == ViewMode::SavedPlaylist &&
                                app.active_saved_playlist() == road;
        qc("B.tab_switch_keeps_origin_queue_paused_state",
           yt_ok && local_back &&
               header_on_yt == L"Queue \u00B7 Road Trip 2025" &&
               header_on_yt == app.queue_header_title() && f.queue_paths() == q_before &&
               app.queue_.current_index() == cur_before &&
               player_state_is(app, PlayerState::Paused) && state_on_yt == PlayerState::Paused &&
               sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true) >= 0,
           "yt=" + std::to_string(yt_ok) + " local_back=" + std::to_string(local_back) +
               " header=" + to_utf8(header_on_yt));
        f.paint("B.local_tab_back_png", L"b_local_tab_back.png");
    }

    // ---- B2: folder origin + collapsed MUSIC FOLDERS header ---------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        f.set_player_state(PlayerState::Playing, 0.0, 100.0);
        const POINT root_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        bool ok = root_pt.x >= 0;
        if (ok) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(root_pt);
            mw.on_mouse_up(root_pt);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(root_pt);
            mw.mouse_button_state_ = 0;
        }
        const std::wstring leaf = path_display_name(L"C:\\__lm_render__\\music");
        qc("B.folder_origin_header_and_row",
           ok && app.queue_.size() == 14 && app.queue_.current_index() == 0 &&
               app.queue_header_title() == L"Queue \u00B7 " + leaf &&
               sidebar_origin_click_row(mw, SR_RootRow) >= 0 &&
               mw.sidebar_.queue_origin_.kind == SidebarSelection::Root,
           "header=" + to_utf8(app.queue_header_title()) + " rows=" +
               std::to_string(app.queue_.size()));
        if (click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::FoldersHeader;
            })) {
            qc("B.folder_origin_collapsed_section_header",
               !mw.sidebar_.is_section_expanded(SidebarSection::Folders) &&
                   sidebar_origin_click_row(mw, SR_SectionFolders) >= 0 &&
                   app.queue_header_title() == L"Queue \u00B7 " + leaf,
               "origin_row=" + std::to_string(mw.sidebar_.queue_origin_row()));
        } else {
            qc("B.folder_origin_collapsed_section_header", false, "folders header click failed");
        }
    }

    // ---- B3: YouTube playlist origin + collapsed parents -----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        // Open YouTube tab first (default = Liked Songs playlist).
        click_tab(f, 2);
        const int synth_idx = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth_idx;
        });
        if (ytrow.x < 0)
            qc("B.yt_open_playlist", false, "sidebar yt row not found");
        if (ytrow.x >= 0) {
            qa_click(mw, ytrow, false, false);
            f.set_player_state(PlayerState::Playing, 10.0, 200.0);
            qa_dblclick(mw, row_point(mw, 1));
            const Track expected = yt_track(kYtB2, L"Neon Synth Two", L"Synth Wave", 200.0,
                                            L"Synth Mix 2025");
            const TransportState st = app.transport_state();
            const TrayPanelState tp = app.tray_panel_state();
            qc("B.yt_queue_and_header_origin",
               app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
                   app.queue_.current() &&
                   app.queue_.current()->path == expected.path &&
                   app.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   std::to_string(app.queue_.current_index()) + " header=" +
                   to_utf8(app.queue_header_title()));
            const int yt_origin_row = mw.sidebar_.queue_origin_row();
            const bool yt_origin_model =
                yt_origin_row >= 0 &&
                static_cast<int>(
                    mw.sidebar_.visible_rows_[static_cast<size_t>(yt_origin_row)].type) ==
                    SR_YouTubePlaylistRow &&
                mw.sidebar_.visible_rows_[static_cast<size_t>(yt_origin_row)].youtube ==
                    static_cast<size_t>(synth_idx);
            const SidebarMarkerProbe yp =
                sidebar_marker_probe(mw, yt_origin_row, app.theme_.accent);
            qc("B.yt_origin_left_bars_row",
               yt_origin_model && yp.present,
               "origin_row=" + std::to_string(yt_origin_row) +
                   " kind=" + std::to_string(static_cast<int>(mw.sidebar_.queue_origin_.kind)) +
                   " slot_accent=" + std::to_string(yp.slot_accent) + " right_accent=" +
                   std::to_string(yp.right_accent));
            qc("B.yt_playing_source_sidebar_marker",
               mw.sidebar_.playing_source_.kind == SidebarSelection::YouTubePlaylist &&
                   mw.sidebar_.playing_source_.youtube == static_cast<size_t>(synth_idx),
               "src_kind=" +
                   std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)));
            qc("B.yt_transport_and_tray_strings",
               st.has_track && st.now_title == L"Neon Synth Two" &&
                   st.now_artist == L"Synth Wave" && st.info_line.empty() && !st.live &&
                   tp.title == L"Neon Synth Two" && tp.artist == L"Synth Wave" &&
                   tp.origin_text == L"From: Synth Mix 2025" && tp.status_label == L"Playing",
               "title=" + to_utf8(st.now_title) + " artist=" + to_utf8(st.now_artist) +
                   " info=" + to_utf8(st.info_line) + " tray_origin=" +
                   to_utf8(tp.origin_text));
            qc("B.yt_queue_hides_format_and_album_columns",
               mw.queue_all_youtube_ &&
                   (mw.playlist_.columns_mask() &
                    ((1u << PlaylistSidebar::FCOL_FORMAT) | (1u << PlaylistSidebar::FCOL_ALBUM))) == 0,
               "all_yt=" + std::to_string(mw.queue_all_youtube_) +
                   " mask=" + std::to_string(mw.playlist_.columns_mask()));
            f.paint("B.yt_playing_png", L"b_yt_playing.png");

            // Collapse MY YOUTUBE -> origin marks the section header.
            click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubeHeader;
            });
            const int ythdr = sidebar_origin_click_row(mw, SR_SectionYouTube);
            const SidebarMarkerProbe yhp =
                sidebar_marker_probe(mw, ythdr, app.theme_.accent);
            qc("B.yt_origin_collapsed_my_youtube_header",
               !mw.sidebar_.is_section_expanded(SidebarSection::MyYouTube) && ythdr >= 0 &&
                   yhp.present && app.queue_header_title() == L"Queue \u00B7 Synth Mix 2025",
               "origin_row=" + std::to_string(mw.sidebar_.queue_origin_row()) +
                   " slot_accent=" + std::to_string(yhp.slot_accent) + " right_accent=" +
                   std::to_string(yhp.right_accent));
            click_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::YouTubeHeader;
            });
        }

        // FAVS playlist origin inside collapsed LIGHTMUSIC FAVS (collapsed by
        // default): the origin model resolves to the section header while the
        // row is hidden, and no speaker glyph is painted there (UI §2).
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        click_tab(f2, 2);
        const int fav_idx = f2.yt_index(L"local_mtv2000");
        app2.open_youtube_playlist(fav_idx);
        mw2.layout();
        f2.set_player_state(PlayerState::Playing, 0.0, 190.0);
        qa_dblclick(mw2, row_point(mw2, 1));
        const bool fav_collapsed = !mw2.sidebar_.is_section_expanded(SidebarSection::Favs);
        const int hdr_row = sidebar_origin_click_row(mw2, SR_SectionFavs);
        const SidebarMarkerProbe fhp =
            sidebar_marker_probe(mw2, hdr_row, app2.theme_.accent);
        qc("B.yt_favs_origin_collapsed_section_header",
           fav_collapsed && app2.queue_.size() == 2 && app2.queue_.current_index() == 1 &&
               mw2.sidebar_.has_queue_origin_ && hdr_row >= 0 && fhp.present &&
               app2.queue_header_title() == L"Queue \u00B7 MTV 2000 Hits",
           "collapsed=" + std::to_string(fav_collapsed) + " origin_row=" +
               std::to_string(mw2.sidebar_.queue_origin_row()) + " slot_accent=" +
               std::to_string(fhp.slot_accent) + " right_accent=" +
               std::to_string(fhp.right_accent) + " header=" +
               to_utf8(app2.queue_header_title()));
        // Expand All via the FAVS header menu -> origin row becomes the row,
        // carrying the same left bars (never at the right edge).
        const POINT favs_hdr = find_sidebar(mw2, [](const SidebarHit& h) {
            return h.kind == SidebarHit::FavsHeader;
        });
        qa_rclick(mw2, favs_hdr, L"Expand All");
        const int direct_row = mw2.sidebar_.queue_origin_row();
        const SidebarMarkerProbe frp =
            sidebar_marker_probe(mw2, direct_row, app2.theme_.accent);
        qc("B.yt_favs_origin_expanded_row",
           direct_row >= 0 &&
               static_cast<int>(
                   mw2.sidebar_.visible_rows_[static_cast<size_t>(direct_row)].type) ==
                   SR_YouTubePlaylistRow &&
               mw2.sidebar_.visible_rows_[static_cast<size_t>(direct_row)].youtube ==
                   static_cast<size_t>(fav_idx) &&
               frp.present,
           "origin_row=" + std::to_string(direct_row) + " slot_accent=" +
               std::to_string(frp.slot_accent) + " right_accent=" +
               std::to_string(frp.right_accent));
    }

    // ---- B4: radio origin + live transport/tray --------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        app.open_radio_group(L"80s");
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 2));
        const Track* current = app.queue_.current();
        const TransportState st = app.transport_state();
        const TrayPanelState tp = app.tray_panel_state();
        const int radio_hdr = sidebar_origin_click_row(mw, SR_SectionCategories);
        const SidebarMarkerProbe rhp =
            sidebar_marker_probe(mw, radio_hdr, app.theme_.accent);
        qc("B.radio_group_queue_header_origin",
           app.radio_active() && app.radio_group_queue() && app.queue_.size() == 11 &&
               app.queue_.current_index() == 2 &&
               app.queue_header_title() == L"Queue \u00B7 80s" && radio_hdr >= 0 && rhp.present,
           "header=" + to_utf8(app.queue_header_title()) + " origin_row=" +
               std::to_string(mw.sidebar_.queue_origin_row()) +
               " origin_row_type=" +
               (mw.sidebar_.queue_origin_row() >= 0
                    ? std::to_string(static_cast<int>(
                          mw.sidebar_.visible_rows_[static_cast<size_t>(
                              mw.sidebar_.queue_origin_row())]
                              .type))
                    : std::string("na")));
        const std::wstring radio_artist =
            current ? track_queue_subtitle(*current) : std::wstring();
        qc("B.radio_live_transport_and_tray",
           current && st.has_track && st.live &&
               st.now_title == current->title &&
               st.now_artist == radio_artist && st.info_line.empty() &&
               tp.live && tp.title == current->title &&
               tp.artist == radio_artist && tp.origin_text.empty() &&
               tp.status_label == L"Playing" && tp.status_kind == 1,
           "title=" + to_utf8(st.now_title) + " artist=" + to_utf8(st.now_artist) +
               " expected_artist=" + to_utf8(radio_artist) +
               " live=" + std::to_string(st.live) + " tray_live=" + std::to_string(tp.live));
        qc("B.radio_playing_source_marker",
           current &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::RadioDefault &&
               mw.sidebar_.playing_source_.root ==
                   static_cast<size_t>(std::max(
                       0, app.radio_default_index_for_url(current->path))),
           "src_kind=" +
               std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)));
        f.paint("B.radio_group_playing_png", L"b_radio_group_playing.png");
    }

    // ---- B5: radio search single station / liked radios markers ----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        app.settings_.radio_last_searches = { L"jazz fm", L"rock" };
        f.setup_radio_search();
        mw.sync_sidebar();
        mw.layout();
        const POINT radio_recent_hdr = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::RecentHeader && h.last_source == 2;
        });
        qa_click(mw, radio_recent_hdr, false, false);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        const int origin_row = mw.sidebar_.queue_origin_row();
        const bool origin_row_ok =
            origin_row >= 0 &&
            static_cast<int>(mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].type) ==
                SR_LastSearchRow &&
            mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].last_source == 2 &&
            mw.sidebar_.visible_rows_[static_cast<size_t>(origin_row)].last_index == 0;
        const SidebarMarkerProbe rsp =
            sidebar_marker_probe(mw, origin_row, app.theme_.accent);
        qc("B.radio_search_origin_header_and_recent_row",
           app.queue_.size() == 1 && app.radio_active() && !app.radio_group_queue() &&
               app.queue_header_title() == L"Queue \u00B7 Radio: jazz fm" &&
               mw.sidebar_.has_queue_origin_ && origin_row_ok && rsp.present,
           "header=" + to_utf8(app.queue_header_title()) + " origin_row=" +
               std::to_string(origin_row) + " ok=" + std::to_string(origin_row_ok) +
               " slot_accent=" + std::to_string(rsp.slot_accent) + " right_accent=" +
               std::to_string(rsp.right_accent));
        int other_recent = -1;
        for (int i = 0; i < static_cast<int>(mw.sidebar_.visible_rows_.size()); ++i) {
            const auto& row = mw.sidebar_.visible_rows_[static_cast<size_t>(i)];
            if (static_cast<int>(row.type) == SR_LastSearchRow && row.last_source == 2 &&
                row.last_index != 0)
                other_recent = i;
        }
        qc("B.radio_recent_only_origin_marked",
           origin_row >= 0 && other_recent >= 0 &&
               sidebar_marker_absent(mw, other_recent, app.theme_.accent),
           "other_row=" + std::to_string(other_recent));
        app.open_user_radios();
        app.radio_active_ = true;
        app.radio_track_ = app.radio_user_tracks_.empty() ? Track{} : app.radio_user_tracks_[0];
        app.capture_queue_origin();
        mw.layout();
        mw.sync_sidebar();
        int recent_after = -1;
        for (int i = 0; i < static_cast<int>(mw.sidebar_.visible_rows_.size()); ++i) {
            const auto& row = mw.sidebar_.visible_rows_[static_cast<size_t>(i)];
            if (static_cast<int>(row.type) == SR_LastSearchRow && row.last_source == 2 &&
                row.last_index == 0)
                recent_after = i;
        }
        qc("B.radio_recent_mark_clears_on_other_source",
           recent_after >= 0 &&
               sidebar_marker_absent(mw, recent_after, app.theme_.accent) &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::RadioUser &&
               mw.sidebar_.queue_origin_.kind == SidebarSelection::RadioUser,
           "recent=" + std::to_string(recent_after) + " src=" +
               std::to_string(static_cast<int>(mw.sidebar_.playing_source_.kind)) +
               " origin=" +
               std::to_string(static_cast<int>(mw.sidebar_.queue_origin_.kind)));
    }

    // ---- B6: restored origin survives restart (no player, no view) -------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        // Simulate a fresh process: queue loaded, player stopped, origin
        // restored from session.dat metadata.
        app.queue_.set_items({ f.lib[1], f.lib[3], f.lib[5] }, 1);
        app.radio_active_ = false;
        app.radio_group_queue_ = false;
        app.view_mode_ = ViewMode::AllTracks;
        app.recompute_view();
        f.set_player_state(PlayerState::Stopped, 0.0, 0.0);
        QueueSession session;
        session.has_origin = true;
        session.origin.kind = static_cast<int>(TabViewKind::SavedPlaylist);
        session.origin.index = road;
        session.origin.title = L"Road Trip 2025";
        app.apply_restored_origin(session);
        mw.layout();
        mw.sync_sidebar();
        const TrayPanelState tp = app.tray_panel_state();
        const int restored_row =
            sidebar_origin_click_row(mw, SR_PlaylistRow, static_cast<size_t>(road), true);
        const SidebarMarkerProbe restored_probe =
            sidebar_marker_probe(mw, restored_row, app.theme_.accent);
        qc("B.restored_origin_header_even_stopped",
           app.queue_header_title() == L"Queue \u00B7 Road Trip 2025" &&
               mw.playlist_.queue_title_ == L"Queue \u00B7 Road Trip 2025" &&
               restored_row >= 0 && restored_probe.present &&
               app.queue_origin_selection().kind == SidebarSelection::Playlist &&
               app.has_queue_origin(),
           "header=" + to_utf8(app.queue_header_title()) + " origin_row=" +
               std::to_string(restored_row) + " slot_accent=" +
               std::to_string(restored_probe.slot_accent) + " right_accent=" +
               std::to_string(restored_probe.right_accent));
        qc("B.restored_origin_tray_stopped_fallback",
           tp.has_track && tp.has_origin && tp.origin_text == L"From: Road Trip 2025" &&
               tp.status_label.empty() && tp.player_state == PlayerState::Stopped &&
               mw.sidebar_.playing_source_.kind == SidebarSelection::None,
           "tray_title=" + to_utf8(tp.title) + " origin=" + to_utf8(tp.origin_text) +
               " status=" + to_utf8(tp.status_label));
        f.paint("B.restored_origin_png", L"b_restored_origin.png");
    }

    // ---- B7: Options gear moved out of the caption into the header row (F4)
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto overlap = [](const RECT& a, const RECT& b) {
            return a.right > a.left && a.bottom > a.top && b.right > b.left && b.bottom > b.top &&
                   a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
        };
        auto describe = [&](const RECT& r) {
            return "(" + std::to_string(r.left) + "," + std::to_string(r.top) + "," +
                   std::to_string(r.right) + "," + std::to_string(r.bottom) + ")";
        };
        const int W = mw.client_w_;
        const int H = mw.client_h_;
        mw.layout();
        const RECT lib_gear = mw.rc_options_;
        const bool lib_in_toolbar =
            lib_gear.right > lib_gear.left &&
            lib_gear.left >= mw.rc_toolbar_.left && lib_gear.right <= mw.rc_toolbar_.right &&
            lib_gear.top >= mw.rc_toolbar_.top && lib_gear.bottom <= mw.rc_toolbar_.bottom;
        const bool lib_at_right =
            lib_gear.right <= W - mw.s(16) + 1 && lib_gear.right >= W - mw.s(24);
        const bool lib_not_caption = !overlap(lib_gear, mw.rc_caption_);
        const bool lib_no_search_overlap = !overlap(lib_gear, mw.rc_search_);
        const bool lib_no_controls =
            !overlap(lib_gear, mw.rc_caption_min_) && !overlap(lib_gear, mw.rc_caption_max_) &&
            !overlap(lib_gear, mw.rc_caption_close_) &&
            !overlap(lib_gear, mw.rc_caption_mode_) && !overlap(lib_gear, mw.rc_chip_);
        const POINT gc = rect_center(lib_gear);
        const bool lib_control = mw.control_at(gc) == MainWindow::ID_OPTIONS &&
                                 mw.cursor_for_point(gc) == IDC_HAND &&
                                 mw.caption_button_at(gc) == 0;
        qc("B.gear_library_toolbar_far_right",
           lib_in_toolbar && lib_at_right && lib_not_caption && lib_no_search_overlap &&
               lib_no_controls && lib_control,
           "gear=" + describe(lib_gear) + " toolbar=" + describe(mw.rc_toolbar_) +
               " search=" + describe(mw.rc_search_));
        mw.update_hover(gc);
        const bool hover_on = mw.hover_id_ == MainWindow::ID_OPTIONS;
        mw.update_hover(POINT{ mw.rc_search_.left + mw.s(20), gc.y });
        const bool hover_off = mw.hover_id_ != MainWindow::ID_OPTIONS;
        qc("B.gear_hover_hit_rect", hover_on && hover_off,
           "hover_on=" + std::to_string(hover_on) + " hover_off=" +
               std::to_string(hover_off));
        f.paint("B.gear_library_png", L"b_gear_library.png");

        // Minimum Library size 960x520: inside the toolbar, clear of the
        // search field and caption/window controls.
        mw.client_w_ = mw.s(960);
        mw.client_h_ = mw.s(520);
        mw.layout();
        const RECT min_gear = mw.rc_options_;
        qc("B.gear_library_min_size",
           min_gear.right > min_gear.left && min_gear.right <= mw.rc_toolbar_.right &&
               min_gear.left >= mw.rc_toolbar_.left &&
               min_gear.top >= mw.rc_toolbar_.top && min_gear.bottom <= mw.rc_toolbar_.bottom &&
               !overlap(min_gear, mw.rc_search_) && !overlap(min_gear, mw.rc_caption_) &&
               !overlap(min_gear, mw.rc_caption_min_) && mw.rc_search_.right > mw.rc_search_.left &&
               mw.control_at(rect_center(min_gear)) == MainWindow::ID_OPTIONS,
           "gear=" + describe(min_gear) + " search=" + describe(mw.rc_search_));
        f.paint("B.gear_library_min_png", L"b_gear_library_min.png");
        mw.client_w_ = W;
        mw.client_h_ = H;
        mw.layout();
        qc("B.gear_restored_default_after_min",
           mw.rc_options_.left == lib_gear.left && mw.rc_options_.top == lib_gear.top &&
               mw.rc_options_.right == lib_gear.right && mw.rc_options_.bottom == lib_gear.bottom,
           "gear=" + describe(mw.rc_options_));

        // Player mode: toolbar strip stays gone; the gear sits at the far
        // right of the queue panel header row; Clear shifts left; never in
        // the caption. One queued track so Clear is active/hit-testable.
        app.queue_.set_items({ f.lib[0] }, 0);
        app.update_current_row();
        mw.on_queue_changed();
        app.set_player_mode(true);
        mw.layout();
        const RECT pl_gear = mw.rc_options_;
        const RECT pl_clear = mw.playlist_.clear_rect();
        const RECT pl_header{ mw.rc_playlist_.left, mw.rc_playlist_.top, mw.rc_playlist_.right,
                              mw.rc_playlist_.top + mw.playlist_.header_height() };
        const bool pl_in_header = pl_gear.right > pl_gear.left &&
                                  pl_gear.left >= pl_header.left &&
                                  pl_gear.right <= pl_header.right &&
                                  pl_gear.top >= pl_header.top &&
                                  pl_gear.bottom <= pl_header.bottom;
        const bool pl_at_right = pl_gear.right <= mw.rc_playlist_.right - mw.s(16) + 1 &&
                                 pl_gear.right >= mw.rc_playlist_.right - mw.s(24);
        const bool pl_clear_left =
            pl_clear.right > pl_clear.left && pl_clear.right <= pl_gear.left - mw.s(4);
        const bool pl_not_caption = !overlap(pl_gear, mw.rc_caption_);
        const POINT pc = rect_center(pl_gear);
        const bool pl_control =
            mw.control_at(pc) == MainWindow::ID_OPTIONS &&
            mw.control_at(rect_center(pl_clear)) == MainWindow::ID_CLEAR_PLAYLIST &&
            mw.cursor_for_point(pc) == IDC_HAND;
        f.paint("B.gear_player_png", L"b_gear_player.png");
        qc("B.gear_player_queue_header_far_right",
           app.player_mode() && mw.rc_toolbar_.bottom == mw.rc_toolbar_.top && pl_in_header &&
               pl_at_right && pl_clear_left && pl_not_caption && pl_control,
           "gear=" + describe(pl_gear) + " header=" + describe(pl_header) +
               " clear=" + describe(pl_clear) + " crumb_title=" +
               describe(mw.playlist_.title_rect()));
        // Clear rect never overlaps the gear (title/count stop at Clear).
        qc("B.gear_player_queue_title_clear_clear_of_gear",
           mw.playlist_.title_rect().right <= pl_clear.left + 1 &&
               mw.playlist_.title_rect().right <= pl_gear.left,
           "title=" + describe(mw.playlist_.title_rect()) + " clear=" + describe(pl_clear));

        // Minimum Player size 640x420 (logical): gear/clear still fit.
        mw.client_w_ = mw.s(640);
        mw.client_h_ = mw.s(420);
        mw.layout();
        const RECT pl_min_gear = mw.rc_options_;
        const RECT pl_min_clear = mw.playlist_.clear_rect();
        qc("B.gear_player_min_size",
           pl_min_gear.right > pl_min_gear.left && pl_min_clear.right > pl_min_clear.left &&
               pl_min_gear.right <= mw.rc_playlist_.right - mw.s(16) + 1 &&
               pl_min_gear.left >= mw.rc_playlist_.left &&
               !overlap(pl_min_gear, pl_min_clear) && !overlap(pl_min_gear, mw.rc_caption_) &&
               mw.control_at(rect_center(pl_min_gear)) == MainWindow::ID_OPTIONS &&
               mw.control_at(rect_center(pl_min_clear)) == MainWindow::ID_CLEAR_PLAYLIST,
           "gear=" + describe(pl_min_gear) + " clear=" + describe(pl_min_clear));
        f.paint("B.gear_player_min_png", L"b_gear_player_min.png");
        app.set_player_mode(false);
        mw.client_w_ = W;
        mw.client_h_ = H;
        mw.layout();
        qc("B.gear_library_after_player_roundtrip",
           app.player_mode() == false && mw.rc_options_.left == lib_gear.left &&
               mw.rc_options_.top == lib_gear.top && mw.rc_options_.right == lib_gear.right &&
               !overlap(mw.rc_options_, mw.rc_caption_),
           "gear=" + describe(mw.rc_options_));
    }

    // ---- B8: segmented buttons use standard button corners (F6) -----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        mw.layout();
        auto dist = [](COLORREF a, COLORREF b) {
            return std::abs(static_cast<int>(a & 0xFF) - static_cast<int>(b & 0xFF)) +
                   std::abs(static_cast<int>((a >> 8) & 0xFF) -
                            static_cast<int>((b >> 8) & 0xFF)) +
                   std::abs(static_cast<int>((a >> 16) & 0xFF) -
                            static_cast<int>((b >> 16) & 0xFF));
        };
        const Theme& th = app.theme_;
        // Local | Radio | YouTube: 8px track corner and 6px selected-segment
        // corner. Probe pixels sit inside the r8/r6 corner (track fill /
        // accent) but outside the old capsule (bg / track) at (corner+3,+3).
        const RECT outer = mw.sidebar_.rc_tabs_outer_;
        const RECT t0 = mw.sidebar_.rc_tabs_[0];
        const COLORREF c_outer_corner = qa_pixel_at(mw, POINT{ outer.left + 3, outer.top + 3 });
        const COLORREF c_outer_mid =
            qa_pixel_at(mw, POINT{ outer.left + 2, (outer.top + outer.bottom) / 2 });
        const COLORREF c_tab_corner = qa_pixel_at(mw, POINT{ t0.left + 3, t0.top + 3 });
        // Corner probe is an anti-aliased border blend (non-bg); a capsule
        // corner at the same offset is plain bg (distance 0).
        const bool tabs_ok = dist(c_outer_corner, th.bg) > 6 &&
                             dist(c_outer_mid, th.bg) > 20 &&
                             dist(c_tab_corner, th.accent) < 40;
        qc("B.segment_tabs_standard_radius",
           ui_metrics::kSegmentRadius == ui_metrics::kRadiusControl &&
               ui_metrics::kSegmentInnerRadius == ui_metrics::kRadiusSmall && tabs_ok,
           "corner_dist_bg=" + std::to_string(dist(c_outer_corner, th.bg)) +
               " mid_dist_bg=" + std::to_string(dist(c_outer_mid, th.bg)) +
               " tab_corner_dist_accent=" + std::to_string(dist(c_tab_corner, th.accent)));

        // Library | Explorer: soft-gray selected segment, corner pixel is the
        // selected fill (r6), not the track control fill (old capsule inner).
        const RECT tog_lib = mw.rc_toggle_library_;
        const int pad = 3;
        const POINT inner_corner{ tog_lib.left + pad + 2, tog_lib.top + pad + 2 };
        const COLORREF px_inner = qa_pixel_at(mw, inner_corner);
        const COLORREF sel_fill = style_selected_card(th);
        const COLORREF ctrl_fill = th.control;
        const COLORREF px_mid = qa_pixel_at(
            mw, POINT{ tog_lib.left + pad + 5, (tog_lib.top + tog_lib.bottom) / 2 });
        const bool toggle_ok =
            mw.rc_toggle_.right > mw.rc_toggle_.left &&
            dist(px_inner, sel_fill) < dist(px_inner, ctrl_fill) &&
            dist(px_mid, sel_fill) < 20;
        qc("B.segment_view_toggle_standard_radius", toggle_ok,
           "inner_dist_fill=" + std::to_string(dist(px_inner, sel_fill)) +
               " inner_dist_ctrl=" + std::to_string(dist(px_inner, ctrl_fill)) +
               " mid_dist_fill=" + std::to_string(dist(px_mid, sel_fill)));
        // Geometry/hit rects unchanged: tabs and toggle still hit and activate
        // through the same stored rects.
        const POINT tabs_rp = rect_center(mw.sidebar_.rc_tabs_[1]);
        const POINT tabs_yt = rect_center(mw.sidebar_.rc_tabs_[2]);
        qc("B.segment_hit_rects_unchanged",
           mw.sidebar_.hit_test(tabs_rp).kind == SidebarHit::TabRadio &&
               mw.sidebar_.hit_test(tabs_yt).kind == SidebarHit::TabYouTube &&
               mw.control_at(rect_center(tog_lib)) == MainWindow::ID_TOGGLE_LIBRARY &&
               mw.control_at(rect_center(mw.rc_toggle_explorer_)) == MainWindow::ID_TOGGLE_EXPLORER,
           "tab_h=" + std::to_string(mw.sidebar_.rc_tabs_[1].bottom -
                                     mw.sidebar_.rc_tabs_[1].top) +
               " toggle_h=" + std::to_string(mw.rc_toggle_.bottom - mw.rc_toggle_.top));
        f.paint("B.segment_buttons_png", L"b_segment_buttons.png");
    }
}

// ===========================================================================
// Area C: tab jumps, history, breadcrumbs
// ===========================================================================

void test_area_c()
{
    // ---- C1: tab jumps with/without playback -----------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        const int synth = f.yt_index(L"PLsaved0001");
        const int liked_yt = f.yt_index(kYouTubeLikedPlaylistId);
        // Local view: Road Trip playing/paused.
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Paused, 20.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        const PlayerState pstate = app.player_state();
        qc("C.local_start_view",
           app.view_mode() == ViewMode::SavedPlaylist && app.active_saved_playlist() == road &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               app.queue_.size() == 3 && app.queue_.current_index() == 1,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " queue=" +
               std::to_string(app.queue_.size()));

        // YouTube tab first visit: tab default (Liked Songs playlist), never
        // blank; playback/queue untouched.
        const bool yt_click = click_tab(f, 2);
        qc("C.tab_youtube_first_visit_default",
           yt_click && mw.sidebar_.tab() == SidebarTab::YouTube &&
               app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && app.row_count() == 2 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate) &&
               app.queue_header_title() == L"Queue \u00B7 Road Trip 2025",
           "tab=" + to_utf8(tab_name(mw.sidebar_.tab())) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " active=" +
               std::to_string(app.active_youtube_playlist()) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("C.tab_youtube_first_png", L"c_tab_youtube_first.png");

        // Radio tab first visit: tab default (Liked Radios view).
        const bool radio_click = click_tab(f, 1);
        qc("C.tab_radio_first_visit_default",
           radio_click && mw.sidebar_.tab() == SidebarTab::Radio &&
               app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
               app.row_count() == 2 && f.queue_paths() == q_before &&
               app.queue_.current_index() == cur_before && player_state_is(app, pstate),
           "tab=" + to_utf8(tab_name(mw.sidebar_.tab())) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("C.tab_radio_first_png", L"c_tab_radio_first.png");

        // Back to YouTube restores its remembered view (Liked Songs playlist),
        // then change the YouTube view to Synth Mix 2025.
        const bool yt_back = click_tab(f, 2);
        qc("C.tab_youtube_restores_last_view",
           yt_back && app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && app.row_count() == 2 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_youtube_playlist()) + " rows=" +
               std::to_string(app.row_count()));
        const POINT synth_row = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        const bool synth_ok = synth_row.x >= 0;
        if (synth_ok) {
            qa_click(mw, synth_row, false, false);
            qa_click(mw, row_point(mw, 2), false, false);
        }
        qc("C.tab_youtube_view_changed",
           synth_ok && app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == synth && app.row_count() == 3 &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 },
           "rows=" + std::to_string(app.row_count()));

        // Radio remembered view is still Liked Radios; change it to "80s".
        const bool radio_back = click_tab(f, 1);
        const bool radio_restored =
            radio_back && app.view_mode() == ViewMode::Radio && app.radio_user_view() &&
            app.row_count() == 2 && f.queue_paths() == q_before;
        app.open_radio_group(L"80s");
        mw.layout();
        qc("C.tab_radio_restores_then_changes_view",
           radio_restored && app.view_mode() == ViewMode::Radio &&
               app.radio_group_view() && app.row_count() == 11 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "restored=" + std::to_string(radio_restored) + " rows=" +
               std::to_string(app.row_count()));

        // Local returns to Road Trip with breadcrumb, selection and queue.
        const bool local_back = click_tab(f, 0);
        qc("C.tab_local_restores_view_breadcrumb_selection",
           local_back && mw.sidebar_.tab() == SidebarTab::Local &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3 &&
               crumbs_are(mw, { L"Playlists", L"Road Trip 2025" }) &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()) + " crumbs=" +
               std::to_string(mw.crumbs_.size()));
        f.paint("C.tab_local_back_png", L"c_tab_local_back.png");

        // Returning to YouTube restores Synth Mix + selection row 2.
        const bool yt_back2 = click_tab(f, 2);
        qc("C.tab_youtube_restores_changed_view",
           yt_back2 && app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == synth && app.row_count() == 3 &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_youtube_playlist()) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()));
        // Radio restores "80s".
        const bool radio_back2 = click_tab(f, 1);
        qc("C.tab_radio_restores_changed_view",
           radio_back2 && app.view_mode() == ViewMode::Radio &&
               app.radio_group_view() && app.row_count() == 11 &&
               crumbs_are(mw, { L"Categories", L"80s" }) &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "rows=" + std::to_string(app.row_count()) + " crumbs=" +
               std::to_string(mw.crumbs_.size()));

        // Rapid tab switching: no crash, final view restored, queue intact.
        bool rapid_ok = true;
        const int seq[] = { 2, 1, 0, 2, 1, 0, 2, 1, 0 };
        for (int tab : seq) {
            if (!click_tab(f, tab)) {
                rapid_ok = false;
                break;
            }
        }
        qc("C.rapid_tab_switch",
           rapid_ok && mw.sidebar_.tab() == SidebarTab::Local &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "ok=" + std::to_string(rapid_ok) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
    }

    // ---- C2: history buttons / Alt+arrows / side buttons ------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        const int temp = f.playlist_index(L"Temp Mix");
        // Seed playback + paused state; history navigation must never touch it.
        app.play_saved_playlist(road);
        f.set_player_state(PlayerState::Paused, 12.0, 199.0);
        mw.on_playback_changed();
        mw.layout();
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        const PlayerState pstate = app.player_state();

        // All Tracks: select row 3 and scroll to row 3.
        qa_click(mw, row_point(mw, 3), false, false);
        mw.track_list_.set_scroll_row(3, app.row_count());
        const int scroll_all = mw.track_list_.scroll_row();
        const bool sel_all = mw.track_list_.selected_rows() == std::vector<int>{ 3 };
        // Open Temp Mix via sidebar, select row 1.
        const POINT temp_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == temp;
        });
        qc("C.history_setup",
           sel_all && scroll_all == 3 && temp_pt.x >= 0,
           "scroll=" + std::to_string(scroll_all));
        if (temp_pt.x < 0)
            return;
        qa_click(mw, temp_pt, false, false);
        mw.layout();
        qa_click(mw, row_point(mw, 1), false, false);
        qc("C.history_view_temp",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 },
           "active=" + std::to_string(app.active_saved_playlist()) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " hit=" +
               std::to_string(static_cast<int>(mw.sidebar_.hit_test(temp_pt).kind)) +
               " pt=" + std::to_string(temp_pt.x) + "," + std::to_string(temp_pt.y) +
               " sidebar_tab=" + std::to_string(static_cast<int>(mw.sidebar_.tab())));
        // Open Road Trip via sidebar, select row 2.
        const POINT road_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road;
        });
        qa_click(mw, road_pt, false, false);
        mw.layout();
        qa_click(mw, row_point(mw, 2), false, false);
        qc("C.history_view_road",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               mw.can_go_back(),
           "active=" + std::to_string(app.active_saved_playlist()));

        // Back button: Road Trip -> Temp Mix, selection restored.
        mw.layout();
        const POINT back_pt = rect_center(mw.rc_back_);
        const int back_ctrl = mw.control_at(back_pt);
        qa_click(mw, back_pt, false, false);
        qc("C.history_back_button_restores_selection",
           back_ctrl == static_cast<int>(MainWindow::ID_BACK) &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "ctrl=" + std::to_string(back_ctrl) + " active=" +
               std::to_string(app.active_saved_playlist()) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().size()));

        // Alt+Left: Temp Mix -> All Tracks, selection + scroll restored.
        key_with_alt(mw, VK_LEFT);
        qc("C.history_alt_left_restores_scroll_selection",
           app.view_mode() == ViewMode::AllTracks &&
               mw.track_list_.selected_rows() == std::vector<int>{ 3 } &&
               mw.track_list_.scroll_row() == 3 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
               std::to_string(mw.track_list_.selected_rows().empty()
                                  ? -1
                                  : mw.track_list_.selected_rows()[0]) +
               " scroll=" + std::to_string(mw.track_list_.scroll_row()));

        // Alt+Right: forward to Temp Mix.
        key_with_alt(mw, VK_RIGHT);
        qc("C.history_alt_right_forward",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_saved_playlist()));

        // Mouse side button XBUTTON2: forward to Road Trip.
        mw.handle(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON2), 0);
        qc("C.history_side_button_forward",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road &&
               mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "active=" + std::to_string(app.active_saved_playlist()));
        // Mouse side button XBUTTON1: back to Temp Mix.
        mw.handle(WM_XBUTTONDOWN, MAKEWPARAM(0, XBUTTON1), 0);
        qc("C.history_side_button_back",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 },
           "active=" + std::to_string(app.active_saved_playlist()));
        // Back button to All Tracks, forward button back to Temp Mix.
        mw.layout();
        qa_click(mw, rect_center(mw.rc_back_), false, false);
        const bool at_all = app.view_mode() == ViewMode::AllTracks &&
                            mw.track_list_.selected_rows() == std::vector<int>{ 3 } &&
                            mw.track_list_.scroll_row() == 3;
        mw.layout();
        const POINT fwd_pt = rect_center(mw.rc_forward_);
        const int fwd_ctrl = mw.control_at(fwd_pt);
        qa_click(mw, fwd_pt, false, false);
        qc("C.history_forward_button",
           at_all && fwd_ctrl == static_cast<int>(MainWindow::ID_FORWARD) &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == temp &&
               mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, pstate),
           "at_all=" + std::to_string(at_all) + " fwd_ctrl=" + std::to_string(fwd_ctrl));
        // A new view after going back truncates the forward stack.
        mw.layout();
        qa_click(mw, rect_center(mw.rc_back_), false, false);
        const bool back_ok = app.view_mode() == ViewMode::AllTracks;
        const POINT road_pt2 = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road;
        });
        if (road_pt2.x >= 0)
            qa_click(mw, road_pt2, false, false);
        qc("C.history_new_view_truncates_forward",
           back_ok && road_pt2.x >= 0 &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && !mw.can_go_forward() &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before,
           "forward=" + std::to_string(mw.can_go_forward()));
    }

    // ---- C3: history skips dead views ------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_smart_group(SmartGroupKind::Artist, L"Aurora Lane", L"");
        const bool group_ok = app.view_mode() == ViewMode::SmartArtist &&
                              app.row_count() == 1;
        app.open_saved_playlist(road);
        mw.layout();
        const size_t history_size_before = mw.history_.size();
        // Remove the only track of the smart group -> the view is dead.
        std::vector<Track> reduced;
        for (const Track& t : f.lib) {
            if (t.artist != L"Aurora Lane")
                reduced.push_back(t);
        }
        app.library_.set_tracks(std::move(reduced));
        app.invalidate_smart_groups();
        const bool back = mw.go_history(-1);
        qc("C.history_skips_dead_view",
           group_ok && back && app.view_mode() == ViewMode::AllTracks &&
               mw.history_.size() == history_size_before - 1 && mw.history_index_ == 0,
           "back=" + std::to_string(back) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " hist=" +
               std::to_string(mw.history_.size()) + " idx=" +
               std::to_string(mw.history_index_));
        const bool fwd = mw.go_history(1);
        qc("C.history_forward_after_dead_skip",
           fwd && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road,
           "fwd=" + std::to_string(fwd) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
    }

    // ---- C4: breadcrumb segments list children in main ------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        const int synth = f.yt_index(L"PLsaved0001");
        const int fav = f.yt_index(L"local_mtv2000");

        // Local saved playlist -> Playlists list.
        app.open_saved_playlist(road);
        const bool saved_crumbs = crumbs_are(mw, { L"Playlists", L"Road Trip 2025" });
        const bool saved_click = click_crumb(f, 0, L"Playlists");
        qc("C.crumb_saved_playlist_lists_children",
           saved_crumbs && saved_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::LocalSavedPlaylists &&
               app.row_count() == 4 && app.list_header() == L"Playlists",
           "crumbs=" + to_utf8(crumbs_are(mw, { L"Playlists" }) ? L"ok" : L"bad") +
               " view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.paint("C.crumb_local_playlists_png", L"c_crumb_local_playlists.png");
        // Single click on a list row opens the child playlist.
        qa_click(mw, row_point(mw, 1), false, false);
        qc("C.collection_list_row_click_opens_child",
           app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && app.row_count() == 3,
           "active=" + std::to_string(app.active_saved_playlist()));

        // Smart list / smart group.
        app.open_smart_list(SmartGroupKind::Artist);
        const bool sl_crumbs = crumbs_are(mw, { L"Library", L"Artists" });
        const bool sl_click = click_crumb(f, 0, L"Library");
        qc("C.crumb_smart_list_library_to_all_tracks",
           sl_crumbs && sl_click && app.view_mode() == ViewMode::AllTracks,
           "crumbs=" + std::to_string(sl_crumbs) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
        app.open_smart_group(SmartGroupKind::Artist, L"Aurora Lane", L"");
        const bool sg_crumbs = crumbs_are(mw, { L"Library", L"Artists", L"Aurora Lane" });
        const bool sg_click1 = click_crumb(f, 1, L"Artists");
        qc("C.crumb_smart_group_kind_lists_groups",
           sg_crumbs && sg_click1 && app.view_mode() == ViewMode::SmartList &&
               app.smart_view_kind() == SmartGroupKind::Artist && app.row_count() >= 1,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        app.open_smart_group(SmartGroupKind::Artist, L"Aurora Lane", L"");
        const bool sg_click0 = click_crumb(f, 0, L"Library");
        qc("C.crumb_smart_group_library_to_all_tracks",
           sg_click0 && app.view_mode() == ViewMode::AllTracks,
           "view=" + std::to_string(static_cast<int>(app.view_mode())));

        // Radio group -> section collection list of its children.
        app.open_radio_group(L"ar");
        const bool rg_crumbs = crumbs_are(mw, { L"Countries", L"Argentina" });
        const bool rg_click = click_crumb(f, 0, L"Countries");
        qc("C.crumb_radio_group_lists_countries",
           rg_crumbs && rg_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RadioCountries &&
               app.row_count() == 6,
           "crumbs=" + std::to_string(rg_crumbs) + " rows=" +
               std::to_string(app.row_count()));
        app.open_radio_group(L"80s");
        const bool rc_crumbs = crumbs_are(mw, { L"Categories", L"80s" });
        const bool rc_click = click_crumb(f, 0, L"Categories");
        qc("C.crumb_radio_group_lists_categories",
           rc_crumbs && rc_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RadioCategories &&
               app.row_count() > 0,
           "crumbs=" + std::to_string(rc_crumbs) + " rows=" +
               std::to_string(app.row_count()));
        app.open_radio_all();
        qc("C.crumb_radio_catalog_single_segment",
           crumbs_are(mw, { L"LightMusic Radios" }),
           "crumbs=" + std::to_string(mw.crumbs_.size()));

        // YouTube saved playlist -> My YouTube list.
        app.open_youtube_playlist(synth);
        const bool yt_crumbs = crumbs_are(mw, { L"My YouTube", L"Synth Mix 2025" });
        const bool yt_click = click_crumb(f, 0, L"My YouTube");
        qc("C.crumb_yt_playlist_lists_saved_playlists",
           yt_crumbs && yt_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::YTSavedPlaylists &&
               app.row_count() == 3 && app.list_header() == L"My YouTube",
           "crumbs=" + std::to_string(yt_crumbs) + " rows=" +
               std::to_string(app.row_count()));
        // YouTube FAVS playlist -> LIGHTMUSIC FAVS > group > playlist.
        app.open_youtube_playlist(fav);
        const bool fav_crumbs = crumbs_are(mw, { L"LIGHTMUSIC FAVS", L"MTV", L"MTV 2000 Hits" });
        const bool fav_click0 = click_crumb(f, 0, L"LIGHTMUSIC FAVS");
        const bool fav_groups = app.view_mode() == ViewMode::CollectionList &&
                                app.collection_kind() == CollectionKind::FavGroups &&
                                app.row_count() >= 1;
        app.open_youtube_playlist(fav);
        const bool fav_click1 = click_crumb(f, 1, L"MTV");
        qc("C.crumb_yt_favs_playlists_and_groups",
           fav_crumbs && fav_click0 && fav_groups && fav_click1 &&
               app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::FavGroupPlaylists &&
               app.row_count() == 1,
           "crumbs=" + std::to_string(fav_crumbs) + " groups=" + std::to_string(fav_groups) +
               " list=" + std::to_string(static_cast<int>(app.collection_kind())) +
               " rows=" + std::to_string(app.row_count()));

        // YouTube preview -> Recent > query > title.
        f.setup_youtube_playlist_search();
        f.simulate_unsaved_playlist_preview();
        const bool pv_crumbs = crumbs_are(mw, { L"Recent", L"mixes", L"Unsaveable Mix" });
        const bool pv_click = click_crumb(f, 1, L"mixes");
        qc("C.crumb_yt_preview_query_restores_search",
           pv_crumbs && pv_click && app.view_mode() == ViewMode::YouTubeSearch &&
               !app.youtube_search_songs() && app.youtube_query() == L"mixes" &&
               app.row_count() == 2 && !app.youtube_search_running(),
           "crumbs=" + std::to_string(pv_crumbs) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        f.setup_youtube_playlist_search();
        f.simulate_unsaved_playlist_preview();
        const bool pv_recent_click = click_crumb(f, 0, L"Recent");
        qc("C.crumb_yt_preview_recent_lists_recent_searches",
           pv_recent_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RecentYT && app.row_count() >= 2,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()));
        // YouTube search -> Recent list.
        f.setup_youtube_song_search();
        const bool ys_crumbs = crumbs_are(mw, { L"Recent", L"synthwave" });
        const bool ys_click = click_crumb(f, 0, L"Recent");
        qc("C.crumb_yt_search_lists_recent",
           ys_crumbs && ys_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RecentYT &&
               app.row_count() >= 2,
           "crumbs=" + std::to_string(ys_crumbs) + " rows=" +
               std::to_string(app.row_count()));

        // Radio user + radio search -> Recent.
        app.open_user_radios();
        const bool ru_crumbs = crumbs_are(mw, { L"My Radios", L"Liked Radios" });
        const bool ru_click = click_crumb(f, 0, L"My Radios");
        qc("C.crumb_radio_user_my_radios_stays_children_view",
           ru_crumbs && ru_click && app.view_mode() == ViewMode::Radio &&
               app.radio_user_view() && app.row_count() == 2,
           "crumbs=" + std::to_string(ru_crumbs) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
        f.setup_radio_search();
        const bool rs_crumbs = crumbs_are(mw, { L"Recent", L"jazz fm" });
        const bool rs_click = click_crumb(f, 0, L"Recent");
        qc("C.crumb_radio_search_lists_recent",
           rs_crumbs && rs_click && app.view_mode() == ViewMode::CollectionList &&
               app.collection_kind() == CollectionKind::RecentRadio &&
               app.row_count() == 1,
           "crumbs=" + std::to_string(rs_crumbs) + " rows=" +
               std::to_string(app.row_count()));
    }

    // ---- C5: tab switch preserves search results (no new fetch) ----------
    {
        Fixture f;
        App& app = f.app;
        f.setup_youtube_song_search();
        const bool yt_before = app.view_mode() == ViewMode::YouTubeSearch &&
                               app.row_count() == 3;
        click_tab(f, 0);
        const bool local_ok = app.view_mode() == ViewMode::AllTracks;
        click_tab(f, 2);
        qc("C.tab_restores_youtube_search_results_no_fetch",
           yt_before && local_ok && app.view_mode() == ViewMode::YouTubeSearch &&
               app.youtube_search_songs() && app.youtube_query() == L"synthwave" &&
               app.row_count() == 3 && !app.youtube_search_running() &&
               !app.youtube_search_state_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " running=" +
               std::to_string(app.youtube_search_running()));
        f.setup_radio_search();
        const bool radio_before = app.view_mode() == ViewMode::RadioSearch &&
                                  app.row_count() == 2;
        click_tab(f, 0);
        click_tab(f, 1);
        qc("C.tab_restores_radio_search_results_no_fetch",
           radio_before && app.view_mode() == ViewMode::RadioSearch &&
               app.radio_query() == L"jazz fm" && app.row_count() == 2 &&
               !app.radio_search_running() && !app.radio_search_state_,
           "view=" + std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " running=" +
               std::to_string(app.radio_search_running()));
    }
}

// ===========================================================================
// Area D: menu item model per menu type
// ===========================================================================

std::string queue_local_expected(bool liked)
{
    std::string s = "Play | Play Next | Add to Queue / ";
    s += liked ? "Remove from Liked Songs" : "Add to Liked Songs";
    s += " | Add to Playlist > (Liked Songs, Road Trip 2025, Empty List, Temp Mix, ---, New Playlist...)";
    s += " / Go to > (Artist, Album, Folder) | Go to song / Share > (Copy Path, Reveal in Explorer)";
    s += " / Remove from Queue";
    return s;
}

std::string queue_yt_expected(bool liked)
{
    std::string s = "Play | Play Next | Add to Queue / ";
    s += liked ? "Remove from Liked Songs" : "Add to Liked Songs";
    s += " | Add to YouTube Playlist > (Liked Songs, Synth Mix 2025, My Local List, ---, New Playlist...)";
    s += " / Go to song / Share > (Copy Link) / Remove from Queue";
    return s;
}

std::string queue_radio_expected(bool liked)
{
    return std::string("Play / ") + (liked ? "Remove from Liked Radios" : "Add to Liked Radios") +
           " / Go to song / Share > (Copy Stream URL) / Remove from Queue";
}

void test_area_d()
{
    // ---- D1: now-playing (transport / Player) menus -----------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        f.paint("D.now_playing_local_png", L"d_now_playing_local.png");
        const RECT npr = mw.transport_.now_playing_rect();
        const POINT np_pt = rect_center(npr);
        qa_rclick(mw, np_pt);
        const std::string d = describe_menu(g_menu);
        qc("D.now_playing_local_menu",
           npr.right > npr.left &&
               d == now_playing_local_expected(false, true) && menu_no_grey(g_menu),
           "menu=" + d);
        // Player workspace right-click on the now-playing block -> same menu.
        app.set_player_mode(true);
        mw.layout();
        const bool player_layout = app.player_mode() && mw.rc_now_playing_.right > mw.rc_now_playing_.left;
        const POINT pp = rect_center(mw.rc_now_playing_);
        qa_rclick(mw, pp);
        const std::string dp = describe_menu(g_menu);
        qc("D.now_playing_player_mode_same_menu",
           player_layout && dp == now_playing_local_expected(false, true) &&
               menu_no_grey(g_menu),
           "layout=" + std::to_string(player_layout) + " menu=" + dp);
        f.paint("D.player_mode_png", L"d_player_mode.png");
        app.set_player_mode(false);
        mw.layout();

        // Liked current track -> dynamic label.
        const int liked_idx = f.playlist_index(kLikedSongsName);
        app.open_saved_playlist(liked_idx);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string dl = describe_menu(g_menu);
        qc("D.now_playing_liked_label_dynamic",
           dl == now_playing_local_expected(true, true), "menu=" + dl);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        if (ytrow.x >= 0)
            qa_click(mw, ytrow, false, false);
        f.set_player_state(PlayerState::Playing, 0.0, 200.0);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string d = describe_menu(g_menu);
        qc("D.now_playing_youtube_menu",
           ytrow.x >= 0 && d == now_playing_yt_expected(false) && menu_no_grey(g_menu),
           "menu=" + d);
        // Liked YouTube current track -> Remove.
        const int liked_yt = f.yt_index(kYouTubeLikedPlaylistId);
        app.open_youtube_playlist(liked_yt);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string dl = describe_menu(g_menu);
        qc("D.now_playing_youtube_liked_label_dynamic",
           dl == now_playing_yt_expected(true), "menu=" + dl);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string d = describe_menu(g_menu);
        qc("D.now_playing_radio_menu",
           d == "Play / Add to Liked Radios / Go to song / Share > (Copy Stream URL)" &&
               menu_no_grey(g_menu),
           "menu=" + d);

        // Radio row / station menu and liked label (Liked Radios view rows are
        // liked by definition).
        app.open_user_radios();
        mw.layout();
        qa_rclick(mw, row_point(mw, 0));
        const std::string dl = describe_menu(g_menu);
        qc("D.radio_row_menu_liked_dynamic",
           dl == radio_row_menu_expected(true) && menu_no_grey(g_menu),
           "menu=" + dl);
    }

    // ---- D2: queue row menus ----------------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1)); // queue 3, current 1
        mw.layout();
        f.paint("D.queue_local_png", L"d_queue_local.png");
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        const POINT q0 = find_queue_point(app, mw, 0);
        qa_rclick(mw, q0);
        const std::string d = describe_menu(g_menu);
        qc("D.queue_row_local_menu",
           q0.x >= 0 && mw.playlist_.selected() == 0 && f.queue_paths() == q_before &&
               app.queue_.current_index() == cur_before && menu_no_grey(g_menu) &&
               d == queue_local_expected(false),
           "sel=" + std::to_string(mw.playlist_.selected()) + " menu=" + d);
        // Right-click on the selected row keeps the single selection and the
        // Play action on it plays that queue row.
        qa_rclick(mw, find_queue_point(app, mw, 2), L"Play");
        qc("D.queue_row_rclick_play_action",
           mw.playlist_.selected() == 2 && app.queue_.current_index() == 2 &&
               f.queue_paths() == q_before,
           "cur=" + std::to_string(app.queue_.current_index()));
        // Liked queue rows (Liked Songs playlist): dynamic label.
        const int liked_idx = f.playlist_index(kLikedSongsName);
        app.open_saved_playlist(liked_idx);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        qa_rclick(mw, find_queue_point(app, mw, 1));
        const std::string dl = describe_menu(g_menu);
        qc("D.queue_row_local_liked_label_dynamic",
           dl == queue_local_expected(true), "menu=" + dl);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        if (ytrow.x >= 0)
            qa_click(mw, ytrow, false, false);
        f.set_player_state(PlayerState::Playing, 0.0, 200.0);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        f.paint("D.queue_yt_png", L"d_queue_yt.png");
        const POINT q0 = find_queue_point(app, mw, 0);
        qa_rclick(mw, q0);
        const std::string d = describe_menu(g_menu);
        qc("D.queue_row_youtube_menu",
           q0.x >= 0 && mw.playlist_.selected() == 0 && menu_no_grey(g_menu) &&
               d == queue_yt_expected(false),
           "menu=" + d);
    }
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        mw.layout();
        f.paint("D.queue_radio_png", L"d_queue_radio.png");
        const POINT q0 = find_queue_point(app, mw, 0);
        qa_rclick(mw, q0);
        const std::string d = describe_menu(g_menu);
        qc("D.queue_row_radio_menu",
           q0.x >= 0 && mw.playlist_.selected() == 0 && menu_no_grey(g_menu) &&
               d == queue_radio_expected(false),
           "menu=" + d);
    }

    // ---- D3: sidebar menus not covered by area A --------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        // Local PLAYLISTS "+" button menu.
        const POINT padd = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::PlaylistsAdd;
        });
        qa_rclick(mw, padd);
        const std::string dp = describe_menu(g_menu);
        qc("D.sidebar_playlists_add_menu",
           padd.x >= 0 && dp == "New Playlist... | Import M3U8..." && menu_no_grey(g_menu) &&
               app.queue_.empty(),
           "menu=" + dp);
        // Sidebar folder root menu + action check: Play Next hidden? no, folder
        // menu Play/Add to Queue as designed.
        const POINT root_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
        });
        qa_rclick(mw, root_pt);
        const std::string df = describe_menu(g_menu);
        qc("D.sidebar_folder_root_menu",
           root_pt.x >= 0 && df == folder_menu_expected(true) && menu_no_grey(g_menu) &&
               app.queue_.empty(),
           "menu=" + df);
        // Sidebar saved playlist "Add to Queue" action appends tracks.
        const int road = f.playlist_index(L"Road Trip 2025");
        const POINT rp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == road;
        });
        qa_rclick(mw, rp, L"Add to Queue");
        qc("D.sidebar_playlist_add_to_queue_action",
           rp.x >= 0 && app.queue_.size() == 3 && app.view_mode() == ViewMode::AllTracks,
           "queue=" + std::to_string(app.queue_.size()) + " view=" +
               std::to_string(static_cast<int>(app.view_mode())));
        // YouTube "+" add menu.
        click_tab(f, 2);
        mw.layout();
        const POINT yadd = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubeAdd;
        });
        qa_rclick(mw, yadd);
        const std::string dy = describe_menu(g_menu);
        qc("D.sidebar_youtube_add_menu",
           yadd.x >= 0 && dy == "New Playlist... / Add Playlist by URL..." &&
               menu_no_grey(g_menu),
           "menu=" + dy);
    }

    // ---- D5: "Go to song" (UI §5) single-label menu model + navigation -----
    // One literal label "Go to song" in every menu/source. It takes the user
    // TO THE CURRENTLY PLAYING SONG: restores the queue origin view
    // (Local/Radio/YouTube), marks + centers the origin row in the sidebar
    // (when the origin has a sidebar row) and selects + scrolls the song row.
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto row_selected_and_visible = [&](int row) {
            mw.layout();
            const size_t count = app.row_count();
            if (row < 0 || static_cast<size_t>(row) >= count)
                return false;
            if (mw.track_list_.selected_rows() != std::vector<int>{ row } ||
                mw.track_list_.focus_row() != row)
                return false;
            const RECT rr = mw.track_list_.row_rect(row);
            const RECT rows = mw.track_list_.rows_rect();
            return rr.bottom > rr.top && rr.top >= rows.top && rr.bottom <= rows.bottom;
        };
        const int road = f.playlist_index(L"Road Trip 2025");

        // (a)+(local playlist): Player workspace art right-click while another
        // view is shown -> back to the playlist view, playing row selected.
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 30.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1)); // queue 3, current 1 (Road Trip)
        const std::wstring playing_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        app.set_player_mode(true);
        mw.layout();
        qa_rclick(mw, rect_center(mw.rc_now_playing_));
        const std::string np_player_menu = describe_menu(g_menu);
        qa_rclick(mw, rect_center(mw.rc_now_playing_), L"Go to song");
        const int playing_row = app.find_visible_row_by_path(playing_path);
        const SidebarMark mark_road =
            sidebar_mark_state(mw, SidebarSelection::Playlist, static_cast<size_t>(road));
        qc("D.go_origin_local_playlist_now_playing",
           np_player_menu == now_playing_local_expected(false, true) &&
               menu_no_grey(g_menu) && !app.player_mode() &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && mw.sidebar_.tab() == SidebarTab::Local &&
               mark_road.selected && mark_road.visible && mark_road.centered &&
               playing_row == 1 && row_selected_and_visible(playing_row) &&
               app.queue_.size() == 3 && app.queue_.current_index() == 1,
           "menu=" + np_player_menu + " row=" + std::to_string(playing_row) +
               " mark=" + std::to_string(mark_road.selected) + "/" +
               std::to_string(mark_road.visible) + "/" + std::to_string(mark_road.centered) +
               " delta=" + std::to_string(mark_road.center_delta));

        // (b) playlist view row menu while playing FROM that playlist: label
        // "Go to song"; reveals the playing row (current = 1) even though
        // row 0 is selected/clicked.
        mw.layout();
        qa_click(mw, row_point(mw, 0), false, false);
        qa_rclick(mw, row_point(mw, 0));
        const std::string same_view_menu = describe_menu(g_menu);
        qa_rclick(mw, row_point(mw, 0), L"Go to song");
        const int road_row = app.find_visible_row_by_path(playing_path);
        qc("D.go_origin_playlist_row_same_view",
           same_view_menu == local_track_menu_expected(false, true, true) &&
               menu_no_grey(g_menu) && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && road_row == 1 &&
               row_selected_and_visible(road_row) && app.queue_.current_index() == 1,
           "menu=" + same_view_menu + " row=" + std::to_string(road_row));

        // Local Liked Songs playlist (SavedPlaylist named Liked Songs).
        const int liked_idx = f.playlist_index(kLikedSongsName);
        app.open_saved_playlist(liked_idx);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 0));
        const std::wstring liked_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
        const int liked_row_after = app.find_visible_row_by_path(liked_path);
        const SidebarMark mark_liked =
            sidebar_mark_state(mw, SidebarSelection::Playlist, static_cast<size_t>(liked_idx));
        qc("D.go_origin_local_liked_songs",
           menu_has(g_menu, L"Go to song") &&
               app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == liked_idx && liked_row_after == 0 &&
               row_selected_and_visible(liked_row_after) && mark_liked.selected &&
               mark_liked.visible && mark_liked.centered,
           "menu=" + describe_menu(g_menu) + " row=" + std::to_string(liked_row_after) +
               " mark=" + std::to_string(mark_liked.selected) + "/" +
               std::to_string(mark_liked.visible) + "/" + std::to_string(mark_liked.centered));

        // Single song from All Tracks -> label "Go to song" (never
        // "Go to song") and selects that track's row in All Tracks.
        app.set_view_all();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 10.0, 243.0);
        qa_dblclick(mw, row_point(mw, 4));
        const std::wstring single_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.open_saved_playlist(road);
        mw.layout();
        app.set_player_mode(true);
        mw.layout();
        qa_rclick(mw, rect_center(mw.rc_now_playing_), L"Go to song");
        const int single_row = app.find_visible_row_by_path(single_path);
        const SidebarMark mark_all = sidebar_mark_state(mw, SidebarSelection::AllTracks);
        qc("D.go_origin_all_tracks_single",
           app.queue_.size() == 1 && app.queue_header_title() == L"Queue \u00B7 All Tracks" &&
               menu_has(g_menu, L"Go to song") &&
               !menu_has(g_menu, L"Go to playlist") && !menu_has(g_menu, L"Go to station") &&
               !menu_has(g_menu, L"Go to collection") &&
               menu_no_grey(g_menu) && !app.player_mode() &&
               app.view_mode() == ViewMode::AllTracks && single_row == 4 &&
               row_selected_and_visible(single_row) && mark_all.selected && mark_all.visible &&
               app.queue_.current_index() == 0,
           "menu=" + describe_menu(g_menu) + " row=" + std::to_string(single_row));

        // (b) inside a playlist view while the queue origin is a DIFFERENT
        // view (All Tracks): item follows the origin ("Go to song") and
        // leaves the open playlist for the origin view.
        app.open_saved_playlist(road);
        mw.layout();
        qa_rclick(mw, row_point(mw, 0));
        const std::string diff_menu = describe_menu(g_menu);
        qa_rclick(mw, row_point(mw, 0), L"Go to song");
        const int single_row2 = app.find_visible_row_by_path(single_path);
        qc("D.go_origin_playlist_row_diff_origin",
           diff_menu.find("Go to > (Artist, Album, Folder) | Go to song") !=
                   std::string::npos &&
               diff_menu.find("Go to playlist") == std::string::npos &&
               diff_menu.find("Go to station") == std::string::npos &&
               diff_menu.find("Go to collection") == std::string::npos &&
               menu_no_grey(g_menu) && app.view_mode() == ViewMode::AllTracks &&
               single_row2 == 4 && row_selected_and_visible(single_row2),
           "menu=" + diff_menu + " row=" + std::to_string(single_row2));

        // Queue row context menu carries the same shared item.
        qa_dblclick(mw, row_point(mw, 1));
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 30.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        const std::wstring road_playing =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        const POINT qp = find_queue_point(app, mw, 2);
        qa_rclick(mw, qp);
        const std::string qmenu = describe_menu(g_menu);
        qa_rclick(mw, qp, L"Go to song");
        const int q_road_row = app.find_visible_row_by_path(road_playing);
        qc("D.go_origin_queue_row_menu",
           qp.x >= 0 && qmenu.find("Go to > (Artist, Album, Folder) | Go to song") !=
                            std::string::npos &&
               menu_no_grey(g_menu) && app.view_mode() == ViewMode::SavedPlaylist &&
               app.active_saved_playlist() == road && q_road_row == 1 &&
               row_selected_and_visible(q_road_row) && app.queue_.current_index() == 1,
           "menu=" + qmenu + " row=" + std::to_string(q_road_row));

        // Folder origin (sidebar root double-click plays the folder).
        {
            const POINT root_pt = find_sidebar(mw, [](const SidebarHit& h) {
                return h.kind == SidebarHit::Root && h.root == 0 && !h.chevron;
            });
            bool played = false;
            if (root_pt.x >= 0) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(root_pt);
                mw.on_mouse_up(root_pt);
                mw.mouse_button_state_ = 0;
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_dblclk(root_pt);
                mw.mouse_button_state_ = 0;
                played = app.queue_.size() == 14 && app.has_queue_origin();
            }
            app.set_view_all();
            mw.layout();
            f.set_player_state(PlayerState::Playing, 20.0, 214.0);
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            mw.layout();
            const Track* cur = app.queue_.current();
            const int frow = cur ? app.find_visible_row_by_path(cur->path) : -1;
            const SidebarMark mark_folder =
                sidebar_mark_state(mw, SidebarSelection::Root, 0, 0, 0);
            qc("D.go_origin_folder",
               played && app.view_mode() == ViewMode::Folder && app.queue_.size() == 14 &&
                   frow >= 0 && row_selected_and_visible(frow) && mark_folder.selected &&
                   mark_folder.visible && mark_folder.centered,
               "played=" + std::to_string(played) + " view=" +
                   std::to_string(static_cast<int>(app.view_mode())) + " row=" +
                   std::to_string(frow) + " mark=" + std::to_string(mark_folder.selected) + "/" +
                   std::to_string(mark_folder.visible) + "/" +
                   std::to_string(mark_folder.centered) + " delta=" +
                   std::to_string(mark_folder.center_delta));
        }

        // Smart group (artist) origin: single song from the group view.
        {
            const std::wstring artist = L"Aurora Lane";
            app.open_smart_group(SmartGroupKind::Artist, artist, L"");
            mw.layout();
            const bool group_rows = app.view_mode() == ViewMode::SmartArtist &&
                                    app.row_count() > 0;
            f.set_player_state(PlayerState::Playing, 10.0, 199.0);
            qa_dblclick(mw, row_point(mw, 0));
            const std::wstring artist_path =
                app.queue_.current() ? app.queue_.current()->path : L"";
            app.set_view_all();
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
            const std::string amenu = describe_menu(g_menu);
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            const int arow = app.find_visible_row_by_path(artist_path);
            qc("D.go_origin_smart_group",
               group_rows && menu_has(g_menu, L"Go to song") &&
                   amenu.find("Go to playlist") == std::string::npos &&
                   amenu.find("Go to station") == std::string::npos &&
                   amenu.find("Go to collection") == std::string::npos &&
                   menu_no_grey(g_menu) && app.view_mode() == ViewMode::SmartArtist &&
                   app.smart_view_name() == artist && arow == 0 &&
                   row_selected_and_visible(arow),
               "menu=" + amenu + " row=" + std::to_string(arow));
        }

        // Deleted origin playlist: index remap keeps the same playlist, and
        // deleting the origin itself drops the origin (item hidden).
        {
            const int temp_idx = f.playlist_index(L"Temp Mix");
            const int empty_idx = f.playlist_index(L"Empty List");
            app.open_saved_playlist(temp_idx);
            mw.layout();
            qa_dblclick(mw, row_point(mw, 0));
            const std::wstring temp_path =
                app.queue_.current() ? app.queue_.current()->path : L"";
            const bool deleted_earlier =
                app.delete_saved_playlist(empty_idx) > 0 &&
                app.has_queue_origin() && app.can_go_to_playing_origin();
            const int temp_now = f.playlist_index(L"Temp Mix");
            app.set_view_all();
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            const int temp_row = app.find_visible_row_by_path(temp_path);
            qc("D.go_origin_deleted_earlier_playlist_remaps",
               deleted_earlier && temp_now >= 0 && app.view_mode() == ViewMode::SavedPlaylist &&
                   app.active_saved_playlist() == temp_now && temp_row == 0 &&
                   row_selected_and_visible(temp_row),
               "deleted=" + std::to_string(deleted_earlier) + " temp_now=" +
                   std::to_string(temp_now) + " active=" +
                   std::to_string(app.active_saved_playlist()));

            const bool deleted_origin = app.delete_saved_playlist(temp_now) > 0;
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
            const std::string dmenu = describe_menu(g_menu);
            qc("D.go_origin_deleted_origin_playlist_hidden",
               deleted_origin && !app.has_queue_origin() && !app.can_go_to_playing_origin() &&
                   app.queue_header_title() == L"Queue" &&
                   !menu_has(g_menu, L"Go to song") &&
                   !menu_has(g_menu, L"Go to playlist") &&
                   !menu_has(g_menu, L"Go to station") &&
                   !menu_has(g_menu, L"Go to collection") && menu_no_grey(g_menu),
               "menu=" + dmenu + " header=" + to_utf8(app.queue_header_title()));
        }

        // Playing track removed from its origin playlist: the view still
        // navigates (origin resolvable), no row can be selected for the gone
        // track; queue/current untouched.
        {
            const int road2 = f.playlist_index(L"Road Trip 2025");
            app.open_saved_playlist(road2);
            mw.layout();
            f.set_player_state(PlayerState::Playing, 40.0, 199.0);
            qa_dblclick(mw, row_point(mw, 1));
            const std::wstring gone =
                app.queue_.current() ? app.queue_.current()->path : L"";
            const auto q_before = f.queue_paths();
            app.remove_tracks_from_current_playlist({ gone });
            app.set_view_all();
            mw.layout();
            qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
            qc("D.go_origin_track_removed_from_origin_playlist",
               app.view_mode() == ViewMode::SavedPlaylist &&
                   app.active_saved_playlist() == road2 && app.view_title() == L"Road Trip 2025" &&
                   app.find_visible_row_by_path(gone) < 0 &&
                   mw.track_list_.selected_rows().empty() && f.queue_paths() == q_before &&
                   app.queue_.current_index() == 1,
               "view=" + std::to_string(static_cast<int>(app.view_mode())) + " sel=" +
                   std::to_string(mw.track_list_.selected_rows().size()));
        }

        // Empty queue inside a playlist view: no origin, item hidden (not
        // greyed) in the playlist row menu.
        {
            app.clear_queue();
            app.open_saved_playlist(f.playlist_index(kLikedSongsName));
            mw.layout();
            qa_rclick(mw, row_point(mw, 0));
            const std::string empty_menu = describe_menu(g_menu);
            qc("D.go_origin_hidden_without_queue",
               app.queue_.size() == 0 && !menu_has(g_menu, L"Go to song") &&
                   !menu_has(g_menu, L"Go to playlist") &&
                   !menu_has(g_menu, L"Go to station") &&
                   !menu_has(g_menu, L"Go to collection") && menu_no_grey(g_menu),
               "menu=" + empty_menu);
        }
    }

    // Radio origins: search single station, group view, Liked Radios.
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto row_selected_and_visible = [](MainWindow& w, App& a, int row) {
            w.layout();
            const size_t count = a.row_count();
            if (row < 0 || static_cast<size_t>(row) >= count)
                return false;
            const RECT rr = w.track_list_.row_rect(row);
            const RECT rows = w.track_list_.rows_rect();
            return w.track_list_.selected_rows() == std::vector<int>{ row } &&
                   w.track_list_.focus_row() == row && rr.bottom > rr.top &&
                   rr.top >= rows.top && rr.bottom <= rows.bottom;
        };
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0)); // single station from search
        const std::wstring station_path =
            app.radio_active() && app.current_radio_track() ? app.current_radio_track()->path
                                                             : L"";
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string rmenu = describe_menu(g_menu);
        click_tab(f, 0); // Local view: queue keeps playing, origin still RadioSearch
        mw.layout();
        const POINT qp = find_queue_point(app, mw, 0);
        qa_rclick(mw, qp);
        const std::string rq_menu = describe_menu(g_menu);
        qa_rclick(mw, qp, L"Go to song");
        mw.layout();
        const int rrow = app.find_visible_row_by_path(station_path);
        qc("D.go_origin_radio_search_single",
           rmenu == "Play / Add to Liked Radios / Go to song / Share > (Copy Stream URL)" &&
               rq_menu == queue_radio_expected(false) && menu_no_grey(g_menu) &&
               app.radio_active() && app.queue_.size() == 1 &&
               app.view_mode() == ViewMode::RadioSearch && app.radio_query() == L"jazz fm" &&
               mw.sidebar_.tab() == SidebarTab::Radio && rrow == 0 &&
               row_selected_and_visible(mw, app, rrow) &&
               app.queue_.current() && app.queue_.current()->path == station_path,
           "rnow=" + rmenu + " rqueue=" + rq_menu + " row=" + std::to_string(rrow));

        // Query edited after the search -> cached results no longer resolve
        // (no network fetch): item hidden until the search is shown again.
        app.set_view_all();
        app.set_radio_query(L"other query");
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const std::string rhidden = describe_menu(g_menu);
        qc("D.go_origin_radio_search_stale_query_hidden",
           !menu_has(g_menu, L"Go to song") && menu_no_grey(g_menu) &&
               rhidden == "Play / Add to Liked Radios / Share > (Copy Stream URL)",
           "menu=" + rhidden);
        qc("D.go_origin_radio_queue_stale_query_hidden",
           app.go_to_playing_origin_label() == nullptr, "label=null expected");

        // Radio group origin (group view played as a group).
        Fixture fg;
        App& appg = fg.app;
        MainWindow& mwg = fg.mw;
        click_tab(fg, 1);
        appg.open_radio_group(L"80s");
        mwg.layout();
        fg.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mwg, row_point(mwg, 2));
        const Track* group_station = appg.queue_.current();
        const std::wstring group_path = group_station ? group_station->path : L"";
        const auto group_q = fg.queue_paths();
        click_tab(fg, 0);
        mwg.layout();
        qa_rclick(mwg, rect_center(mwg.transport_.now_playing_rect()), L"Go to song");
        const int grow = appg.find_visible_row_by_path(group_path);
        qc("D.go_origin_radio_group",
           appg.radio_active() && appg.radio_group_queue() && appg.queue_.size() == 11 &&
               appg.view_mode() == ViewMode::Radio && appg.radio_group_view() &&
               appg.radio_view_group_name() == L"80s" && mwg.sidebar_.tab() == SidebarTab::Radio &&
               grow == 2 && fg.queue_paths() == group_q && appg.queue_.current_index() == 2 &&
               row_selected_and_visible(mwg, appg, grow),
           "menu=" + describe_menu(g_menu) + " row=" + std::to_string(grow));

        // Liked Radios origin.
        Fixture fl;
        App& appl = fl.app;
        MainWindow& mwl = fl.mw;
        click_tab(fl, 1);
        appl.open_user_radios();
        mwl.layout();
        fl.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mwl, row_point(mwl, 1));
        const Track* liked_station = appl.queue_.current();
        const std::wstring liked_station_path = liked_station ? liked_station->path : L"";
        const bool station_liked =
            appl.current_radio_track() && appl.is_track_liked(*appl.current_radio_track());
        const std::string liked_menu_expected =
            std::string("Play / ") +
            (station_liked ? "Remove from Liked Radios" : "Add to Liked Radios") +
            " / Go to song / Share > (Copy Stream URL)";
        click_tab(fl, 0);
        mwl.layout();
        qa_rclick(mwl, rect_center(mwl.transport_.now_playing_rect()));
        const std::string lmenu = describe_menu(g_menu);
        qa_rclick(mwl, rect_center(mwl.transport_.now_playing_rect()), L"Go to song");
        const int lrow = appl.find_visible_row_by_path(liked_station_path);
        qc("D.go_origin_liked_radios",
           lmenu == liked_menu_expected && menu_no_grey(g_menu) &&
               appl.view_mode() == ViewMode::Radio && appl.radio_user_view() &&
               appl.queue_.size() == 1 && lrow == 1 &&
               row_selected_and_visible(mwl, appl, lrow),
           "menu=" + lmenu + " row=" + std::to_string(lrow));
    }

    // YouTube origins: saved playlist, Liked Songs, playlist row menu, song
    // search (single song).
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        auto row_selected_and_visible = [&](int row) {
            mw.layout();
            const size_t count = app.row_count();
            if (row < 0 || static_cast<size_t>(row) >= count)
                return false;
            const RECT rr = mw.track_list_.row_rect(row);
            const RECT rows = mw.track_list_.rows_rect();
            return mw.track_list_.selected_rows() == std::vector<int>{ row } &&
                   mw.track_list_.focus_row() == row && rr.bottom > rr.top &&
                   rr.top >= rows.top && rr.bottom <= rows.bottom;
        };
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        const POINT ytrow = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::YouTubePlaylist &&
                   static_cast<int>(h.youtube) == synth;
        });
        if (ytrow.x >= 0)
            qa_click(mw, ytrow, false, false);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 200.0);
        qa_dblclick(mw, row_point(mw, 1));
        const std::wstring yt_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        click_tab(f, 0);
        mw.layout();
        app.set_player_mode(true);
        mw.layout();
        qa_rclick(mw, rect_center(mw.rc_now_playing_));
        const std::string yt_np_menu = describe_menu(g_menu);
        qa_rclick(mw, rect_center(mw.rc_now_playing_), L"Go to song");
        const int yrow = app.find_visible_row_by_path(yt_path);
        const SidebarMark mark_yt =
            sidebar_mark_state(mw, SidebarSelection::YouTubePlaylist, 0, 0, 0,
                               static_cast<size_t>(synth));
        qc("D.go_origin_youtube_playlist_now_playing",
           yt_np_menu == now_playing_yt_expected(false) && menu_no_grey(g_menu) &&
               !app.player_mode() && app.view_mode() == ViewMode::YouTubePlaylist &&
               !app.youtube_preview_active() && app.active_youtube_playlist() == synth &&
               mw.sidebar_.tab() == SidebarTab::YouTube && mark_yt.selected &&
               mark_yt.visible && mark_yt.centered && yrow == 1 &&
               row_selected_and_visible(yrow) && app.queue_.size() == 3 &&
               app.queue_.current_index() == 1,
           "menu=" + yt_np_menu + " row=" + std::to_string(yrow) + " mode=" +
               std::to_string(app.player_mode()) + " mark=" +
               std::to_string(mark_yt.selected) + "/" + std::to_string(mark_yt.visible) + "/" +
               std::to_string(mark_yt.centered));

        // YouTube Liked Songs playlist: "Go to song" + playlist row menu
        // inside it (same view) reveals the playing row.
        const int liked_yt = f.yt_index(kYouTubeLikedPlaylistId);
        app.open_youtube_playlist(liked_yt);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 5.0, 120.0);
        qa_dblclick(mw, row_point(mw, 0)); // whole Liked Songs (yt), current 0
        const std::wstring yt_liked_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        app.set_view_all();
        mw.layout();
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()), L"Go to song");
        const int ylrow = app.find_visible_row_by_path(yt_liked_path);
        const SidebarMark mark_yt_liked =
            sidebar_mark_state(mw, SidebarSelection::YouTubePlaylist, 0, 0, 0,
                               static_cast<size_t>(liked_yt));
        qc("D.go_origin_youtube_liked_songs",
           app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && mw.sidebar_.tab() == SidebarTab::YouTube &&
               ylrow == 0 && row_selected_and_visible(ylrow) && app.queue_.size() == 2 &&
               mark_yt_liked.selected && mark_yt_liked.visible && mark_yt_liked.centered,
           "row=" + std::to_string(ylrow) + " menu=" + describe_menu(g_menu) +
               " mark=" + std::to_string(mark_yt_liked.selected) + "/" +
               std::to_string(mark_yt_liked.visible) + "/" +
               std::to_string(mark_yt_liked.centered));
        mw.layout();
        qa_click(mw, row_point(mw, 1), false, false);
        qa_rclick(mw, row_point(mw, 1));
        const std::string yt_row_menu = describe_menu(g_menu);
        qa_rclick(mw, row_point(mw, 1), L"Go to song");
        const int ylrow2 = app.find_visible_row_by_path(yt_liked_path);
        qc("D.go_origin_youtube_playlist_row_same_view",
           menu_has(g_menu, L"Go to song") && menu_no_grey(g_menu) &&
               yt_row_menu.find(" / Go to song / Share > (Copy Link) / Remove from Playlist") !=
                   std::string::npos &&
               app.view_mode() == ViewMode::YouTubePlaylist &&
               app.active_youtube_playlist() == liked_yt && ylrow2 == 0 &&
               row_selected_and_visible(ylrow2),
           "menu=" + yt_row_menu + " row=" + std::to_string(ylrow2));

        // Single song from YouTube song search -> label "Go to song"; query
        // edited afterwards hides the item (cached results no longer apply).
        Fixture fy;
        App& appy = fy.app;
        MainWindow& mwy = fy.mw;
        fy.setup_youtube_song_search();
        mwy.layout();
        fy.set_player_state(PlayerState::Playing, 0.0, 160.0);
        qa_dblclick(mwy, row_point(mwy, 1));
        const std::wstring ys_path =
            appy.queue_.current() ? appy.queue_.current()->path : L"";
        click_tab(fy, 0);
        mwy.layout();
        qa_rclick(mwy, rect_center(mwy.transport_.now_playing_rect()));
        const std::string ys_menu = describe_menu(g_menu);
        qa_rclick(mwy, rect_center(mwy.transport_.now_playing_rect()), L"Go to song");
        int ys_row = -1;
        {
            mwy.layout();
            ys_row = appy.find_visible_row_by_path(ys_path);
            const RECT rr = ys_row >= 0 ? mwy.track_list_.row_rect(ys_row) : RECT{};
            const RECT rows = mwy.track_list_.rows_rect();
            qc("D.go_origin_youtube_song_search_single",
               appy.queue_.size() == 1 && appy.queue_header_title() == L"Queue \u00B7 YouTube: synthwave" &&
                   ys_menu.find(" / Go to song / Share > (Copy Link)") != std::string::npos &&
                   menu_no_grey(g_menu) && appy.view_mode() == ViewMode::YouTubeSearch &&
                   appy.youtube_search_songs() && appy.youtube_query() == L"synthwave" &&
                   mwy.sidebar_.tab() == SidebarTab::YouTube && ys_row == 1 &&
                   mwy.track_list_.selected_rows() == std::vector<int>{ 1 } &&
                   rr.bottom > rr.top && rr.top >= rows.top && rr.bottom <= rows.bottom,
               "menu=" + ys_menu + " row=" + std::to_string(ys_row));
        }
        appy.set_view_all();
        appy.set_youtube_query(L"other");
        mwy.layout();
        qa_rclick(mwy, rect_center(mwy.transport_.now_playing_rect()));
        const std::string ys_hidden = describe_menu(g_menu);
        qc("D.go_origin_youtube_search_stale_query_hidden",
           !menu_has(g_menu, L"Go to song") && menu_no_grey(g_menu) &&
               ys_hidden.find("Go to") == std::string::npos,
           "menu=" + ys_hidden);
    }

    // ---- D4: Ctrl+Shift+L like/unlike current track across views ----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 30.0, 199.0);
        qa_dblclick(mw, row_point(mw, 1));
        mw.layout();
        const std::wstring current_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        const bool initially_unliked = !app.is_track_liked(*app.queue_.current()) &&
                                       !app.row_is_liked(1) &&
                                       !app.transport_state().now_liked &&
                                       !app.tray_panel_state().liked;
        key_with_ctrl_shift(mw, 'L');
        mw.layout();
        const bool liked_ok =
            app.is_track_liked(*app.queue_.current()) && app.row_is_liked(1) &&
            app.queue_row_is_liked(static_cast<size_t>(app.queue_current_index())) &&
            app.transport_state().now_liked &&
            app.tray_panel_state().liked && app.player_state() == PlayerState::Playing &&
            app.queue_.current() && app.queue_.current()->path == current_path;
        qa_rclick(mw, row_point(mw, 1));
        const bool row_menu_remove = menu_has(g_menu, L"Remove from Liked Songs");
        qa_rclick(mw, rect_center(mw.transport_.now_playing_rect()));
        const bool now_menu_remove = menu_has(g_menu, L"Remove from Liked Songs");
        app.set_player_mode(true);
        mw.layout();
        key_with_ctrl_shift(mw, 'L');
        mw.layout();
        const bool unliked_ok =
            !app.is_track_liked(*app.queue_.current()) && !app.row_is_liked(1) &&
            !app.queue_row_is_liked(static_cast<size_t>(app.queue_current_index())) &&
            !app.transport_state().now_liked &&
            !app.tray_panel_state().liked && app.player_state() == PlayerState::Playing &&
            app.queue_.current() && app.queue_.current()->path == current_path;
        qa_rclick(mw, rect_center(mw.rc_now_playing_));
        const bool player_menu_add = menu_has(g_menu, L"Add to Liked Songs") &&
                                     !menu_has(g_menu, L"Remove from Liked Songs");
        app.set_player_mode(false);
        mw.layout();
        qa_rclick(mw, row_point(mw, 1));
        const bool row_menu_add = menu_has(g_menu, L"Add to Liked Songs") &&
                                  !menu_has(g_menu, L"Remove from Liked Songs");
        qc("D.like_shortcut_local_toggles_ui_without_stopping",
           initially_unliked && liked_ok && unliked_ok && row_menu_remove &&
               now_menu_remove && player_menu_add && row_menu_add,
           "liked=" + std::to_string(liked_ok) + " unliked=" +
               std::to_string(unliked_ok) + " menus=" + std::to_string(row_menu_remove) +
               "/" + std::to_string(now_menu_remove) + "/" +
               std::to_string(player_menu_add) + "/" + std::to_string(row_menu_add));

        Fixture fr;
        App& appr = fr.app;
        MainWindow& mwr = fr.mw;
        click_tab(fr, 1);
        fr.setup_radio_search();
        mwr.layout();
        fr.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mwr, row_point(mwr, 0));
        mwr.layout();
        const std::wstring station_path =
            appr.queue_.current() ? appr.queue_.current()->path : L"";
        const bool radio_started = appr.radio_active() && !appr.transport_state().now_liked &&
                                   !appr.row_is_liked(0);
        key_with_ctrl_shift(mwr, 'L');
        const bool radio_liked = appr.is_track_liked(*appr.queue_.current()) &&
                                 appr.row_is_liked(0) && appr.transport_state().now_liked &&
                                 appr.tray_panel_state().liked && appr.radio_active() &&
                                 appr.player_state() == PlayerState::Playing;
        qa_rclick(mwr, rect_center(mwr.transport_.now_playing_rect()));
        const bool radio_now_remove = menu_has(g_menu, L"Remove from Liked Radios");
        qa_rclick(mwr, row_point(mwr, 0));
        const bool radio_row_remove = menu_has(g_menu, L"Remove from Liked Radios");
        key_with_ctrl_shift(mwr, 'L');
        const bool radio_unliked_ok =
            !appr.is_track_liked(*appr.queue_.current()) && !appr.row_is_liked(0) &&
            !appr.transport_state().now_liked && !appr.tray_panel_state().liked &&
            appr.radio_active() && appr.player_state() == PlayerState::Playing &&
            appr.queue_.size() == 1 && appr.queue_.current() &&
            appr.queue_.current()->path == station_path;
        qa_rclick(mwr, rect_center(mwr.transport_.now_playing_rect()));
        const bool radio_now_add = menu_has(g_menu, L"Add to Liked Radios") &&
                                   !menu_has(g_menu, L"Remove from Liked Radios");
        qa_rclick(mwr, row_point(mwr, 0));
        const bool radio_row_add = menu_has(g_menu, L"Add to Liked Radios") &&
                                   !menu_has(g_menu, L"Remove from Liked Radios");
        qc("D.like_shortcut_radio_unlike_keeps_playback",
           radio_started && radio_liked && radio_unliked_ok && radio_now_remove &&
               radio_row_remove && radio_now_add && radio_row_add,
           "liked=" + std::to_string(radio_liked) + " unliked=" +
               std::to_string(radio_unliked_ok) + " menus=" +
               std::to_string(radio_now_remove) + "/" + std::to_string(radio_row_remove) +
               "/" + std::to_string(radio_now_add) + "/" +
               std::to_string(radio_row_add));
    }

    // ---- D5: saved playlist rename/duplicate/header/sort/delete ------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        mw.layout();
        const int road = f.playlist_index(L"Road Trip 2025");
        const int temp = f.playlist_index(L"Temp Mix");
        const std::wstring empty_err = app.saved_playlist_rename_error(road, L"   ");
        const std::wstring dup_err = app.saved_playlist_rename_error(road, L"temp mix");
        const bool dup_rejected = !app.rename_saved_playlist(road, L"Temp Mix") &&
                                  f.playlist_index(L"Temp Mix") == temp &&
                                  f.playlist_index(L"Road Trip 2025") == road;
        app.open_saved_playlist(road);
        mw.layout();
        set_prompt_text_test_hook(&prompt_text_test_hook);
        g_prompt_title.clear();
        g_prompt_initial.clear();
        g_prompt_empty_error.clear();
        g_prompt_duplicate_error.clear();
        g_prompt_accept = true;
        g_prompt_result = L"Road Trip 2026";
        mw.on_key_down(VK_F2);
        const int renamed = f.playlist_index(L"Road Trip 2026");
        const bool f2_ok = renamed >= 0 && f.playlist_index(L"Road Trip 2025") < 0 &&
                           g_prompt_title == L"Rename Playlist" &&
                           g_prompt_initial == L"Road Trip 2025" && !empty_err.empty() &&
                           !dup_err.empty() &&
                           g_prompt_duplicate_error.find(L"already exists") !=
                               std::wstring::npos &&
                           dup_rejected && app.view_mode() == ViewMode::SavedPlaylist &&
                           app.active_saved_playlist() == renamed;
        // Double-click on the sidebar name plays the playlist (rename is F2
        // or the row context menu only); it never opens the rename prompt.
        mw.layout();
        mw.sync_sidebar();
        const POINT name_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist && static_cast<int>(h.playlist) == renamed &&
                   h.on_name;
        });
        if (name_pt.x >= 0) {
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_down(name_pt);
            mw.on_mouse_up(name_pt);
            mw.mouse_button_state_ = 0;
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(name_pt);
            mw.mouse_button_state_ = 0;
        }
        const bool dbl_ok = name_pt.x >= 0 && f.playlist_index(L"Road Trip 2026") >= 0 &&
                            app.queue_.size() == 3 && app.queue_.current_index() == 0 &&
                            app.queue_origin_title() == L"Road Trip 2026" &&
                            app.view_mode() == ViewMode::SavedPlaylist &&
                            app.active_saved_playlist() == renamed &&
                            g_prompt_initial == L"Road Trip 2025";
        // Restore the original name via F2 for the follow-up checks.
        if (dbl_ok) {
            g_prompt_result = L"Road Trip 2025";
            mw.on_key_down(VK_F2);
        }
        set_prompt_text_test_hook(nullptr);
        qc("D.saved_playlist_rename_f2_dblclick_validates",
           f2_ok && dbl_ok && !empty_err.empty() && !dup_err.empty() && dup_rejected,
           "f2=" + std::to_string(f2_ok) + " dbl=" + std::to_string(dbl_ok) +
               " queue=" + std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));

        // Context menu Duplicate copies tracks into "Copy of <name>".
        mw.layout();
        mw.sync_sidebar();
        const int road_now = f.playlist_index(L"Road Trip 2025");
        const std::vector<Track> source_tracks =
            app.saved_playlists()[static_cast<size_t>(road_now)].tracks;
        const POINT road_pt = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road_now;
        });
        qa_rclick(mw, road_pt, L"Duplicate");
        const int copy_idx = f.playlist_index(L"Copy of Road Trip 2025");
        bool copy_tracks_equal = copy_idx >= 0;
        if (copy_idx >= 0) {
            const std::vector<Track>& copied = app.saved_playlists()[copy_idx].tracks;
            copy_tracks_equal = copied.size() == source_tracks.size();
            for (size_t i = 0; copy_tracks_equal && i < copied.size(); ++i)
                copy_tracks_equal = copied[i].path == source_tracks[i].path;
        }
        qc("D.saved_playlist_duplicate_copies_tracks",
           copy_idx >= 0 && copy_tracks_equal &&
               app.saved_playlists()[copy_idx].name == L"Copy of Road Trip 2025",
           "copy=" + std::to_string(copy_idx) + " road=" + std::to_string(road_now) +
               " equal=" + std::to_string(copy_tracks_equal) + " tracks=" +
               std::to_string(copy_idx >= 0
                                  ? app.saved_playlists()[copy_idx].tracks.size()
                                  : 0) +
               " name=" + (copy_idx >= 0 ? to_utf8(app.saved_playlists()[copy_idx].name)
                                         : std::string()));

        // Header subtitle: main pane count + total duration, and the queue
        // header (saved-playlist view) count + total duration.
        const int road_after_copy = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road_after_copy);
        mw.layout();
        app.play_saved_playlist(road_after_copy);
        mw.layout();
        f.paint("D.saved_playlist_header_subtitle_png", L"d_playlist_header.png");
        const std::wstring expected_meta = L"3 tracks \u00B7 9m 23s";
        qc("D.saved_playlist_header_subtitle_count_duration",
           mw.header_count_text_ == expected_meta &&
               mw.playlist_.subtitle_text() == expected_meta &&
               mw.playlist_.queue_title_ == L"Queue \u00B7 Road Trip 2025",
           "main=" + to_utf8(mw.header_count_text_) + " queue=" +
               to_utf8(mw.playlist_.subtitle_text()));

        // Sort column/direction is stored per saved playlist, not shared.
        const int liked_idx = f.playlist_index(kLikedSongsName);
        const int global_col_before = app.settings_.sort_column;
        app.open_saved_playlist(road_after_copy);
        mw.layout();
        app.toggle_sort(COL_ARTIST);
        const bool road_sorted = app.active_saved_playlist_sort_column() == 1 &&
                                 !app.active_saved_playlist_sort_descending() &&
                                 app.settings_.sort_column == global_col_before;
        app.open_saved_playlist(liked_idx);
        mw.layout();
        const bool liked_independent = app.active_saved_playlist_sort_column() == 0 &&
                                       !app.active_saved_playlist_sort_descending();
        app.toggle_sort(COL_TITLE);
        const bool liked_desc = app.active_saved_playlist_sort_column() == 0 &&
                                app.active_saved_playlist_sort_descending() &&
                                app.saved_playlist_sort_column(road_after_copy) == 1 &&
                                !app.saved_playlist_sort_descending(road_after_copy);
        app.open_saved_playlist(road_after_copy);
        mw.layout();
        const bool road_persisted = app.active_saved_playlist_sort_column() == 1 &&
                                    !app.active_saved_playlist_sort_descending() &&
                                    app.settings_.sort_column == global_col_before;
        qc("D.saved_playlist_sort_per_playlist",
           road_sorted && liked_independent && liked_desc && road_persisted,
           "road=" + std::to_string(road_sorted) + " liked=" +
               std::to_string(liked_independent) + " desc=" +
               std::to_string(liked_desc) + " reopen=" + std::to_string(road_persisted));

        // Deleting the saved playlist that plays/originates the queue keeps
        // the queue and playback, and updates the header title.
        Fixture fd;
        App& appd = fd.app;
        MainWindow& mwd = fd.mw;
        const int droad = fd.playlist_index(L"Road Trip 2025");
        appd.open_saved_playlist(droad);
        mwd.layout();
        fd.set_player_state(PlayerState::Playing, 10.0, 214.0);
        qa_dblclick(mwd, row_point(mwd, 0));
        fd.set_player_state(PlayerState::Playing, 42.0, 199.0);
        const auto qpaths = fd.queue_paths();
        const int qcur = appd.queue_.current_index();
        const bool origin_before =
            appd.queue_header_title() == L"Queue \u00B7 Road Trip 2025";
        const bool deleted = appd.delete_saved_playlist(droad) > 0;
        mwd.layout();
        mwd.sync_sidebar();
        qc("D.saved_playlist_delete_origin_keeps_playback_queue",
           origin_before && deleted && appd.queue_.size() == 3 &&
               fd.queue_paths() == qpaths && appd.queue_.current_index() == qcur &&
               appd.queue_.current() && appd.queue_.current()->path == qpaths[qcur] &&
               appd.player_state() == PlayerState::Playing && !appd.radio_active() &&
               !appd.has_queue_origin() && appd.queue_header_title() == L"Queue" &&
               mwd.playlist_.queue_title_ == L"Queue",
           "deleted=" + std::to_string(deleted) + " queue=" +
               std::to_string(appd.queue_.size()) + " cur=" +
               std::to_string(appd.queue_.current_index()) + " state=" +
               std::to_string(static_cast<int>(appd.player_state())) + " title=" +
               to_utf8(appd.queue_header_title()));
    }
}

// ===========================================================================
// Area E: edge cases
// ===========================================================================

void test_area_e()
{
    // ---- E1: empty lists / empty queue / empty sidebar --------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.saved_playlists_.clear();
        app.youtube_playlists_.clear();
        app.settings_.user_radios.clear();
        app.settings_.library_roots.clear();
        app.settings_.youtube_last_song_searches.clear();
        app.settings_.youtube_last_playlist_searches.clear();
        app.settings_.radio_last_searches.clear();
        app.library_.set_tracks({});
        app.radio_default_tracks_.clear();
        app.radio_user_tracks_.clear();
        app.radio_search_tracks_.clear();
        app.youtube_search_tracks_.clear();
        app.queue_.clear();
        app.clear_pending_theme_queue();
        app.clear_autoplay_recommendations();
        app.has_queue_origin_ = false;
        app.queue_origin_view_ = TabViewMemory{};
        app.queue_origin_selection_ = SidebarSelection{};
        app.radio_active_ = false;
        app.radio_group_queue_ = false;
        app.set_view_all();
        app.recompute_view();
        mw.on_roots_changed();
        mw.layout();
        mw.sync_sidebar();
        const TrackListEmptyState empty = mw.compute_empty_state();
        qc("E.empty_library_state",
           app.row_count() == 0 && empty.title == L"No music folders yet" &&
               app.queue_.size() == 0 && app.queue_header_title() == L"Queue" &&
               !app.has_queue_origin(),
           "rows=" + std::to_string(app.row_count()) + " title=" + to_utf8(empty.title));
        f.paint("E.empty_library_png", L"e_empty_library.png");
        // Empty playback/queue controls do nothing and crash nothing.
        mw.on_key_down(VK_RETURN);
        mw.on_key_down(VK_SPACE);
        app.toggle_play_pause();
        app.next_track();
        app.prev_track();
        app.stop_playback();
        app.clear_queue();
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        const TrayPanelState tp = app.tray_panel_state();
        qc("E.empty_queue_controls_safe",
           app.queue_.size() == 0 && app.queue_.current_index() == -1 &&
               !tp.has_track && tp.title == L"Nothing playing" && !tp.can_play &&
               !tp.can_next && !tp.can_prev && tp.status_label.empty() &&
               app.queue_header_title() == L"Queue" &&
               mw.sidebar_.queue_origin_row() < 0,
           "tray_title=" + to_utf8(tp.title) + " can_play=" + std::to_string(tp.can_play));
        f.paint("E.empty_queue_png", L"e_empty_queue.png");

        // Empty saved playlist view.
        SavedPlaylist empty_pl;
        empty_pl.name = L"Empty Playlist";
        app.saved_playlists_.push_back(empty_pl);
        app.open_saved_playlist(0);
        mw.layout();
        const TrackListEmptyState pe = mw.compute_empty_state();
        app.play_saved_playlist(0);
        qc("E.empty_playlist_view_and_play_noop",
           app.row_count() == 0 && pe.title == L"This playlist is empty" &&
               app.queue_.size() == 0 && app.queue_header_title() == L"Queue",
           "title=" + to_utf8(pe.title) + " queue=" + std::to_string(app.queue_.size()));
        f.paint("E.empty_playlist_png", L"e_empty_playlist.png");
        mw.on_key_down(VK_RETURN);
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        qc("E.empty_playlist_interaction_safe", app.queue_.size() == 0,
           "queue=" + std::to_string(app.queue_.size()));
    }

    // ---- E2: search empty / running / error states (no network) ----------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 1);
        // Empty radio search results.
        const std::wstring q = L"zzz no station";
        app.radio_query_ = q;
        app.radio_search_title_ = q;
        app.radio_search_tracks_.clear();
        app.radio_search_state_.reset();
        app.radio_page_state_.reset();
        app.restore_radio_search();
        mw.layout();
        const TrackListEmptyState re = mw.compute_empty_state();
        qc("E.radio_search_empty_state",
           app.view_mode() == ViewMode::RadioSearch && app.row_count() == 0 &&
               !app.radio_search_running() && re.title == L"No stations found",
           "title=" + to_utf8(re.title) + " rows=" + std::to_string(app.row_count()));
        f.paint("E.radio_search_empty_png", L"e_radio_search_empty.png");
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        mw.on_key_down(VK_RETURN);
        qc("E.radio_search_empty_interaction_safe",
           app.row_count() == 0 && app.queue_.size() == 0,
           "queue=" + std::to_string(app.queue_.size()));
        // Running indicator state (injected, no worker/network).
        auto rstate = std::make_shared<App::RadioPendingSearch>();
        rstate->query = q;
        rstate->done = false;
        app.radio_search_state_ = rstate;
        const TrackListEmptyState rr = mw.compute_empty_state();
        qc("E.radio_search_running_state",
           app.radio_search_running() && rr.title == L"Radio: " + q &&
               rr.hint == L"Loading\u2026" && rr.hide_rows,
           "title=" + to_utf8(rr.title) + " hint=" + to_utf8(rr.hint));
        f.paint("E.radio_search_running_png", L"e_radio_search_running.png");
        app.radio_search_state_.reset();

        // YouTube song search empty + running.
        click_tab(f, 2);
        app.youtube_search_kind_ = YouTubeSearchKind::Songs;
        app.youtube_query_ = L"none";
        app.youtube_search_title_ = L"none";
        app.youtube_search_tracks_.clear();
        app.youtube_search_state_.reset();
        app.youtube_playlist_search_state_.reset();
        app.youtube_page_state_.reset();
        app.restore_youtube_search();
        mw.layout();
        const TrackListEmptyState ye = mw.compute_empty_state();
        qc("E.youtube_songs_empty_state",
           app.view_mode() == ViewMode::YouTubeSearch && app.youtube_search_songs() &&
               app.row_count() == 0 && !app.youtube_search_running() &&
               ye.title == L"No songs found",
           "title=" + to_utf8(ye.title) + " rows=" + std::to_string(app.row_count()));
        f.paint("E.yt_songs_empty_png", L"e_yt_songs_empty.png");
        auto ystate = std::make_shared<App::YouTubePendingSearch>();
        ystate->kind = YouTubeSearchKind::Songs;
        ystate->query = L"none";
        ystate->done = false;
        app.youtube_search_state_ = ystate;
        const TrackListEmptyState yr = mw.compute_empty_state();
        qc("E.youtube_songs_running_state",
           app.youtube_search_running() && yr.title == L"YouTube: none" &&
               yr.hint == L"Loading\u2026" && yr.hide_rows,
           "title=" + to_utf8(yr.title) + " hint=" + to_utf8(yr.hint));
        f.paint("E.yt_songs_running_png", L"e_yt_songs_running.png");
        app.youtube_search_state_.reset();
        // YouTube playlist search empty state.
        app.youtube_search_kind_ = YouTubeSearchKind::Playlists;
        app.youtube_query_ = L"none";
        app.youtube_search_title_ = L"none";
        app.youtube_search_tracks_.clear();
        app.restore_youtube_search();
        mw.layout();
        const TrackListEmptyState ype = mw.compute_empty_state();
        qc("E.youtube_playlists_empty_state",
           app.view_mode() == ViewMode::YouTubeSearch && !app.youtube_search_songs() &&
               app.row_count() == 0 && ype.title == L"No playlists found",
           "title=" + to_utf8(ype.title));
        f.paint("E.yt_playlists_empty_png", L"e_yt_playlists_empty.png");
        // Search error status reaches transport state, no crash.
        app.report_status_error(L"YouTube: offline (fake)");
        const TransportState st = app.transport_state();
        qc("E.search_error_status_visible",
           st.error == L"YouTube: offline (fake)", "error=" + to_utf8(st.error));
        mw.on_mouse_dblclk(rect_center(mw.track_list_.rows_content_rect()));
        mw.on_key_down(VK_RETURN);
        qc("E.search_empty_interaction_safe", app.queue_.size() == 0,
           "queue=" + std::to_string(app.queue_.size()));

        // Search error state in main: message + Retry action (clicking the
        // action calls retry_current_view; no network needed to verify UI).
        app.youtube_query_ = L"offline query";
        app.youtube_search_title_.clear();
        app.youtube_search_tracks_.clear();
        app.youtube_search_state_.reset();
        app.youtube_playlist_search_state_.reset();
        app.youtube_search_error_ = L"YouTube: offline (fake)";
        app.recompute_view();
        mw.layout();
        const TrackListEmptyState er = mw.compute_empty_state();
        mw.hover_id_ = MainWindow::ID_NONE;
        const POINT act{ (mw.rc_empty_action_.left + mw.rc_empty_action_.right) / 2,
                         (mw.rc_empty_action_.top + mw.rc_empty_action_.bottom) / 2 };
        qc("E.search_error_message_and_retry",
           er.title == L"YouTube: offline (fake)" && er.hide_rows &&
               mw.show_empty_action() &&
               mw.control_at(act) == MainWindow::ID_EMPTY_ACTION,
           "title=" + to_utf8(er.title) + " action=" +
               std::to_string(mw.control_at(act)));
        f.paint("E.search_error_retry_png", L"e_search_error_retry.png");
        app.youtube_search_error_.clear();

        // Stale response from an older row/search is discarded and never
        // starts playback or overwrites the newer view.
        app.radio_query_ = L"new query";
        app.radio_search_title_.clear();
        app.radio_search_tracks_.clear();
        app.radio_search_error_.clear();
        app.restore_radio_search();
        auto stale = std::make_shared<App::RadioPendingSearch>();
        stale->query = L"old query";
        stale->ok = true;
        stale->done = true;
        stale->results.push_back(yt_track(kYtS1, L"Old Station", L"Old", 120.0));
        app.radio_search_state_ = stale;
        app.pending_search_action_ = App::PendingSearchAction::Play;
        app.pending_search_source_ = 2;
        app.pending_search_query_ = L"old query";
        const auto q_before_stale = f.queue_paths();
        app.drain_radio_search();
        qc("E.stale_search_response_discarded",
           app.view_mode() == ViewMode::RadioSearch && app.radio_query() == L"new query" &&
               app.radio_search_tracks_.empty() && f.queue_paths() == q_before_stale &&
               app.pending_search_action_ == App::PendingSearchAction::None,
           "query=" + to_utf8(app.radio_query()) + " rows=" +
               std::to_string(app.row_count()) + " pending=" +
               std::to_string(static_cast<int>(app.pending_search_action_)));

        // Playing something explicit from main or the queue cancels any
        // pending sidebar search/preview playback.
        {
            const Track main_track = yt_track(kYtS3, L"Main Pick", L"Artist", 123.0);
            app.play_tracks(std::vector<Track>{ main_track }, 0);
            app.pending_search_action_ = App::PendingSearchAction::Play;
            app.pending_search_source_ = 0;
            app.pending_search_query_ = L"pending";
            app.pending_search_generation_ = app.user_play_generation_;
            auto imp = std::make_shared<App::YouTubePendingImport>();
            imp->id = L"PLpending";
            imp->url = L"https://www.youtube.com/playlist?list=PLpending";
            imp->save = false;
            imp->autoplay = false;
            app.youtube_imports_ = { imp };
            app.youtube_pending_play_ = true;
            app.youtube_pending_play_url_ = imp->url;
            app.youtube_pending_generation_ = app.user_play_generation_;
            app.play_tracks(std::vector<Track>{ main_track }, 0);
            const bool main_ok =
                app.pending_search_action_ == App::PendingSearchAction::None &&
                !app.youtube_pending_play_ && app.youtube_imports_.empty() &&
                app.queue_.size() == 1 && app.queue_.current() &&
                app.queue_.current()->path == main_track.path;
            app.pending_search_action_ = App::PendingSearchAction::Play;
            app.pending_search_query_ = L"pending";
            app.pending_search_generation_ = app.user_play_generation_;
            app.play_queue_row(0);
            const bool queue_ok =
                app.pending_search_action_ == App::PendingSearchAction::None &&
                app.pending_search_query_.empty();
            qc("E.explicit_playback_cancels_pending_sidebar_play",
               main_ok && queue_ok,
               "main=" + std::to_string(main_ok) + " queue=" + std::to_string(queue_ok));
        }
    }

    // ---- E3: very long texts ---------------------------------------------
    {
        Fixture f(true);
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(kLongPlaylistName);
        const POINT rp = find_sidebar(mw, [&](const SidebarHit& h) {
            return h.kind == SidebarHit::Playlist &&
                   static_cast<int>(h.playlist) == road;
        });
        const bool open = rp.x >= 0;
        if (open)
            qa_click(mw, rp, false, false);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 312.0);
        int long_row = -1;
        for (size_t i = 0; i < app.row_count(); ++i) {
            const Track* t = app.visible_track(static_cast<int>(i));
            if (t && t->title == f.lib[1].title)
                long_row = static_cast<int>(i);
        }
        if (open && long_row >= 0)
            qa_dblclick(mw, row_point(mw, long_row));
        const Track& cur = f.lib[1];
        const TransportState st = app.transport_state();
        const TrayPanelState tp = app.tray_panel_state();
        qc("E.long_texts_state_preserved",
           open && long_row >= 0 && app.queue_.size() == 3 &&
               app.queue_.current_index() == long_row &&
               app.queue_header_title() == std::wstring(L"Queue \u00B7 ") + kLongPlaylistName &&
               st.now_title == cur.title &&
               tp.title == cur.title && tp.artist == cur.artist &&
               tp.origin_text == std::wstring(L"From: ") + kLongPlaylistName,
           "row=" + std::to_string(long_row) + " cur=" +
               std::to_string(app.queue_.current_index()) + " title_len=" +
               std::to_string(st.now_title.size()) + " origin_len=" +
               std::to_string(app.queue_header_title().size()));
        f.paint("E.long_library_playing_png", L"e_long_library_playing.png");
        app.set_player_mode(true);
        mw.layout();
        qc("E.long_player_layout",
           app.player_mode() && mw.rc_now_playing_.right > mw.rc_now_playing_.left,
           "player=" + std::to_string(app.player_mode()));
        f.paint("E.long_player_png", L"e_long_player.png");
        app.set_player_mode(false);
        mw.layout();
        // Track row menu "Add to Playlist" submenu lists the full long name.
        app.set_view_all();
        mw.layout();
        qa_rclick(mw, row_point(mw, 0));
        const std::string dm = describe_menu(g_menu);
        qc("E.long_text_playlist_menu",
           dm.find(to_utf8(kLongPlaylistName)) != std::string::npos &&
               menu_no_grey(g_menu),
           "menu_has_long=" +
               std::to_string(dm.find(to_utf8(kLongPlaylistName)) != std::string::npos));
        // Long YouTube playlist title in header while viewed.
        click_tab(f, 2);
        const int synth = f.yt_index(L"PLsaved0001");
        app.open_youtube_playlist(synth);
        mw.layout();
        qc("E.long_youtube_playlist_title",
           app.view_title() == app.youtube_playlists()[static_cast<size_t>(synth)].title &&
               app.view_title().size() > 40,
           "len=" + std::to_string(app.view_title().size()));
        f.paint("E.long_youtube_png", L"e_long_youtube.png");
        // Long radio station name in Liked Radios view.
        app.open_user_radios();
        mw.layout();
        size_t long_radio_len = 0;
        for (size_t i = 0; i < app.row_count(); ++i) {
            const Track* t = app.visible_track(static_cast<int>(i));
            if (t && t->title.size() > long_radio_len)
                long_radio_len = t->title.size();
        }
        qc("E.long_radio_station_name",
           app.row_count() == 2 && long_radio_len > 40,
           "len=" + std::to_string(long_radio_len));
        f.paint("E.long_radio_png", L"e_long_radio.png");
    }

    // ---- E4: skip-after-error (deleted/missing current file) -------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.queue_.set_items({ f.lib[0], f.lib[1], f.lib[2] }, 0);
        app.update_current_row();
        mw.on_queue_changed();
        app.error_skip_streak_ = 0;
        app.skip_after_error(L"File not found (deleted while playing)");
        const TransportState st = app.transport_state();
        std::printf("QA_NOTE E skip_after_error advances to the next row; the "
                    "error text set before play_current(true) is cleared by "
                    "play_current (status_error='%s')\n",
                    to_utf8(st.error).c_str());
        qc("E.skip_after_error_advances_next",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
               app.error_skip_streak_ == 1 && app.status_note_.empty(),
           "cur=" + std::to_string(app.queue_.current_index()) + " streak=" +
               std::to_string(app.error_skip_streak_) + " status_error=" +
               to_utf8(app.status_error_));
        // All tracks failing: queue-length guard stops instead of looping.
        app.queue_.set_items({ f.lib[0], f.lib[1] }, 0);
        app.error_skip_streak_ = 0;
        app.skip_after_error(L"err");
        const int after_first = app.queue_.current_index();
        app.skip_after_error(L"err");
        qc("E.skip_after_error_all_failing_stops",
           after_first == 1 && app.queue_.current_index() == 1 &&
               app.error_skip_streak_ == 0 && app.queue_.size() == 2 &&
               app.status_error_ == L"err",
           "after_first=" + std::to_string(after_first) + " cur=" +
               std::to_string(app.queue_.current_index()) + " streak=" +
               std::to_string(app.error_skip_streak_));
        // Single-row queue.
        app.queue_.set_items({ f.lib[0] }, 0);
        app.error_skip_streak_ = 0;
        app.skip_after_error(L"only");
        qc("E.skip_after_error_single_row",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.error_skip_streak_ == 0 && app.status_error_ == L"only",
           "cur=" + std::to_string(app.queue_.current_index()));
    }

    // ---- E5: empty queue, end of queue, stop, clear, stale origin --------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1)); // queue 3 current 1
        mw.layout();
        // Clear button empties the queue AND ends its origin.
        const RECT cr = mw.playlist_.clear_rect();
        const POINT cp = rect_center(cr);
        const bool clear_geom = cr.right > cr.left &&
                                mw.control_at(cp) ==
                                    static_cast<int>(MainWindow::ID_CLEAR_PLAYLIST);
        if (clear_geom)
            qa_click(mw, cp, false, false);
        qc("E.clear_queue_resets_origin",
           clear_geom && app.queue_.size() == 0 && !app.has_queue_origin() &&
               app.queue_header_title() == L"Queue" &&
               mw.sidebar_.queue_origin_row() < 0 &&
               mw.playlist_.queue_title_ == L"Queue",
           "geom=" + std::to_string(clear_geom) + " queue=" +
               std::to_string(app.queue_.size()) + " origin=" +
               to_utf8(app.queue_header_title()) + " has_origin=" +
               std::to_string(app.has_queue_origin()));
        // Add to Queue into the empty queue must not resurrect the old origin.
        app.add_to_queue_tracks({ f.lib[0] });
        mw.layout();
        mw.sync_sidebar();
        qc("E.add_to_queue_after_clear_no_stale_origin",
           app.queue_.size() == 1 && app.queue_header_title() == L"Queue" &&
               mw.sidebar_.queue_origin_row() < 0 && !app.has_queue_origin(),
           "queue=" + std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));
        // End of queue: next on the last row stops cleanly, keeps the queue.
        app.queue_.set_items({ f.lib[0], f.lib[1] }, 1);
        app.update_current_row();
        app.settings_.autoplay_youtube = false;
        app.next_track();
        qc("E.end_of_queue_next_stops",
           app.queue_.size() == 2 && app.queue_.current_index() == 1 &&
               !app.radio_active() && app.status_error_.empty(),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Prev always walks to the previous track in playback order, even
        // when the current track is past 3 seconds (never seek-to-start).
        app.error_skip_streak_ = 0;
        app.prev_track();
        qc("E.prev_track_moves_previous", app.queue_.current_index() == 0,
           "cur=" + std::to_string(app.queue_.current_index()));
        app.queue_.set_current(1);
        f.set_player_state(PlayerState::Playing, 5.0, 100.0);
        // Player worker threads already exited on quit_; allow the in-memory
        // play path only for this call (no worker consumes it).
        {
            std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
            app.player_.impl_->quit_ = false;
        }
        app.prev_track();
        {
            std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
            app.player_.impl_->quit_ = true;
        }
        qc("E.prev_track_goes_previous_after_3s", app.queue_.current_index() == 0,
           "cur=" + std::to_string(app.queue_.current_index()));
        // toggle_play_pause paused/resume toggles player state.
        f.set_player_state(PlayerState::Playing, 10.0, 100.0);
        app.toggle_play_pause();
        const bool paused = app.player_state() == PlayerState::Paused;
        app.toggle_play_pause();
        const bool resumed = app.player_state() == PlayerState::Playing;
        qc("E.toggle_play_pause_pause_resume", paused && resumed,
           "paused=" + std::to_string(paused) + " resumed=" + std::to_string(resumed));
        // Radio single-station Stop clears the queue and origin.
        click_tab(f, 1);
        f.setup_radio_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 0.0);
        qa_dblclick(mw, row_point(mw, 0));
        const bool radio_playing = app.radio_active() && app.queue_.size() == 1 &&
                                   app.has_queue_origin();
        app.stop_playback();
        qc("E.radio_stop_clears_queue_and_origin",
           radio_playing && !app.radio_active() && app.queue_.size() == 0 &&
               !app.has_queue_origin() && app.queue_header_title() == L"Queue",
           "playing=" + std::to_string(radio_playing) + " queue=" +
               std::to_string(app.queue_.size()) + " header=" +
               to_utf8(app.queue_header_title()));
    }

    // ---- Main-list trailing "Recommended for you" section ----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.settings_.autoplay_youtube = true;
        const Track r1 = yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix");
        const Track r2 = yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix");
        app.recommended_ = { r1, r2 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        app.open_saved_playlist(0); // Liked Songs
        mw.layout();
        const size_t base = app.row_count();
        const RECT sw = mw.track_list_.autoplay_switch_rect();
        const RECT hr = mw.track_list_.autoplay_header_rect();
        const POINT sw_pt = rect_center(sw);
        const POINT hdr_pt{ hr.left + 8, (hr.top + hr.bottom) / 2 };
        const bool liked_hits =
            mw.track_list_.hit_test(sw_pt, base).kind == TrackListHit::AutoplayToggle &&
            mw.track_list_.hit_test(hdr_pt, base).kind == TrackListHit::AutoplayHeader &&
            mw.track_list_.hit_test(rect_center(mw.track_list_.autoplay_row_rect(1)), base).kind ==
                TrackListHit::AutoplayRow &&
            mw.track_list_.shown_autoplay_rows() == 2 &&
            mw.track_list_.hit_test(rect_center(mw.track_list_.autoplay_row_rect(1)), base).row == 1;
        app.open_saved_playlist(1); // Road Trip 2025 (saved playlist)
        mw.layout();
        const bool shown_playlist =
            mw.track_list_.autoplay_header_rect().right >
                mw.track_list_.autoplay_header_rect().left &&
            mw.track_list_.shown_autoplay_rows() == 2;
        f.setup_youtube_song_search(); // search view: no trailing section
        mw.layout();
        const bool hidden_search = mw.track_list_.autoplay_header_rect().right <=
                                       mw.track_list_.autoplay_header_rect().left &&
                                   mw.track_list_.shown_autoplay_rows() == 0;
        qc("E.main_list_autoplay_collection_views",
           liked_hits && shown_playlist && hidden_search,
           "liked=" + std::to_string(liked_hits) + " playlist=" +
               std::to_string(shown_playlist) + " hidden_search=" +
               std::to_string(hidden_search));
        app.open_saved_playlist(0);
        mw.layout();
        qa_click(mw, sw_pt, false, false);
        const bool toggled_off = !app.settings_.autoplay_youtube && app.autoplay_size() == 0 &&
                                 mw.track_list_.shown_autoplay_rows() == 0 &&
                                 mw.track_list_.autoplay_header_rect().right >
                                     mw.track_list_.autoplay_header_rect().left;
        app.settings_.autoplay_youtube = true;
        app.recommended_ = { r1, r2 };
        ++app.recommended_revision_;
        mw.on_queue_changed();
        const bool toggle_restored = app.autoplay_size() == 2 &&
                                     mw.track_list_.shown_autoplay_rows() == 2;
        qc("E.main_list_autoplay_toggle", toggled_off && toggle_restored,
           "off=" + std::to_string(toggled_off) + " restored=" + std::to_string(toggle_restored));
        qa_click(mw, hdr_pt, false, false);
        const bool collapsed_ok = app.autoplay_collapsed() &&
                                  mw.track_list_.shown_autoplay_rows() == 0 &&
                                  mw.track_list_.autoplay_header_rect().right >
                                      mw.track_list_.autoplay_header_rect().left;
        qa_click(mw, hdr_pt, false, false);
        const bool expanded_ok = !app.autoplay_collapsed() &&
                                 mw.track_list_.shown_autoplay_rows() == 2;
        qc("E.main_list_autoplay_header_collapse", collapsed_ok && expanded_ok,
           "collapsed=" + std::to_string(collapsed_ok) + " expanded=" + std::to_string(expanded_ok));
        qc("E.menu_filter_helper",
           themed_menu_filter_matches(L"Synth Mix 2025", L"synth mix") &&
               !themed_menu_filter_matches(L"Synth Mix 2025", L"jazz") &&
               themed_menu_filter_matches(L"Liked Songs", L""),
           "folded substring match");

        // Flow: search a song -> play -> + likes only -> picker lists only
        // Liked + user playlists -> Done adds to a user playlist -> New
        // playlist from the picker creates it and adds the track (YouTube and
        // local), leaving the curated defaults untouched.
        f.setup_youtube_song_search();
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 150.0);
        qa_dblclick(mw, row_point(mw, 0));
        const Track song = yt_track(kYtS1, L"Search Song One", L"Search Chan", 150.0);
        const bool playing = app.queue_.size() == 1 && app.queue_.current() &&
                             app.queue_.current()->path == song.path;
        mw.layout();
        const POINT like_pt = rect_center(mw.track_list_.like_button_rect(0));
        const bool like_click =
            mw.track_list_.like_button_row_at(like_pt, app.row_count()) == 0;
        if (like_click)
            qa_click(mw, like_pt, false, false);
        int yt_liked = -1, yt_local = -1, yt_fav = -1;
        for (size_t i = 0; i < app.youtube_playlists().size(); ++i) {
            const std::wstring& id = app.youtube_playlists()[i].id;
            if (id == kYouTubeLikedPlaylistId)
                yt_liked = static_cast<int>(i);
            else if (id == L"local_qa1")
                yt_local = static_cast<int>(i);
            else if (id == L"local_mtv2000")
                yt_fav = static_cast<int>(i);
        }
        auto yt_has = [&](int idx, const wchar_t* vid) {
            if (idx < 0)
                return false;
            for (const YouTubeEntry& e : app.youtube_playlists()[static_cast<size_t>(idx)].entries)
                if (e.id == vid)
                    return true;
            return false;
        };
        const bool liked_only = playing && like_click && yt_has(yt_liked, kYtS1);
        const PlaylistChoiceData data = app.playlist_choice_data(song);
        bool has_fav = false, has_local = false, has_liked = false;
        int local_entry = -1, liked_entry = -1;
        for (const PlaylistChoiceEntry& e : data.entries) {
            if (e.name == L"MTV 2000 Hits")
                has_fav = true;
            if (e.name == L"My Local List") {
                has_local = true;
                local_entry = e.id;
            }
            if (e.liked) {
                has_liked = true;
                liked_entry = e.id;
            }
        }
        const bool filtered = data.source == PlaylistChoiceSource::YouTube &&
                              data.entries.size() == 3 && has_local && has_liked && !has_fav;
        const size_t fav_before =
            yt_fav >= 0 ? app.youtube_playlists()[static_cast<size_t>(yt_fav)].entries.size() : 0;
        mw.apply_playlist_picker_result(song, true, false, { liked_entry, local_entry });
        const bool added_to_user =
            yt_has(yt_local, kYtS1) && yt_has(yt_liked, kYtS1) &&
            (yt_fav < 0 ||
             app.youtube_playlists()[static_cast<size_t>(yt_fav)].entries.size() == fav_before);
        set_prompt_text_test_hook(&prompt_text_test_hook);
        g_prompt_accept = true;
        g_prompt_title.clear();
        g_prompt_result = L"Road Run";
        mw.apply_playlist_picker_result(song, true, true, {});
        int created_yt = -1;
        for (size_t i = 0; i < app.youtube_playlists().size(); ++i) {
            if (app.youtube_playlists()[i].title == L"Road Run")
                created_yt = static_cast<int>(i);
        }
        const bool created_ok = created_yt >= 0 && yt_has(created_yt, kYtS1) &&
                                g_prompt_title == L"New YouTube Playlist";
        const Track local_song = f.lib[0];
        g_prompt_title.clear();
        g_prompt_result = L"Local Road";
        mw.apply_playlist_picker_result(local_song, false, true, {});
        const int created_local = f.playlist_index(L"Local Road");
        bool local_has = false;
        if (created_local >= 0) {
            for (const Track& t : app.saved_playlists()[static_cast<size_t>(created_local)].tracks)
                if (t.path == local_song.path)
                    local_has = true;
        }
        const bool created_local_ok =
            created_local >= 0 && local_has && g_prompt_title == L"New Playlist";
        set_prompt_text_test_hook(nullptr);
        g_prompt_accept = false;
        const PlaylistChoiceData ldata = app.playlist_choice_data(local_song);
        const bool local_liked_first = !ldata.entries.empty() && ldata.entries.front().liked;
        const bool local_filtered = ldata.source == PlaylistChoiceSource::Local &&
                                    local_liked_first && ldata.entries.size() >= 2;
        qc("E.flow_play_plus_likes_then_picker_adds_creates",
           playing && liked_only && filtered && added_to_user && created_ok &&
               created_local_ok && local_filtered,
           "playing=" + std::to_string(playing) + " liked=" + std::to_string(liked_only) +
               " filtered=" + std::to_string(filtered) + " add=" +
               std::to_string(added_to_user) + " new_yt=" + std::to_string(created_ok) +
               " new_local=" + std::to_string(created_local_ok) + " local=" +
               std::to_string(local_filtered));
    }

    // ---- E5b: no cross-tab jumps on destructive/global actions ------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        // Removing the YouTube playlist being viewed stays in YouTube and
        // lands on Liked Songs (never jumps to the Local tab); a playing
        // origin playlist removal clears the queue origin/header.
        app.open_youtube_playlist(2); // local_qa1 user playlist
        mw.layout();
        f.set_player_state(PlayerState::Playing, 0.0, 100.0);
        qa_dblclick(mw, row_point(mw, 0));
        const bool played_from_yt = app.queue_.size() > 0 && app.has_queue_origin();
        app.remove_youtube_playlists({ 2 });
        mw.layout();
        const bool stayed_yt =
            app.view_mode() == ViewMode::YouTubePlaylist && !app.youtube_preview_active() &&
            app.active_youtube_playlist() >= 0 &&
            app.youtube_playlists()[static_cast<size_t>(app.active_youtube_playlist())].id ==
                kYouTubeLikedPlaylistId &&
            mw.sidebar_.tab() == SidebarTab::YouTube;
        const bool header_cleared = !app.has_queue_origin() && app.queue_header_title() == L"Queue" &&
                                    app.queue_.size() > 0;
        qc("E.delete_viewed_yt_playlist_stays_youtube",
           played_from_yt && stayed_yt && header_cleared,
           "played=" + std::to_string(played_from_yt) + " stayed=" + std::to_string(stayed_yt) +
               " header=" + to_utf8(app.queue_header_title()));

        // Remembered tab views resolve playlists by identity, not stale index:
        // deleting another playlist before it must still reopen the right one,
        // and deleting the remembered playlist must drop it (no wrong target).
        Fixture g;
        App& ga = g.app;
        MainWindow& gw = g.mw;
        ga.open_youtube_playlist(2); // local_qa1
        gw.layout();
        ga.set_view_all(); // leave YouTube -> remembers local_qa1
        ga.remove_youtube_playlists({ 1 }); // remove synth before it (shifts indexes)
        const bool restored_right = ga.restore_tab_view(2) &&
                                    ga.view_mode() == ViewMode::YouTubePlaylist &&
                                    !ga.youtube_preview_active() &&
                                    ga.active_youtube_playlist() >= 0 &&
                                    ga.youtube_playlists()[static_cast<size_t>(
                                        ga.active_youtube_playlist())].id == L"local_qa1";
        // Delete the remembered playlist itself: the stale tab memory must be
        // dropped instead of resolving to another playlist.
        int qa_slot = -1;
        for (size_t i = 0; i < ga.youtube_playlists().size(); ++i)
            if (ga.youtube_playlists()[i].id == L"local_qa1") qa_slot = static_cast<int>(i);
        gw.layout();
        ga.remove_youtube_playlists({ qa_slot });
        const bool stale_dropped = !ga.restore_tab_view(2);

        // Local parity: deleting the viewed local playlist stays in Local
        // (All Tracks); local/YouTube renames validate empty and duplicates.
        Fixture h;
        App& ha = h.app;
        MainWindow& hw = h.mw;
        ha.open_saved_playlist(1); // Road Trip 2025
        hw.layout();
        ha.delete_saved_playlists({ 1 });
        hw.layout();
        const bool local_stayed = ha.view_mode() == ViewMode::AllTracks &&
                                  !ha.youtube_view_active() && !ha.radio_view_active() &&
                                  hw.sidebar_.tab() == SidebarTab::Local;
        const bool dup_local_blocked = !ha.rename_saved_playlist(1, L"Temp Mix");
        ha.open_youtube_playlist(2); // local_qa1
        hw.layout();
        const bool dup_yt_blocked = !ha.rename_youtube_playlist(2, L"Synth Mix 2025") &&
                                    !ha.youtube_playlist_rename_error(2, L"   ").empty() &&
                                    !ha.youtube_playlist_rename_error(2, L"synth mix 2025").empty();
        const bool yt_renamed = ha.rename_youtube_playlist(2, L"My Renamed") &&
                                ha.view_title() == L"My Renamed";
        // Add Folder / rescan must not reset scroll/selection in Radio or
        // YouTube views (Local views refresh as before).
        Fixture s;
        App& sa = s.app;
        MainWindow& sw = s.mw;
        s.setup_youtube_song_search();
        for (int i = 0; i < 15; ++i) {
            YouTubeEntry extra;
            extra.id = L"qaScroll" + std::to_wstring(i);
            extra.title = L"Scroll Song " + std::to_wstring(i);
            extra.channel = L"Chan";
            extra.duration_sec = 100.0;
            sa.youtube_search_tracks_.push_back(youtube_entry_to_track(extra, L"q"));
        }
        sa.recompute_view();
        sw.layout();
        sw.track_list_.set_scroll_row(5, sa.row_count());
        const int scroll_before = sw.track_list_.scroll_row();
        sw.on_roots_changed();
        const bool yt_scroll_kept = scroll_before == 5 && sw.track_list_.scroll_row() == 5 &&
                                    sa.view_mode() == ViewMode::YouTubeSearch;
        qc("E.tab_memory_identity_and_no_jumps",
           restored_right && stale_dropped && local_stayed && dup_local_blocked &&
               dup_yt_blocked && yt_renamed && yt_scroll_kept,
           "restored=" + std::to_string(restored_right) +
               " stale=" + std::to_string(stale_dropped) +
               " local=" + std::to_string(local_stayed) +
               " dupL=" + std::to_string(dup_local_blocked) +
               " dupY=" + std::to_string(dup_yt_blocked) +
               " ren=" + std::to_string(yt_renamed) +
               " scroll=" + std::to_string(yt_scroll_kept) +
               " title=" + to_utf8(ha.view_title()));

        // Standard dialog/popup button order (Cancel/negative left, action
        // right) and clicking the already-active sidebar tab never restores
        // an older remembered view or resets scroll.
        const dialogui::ButtonLayout dlg =
            dialogui::layout_buttons(0, 400, 100, 96, L"Done", true);
        const bool cancel_left = dlg.has_cancel && dlg.cancel.left < dlg.action.left &&
                                 dlg.cancel.right <= dlg.action.left &&
                                 dlg.cancel.bottom <= dlg.action.bottom;
        Fixture t;
        App& ta = t.app;
        MainWindow& tw = t.mw;
        t.setup_youtube_song_search();
        for (int i = 0; i < 15; ++i) {
            YouTubeEntry extra;
            extra.id = L"qaTab" + std::to_wstring(i);
            extra.title = L"Tab Song " + std::to_wstring(i);
            extra.channel = L"Chan";
            extra.duration_sec = 100.0;
            ta.youtube_search_tracks_.push_back(youtube_entry_to_track(extra, L"q"));
        }
        ta.recompute_view();
        tw.layout();
        tw.track_list_.set_scroll_row(4, ta.row_count());
        const bool tab_click = click_tab(t, 2);
        const bool active_tab_no_jump =
            tab_click && ta.view_mode() == ViewMode::YouTubeSearch &&
            ta.youtube_query() == L"synthwave" && tw.track_list_.scroll_row() == 4;
        qc("E.dialog_order_and_active_tab_click",
           cancel_left && active_tab_no_jump,
           "cancel_left=" + std::to_string(cancel_left) + " click=" + std::to_string(tab_click) +
               " mode=" + std::to_string(static_cast<int>(ta.view_mode())) +
               " scroll=" + std::to_string(tw.track_list_.scroll_row()));
    }

    // ---- E5c: play with empty queue + Delete removes playlist rows --------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.queue_.clear();
        app.update_current_row();
        mw.layout();
        const std::wstring first_path =
            app.row_count() > 0 && app.visible_track(0) ? app.visible_track(0)->path : L"";
        app.toggle_play_pause();
        const bool played_first = app.queue_.size() > 0 && app.queue_.current() &&
                                  app.queue_.current()->path == first_path;
        app.open_saved_playlist(1); // Road Trip 2025 (3 tracks)
        mw.layout();
        qa_click(mw, row_point(mw, 0), false, false);
        const size_t before = app.saved_playlists()[1].tracks.size();
        mw.on_key_down(VK_DELETE);
        mw.layout();
        const bool removed_row = app.saved_playlists()[1].tracks.size() == before - 1 &&
                                 app.view_mode() == ViewMode::SavedPlaylist &&
                                 app.active_saved_playlist() == 1;
        qc("E.play_empty_queue_and_delete_removes_rows", played_first && removed_row,
           "played=" + std::to_string(played_first) + " removed=" +
               std::to_string(removed_row) + " before=" + std::to_string(before) +
               " tracks=" + std::to_string(app.saved_playlists()[1].tracks.size()));
    }

    // ---- E6: autoplay section semantics -----------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.settings_.autoplay_youtube = true;
        const Track y1 = yt_track(kYtB1, L"Neon Synth One", L"Synth Wave", 180.0,
                                  L"Synth Mix 2025");
        const Track y2 = yt_track(kYtB2, L"Neon Synth Two", L"Synth Wave", 200.0,
                                  L"Synth Mix 2025");
        const Track r1 = yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix");
        const Track r2 = yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix");
        const Track r3 = yt_track(kYtR3, L"Rec Three", L"Rec Chan", 170.0, L"Mix");
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.recommended_ = { r1, r2 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        f.set_player_state(PlayerState::Playing, 0.0, 180.0);
        mw.on_queue_changed();
        mw.on_playback_changed();
        mw.layout();
        const TransportState st = app.transport_state();
        const bool order_user_only = app.queue_.order().size() == 2;
        qc("E.autoplay_separate_from_user_queue",
           app.queue_.size() == 2 && app.queue_.order().size() == 2 &&
               order_user_only && app.autoplay_size() == 2 &&
               app.autoplay_track(0) && app.autoplay_track(0)->path == r1.path &&
               app.autoplay_seed_title() == L"Neon Synth One" &&
               st.up_next == std::wstring(L"\u221E Next: Rec One \u203A"),
           "queue=" + std::to_string(app.queue_.size()) + " autoplay=" +
               std::to_string(app.autoplay_size()) + " up_next=" + to_utf8(st.up_next));
        // Sidebar displays the autoplay section below my queue (own header).
        int auto_headers = 0;
        int auto_rows = 0;
        bool seed_label_ok = false;
        for (const auto& dr : mw.playlist_.display_rows_) {
            if (dr.autoplay_header) {
                ++auto_headers;
                seed_label_ok = dr.label == L"Neon Synth One";
            }
            if (!dr.header && dr.autoplay_index >= 0)
                ++auto_rows;
        }
        qc("E.autoplay_section_rows_and_header",
           auto_headers == 1 && auto_rows == 2 && seed_label_ok &&
               app.queue_.size() == 2,
           "headers=" + std::to_string(auto_headers) + " rows=" +
               std::to_string(auto_rows));
        f.paint("E.autoplay_section_png", L"e_autoplay_section.png");
        // Header click collapses to header-only; persisted, switch still works,
        // and clicking again expands the recommendation rows back.
        const POINT hdr_pt = find_playlist_point(app, mw, PlaylistHit::AutoplayHeader, -1);
        qc("E.autoplay_header_hit", hdr_pt.x >= 0, "hdr_pt=" + std::to_string(hdr_pt.x));
        if (hdr_pt.x >= 0) {
            qa_click(mw, hdr_pt, false, false);
            mw.layout();
            const AppSettings restored = settings_from_ini(settings_to_ini(app.settings_));
            int collapsed_rows = 0;
            int collapsed_headers = 0;
            for (const auto& dr : mw.playlist_.display_rows_) {
                if (dr.autoplay_header)
                    ++collapsed_headers;
                if (!dr.header && dr.autoplay_index >= 0)
                    ++collapsed_rows;
            }
            qc("E.autoplay_collapse_header_only_persisted",
               app.autoplay_collapsed() && app.settings_.autoplay_collapsed &&
                   restored.autoplay_collapsed && collapsed_headers == 1 &&
                   collapsed_rows == 0 && app.autoplay_size() == 2 &&
                   mw.playlist_.selected_autoplay() == -1,
               "collapsed=" + std::to_string(app.autoplay_collapsed()) + " headers=" +
                   std::to_string(collapsed_headers) + " rows=" +
                   std::to_string(collapsed_rows));
            f.paint("E.autoplay_collapsed_png", L"e_autoplay_collapsed.png");
            // Switch in the collapsed header still toggles autoplay off (and
            // does not expand the section).
            const POINT sw_pt = rect_center(mw.playlist_.autoplay_switch_rect());
            const bool sw_hit = mw.playlist_.hit_test(sw_pt, app.queue_count()).kind ==
                                PlaylistHit::AutoplaySwitch;
            qa_click(mw, sw_pt, false, false);
            qc("E.autoplay_collapsed_switch_toggles",
               sw_hit && !app.settings_.autoplay_youtube && app.autoplay_size() == 0 &&
                   app.autoplay_collapsed(),
               "hit=" + std::to_string(sw_hit) + " on=" +
                   std::to_string(app.settings_.autoplay_youtube) + " auto=" +
                   std::to_string(app.autoplay_size()));
            // Restore enabled + recommendations, then click header to expand.
            app.set_autoplay_enabled(true);
            app.recommended_ = { r1, r2 };
            app.autoplay_seed_title_ = L"Neon Synth One";
            ++app.recommended_revision_;
            mw.on_queue_changed();
            f.paint("E.autoplay_collapsed_restored_png", L"e_autoplay_collapsed_restored.png");
            const POINT hdr_pt2 =
                find_playlist_point(app, mw, PlaylistHit::AutoplayHeader, -1);
            if (hdr_pt2.x >= 0)
                qa_click(mw, hdr_pt2, false, false);
            mw.layout();
            int expanded_rows = 0;
            for (const auto& dr : mw.playlist_.display_rows_)
                if (!dr.header && dr.autoplay_index >= 0)
                    ++expanded_rows;
            // Transport single click while collapsed expands + reveals/flashes;
            // transport double click plays the first recommendation directly.
            app.set_autoplay_collapsed(true);
            mw.layout();
            const POINT up_pt = rect_center(mw.transport_.rc_info_);
            mw.on_mouse_down(up_pt);
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_up(up_pt);
            mw.mouse_button_state_ = 0;
            const ULONGLONG deadline = mw.upnext_click_deadline_ms_;
            const bool single_ok = deadline != 0 &&
                                   mw.consume_upnext_pending_click(deadline + 1) &&
                                   mw.autoplay_flash_index_ == 0 &&
                                   !app.autoplay_collapsed() && app.queue_.current() &&
                                   app.queue_.current()->path == y2.path &&
                                   app.autoplay_size() == 2;
            app.set_autoplay_collapsed(true);
            mw.layout();
            qa_dblclick(mw, up_pt);
            const Track* rec_cur = app.current_playback_track();
            qc("E.autoplay_collapsed_transport_controls",
               hdr_pt2.x >= 0 && expanded_rows == 2 && single_ok && rec_cur &&
                   rec_cur->path == r1.path && app.queue_.size() == 2 &&
                   app.autoplay_size() == 2 &&
                   mw.upnext_click_deadline_ms_ == 0,
               "hdr2=" + std::to_string(hdr_pt2.x) + " rows=" +
                   std::to_string(expanded_rows) + " single=" +
                   std::to_string(single_ok) + " cur=" +
                   to_utf8(rec_cur ? rec_cur->path : L""));
            // Restore the shared fixture for the checks that follow.
            app.leave_autoplay_playback();
            app.set_autoplay_collapsed(false);
            app.queue_.set_items({ y1, y2 }, 1);
            app.update_current_row();
            app.recommended_ = { r1, r2 };
            app.autoplay_seed_title_ = L"Neon Synth One";
            ++app.recommended_revision_;
            mw.on_queue_changed();
            mw.on_playback_changed();
            mw.layout();
        }
        {
            const RECT hdr = mw.playlist_.header_rect();
            const RECT title = mw.playlist_.title_rect();
            const RECT sub = mw.playlist_.subtitle_rect();
            qc("E.queue_header_counts_subtitle_second_line",
               sub.left == title.left && sub.top >= (hdr.top + hdr.bottom) / 2 - 1 &&
                   sub.bottom <= hdr.bottom && sub.right <= hdr.right &&
                   hdr.bottom - hdr.top > 40,
               "hdr=" + std::to_string(hdr.top) + ".." + std::to_string(hdr.bottom) +
                   " title=" + std::to_string(title.left) + "," + std::to_string(title.top) +
                   " sub=" + std::to_string(sub.left) + "," + std::to_string(sub.top) + ".." +
                   std::to_string(sub.bottom));
        }
        // Double-click an autoplay row promotes it to my queue and plays it.
        const POINT auto_pt = find_playlist_point(app, mw, PlaylistHit::AutoplayRow, 0);
        qc("E.autoplay_row_hit", auto_pt.x >= 0, "pt=" + std::to_string(auto_pt.x));
        if (auto_pt.x >= 0) {
            mw.on_mouse_dblclk(auto_pt);
            const Track* rec_cur = app.current_playback_track();
            qc("E.autoplay_dblclick_plays_without_promoting",
               app.queue_.size() == 2 && app.autoplay_size() == 2 &&
                   rec_cur && rec_cur->path == r1.path &&
                   app.autoplay_track(0) && app.autoplay_track(0)->path == r1.path,
               "queue=" + std::to_string(app.queue_.size()) + " cur=" +
                   to_utf8(rec_cur ? rec_cur->path : L"") + " auto=" +
                   std::to_string(app.autoplay_size()));
        }
        // Hover Add-to-Queue icon / promote one row into My Queue.
        const int promoted = app.promote_autoplay_row(0);
        qc("E.autoplay_promote_to_queue",
           promoted == 2 && app.queue_.size() == 3 && app.autoplay_size() == 1 &&
               app.queue_.current_index() == 1,
           "promoted=" + std::to_string(promoted) + " queue=" +
               std::to_string(app.queue_.size()) + " auto=" +
               std::to_string(app.autoplay_size()));
        // Discard removes it and records the id for this session.
        app.recommended_ = { r2, r3 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        app.discard_autoplay_row(0);
        qc("E.autoplay_discard_row",
           app.autoplay_size() == 1 && app.autoplay_track(0) &&
               app.autoplay_track(0)->path == r3.path &&
               app.autoplay_discarded_.size() == 1 &&
               app.autoplay_discarded_.front() == kYtR2,
           "auto=" + std::to_string(app.autoplay_size()));
        // OFF drops pending recommendations without interrupting playback.
        app.leave_autoplay_playback();
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.recommended_ = { r2, r3 };
        ++app.recommended_revision_;
        mw.on_queue_changed();
        f.set_player_state(PlayerState::Playing, 20.0, 180.0);
        const auto q_before = f.queue_paths();
        const int cur_before = app.queue_.current_index();
        app.set_autoplay_enabled(false);
        mw.layout();
        int auto_headers_off = 0;
        for (const auto& dr : mw.playlist_.display_rows_)
            if (dr.autoplay_header)
                ++auto_headers_off;
        const POINT off_hdr = find_playlist_point(app, mw, PlaylistHit::AutoplayHeader, -1);
        qc("E.autoplay_off_drops_pending_keeps_playback",
           !app.settings_.autoplay_youtube && app.autoplay_size() == 0 &&
               app.recommended_.empty() && auto_headers_off == 1 &&
               f.queue_paths() == q_before && app.queue_.current_index() == cur_before &&
               player_state_is(app, PlayerState::Playing) &&
               app.transport_state().up_next.empty() &&
               app.youtube_imports_.empty() && app.youtube_downloads_.empty() &&
               app.youtube_streams_.empty(),
           "auto=" + std::to_string(app.autoplay_size()) + " headers=" +
               std::to_string(auto_headers_off) + " state=" +
               std::to_string(static_cast<int>(app.player_state())) +
               " hdr_pt=" + std::to_string(off_hdr.x) + " up=" +
                to_utf8(app.transport_state().up_next) + " q=" +
                std::to_string(app.queue_.size()) + " cur=" +
                std::to_string(app.queue_.current_index()) + " imp=" +
                std::to_string(app.youtube_imports_.size()) + " dl=" +
                std::to_string(app.youtube_downloads_.size()) + " st=" +
                std::to_string(app.youtube_streams_.size()));
        qc("E.autoplay_header_stays_without_recs",
           auto_headers_off == 1 && off_hdr.x >= 0 && app.queue_.size() > 0,
           "headers=" + std::to_string(auto_headers_off) + " hdr_pt=" +
               std::to_string(off_hdr.x));
        // Natural end with autoplay ON and recommendations plays first rec in
        // the recommendation context, leaving My Queue untouched.
        app.settings_.autoplay_youtube = true;
        app.autoplay_failed_for_.clear();
        app.recommended_ = { r1, r2 };
        app.autoplay_seed_title_ = L"Neon Synth Two";
        ++app.recommended_revision_;
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.advance_and_play(true);
        const Track* rec_cur = app.current_playback_track();
        qc("E.autoplay_natural_end_plays_first",
           app.queue_.size() == 2 && app.queue_.current_index() == 1 &&
               rec_cur && rec_cur->path == r1.path && app.autoplay_size() == 2 &&
               app.youtube_imports_.empty(),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               to_utf8(rec_cur ? rec_cur->path : L"") + " auto=" +
               std::to_string(app.autoplay_size()));
        // Natural end with autoplay OFF stops (no fetch).
        app.set_autoplay_enabled(false);
        app.queue_.set_items({ y1, y2 }, 1);
        app.update_current_row();
        app.advance_and_play(true);
        qc("E.autoplay_off_natural_end_stops_no_fetch",
           app.queue_.size() == 2 && app.queue_.current_index() == 1 &&
               app.autoplay_size() == 0 && app.youtube_imports_.empty() &&
               app.status_error_.empty() && app.status_note_.empty(),
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()) + " imports=" +
               std::to_string(app.youtube_imports_.size()));
        // Radio never shows autoplay rows.
        app.radio_active_ = true;
        app.recommended_ = { r1 };
        qc("E.autoplay_hidden_during_radio", app.autoplay_size() == 0,
           "auto=" + std::to_string(app.autoplay_size()));
        app.radio_active_ = false;
    }

    // ---- E8: recommended go-to-song + transport line click ----------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.settings_.autoplay_youtube = true;
        const Track y1 = yt_track(kYtB1, L"Neon Synth One", L"Synth Wave", 180.0,
                                  L"Synth Mix 2025");
        const Track r1 = yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix");
        const Track r2 = yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix");
        const Track r3 = yt_track(kYtR3, L"Rec Three", L"Rec Chan", 170.0, L"Mix");
        const int road = f.playlist_index(L"Road Trip 2025");
        app.open_saved_playlist(road);
        mw.layout();
        f.set_player_state(PlayerState::Playing, 10.0, 199.0);
        app.queue_.set_items({ y1 }, 0);
        app.update_current_row();
        app.capture_queue_origin();
        app.recommended_ = { r1, r2, r3 };
        app.autoplay_seed_title_ = L"Neon Synth One";
        ++app.recommended_revision_;
        app.promote_autoplay_row(0, true); // r1 current; r2/r3 remain pending
        mw.layout();
        qc("E.recommended_transport_line_after_promote",
           app.queue_.current() && app.queue_.current()->path == r1.path &&
               app.autoplay_size() == 2 &&
               app.transport_state().up_next ==
                   std::wstring(L"\u221E Next: Rec Two \u203A"),
           "cur=" + std::to_string(app.queue_.current_index()) + " auto=" +
               std::to_string(app.autoplay_size()) + " up_next=" +
               to_utf8(app.transport_state().up_next));

        // Single click: deferred reveal/flash, does not start playback.
        const POINT up_pt = rect_center(mw.transport_.rc_info_);
        const bool up_hit =
            mw.transport_.hit_test(up_pt, app.transport_state()) == TransportControl::UpNext;
        mw.on_mouse_down(up_pt);
        mw.mouse_button_state_ = MK_LBUTTON;
        mw.on_mouse_up(up_pt);
        mw.mouse_button_state_ = 0;
        const ULONGLONG deadline = mw.upnext_click_deadline_ms_;
        const bool deferred = deadline != 0 && mw.autoplay_flash_index_ == -1 &&
                              app.queue_.current() && app.queue_.current()->path == r1.path;
        const bool consumed =
            mw.consume_upnext_pending_click(deadline + 1) && mw.autoplay_flash_index_ == 0;
        qc("E.upnext_single_click_defers_ping_no_play",
           up_hit && deferred && consumed && mw.upnext_click_deadline_ms_ == 0 &&
               mw.autoplay_flash_index_ == 0 &&
               app.autoplay_size() == 2 && app.queue_.current() &&
               app.queue_.current()->path == r1.path,
           "hit=" + std::to_string(up_hit) + " deadline=" + std::to_string(deadline) +
               " flash=" + std::to_string(mw.autoplay_flash_index_));

        // Double click: plays Rec Two from the recommendation feed without
        // moving it into My Queue; the feed keeps both rows.
        qa_dblclick(mw, up_pt);
        const Track* rec_cur = app.current_playback_track();
        qc("E.upnext_double_click_plays_recommendation_no_flash",
           rec_cur && rec_cur->path == r2.path && app.queue_.size() == 2 &&
               app.autoplay_size() == 2 && app.autoplay_track_at(0) &&
               app.autoplay_track_at(0)->path == r2.path &&
               app.autoplay_track_at(1) && app.autoplay_track_at(1)->path == r3.path &&
               mw.upnext_click_deadline_ms_ == 0 && mw.autoplay_flash_index_ == -1 &&
               mw.autoplay_flash_until_ms_ == 0,
           "cur=" + to_utf8(rec_cur ? rec_cur->path : L"") + " q=" +
               std::to_string(app.queue_.size()) + " auto=" +
               std::to_string(app.autoplay_size()) + " flash=" +
               std::to_string(mw.autoplay_flash_index_));

        // Go to song on the playing recommendation opens the main-pane
        // recommended view with the full feed and current row highlighted.
        const bool went = mw.go_to_playing_origin();
        mw.layout();
        const Track* after_go = app.current_playback_track();
        qc("E.go_to_song_recommended_opens_main_view",
           went && app.view_mode() == ViewMode::Recommended && app.row_count() == 2 &&
               app.visible_track(0) && app.visible_track(0)->path == r2.path &&
               app.visible_track(1) && app.visible_track(1)->path == r3.path &&
               mw.track_list_.selected_rows() == std::vector<int>{ 0 } &&
               after_go && after_go->path == r2.path &&
               mw.sidebar_.tab() == SidebarTab::YouTube && app.youtube_view_active() &&
               app.breadcrumb_segments() == std::vector<std::wstring>{ L"Recommended for you" },
           "went=" + std::to_string(went) + " mode=" +
               std::to_string(static_cast<int>(app.view_mode())) + " rows=" +
               std::to_string(app.row_count()) + " tab=" +
               std::to_string(static_cast<int>(mw.sidebar_.tab())));
        f.paint("E.recommended_main_view_png", L"e_recommended_main_view.png");

        // Double-click the following recommendation in that view plays it in
        // place; it does not disappear from the feed.
        const POINT rec_pt = row_point(mw, 1);
        qa_dblclick(mw, rec_pt);
        mw.layout();
        const Track* next_rec = app.current_playback_track();
        qc("E.recommended_view_plays_next_recommendation",
           next_rec && next_rec->path == r3.path &&
               app.autoplay_size() == 2 && app.view_mode() == ViewMode::Recommended &&
               app.row_count() == 2 && app.visible_track(0) &&
               app.visible_track(0)->path == r2.path && app.visible_track(1) &&
               app.visible_track(1)->path == r3.path,
           "cur=" + to_utf8(next_rec ? next_rec->path : L"") + " rows=" +
               std::to_string(app.row_count()) + " auto=" +
               std::to_string(app.autoplay_size()));

        // Unified next resolver: single loose YouTube song, loading text, and
        // recommendations arriving while paused update the same line.
        {
            Fixture g;
            App& ga = g.app;
            ga.settings_.autoplay_youtube = true;
            const Track lone = yt_track(kYtB1, L"Lone Song", L"Artist", 180.0);
            ga.queue_.set_shuffle(false);
            ga.queue_.set_repeat(RepeatMode::Off);
            ga.queue_.set_items({ lone }, 0);
            ga.recommended_.clear();
            ga.autoplay_failed_for_.clear();
            ga.autoplay_pending_for_.clear();
            g.set_player_state(PlayerState::Paused, 30.0, 180.0);
            const std::wstring loading = ga.transport_state().up_next;
            const bool loading_kind =
                ga.decide_next_playback(false).kind ==
                App::NextDecision::LoadingRecommendations;
            auto state = std::make_shared<App::YouTubePendingImport>();
            state->id = std::wstring(L"RD") + kYtB1;
            state->url = L"https://www.youtube.com/playlist?list=RD" + std::wstring(kYtB1);
            state->save = false;
            state->open_after = false;
            state->autoplay = true;
            state->autoplay_for = kYtB1;
            state->autoplay_seed_title = L"Lone Song";
            state->playlist.id = state->id;
            state->playlist.url = state->url;
            state->playlist.title = L"Lone Mix";
            state->playlist.entries = {
                yt_entry(kYtR2, L"Paused Rec", L"Rec Chan", 160.0)
            };
            state->ok = true;
            state->done = true;
            ga.youtube_imports_.push_back(state);
            ga.drain_youtube_imports();
            const std::wstring arrived = ga.transport_state().up_next;
            const bool paused_still =
                g.app.player_state() == PlayerState::Paused;
            qc("E.next_line_single_loading_and_paused_arrival",
               loading_kind && loading == L"\u221E Finding recommendations\u2026" &&
                   arrived == L"\u221E Next: Paused Rec \u203A" && paused_still,
               "loading=" + to_utf8(loading) + " arrived=" + to_utf8(arrived));
        }

        // Shuffle active at the last track of the play order: Next line and
        // Next action agree (recommendation), and Next promotes that same rec.
        {
            Fixture g;
            App& ga = g.app;
            ga.settings_.autoplay_youtube = true;
            ga.settings_.shuffle = true;
            const Track a = yt_track(kYtB1, L"Shuffle A", L"Artist", 180.0);
            const Track b = yt_track(kYtB2, L"Shuffle B", L"Artist", 181.0);
            const Track c = yt_track(kYtB3, L"Shuffle C", L"Artist", 182.0);
            ga.queue_.set_shuffle(true);
            ga.queue_.set_repeat(RepeatMode::Off);
            ga.queue_.set_items({ a, b, c }, 0);
            for (int guard = 0; guard < 10 && ga.queue_.advance(false); ++guard) {
            }
            ga.autoplay_failed_for_.clear();
            ga.recommended_ = { yt_track(kYtR3, L"Shuffle Rec", L"Rec", 170.0) };
            ga.autoplay_seed_title_ = L"Shuffle Seed";
            ++ga.recommended_revision_;
            const std::wstring line = ga.transport_state().up_next;
            const App::NextDecision decision = ga.decide_next_playback(false);
            const bool decision_ok =
                decision.kind == App::NextDecision::Recommendation &&
                decision.track && decision.track->path ==
                    yt_track(kYtR3, L"Shuffle Rec", L"Rec", 170.0).path;
            ga.next_track();
            const Track* played_rec = ga.current_playback_track();
            qc("E.next_line_shuffle_last_matches_next",
               line == L"\u221E Next: Shuffle Rec \u203A" && decision_ok &&
                   played_rec && played_rec->title == L"Shuffle Rec",
               "line=" + to_utf8(line) + " cur=" +
                   (played_rec ? to_utf8(played_rec->title) : std::string("none")));
        }
    }

    // ---- E8b: queue row action buttons ------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        app.queue_.set_items({ f.lib[0], f.lib[1], f.lib[2], f.lib[3] }, 1);
        app.update_current_row();
        app.settings_.autoplay_youtube = true;
        app.recommended_ = {
            yt_track(kYtR1, L"Rec One", L"Rec Chan", 150.0, L"Mix"),
            yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix")
        };
        app.autoplay_seed_title_ = L"Seed";
        ++app.recommended_revision_;
        mw.on_queue_changed();
        mw.layout();
        const size_t count = app.queue_.size();
        const RECT save_q = mw.playlist_.like_rect(0, app);
        const RECT save_rec = mw.playlist_.autoplay_like_rect(0, app);
        const RECT add_rec = mw.playlist_.autoplay_add_rect(0, app);
        const RECT col_rec = mw.playlist_.display_action_column_rect(
            mw.playlist_.display_index_for_autoplay(0), app);
        const bool geometry_ok =
            save_q.right - save_q.left == 32 && save_q.bottom - save_q.top == 32 &&
            save_rec.left == save_q.left && save_rec.right == save_q.right &&
            add_rec.right - add_rec.left == 32 && save_rec.left - add_rec.right == 8 &&
            col_rec.right - col_rec.left == 88;
        qc("E.queue_action_buttons_geometry",
           geometry_ok,
           "save=" + std::to_string(save_q.right - save_q.left) + "x" +
               std::to_string(save_q.bottom - save_q.top) + " gap=" +
               std::to_string(save_rec.left - add_rec.right) + " col=" +
               std::to_string(col_rec.right - col_rec.left));

        mw.playlist_.set_selected(0, count, false);
        const int cur_before = app.queue_.current_index();
        const std::wstring cur_path =
            app.queue_.current() ? app.queue_.current()->path : L"";
        const POINT add_pt = rect_center(add_rec);
        qa_click(mw, add_pt, false, false);
        const bool add_click_ok =
            app.autoplay_size() == 1 && app.autoplay_track(0) &&
            app.autoplay_track(0)->path ==
                yt_track(kYtR2, L"Rec Two", L"Rec Chan", 160.0, L"Mix").path &&
            app.queue_.size() == count + 1 &&
            mw.playlist_.selected() == 0 && app.queue_.current_index() == cur_before &&
            app.queue_.current() && app.queue_.current()->path == cur_path;
        mw.playlist_.set_hover_action(PlaylistSidebar::ActionButton::AddToQueue, 0, true);
        const std::wstring tip_add = mw.playlist_.hover_action_tooltip(app);
        int unsaved_row = -1;
        for (size_t r = 0; r < count; ++r) {
            const Track* t = app.queue_track(r);
            if (t && !app.is_track_liked(*t)) {
                unsaved_row = static_cast<int>(r);
                break;
            }
        }
        mw.playlist_.set_hover_action(PlaylistSidebar::ActionButton::Save,
                                      unsaved_row, false);
        const std::wstring tip_save = mw.playlist_.hover_action_tooltip(app);
        bool save_click_ok = false;
        if (unsaved_row >= 0) {
            const RECT save_b = mw.playlist_.like_rect(unsaved_row, app);
            mw.playlist_.set_selected(0, count, false);
            qa_click(mw, rect_center(save_b), false, false);
            save_click_ok = app.queue_row_is_liked(static_cast<size_t>(unsaved_row)) &&
                            mw.playlist_.selected() == 0 &&
                            app.queue_.current_index() == cur_before &&
                            app.queue_.current() && app.queue_.current()->path == cur_path;
        }
        qc("E.queue_action_buttons_click_and_tooltips",
           add_click_ok && save_click_ok && tip_add == L"Add to queue" &&
               tip_save == L"Save to Liked Songs",
           "add=" + std::to_string(add_click_ok) + " save=" +
               std::to_string(save_click_ok) + " tip=" + to_utf8(tip_add) + "/" +
               to_utf8(tip_save) + " auto=" + std::to_string(app.autoplay_size()) +
               " q=" + std::to_string(app.queue_.size()) + " cnt=" +
               std::to_string(count) + " sel=" + std::to_string(mw.playlist_.selected()) +
               " cur=" + std::to_string(app.queue_.current_index()) + "/" +
               std::to_string(cur_before) + " addhit=" +
               std::to_string(mw.playlist_.autoplay_add_button_at(add_pt, app)));
    }

    // ---- E8c: single song tooltip, no stale duplicate on dirty repaints ---
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        std::vector<Track> rows;
        for (size_t i = 0; i < 4 && i < f.lib.size(); ++i)
            rows.push_back(f.lib[i]);
        app.queue_.set_items(rows, 0);
        app.update_current_row();
        mw.on_queue_changed();
        mw.layout();
        const RECT row0 = mw.playlist_.queue_row_rect(0);
        const RECT row5 = mw.playlist_.queue_row_rect(3);
        const bool rects_ok = row0.right > row0.left && row5.right > row5.left &&
                              row5.top >= row0.bottom;
        const POINT p0{ (row0.left + row0.right) / 2, (row0.top + row0.bottom) / 2 };
        const POINT p5{ (row5.left + row5.right) / 2, (row5.top + row5.bottom) / 2 };
        mw.hover_playlist_row_ = 0;
        mw.playlist_.set_hover(0);
        const std::wstring title0 = track_display_title(*app.queue_track(0));
        mw.tooltip_visible_ = true;
        mw.tooltip_has_target_ = true;
        mw.tooltip_text_ = title0;
        mw.tooltip_key_ = L"q:" + app.queue_track(0)->path;
        mw.tooltip_anchor_pt_ = p0;
        mw.tooltip_cursor_pt_ = p0;
        mw.tooltip_show_at_ms_ = 0;
        mw.tooltip_hide_at_ms_ = GetTickCount64() + 6000;
        // A dirty repaint of another queue row (playback tick / hover row
        // invalidation) must not relocate the visible tooltip into that
        // row: the repainted pixels must equal the full-paint baseline.
        const int diff_far = rects_ok ? qa_dirty_repaint_diff(mw, row5) : -1;
        // Moving to another queue row hides/retargets the old tooltip.
        const std::wstring title3 = track_display_title(*app.queue_track(3));
        mw.hover_playlist_row_ = 3;
        mw.playlist_.set_hover(3);
        mw.update_song_tooltip_target(p5);
        const bool moved_ok =
            !mw.tooltip_visible_ && mw.tooltip_text_ == title3 &&
            mw.tooltip_key_ == (L"q:" + app.queue_track(3)->path) &&
            mw.tooltip_anchor_pt_.x == p5.x && mw.tooltip_anchor_pt_.y == p5.y;
        // Stationary hover re-shows exactly one tooltip at the new row.
        mw.tick_song_tooltip(GetTickCount64() + 600);
        const bool reshown_ok =
            mw.tooltip_visible_ && mw.tooltip_cursor_pt_.x == p5.x &&
            mw.tooltip_cursor_pt_.y == p5.y && mw.tooltip_text_ == title3;
        // Partial repaint at the OLD row must not leave a stale tooltip copy.
        const int diff_old_row = rects_ok ? qa_dirty_repaint_diff(mw, row0) : -1;
        // Any real mouse movement (> 3 px) hides the tooltip immediately.
        POINT pm{ p5.x + 6, p5.y };
        mw.update_song_tooltip_target(pm);
        const bool hidden_on_move = !mw.tooltip_visible_;
        qc("E.song_tooltip_single_no_stale",
           rects_ok && diff_far == 0 && moved_ok && reshown_ok && diff_old_row == 0 &&
               hidden_on_move,
           "rects=" + std::to_string(rects_ok) + " diff_far=" + std::to_string(diff_far) +
               " moved=" + std::to_string(moved_ok) + " reshown=" +
               std::to_string(reshown_ok) + " diff_old=" + std::to_string(diff_old_row) +
               " hidden=" + std::to_string(hidden_on_move));
    }

    // ---- E6b: stale autoplay fetch is dropped after a queue/seed change ---
    {
        Fixture g;
        App& ga = g.app;
        ga.settings_.autoplay_youtube = true;
        ga.autoplay_pending_for_ = L"newseed";
        auto make_state = [&](const std::wstring& key) {
            auto state = std::make_shared<App::YouTubePendingImport>();
            state->save = false;
            state->open_after = false;
            state->autoplay = true;
            state->autoplay_key = key;
            state->autoplay_seed_title = L"Seed";
            state->playlist.title = L"Mix";
            state->playlist.entries = { yt_entry(kYtR1, L"Fresh Rec", L"Rec", 120.0) };
            state->ok = true;
            state->done = true;
            return state;
        };
        ga.youtube_imports_.push_back(make_state(L"oldseed"));
        ga.drain_youtube_imports();
        const bool stale_dropped = ga.autoplay_size() == 0 &&
                                   ga.autoplay_pending_for_ == L"newseed";
        ga.clear_autoplay_recommendations();
        const bool pending_cleared = ga.autoplay_pending_for_.empty();
        qc("E.autoplay_stale_result_dropped", stale_dropped && pending_cleared,
           "stale=" + std::to_string(stale_dropped) + " cleared=" +
               std::to_string(pending_cleared));
        // Extension at the end of the feed appends a new batch and keeps the
        // existing rows/playback position intact.
        ga.recommended_ = { yt_track(kYtR1, L"Rec One", L"Rec", 120.0),
                            yt_track(kYtR2, L"Rec Two", L"Rec", 130.0) };
        ga.autoplay_playing_ = true;
        ga.autoplay_current_path_ = ga.recommended_[1].path;
        ga.autoplay_pending_for_ = kYtR2;
        auto ext = make_state(kYtR2);
        ext->autoplay_append = true;
        ext->playlist.entries = { yt_entry(kYtR3, L"Rec Three", L"Rec", 140.0) };
        ga.youtube_imports_.push_back(ext);
        ga.drain_youtube_imports();
        const bool ext_ok =
            ga.autoplay_size() == 3 && ga.autoplay_playing_ &&
            ga.autoplay_current_path_ == ga.recommended_[1].path &&
            ga.autoplay_index_for_path(yt_track(kYtR3, L"Rec Three", L"Rec", 140.0).path) == 2 &&
            ga.autoplay_pending_for_.empty();
        qc("E.autoplay_last_recommendation_extends", ext_ok,
           "auto=" + std::to_string(ga.autoplay_size()) + " playing=" +
               std::to_string(ga.autoplay_playing_) + " pending=" +
               to_utf8(ga.autoplay_pending_for_));
    }

    // ---- E6d: diverse autoplay feed + sidebar arrow cursor ----------------
    {
        Fixture g;
        App& ga = g.app;
        MainWindow& mw = g.mw;
        ga.settings_.autoplay_youtube = true;
        Track local_seed;
        local_seed.path = L"C:\\__lm_render__\\music\\korn_freak.flac";
        local_seed.title = L"Freak on a Leash";
        local_seed.artist = L"Korn";
        local_seed.album = L"Follow the Leader";
        local_seed.format_ext = L"flac";
        local_seed.duration_sec = 241.0;
        ga.queue_.set_items({ local_seed }, 0);
        ga.update_current_row();
        auto state = std::make_shared<App::YouTubePendingImport>();
        state->save = false;
        state->open_after = false;
        state->autoplay = true;
        state->autoplay_key = L"seedid";
        state->autoplay_for = L"seedvideo";
        state->autoplay_seed_title = L"Freak on a Leash";
        state->playlist.title = L"Mix";
        state->playlist.entries = {
            yt_entry(L"dupsong0001", L"Freak on a Leash (Official Video)", L"Korn", 240.0),
            yt_entry(L"rkorn000001", L"Korn A", L"Korn", 100.0),
            yt_entry(L"rkorn000002", L"Korn B", L"Korn - Topic", 100.0),
            yt_entry(L"rkorn000003", L"Korn C", L"KornVEVO", 100.0),
            yt_entry(L"rkorn000004", L"Korn D", L"Korn", 100.0),
            yt_entry(L"rkorn000005", L"Korn E", L"Korn", 100.0),
        };
        for (int i = 0; i < 30; ++i) {
            const std::wstring artist = L"Other Artist " + std::to_wstring(i);
            const std::wstring title = L"Other Song " + std::to_wstring(i);
            state->playlist.entries.push_back(
                yt_entry((L"rother0000" + std::to_wstring(10 + i)).c_str(), title.c_str(),
                         artist.c_str(), 120.0));
        }
        state->ok = true;
        state->done = true;
        ga.autoplay_pending_for_ = L"seedid";
        ga.youtube_imports_.push_back(state);
        ga.drain_youtube_imports();
        int korn_clips = 0;
        bool has_queue_song = false;
        bool has_korn_e = false;
        for (size_t i = 0; i < ga.autoplay_size(); ++i) {
            const Track* track = ga.autoplay_track(i);
            if (!track)
                continue;
            if (youtube_artist_key(track->artist) == L"korn")
                ++korn_clips;
            if (youtube_song_key(track->artist, track->title) ==
                youtube_song_key(L"Korn", L"Freak on a Leash"))
                has_queue_song = true;
            if (track->title == L"Korn E")
                has_korn_e = true;
        }
        qc("E.autoplay_diverse_local_feed",
           ga.autoplay_size() == 20 && korn_clips == 4 && !has_queue_song && !has_korn_e,
           "auto=" + std::to_string(ga.autoplay_size()) + " korn=" +
               std::to_string(korn_clips) + " queued_song=" +
               std::to_string(has_queue_song) + " korn_e=" + std::to_string(has_korn_e));

        mw.layout();
        const POINT side_pt = find_sidebar(mw, [](const SidebarHit& h) {
            return h.kind == SidebarHit::AllTracks;
        });
        const bool side_arrow =
            side_pt.x >= 0 && mw.cursor_for_point(side_pt) == IDC_ARROW;
        qc("E.sidebar_cursor_arrow", side_arrow,
           "pt=" + std::to_string(side_pt.x) + "," + std::to_string(side_pt.y));
    }

    // ---- E6c: clicking tracks in the loaded playlist keeps its recs ------
    {
        Fixture f;
        App& ga = f.app;
        MainWindow& mw = f.mw;
        ga.settings_.autoplay_youtube = true;
        ga.open_saved_playlist(0); // Liked Songs
        mw.layout();
        ga.play_visible_rows({ 0 }, 0);
        ga.recommended_ = { yt_track(kYtR1, L"Rec One", L"Rec", 120.0) };
        ga.autoplay_seed_title_ = L"Seed One";
        ++ga.recommended_revision_;
        mw.on_queue_changed();
        const std::vector<std::wstring> paths_before = f.queue_paths();
        const size_t q_before = ga.queue_.size();
        bool second_click = false;
        if (q_before > 1) {
            ga.play_visible_rows({ 1 }, 1);
            second_click = true;
        }
        const bool kept = !second_click ||
                          (ga.autoplay_size() == 1 && ga.autoplay_seed_title_ == L"Seed One" &&
                           f.queue_paths() == paths_before && ga.queue_.size() == q_before &&
                           ga.queue_.current_index() == 1);
        // A single-track playback (search result) is a new context and refreshes.
        ga.play_tracks({ yt_track(kYtB1, L"Single Song", L"Artist", 180.0) }, 0);
        const bool single_refreshed = ga.autoplay_size() == 0;
        qc("E.playlist_click_keeps_recommendations",
           q_before > 1 && kept && single_refreshed,
           "kept=" + std::to_string(kept) + " single_cleared=" +
               std::to_string(single_refreshed));
    }

    // ---- E7: double rapid actions ----------------------------------------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        const int road = f.playlist_index(L"Road Trip 2025");
        // Double-click library row twice quickly -> one track, not duplicated.
        qa_dblclick(mw, row_point(mw, 2));
        qa_dblclick(mw, row_point(mw, 2));
        qc("E.rapid_dblclick_library_no_duplicate",
           app.queue_.size() == 1 && app.queue_.current_index() == 0 &&
               app.view_mode() == ViewMode::AllTracks,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Double-click playlist row twice -> whole playlist once.
        app.open_saved_playlist(road);
        mw.layout();
        qa_dblclick(mw, row_point(mw, 1));
        qa_dblclick(mw, row_point(mw, 1));
        qc("E.rapid_dblclick_playlist_no_duplicate",
           app.queue_.size() == 3 && app.queue_.current_index() == 1,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Double-click queue row twice quickly -> plays once, no duplicates.
        const auto q_before = f.queue_paths();
        const POINT qp = find_queue_point(app, mw, 2);
        if (qp.x >= 0) {
            qa_dblclick(mw, qp);
            qa_dblclick(mw, qp);
        }
        qc("E.rapid_dblclick_queue_row_no_duplicate",
           qp.x >= 0 && app.queue_.size() == 3 && f.queue_paths() == q_before &&
               app.queue_.current_index() == 2,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Two quick Play triggers (Enter twice) -> single-track queue.
        app.set_view_all();
        mw.layout();
        qa_click(mw, row_point(mw, 1), false, false);
        mw.playlist_active_ = false;
        mw.search_focused_ = false;
        mw.on_key_down(VK_RETURN);
        mw.on_key_down(VK_RETURN);
        qc("E.rapid_two_play_actions_no_duplicate",
           app.queue_.size() == 1 && app.view_mode() == ViewMode::AllTracks,
           "queue=" + std::to_string(app.queue_.size()));
        // Two quick Play actions on playlist context menu -> replaced, not
        // appended.
        app.open_saved_playlist(road);
        mw.layout();
        qa_rclick(mw, row_point(mw, 0), L"Play");
        const auto first = f.queue_paths();
        qa_rclick(mw, row_point(mw, 1), L"Play");
        qc("E.rapid_two_context_play_replaces",
           app.queue_.size() == 3 && app.queue_.current_index() == 1 &&
               first.size() == 3,
           "queue=" + std::to_string(app.queue_.size()) + " cur=" +
               std::to_string(app.queue_.current_index()));
        // Rapid double-click on radio station row -> group queue stable.
        Fixture f2;
        App& app2 = f2.app;
        MainWindow& mw2 = f2.mw;
        click_tab(f2, 1);
        f2.setup_radio_search();
        mw2.layout();
        qa_dblclick(mw2, row_point(mw2, 0));
        const int first_cur = app2.queue_.current_index();
        qa_dblclick(mw2, row_point(mw2, 0));
        qc("E.rapid_radio_dblclick_no_duplicate",
           app2.queue_.size() == 1 && app2.queue_.current_index() == first_cur &&
               app2.radio_active(),
           "queue=" + std::to_string(app2.queue_.size()));
    }

    // ---- E7: clicking the last visible sidebar row must not scroll -------
    {
        Fixture f;
        App& app = f.app;
        MainWindow& mw = f.mw;
        click_tab(f, 2);
        for (int i = 0; i < 18; ++i) {
            YouTubePlaylist extra;
            extra.id = L"PLextra" + std::to_wstring(i);
            extra.url = L"https://www.youtube.com/playlist?list=PLextra";
            extra.title = L"Extra Playlist " + std::to_wstring(i);
            app.youtube_playlists_.push_back(std::move(extra));
        }
        bool found = false;
        int first_before = -1;
        POINT last_pt{ -1, -1 };
        int slack = -1;
        for (int h = 460; h <= 900 && !found; h += 4) {
            mw.client_h_ = h;
            mw.layout();
            mw.sync_sidebar();
            mw.sidebar_.scroll_rows(-10000);
            for (int step = 0; step < 200; ++step) {
                mw.sidebar_.scroll_rows(0);
                if (!mw.sidebar_.visible_rows_.empty()) {
                    const auto& last = mw.sidebar_.visible_rows_.back();
                    if (static_cast<int>(last.type) == SR_YouTubePlaylistRow) {
                        const int row_slack = static_cast<int>(mw.sidebar_.bounds_.bottom) -
                                              static_cast<int>(last.rect.bottom);
                        if (row_slack >= 0 && row_slack < 6) {
                            first_before = mw.sidebar_.first_row_;
                            last_pt = rect_center(last.rect);
                            slack = row_slack;
                            found = mw.sidebar_.hit_test(last_pt).kind ==
                                        SidebarHit::YouTubePlaylist;
                            break;
                        }
                    }
                }
                const int before = mw.sidebar_.first_row_;
                mw.sidebar_.scroll_rows(1);
                if (mw.sidebar_.first_row_ == before)
                    break;
            }
        }
        if (found)
            qa_click(mw, last_pt, false, false);
        qc("E.sidebar_last_visible_click_keeps_scroll",
           found && mw.sidebar_.first_row_ == first_before,
           "found=" + std::to_string(found) + " before=" + std::to_string(first_before) +
               " after=" + std::to_string(mw.sidebar_.first_row_) + " slack=" +
               std::to_string(slack) + " pt=" + std::to_string(last_pt.x) + "," +
               std::to_string(last_pt.y));
    }
}

} // namespace

int run_ux_qa(const std::wstring& out_dir)
{
    lm_set_dev_mode(true);
    g_out_dir = out_dir;
    g_failures = 0;
    for (int i = 0; i < 5; ++i) {
        g_section_pass[i] = 0;
        g_section_fail[i] = 0;
    }
    if (!text_init()) {
        std::printf("QA_FAIL init text_init\nQA_DONE failures=1\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (!render_guard_selftest("ux")) {
        std::printf("QA_FAIL init guard_selftest\nQA_DONE failures=1\n");
        return 1;
    }
    set_themed_menu_test_hook(&menu_test_hook);

    test_area_a();
    test_area_b();
    test_area_c();
    test_area_d();
    test_area_e();

    set_themed_menu_test_hook(nullptr);
    cleanup_fake_youtube_files();
    std::printf("QA_SUMMARY A=%d/%d B=%d/%d C=%d/%d D=%d/%d E=%d/%d\n",
                g_section_pass[0], g_section_pass[0] + g_section_fail[0],
                g_section_pass[1], g_section_pass[1] + g_section_fail[1],
                g_section_pass[2], g_section_pass[2] + g_section_fail[2],
                g_section_pass[3], g_section_pass[3] + g_section_fail[3],
                g_section_pass[4], g_section_pass[4] + g_section_fail[4]);
    std::printf("QA_DONE failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
