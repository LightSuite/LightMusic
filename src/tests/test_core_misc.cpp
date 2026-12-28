#include "test_core_common.h"

namespace core_tests {

void test_formatting()
{
    CHECK_EQ(format_duration(0.0), std::wstring(L"0:00"));
    CHECK_EQ(format_duration(-5.0), std::wstring(L"0:00"));
    CHECK_EQ(format_duration(3.9), std::wstring(L"0:03"));
    CHECK_EQ(format_duration(222.9), std::wstring(L"3:42"));
    CHECK_EQ(format_duration(59.99), std::wstring(L"0:59"));
    CHECK_EQ(format_duration(60.0), std::wstring(L"1:00"));
    CHECK_EQ(format_duration(3723.0), std::wstring(L"1:02:03"));
    CHECK_EQ(format_duration(36000.0), std::wstring(L"10:00:00"));
    CHECK_EQ(format_total_duration(0.0), std::wstring(L"0s"));
    CHECK_EQ(format_total_duration(42.4), std::wstring(L"42s"));
    CHECK_EQ(format_total_duration(312.0), std::wstring(L"5m 12s"));
    CHECK_EQ(format_total_duration(3720.0), std::wstring(L"1h 2m"));

    CHECK_EQ(format_number(0), std::wstring(L"0"));
    CHECK_EQ(format_number(999), std::wstring(L"999"));
    CHECK_EQ(format_number(1000), std::wstring(L"1,000"));
    CHECK_EQ(format_number(12430), std::wstring(L"12,430"));
    CHECK_EQ(format_number(1234567), std::wstring(L"1,234,567"));

    CHECK_EQ(format_file_size(0), std::wstring(L"0 B"));
    CHECK_EQ(format_file_size(512), std::wstring(L"512 B"));
    CHECK_EQ(format_file_size(1024), std::wstring(L"1.0 KB"));
    CHECK_EQ(format_file_size(1536), std::wstring(L"1.5 KB"));
    CHECK_EQ(format_file_size(4404019), std::wstring(L"4.2 MB"));
    CHECK_EQ(format_file_size(5ull * 1024 * 1024 * 1024), std::wstring(L"5.0 GB"));

    CHECK_EQ(format_bitrate(0), std::wstring(L""));
    CHECK_EQ(format_bitrate(320), std::wstring(L"320 kbps"));

    CHECK_EQ(format_sample_rate(0), std::wstring(L""));
    CHECK_EQ(format_sample_rate(8000), std::wstring(L"8 kHz"));
    CHECK_EQ(format_sample_rate(22050), std::wstring(L"22.05 kHz"));
    CHECK_EQ(format_sample_rate(44100), std::wstring(L"44.1 kHz"));
    CHECK_EQ(format_sample_rate(48000), std::wstring(L"48 kHz"));

    CHECK_EQ(format_audio_info(44100, 2, 16), std::wstring(L"44.1 kHz / Stereo / 16-bit"));
    CHECK_EQ(format_audio_info(0, 1, 0), std::wstring(L"Mono"));
    CHECK_EQ(format_audio_info(0, 6, 0), std::wstring(L"6 ch"));
    CHECK_EQ(format_audio_info(0, 0, 24), std::wstring(L"24-bit"));
    CHECK_EQ(format_audio_info(0, 0, 0), std::wstring(L""));

    CHECK_EQ(to_lower_ascii(L"AbC.MP3-\u00C9"), std::wstring(L"abc.mp3-\u00C9"));
    CHECK_EQ(trim_ws(L" \t\r\n hello \r\n"), std::wstring(L"hello"));
    CHECK_EQ(trim_ws(L" \t "), std::wstring(L""));

    // _into/_buf forms match the allocating helpers and always NUL-terminate.
    const double durations[] = {0.0, -5.0, 222.9, 3723.0, 36000.0};
    for (double d : durations) {
        const std::wstring expected = format_duration(d);
        std::wstring into = L"stale";
        format_duration_into(d, into);
        CHECK_EQ(into, expected);
        wchar_t buf[32] = L"stale";
        format_duration_buf(d, buf, 32);
        CHECK_EQ(std::wstring(buf), expected);
    }
    wchar_t dur_small[5] = L"xxxx";
    format_duration_buf(3723.0, dur_small, 5);
    CHECK_EQ(std::wstring(dur_small), std::wstring(L"1:02"));
    wchar_t dur_tiny[1] = { L'x' };
    format_duration_buf(10.0, dur_tiny, 1);
    CHECK_EQ(dur_tiny[0], L'\0');
    format_duration_buf(10.0, nullptr, 0);
    format_duration_buf(10.0, dur_small, 0);

    const uint64_t sizes[] = {0ull, 512ull, 1024ull, 1536ull, 4404019ull,
                              1536ull * 1024ull * 1024ull,
                              5ull * 1024ull * 1024ull * 1024ull,
                              1024ull * 1024ull * 1024ull * 1024ull};
    for (uint64_t b : sizes) {
        const std::wstring expected = format_file_size(b);
        std::wstring into = L"stale";
        format_file_size_into(b, into);
        CHECK_EQ(into, expected);
        wchar_t buf[32] = L"stale";
        format_file_size_buf(b, buf, 32);
        CHECK_EQ(std::wstring(buf), expected);
    }
    CHECK_EQ(format_file_size(1536ull * 1024ull * 1024ull), std::wstring(L"1.5 GB"));
    CHECK_EQ(format_file_size(5ull * 1024ull * 1024ull * 1024ull), std::wstring(L"5.0 GB"));
    CHECK_EQ(format_file_size(1024ull * 1024ull * 1024ull * 1024ull), std::wstring(L"1024.0 GB"));
    wchar_t size_small[5] = L"xxxx";
    format_file_size_buf(4404019ull, size_small, 5);
    CHECK_EQ(std::wstring(size_small), std::wstring(L"4.2 "));

    const uint32_t bitrates[] = {0u, 1u, 320u, 1411u};
    for (uint32_t k : bitrates) {
        const std::wstring expected = format_bitrate(k);
        std::wstring into = L"stale";
        format_bitrate_into(k, into);
        CHECK_EQ(into, expected);
        wchar_t buf[32] = L"stale";
        format_bitrate_buf(k, buf, 32);
        CHECK_EQ(std::wstring(buf), expected);
    }
    wchar_t br_small[4] = L"xxx";
    format_bitrate_buf(320u, br_small, 4);
    CHECK_EQ(std::wstring(br_small), std::wstring(L"320"));

    CHECK_EQ(format_extension_upper(L"flac", L"C:\\a.mp3"), std::wstring(L"FLAC"));
    CHECK_EQ(format_extension_upper(L"", L"C:\\dir.v1\\song.flac"), std::wstring(L"FLAC"));
    CHECK_EQ(format_extension_upper(L"", L"C:\\dir.v1\\noext"), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L"C:\\dir.v1\\"), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L"trailing."), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L""), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L".mp3"), std::wstring(L"MP3"));
    std::wstring ext_into = L"stale";
    format_extension_upper_into(L"", L"C:/Music/song.Mp3", ext_into);
    CHECK_EQ(ext_into, std::wstring(L"MP3"));
    wchar_t ext_buf[16] = L"stale";
    format_extension_upper_buf(L"ogg", L"ignored.mp3", ext_buf, 16);
    CHECK_EQ(std::wstring(ext_buf), std::wstring(L"OGG"));
    wchar_t ext_small[4] = L"xxx";
    format_extension_upper_buf(L"flac", L"", ext_small, 4);
    CHECK_EQ(std::wstring(ext_small), std::wstring(L"FLA"));
}

