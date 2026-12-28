// Windowless UX flow QA (tests executable only): shared fixtures/helpers.
#include "qa_ux_common.h"
#include "test_png.h"

namespace qaux {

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
// Paint assertion (PNG writer + ink stats are shared in test_png.h / render_guard.h)
// ---------------------------------------------------------------------------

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
    const RenderInkStats ink = render_measure_ink(reinterpret_cast<const uint8_t*>(bits), w, h, w * 4);
    bool ok = false;
    if (!ink.empty() && text_guard.ok()) {
        ok = write_png_bgra_gdiplus(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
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
               const wchar_t* playlist_title)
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

void qa_rclick(MainWindow& mw, POINT pt, const wchar_t* pick)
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

// RECENT sections are collapsed by default in the sidebar; tests that probe
// recent-search rows must expand the active tab's section first.
void expand_recent_section(MainWindow& mw)
{
    for (const auto& row : mw.sidebar_.visible_rows_) {
        if (static_cast<int>(row.type) == SR_SectionRecent) {
            const POINT pt{ row.rect.left + 80, (row.rect.top + row.rect.bottom) / 2 };
            qa_click(mw, pt, false, false);
            mw.layout();
            return;
        }
    }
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
    s += " | Add to YouTube Playlist > (Liked Songs, Synth Mix 2025, My Local List, MTV 2000 Hits, ---, New Playlist...)";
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
    s += " | Add to YouTube Playlist > (Liked Songs, Synth Mix 2025, My Local List, MTV 2000 Hits, ---, New Playlist...)";
    s += " / Go to song / Share > (Copy Link)";
    return s;
}

int sidebar_origin_click_row(MainWindow& mw, int want_type, size_t playlist,
                             bool check_playlist)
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

int sidebar_row_of_type(MainWindow& mw, int type_int, int occurrence)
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

SidebarMark sidebar_mark_state(MainWindow& mw, SidebarSelection::Kind kind, size_t playlist,
                               size_t root, size_t child, size_t youtube)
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

bool click_crumb(Fixture& f, size_t index, const wchar_t* expected_text)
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
    s += " | Add to YouTube Playlist > (Liked Songs, Synth Mix 2025, My Local List, MTV 2000 Hits, ---, New Playlist...)";
    s += " / Go to song / Share > (Copy Link) / Remove from Queue";
    return s;
}

std::string queue_radio_expected(bool liked)
{
    return std::string("Play / ") + (liked ? "Remove from Liked Radios" : "Add to Liked Radios") +
           " / Go to song / Share > (Copy Stream URL) / Remove from Queue";
}

// ---------------------------------------------------------------------------
// Fixture with fake App state
// ---------------------------------------------------------------------------

Fixture::Fixture(bool use_long)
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

void Fixture::paint(const char* step, const wchar_t* suffix)
{
    mw.layout();
    const std::wstring path = g_out_dir + L"\\" + suffix;
    const bool ok = qa_paint_current(mw, path);
    qc(step, ok, "png=" + to_utf8(path));
}

void Fixture::setup_youtube_song_search()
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

void Fixture::setup_youtube_playlist_search()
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

std::vector<Track> Fixture::fake_radio_search_tracks()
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

void Fixture::setup_radio_search()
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

void Fixture::simulate_unsaved_playlist_preview()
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

void Fixture::set_player_state(PlayerState state, double position, double duration)
{
    if (!app.player_.impl_)
        return;
    std::lock_guard<std::mutex> lk(app.player_.impl_->m_);
    app.player_.impl_->state_ = state;
    app.player_.impl_->position_ = position;
    app.player_.impl_->duration_ = duration;
}

std::vector<std::wstring> Fixture::queue_paths() const
{
    std::vector<std::wstring> paths;
    for (size_t i = 0; i < app.queue_.size(); ++i) {
        const Track* t = app.queue_.track_at(i);
        paths.push_back(t ? t->path : std::wstring());
    }
    return paths;
}

int Fixture::playlist_index(const wchar_t* name) const
{
    for (size_t i = 0; i < app.saved_playlists().size(); ++i) {
        if (app.saved_playlists()[i].name == name)
            return static_cast<int>(i);
    }
    return -1;
}

int Fixture::yt_index(const wchar_t* id) const
{
    for (size_t i = 0; i < app.youtube_playlists().size(); ++i) {
        if (app.youtube_playlists()[i].id == id)
            return static_cast<int>(i);
    }
    return -1;
}

} // namespace qaux
