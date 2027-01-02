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

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "test_util.h"

namespace {

struct FakeCase {
    const wchar_t* name;
    AppSettings settings;
    std::array<bool, kAssocCount> assoc{};
    bool shortcut_start = false;
    bool shortcut_desktop = false;
    bool startup = false;
    bool assoc_busy = false;
    const wchar_t* assoc_note = L"";
    bool shell_integrate = true;
    bool shell_icons = true;
    bool shell_available = true;
    bool shell_busy = false;
    const wchar_t* shell_note = L"";
    ProfilePhase profile_phase = ProfilePhase::Idle;
    const wchar_t* profile_status = L"";
    const wchar_t* profile_detail = L"";
    int profile_spin = 0;
    int page = PAGE_PLAYBACK;
    UpdatePhase update_phase = UpdatePhase::Idle;
    const wchar_t* update_error = L"";
    uint64_t update_received = 0;
    uint64_t update_total = 0;
    int hover_row = 0;
    int pressed_row = 0;
    int profile_hover_button = 0;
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
        FakeCase c{ L"recommendations", base_settings(), {}, true, false };
        c.page = PAGE_RECOMMENDATIONS;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"recommendations-custom", base_settings(), {}, true, false };
        c.page = PAGE_RECOMMENDATIONS;
        c.settings.recommend_custom_balance = true;
        c.settings.recommend_subgenre_pct = 40;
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
        c.page = PAGE_PLAYBACK;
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
        c.page = PAGE_SYSTEM;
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
        c.page = PAGE_APPEARANCE;
        cases.push_back(c);
    }
    {
        // Async association apply in progress (rows disabled + status text).
        FakeCase c{ L"assoc-busy", base_settings(), {}, true, false };
        c.assoc = { true, true, false, true, false, false, true, false, false, true };
        c.assoc_busy = true;
        c.page = PAGE_INTEGRATION;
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
        c.page = PAGE_PROFILE_ABOUT;
        c.profile_status = L"Ready: v1.5.20 · 34 plists · 12 roots · 4 radio · 73 YT (7215 items)";
        c.profile_detail = L"Press Apply to import · Discard cancels";
        cases.push_back(c);
    }
    {
        FakeCase c{ L"profile-importing", base_settings(), {}, true, true };
        c.profile_phase = ProfilePhase::Busy;
        c.page = PAGE_PROFILE_ABOUT;
        c.profile_status = L"Reading profile...";
        c.profile_detail = L"C:\\Users\\Danie\\Documents\\LightMusic-profile.lmprofile";
        c.profile_spin = 7;
        cases.push_back(c);
    }
    {
        // Explorer integration on (installed build available).
        FakeCase c{ L"shell-on", base_settings(), {}, true, false };
        c.shell_available = true;
        c.shell_integrate = true;
        c.shell_icons = true;
        c.page = PAGE_INTEGRATION;
        cases.push_back(c);
    }
    {
        // Explorer integration off + confirmation note for protected default.
        FakeCase c{ L"shell-off", base_settings(), {}, true, false };
        c.shell_available = true;
        c.shell_integrate = false;
        c.shell_icons = false;
        c.assoc_note = L"Registered. Confirm LightMusic in Settings > Default apps.";
        c.page = PAGE_INTEGRATION;
        cases.push_back(c);
    }
    {
        // Portable/dev build without shell package files next to the exe.
        FakeCase c{ L"shell-unavailable", base_settings(), {}, true, false };
        c.shell_available = false;
        c.shell_integrate = false;
        c.shell_icons = false;
        c.page = PAGE_INTEGRATION;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"associations", base_settings(), {}, true, false };
        c.assoc = { true, true, false, true, false, false, true, false, false, true };
        c.assoc_note = L"Registered. Confirm LightMusic in Settings > Default apps.";
        c.page = PAGE_INTEGRATION;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"about", base_settings(), {}, false, false };
        c.page = PAGE_PROFILE_ABOUT;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"profile-done", base_settings(), {}, true, true };
        c.profile_phase = ProfilePhase::Done;
        c.profile_status = L"Profile exported.";
        c.page = PAGE_PROFILE_ABOUT;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"profile-error", base_settings(), {}, true, true };
        c.profile_phase = ProfilePhase::Error;
        c.profile_status = L"Profile import failed.";
        c.page = PAGE_PROFILE_ABOUT;
        cases.push_back(c);
    }
    // Update button states (primary, disabled, descender labels) plus hover
    // on the Profile secondary/primary actions and selected segmented cells.
    {
        FakeCase c{ L"profile-hover", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.profile_hover_button = 1;
        c.hover_row = R_PAGE0 + PAGE_PROFILE_ABOUT;
        c.pressed_row = R_PAGE0 + PAGE_PROFILE_ABOUT;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"profile-hover-primary", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.profile_hover_button = 2;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"update-checking", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.update_phase = UpdatePhase::Checking;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"update-available", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.update_phase = UpdatePhase::Available;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"update-downloading", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.update_phase = UpdatePhase::Downloading;
        c.update_received = 120000;
        c.update_total = 480000;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"update-installing", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.update_phase = UpdatePhase::Installing;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"update-error", base_settings(), {}, true, true };
        c.page = PAGE_PROFILE_ABOUT;
        c.update_phase = UpdatePhase::Error;
        c.update_error = L"Could not reach GitHub.";
        cases.push_back(c);
    }
    {
        FakeCase c{ L"segmented-hover", base_settings(), {}, true, false };
        c.page = PAGE_APPEARANCE;
        c.hover_row = R_THEME_LIGHT;
        c.pressed_row = R_THEME_LIGHT;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"sidebar-hover", base_settings(), {}, true, false };
        c.page = PAGE_SYSTEM;
        c.hover_row = R_PAGE0 + PAGE_PLAYBACK;
        c.pressed_row = R_CUE_ADD;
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