void test_utf8_helpers()
{
    const std::wstring unicode = L"Caf\u00E9 \u97F3\u697D \U0001F3B5";
    const std::string utf8 = wide_to_utf8(unicode);
    CHECK_EQ(utf8, std::string("Caf\xC3\xA9 \xE9\x9F\xB3\xE6\xA5\xBD \xF0\x9F\x8E\xB5"));
    CHECK_EQ(utf8_to_wide(utf8), unicode);
    CHECK_EQ(utf8_to_wide(reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size()), unicode);
    CHECK(utf8_is_valid(reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size()));
    CHECK(utf8_is_valid(nullptr, 0));
    CHECK(utf8_to_wide(static_cast<const uint8_t*>(nullptr), 0).empty());
    CHECK(utf8_to_wide(std::string_view()).empty());

    std::string appended = "prefix:";
    append_wide_as_utf8(appended, unicode);
    CHECK_EQ(appended, std::string("prefix:") + utf8);

    std::string cps;
    append_codepoint_utf8(cps, 0x24);
    append_codepoint_utf8(cps, 0xA2);
    append_codepoint_utf8(cps, 0x20AC);
    append_codepoint_utf8(cps, 0x1F3B5);
    CHECK_EQ(cps, std::string("$\xC2\xA2\xE2\x82\xAC\xF0\x9F\x8E\xB5"));
    CHECK_EQ(utf8_to_wide(cps), std::wstring(L"$\u00A2\u20AC\U0001F3B5"));

    std::wstring cp16;
    append_codepoint_utf16(cp16, 0x24);
    append_codepoint_utf16(cp16, 0x1F3B5);
    CHECK_EQ(cp16, std::wstring(L"$\U0001F3B5"));
    std::wstring bad16;
    append_codepoint_utf16(bad16, 0xD800);
    append_codepoint_utf16(bad16, 0x110000);
    CHECK_EQ(bad16, std::wstring(L"\uFFFD\uFFFD"));

    // Unpaired surrogates in UTF-16 become U+FFFD in UTF-8.
    std::wstring lone;
    lone.push_back(static_cast<wchar_t>(0xD83C));
    lone += L"x";
    lone.push_back(static_cast<wchar_t>(0xDFB5));
    CHECK_EQ(wide_to_utf8(lone), std::string("\xEF\xBF\xBDx\xEF\xBF\xBD"));

    auto is_valid = [](std::initializer_list<uint8_t> bytes) {
        const std::vector<uint8_t> v(bytes);
        return utf8_is_valid(v.data(), v.size());
    };
    CHECK(is_valid({0x00, 0x7F, 0xC2, 0xA2, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x8E, 0xB5}));
    CHECK(!is_valid({0x80}));
    CHECK(!is_valid({0xC3}));
    CHECK(!is_valid({0xC3, 0x28}));
    CHECK(!is_valid({0xC0, 0xAF})); // overlong
    CHECK(!is_valid({0xED, 0xA0, 0x80})); // surrogate
    CHECK(!is_valid({0xF4, 0x90, 0x80, 0x80})); // > U+10FFFF

    const std::vector<uint8_t> malformed = {'A', 0xC3, 'B'};
    CHECK_EQ(utf8_to_wide(malformed.data(), malformed.size()), std::wstring(L"A\uFFFDB"));
    const std::vector<uint8_t> truncated = {'A', 0xC3};
    CHECK_EQ(utf8_to_wide(truncated.data(), truncated.size()), std::wstring(L"A\uFFFD"));

    const std::vector<uint8_t> overlong = {0xE0, 0x80, 0x80};
    CHECK_EQ(utf8_to_wide(overlong.data(), overlong.size(), false, Utf8InvalidPolicy::ConsumeSingleByte),
             std::wstring(L"\uFFFD\uFFFD\uFFFD"));
    CHECK_EQ(utf8_to_wide(overlong.data(), overlong.size(), false, Utf8InvalidPolicy::ConsumeSequence),
             std::wstring(L"\uFFFD"));

    const std::string with_nul("AB\0CD", 5);
    CHECK_EQ(utf8_to_wide(std::string_view(with_nul), true), std::wstring(L"AB"));
    CHECK_EQ(utf8_to_wide(std::string_view(with_nul), false), std::wstring(L"AB\0CD", 5));

    const std::wstring u16_text = L"A\u00E9\u20AC\U0001F3B5";
    const std::vector<uint8_t> le = utf16le(u16_text, false);
    CHECK_EQ(utf16_to_wide(le.data(), le.size(), false), u16_text);
    std::vector<uint8_t> be;
    for (size_t i = 0; i + 1 < le.size(); i += 2) {
        be.push_back(le[i + 1]);
        be.push_back(le[i]);
    }
    CHECK_EQ(utf16_to_wide(be.data(), be.size(), true), u16_text);
    CHECK(utf16_to_wide(nullptr, 0, false).empty());

    std::vector<uint8_t> nul16;
    put_le16(nul16, 'A');
    put_le16(nul16, 0);
    put_le16(nul16, 'B');
    CHECK_EQ(utf16_to_wide(nul16.data(), nul16.size(), false, true), std::wstring(L"A"));
    CHECK_EQ(utf16_to_wide(nul16.data(), nul16.size(), false, false), std::wstring(L"A\0B", 3));

    std::vector<uint8_t> bad_le;
    put_le16(bad_le, 0xD800);
    put_le16(bad_le, 0x0041);
    put_le16(bad_le, 0xDC00);
    put_le16(bad_le, 0x1234);
    CHECK_EQ(utf16_to_wide(bad_le.data(), bad_le.size(), false),
             std::wstring(L"\uFFFDA\uFFFD\u1234"));
    CHECK_EQ(utf16_to_wide(bad_le.data(), bad_le.size() - 1, false), std::wstring(L"\uFFFDA\uFFFD"));
}

