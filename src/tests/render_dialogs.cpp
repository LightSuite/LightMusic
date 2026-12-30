// Dialogs render mode (tests executable only): paints the real Options
// dialog code (unity-included below) with fake in-memory settings into PNG
// files. No window is created and no user data is touched: the settings are
// built in memory, association/shortcut flags are fake booleans (the real
// registry/shell refreshers are never called), and load_theme only reads
// the Windows theme/accent. Output goes only to out_dir.
//
// Options is the only dialog of the requested set that lives in LightMusic
// (presets/recordings/mixer/recorder-setup are LightAPO windows and are not
// present under src\ui here), so this TU covers Options only.
#include "../ui/dialog_component.h"
#include "../ui/options_dialog.cpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <unordered_set>
#include <vector>

namespace {

struct FakeCase {
    const wchar_t* name;
    AppSettings settings;
    std::array<bool, kAssocCount> assoc{};
    bool shortcut_start = false;
    bool shortcut_desktop = false;
    bool startup = false;
    bool assoc_busy = false;
    ProfilePhase profile_phase = ProfilePhase::Idle;
    const wchar_t* profile_status = L"";
    const wchar_t* profile_detail = L"";
    int profile_spin = 0;
};

AppSettings base_settings()
{
    AppSettings s;
    s.theme_mode = 1;
    s.log_volume = true;
    s.fade_enabled = true;
    s.fade_seconds = 5;
    s.autoplay_youtube = true;
    s.sort_numbered_first = true;
    s.tray_enabled = true;
    s.cue_import_mode = 1;
    s.replaygain_enabled = true;
    s.replaygain_default_db = -2.5;
    s.replaygain_analyse_on_fly = true;
    s.replaygain_preamp_analyse_db = -1.0;
    s.replaygain_use_tags = true;
    s.replaygain_preamp_tags_db = 1.5;
    s.replaygain_album_source = false;
    s.zoom_percent = 100;
    return s;
}

std::vector<FakeCase> fake_cases()
{
    std::vector<FakeCase> cases;

    {
        FakeCase c{ L"normal", base_settings(), {}, true, false };
        c.assoc = { true, true, false, true, false, false, true, false, false, true };
        cases.push_back(c);
    }
    {
        // Disabled state: ReplayGain off greys its dependent rows.
        FakeCase c{ L"rg-disabled", base_settings(), {}, false, false };
        c.settings.replaygain_enabled = false;
        c.settings.fade_enabled = false;
        c.settings.log_volume = false;
        c.settings.autoplay_youtube = false;
        c.assoc = { true, false, true, false, true, false, true, false, true, false };
        cases.push_back(c);
    }
    {
        // Empty/default state: every toggle off, no format associated.
        FakeCase c{ L"empty", AppSettings{}, {}, false, false };
        c.settings.theme_mode = 1;
        c.settings.cue_import_mode = 0;
        c.settings.sort_numbered_first = false;
        c.settings.tray_enabled = false;
        c.assoc.fill(false);
        cases.push_back(c);
    }
    {
        // Extremes: longest numeric edit values, zoom max, all associated.
        FakeCase c{ L"extremes", base_settings(), {}, true, true };
        c.settings.zoom_percent = 110;
        c.settings.fade_seconds = 30;
        c.settings.replaygain_default_db = -30.0;
        c.settings.replaygain_preamp_analyse_db = 30.0;
        c.settings.replaygain_preamp_tags_db = 12.5;
        c.settings.replaygain_album_source = true;
        c.settings.cue_import_mode = 2;
        c.assoc.fill(true);
        c.startup = true;
        cases.push_back(c);
    }
    {
        // Async association apply in progress (rows disabled + status text).
        FakeCase c{ L"assoc-busy", base_settings(), {}, true, false };
        c.assoc = { true, true, false, true, false, false, true, false, false, true };
        c.assoc_busy = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"zoom-min", base_settings(), {}, true, true };
        c.settings.zoom_percent = 90;
        c.settings.fade_seconds = 0;
        c.settings.cue_import_mode = 0;
        c.assoc = { false, false, true, true, false, false, false, true, true, false };
        cases.push_back(c);
    }
    {
        FakeCase c{ L"profile-pending", base_settings(), {}, true, true };
        c.profile_phase = ProfilePhase::Pending;
        c.profile_status = L"Ready: v1.5.20 · 34 plists · 12 roots · 4 radio · 73 YT (7215 items)";
        c.profile_detail = L"Press Apply to import · Discard cancels";
        cases.push_back(c);
    }
    {
        FakeCase c{ L"profile-importing", base_settings(), {}, true, true };
        c.profile_phase = ProfilePhase::Busy;
        c.profile_status = L"Reading profile...";
        c.profile_detail = L"C:\\Users\\Danie\\Documents\\LightMusic-profile.lmprofile";
        c.profile_spin = 7;
        cases.push_back(c);
    }
    return cases;
}

