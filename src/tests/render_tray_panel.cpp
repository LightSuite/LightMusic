// Tray-panel render mode (tests executable only): paints the real panel
// code (unity-included below) with fake snapshots into PNG files. No
// window is created and no user data is touched: the snapshot is built
// in memory, art_path stays empty, and output goes only to out_dir.
#include "../ui/tray_panel.cpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <utility>
#include <vector>

#include "platform/util.h"
#include "app.h"
#include "main_window.h"

namespace {

struct FakeCase {
    const wchar_t* name;
    TrayPanelState snap;
    bool popover = false;
};

TrayPanelState base_playing()
{
    TrayPanelState s;
    s.title = L"Britney Spears - Lucky (Official HD Video)";
    s.artist = L"Britney Spears";
    s.origin_text = L"From: YouTube: britney spears";
    s.has_track = true;
    s.has_origin = true;
    s.liked = false;
    s.shuffle = true;
    s.live = false;
    s.position_sec = 65.4;
    s.duration_sec = 248.0;
    s.status_label = L"Playing";
    s.status_kind = 1;
    s.player_state = PlayerState::Playing;
    s.can_play = true;
    s.can_prev = true;
    s.can_next = true;
    s.volume = 55;
    return s;
}

std::vector<FakeCase> fake_cases()
{
    std::vector<FakeCase> cases;

    cases.push_back({ L"playing", base_playing(), false });

    {
        FakeCase c{ L"paused", base_playing(), false };
        c.snap.player_state = PlayerState::Paused;
        c.snap.status_label = L"Paused";
        c.snap.status_kind = 0;
        cases.push_back(c);
    }
    cases.push_back({ L"volume-open", base_playing(), true });

    {
        FakeCase c{ L"radio", base_playing(), false };
        c.snap.title = L"Groove Salad - SomaFM";
        c.snap.artist = L"MP3";
        c.snap.origin_text.clear();
        c.snap.has_origin = false;
        c.snap.live = true;
        c.snap.position_sec = 0.0;
        c.snap.duration_sec = 0.0;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"no-queue", TrayPanelState{}, false };
        c.snap.title = L"Nothing playing";
        c.snap.volume = 80;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"long-texts", base_playing(), false };
        c.snap.title =
            L"Some Extremely Long Track Title That Keeps Going 2025 Remastered Extended Club Mix";
        c.snap.artist = L"A Very Long Artist Name Featuring Another Artist And Someone Else";
        c.snap.origin_text =
            L"From: A Very Long Playlist Name That Also Exceeds The Available Width By Far";
        cases.push_back(c);
    }
    {
        FakeCase c{ L"long-duration", base_playing(), false };
        c.snap.position_sec = 3725.0; // 1:02:05
        c.snap.duration_sec = 7543.0; // 2:05:43
        cases.push_back(c);
    }
    {
        FakeCase c{ L"liked", base_playing(), false };
        c.snap.liked = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"muted", base_playing(), true };
        c.snap.volume = 0;
        c.snap.muted = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"vol-0", base_playing(), true };
        c.snap.volume = 0;
        c.snap.muted = false;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"vol-100", base_playing(), true };
        c.snap.volume = 100;
        cases.push_back(c);
    }
    return cases;
}

// Minimal PNG writer (stored DEFLATE blocks): enough for inspection
// renders, no encoder dependency. Input pixels are BGRA, top-down.
uint32_t png_crc32(const uint8_t* data, size_t len)
{
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[n] = c;
        }
        ready = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

void png_put_u32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void png_chunk(std::vector<uint8_t>& out, const char type[4],
               const std::vector<uint8_t>& data)
{
    png_put_u32(out, static_cast<uint32_t>(data.size()));
    const size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    png_put_u32(out, png_crc32(out.data() + crc_start, 4 + data.size()));
}