void test_text_fold_and_paths()
{
    CHECK_EQ(text_fold_key(L"AbC.MP3"), std::wstring(L"abc.mp3"));
    CHECK_EQ(text_fold_key(L""), std::wstring(L""));
    CHECK_EQ(text_fold_key(L"\u00C4BC"), std::wstring(L"\u00E4bc"));
    CHECK(text_fold_equals(L"Alpha", L"aLPHA"));
    CHECK(text_fold_equals(L"\u00C4BC", L"\u00E4bc"));
    CHECK(!text_fold_equals(L"alpha", L"beta"));
    CHECK_EQ(text_fold_compare(L"alpha", L"BETA"), -1);
    CHECK_EQ(text_fold_compare(L"BETA", L"alpha"), 1);
    CHECK_EQ(text_fold_compare(L"same", L"same"), 0);
    CHECK_EQ(text_fold_compare(L"abc", L"ABD"), -1);
    // Folded ties fall back to an exact lexicographic compare.
    CHECK_EQ(text_fold_compare(L"Alpha", L"alpha"), -1);
    CHECK_EQ(text_fold_compare(L"alpha", L"Alpha"), 1);
    // Natural ordering: numeric runs by value, separators ignored.
    CHECK(text_fold_compare(L"Track 2", L"Track 10") < 0);
    CHECK(text_fold_compare(L"vol  (1)", L"vol  (2)") < 0);
    CHECK(text_fold_compare(L"vol  (2)", L"vol  (10)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion vol  (113)",
                            L"Trance In Motion vol (114)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion vol (120)",
                            L"Trance In Motion vol.(121)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion vol.(280)",
                            L"Trance In Motion Vol.281 (2019)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion Vol.299 (2020)",
                            L"Trance In Motion Vol.300 (2020)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion (Loved Ones We've Lost) Mix",
                            L"Trance In Motion vol  (1)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion (Still The Only Thing On My Mind) Mix",
                            L"Trance In Motion vol  (1)") < 0);

    // Name ordering: numbered names first by default, toggleable globally.
    CHECK(text_numbered_first());
    CHECK(text_name_compare(L"Trance In Motion vol  (1)",
                            L"Trance In Motion (Loved Ones We've Lost) Mix") < 0);
    CHECK(text_name_compare(L"Trance In Motion vol  (1)",
                            L"Trance In Motion (Still The Only Thing On My Mind) Mix") < 0);
    CHECK(text_name_compare(L"Trance In Motion vol  (10)",
                            L"Trance In Motion vol  (2)") > 0);
    CHECK(text_name_compare(L"CD1", L"Bonus") < 0);
    CHECK(text_name_compare(L"(01) Intro", L"Outro") < 0);
    // Digits inside media extensions are not numbering tokens.
    CHECK(text_name_compare(L"a.flac", L"z.mp3") < 0);
    CHECK(text_name_compare(L"a.wav", L"z.m4a") < 0);
    CHECK(text_name_compare(L"Vol.2", L"Bonus") < 0);
    // Shared parent path digits must not mask numbered-first on the leaf.
    CHECK(text_path_compare(
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (1)",
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion (Loved Ones We've Lost) Mix") <
          0);
    CHECK(text_path_compare(
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (2)",
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (10)") < 0);
    text_set_numbered_first(false);
    CHECK(!text_numbered_first());
    CHECK(text_name_compare(L"Trance In Motion (Loved Ones We've Lost) Mix",
                            L"Trance In Motion vol  (1)") < 0);
    CHECK(text_name_compare(L"Bonus", L"CD1") < 0);
    CHECK(text_name_compare(L"Trance In Motion vol  (2)",
                            L"Trance In Motion vol  (10)") < 0);
    CHECK(text_path_compare(
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion (Loved Ones We've Lost) Mix",
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (1)") < 0);
    text_set_numbered_first(true);
    CHECK(text_numbered_first());

    CHECK_EQ(path_trimmed_dir(L"C:\\Music\\Rock\\\\"), std::wstring(L"C:\\Music\\Rock"));
    CHECK_EQ(path_trimmed_dir(L"C:/Music/Rock/"), std::wstring(L"C:/Music/Rock"));
    CHECK_EQ(path_trimmed_dir(L"F:\\"), std::wstring(L"F:\\"));
    CHECK_EQ(path_trimmed_dir(L"F:\\\\"), std::wstring(L"F:\\"));
    CHECK_EQ(path_trimmed_dir(L""), std::wstring(L""));

    CHECK_EQ(path_display_name(L"F:\\A\\B\\"), std::wstring(L"B"));
    CHECK_EQ(path_display_name(L"F:/A/B"), std::wstring(L"B"));
    CHECK_EQ(path_display_name(L"F:\\"), std::wstring(L"F:\\"));
    CHECK_EQ(path_display_name(L"song.mp3"), std::wstring(L"song.mp3"));
    CHECK_EQ(path_display_name(L""), std::wstring(L""));

    CHECK_EQ(path_fold_key(L"C:/Music/Rock/"), std::wstring(L"c:\\music\\rock"));
    CHECK_EQ(path_fold_key(L"C:\\M\u00DASICA\\Rock"), std::wstring(L"c:\\m\u00FAsica\\rock"));
    CHECK(path_equals(L"C:/Music/Rock/", L"c:\\music\\rock"));
    CHECK(!path_equals(L"C:\\Music\\Rock", L"C:\\Music\\Rock2"));

    CHECK(path_is_within_folder(L"C:\\Music\\Rock\\a.mp3", L"C:\\Music\\Rock"));
    CHECK(path_is_within_folder(L"C:\\Music\\Rock\\a.mp3", L"C:/MUSIC/rock/"));
    CHECK(path_is_within_folder(L"C:\\Music\\Rock", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"C:\\Music\\Rocky\\a.mp3", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"D:\\Music\\Rock\\a.mp3", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"C:\\Music\\Rock\\a.mp3", L""));
    CHECK(path_is_within_folder(L"F:\\song.mp3", L"F:\\"));

    CHECK_EQ(parent_folder_path(L"C:\\Music\\Rock"), std::wstring(L"C:\\Music"));
    CHECK_EQ(parent_folder_path(L"C:\\Music"), std::wstring(L"C:\\"));
    CHECK_EQ(parent_folder_path(L"C:\\"), std::wstring(L""));
    CHECK_EQ(parent_folder_path(L"F:\\Album\\"), std::wstring(L"F:\\"));
    CHECK_EQ(parent_folder_path(L"relative"), std::wstring(L""));
    CHECK_EQ(parent_folder_path(L""), std::wstring(L""));
}

void test_sections()
{
    auto mk = [](const wchar_t* path, const wchar_t* artist, const wchar_t* album,
                 const wchar_t* album_artist, int64_t root_id) {
        Track t;
        t.path = path;
        t.artist = artist != nullptr ? artist : L"";
        t.album = album != nullptr ? album : L"";
        t.album_artist = album_artist != nullptr ? album_artist : L"";
        t.root_id = root_id;
        return t;
    };

    Track both = mk(L"C:\\Music\\AlbumA\\01.mp3", L"Artist X", L"Album A", nullptr, -1);
    const TrackSection s = track_section_for_track(both);
    CHECK_EQ(s.key, L"f:" + path_fold_key(L"C:\\Music\\AlbumA"));
    CHECK_EQ(s.label, std::wstring(L"Artist X - Album A"));

    Track album_only = mk(L"C:\\Music\\AlbumA\\02.mp3", L"", L"Album A", nullptr, -1);
    CHECK_EQ(track_section_for_track(album_only).key, s.key);
    CHECK_EQ(track_section_for_track(album_only).label, std::wstring(L"Album A"));

    Track artist_fallback = mk(L"C:\\Music\\AlbumA\\03.mp3", L"  ", L"Album A", L"Various", -1);
    CHECK_EQ(track_section_for_track(artist_fallback).label, std::wstring(L"Various - Album A"));

    Track folder_label = mk(L"C:\\Music\\Folder Leaf\\04.mp3", L"", L"", nullptr, -1);
    const TrackSection leaf_section = track_section_for_track(folder_label);
    CHECK_EQ(leaf_section.key, L"f:" + path_fold_key(L"C:\\Music\\Folder Leaf"));
    CHECK_EQ(leaf_section.label, std::wstring(L"Folder Leaf"));

    Track no_parent = mk(L"loose.mp3", L"", L"", nullptr, -1);
    const TrackSection fallback = track_section_for_track(no_parent);
    CHECK_EQ(fallback.key, std::wstring(L"a:\x1f"));
    CHECK_EQ(fallback.label, std::wstring(L"Unknown album"));
    Track no_parent_artist = mk(L"loose.mp3", L"Some Artist", L"", nullptr, -1);
    CHECK_EQ(track_section_for_track(no_parent_artist).label, std::wstring(L"Unknown album"));
    Track no_parent_fields = mk(L"loose.mp3", L"Some Artist", L"Disc", nullptr, -1);
    CHECK_EQ(track_section_for_track(no_parent_fields).key,
             std::wstring(L"a:some artist\x1f" L"disc"));

    const std::vector<std::wstring> roots = {L"C:\\Music"};
    SmartViewOptions opts;
    opts.roots = &roots;
    opts.folder_fallback = true;
    Track folder_fallback = mk(L"C:\\Music\\Band\\Record\\Disc 1\\01.mp3", L"", L"", nullptr, 0);
    const TrackSection eff = track_section_for_track(folder_fallback, opts);
    CHECK_EQ(eff.key, L"f:" + path_fold_key(L"C:\\Music\\Band\\Record\\Disc 1"));
    CHECK_EQ(eff.label, std::wstring(L"Band - Record"));
    SmartViewOptions no_fallback;
    no_fallback.roots = &roots;
    no_fallback.folder_fallback = false;
    CHECK_EQ(track_section_for_track(folder_fallback, no_fallback).label, std::wstring(L"Disc 1"));

    const std::vector<Track> ordered = {
        mk(L"C:\\Music\\AlbumA\\01.mp3", L"Artist X", L"Album A", nullptr, -1),
        mk(L"C:\\Music\\AlbumA\\02.mp3", L"Other", L"Other Album", nullptr, -1),
        mk(L"C:\\Music\\AlbumB\\01.mp3", L"Artist Y", L"Album B", nullptr, -1),
        mk(L"C:\\Music\\AlbumA\\03.mp3", L"Artist X", L"Album A", nullptr, -1),
    };
    const std::vector<TrackSectionSpan> spans = build_track_sections(ordered);
    CHECK_EQ(spans.size(), static_cast<size_t>(3));
    if (spans.size() == 3) {
        CHECK_EQ(spans[0].row_start, static_cast<size_t>(0));
        CHECK_EQ(spans[0].key, L"f:" + path_fold_key(L"C:\\Music\\AlbumA"));
        CHECK_EQ(spans[0].label, std::wstring(L"Artist X - Album A"));
        CHECK_EQ(spans[1].row_start, static_cast<size_t>(2));
        CHECK_EQ(spans[1].key, L"f:" + path_fold_key(L"C:\\Music\\AlbumB"));
        CHECK_EQ(spans[1].label, std::wstring(L"Artist Y - Album B"));
        CHECK_EQ(spans[2].row_start, static_cast<size_t>(3));
        CHECK_EQ(spans[2].key, spans[0].key);
        CHECK_EQ(spans[2].label, std::wstring(L"Artist X - Album A"));
    }
    CHECK(build_track_sections({}).empty());

    // Queue group headers: only a local file with a real album tag shows
    // one. Label is "Artist - Album" with an effective artist, else album.
    const QueueGroup local_both = queue_group_for_track(both);
    CHECK(local_both.show);
    CHECK_EQ(local_both.label, std::wstring(L"Artist X - Album A"));
    CHECK_EQ(local_both.key, std::wstring(L"a:artist x\x1f" L"album a"));
    const QueueGroup local_album_only = queue_group_for_track(album_only);
    CHECK(local_album_only.show);
    CHECK_EQ(local_album_only.label, std::wstring(L"Album A"));
    const QueueGroup local_va = queue_group_for_track(artist_fallback);
    CHECK(local_va.show);
    CHECK_EQ(local_va.label, std::wstring(L"Various - Album A"));

    // Untagged local tracks (folder leaf or not) never show a header --
    // and never an "Unknown album" one.
    CHECK(!queue_group_for_track(folder_label).show);
    CHECK(queue_group_for_track(folder_label).label.empty());
    CHECK(!queue_group_for_track(no_parent).show);
    CHECK(!queue_group_for_track(no_parent_artist).show);
    Track blank_album = mk(L"C:\\Music\\AlbumA\\05.mp3", L"Artist X", L"  ", nullptr, -1);
    CHECK(!queue_group_for_track(blank_album).show);
    Track unknown_album = mk(L"C:\\Music\\AlbumA\\06.mp3", L"Artist X", L"Unknown Album", nullptr, -1);
    CHECK(!queue_group_for_track(unknown_album).show);

    // YouTube tracks carry a synthetic playlist title as their album:
    // no header, for songs and playlist tracks alike.
    Track yt_song = mk(L"youtube:abc123", L"Channel", L"", nullptr, -1);
    CHECK(!queue_group_for_track(yt_song).show);
    Track yt_playlist = mk(L"youtube:def456", L"Channel", L"Some Playlist", nullptr, -1);
    CHECK(!queue_group_for_track(yt_playlist).show);
    CHECK(queue_group_for_track(yt_playlist).label.empty());

    // Radio stations: stream paths never show a header, even if an album
    // field were populated; scheme matching is case-insensitive.
    Track radio = mk(L"http://stream.example.com/live", L"", L"Some Group", nullptr, -1);
    CHECK(!queue_group_for_track(radio).show);
    Track radio_upper = mk(L"HTTPS://stream.example.com/live", L"", L"Some Group", nullptr, -1);
    CHECK(!queue_group_for_track(radio_upper).show);
}

// Dev-mode identity: without --dev / *-DEV the process must behave exactly
// as the production build always did (prod folder leaf, dev flag off).
void test_dev_identity()
{
    CHECK(!lm_dev_mode());
    CHECK(std::wstring(lm_data_folder_name()) == L"LightMusic");
    lm_set_dev_mode(true);
    CHECK(lm_dev_mode());
    CHECK(std::wstring(lm_data_folder_name()) == L"LightMusic-DEV");
    lm_set_dev_mode(false);
    CHECK(!lm_dev_mode());
    CHECK(std::wstring(lm_data_folder_name()) == L"LightMusic");
}

} // namespace core_tests
