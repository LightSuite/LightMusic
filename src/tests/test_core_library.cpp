#include "test_core_common.h"

namespace core_tests {

void test_scan()
{
    CHECK_EQ(extension_of(L"C:\\a.b\\song.MP3"), std::wstring(L"mp3"));
    CHECK_EQ(extension_of(L"C:\\dir.with.dot\\noext"), std::wstring(L""));
    CHECK_EQ(extension_of(L"archive.tar.FLAC"), std::wstring(L"flac"));
    CHECK_EQ(extension_of(L"C:\\dir.with.dot\\"), std::wstring(L""));
    CHECK_EQ(extension_of(L"trailing."), std::wstring(L""));
    CHECK_EQ(extension_of(L""), std::wstring(L""));
    CHECK_EQ(extension_of(L".mp3"), std::wstring(L"mp3"));

    static const wchar_t* const kSupported[] = {L"mp3", L"wav", L"flac", L"aac", L"m4a", L"mp4", L"m4b",
                                                L"wma", L"mp2", L"ogg", L"oga", L"aif", L"aiff", L"opus"};
    for (const wchar_t* ext : kSupported) {
        CHECK(is_supported_audio_ext(ext));
    }
    CHECK(!is_supported_audio_ext(L"wv"));
    CHECK(!is_supported_audio_ext(L"txt"));
    CHECK(!is_supported_audio_ext(L""));
    CHECK(is_supported_audio_ext(L"MP3"));

    const fs::path dir = make_core_test_dir(L"scan");
    const fs::path root = dir / L"root";
    std::error_code ec;
    fs::create_directories(root / L"sub" / L"deep", ec);
    CHECK(write_bytes(root / L"b.MP3", {1}));
    CHECK(write_bytes(root / L"a.flac", {1}));
    CHECK(write_bytes(root / L"notes.txt", {1}));
    CHECK(write_bytes(root / L"noext", {1}));
    CHECK(write_bytes(root / L"sub" / L"c.wav", {1}));
    CHECK(write_bytes(root / L"sub" / L"deep" / L"d.AIFF", {1}));
    CHECK(write_bytes(root / L"sub" / L"e.opus", {1}));
    CHECK(write_bytes(root / L"sub" / L"Z.ogg", {1}));

    const std::vector<std::wstring> found = list_audio_files(root.wstring());
    CHECK_EQ(found.size(), static_cast<size_t>(6));
    if (found.size() == 6) {
        CHECK(found[0] == (root / L"a.flac").wstring());
        CHECK(found[1] == (root / L"b.MP3").wstring());
        CHECK(found[2] == (root / L"sub" / L"c.wav").wstring());
        CHECK(found[3] == (root / L"sub" / L"deep" / L"d.AIFF").wstring());
        CHECK(found[4] == (root / L"sub" / L"e.opus").wstring());
        CHECK(found[5] == (root / L"sub" / L"Z.ogg").wstring());
    }
    const std::vector<std::wstring> again = list_audio_files(root.wstring());
    CHECK(again == found);
    CHECK(list_audio_files((dir / L"missing").wstring()).empty());
    CHECK(list_audio_files((root / L"a.flac").wstring()).empty());
    CHECK(list_audio_files(L"").empty());

    fs::remove_all(dir, ec);
}

void test_library()
{
    auto mk = [](const wchar_t* path, const wchar_t* title, const wchar_t* artist, const wchar_t* album,
                 const wchar_t* ext, double duration, int64_t root_id) {
        Track t;
        t.path = path;
        t.title = title;
        t.artist = artist;
        t.album = album;
        t.format_ext = ext;
        t.duration_sec = duration;
        t.file_size = 1000;
        t.root_id = root_id;
        return t;
    };

    std::vector<Track> tracks;
    tracks.push_back(mk(L"C:\\Music\\Rock\\a.mp3", L"Alpha", L"The Rockers", L"First", L"mp3", 200.0, 0));
    tracks.push_back(mk(L"C:\\Music\\Rock\\b.flac", L"beta", L"", L"First", L"flac", 100.0, 0));
    tracks.push_back(mk(L"C:\\Music\\Rock2\\c.wav", L"", L"M\u00FAsica", L"Second", L"wav", 300.0, 1));
    tracks.push_back(mk(L"C:\\Music\\Jazz\\d.m4a", L"Delta", L"Miles", L"", L"m4a", 100.0, 1));
    tracks.push_back(mk(L"C:\\Music\\Rock\\E.ogg", L"alpha", L"The Rockers", L"First", L"ogg", 50.0, 0));

    Library lib;
    CHECK_EQ(lib.size(), static_cast<size_t>(0));
    lib.set_tracks(std::move(tracks));
    CHECK_EQ(lib.size(), static_cast<size_t>(5));
    CHECK_EQ(lib.tracks().size(), static_cast<size_t>(5));

    std::vector<uint32_t> out;
    TrackQuery q;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1, 2, 3}));

    q.filter = L"ROCK";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1, 2}));

    q = TrackQuery();
    q.filter = L"unknown artist";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({1}));

    q = TrackQuery();
    q.filter = L"M\u00DASICA";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2}));

    q = TrackQuery();
    q.root_id = 1;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2, 3}));

    q = TrackQuery();
    q.root_id = 0;
    q.sort_column = 3;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({4, 1, 0}));

    q = TrackQuery();
    q.sort_column = 3;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({4, 1, 3, 0, 2}));
    q.sort_descending = true;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2, 0, 1, 3, 4}));

    q = TrackQuery();
    q.sort_column = 1;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({3, 2, 0, 4, 1}));

    q = TrackQuery();
    q.sort_column = 4;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({1, 3, 0, 4, 2}));

    q = TrackQuery();
    q.sort_column = 5;
    lib.query(q, out);
    // Segment-wise natural path order with numbered-first segments:
    // numbered Rock2 first, then Jazz, then Rock (a, b, E).
    CHECK(out == std::vector<uint32_t>({2, 3, 0, 1, 4}));

    q = TrackQuery();
    q.sort_column = 2;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1, 2, 3}));

    q = TrackQuery();
    q.folder_prefix = L"C:\\Music\\Rock";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1}));

    q.folder_prefix = L"c:\\music\\rock\\";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1}));

    q.folder_prefix = L"C:\\Music\\Rock2";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2}));

    q.folder_prefix = L"C:\\Music\\Rock\\a.mp3";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0}));

    q = TrackQuery();
    q.filter = L"rock";
    q.folder_prefix = L"C:\\Music\\Rock";
    q.root_id = 0;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1}));

    const LibraryStats stats = lib.stats();
    CHECK_EQ(stats.track_count, static_cast<size_t>(5));
    CHECK(std::fabs(stats.total_duration_sec - 750.0) < 1e-9);
    CHECK_EQ(stats.total_bytes, static_cast<uint64_t>(5000));

    lib.clear();
    CHECK_EQ(lib.size(), static_cast<size_t>(0));
    lib.query(TrackQuery(), out);
    CHECK(out.empty());
}