// Vertical-centering guard for button-like labels: the font's cap/x-height
// body (ink rows with meaningful coverage, excluding descender tails) must be
// centered in the control rect. Returns false and prints the measured rows
// when the body center drifts more than one logical px from the box center.
struct CenterMeasure {
    bool ok = false;
    double body_top = 0.0;
    double body_bottom = 0.0;
    double body_center = 0.0;
    double box_center = 0.0;
};

CenterMeasure measure_control_center(const uint32_t* px, int w, const RECT& rect)
{
    CenterMeasure m;
    const int l = std::max<int>(0, rect.left);
    const int t = std::max<int>(0, rect.top);
    const int r = std::min<int>(w, rect.right);
    const int b = rect.bottom;
    if (r - l < 12 || b - t < 10)
        return m;
    // Dominant interior colour = control fill (accent, card, control, hover).
    std::unordered_map<uint32_t, int> counts;
    for (int y = t + 4; y < b - 4; ++y)
        for (int x = l + 6; x < r - 6; ++x)
            ++counts[px[static_cast<size_t>(y) * static_cast<size_t>(w) + x]];
    uint32_t fill = 0;
    int best = -1;
    for (const auto& kv : counts)
        if (kv.second > best) {
            best = kv.second;
            fill = kv.first;
        }
    auto channel = [](uint32_t c, int shift) { return static_cast<int>((c >> shift) & 255); };
    const int fr = channel(fill, 16), fg = channel(fill, 8), fb = channel(fill, 0);
    std::vector<int> ext(static_cast<size_t>(b), 0);
    std::vector<int> ink_counts(static_cast<size_t>(b), 0);
    int max_extent = 0, max_count = 0;
    for (int y = t + 2; y < b - 2; ++y) {
        int min_x = -1, max_x = -1, n = 0;
        for (int x = l + 5; x < r - 5; ++x) {
            const uint32_t c = px[static_cast<size_t>(y) * static_cast<size_t>(w) + x];
            const int d = std::abs(channel(c, 16) - fr) + std::abs(channel(c, 8) - fg) +
                          std::abs(channel(c, 0) - fb);
            if (d > 45) {
                if (min_x < 0)
                    min_x = x;
                max_x = x;
                ++n;
            }
        }
        if (min_x >= 0) {
            ext[static_cast<size_t>(y)] = max_x - min_x + 1;
            ink_counts[static_cast<size_t>(y)] = n;
            max_extent = std::max(max_extent, ext[static_cast<size_t>(y)]);
            max_count = std::max(max_count, n);
        }
    }
    if (max_extent <= 0 || max_count <= 0)
        return m;
    // Body rows: rows with substantial horizontal span AND pixel coverage.
    // Descender tails are both narrow and sparse (only p/g/y strokes), so
    // top..last-body-row = cap/ascender top..baseline, the optical body.
    const int min_extent = std::max(6, max_extent * 35 / 100);
    const int min_count = std::max(4, max_count * 35 / 100);
    int first = -1, last = -1;
    for (int y = t + 2; y < b - 2; ++y) {
        if (ink_counts[static_cast<size_t>(y)] > 0 && first < 0)
            first = y;  // cap/ascender top (narrow apex rows count)
        if (ext[static_cast<size_t>(y)] >= min_extent &&
            ink_counts[static_cast<size_t>(y)] >= min_count)
            last = y;  // baseline: last full-coverage row
    }
    if (first < 0 || last < first)
        return m;
    m.ok = true;
    m.body_top = first;
    m.body_bottom = last;
    m.body_center = (first + last) / 2.0;
    m.box_center = (t + b - 1) / 2.0;
    return m;
}