// Minimal PNG writer (stored DEFLATE blocks): enough for inspection
// renders, no encoder dependency. Input pixels are BGRA, top-down.
uint32_t dg_crc32(const uint8_t* data, size_t len)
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

void dg_put_u32(std::vector<uint8_t>& out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void dg_chunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& data)
{
    dg_put_u32(out, static_cast<uint32_t>(data.size()));
    const size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    dg_put_u32(out, dg_crc32(out.data() + crc_start, 4 + data.size()));
}

bool dg_write_png(const std::wstring& path, int w, int h, const uint8_t* bgra, int stride)
{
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
    dg_put_u32(idat, (adler_b << 16) | adler_a);

    std::vector<uint8_t> png = { 137, 80, 78, 71, 13, 10, 26, 10 };
    std::vector<uint8_t> ihdr;
    dg_put_u32(ihdr, static_cast<uint32_t>(w));
    dg_put_u32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8);
    ihdr.push_back(2);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    dg_chunk(png, "IHDR", ihdr);
    dg_chunk(png, "IDAT", idat);
    dg_chunk(png, "IEND", {});

    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f)
        return false;
    const bool ok = std::fwrite(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

bool render_one(const FakeCase& fc, int theme_mode, int dpi, const std::wstring& path)
{
    OptionsState st;
    st.hwnd = nullptr;
    st.theme = load_theme(theme_mode);
    st.dpi = dpi;
    st.working = fc.settings;
    st.working.theme_mode = theme_mode;
    st.fonts = make_ui_fonts(dpi, st.working.zoom_percent);
    st.font_factor = ui_font_scale_from_fonts(st.fonts, dpi);
    st.caption_font = make_ui_font(12, 400, L"Segoe UI Variable Text", dpi);
    st.caption_icon = create_themed_app_icon(st.theme, std::max(16, D_of(&st, 20)));
    st.assoc = fc.assoc;
    st.shortcut_start = fc.shortcut_start;
    st.shortcut_desktop = fc.shortcut_desktop;
    st.startup = fc.startup;
    st.assoc_busy = fc.assoc_busy;
    st.profile_phase = fc.profile_phase;
    st.profile_status = fc.profile_status;
    st.profile_detail = fc.profile_detail;
    st.profile_spin = fc.profile_spin;
    sync_shortcut_settings(&st);
    st.render_w = S_of(&st, kWinW);
    st.render_h = S_of(&st, kWinH) + D_of(&st, kCaptionH);
    layout_dialog(&st);
    const int w = st.render_w;
    const int h = st.render_h;
    if (w <= 0 || h <= 0) {
        if (st.caption_icon)
            DestroyIcon(st.caption_icon);
        return false;
    }

    HDC mem = CreateCompatibleDC(nullptr);
    if (!mem) {
        if (st.caption_icon)
            DestroyIcon(st.caption_icon);
        return false;
    }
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
        if (st.caption_icon)
            DestroyIcon(st.caption_icon);
        return false;
    }
    HGDIOBJ old = SelectObject(mem, dib);
    paint_dialog(&st, mem);

    // Ink-coverage guard: an empty or textless (text_init missing) image
    // must fail loudly instead of passing as a blank PNG.
    const uint32_t* px = reinterpret_cast<const uint32_t*>(bits);
    const uint32_t bg = 0xFF000000u | (static_cast<uint32_t>(GetRValue(st.theme.bg)) << 16) |
                        (static_cast<uint32_t>(GetGValue(st.theme.bg)) << 8) |
                        static_cast<uint32_t>(GetBValue(st.theme.bg));
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    size_t changed = 0;
    std::unordered_set<uint32_t> colors;
    colors.reserve(1024);
    for (size_t i = 0; i < total; ++i) {
        colors.insert(px[i]);
        if (px[i] != bg)
            ++changed;
    }
    bool ok = true;
    if (changed * 100 < total || colors.size() < 16) {
        std::printf("RENDER_FAIL ink %ls changed=%zu/%zu colors=%zu\n", path.c_str(), changed,
                    total, colors.size());
        ok = false;
    }
    ok = ok && dg_write_png(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    if (st.caption_icon)
        DestroyIcon(st.caption_icon);
    return ok;
}

bool finish_preview_png(HDC mem, void* bits, int w, int h, const std::wstring& path)
{
    const uint32_t* px = reinterpret_cast<const uint32_t*>(bits);
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    const uint32_t bg = px[0];
    size_t changed = 0;
    std::unordered_set<uint32_t> colors;
    colors.reserve(1024);
    for (size_t i = 0; i < total; ++i) {
        colors.insert(px[i]);
        if (px[i] != bg)
            ++changed;
    }
    if (changed * 100 < total || colors.size() < 16) {
        std::printf("RENDER_FAIL preview ink %ls changed=%zu/%zu colors=%zu\n", path.c_str(),
                    changed, total, colors.size());
        return false;
    }
    return dg_write_png(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
}

bool render_modal_preview(const DialogPreviewSpec& spec, int theme_mode, int dpi,
                          const std::wstring& path)
{
    const Theme theme = load_theme(theme_mode);
    const int w = dialogui::px(dpi, 560);
    const int h = dialogui::px(dpi, 380);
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
    dialog_render_preview(mem, w, h, theme, dpi, spec);
    const bool ok = finish_preview_png(mem, bits, w, h, path);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    std::printf(ok ? "RENDER_OK %ls\n" : "RENDER_FAIL %ls\n", path.c_str());
    return ok;
}

bool render_picker_preview(int theme_mode, int dpi, const std::wstring& path)
{
    const Theme theme = load_theme(theme_mode);
    const int w = dialogui::px(dpi, 440);
    const int h = dialogui::px(dpi, 540);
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
    picker_render_preview(mem, w, h, theme, dpi, L"Add to playlist",
                          { L"Liked Songs", L"Road Trip 2025", L"Workout Mix",
                            L"Chill Evenings" },
                          L"", true);
    const bool ok = finish_preview_png(mem, bits, w, h, path);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    std::printf(ok ? "RENDER_OK %ls\n" : "RENDER_FAIL %ls\n", path.c_str());
    return ok;
}

struct ModalPreviewCase {
    const wchar_t* name;
    DialogPreviewSpec spec;
};

std::vector<ModalPreviewCase> modal_preview_cases()
{
    std::vector<ModalPreviewCase> cases;
    {
        DialogPreviewSpec s;
        s.kind = 0;
        s.title = L"Rename Playlist";
        s.label = L"Playlist name";
        s.initial = L"Road Trip 2025";
        s.action_label = L"Rename";
        cases.push_back({ L"text", s });
    }
    {
        DialogPreviewSpec s;
        s.kind = 0;
        s.title = L"New YouTube Playlist";
        s.label = L"Playlist name";
        s.action_label = L"Create";
        s.label_as_placeholder = true;
        cases.push_back({ L"new-youtube-playlist", s });
    }
    {
        DialogPreviewSpec s;
        s.kind = 0;
        s.title = L"New Playlist";
        s.label = L"Playlist name";
        s.action_label = L"Create";
        s.has_error = true;
        s.error_text = L"Enter a name.";
        cases.push_back({ L"error-field", s });
    }
    {
        DialogPreviewSpec s;
        s.kind = 1;
        s.title = L"Remove Recent Search";
        s.body = L"Remove this recent search?";
        s.action_label = L"Remove";
        s.destructive = false;
        cases.push_back({ L"confirm", s });
    }
    {
        DialogPreviewSpec s;
        s.kind = 1;
        s.title = L"Delete Playlist";
        s.body = L"Delete playlist \"Road Trip 2025\"?\n\nThe audio files will not be deleted.";
        s.action_label = L"Delete";
        s.destructive = true;
        cases.push_back({ L"destructive", s });
    }
    {
        DialogPreviewSpec s;
        s.kind = 2;
        s.title = L"Import M3U8";
        s.body = L"None of the selected playlists could be imported.";
        s.action_label = L"Close";
        cases.push_back({ L"error", s });
    }
    return cases;
}

} // namespace

int run_dialogs_render(const std::wstring& out_dir, bool full)
{
    // DirectWrite globals are created by text_init(), which only the app
    // entry point calls; without it every text/glyph draw silently no-ops.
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
                out_dir + L"\\dialog_options_" + fc.name + L"_" + v.suffix + L".png";
            if (render_one(fc, v.theme_mode, v.dpi, path)) {
                std::printf("RENDER_OK %ls\n", path.c_str());
                ++written;
            } else {
                std::printf("RENDER_FAIL %ls\n", path.c_str());
                ++failures;
            }
        }
    }
    for (const ModalPreviewCase& mc : modal_preview_cases()) {
        for (int vi = 0; vi < variant_count; ++vi) {
            const Variant& v = variants[vi];
            const std::wstring path =
                out_dir + L"\\dialog_" + mc.name + L"_" + v.suffix + L".png";
            if (render_modal_preview(mc.spec, v.theme_mode, v.dpi, path))
                ++written;
            else
                ++failures;
        }
    }
    for (int vi = 0; vi < variant_count; ++vi) {
        const Variant& v = variants[vi];
        const std::wstring path =
            out_dir + L"\\dialog_picker_" + v.suffix + L".png";
        if (render_picker_preview(v.theme_mode, v.dpi, path))
            ++written;
        else
            ++failures;
    }
    std::printf("RENDER_DONE written=%d failures=%d\n", written, failures);
    return failures == 0 ? 0 : 1;
}
