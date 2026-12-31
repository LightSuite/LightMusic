// Main-window render mode (tests executable only): paints the real
// MainWindow code (linked from the app TU set, see build-incremental.ps1)
// with fake in-memory state into PNG files. No window is created, App::init
// is never called (no settings load, no scan, no workers beyond the view
// objects' own idle artwork pools), all track paths are fake/non-existent,
// and output goes only to out_dir.
//
// State injection uses the classic tests-only `#define private public`
// poke: App/MainWindow expose no public data seam for paint/layout (the
// production extraction would be a snapshot-struct refactor touching every
// app_-> read in layout/paint). Production code is unchanged.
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
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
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

#define private public
#include "app.h"
#undef private

#include "platform/util.h"

#include <filesystem>

namespace {

Track fake_track(int n, const wchar_t* title, const wchar_t* artist,
                 const wchar_t* album, const wchar_t* ext, double duration_sec,
                 uint32_t bitrate_kbps, uint64_t file_size)
{
    Track t;
    wchar_t path[128];
    swprintf(path, 128, L"C:\\__lm_render__\\music\\%02d - %s.%s", n, title, ext);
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
        fake_track(8, L"Caf\x00E9\x00B3 Sessions", L"S\x00E9lune", L"Live at the Blue Note", L"flac", 421.0, 980, 51200000),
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
        fake_track(1, L"Some Extremely Long Track Title That Keeps Going 2025 Remastered Extended Club Mix",
                   L"A Very Long Artist Name Featuring Another Artist And Someone Else Entirely",
                   L"The Album Title That Also Exceeds The Available Column Width By Far (Deluxe Edition)", L"mp3", 7543.0, 320, 290000000),
        fake_track(2, L"Another Exceptionally Long Song Title With Parenthetical Subtitle (feat. Guest Vocalist) [2025 Remix]",
                   L"Short Artist", L"Short Album", L"flac", 312.0, 950, 38000000),
        fake_track(3, L"A", L"B", L"C", L"mp3", 61.0, 128, 2400000),
        fake_track(4, L"AAAAAAAAAA BBBBBBBBBB CCCCCCCCCC DDDDDDDDDD EEEEEEEEEE FFFFFFFFFF GGGGGGGGGG",
                   L"XXXXXXXXXXXXXXXXXXXX YYYYYYYYYYYYYYYYYYYY ZZZZZZZZZZZZZZZZZZZZ", L"Album", L"ogg", 180.0, 256, 7000000),
    };
}

struct FakeCase {
    const wchar_t* name;
    bool player_mode = false;
    bool scanning = false;
    int volume = 55;
    std::vector<Track> library{};
    std::vector<Track> queue{};
    int queue_current = -1;
    bool with_roots = true;
    int select_row = -1; // visible-list row after sort, -1 = none
    bool youtube_view = false;
    bool youtube_home = false;
    bool home_loading = false;
    bool shuffle_queue = false;
    bool shuffle = false;
    int repeat_mode = 0;
    int hover_transport = 0;   // TransportControl enum value
    int pressed_transport = 0; // TransportControl enum value
    std::wstring youtube_query;
    int recommended = 0;
    bool recommended_enabled = true;
    bool liked_view = false;
    int hover_playlist_row = -1;
    int hover_autoplay_row = -1;
    int hover_action = 0; // 0 none, 1 save, 2 add-to-queue
    int hover_action_row = -1;
    bool hover_action_autoplay = false;
};

std::vector<FakeCase> fake_cases()
{
    std::vector<FakeCase> cases;
    const std::vector<Track> lib = populated_library();
    const std::vector<Track> lng = long_library();

    {
        FakeCase c{ L"library-populated" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 6);
        c.queue_current = 1;
        c.select_row = 2;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"library-empty" };
        c.volume = 80;
        c.with_roots = false;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"library-scanning" };
        c.volume = 80;
        c.scanning = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"library-long" };
        c.library = lng;
        c.queue.assign(lng.begin(), lng.begin() + 4);
        c.queue_current = 0;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"library-vol0" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 6);
        c.queue_current = 1;
        c.volume = 0;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"library-vol100" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 6);
        c.queue_current = 1;
        c.volume = 100;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"player-populated" };
        c.player_mode = true;
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 6);
        c.queue_current = 1;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"player-long" };
        c.player_mode = true;
        c.library = lng;
        c.queue.assign(lng.begin(), lng.begin() + 4);
        c.queue_current = 0;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"player-empty" };
        c.player_mode = true;
        c.volume = 80;
        c.with_roots = false;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"youtube-search-empty" };
        c.library = lib;
        c.youtube_view = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"youtube-search-text" };
        c.library = lib;
        c.youtube_view = true;
        c.youtube_query = L"Disturbed music";
        cases.push_back(c);
    }
    {
        FakeCase c{ L"youtube-home" };
        c.library = lib;
        c.youtube_home = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"youtube-home-loading" };
        c.library = lib;
        c.youtube_home = true;
        c.home_loading = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"queue-shuffle" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 6);
        c.queue_current = 2;
        c.shuffle_queue = true;
        c.recommended = 2;
        c.recommended_enabled = true;
        cases.push_back(c);
    }
    {
        // Transport toggle states: shuffle active+hover, repeat active+pressed,
        // queue active at rest (compact circular contours).
        FakeCase c{ L"transport-toggles-active" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 6);
        c.queue_current = 1;
        c.shuffle = true;
        c.repeat_mode = 1;
        c.hover_transport = static_cast<int>(TransportControl::Shuffle);
        c.pressed_transport = static_cast<int>(TransportControl::Repeat);
        cases.push_back(c);
    }
    {
        FakeCase c{ L"recommended-on" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 1);
        c.queue_current = 0;
        c.recommended = 20;
        c.recommended_enabled = true;
        cases.push_back(c);
    }
    {
        FakeCase c{ L"recommended-off" };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 1);
        c.queue_current = 0;
        c.recommended = 20;
        c.recommended_enabled = false;
        cases.push_back(c);
    }
    {
        // Main-list trailing "Recommended for you" section in Liked Songs.
        FakeCase c{ L"liked-recommended" };
        c.library = lib;
        c.liked_view = true;
        c.recommended = 3;
        c.recommended_enabled = true;
        cases.push_back(c);
    }
    auto add_queue_actions_case = [&](const wchar_t* name, int hover_row,
                                      int hover_auto, int action, int action_row,
                                      bool action_autoplay) {
        FakeCase c{ name };
        c.library = lib;
        c.queue.assign(lib.begin(), lib.begin() + 2);
        c.queue_current = 0;
        c.recommended = 2;
        c.recommended_enabled = true;
        c.hover_playlist_row = hover_row;
        c.hover_autoplay_row = hover_auto;
        c.hover_action = action;
        c.hover_action_row = action_row;
        c.hover_action_autoplay = action_autoplay;
        cases.push_back(c);
    };
    // Four queue-action states: rest (hidden buttons + always-visible saved
    // marks), my-queue row hover (save only), recommended row hover (add +
    // save), and button hover (own radius-6 background + tooltip).
    add_queue_actions_case(L"queue-actions-rest", -1, -1, 0, -1, false);
    add_queue_actions_case(L"queue-actions-myqueue-hover", 1, -1, 0, -1, false);
    add_queue_actions_case(L"queue-actions-recommended-hover", -1, 0, 0, -1, false);
    add_queue_actions_case(L"queue-actions-button-hover", -1, 0, 2, 0, true);
    return cases;
}

// Minimal PNG writer (stored DEFLATE blocks), same as the tray pilot.
// Input pixels are BGRA, top-down.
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
    png_put_u32(idat, (adler_b << 16) | adler_a);

    std::vector<uint8_t> png = { 137, 80, 78, 71, 13, 10, 26, 10 };
    std::vector<uint8_t> ihdr;
    png_put_u32(ihdr, static_cast<uint32_t>(w));
    png_put_u32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8);
    ihdr.push_back(2);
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