void test_cache()
{
    std::wstring tricky = L"C:\\M\u00FAsica\\";
    tricky.push_back(L'\t');
    tricky += L"tab";
    tricky.push_back(L'\n');
    tricky += L"line";
    tricky.push_back(L'\r');
    tricky += L"cr\\slash \u97F3\u697D \U0001F3B5";

    Track a;
    a.path = tricky;
    a.title = L"Title\twith tab";
    a.artist = L"Artista\nNuevo";
    a.album = L"Album\\Backslash";
    a.album_artist = L"\u00C4lbum \u00C5rtist";
    a.genre = L"R&B\rPop";
    a.format_ext = L"flac";
    a.track_no = 7;
    a.year = 2021;
    a.sample_rate = 44100;
    a.channels = 2;
    a.bitrate_kbps = 987;
    a.bits_per_sample = 16;
    a.duration_sec = 234.567;
    a.file_size = 1234567890123ull;
    a.mtime_unix = -1234567890;
    a.root_id = -1;
    a.has_replaygain_track = true;
    a.replaygain_track_gain_db = -7.321;
    a.has_replaygain_album = true;
    a.replaygain_album_gain_db = 2.5;

    Track b;
    b.path = L"D:\\Music\\plain.wav";
    b.title = L"Plain";
    b.format_ext = L"wav";
    b.duration_sec = 0.0;
    b.root_id = 42;

    const std::vector<Track> tracks = {a, b};
    const std::string data = serialize_library_cache(tracks);
    CHECK(data.rfind("LMCACHE 2\n2\n", 0) == 0);

    std::vector<Track> back;
    CHECK(deserialize_library_cache(data, back));
    CHECK_EQ(back.size(), static_cast<size_t>(2));
    if (back.size() == 2) {
        CHECK(back[0].path == a.path);
        CHECK(back[0].title == a.title);
        CHECK(back[0].artist == a.artist);
        CHECK(back[0].album == a.album);
        CHECK(back[0].album_artist == a.album_artist);
        CHECK(back[0].genre == a.genre);
        CHECK_EQ(back[0].format_ext, a.format_ext);
        CHECK_EQ(back[0].track_no, a.track_no);
        CHECK_EQ(back[0].year, a.year);
        CHECK_EQ(back[0].sample_rate, a.sample_rate);
        CHECK_EQ(back[0].channels, a.channels);
        CHECK_EQ(back[0].bitrate_kbps, a.bitrate_kbps);
        CHECK_EQ(back[0].bits_per_sample, a.bits_per_sample);
        CHECK(std::fabs(back[0].duration_sec - a.duration_sec) < 1e-9);
        CHECK_EQ(back[0].file_size, a.file_size);
        CHECK_EQ(back[0].mtime_unix, a.mtime_unix);
        CHECK_EQ(back[0].root_id, a.root_id);
        CHECK(back[0].has_replaygain_track);
        CHECK(std::fabs(back[0].replaygain_track_gain_db - a.replaygain_track_gain_db) < 1e-9);
        CHECK(back[0].has_replaygain_album);
        CHECK(std::fabs(back[0].replaygain_album_gain_db - a.replaygain_album_gain_db) < 1e-9);
        CHECK(!back[1].has_replaygain_track);
        CHECK(back[1].path == b.path);
        CHECK(back[1].title == b.title);
        CHECK(back[1].artist.empty());
        CHECK_EQ(back[1].duration_sec, 0.0);
        CHECK_EQ(back[1].root_id, static_cast<int64_t>(42));
    }

    std::vector<Track> empty_in;
    CHECK(deserialize_library_cache(serialize_library_cache(empty_in), empty_in));
    CHECK(empty_in.empty());

    std::string crlf;
    for (char c : data) {
        if (c == '\n') {
            crlf.push_back('\r');
        }
        crlf.push_back(c);
    }
    std::vector<Track> crlf_out;
    CHECK(deserialize_library_cache(crlf, crlf_out));
    CHECK(crlf_out.size() == tracks.size());

    auto rejects = [](const std::string& bad) {
        std::vector<Track> sentinel;
        Track marker;
        marker.title = L"sentinel";
        sentinel.push_back(marker);
        const bool ok = deserialize_library_cache(bad, sentinel);
        return !ok && sentinel.size() == 1 && sentinel[0].title == L"sentinel";
    };
    CHECK(rejects(""));
    CHECK(rejects("LMCACHE 3\n0\n"));
    CHECK(rejects("LMCACHE 2\n"));
    CHECK(rejects("LMCACHE 2\nx\n"));
    CHECK(rejects("LMCACHE 2\n1\n"));
    CHECK(rejects("LMCACHE 2\n999999999999999999999\n"));
    CHECK(rejects("LMCACHE 2\n3\n" + data.substr(data.find('\n', data.find('\n') + 1) + 1)));
    CHECK(rejects("LMCACHE 2\n1\nonly\tone\tfield\n"));

    const std::string one = serialize_library_cache({b});
    const std::string one_body = one.substr(one.find('\n', one.find('\n') + 1) + 1);
    CHECK(rejects("LMCACHE 2\n1\n" + one_body + "garbage\n"));
    CHECK(rejects("LMCACHE 2\n1\n" + one_body.substr(0, one_body.size() / 2)));

    // Drop a field and corrupt a number.
    {
        std::string line = one_body;
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        std::string fewer = line.substr(0, line.rfind('\t'));
        CHECK(rejects("LMCACHE 2\n1\n" + fewer + "\n"));
        std::string more = line + "\textra";
        CHECK(rejects("LMCACHE 2\n1\n" + more + "\n"));
        std::string bad_num = line;
        const size_t tab7 = [&line]() {
            size_t pos = 0;
            for (int i = 0; i < 7; ++i) pos = line.find('\t', pos) + 1;
            return pos;
        }();
        bad_num.replace(tab7, 1, "x");
        CHECK(rejects("LMCACHE 2\n1\n" + bad_num + "\n"));
        std::string bad_dur = line;
        size_t pos = 0;
        for (int i = 0; i < 13; ++i) pos = bad_dur.find('\t', pos) + 1;
        const size_t end = bad_dur.find('\t', pos);
        bad_dur.replace(pos, end - pos, "nan");
        CHECK(rejects("LMCACHE 2\n1\n" + bad_dur + "\n"));
    }
}