bool write_png_bgra(const std::wstring& path, int w, int h, const uint8_t* bgra, int stride)
{
    // Raw scanlines: filter byte 0 + RGB per pixel.
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 3));
    uint32_t adler_a = 1;
    uint32_t adler_b = 0;
    auto adler_add = [&adler_a, &adler_b](const uint8_t* p, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            adler_a = (adler_a + p[i]) % 65521u;
            adler_b = (adler_b + adler_a) % 65521u;
        }
    };
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * stride;
        const size_t row_begin = raw.size();
        raw.push_back(0);
        for (int x = 0; x < w; ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * 4;
            raw.push_back(px[2]);
            raw.push_back(px[1]);
            raw.push_back(px[0]);
        }
        adler_add(raw.data() + row_begin, raw.size() - row_begin);
    }
    // zlib stream of stored blocks.
    std::vector<uint8_t> idat;
    idat.push_back(0x78);
    idat.push_back(0x01);
    size_t off = 0;
    while (off < raw.size() || raw.empty()) {
        const size_t chunk = std::min<size_t>(65535, raw.size() - off);
        const bool last = off + chunk >= raw.size();
        idat.push_back(last ? 1 : 0);
        idat.push_back(static_cast<uint8_t>(chunk & 0xFF));
        idat.push_back(static_cast<uint8_t>((chunk >> 8) & 0xFF));
        const uint16_t nlen = static_cast<uint16_t>(~static_cast<uint16_t>(chunk));
        idat.push_back(static_cast<uint8_t>(nlen & 0xFF));
        idat.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
        idat.insert(idat.end(), raw.begin() + static_cast<std::ptrdiff_t>(off),
                    raw.begin() + static_cast<std::ptrdiff_t>(off + chunk));
        off += chunk;
        if (last)
            break;
    }
    png_put_u32(idat, (adler_b << 16) | adler_a);

    std::vector<uint8_t> png = { 137, 80, 78, 71, 13, 10, 26, 10 };
    std::vector<uint8_t> ihdr;
    png_put_u32(ihdr, static_cast<uint32_t>(w));
    png_put_u32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(2); // truecolor RGB
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    png_chunk(png, "IHDR", ihdr);
    png_chunk(png, "IDAT", idat);
    png_chunk(png, "IEND", {});

    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