bool check_centered(const uint32_t* px, int w, const RECT& rect, const std::wstring& label,
                    double tolerance, const wchar_t* path)
{
    const CenterMeasure m = measure_control_center(px, w, rect);
    if (!m.ok)
        return true;  // empty rect / no ink: layout guard owns that case
    if (std::abs(m.body_center - m.box_center) > tolerance) {
        std::printf("RENDER_FAIL center %ls label=\"%ls\" body=[%.0f,%.0f] body_c=%.1f "
                    "box_c=%.1f delta=%+.1f\n",
                    path, label.c_str(), m.body_top, m.body_bottom, m.body_center,
                    m.box_center, m.body_center - m.box_center);
        return false;
    }
    return true;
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
    st.assoc_note = fc.assoc_note;
    st.shell_integrate = fc.shell_integrate;
    st.shell_icons = fc.shell_icons;
    st.shell_available = fc.shell_available;
    st.shell_busy = fc.shell_busy;
    st.shell_note = fc.shell_note;
    st.profile_phase = fc.profile_phase;
    st.profile_status = fc.profile_status;
    st.profile_detail = fc.profile_detail;
    st.profile_spin = fc.profile_spin;
    st.page = fc.page;
    st.update_phase = fc.update_phase;
    st.update_error = fc.update_error;
    st.update_received = fc.update_received;
    st.update_total = fc.update_total;
    st.hover_row = fc.hover_row;
    st.pressed_row = fc.pressed_row;
    st.profile_hover_button = fc.profile_hover_button;
    sync_shortcut_settings(&st);
    st.render_w = S_of(&st, kWinW);
    st.render_h = S_of(&st, kWinH) + D_of(&st, kCaptionH);
    layout_dialog(&st);
    // Layout guard: sidebar pages fit inside the sidebar and hit-test to
    // their own page; no card/row may overflow the fixed dialog.
    bool page_layout_ok = st.pages.size() == OPTION_PAGE_COUNT &&
                          st.sidebar_rect.right > st.sidebar_rect.left &&
                          st.sidebar_rect.bottom <= st.render_h &&
                          st.sidebar_rect.left >= 0;
    for (const PageItem& item : st.pages) {
        page_layout_ok = page_layout_ok && item.hit.right <= st.sidebar_rect.right &&
                         item.hit.left >= st.sidebar_rect.left &&
                         item.hit.bottom <= st.sidebar_rect.bottom &&
                         row_at_point(&st, { (item.hit.left + item.hit.right) / 2,
                                             (item.hit.top + item.hit.bottom) / 2 }) ==
                             R_PAGE0 + item.page;
    }
    if (!page_layout_ok) {
        std::printf("RENDER_FAIL page layout overflow/mismatch page=%d\n", st.page);
        if (st.caption_icon)
            DestroyIcon(st.caption_icon);
        return false;
    }
    for (const Card& card : st.cards) {
        if (card.rect.bottom > st.render_h || card.rect.right > st.render_w) {
            std::printf("RENDER_FAIL layout card %ls overflow bottom=%ld h=%d right=%ld w=%d\n",
                        card.section.c_str(), card.rect.bottom, st.render_h, card.rect.right,
                        st.render_w);
            if (st.caption_icon)
                DestroyIcon(st.caption_icon);
            return false;
        }
    }
    for (const Row& row : st.rows) {
        if (row.hit.bottom > st.render_h || row.hit.right > st.render_w) {
            std::printf("RENDER_FAIL layout row id=%d overflow bottom=%ld h=%d right=%ld w=%d\n",
                        row.id, row.hit.bottom, st.render_h, row.hit.right, st.render_w);
            if (st.caption_icon)
                DestroyIcon(st.caption_icon);
            return false;
        }
    }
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
    // Vertical-centering guard: every button-like label (sidebar page items,
    // segmented cells, Profile Export/Import/Discard/Apply, Update button in
    // all phases, About GitHub button, disabled and hover states) must have
    // its cap/x-height body centered in its control box.
    bool centered_ok = true;
    const double center_tol = std::max(1.5, static_cast<double>(S_of(&st, 1)));
    auto check = [&](const RECT& rect, const std::wstring& label) {
        centered_ok = check_centered(px, w, rect, label, center_tol, path.c_str()) && centered_ok;
    };
    for (const PageItem& item : st.pages)
        check(item.hit, item.label);
    for (const Row& row : st.rows) {
        if (row.kind == RowKind::Profile) {
            const bool pending = st.profile_phase == ProfilePhase::Pending;
            check(row.secondary_rect, pending ? L"Discard" : L"Export...");
            check(row.action_rect, pending ? L"Apply" : L"Import...");
        } else if (row.kind == RowKind::Update) {
            check(row.action_rect, update_button_label(&st));
        } else if (row.kind == RowKind::About) {
            check(row.action_rect, kAboutRepoLabel);
        } else if (row.kind == RowKind::Segmented) {
            for (int i = 0; i < row.id_count; ++i)
                check(row.seg_cells[i], seg_label(row.ids[i]));
        }
    }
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
    bool ok = centered_ok;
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


// ---------------------------------------------------------------------------
// Options action-row layout tests (Profile & Update / About cards).
// Pure layout checks at 100/150/200% DPI, normal, wrap-beside and narrow
// (buttons drop below text) widths.
// ---------------------------------------------------------------------------
void run_options_layout_tests()
{
    if (!text_init()) {
        CHECK(false && "text_init for options layout tests");
        return;
    }
    const int dpis[] = { 96, 144, 192 };
    const int widths[] = { 760, 660, 520 };
    for (int dpi : dpis) {
        for (int width_logical : widths) {
            OptionsState st;
            st.hwnd = nullptr;
            st.theme = load_theme(1);
            st.dpi = dpi;
            st.working = base_settings();
            st.working.theme_mode = 1;
            st.fonts = make_ui_fonts(dpi, 100);
            st.font_factor = ui_font_scale_from_fonts(st.fonts, dpi);
            st.caption_font = make_ui_font(12, 400, L"Segoe UI Variable Text", dpi);
            st.page = PAGE_PROFILE_ABOUT;
            sync_shortcut_settings(&st);
            st.render_w = S_of(&st, width_logical);
            st.render_h = S_of(&st, 560) + MulDiv(36, dpi, 96);
            layout_dialog(&st);
            auto S = [&](int v) { return S_of(&st, v); };
            const Card* pcard = nullptr;
            const Card* acard = nullptr;
            for (const Card& c : st.cards) {
                if (c.section == L"PROFILE & UPDATE") pcard = &c;
                if (c.section == L"ABOUT & CREDITS") acard = &c;
            }
            CHECK(pcard != nullptr);
            CHECK(acard != nullptr);
            const Row* prow = nullptr;
            const Row* urow = nullptr;
            const Row* arow = nullptr;
            for (const Row& r : st.rows) {
                if (r.kind == RowKind::Profile) prow = &r;
                if (r.kind == RowKind::Update) urow = &r;
                if (r.kind == RowKind::About) arow = &r;
            }
            CHECK(prow != nullptr);
            CHECK(urow != nullptr);
            CHECK(arow != nullptr);
            if (!pcard || !acard || !prow || !urow || !arow)
                continue;
            const int card_inner_l = pcard->rect.left + S(16);
            const int card_inner_r = pcard->rect.right - S(16);
            // Card padding 16 and section header inside the card.
            CHECK(pcard->header_rect.left == card_inner_l);
            CHECK(pcard->header_rect.right == card_inner_r);
            CHECK(pcard->header_rect.top == pcard->rect.top + S(16));
            CHECK(acard->header_rect.left == acard->rect.left + S(16));
            CHECK(acard->header_rect.top == acard->rect.top + S(16));

            auto inside = [](const RECT& r, const RECT& box) {
                return r.left >= box.left && r.right <= box.right &&
                       r.top >= box.top && r.bottom <= box.bottom;
            };
            // Buttons: equal height 32, min width 96, right edges aligned.
            const RECT action_btns[] = { prow->action_rect, urow->action_rect,
                                         arow->action_rect };
            for (const RECT& b : action_btns) {
                CHECK(b.bottom - b.top == S(32));
                CHECK(b.right - b.left >= S(96));
                CHECK(b.right == card_inner_r);  // action column right edges aligned
            }
            const RECT& sec = prow->secondary_rect;
            CHECK(sec.bottom - sec.top == S(32));
            CHECK(sec.right - sec.left >= S(96));
            CHECK(prow->action_rect.left - sec.right == S(8));
            CHECK(sec.left < prow->action_rect.left);
            // Nothing outside its card.
            CHECK(inside(prow->hit, pcard->rect));
            CHECK(inside(urow->hit, pcard->rect));
            CHECK(inside(arow->hit, acard->rect));
            CHECK(inside(prow->secondary_rect, pcard->rect));
            CHECK(inside(prow->action_rect, pcard->rect));
            CHECK(inside(urow->action_rect, pcard->rect));
            CHECK(inside(arow->action_rect, acard->rect));
            CHECK(inside(arow->credit1, acard->rect));
            // Text block starts at the card padding, wrapped line rects stay
            // inside the block and never overlap the buttons.
            for (const Row* r : { prow, urow, arow }) {
                CHECK(r->text_block.left == card_inner_l);
                CHECK(!r->label_lines.empty());
                CHECK(!r->desc_lines.empty());
                CHECK(static_cast<int>(r->label_line_rects.size()) ==
                      static_cast<int>(r->label_lines.size()));
                CHECK(static_cast<int>(r->desc_line_rects.size()) ==
                      static_cast<int>(r->desc_lines.size()));
                for (const RECT& lr : r->label_line_rects)
                    CHECK(inside(lr, r->text_block));
                for (const RECT& lr : r->desc_line_rects)
                    CHECK(inside(lr, r->text_block));
                RECT row_btns[2] = { r->action_rect, r->action_rect };
                int nb = 1;
                if (r == prow) {
                    row_btns[0] = prow->secondary_rect;
                    row_btns[1] = prow->action_rect;
                    nb = 2;
                }
                for (int i = 0; i < nb; ++i) {
                    const RECT& b = row_btns[i];
                    if (!r->buttons_below) {
                        CHECK(r->text_block.right <= b.left);
                        CHECK(b.left - r->text_block.right >= S(12));
                        const double bc = (b.top + b.bottom) / 2.0;
                        const double tc = (r->text_block.top + r->text_block.bottom) / 2.0;
                        CHECK(std::abs(bc - tc) <= 1.0);
                    } else {
                        CHECK(b.top >= r->text_block.bottom + S(12));
                        CHECK(b.left >= r->text_block.left);
                    }
                }
                if (r->buttons_below) {
                    CHECK(r->hit.bottom - r->hit.top >=
                          (r->text_block.bottom - r->text_block.top) + S(12) + S(32));
                }
            }
            // Equal 16 px space above and below the divider.
            CHECK(st.separators.size() == 1);
            if (!st.separators.empty()) {
                const RECT& sep = st.separators.front();
                CHECK(sep.top - prow->hit.bottom == S(16));
                CHECK(urow->hit.top - sep.bottom == S(16));
                CHECK(sep.top - prow->hit.bottom == urow->hit.top - sep.bottom);
                CHECK(sep.left == card_inner_l);
                CHECK(sep.right == card_inner_r);
            }
            // Content-derived card heights.
            CHECK(pcard->rect.bottom == urow->hit.bottom + S(16));
            CHECK(acard->rect.top == pcard->rect.bottom + S(10));
            CHECK(!arow->credit_lines.empty());
            CHECK(static_cast<int>(arow->credit_line_rects.size()) ==
                  static_cast<int>(arow->credit_lines.size()));
            for (const RECT& cr : arow->credit_line_rects) {
                CHECK(cr.left == card_inner_l);
                CHECK(cr.right == card_inner_r);
                CHECK(cr.top >= arow->hit.bottom + S(10));
                CHECK(inside(cr, acard->rect));
            }
            CHECK(arow->credit_line_rects.back().bottom + S(16) == acard->rect.bottom);
            CHECK(acard->rect.bottom <= st.render_h);
            CHECK(pcard->rect.right <= st.render_w);

            // Narrow behaviour: 660 logical wraps beside buttons; 520 drops
            // the buttons below the text in every action row.
            if (width_logical == 660) {
                CHECK(!prow->buttons_below);
                CHECK(!urow->buttons_below);
                CHECK(!arow->buttons_below);
                CHECK(prow->desc_lines.size() >= 2);
            }
            if (width_logical == 520) {
                CHECK(prow->buttons_below);
                CHECK(urow->buttons_below);
                CHECK(arow->buttons_below);
            }
            if (std::getenv("LM_LAYOUT_DUMP")) {
                std::printf("LAYOUT dpi=%d w=%d card=PROFILE [%ld,%ld,%ld,%ld] "
                            "text=[%ld,%ld,%ld,%ld] export=[%ld,%ld,%ld,%ld] "
                            "import=[%ld,%ld,%ld,%ld] sep_y=%ld update=[%ld,%ld,%ld,%ld] "
                            "update_btn=[%ld,%ld,%ld,%ld] below=%d/%d/%d lines=%zu/%zu\n",
                            dpi, width_logical, pcard->rect.left, pcard->rect.top,
                            pcard->rect.right, pcard->rect.bottom, prow->text_block.left,
                            prow->text_block.top, prow->text_block.right,
                            prow->text_block.bottom, prow->secondary_rect.left,
                            prow->secondary_rect.top, prow->secondary_rect.right,
                            prow->secondary_rect.bottom, prow->action_rect.left,
                            prow->action_rect.top, prow->action_rect.right,
                            prow->action_rect.bottom,
                            st.separators.empty() ? -1 : st.separators.front().top,
                            urow->hit.left, urow->hit.top, urow->hit.right,
                            urow->hit.bottom, urow->action_rect.left, urow->action_rect.top,
                            urow->action_rect.right, urow->action_rect.bottom,
                            prow->buttons_below ? 1 : 0, urow->buttons_below ? 1 : 0,
                            arow->buttons_below ? 1 : 0, prow->desc_lines.size(),
                            urow->desc_lines.size());
                std::printf("LAYOUT about=[%ld,%ld,%ld,%ld] text=[%ld,%ld,%ld,%ld] "
                            "github=[%ld,%ld,%ld,%ld] credits=%zu bottom=%ld\n",
                            acard->rect.left, acard->rect.top, acard->rect.right,
                            acard->rect.bottom, arow->text_block.left, arow->text_block.top,
                            arow->text_block.right, arow->text_block.bottom,
                            arow->action_rect.left, arow->action_rect.top,
                            arow->action_rect.right, arow->action_rect.bottom,
                            arow->credit_lines.size(), acard->rect.bottom);
            }
        }
    }
    // Status behaviour: completion status adds one line to Profile only in
    // Done/Error; Pending/Busy keep it hidden.
    {
        struct Metrics {
            bool found = false;
            int extra = -1;
            int hit_bottom = 0;
            int progress_bottom = 0;
            int progress_top = 0;
            int card_bottom = 0;
        };
        auto metrics = [](ProfilePhase phase, const wchar_t* status) {
            OptionsState st;
            st.hwnd = nullptr;
            st.theme = load_theme(1);
            st.dpi = 96;
            st.fonts = make_ui_fonts(96, 100);
            st.font_factor = ui_font_scale_from_fonts(st.fonts, 96);
            st.caption_font = make_ui_font(12, 400, L"Segoe UI Variable Text", 96);
            st.working = base_settings();
            st.page = PAGE_PROFILE_ABOUT;
            st.render_w = 760;
            st.render_h = 596;
            st.profile_phase = phase;
            st.profile_status = status ? status : L"";
            layout_dialog(&st);
            Metrics m;
            for (const Row& r : st.rows) {
                if (r.kind == RowKind::Profile) {
                    m.found = true;
                    m.extra = static_cast<int>(r.extra_lines.size());
                    m.hit_bottom = r.hit.bottom;
                    m.progress_top = r.progress_rect.top;
                    m.progress_bottom = r.progress_rect.bottom;
                }
            }
            for (const Card& c : st.cards)
                if (c.section == L"PROFILE & UPDATE")
                    m.card_bottom = c.rect.bottom;
            return m;
        };
        const Metrics idle = metrics(ProfilePhase::Idle, L"Profile exported.");
        const Metrics pending = metrics(ProfilePhase::Pending, L"Profile exported.");
        const Metrics busy = metrics(ProfilePhase::Busy, L"Profile exported.");
        const Metrics done = metrics(ProfilePhase::Done, L"Profile exported.");
        const Metrics err = metrics(ProfilePhase::Error, L"Profile import failed.");
        CHECK(idle.found && idle.extra == 0);
        CHECK(pending.found && pending.extra == 0);
        CHECK(busy.found && busy.extra == 0);
        CHECK(done.found && done.extra == 1);
        CHECK(err.found && err.extra == 1);
        CHECK(done.hit_bottom > idle.hit_bottom);
        CHECK(done.card_bottom > idle.card_bottom);
        CHECK(busy.progress_bottom > busy.progress_top);
        CHECK(idle.progress_bottom == 0);
    }
}