void test_library_sort()
{
    auto mk = [](const wchar_t* path, const wchar_t* title, const wchar_t* artist, const wchar_t* album,
                 const wchar_t* ext, double duration, uint32_t bitrate, uint64_t size) {
        Track t;
        t.path = path;
        t.title = title;
        t.artist = artist;
        t.album = album;
        t.format_ext = ext;
        t.duration_sec = duration;
        t.bitrate_kbps = bitrate;
        t.file_size = size;
        return t;
    };

    const Track a = mk(L"C:\\Music\\b.flac", L"Beta", L"Zed", L"Two", L"flac", 100.0, 900, 300);
    const Track b = mk(L"C:\\Music\\a.mp3", L"alpha", L"Zed", L"One", L"mp3", 100.0, 128, 100);
    const Track c = mk(L"C:\\Music\\c.mp3", L"Alpha", L"Amy", L"One", L"", 200.0, 320, 200);

    const TrackSortFields fa = make_track_sort_fields(a);
    const TrackSortFields fb = make_track_sort_fields(b);
    const TrackSortFields fc = make_track_sort_fields(c);
    CHECK_EQ(fa.title, std::wstring(L"beta"));
    CHECK_EQ(fb.title, std::wstring(L"alpha"));
    CHECK_EQ(fa.artist, std::wstring(L"zed"));
    CHECK_EQ(fa.path, std::wstring(L"c:\\music\\b.flac"));
    CHECK_EQ(fa.name, std::wstring(L"b.flac"));
    CHECK_EQ(fc.format_ext, std::wstring(L"mp3"));
    CHECK_EQ(make_track_sort_fields(c, false).format_ext, std::wstring(L""));
    CHECK(track_sort_key_from_column(0) == TrackSortKey::Title);
    CHECK(track_sort_key_from_column(1) == TrackSortKey::Artist);
    CHECK(track_sort_key_from_column(5) == TrackSortKey::Path);
    CHECK(track_sort_key_from_column(99) == TrackSortKey::Title);

    Track blank;
    blank.path = L"C:\\Music\\My Song.FLAC";
    const TrackSortFields fblank = make_track_sort_fields(blank);
    CHECK_EQ(fblank.title, std::wstring(L"my song"));
    CHECK_EQ(fblank.artist, std::wstring(L"unknown artist"));
    CHECK_EQ(fblank.album, std::wstring(L"unknown album"));
    CHECK_EQ(fblank.name, std::wstring(L"my song.flac"));
    CHECK_EQ(fblank.format_ext, std::wstring(L"flac"));
    CHECK_EQ(fblank.exact_path, std::wstring(L"C:\\Music\\My Song.FLAC"));

    // Direction applies to the primary key only; ties sort ascending by title.
    CHECK(compare_track_sort_fields(fa, fc, TrackSortKey::Duration, false) < 0);
    CHECK(compare_track_sort_fields(fa, fc, TrackSortKey::Duration, true) > 0);
    CHECK(compare_track_sort_fields(fb, fa, TrackSortKey::Duration, false) < 0);
    CHECK(compare_track_sort_fields(fb, fa, TrackSortKey::Duration, true) < 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Title, false) > 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Title, true) < 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Bitrate, false) > 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Bitrate, true) < 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Size, false) > 0);

    // Same title and folded path: exact path tie-break stays ascending.
    TrackSortFields x;
    x.title = L"same";
    x.path = L"c:\\music\\same.mp3";
    x.exact_path = L"C:\\Music\\Same.mp3";
    TrackSortFields y = x;
    y.exact_path = L"C:\\Music\\same.mp3";
    CHECK(compare_track_sort_fields(x, y, TrackSortKey::Title, false) < 0);
    CHECK(compare_track_sort_fields(x, y, TrackSortKey::Title, true) < 0);
    CHECK(compare_track_sort_fields(x, y, TrackSortKey::Duration, false) < 0);

    const std::vector<TrackSortFields> fields = {fb, fa, fc};
    CHECK(sort_track_indices(fields, TrackSortKey::Title, false) == std::vector<uint32_t>({0, 2, 1}));
    CHECK(sort_track_indices(fields, TrackSortKey::Title, true) == std::vector<uint32_t>({1, 0, 2}));
    CHECK(sort_track_indices(fields, TrackSortKey::Duration, false) == std::vector<uint32_t>({0, 1, 2}));
    CHECK(sort_track_indices(fields, TrackSortKey::Duration, true) == std::vector<uint32_t>({2, 0, 1}));

    TrackSortFields eq1;
    eq1.title = L"same";
    eq1.path = L"c:\\same.mp3";
    eq1.exact_path = L"C:\\same.mp3";
    eq1.duration_sec = 10.0;
    TrackSortFields eq2 = eq1;
    eq2.duration_sec = 99.0;
    const std::vector<TrackSortFields> ties = {eq2, eq1};
    CHECK_EQ(compare_track_sort_fields(ties[0], ties[1], TrackSortKey::Title, false), 0);
    CHECK(sort_track_indices(ties, TrackSortKey::Title, false) == std::vector<uint32_t>({0, 1}));

    TrackSortFields n2;
    n2.title = L"track 2";
    n2.path = L"c:\\music\\track 2.mp3";
    TrackSortFields n10;
    n10.title = L"track 10";
    n10.path = L"c:\\music\\track 10.mp3";
    CHECK(compare_track_sort_fields(n2, n10, TrackSortKey::Title, false) < 0);
    CHECK(compare_track_sort_fields(n2, n10, TrackSortKey::Title, true) > 0);

    const std::vector<Track> tracks = {a, b, c};
    CHECK(sort_track_indices(tracks, TrackSortKey::Duration, false) ==
          std::vector<uint32_t>({1, 0, 2}));
    CHECK(sort_track_indices(tracks, TrackSortKey::Duration, true) ==
          std::vector<uint32_t>({2, 1, 0}));
}

} // namespace core_tests