bool render_one(const FakeCase& fc, int theme_mode, int dpi, const std::wstring& path)
{
    PanelState st;
    st.theme = load_theme(theme_mode);
    st.dpi = dpi;
    st.fonts = make_ui_fonts(dpi, 100);
    st.snap = fc.snap;
    st.volume_popover_open = fc.popover;
    st.hover = kHitNone;
    st.pressed = kHitNone;
    st.dragging = kHitNone;
    panel_layout(st);
    const int w = st.width;
    const int h = st.height;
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
    paint_panel(st, mem, w, h);
    const bool ok =
        write_png_bgra(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    return ok;
}

// ---------------------------------------------------------------------------
// Volume-popover QA pilot (tests executable only, --qa-volume): drives the
// REAL panel_proc on a never-shown HWND_MESSAGE window with fake callbacks
// (no App, no audio, no settings file), asserting state after every step
// and painting a PNG per step. Posted WM_CLOSE messages are never pumped.
// ---------------------------------------------------------------------------

struct VolFake {
    int volume = 55;
    int before_mute = 80;
    int toggle_mute_calls = 0;
    std::vector<std::pair<int, bool>> set_calls; // (value, commit)
    int commits() const
    {
        int n = 0;
        for (const auto& c : set_calls)
            n += c.second ? 1 : 0;
        return n;
    }
    bool previews_only() const
    {
        for (const auto& c : set_calls) {
            if (c.second)
                return false;
        }
        return true;
    }
};

struct VolPilot {
    VolFake fake;
    PanelState st;
    int failures = 0;
    void check(bool ok, const char* step, const char* what)
    {
        std::printf("%s %s %s\n", ok ? "QA_PASS" : "QA_FAIL", step, what);
        if (!ok)
            ++failures;
    }
    LPARAM pts(int x, int y) const
    {
        return MAKELPARAM(static_cast<WORD>(x), static_cast<WORD>(y));
    }
    void send(UINT msg, WPARAM w, LPARAM l)
    {
        panel_proc(st.hwnd, msg, w, l);
    }
    void click_at(int x, int y)
    {
        send(WM_LBUTTONDOWN, MK_LBUTTON, pts(x, y));
        send(WM_LBUTTONUP, 0, pts(x, y));
    }
    int center_x(const RECT& r) const { return (r.left + r.right) / 2; }
    int center_y(const RECT& r) const { return (r.top + r.bottom) / 2; }
    bool paint_png(const std::wstring& path)
    {
        const int w = st.width;
        const int h = st.height;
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
        paint_panel(st, mem, w, h);
        const bool ok = write_png_bgra(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
        SelectObject(mem, old);
        DeleteObject(dib);
        DeleteDC(mem);
        std::printf(ok ? "QA_PNG %ls\n" : "QA_PNG_FAIL %ls\n", path.c_str());
        return ok;
    }
};

} // namespace

int run_tray_render(const std::wstring& out_dir, bool full)
{
    // DirectWrite globals (factory/GDI interop/rendering params) are created
    // by text_init(), which only the app entry point calls; without it every
    // text/glyph draw silently no-ops while shapes still render.
    if (!text_init()) {
        std::printf("RENDER_FAIL text_init\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    int failures = 0;
    int written = 0;
    struct Variant {
        const wchar_t* suffix;
        int theme_mode;
        int dpi;
    };
    const Variant variants[] = {
        { L"light-96", 1, 96 },
        { L"dark-96", 2, 96 },
        { L"light-144", 1, 144 },
        { L"dark-144", 2, 144 },
    };
    const int variant_count =
        full ? static_cast<int>(sizeof(variants) / sizeof(variants[0])) : 1;
    for (const FakeCase& fc : fake_cases()) {
        for (int vi = 0; vi < variant_count; ++vi) {
            const Variant& v = variants[vi];
            const std::wstring path =
                out_dir + L"\\tray_" + fc.name + L"_" + v.suffix + L".png";
            if (render_one(fc, v.theme_mode, v.dpi, path)) {
                std::printf("RENDER_OK %ls\n", path.c_str());
                ++written;
            } else {
                std::printf("RENDER_FAIL %ls\n", path.c_str());
                ++failures;
            }
        }
    }
    std::printf("RENDER_DONE written=%d failures=%d\n", written, failures);
    return failures == 0 ? 0 : 1;
}

int run_volume_pilot(const std::wstring& out_dir)
{
    lm_set_dev_mode(true); // any accidental path use lands in DEV folders
    if (!text_init()) {
        std::printf("QA_FAIL setup text_init\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (!register_panel_class()) {
        std::printf("QA_FAIL setup register_panel_class\n");
        return 1;
    }

    VolPilot q;
    q.st.theme = load_theme(1);
    q.st.dpi = 96;
    q.st.fonts = make_ui_fonts(96, 100);
    q.st.cb.snapshot = [&q]() {
        TrayPanelState s = base_playing();
        s.volume = q.fake.volume;
        s.muted = q.fake.volume == 0;
        return s;
    };
    q.st.cb.set_volume = [&q](int v, bool commit) {
        q.fake.volume = v;
        q.fake.set_calls.emplace_back(v, commit);
    };
    q.st.cb.toggle_mute = [&q]() {
        ++q.fake.toggle_mute_calls;
        if (q.fake.volume > 0) {
            q.fake.before_mute = q.fake.volume;
            q.fake.volume = 0;
        } else {
            q.fake.volume = q.fake.before_mute;
        }
    };
    q.st.snap = q.st.cb.snapshot();
    panel_layout(q.st);
    q.st.drag_volume = q.fake.volume;

    HWND hwnd = CreateWindowExW(0, kTrayPanelClass, L"QA volume pilot", WS_POPUP, 0, 0,
                                q.st.width, q.st.height, HWND_MESSAGE, nullptr,
                                GetModuleHandleW(nullptr), &q.st);
    if (!hwnd) {
        std::printf("QA_FAIL setup CreateWindowExW message-only\n");
        return 1;
    }
    // Never shown: no SWP_SHOWWINDOW, no foreground, focus, capture, timers;
    // that is all show_tray_panel-only behavior and stays out of the pilot.

    const int spk_x = q.center_x(q.st.rc_volume_icon);
    const int spk_y = q.center_y(q.st.rc_volume_icon);

    // Step 1: initial state, closed popover.
    q.check(!q.st.volume_popover_open, "1-initial", "popover closed");
    q.check(panel_hit(q.st, POINT{ spk_x, spk_y }) == kHitVolumeButton, "1-initial",
            "speaker hit-test");
    q.check(q.paint_png(out_dir + L"\\qa-vol-01-initial.png"), "1-initial", "png");

    // Step 2: click the speaker -> popover opens, no mute.
    q.click_at(spk_x, spk_y);
    q.check(q.st.volume_popover_open, "2-open", "click speaker opens popover");
    q.check(q.fake.toggle_mute_calls == 0, "2-open", "no mute on open");
    const int pop_x = q.center_x(q.st.rc_volume_popover);
    q.check(panel_hit(q.st, POINT{ pop_x, q.center_y(q.st.rc_volume_track) }) == kHitVolume,
            "2-open", "popover hit-test");
    q.check(q.paint_png(out_dir + L"\\qa-vol-02-open.png"), "2-open", "png");

    // Step 3: drag the slider (previews uncommitted, one commit on release).
    const int commits_before = q.fake.commits();
    const RECT track = q.st.rc_volume_track;
    const int drag_y1 = track.top + (track.bottom - track.top) / 4;
    const int drag_y2 = track.top + (track.bottom - track.top) * 3 / 5;
    q.send(WM_LBUTTONDOWN, MK_LBUTTON, q.pts(pop_x, drag_y1));
    q.check(q.st.volume_dragging && q.st.dragging == kHitVolume, "3-drag", "drag started");
    q.send(WM_MOUSEMOVE, MK_LBUTTON, q.pts(pop_x, drag_y2));
    q.check(q.st.drag_volume == volume_from_y(q.st, drag_y2 + q.st.scroll_y), "3-drag",
            "drag value follows pointer (snapped)");
    q.check(q.st.drag_volume % 5 == 0, "3-drag", "drag value snapped to 5");
    q.check(q.paint_png(out_dir + L"\\qa-vol-03-dragging.png"), "3-drag", "png");
    q.send(WM_LBUTTONUP, 0, q.pts(pop_x, drag_y2));
    q.check(!q.st.volume_dragging && q.st.dragging == kHitNone, "3-drag", "drag ends on release");
    q.check(q.fake.commits() == commits_before + 1, "3-drag", "exactly one commit on release");
    q.check(!q.fake.set_calls.empty() && q.fake.set_calls.back().second &&
                q.fake.set_calls.back().first == q.st.drag_volume,
            "3-drag", "commit carries final drag value");
    q.check(q.fake.volume == q.st.drag_volume, "3-drag", "fake volume after drag");
    q.check(q.paint_png(out_dir + L"\\qa-vol-04-committed.png"), "3-drag", "png");

    // Step 4: wheel over the popover steps +-5 and persists immediately.
    const int vol_after_drag = q.fake.volume;
    q.send(WM_MOUSEWHEEL, MAKEWPARAM(0, 120), q.pts(pop_x, q.center_y(track)));
    q.check(q.fake.volume == vol_after_drag + 5, "4-wheel", "wheel up +5");
    q.send(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-120)), q.pts(pop_x, q.center_y(track)));
    q.check(q.fake.volume == vol_after_drag, "4-wheel", "wheel down -5");
    q.check(q.paint_png(out_dir + L"\\qa-vol-05-wheel.png"), "4-wheel", "png");

    // Step 5: click the speaker while open -> mute, popover stays open.
    q.click_at(spk_x, spk_y);
    q.check(q.fake.toggle_mute_calls == 1 && q.fake.volume == 0, "5-mute", "speaker mutes");
    q.check(q.st.volume_popover_open, "5-mute", "popover stays open on mute");
    q.check(q.paint_png(out_dir + L"\\qa-vol-06-muted.png"), "5-mute", "png");
    q.click_at(spk_x, spk_y);
    q.check(q.fake.toggle_mute_calls == 2 && q.fake.volume == vol_after_drag, "5-mute",
            "speaker again restores volume");

    // Step 6: Esc closes only the popover; the panel survives.
    q.send(WM_KEYDOWN, VK_ESCAPE, 0);
    q.check(!q.st.volume_popover_open && !q.st.done, "6-esc", "Esc closes popover only");
    q.check(q.paint_png(out_dir + L"\\qa-vol-07-after-esc.png"), "6-esc", "png");

    // Step 7: reopen, then a click outside closes only the popover.
    q.click_at(spk_x, spk_y);
    q.check(q.st.volume_popover_open, "7-outside", "reopen");
    const int out_x = q.st.rc_header_title.left + 4;
    const int out_y = q.center_y(q.st.rc_header_title);
    q.send(WM_LBUTTONDOWN, MK_LBUTTON, q.pts(out_x, out_y));
    q.check(!q.st.volume_popover_open && !q.st.done, "7-outside",
            "click outside closes popover only");
    q.check(q.fake.toggle_mute_calls == 2, "7-outside", "outside click activates nothing");
    q.check(q.paint_png(out_dir + L"\\qa-vol-08-outside.png"), "7-outside", "png");

    // Step 8: Esc with the popover closed asks to close the panel (state
    // asserted here; the posted WM_CLOSE is never pumped in this process).
    q.send(WM_KEYDOWN, VK_ESCAPE, 0);
    q.check(q.st.done, "8-esc-panel", "Esc closed asks panel close");

    // Step 9: identity with/without dev mode (production behavior unchanged
    // when dev is off) + real App volume cap in dev (no init, no audio
    // start; the only write lands in the DEV config folder).
    lm_set_dev_mode(false);
    q.check(std::wstring(lm_data_folder_name()) == L"LightMusic", "9-identity",
            "no-dev folder leaf is prod");
    q.check(MainWindow::window_title() == std::wstring(L"LightMusic v" LIGHTMUSIC_VERSION_WIDE),
            "9-identity", "no-dev title has no DEV suffix");
    q.check(std::wstring(MainWindow::class_name()) == L"LightMusic.MainWindow", "9-identity",
            "no-dev class is prod class");
    lm_set_dev_mode(true);
    q.check(std::wstring(lm_data_folder_name()) == L"LightMusic-DEV", "9-identity",
            "dev folder leaf isolated");
    q.check(MainWindow::window_title().find(L"(DEV)") != std::wstring::npos, "9-identity",
            "dev title carries (DEV)");
    q.check(std::wstring(MainWindow::class_name()) == L"LightMusic-DEV.MainWindow", "9-identity",
            "dev class isolated");
    {
        App app;
        app.set_volume(90, true);
        q.check(app.settings().volume == 1, "9-volcap", "dev set_volume(90) caps at 1");
        app.set_volume(0, true);
        q.check(app.settings().volume == 0, "9-volcap", "dev volume 0 reachable");
        app.toggle_mute();
        q.check(app.settings().volume == 1, "9-volcap", "dev mute-restore caps at 1");
    }

    DestroyWindow(hwnd); // direct: queued WM_CLOSE posts die with the window
    std::printf("QA_DONE failures=%d toggle_mute=%d set_calls=%d\n", q.failures,
                q.fake.toggle_mute_calls, static_cast<int>(q.fake.set_calls.size()));
    return q.failures == 0 ? 0 : 1;
}