struct InkStats {
    double nonbg_ratio = 0.0; // pixels differing from the bg corner color
    long long text_pixels = 0; // pixels far from bg luminance (either polarity)
    long long distinct = 0; // distinct sampled colors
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
                // Small linear-probe set: distinctness only needs a floor.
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

bool render_one(const FakeCase& fc, int theme_mode, int dpi, const std::wstring& path)
{
    App app;
    MainWindow mw;

    app.theme_ = load_theme(theme_mode);
    app.settings_ = AppSettings{};
    app.settings_.player_mode = fc.player_mode;
    app.settings_.volume = fc.volume;
    app.settings_.playlist_sidebar = true;
    app.settings_.autoplay_youtube = fc.recommended_enabled;
    if (fc.with_roots)
        app.settings_.library_roots = { L"C:\\__lm_render__\\music" };
    app.scan_active_ = fc.scanning;

    app.library_.set_tracks(std::vector<Track>(fc.library));
    app.queue_.set_items(fc.queue, fc.queue_current);
    if (fc.shuffle_queue || fc.shuffle) {
        app.settings_.shuffle = true;
        app.queue_.set_shuffle(true);
    }
    if (fc.repeat_mode != 0) {
        app.settings_.repeat_mode = fc.repeat_mode;
        app.queue_.set_repeat(static_cast<RepeatMode>(fc.repeat_mode));
    }
    if (fc.recommended > 0) {
        app.recommended_.clear();
        for (int i = 0; i < fc.recommended; ++i) {
            Track t = fake_track(100 + i,
                                 (L"Recommended track " + std::to_wstring(i + 1)).c_str(),
                                 L"Recommended Artist", L"Mix", L"webm", 213.0, 0, 0);
            t.path = L"yt:rec" + std::to_wstring(i);
            app.recommended_.push_back(t);
        }
        app.autoplay_seed_title_ = L"Seed track";
    }
    if (!fc.library.empty()) {
        SavedPlaylist liked;
        liked.name = kLikedSongsName;
        liked.tracks = { fc.library[0], fc.library[2] };
        if (fc.recommended >= 2) {
            Track saved_rec = fake_track(101, L"Recommended track 2", L"Recommended Artist",
                                         L"Mix", L"webm", 213.0, 0, 0);
            saved_rec.path = L"yt:rec1";
            liked.tracks.push_back(saved_rec);
        }
        SavedPlaylist road;
        road.name = L"Road Trip 2025";
        road.tracks = { fc.library[1] };
        app.saved_playlists_ = { liked, road };
    }
    app.recompute_view();
    app.update_current_row();
    if (fc.liked_view) {
        app.open_saved_playlist(0); // Liked Songs
        app.update_current_row();
    }
    if (fc.youtube_view) {
        app.view_mode_ = ViewMode::YouTubeSearch;
        app.youtube_query_ = fc.youtube_query;
        if (!fc.youtube_query.empty()) {
            app.youtube_search_title_ = fc.youtube_query;
            for (int i = 0; i < 25; ++i) {
                YouTubeEntry entry;
                entry.id = L"searchVid" + std::to_wstring(1000 + i);
                entry.title = (L"Search Song " + std::to_wstring(i + 1)).c_str();
                entry.channel = L"Search Channel";
                entry.duration_sec = 180.0 + i;
                app.youtube_search_tracks_.push_back(
                    youtube_entry_to_track(entry, std::wstring()));
            }
            app.youtube_search_shown_ = 25;
            app.recompute_view();
        }
    }
    if (fc.youtube_home) {
        YouTubePlaylist liked;
        liked.id = kYouTubeLikedPlaylistId;
        liked.url = kYouTubeLocalPlaylistUrl;
        liked.title = kLikedSongsName;
        YouTubePlaylist home;
        home.id = kYouTubeHomePlaylistId;
        home.url = kYouTubeLocalPlaylistUrl;
        home.title = kYouTubeHomeName;
        for (int i = 0; i < 6; ++i) {
            YouTubeEntry entry;
            entry.id = L"homeVid" + std::to_wstring(1000 + i);
            entry.title = (L"Recommended track " + std::to_wstring(i + 1)).c_str();
            entry.channel = L"Recommended Artist";
            entry.duration_sec = 200.0 + i;
            home.entries.push_back(entry);
        }
        app.youtube_playlists_ = { liked, home };
        app.youtube_playlist_index_ = 1;
        app.view_mode_ = ViewMode::YouTubePlaylist;
        app.ensure_youtube_library(1);
        app.recompute_view();
        if (fc.home_loading)
            app.youtube_home_fetch_ = std::make_shared<App::YouTubeHomeFetch>();
    }

    const int w = MulDiv(1120, dpi, 96);
    const int h = MulDiv(720, dpi, 96);
    mw.app_ = &app;
    mw.dpi_ = dpi;
    mw.client_w_ = w;
    mw.client_h_ = h;
    mw.recreate_fonts();
    mw.track_list_.set_dpi(dpi);
    mw.sidebar_.set_dpi(dpi);
    mw.playlist_.set_dpi(dpi);
    mw.transport_.set_dpi(dpi);
    mw.sync_sidebar();
    if (fc.youtube_home)
        mw.sidebar_.set_tab(SidebarTab::YouTube);
    if (fc.home_loading)
        mw.scan_tick_ = 20; // mid-travel frame of the indeterminate bar
    mw.layout();
    mw.hover_transport_ = static_cast<TransportControl>(fc.hover_transport);
    mw.pressed_transport_ = static_cast<TransportControl>(fc.pressed_transport);
    if (fc.select_row >= 0 &&
        fc.select_row < static_cast<int>(app.row_count()))
        mw.track_list_.select_single(fc.select_row, app.row_count(), false);
    if (fc.hover_playlist_row >= 0) {
        mw.hover_playlist_row_ = fc.hover_playlist_row;
        mw.playlist_.set_hover(fc.hover_playlist_row);
    }
    if (fc.hover_autoplay_row >= 0)
        mw.playlist_.set_hover_autoplay(fc.hover_autoplay_row);
    if (fc.hover_action == 1) {
        mw.playlist_.set_hover_action(PlaylistSidebar::ActionButton::Save,
                                      fc.hover_action_row, fc.hover_action_autoplay);
    } else if (fc.hover_action == 2) {
        mw.playlist_.set_hover_action(PlaylistSidebar::ActionButton::AddToQueue,
                                      fc.hover_action_row, fc.hover_action_autoplay);
    }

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
    mw.paint(mem, w, h, full);
    const InkStats ink =
        measure_ink(reinterpret_cast<const uint8_t*>(bits), w, h, w * 4);
    bool ok = false;
    if (ink.empty()) {
        std::printf("RENDER_FAIL %ls ink: nonbg=%.4f textpx=%lld distinct=%lld\n",
                    path.c_str(), ink.nonbg_ratio, ink.text_pixels, ink.distinct);
    } else {
        ok = write_png_bgra(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
        std::printf(ok ? "RENDER_OK %ls nonbg=%.4f textpx=%lld distinct=%lld\n"
                       : "RENDER_FAIL %ls write\n",
                    path.c_str(), ink.nonbg_ratio, ink.text_pixels, ink.distinct);
    }
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    return ok;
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
    mw.paint(mem, w, h, full);
    const InkStats ink =
        measure_ink(reinterpret_cast<const uint8_t*>(bits), w, h, w * 4);
    bool ok = false;
    if (!ink.empty())
        ok = write_png_bgra(path, w, h, reinterpret_cast<const uint8_t*>(bits), w * 4);
    SelectObject(mem, old);
    DeleteObject(dib);
    DeleteDC(mem);
    return ok;
}

POINT qa_row_point(MainWindow& mw, int row)
{
    const RECT col = mw.track_list_.column_rect(COL_TITLE);
    const RECT rr = mw.track_list_.row_rect(row);
    return POINT{ (col.left + col.right) / 2, (rr.top + rr.bottom) / 2 };
}

POINT qa_header_point(MainWindow& mw, int column)
{
    const RECT col = mw.track_list_.column_rect(column);
    const RECT head = mw.track_list_.header_rect();
    return POINT{ (col.left + col.right) / 2, (head.top + head.bottom) / 2 };
}

bool qa_hit_is_row(MainWindow& mw, POINT pt, int row, size_t count)
{
    const TrackListHit hit = mw.track_list_.hit_test(pt, count);
    return hit.kind == TrackListHit::Row && hit.row == row &&
           mw.track_list_.like_button_row_at(pt, count) < 0;
}

// Real down/up sequence. begin_list_press reads the live keyboard state via
// GetKeyState, so the modifiers are poked into press_ctrl_/press_shift_
// after on_mouse_down (which called begin) and before on_mouse_up.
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

std::string qa_rows_detail(const MainWindow& mw)
{
    std::string s = "selected={";
    bool first = true;
    for (int r : mw.track_list_.selected_rows()) {
        if (!first)
            s += ",";
        s += std::to_string(r);
        first = false;
    }
    s += "} focus=" + std::to_string(mw.track_list_.focus_row());
    s += " anchor=" + std::to_string(mw.track_list_.anchor_row());
    return s;
}

} // namespace

int run_clicks_qa(const std::wstring& out_dir)
{
    // DEV mode FIRST, before App exists: any save_settings_now() reached
    // from the click flow (header sort) writes %APPDATA%\LightMusic-DEV,
    // never the real config.
    lm_set_dev_mode(true);
    if (!text_init()) {
        std::printf("QA_FAIL init text_init\n");
        std::printf("QA_DONE failures=1\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);

    App app;
    MainWindow mw;
    app.theme_ = load_theme(1);
    app.settings_ = AppSettings{};
    app.settings_.volume = 55;
    app.settings_.playlist_sidebar = true;
    app.settings_.library_roots = { L"C:\\__lm_render__\\music" };
    const std::vector<Track> lib = populated_library();
    app.library_.set_tracks(std::vector<Track>(lib));
    {
        SavedPlaylist liked;
        liked.name = kLikedSongsName;
        liked.tracks = { lib[0], lib[2] };
        SavedPlaylist road;
        road.name = L"Road Trip 2025";
        road.tracks = { lib[1] };
        app.saved_playlists_ = { liked, road };
    }
    app.recompute_view();
    app.update_current_row();

    const int dpi = 96;
    const int w = MulDiv(1120, dpi, 96);
    const int h = MulDiv(720, dpi, 96);
    mw.app_ = &app;
    mw.dpi_ = dpi;
    mw.client_w_ = w;
    mw.client_h_ = h;
    mw.recreate_fonts();
    mw.track_list_.set_dpi(dpi);
    mw.sidebar_.set_dpi(dpi);
    mw.playlist_.set_dpi(dpi);
    mw.transport_.set_dpi(dpi);
    mw.sync_sidebar();
    mw.layout();

    int failures = 0;
    auto check = [&failures](const char* step, bool cond, const std::string& detail) {
        std::printf("%s %s %s\n", cond ? "QA_PASS" : "QA_FAIL", step, detail.c_str());
        if (!cond)
            ++failures;
    };
    auto paint_step = [&mw, &out_dir, &check](const char* step, const wchar_t* suffix) {
        const std::wstring path = out_dir + L"\\" + suffix;
        const bool ok = qa_paint_current(mw, path);
        char buf[1024];
        std::snprintf(buf, sizeof(buf), "png=%ls", path.c_str());
        check(step, ok, buf);
    };
    const size_t count = app.row_count();

    // Step 1: plain click row 2.
    {
        const POINT pt = qa_row_point(mw, 2);
        const bool geom = count > 6 && qa_hit_is_row(mw, pt, 2, count);
        qa_click(mw, pt, false, false);
        const bool ok = geom && mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
                        mw.track_list_.focus_row() == 2;
        check("step1_click_row2", ok,
              "geom=" + std::string(geom ? "ok" : "bad") + " " + qa_rows_detail(mw));
        paint_step("step1_png", L"step1_click_row2.png");
    }
    // Step 2: Ctrl+click row 4 (modifier poked after begin_list_press).
    {
        const POINT pt = qa_row_point(mw, 4);
        const bool geom = qa_hit_is_row(mw, pt, 4, count);
        qa_click(mw, pt, true, false);
        const std::vector<int> sel = mw.track_list_.selected_rows();
        const bool ok = geom && sel == std::vector<int>({ 2, 4 }) &&
                        mw.track_list_.focus_row() == 4;
        check("step2_ctrl_click_row4", ok, qa_rows_detail(mw));
        paint_step("step2_png", L"step2_ctrl_click_row4.png");
    }
    // Step 3: Shift+click row 6. TrackList::toggle_row deliberately moves
    // the anchor to the Ctrl-clicked row (track_list.cpp anchor_=row), so
    // the range is {4,5,6} from that anchor - the intended product semantic
    // (range from the last clicked row), pinned here as the expectation.
    {
        const POINT pt = qa_row_point(mw, 6);
        const bool geom = qa_hit_is_row(mw, pt, 6, count);
        qa_click(mw, pt, false, true);
        const bool ok = geom &&
                        mw.track_list_.selected_rows() ==
                            std::vector<int>({ 4, 5, 6 }) &&
                        mw.track_list_.focus_row() == 6 &&
                        mw.track_list_.anchor_row() == 4;
        check("step3_shift_click_row6", ok, qa_rows_detail(mw));
        paint_step("step3_png", L"step3_shift_click_row6.png");
    }
    // Step 4: hover row 1.
    {
        const POINT pt = qa_row_point(mw, 1);
        const bool geom = qa_hit_is_row(mw, pt, 1, count);
        mw.on_mouse_move(pt);
        const bool ok = geom && mw.hover_row_ == 1 && mw.track_list_.hover() == 1;
        check("step4_hover_row1", ok,
              "hover_row_=" + std::to_string(mw.hover_row_) +
                  " track_hover=" + std::to_string(mw.track_list_.hover()));
        paint_step("step4_png", L"step4_hover_row1.png");
    }
    // Step 5: double-click row 4, inside the multi-selection. Real
    // sequence: first press/release (captures pre_drag_rows_ in
    // begin_list_press), then WM_LBUTTONDBLCLK -> on_mouse_dblclk, which
    // plays the pre-drag selection with the clicked row current. Asserted
    // synchronously on queue_ (set before play_current); the async player
    // opening the fake path on its worker is expected/harmless here.
    {
        const int clicked = 4;
        const std::vector<int> pre_rows = mw.track_list_.selected_rows();
        const POINT pt = qa_row_point(mw, clicked);
        const bool inside =
            std::find(pre_rows.begin(), pre_rows.end(), clicked) != pre_rows.end();
        std::vector<std::wstring> pre_paths;
        int expected_current = -1;
        for (size_t i = 0; i < pre_rows.size() && inside; ++i) {
            const Track* t = app.visible_track(
                static_cast<size_t>(pre_rows[i]));
            if (!t)
                break;
            pre_paths.push_back(t->path);
            if (pre_rows[i] == clicked)
                expected_current = static_cast<int>(i);
        }
        const bool geom = inside && pre_paths.size() == pre_rows.size() &&
                          qa_hit_is_row(mw, pt, clicked, count);
        if (geom) {
            qa_click(mw, pt, false, false);
            mw.mouse_button_state_ = MK_LBUTTON;
            mw.on_mouse_dblclk(pt);
            mw.mouse_button_state_ = 0;
        }
        bool ok = geom && expected_current >= 0 &&
                  app.queue_.size() == pre_paths.size() &&
                  app.queue_.current_index() == expected_current &&
                  app.queue_.current() != nullptr;
        if (ok) {
            for (size_t i = 0; i < pre_paths.size(); ++i) {
                const Track* qt = app.queue_.track_at(i);
                if (!qt || qt->path != pre_paths[i]) {
                    ok = false;
                    break;
                }
            }
        }
        if (ok && app.queue_.current() &&
            app.queue_.current()->path != pre_paths[static_cast<size_t>(expected_current)])
            ok = false;
        std::string detail = "pre_rows=";
        for (int r : pre_rows)
            detail += std::to_string(r) + ",";
        detail += " queue_size=" + std::to_string(app.queue_.size());
        detail += " queue_current=" + std::to_string(app.queue_.current_index());
        detail += " expected_current=" + std::to_string(expected_current);
        check("step5_dblclick_row4", ok, detail);
        if (geom && app.queue_.current()) {
            std::printf("QA_NOTE step5 play_visible_rows returned synchronously; "
                        "queue/current asserted pre-play; async player open of "
                        "fake path %ls runs on its worker (no window loop polls "
                        "the error-skip path windowless)\n",
                        app.queue_.current()->path.c_str());
        }
        paint_step("step5_png", L"step5_dblclick_row4.png");
    }
    // Step 6: header click on Title flips the sort. toggle_sort calls
    // save_settings_now() (DEV folder, see lm_set_dev_mode above) and
    // recompute_view(). Selection-by-path restore lives in
    // MainWindow::on_view_changed, which early-returns with hwnd_==nullptr,
    // so only the sort state and the recomputed visible order are asserted.
    {
        const int before_col = app.settings_.sort_column;
        const bool before_desc = app.settings_.sort_descending;
        const Track* before_first = count > 0 ? app.visible_track(0) : nullptr;
        const std::wstring before_first_path = before_first ? before_first->path : L"";
        const POINT pt = qa_header_point(mw, COL_TITLE);
        const TrackListHit hit = mw.track_list_.hit_test(pt, count);
        const bool geom = hit.kind == TrackListHit::Header &&
                          hit.column == COL_TITLE &&
                          mw.track_list_.column_resize_target_at(pt) < 0;
        mw.mouse_button_state_ = MK_LBUTTON;
        mw.on_mouse_down(pt);
        mw.mouse_button_state_ = 0;
        mw.on_mouse_up(pt);
        const Track* after_first = app.row_count() > 0 ? app.visible_track(0) : nullptr;
        const bool order_changed = after_first && before_first &&
                                   after_first->path != before_first_path;
        const bool ok = geom && app.settings_.sort_column == before_col &&
                        app.settings_.sort_column == 0 &&
                        app.settings_.sort_descending == !before_desc &&
                        app.row_count() == count && order_changed;
        check("step6_header_title_sort", ok,
              "sort_column=" + std::to_string(app.settings_.sort_column) +
                  " sort_descending=" +
                  std::string(app.settings_.sort_descending ? "true" : "false") +
                  " (before col=" + std::to_string(before_col) +
                  " desc=" + (before_desc ? "true" : "false") + ")" +
                  " order_changed=" + (order_changed ? "yes" : "no") +
                  " [DEV mode: save_settings_now writes LightMusic-DEV]");
        mw.layout();
        paint_step("step6_png", L"step6_header_title.png");
    }

    // Steps 7-12: sidebar + queue. Every point comes from live geometry:
    // sidebar_/playlist_ hit_test rects (scanned, then re-verified at the
    // rect centre), queue_row_rect, or clear_rect via control_at - never
    // hardcoded pixels. View-changing clicks call layout()+sync_sidebar()
    // manually because on_view_changed early-returns with hwnd_==nullptr.
    {
        std::printf("QA_NOTE step7 on_view_changed early-returns with "
                    "hwnd_==nullptr (windowless); mw.layout()+"
                    "mw.sync_sidebar() called manually after view-changing "
                    "clicks\n");
        auto relayout = [&mw]() {
            mw.sync_sidebar();
            mw.layout();
        };
        auto rect_center = [](const RECT& r) {
            return POINT{ (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
        };
        // Scan the sidebar with hit_test until pred matches; return the
        // centre of the hit rect (re-verified against pred) so the click
        // point derives from the real layout, not a guessed pixel.
        auto find_sidebar =
            [&mw, &rect_center](const std::function<bool(const SidebarHit&)>& pred) -> POINT {
            const RECT sb = mw.rc_sidebar_;
            for (int y = sb.top; y < sb.bottom; ++y) {
                for (int x = sb.left; x < sb.right; x += 2) {
                    const POINT pt{ x, y };
                    const SidebarHit hit = mw.sidebar_.hit_test(pt);
                    if (!pred(hit) || hit.rect.right <= hit.rect.left ||
                        hit.rect.bottom <= hit.rect.top)
                        continue;
                    const POINT c = rect_center(hit.rect);
                    if (pred(mw.sidebar_.hit_test(c)))
                        return c;
                    return pt;
                }
            }
            return POINT{ -1, -1 };
        };
        auto playlist_index_named = [&app](const wchar_t* name) {
            for (size_t i = 0; i < app.saved_playlists().size(); ++i) {
                if (app.saved_playlists()[i].name == name)
                    return static_cast<int>(i);
            }
            return -1;
        };
        auto queue_paths = [&app]() {
            std::vector<std::wstring> paths;
            for (size_t i = 0; i < app.queue_.size(); ++i) {
                const Track* t = app.queue_.track_at(i);
                paths.push_back(t ? t->path : std::wstring());
            }
            return paths;
        };
        auto queue_same = [&app, &queue_paths](const std::vector<std::wstring>& paths,
                                               int current) {
            return queue_paths() == paths &&
                   app.queue_.current_index() == current;
        };
        const int road_idx = playlist_index_named(L"Road Trip 2025");
        const int liked_idx = playlist_index_named(kLikedSongsName);

        // Step 7: sidebar click on "Road Trip 2025" opens its playlist
        // view; playback/queue untouched.
        {
            const std::vector<std::wstring> pre_q = queue_paths();
            const int pre_cur = app.queue_.current_index();
            const POINT pt = road_idx >= 0
                                 ? find_sidebar([&](const SidebarHit& hit) {
                                       return hit.kind == SidebarHit::Playlist &&
                                              hit.playlist ==
                                                  static_cast<size_t>(road_idx);
                                   })
                                 : POINT{ -1, -1 };
            const SidebarHit hit =
                pt.x >= 0 ? mw.sidebar_.hit_test(pt) : SidebarHit{};
            const bool geom = pt.x >= 0 && hit.kind == SidebarHit::Playlist &&
                              hit.playlist == static_cast<size_t>(road_idx);
            if (geom)
                qa_click(mw, pt, false, false);
            relayout();
            const size_t expected = road_idx >= 0
                                        ? app.saved_playlists()[static_cast<size_t>(road_idx)]
                                              .tracks.size()
                                        : 0;
            const bool ok = geom &&
                            app.view_mode() == ViewMode::SavedPlaylist &&
                            app.active_saved_playlist() == road_idx &&
                            app.row_count() == expected &&
                            queue_same(pre_q, pre_cur);
            check("step7_sidebar_road_trip", ok,
                  "view_mode=" + std::to_string(static_cast<int>(app.view_mode())) +
                      " active=" + std::to_string(app.active_saved_playlist()) +
                      " rows=" + std::to_string(app.row_count()) +
                      " expected=" + std::to_string(expected) +
                      " queue_unchanged=" +
                      std::string(queue_same(pre_q, pre_cur) ? "yes" : "no"));
            paint_step("step7_png", L"step7_sidebar_road_trip.png");
        }
        // Step 8: sidebar click All Tracks returns to the library view.
        {
            const std::vector<std::wstring> pre_q = queue_paths();
            const int pre_cur = app.queue_.current_index();
            const POINT pt = find_sidebar([](const SidebarHit& hit) {
                return hit.kind == SidebarHit::AllTracks;
            });
            const bool geom = pt.x >= 0 &&
                              mw.sidebar_.hit_test(pt).kind ==
                                  SidebarHit::AllTracks;
            if (geom)
                qa_click(mw, pt, false, false);
            relayout();
            const bool ok = geom &&
                            app.view_mode() == ViewMode::AllTracks &&
                            app.row_count() == lib.size() &&
                            queue_same(pre_q, pre_cur);
            check("step8_sidebar_all_tracks", ok,
                  "view_mode=" + std::to_string(static_cast<int>(app.view_mode())) +
                      " rows=" + std::to_string(app.row_count()) +
                      " expected=" + std::to_string(lib.size()) +
                      " queue_unchanged=" +
                      std::string(queue_same(pre_q, pre_cur) ? "yes" : "no"));
            paint_step("step8_png", L"step8_sidebar_all_tracks.png");
        }
        // Step 9: sidebar click Liked Songs opens the 2-track liked view.
        {
            const std::vector<std::wstring> pre_q = queue_paths();
            const int pre_cur = app.queue_.current_index();
            const POINT pt = liked_idx >= 0
                                 ? find_sidebar([&](const SidebarHit& hit) {
                                       return hit.kind == SidebarHit::Playlist &&
                                              hit.playlist ==
                                                  static_cast<size_t>(liked_idx);
                                   })
                                 : POINT{ -1, -1 };
            const bool geom = pt.x >= 0 &&
                              mw.sidebar_.hit_test(pt).kind ==
                                  SidebarHit::Playlist &&
                              mw.sidebar_.hit_test(pt).playlist ==
                                  static_cast<size_t>(liked_idx);
            if (geom)
                qa_click(mw, pt, false, false);
            relayout();
            const bool ok = geom &&
                            app.view_mode() == ViewMode::SavedPlaylist &&
                            app.active_saved_playlist() == liked_idx &&
                            app.row_count() == 2 && queue_same(pre_q, pre_cur);
            check("step9_sidebar_liked", ok,
                  "view_mode=" + std::to_string(static_cast<int>(app.view_mode())) +
                      " active=" + std::to_string(app.active_saved_playlist()) +
                      " rows=" + std::to_string(app.row_count()) +
                      " expected=2 queue_unchanged=" +
                      std::string(queue_same(pre_q, pre_cur) ? "yes" : "no"));
            paint_step("step9_png", L"step9_sidebar_liked.png");
        }
        // Step 10a: chevron on the music folder root flips its expanded
        // state (point found by scanning the Root hit rect for the
        // chevron zone the hit test itself reports).
        {
            const POINT root_pt = find_sidebar([](const SidebarHit& hit) {
                return hit.kind == SidebarHit::Root;
            });
            const SidebarHit root_hit =
                root_pt.x >= 0 ? mw.sidebar_.hit_test(root_pt) : SidebarHit{};
            POINT chev{ -1, -1 };
            if (root_pt.x >= 0 && root_hit.rect.right > root_hit.rect.left) {
                const int cy = (root_hit.rect.top + root_hit.rect.bottom) / 2;
                for (int x = root_hit.rect.left; x < root_hit.rect.right; ++x) {
                    const POINT pt{ x, cy };
                    const SidebarHit h = mw.sidebar_.hit_test(pt);
                    if (h.kind == SidebarHit::Root && h.chevron &&
                        h.root == root_hit.root) {
                        chev = pt;
                        break;
                    }
                }
            }
            const bool root_ok = mw.sidebar_.root_count() > root_hit.root;
            const bool before = root_ok && mw.sidebar_.is_expanded(root_hit.root);
            const bool geom = chev.x >= 0 && root_ok && !root_hit.chevron;
            if (geom)
                qa_click(mw, chev, false, false);
            mw.layout();
            const bool after = root_ok && mw.sidebar_.is_expanded(root_hit.root);
            const bool ok = geom && after == !before;
            check("step10_sidebar_root_chevron", ok,
                  "root=" + std::to_string(root_hit.root) +
                      " expanded_before=" + std::string(before ? "true" : "false") +
                      " expanded_after=" + std::string(after ? "true" : "false"));
            paint_step("step10a_png", L"step10_sidebar_root_chevron.png");
        }
        // Step 10b: PLAYLISTS section header flips the section collapsed.
        {
            const bool before =
                mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            const POINT pt = find_sidebar([](const SidebarHit& hit) {
                return hit.kind == SidebarHit::PlaylistsHeader;
            });
            const bool geom = pt.x >= 0 &&
                              mw.sidebar_.hit_test(pt).kind ==
                                  SidebarHit::PlaylistsHeader;
            if (geom)
                qa_click(mw, pt, false, false);
            mw.layout();
            const bool after =
                mw.sidebar_.is_section_expanded(SidebarSection::Playlists);
            const bool ok = geom && after == !before;
            check("step10_playlists_header", ok,
                  "playlists_expanded_before=" +
                      std::string(before ? "true" : "false") +
                      " after=" + std::string(after ? "true" : "false"));
            paint_step("step10b_png", L"step10_playlists_header.png");
        }
        // Step 11: tab switches. Entering YouTube with no playlists
        // ensures the local Liked Songs playlist and opens it (no search
        // worker); Radio with no query opens the empty user-radios view
        // (no search worker). Back on Local must restore the pre-switch
        // Local view from tab memory (switch_view captured it on exit).
        {
            const std::vector<std::wstring> pre_q = queue_paths();
            const int pre_cur = app.queue_.current_index();
            const ViewMode pre_mode = app.view_mode();
            const int pre_active = app.active_saved_playlist();
            const size_t pre_rows = app.row_count();
            std::printf("QA_NOTE step11 on_view_changed early-returns with "
                        "hwnd_==nullptr (windowless); mw.layout()+"
                        "mw.sync_sidebar() called manually after tab "
                        "switches\n");
            {
                const POINT pt = find_sidebar([](const SidebarHit& hit) {
                    return hit.kind == SidebarHit::TabYouTube;
                });
                const bool geom = pt.x >= 0 &&
                                  mw.sidebar_.hit_test(pt).kind ==
                                      SidebarHit::TabYouTube;
                if (geom)
                    qa_click(mw, pt, false, false);
                relayout();
                const bool yt_view =
                    app.view_mode() == ViewMode::YouTubePlaylist ||
                    app.view_mode() == ViewMode::YouTubeSearch;
                const bool ok = geom &&
                                mw.sidebar_.tab() == SidebarTab::YouTube &&
                                yt_view && !app.youtube_search_running() &&
                                queue_same(pre_q, pre_cur);
                check("step11_tab_youtube", ok,
                      "tab=" + std::to_string(static_cast<int>(mw.sidebar_.tab())) +
                          " view_mode=" +
                          std::to_string(static_cast<int>(app.view_mode())) +
                          " yt_search_running=" +
                          std::string(app.youtube_search_running() ? "yes" : "no") +
                          " queue_unchanged=" +
                          std::string(queue_same(pre_q, pre_cur) ? "yes" : "no"));
                paint_step("step11a_png", L"step11_tab_youtube.png");
            }
            {
                const POINT pt = find_sidebar([](const SidebarHit& hit) {
                    return hit.kind == SidebarHit::TabRadio;
                });
                const bool geom = pt.x >= 0 &&
                                  mw.sidebar_.hit_test(pt).kind ==
                                      SidebarHit::TabRadio;
                if (geom)
                    qa_click(mw, pt, false, false);
                relayout();
                const bool radio_view = app.view_mode() == ViewMode::Radio ||
                                        app.view_mode() == ViewMode::RadioSearch;
                const bool ok = geom &&
                                mw.sidebar_.tab() == SidebarTab::Radio &&
                                radio_view && !app.radio_search_running() &&
                                queue_same(pre_q, pre_cur);
                check("step11_tab_radio", ok,
                      "tab=" + std::to_string(static_cast<int>(mw.sidebar_.tab())) +
                          " view_mode=" +
                          std::to_string(static_cast<int>(app.view_mode())) +
                          " radio_search_running=" +
                          std::string(app.radio_search_running() ? "yes" : "no") +
                          " queue_unchanged=" +
                          std::string(queue_same(pre_q, pre_cur) ? "yes" : "no"));
                paint_step("step11b_png", L"step11_tab_radio.png");
            }
            {
                const POINT pt = find_sidebar([](const SidebarHit& hit) {
                    return hit.kind == SidebarHit::TabLocal;
                });
                const bool geom = pt.x >= 0 &&
                                  mw.sidebar_.hit_test(pt).kind ==
                                      SidebarHit::TabLocal;
                if (geom)
                    qa_click(mw, pt, false, false);
                relayout();
                const bool ok = geom &&
                                mw.sidebar_.tab() == SidebarTab::Local &&
                                app.view_mode() == pre_mode &&
                                app.active_saved_playlist() == pre_active &&
                                app.row_count() == pre_rows &&
                                queue_same(pre_q, pre_cur);
                check("step11_tab_local_back", ok,
                      "tab=" + std::to_string(static_cast<int>(mw.sidebar_.tab())) +
                          " view_mode=" +
                          std::to_string(static_cast<int>(app.view_mode())) +
                          " (pre=" + std::to_string(static_cast<int>(pre_mode)) +
                          ") active=" +
                          std::to_string(app.active_saved_playlist()) +
                          " (pre=" + std::to_string(pre_active) + ")" +
                          " rows=" + std::to_string(app.row_count()) +
                          " (pre=" + std::to_string(pre_rows) + ")" +
                          " queue_unchanged=" +
                          std::string(queue_same(pre_q, pre_cur) ? "yes" : "no"));
                paint_step("step11c_png", L"step11_tab_local_back.png");
            }
        }
        // Step 12: queue sidebar. Reuse the step-5 queue when valid;
        // otherwise seed app.queue_ directly and relayout to resync the
        // playlist display rows. Points come from queue_row_rect and are
        // re-verified with playlist_.hit_test (row, no like button).
        {
            if (app.queue_.size() < 3 && lib.size() >= 3) {
                std::printf("QA_NOTE step12 step5 queue invalid "
                            "(size=%zu); seeding app.queue_ directly with "
                            "the first 3 fake library tracks\n",
                            app.queue_.size());
                app.queue_.set_items(
                    std::vector<Track>(lib.begin(), lib.begin() + 3), 0);
                mw.layout();
            }
            mw.layout();
            auto find_queue_point = [&mw, &app](int row) {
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
                        mw.playlist_.autoplay_add_button_at(pt, app) < 0)
                        return pt;
                }
                return POINT{ -1, -1 };
            };
            const std::vector<std::wstring> pre_q = queue_paths();
            const int pre_cur = app.queue_.current_index();
            // 12a: single click queue row 1 selects only, current stays.
            {
                const POINT pt = find_queue_point(1);
                const bool geom = pt.x >= 0;
                if (geom)
                    qa_click(mw, pt, false, false);
                const bool ok = geom && mw.playlist_.selected() == 1 &&
                                app.queue_.current_index() == pre_cur &&
                                queue_paths() == pre_q;
                check("step12_queue_click_row1", ok,
                      "selected=" + std::to_string(mw.playlist_.selected()) +
                          " queue_current=" +
                          std::to_string(app.queue_.current_index()) +
                          " (pre=" + std::to_string(pre_cur) + ")" +
                          " queue_size=" + std::to_string(app.queue_.size()));
                paint_step("step12a_png", L"step12_queue_click_row1.png");
            }
            // 12b: double-click queue row 2 plays it (current becomes 2).
            {
                const POINT pt = find_queue_point(2);
                const bool geom = pt.x >= 0;
                if (geom) {
                    qa_click(mw, pt, false, false);
                    mw.mouse_button_state_ = MK_LBUTTON;
                    mw.on_mouse_dblclk(pt);
                    mw.mouse_button_state_ = 0;
                }
                const bool ok = geom && app.queue_.current_index() == 2 &&
                                queue_paths() == pre_q;
                check("step12_queue_dblclick_row2", ok,
                      "queue_current=" +
                          std::to_string(app.queue_.current_index()) +
                          " expected=2 queue_size=" +
                          std::to_string(app.queue_.size()));
                if (geom && app.queue_.current()) {
                    std::printf("QA_NOTE step12 play_queue_row returned "
                                "synchronously; queue current asserted "
                                "pre-play; async player open of fake path "
                                "%ls runs on its worker\n",
                                app.queue_.current()->path.c_str());
                }
                paint_step("step12b_png", L"step12_queue_dblclick_row2.png");
            }
            // 12c: drag queue row 0 down past row 2 (down/move/up). The
            // drop target is the bottom edge of row 2's real rect; the
            // expected order follows the handler semantics
            // (to = drop > from ? drop - 1 : drop) with drop read back
            // from playlist_.drop_index_at_y before the drag.
            {
                const std::vector<std::wstring> before_drag = queue_paths();
                const POINT pt0 = find_queue_point(0);
                const RECT r2 = mw.playlist_.queue_row_rect(2);
                POINT tgt{ -1, -1 };
                int drop = -1;
                bool geom = pt0.x >= 0 && r2.bottom > r2.top &&
                            before_drag.size() >= 3;
                if (geom) {
                    tgt = POINT{ pt0.x, r2.bottom - 1 };
                    drop = mw.playlist_.drop_index_at_y(
                        tgt.y, app.queue_count());
                    geom = drop == static_cast<int>(before_drag.size());
                }
                std::vector<std::wstring> expected = before_drag;
                int to = -1;
                if (geom) {
                    to = drop > 0 ? drop - 1 : drop;
                    if (to >= 0 && to < static_cast<int>(expected.size())) {
                        const std::wstring moved = expected[0];
                        expected.erase(expected.begin());
                        expected.insert(expected.begin() + to, moved);
                    }
                }
                if (geom) {
                    mw.mouse_button_state_ = MK_LBUTTON;
                    mw.on_mouse_down(pt0);
                    mw.on_mouse_move(tgt);
                    mw.on_mouse_up(tgt);
                    mw.mouse_button_state_ = 0;
                }
                const bool ok = geom && queue_paths() == expected;
                check("step12_queue_drag_row0_past_row2", ok,
                      "drop_index=" + std::to_string(drop) +
                          " to=" + std::to_string(to) +
                          " queue_size=" + std::to_string(app.queue_.size()) +
                          " order_after=" +
                          (queue_paths().size() == before_drag.size() &&
                                   queue_paths().size() >= 1
                               ? std::to_string(
                                     static_cast<int>(std::find(
                                         before_drag.begin(), before_drag.end(),
                                         queue_paths()[0]) -
                                                  before_drag.begin()))
                               : std::string("?")) +
                          "/... (first element is pre-drag index)");
                paint_step("step12c_png", L"step12_queue_drag_row0_past_row2.png");
            }
            // 12d: Clear control (control_at + activate on up) empties
            // the queue.
            {
                const RECT cr = mw.playlist_.clear_rect();
                const POINT pt = (cr.right > cr.left && cr.bottom > cr.top)
                                     ? rect_center(cr)
                                     : POINT{ -1, -1 };
                const bool geom = pt.x >= 0 &&
                                  mw.control_at(pt) ==
                                      static_cast<int>(MainWindow::ID_CLEAR_PLAYLIST);
                if (geom)
                    qa_click(mw, pt, false, false);
                const bool ok = geom && app.queue_.size() == 0;
                check("step12_queue_clear", ok,
                      "queue_size=" + std::to_string(app.queue_.size()) +
                          " expected=0");
                paint_step("step12d_png", L"step12_queue_clear.png");
            }
        }

        // Steps 13-21: transport, keyboard, search, caption mode. Points
        // come from transport_ rects / control_at / queue_row_rect verified
        // with the real hit tests - never hardcoded pixels. Right-click
        // menus are modal (custom Win11 popup window): on_rbutton_up /
        // show_*_menu are never called windowless (they would hang); context
        // menus are QA_NOTE DEV-live only.
        std::printf("QA_NOTE step13-21 on_rbutton_up/show_*_menu (modal "
                    "Win11 popup window, main_window.cpp) never called "
                    "windowless; context menus are DEV-live only\n");
        auto transport_point = [&mw, &app, &rect_center](
                                   TransportControl want, const RECT& r) -> POINT {
            if (r.right <= r.left || r.bottom <= r.top)
                return POINT{ -1, -1 };
            const POINT c = rect_center(r);
            return mw.transport_.hit_test(c, app.transport_state()) == want
                       ? c
                       : POINT{ -1, -1 };
        };

        // Step 13: Shuffle transport button flips settings().shuffle.
        {
            const bool before = app.settings_.shuffle;
            const POINT pt = transport_point(TransportControl::Shuffle,
                                             mw.transport_.rc_shuffle_);
            const bool geom = pt.x >= 0;
            if (geom)
                qa_click(mw, pt, false, false);
            const bool after_first = app.settings_.shuffle;
            const bool mid_ok = after_first == !before;
            if (geom)
                qa_click(mw, pt, false, false);
            const bool ok = geom && mid_ok &&
                            app.settings_.shuffle == before;
            check("step13_shuffle_toggle", ok,
                  "shuffle_before=" + std::string(before ? "true" : "false") +
                      " after_first=" +
                      std::string(after_first ? "true" : "false") +
                      " after_second=" +
                      std::string(app.settings_.shuffle ? "true" : "false"));
            paint_step("step13_png", L"step13_shuffle_toggle.png");
        }
        // Step 14: Repeat transport button cycles repeat_mode 0->1->2->0.
        {
            const POINT pt = transport_point(TransportControl::Repeat,
                                             mw.transport_.rc_repeat_);
            const bool geom = pt.x >= 0;
            int modes[3] = { -1, -1, -1 };
            for (int i = 0; i < 3; ++i) {
                if (geom)
                    qa_click(mw, pt, false, false);
                modes[i] = app.settings_.repeat_mode;
            }
            const bool ok = geom && modes[0] == 1 && modes[1] == 2 &&
                            modes[2] == 0 &&
                            app.settings_.repeat_mode == 0;
            check("step14_repeat_cycle", ok,
                  "modes=" + std::to_string(modes[0]) + "," +
                      std::to_string(modes[1]) + "," +
                      std::to_string(modes[2]) + " expected=1,2,0");
            paint_step("step14_png", L"step14_repeat_cycle.png");
        }
        // Step 15: volume slider drag to a high position. DEV mode is
        // hard-capped at 1 in App::set_volume (app.cpp:7462-7469), so the
        // asserted result is settings().volume == 1, not the drag target.
        {
            const RECT vr = mw.transport_.rc_volume_line_;
            const bool geom =
                vr.right > vr.left && vr.bottom > vr.top &&
                transport_point(TransportControl::VolumeTrack, vr).x >= 0;
            const POINT mid{ (vr.left + vr.right) / 2, (vr.top + vr.bottom) / 2 };
            const POINT hi{ vr.right - 1, mid.y };
            const int target_vol =
                geom ? mw.transport_.volume_at_x(hi.x) : -1;
            if (geom) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(mid);
                mw.on_mouse_move(hi);
                mw.on_mouse_up(hi);
                mw.mouse_button_state_ = 0;
            }
            const bool ok = geom && target_vol >= 95 &&
                            app.settings_.volume == 1 &&
                            app.transport_state().volume == 1;
            check("step15_volume_dev_cap", ok,
                  "drag_target_vol=" + std::to_string(target_vol) +
                      " settings_volume=" +
                      std::to_string(app.settings_.volume) +
                      " expected=1 (DEV hard cap, app.cpp:7467-7468)");
            paint_step("step15_png", L"step15_volume_dev_cap.png");
        }
        // Seed a queue for the seek guard (16), queue-key (18) and
        // play/pause (21) steps; step 12d cleared it.
        app.queue_.set_items(std::vector<Track>(lib.begin(), lib.begin() + 4), 0);
        mw.layout();
        // Step 16: seek slider. A fake Playing state cannot be poked from
        // this TU: Player::Impl::state_ exists only in player.cpp:107-115
        // (incomplete type here, player.h:85) and transport_state()
        // overwrites the cached state from info_fast() on every call
        // (app.cpp:8659-8661). So the seek preview/commit path is not
        // driven windowless (QA_NOTE below); asserted here is the real
        // Stopped guard (main_window.cpp:4845/5116/5317): no DRAG_SEEK
        // starts and seek_drag_fraction_ stays -1.
        std::printf("QA_NOTE step16 fake Playing not pokeable windowless "
                    "(Player::Impl in player.cpp:107-115, incomplete type "
                    "in this TU; transport_state() overwrites from "
                    "info_fast() app.cpp:8659-8661); seek preview/commit "
                    "via App::seek_to (app.cpp:7436) is DEV-live only\n");
        {
            const RECT sr = mw.transport_.rc_seek_hit_;
            const bool geom =
                sr.right > sr.left && sr.bottom > sr.top &&
                transport_point(TransportControl::SeekTrack, sr).x >= 0;
            mw.seek_drag_fraction_ = -1.0;
            const POINT mid{ (sr.left + sr.right) / 2, (sr.top + sr.bottom) / 2 };
            const POINT hi{ sr.left + (sr.right - sr.left) * 3 / 4, mid.y };
            bool drag_started = false;
            double frac_on_down = -2.0;
            double frac_on_move = -2.0;
            if (geom) {
                mw.mouse_button_state_ = MK_LBUTTON;
                mw.on_mouse_down(mid);
                drag_started = mw.drag_ == MainWindow::DRAG_SEEK;
                frac_on_down = mw.seek_drag_fraction_;
                mw.on_mouse_move(hi);
                frac_on_move = mw.seek_drag_fraction_;
                mw.on_mouse_up(hi);
                mw.mouse_button_state_ = 0;
            }
            const bool ok = geom &&
                            app.player_state() == PlayerState::Stopped &&
                            !drag_started &&
                            mw.drag_ == MainWindow::DRAG_NONE &&
                            frac_on_down == -1.0 && frac_on_move == -1.0 &&
                            mw.seek_drag_fraction_ == -1.0;
            check("step16_seek_stopped_guard", ok,
                  "player_state=" +
                      std::to_string(static_cast<int>(app.player_state())) +
                      " (0=Stopped) drag_seek_started=" +
                      std::string(drag_started ? "yes" : "no") +
                      " frac_down=" + std::to_string(frac_on_down) +
                      " frac_move=" + std::to_string(frac_on_move) +
                      " frac_after_up=" +
                      std::to_string(mw.seek_drag_fraction_));
            std::printf("QA_NOTE step16 seek preview in [0,1] during move "
                        "NOT asserted (undrivable windowless, see above); "
                        "no fake PASS for the preview\n");
            paint_step("step16_png", L"step16_seek_stopped_guard.png");
        }
        // Step 17: track-list keyboard navigation (no search focus).
        // playlist_active_ is poked false so the arrows take the track
        // branch (main_window.cpp:5937-5955) instead of the playlist
        // branch (5875-5910); a real queue click in step 18 re-enables it.
        {
            const POINT apt = find_sidebar([](const SidebarHit& hit) {
                return hit.kind == SidebarHit::AllTracks;
            });
            const bool geom_view = apt.x >= 0 &&
                                   mw.sidebar_.hit_test(apt).kind ==
                                       SidebarHit::AllTracks;
            if (geom_view)
                qa_click(mw, apt, false, false);
            relayout();
            const size_t rows = app.row_count();
            const POINT r1 = rows > 2 ? qa_row_point(mw, 1) : POINT{ -1, -1 };
            const bool geom_row =
                rows > 2 && qa_hit_is_row(mw, r1, 1, rows);
            if (geom_row)
                qa_click(mw, r1, false, false);
            mw.playlist_active_ = false;
            mw.search_focused_ = false;
            const bool setup_ok =
                geom_view && geom_row &&
                mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
                mw.track_list_.focus_row() == 1;
            mw.on_key_down(VK_DOWN);
            const bool down_ok =
                mw.track_list_.selected_rows() == std::vector<int>{ 2 } &&
                mw.track_list_.focus_row() == 2;
            mw.on_key_down(VK_UP);
            const bool up_ok =
                mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
                mw.track_list_.focus_row() == 1;
            mw.on_key_down(VK_END);
            const int last = rows > 0 ? static_cast<int>(rows) - 1 : -1;
            const bool end_ok =
                mw.track_list_.selected_rows() == std::vector<int>{ last } &&
                mw.track_list_.focus_row() == last;
            mw.on_key_down(VK_HOME);
            const bool home_ok =
                mw.track_list_.selected_rows() == std::vector<int>{ 0 } &&
                mw.track_list_.focus_row() == 0;
            mw.on_key_down(VK_DOWN);
            const bool anchor_ok =
                mw.track_list_.selected_rows() == std::vector<int>{ 1 } &&
                mw.track_list_.focus_row() == 1 &&
                mw.track_list_.anchor_row() == 1;
            // Shift+Down: on_key_down reads the live modifier via
            // GetKeyState (gfx.h:93-96, main_window.cpp:5684), which may
            // be unreadable windowless - asserted literally, see QA_NOTE.
            mw.on_key_down(VK_DOWN);
            const bool shift_ok =
                mw.track_list_.selected_rows() ==
                    std::vector<int>({ 1, 2 }) &&
                mw.track_list_.focus_row() == 2;
            std::printf("QA_NOTE step17 Shift+Down extend depends on "
                        "GetKeyState(VK_SHIFT) (gfx.h:93-96, "
                        "main_window.cpp:5684); windowless it may read "
                        "false and the assertion below fails literally\n");
            const bool ok = setup_ok && down_ok && up_ok && end_ok &&
                            home_ok && anchor_ok && shift_ok;
            check("step17_keyboard_arrows", ok,
                  "rows=" + std::to_string(rows) +
                      " setup=" + (setup_ok ? "ok" : "bad") +
                      " down=" + (down_ok ? "ok" : "bad") +
                      " up=" + (up_ok ? "ok" : "bad") +
                      " end=" + (end_ok ? "ok" : "bad") +
                      " home=" + (home_ok ? "ok" : "bad") +
                      " anchor1=" + (anchor_ok ? "ok" : "bad") +
                      " shift_down=" + (shift_ok ? "ok" : "bad") + " " +
                      qa_rows_detail(mw));
            paint_step("step17_png", L"step17_keyboard_arrows.png");
        }
        // Step 18: VK_DELETE removes the selected queue row. The row is
        // selected by a real click (which sets playlist_active_ at
        // main_window.cpp:4727); resolution via queue_row_rect/hit_test.
        {
            auto find_queue_point2 = [&mw, &app](int row) {
                const RECT r = mw.playlist_.queue_row_rect(row);
                if (r.right <= r.left || r.bottom <= r.top)
                    return POINT{ -1, -1 };
                const size_t qcount = app.queue_count();
                const int cy = (r.top + r.bottom) / 2;
                const int xs[] = { r.left + (r.right - r.left) / 4,
                                   (r.left + r.right) / 2,
                                   r.left + (r.right - r.left) / 8,
                                   r.left + (r.right - r.left) * 3 / 8 };
                for (int x : xs) {
                    const POINT pt{ x, cy };
                    const PlaylistHit hit = mw.playlist_.hit_test(pt, qcount);
                    if (hit.kind == PlaylistHit::Row && hit.row == row &&
                        mw.playlist_.like_button_row_at(pt, app, qcount) < 0 &&
                        mw.playlist_.autoplay_like_button_at(pt, app) < 0 &&
                        mw.playlist_.autoplay_add_button_at(pt, app) < 0)
                        return pt;
                }
                return POINT{ -1, -1 };
            };
            const std::vector<std::wstring> pre_paths = queue_paths();
            const int pre_cur = app.queue_.current_index();
            const POINT pt = find_queue_point2(1);
            const bool geom = pt.x >= 0 && pre_paths.size() >= 3;
            if (geom)
                qa_click(mw, pt, false, false);
            const bool selected_ok =
                geom && mw.playlist_.selected() == 1 && mw.playlist_active_;
            mw.on_key_down(VK_DELETE);
            std::vector<std::wstring> expected = pre_paths;
            if (expected.size() > 1)
                expected.erase(expected.begin() + 1);
            const bool ok = geom && selected_ok &&
                            app.queue_.size() + 1 == pre_paths.size() &&
                            app.queue_count() == app.queue_.size() &&
                            queue_paths() == expected &&
                            app.queue_.current_index() == pre_cur;
            check("step18_queue_delete_key", ok,
                  "selected=" + std::to_string(mw.playlist_.selected()) +
                      " playlist_active=" +
                      std::string(mw.playlist_active_ ? "yes" : "no") +
                      " queue_size_before=" +
                      std::to_string(pre_paths.size()) +
                      " after=" + std::to_string(app.queue_.size()) +
                      " queue_current=" +
                      std::to_string(app.queue_.current_index()) +
                      " (pre=" + std::to_string(pre_cur) + ")");
            paint_step("step18_png", L"step18_queue_delete_key.png");
        }
        // Step 19: local search typing. search_focused_ poked true (real
        // field); on_char -> App::set_filter (local view). Esc while
        // focused clears the text (main_window.cpp:5758-5765); the
        // unfocused Esc handler at 5962-5966 clears the filter too.
        {
            app.clear_filter();
            relayout();
            const size_t rows_before = app.row_count();
            const bool geom =
                app.view_mode() == ViewMode::AllTracks && rows_before > 0;
            mw.search_focused_ = true;
            mw.search_anchor_ = -1;
            mw.search_caret_ = 0;
            mw.on_char(L'x');
            mw.on_char(L'y');
            mw.layout();
            const std::wstring filt = app.filter_text();
            const bool filter_ok =
                filt.find(L"xy") != std::wstring::npos;
            const size_t filtered_rows = app.row_count();
            mw.on_key_down(VK_ESCAPE);
            mw.layout();
            const bool esc_ok = app.filter_text().empty() &&
                                app.row_count() == rows_before;
            std::printf("QA_NOTE step19 filter_text=\"%ls\" focused_rows=%zu\n",
                        filt.c_str(), filtered_rows);
            mw.search_focused_ = false;
            mw.search_anchor_ = -1;
            mw.search_caret_ = 0;
            const bool ok = geom && filter_ok &&
                            filtered_rows <= rows_before && esc_ok;
            check("step19_search_local", ok,
                  "rows_before=" + std::to_string(rows_before) +
                      " filtered=" + std::to_string(filtered_rows) +
                      " filter_xy=" + (filter_ok ? "yes" : "no") +
                      " esc_cleared=" + (esc_ok ? "yes" : "no") +
                      " rows_after_esc=" +
                      std::to_string(app.row_count()));
            paint_step("step19_png", L"step19_search_local.png");
        }
        // Step 20: caption Player/Library switch (ID_TOGGLE_PLAYER via
        // control_at, activated on up). App::set_player_mode calls its
        // own main_window_.on_player_mode_changed(), which early-returns
        // with hwnd_==nullptr (main_window.cpp:1080-1083), and that member
        // is not this mw anyway - so layout()+sync_sidebar() are called
        // manually here (QA_NOTE: layout is not auto-applied windowless).
        {
            const bool before = app.settings_.player_mode;
            const RECT cr = mw.rc_caption_mode_;
            const POINT pt =
                (cr.right > cr.left && cr.bottom > cr.top)
                    ? rect_center(cr)
                    : POINT{ -1, -1 };
            const bool geom =
                pt.x >= 0 &&
                mw.control_at(pt) ==
                    static_cast<int>(MainWindow::ID_TOGGLE_PLAYER);
            if (geom)
                qa_click(mw, pt, false, false);
            const bool mid = app.settings_.player_mode;
            relayout();
            const bool mid_ok = geom && mid == !before;
            std::printf("QA_NOTE step20 on_player_mode_changed not "
                        "auto-applied windowless (hwnd_==nullptr, "
                        "main_window.cpp:1080-1083); mw.layout()+"
                        "mw.sync_sidebar() called manually\n");
            paint_step("step20a_png", L"step20_caption_player_mode.png");
            const RECT cr2 = mw.rc_caption_mode_;
            const POINT pt2 =
                (cr2.right > cr2.left && cr2.bottom > cr2.top)
                    ? rect_center(cr2)
                    : POINT{ -1, -1 };
            const bool geom2 =
                pt2.x >= 0 &&
                mw.control_at(pt2) ==
                    static_cast<int>(MainWindow::ID_TOGGLE_PLAYER);
            if (geom2)
                qa_click(mw, pt2, false, false);
            relayout();
            const bool ok = geom && mid_ok && geom2 &&
                            app.settings_.player_mode == before;
            check("step20_caption_player_switch", ok,
                  "player_mode_before=" +
                      std::string(before ? "true" : "false") +
                      " after_first=" +
                      std::string(mid ? "true" : "false") +
                      " after_second=" +
                      std::string(app.settings_.player_mode ? "true"
                                                            : "false"));
            paint_step("step20_png", L"step20_caption_library_mode.png");
        }
        // Step 21: Play/Pause transport click. Only synchronous state is
        // asserted: with Stopped + queue current, toggle_play_pause
        // (app.cpp:7192-7227) calls play_current() -> play_file_async
        // (app.cpp:6265), i.e. an async open of the fake path on the
        // player worker. Never waited on / polled; the immediate
        // player_state is reported, not asserted (worker timing).
        {
            const int pre_cur = app.queue_.current_index();
            const Track* pre_track = app.queue_.current();
            const std::wstring pre_path = pre_track ? pre_track->path : L"";
            const POINT pt = transport_point(TransportControl::PlayPause,
                                             mw.transport_.rc_play_);
            const bool geom = pt.x >= 0 && pre_track != nullptr;
            if (geom)
                qa_click(mw, pt, false, false);
            const Track* cur_after = app.queue_.current();
            const bool ok = geom &&
                            app.queue_.current_index() == pre_cur &&
                            cur_after != nullptr &&
                            cur_after->path == pre_path;
            check("step21_playpause_sync", ok,
                  "queue_current=" +
                      std::to_string(app.queue_.current_index()) +
                      " (pre=" + std::to_string(pre_cur) + ")" +
                      " queue_size=" + std::to_string(app.queue_.size()) +
                      " player_state_now=" +
                      std::to_string(static_cast<int>(app.player_state())) +
                      " (0=Stopped,1=Playing,2=Paused; reported, not "
                      "asserted)");
            if (geom) {
                std::printf("QA_NOTE step21 activate_transport(PlayPause) "
                            "returned synchronously; async open of fake "
                            "path %ls runs on its worker (no window loop "
                            "polls it windowless); real playback result "
                            "is DEV-live only\n",
                            pre_path.c_str());
            }
            paint_step("step21_png", L"step21_playpause_sync.png");
        }
    }

    std::printf("QA_DONE failures=%d\n", failures);
    return failures == 0 ? 0 : 1;
}

int run_main_render(const std::wstring& out_dir, bool full)
{
    // DirectWrite globals are created by text_init(), which only the app
    // entry point calls; without it every text/glyph draw silently no-ops
    // while shapes still render (tray pilot lesson).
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
                out_dir + L"\\main_" + fc.name + L"_" + v.suffix + L".png";
            if (render_one(fc, v.theme_mode, v.dpi, path)) {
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
