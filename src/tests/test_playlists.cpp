#include "test_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/m3u.h"
#include "core/scan.h"
#include "core/tags.h"
#include "core/track.h"
#include "platform/playlist_store.h"

namespace {

namespace fs = std::filesystem;

fs::path make_temp_root(const wchar_t* name)
{
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec)
        base = fs::path(L".");
    wchar_t buf[64];
    std::swprintf(buf, 64, L"lm_playlist_%lu_%llu_%s",
                  static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(GetTickCount64()), name);
    fs::path dir = base / buf;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

bool write_bytes(const fs::path& path, const std::string& data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    if (!data.empty())
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    return out.good();
}

std::string read_bytes(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::string();
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Minimal valid 16-bit PCM WAV so inspect_audio_file can read it.
std::string make_wav(uint32_t sample_rate, uint32_t frames, uint16_t channels)
{
    const uint32_t data_size = frames * channels * 2;
    std::string v;
    auto le16 = [&v](uint16_t x) {
        v.push_back(static_cast<char>(x & 0xFF));
        v.push_back(static_cast<char>((x >> 8) & 0xFF));
    };
    auto le32 = [&v](uint32_t x) {
        for (int i = 0; i < 4; ++i)
            v.push_back(static_cast<char>((x >> (8 * i)) & 0xFF));
    };
    v += "RIFF";
    le32(36 + data_size);
    v += "WAVE";
    v += "fmt ";
    le32(16);
    le16(1);
    le16(channels);
    le32(sample_rate);
    le32(sample_rate * channels * 2);
    le16(static_cast<uint16_t>(channels * 2));
    le16(16);
    v += "data";
    le32(data_size);
    v.append(data_size, '\0');
    return v;
}

void test_m3u_roundtrip()
{
    Track a;
    a.path = L"C:\\Music\\Bj\u00F6rk\\J\u00F3ga.mp3";
    a.title = L"J\u00F3ga";
    a.artist = L"Bj\u00F6rk";
    a.duration_sec = 305.2;
    a.format_ext = L"mp3";

    Track b;
    b.path = L"D:\\Audio\\\u65E5\u672C\\\u30C8\u30E9\u30C3\u30AF.flac";
    b.title = L"Line1\nLine2\r\nLine3";
    b.artist = L"";
    b.duration_sec = 0.0;
    b.format_ext = L"flac";

    const std::vector<Track> tracks = { a, b };
    const std::string text = format_m3u8(tracks);
    CHECK(text.rfind("#EXTM3U\r\n", 0) == 0);
    CHECK(text.find("#EXTINF:305,") != std::string::npos);
    CHECK(text.find("#EXTINF:0,") != std::string::npos);
    // Every newline is CRLF (5 lines: header + 2 lines per track).
    CHECK_EQ(static_cast<int>(std::count(text.begin(), text.end(), '\n')), 5);
    bool crlf_only = true;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n' && (i == 0 || text[i - 1] != '\r'))
            crlf_only = false;
        if (text[i] == '\r' && (i + 1 >= text.size() || text[i + 1] != '\n'))
            crlf_only = false;
    }
    CHECK(crlf_only);

    std::vector<M3uEntry> entries;
    CHECK(parse_m3u8(text, L"", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(2));
    if (entries.size() == 2) {
        CHECK_EQ(entries[0].path, a.path);
        CHECK(std::fabs(entries[0].duration_sec - 305.0) < 1e-9);
        CHECK_EQ(entries[0].title, std::wstring(L"Bj\u00F6rk - J\u00F3ga"));
        CHECK_EQ(entries[1].path, b.path);
        CHECK(std::fabs(entries[1].duration_sec) < 1e-9);
        CHECK_EQ(entries[1].title, std::wstring(L"Line1 Line2 Line3"));
    }

    // Empty track list still emits a valid header.
    const std::string empty = format_m3u8({});
    CHECK_EQ(empty, std::string("#EXTM3U\r\n"));
    CHECK(parse_m3u8(empty, L"C:\\Base", entries));
    CHECK(entries.empty());
    CHECK(parse_m3u8("", L"C:\\Base", entries));
    CHECK(entries.empty());
}

void test_m3u_parse_variants()
{
    // UTF-8 BOM, LF line endings, comments, blank lines, relative paths,
    // forward slashes and parent segments.
    const std::string text =
        "\xEF\xBB\xBF#EXTM3U\n"
        "# just a comment\n"
        "\n"
        "#EXTINF:123,Artist - Song\n"
        "sub\\track.mp3\n"
        "#EXTINF:12.5,Float Title\n"
        "./a/../b.FLAC\n"
        "#EXTINF:-1,Unknown\n"
        "E:/Audio/song.ogg\n"
        "forward/slash.mp3\n"
        "..\\up.mp3\n";
    std::vector<M3uEntry> entries;
    CHECK(parse_m3u8(text, L"D:\\Music\\Lib", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(5));
    if (entries.size() == 5) {
        CHECK_EQ(entries[0].path, std::wstring(L"D:\\Music\\Lib\\sub\\track.mp3"));
        CHECK(std::fabs(entries[0].duration_sec - 123.0) < 1e-9);
        CHECK_EQ(entries[0].title, std::wstring(L"Artist - Song"));
        CHECK_EQ(entries[1].path, std::wstring(L"D:\\Music\\Lib\\b.FLAC"));
        CHECK(std::fabs(entries[1].duration_sec - 12.5) < 1e-9);
        CHECK_EQ(entries[1].title, std::wstring(L"Float Title"));
        CHECK_EQ(entries[2].path, std::wstring(L"E:\\Audio\\song.ogg"));
        CHECK(entries[2].duration_sec < 0.0);
        CHECK_EQ(entries[2].title, std::wstring(L"Unknown"));
        CHECK_EQ(entries[3].path, std::wstring(L"D:\\Music\\Lib\\forward\\slash.mp3"));
        CHECK(entries[3].duration_sec < 0.0);
        CHECK(entries[3].title.empty());
        CHECK_EQ(entries[4].path, std::wstring(L"D:\\Music\\up.mp3"));
    }

    // UNC paths, file:/// URLs and percent-encoded UTF-8.
    const std::string urls =
        "#EXTINF:9,UNC\n"
        "\\\\server\\share\\music\\x.wav\n"
        "//server/share/music/y.ogg\n"
        "file:///C:/Music/My%20Song.mp3\n"
        "file://localhost/D:/a/b.flac\n"
        "file:///C:/M%C3%BAsica/canci%C3%B3n.mp3\n"
        "\"C:\\Quoted Path\\quoted.mp3\"\r\n";
    CHECK(parse_m3u8(urls, L"C:\\Base", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(6));
    if (entries.size() == 6) {
        CHECK_EQ(entries[0].path, std::wstring(L"\\\\server\\share\\music\\x.wav"));
        CHECK_EQ(entries[1].path, std::wstring(L"\\\\server\\share\\music\\y.ogg"));
        CHECK_EQ(entries[2].path, std::wstring(L"C:\\Music\\My Song.mp3"));
        CHECK_EQ(entries[3].path, std::wstring(L"D:\\a\\b.flac"));
        CHECK_EQ(entries[4].path, std::wstring(L"C:\\M\u00FAsica\\canci\u00F3n.mp3"));
        CHECK_EQ(entries[5].path, std::wstring(L"C:\\Quoted Path\\quoted.mp3"));
    }

    // Malformed, non-audio and non-file URL lines are skipped.
    const std::string bad =
        "#EXTM3U\n"
        "not a path\n"
        "C:\\Music\\readme.txt\n"
        "http://example.com/stream.mp3\n"
        "C:\\bad<name>.mp3\n"
        ".mp3\n"
        "C:\\Music\\trailing.\n"
        "#EXTINF:99,Orphan\n"
        "#EXTINF:notanumber,BadDur\n"
        "C:\\Music\\ok.mp3\n";
    CHECK(parse_m3u8(bad, L"", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(1));
    if (entries.size() == 1) {
        CHECK_EQ(entries[0].path, std::wstring(L"C:\\Music\\ok.mp3"));
        CHECK(entries[0].duration_sec < 0.0);
        CHECK(entries[0].title.empty());
    }

    // #EXTINF with attributes after the duration still yields the title.
    CHECK(parse_m3u8("#EXTINF:42 tvg-id=\"x\",Attr Song\nC:\\a\\b.mp3\n", L"", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(1));
    if (entries.size() == 1) {
        CHECK(std::fabs(entries[0].duration_sec - 42.0) < 1e-9);
        CHECK_EQ(entries[0].title, std::wstring(L"Attr Song"));
    }

    // Invalid UTF-8 bytes never throw and still parse surrounding lines.
    std::string invalid = "#EXTM3U\r\nC:\\Music\\";
    invalid.push_back(static_cast<char>(0xFF));
    invalid += ".mp3\r\n";
    CHECK(parse_m3u8(invalid, L"", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(1));
}

void test_playlist_naming_helpers()
{
    CHECK_EQ(sanitize_playlist_filename(L"Rock: Best / Vol*1?"),
             std::wstring(L"Rock_ Best _ Vol_1_"));
    CHECK_EQ(sanitize_playlist_filename(L"  .My:Playlist.  "), std::wstring(L"My_Playlist"));
    CHECK_EQ(sanitize_playlist_filename(L"   "), std::wstring(L"Playlist"));
    CHECK_EQ(sanitize_playlist_filename(L"...."), std::wstring(L"Playlist"));
    CHECK_EQ(sanitize_playlist_filename(L"CON"), std::wstring(L"CON_"));
    CHECK_EQ(sanitize_playlist_filename(L"lpt1"), std::wstring(L"lpt1_"));
    CHECK_EQ(sanitize_playlist_filename(L"a\tb\x01" L"c"), std::wstring(L"a_b_c"));
    CHECK_EQ(sanitize_playlist_filename(L"M\u00FAsica"), std::wstring(L"M\u00FAsica"));
    CHECK_EQ(sanitize_playlist_filename(L"a\\b/c\"d<e>f|g?h*i"),
             std::wstring(L"a_b_c_d_e_f_g_h_i"));
    const std::wstring long_name(120, L'x');
    CHECK_EQ(sanitize_playlist_filename(long_name).size(), static_cast<size_t>(80));

    CHECK_EQ(normalize_playlist_name(L"  Road Trip  "), std::wstring(L"Road Trip"));
    CHECK_EQ(normalize_playlist_name(L"A\nB"), std::wstring(L"A B"));
    CHECK_EQ(normalize_playlist_name(L"  \t  "), std::wstring(L"Playlist"));
    CHECK_EQ(normalize_playlist_name(std::wstring(100, L'a')).size(), static_cast<size_t>(80));

    CHECK_EQ(make_unique_playlist_name({}, L"Road Trip"), std::wstring(L"Road Trip"));
    CHECK_EQ(make_unique_playlist_name({ L"Road Trip" }, L"Road Trip"),
             std::wstring(L"Road Trip (2)"));
    CHECK_EQ(make_unique_playlist_name({ L"Road Trip", L"Road Trip (2)" }, L"Road Trip"),
             std::wstring(L"Road Trip (3)"));
    CHECK_EQ(make_unique_playlist_name({ L"road trip" }, L"Road Trip"),
             std::wstring(L"Road Trip (2)"));
    CHECK_EQ(make_unique_playlist_name({ L"Playlist" }, L"   "),
             std::wstring(L"Playlist (2)"));

    CHECK_EQ(read_playlist_display_name("\xEF\xBB\xBF#EXTM3U\r\n#PLAYLIST:M\u00FAsica: Mix\r\n",
                                        L"fallback"),
             std::wstring(L"M\u00FAsica: Mix"));
    CHECK_EQ(read_playlist_display_name("#EXTM3U\r\n#EXTINF:1,x\r\nC:\\a.mp3\r\n", L"Stem One"),
             std::wstring(L"Stem One"));
    CHECK_EQ(read_playlist_display_name("#EXTM3U\r\n#PLAYLIST:   \r\n", L"Stem"),
             std::wstring(L"Stem"));
}

void test_playlist_storage()
{
    const fs::path root = make_temp_root(L"storage");
    std::error_code ec;
    const fs::path music = root / L"music";
    fs::create_directories(music, ec);
    const fs::path wav1 = music / L"One.wav";
    const fs::path wav2 = music / L"Two.wav";
    CHECK(write_bytes(wav1, make_wav(44100, 4410, 1)));
    CHECK(write_bytes(wav2, make_wav(22050, 2205, 1)));

    Track t1;
    Track t2;
    CHECK(inspect_audio_file(wav1.wstring(), -1, t1));
    CHECK(inspect_audio_file(wav2.wstring(), -1, t2));
    t1.artist = L"Artist";
    t2.artist = L"Other";

    // Save / load roundtrip with header and metadata.
    const fs::path dir = root / L"store";
    CHECK(save_playlist_to(dir.wstring(), L"Road Trip", { t1, t2 }));
    const fs::path road_file = dir / L"Road Trip.m3u8";
    CHECK(fs::exists(road_file));
    const std::string saved = read_bytes(road_file);
    CHECK(saved.rfind("#EXTM3U\r\n#PLAYLIST:Road Trip\r\n#EXTINF:", 0) == 0);

    std::vector<SavedPlaylist> loaded = load_all_playlists_from(dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(1));
    if (loaded.size() == 1) {
        CHECK_EQ(loaded[0].name, std::wstring(L"Road Trip"));
        CHECK_EQ(loaded[0].tracks.size(), static_cast<size_t>(2));
        if (loaded[0].tracks.size() == 2) {
            CHECK_EQ(loaded[0].tracks[0].path, wav1.wstring());
            CHECK_EQ(loaded[0].tracks[1].path, wav2.wstring());
            // Metadata is re-read from the audio file on load; the EXTINF line
            // keeps "Artist - Title" as a standard-player fallback only.
            CHECK_EQ(loaded[0].tracks[0].title, t1.title);
            CHECK(std::fabs(loaded[0].tracks[0].duration_sec - t1.duration_sec) < 1e-6);
            CHECK_EQ(loaded[0].tracks[1].title, t2.title);
        }
    }
    CHECK_EQ(playlist_file_path_in(dir.wstring(), L"road trip"), road_file.wstring());

    // Saving the same name overwrites the existing file.
    CHECK(save_playlist_to(dir.wstring(), L"Road Trip", { t2 }));
    loaded = load_all_playlists_from(dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(1));
    if (loaded.size() == 1)
        CHECK_EQ(loaded[0].tracks.size(), static_cast<size_t>(1));

    // Unicode display names survive while the filename is sanitized.
    CHECK(save_playlist_to(dir.wstring(), L"M\u00FAsica: Lista", { t1 }));
    CHECK(fs::exists(dir / L"M\u00FAsica_ Lista.m3u8"));
    loaded = load_all_playlists_from(dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(2));
    if (loaded.size() == 2) {
        CHECK_EQ(loaded[0].name, std::wstring(L"M\u00FAsica: Lista"));
        CHECK_EQ(loaded[1].name, std::wstring(L"Road Trip"));
    }

    // Sanitization collisions get " (2)" suffixes and stay distinct.
    const fs::path col_dir = root / L"collide";
    CHECK(save_playlist_to(col_dir.wstring(), L"A:B", { t1 }));
    CHECK(save_playlist_to(col_dir.wstring(), L"A?B", { t1 }));
    CHECK(fs::exists(col_dir / L"A_B.m3u8"));
    CHECK(fs::exists(col_dir / L"A_B (2).m3u8"));
    loaded = load_all_playlists_from(col_dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(2));
    if (loaded.size() == 2) {
        CHECK_EQ(loaded[0].name, std::wstring(L"A:B"));
        CHECK_EQ(loaded[1].name, std::wstring(L"A?B"));
    }

    // Delete removes only the matching playlist.
    CHECK(delete_playlist_from(col_dir.wstring(), L"A:B"));
    CHECK(!fs::exists(col_dir / L"A_B.m3u8"));
    CHECK(fs::exists(col_dir / L"A_B (2).m3u8"));
    loaded = load_all_playlists_from(col_dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(1));
    if (loaded.size() == 1)
        CHECK_EQ(loaded[0].name, std::wstring(L"A?B"));

    // Rename writes the new file and removes the old one.
    CHECK(rename_playlist_in(col_dir.wstring(), L"A?B", L"Renamed", { t1, t2 }));
    CHECK(!fs::exists(col_dir / L"A_B (2).m3u8"));
    CHECK(fs::exists(col_dir / L"Renamed.m3u8"));
    loaded = load_all_playlists_from(col_dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(1));
    if (loaded.size() == 1) {
        CHECK_EQ(loaded[0].name, std::wstring(L"Renamed"));
        CHECK_EQ(loaded[0].tracks.size(), static_cast<size_t>(2));
    }
    CHECK(!delete_playlist_from(col_dir.wstring(), L"Does Not Exist"));

    // Sorted case-insensitively by name.
    const fs::path sort_dir = root / L"sort";
    CHECK(save_playlist_to(sort_dir.wstring(), L"beta", {}));
    CHECK(save_playlist_to(sort_dir.wstring(), L"Alpha", {}));
    CHECK(save_playlist_to(sort_dir.wstring(), L"gamma", {}));
    loaded = load_all_playlists_from(sort_dir.wstring());
    CHECK_EQ(loaded.size(), static_cast<size_t>(3));
    if (loaded.size() == 3) {
        CHECK_EQ(loaded[0].name, std::wstring(L"Alpha"));
        CHECK_EQ(loaded[1].name, std::wstring(L"beta"));
        CHECK_EQ(loaded[2].name, std::wstring(L"gamma"));
    }

    // Export writes a standard M3U8 that the core parser reads back.
    const fs::path export_path = root / L"export" / L"out.m3u8";
    CHECK(export_playlist_m3u8(export_path.wstring(), { t1, t2 }));
    const std::string exported = read_bytes(export_path);
    CHECK(exported.rfind("#EXTM3U\r\n", 0) == 0);
    std::vector<M3uEntry> entries;
    CHECK(parse_m3u8(exported, L"", entries));
    CHECK_EQ(entries.size(), static_cast<size_t>(2));
    if (entries.size() == 2) {
        CHECK_EQ(entries[0].path, wav1.wstring());
        CHECK_EQ(entries[1].path, wav2.wstring());
    }
    CHECK(!export_playlist_m3u8(L"", { t1 }));

    fs::remove_all(root, ec);
}

void test_playlist_import()
{
    const fs::path root = make_temp_root(L"import");
    std::error_code ec;
    const fs::path music = root / L"music" / L"sub";
    fs::create_directories(music, ec);
    const fs::path wav = music / L"song.wav";
    CHECK(write_bytes(wav, make_wav(44100, 4410, 1)));

    Track library_track;
    library_track.path = L"X:\\Lib\\Track.mp3";
    library_track.title = L"Lib Song";
    library_track.artist = L"Lib Artist";
    library_track.duration_sec = 200.0;
    library_track.format_ext = L"mp3";
    Track unused;
    unused.path = L"X:\\Lib\\Unused.mp3";
    const std::vector<Track> existing = { library_track, unused };

    const fs::path source_dir = root / L"source";
    fs::create_directories(source_dir, ec);
    const fs::path source = source_dir / L"Mix.m3u8";
    const std::string m3u_text =
        "#EXTM3U\r\n"
        "#EXTINF:0,Relative\n"
        "..\\music\\sub\\song.wav\r\n"
        "#EXTINF:200,Lowercase library path\n"
        "x:\\lib\\track.MP3\r\n"
        "C:\\Missing\\ghost.mp3\r\n"
        "C:\\Missing\\notes.txt\r\n";
    CHECK(write_bytes(source, m3u_text));

    const fs::path dir = root / L"playlists";
    SavedPlaylist out;
    CHECK(import_playlist_m3u8_from(dir.wstring(), source.wstring(), existing, L"", out));
    CHECK_EQ(out.name, std::wstring(L"Mix"));
    CHECK_EQ(out.tracks.size(), static_cast<size_t>(2));
    if (out.tracks.size() == 2) {
        CHECK_EQ(out.tracks[0].path, wav.wstring());
        CHECK_EQ(out.tracks[0].title, std::wstring(L"song"));
        CHECK_EQ(out.tracks[1].path, library_track.path);
        CHECK_EQ(out.tracks[1].title, library_track.title);
        CHECK_EQ(out.tracks[1].artist, library_track.artist);
        CHECK(std::fabs(out.tracks[1].duration_sec - 200.0) < 1e-9);
    }

    // Saving it makes the next import pick a unique name.
    CHECK(save_playlist_to(dir.wstring(), out.name, out.tracks));
    SavedPlaylist again;
    CHECK(import_playlist_m3u8_from(dir.wstring(), source.wstring(), existing, L"", again));
    CHECK_EQ(again.name, std::wstring(L"Mix (2)"));
    CHECK_EQ(again.tracks.size(), static_cast<size_t>(2));

    SavedPlaylist custom;
    CHECK(import_playlist_m3u8_from(dir.wstring(), source.wstring(), existing, L"Custom Name",
                                    custom));
    CHECK_EQ(custom.name, std::wstring(L"Custom Name"));

    // A source starting with a BOM and using LF relative entries also works.
    const fs::path bom_source = source_dir / L"Bom.m3u";
    CHECK(write_bytes(bom_source,
                      "\xEF\xBB\xBF#EXTM3U\n..\\music\\sub\\song.wav\n"));
    SavedPlaylist bom_out;
    CHECK(import_playlist_m3u8_from(dir.wstring(), bom_source.wstring(), existing, L"", bom_out));
    CHECK_EQ(bom_out.name, std::wstring(L"Bom"));
    CHECK_EQ(bom_out.tracks.size(), static_cast<size_t>(1));
    if (bom_out.tracks.size() == 1)
        CHECK_EQ(bom_out.tracks[0].path, wav.wstring());

    // Missing source file fails cleanly.
    SavedPlaylist missing;
    CHECK(!import_playlist_m3u8_from(dir.wstring(), (root / L"nope.m3u8").wstring(), existing, L"",
                                     missing));
    CHECK(missing.tracks.empty());

    // Corruption / broken playlist files fail cleanly with no partial playlist.
    const fs::path broken = source_dir / L"Broken.m3u8";
    CHECK(write_bytes(broken, "\x00\x01\x02not a playlist\r\ngarbage\xFF\xFE\r\n"));
    SavedPlaylist broken_out;
    broken_out.tracks.push_back(library_track);
    CHECK(!import_playlist_m3u8_from(dir.wstring(), broken.wstring(), existing, L"", broken_out));
    CHECK(broken_out.tracks.empty());
    const fs::path empty = source_dir / L"Empty.m3u8";
    CHECK(write_bytes(empty, ""));
    SavedPlaylist empty_out;
    CHECK(!import_playlist_m3u8_from(dir.wstring(), empty.wstring(), existing, L"", empty_out));
    CHECK(empty_out.tracks.empty());

    fs::remove_all(root, ec);
}

} // namespace

void run_playlist_tests()
{
    test_m3u_roundtrip();
    test_m3u_parse_variants();
    test_playlist_naming_helpers();
    test_playlist_storage();
    test_playlist_import();
}
