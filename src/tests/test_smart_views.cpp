#include "test_util.h"

#include <cstdint>
#include <string>
#include <vector>

#include "core/smart_views.h"

namespace {

Track make_track(const wchar_t* path, const wchar_t* artist, const wchar_t* album_artist, const wchar_t* album,
                 const wchar_t* genre, double duration_sec, uint64_t file_size)
{
    Track t;
    t.path = path;
    t.title = path;
    t.artist = artist;
    t.album_artist = album_artist;
    t.album = album;
    t.genre = genre;
    t.duration_sec = duration_sec;
    t.file_size = file_size;
    return t;
}

const SmartGroup* find_group(const std::vector<SmartGroup>& groups, const std::wstring& name, const std::wstring& artist)
{
    for (const SmartGroup& group : groups) {
        if (group.name == name && group.artist == artist) {
            return &group;
        }
    }
    return nullptr;
}

} // namespace

void run_smart_views_tests()
{
    // Fold key: ASCII case folding.
    CHECK(smart_view_fold_key(L"") == L"");
    CHECK(smart_view_fold_key(L"MiXeD 123") == L"mixed 123");

    // Empty library: defensive, no groups or filter hits.
    const std::vector<Track> empty;
    CHECK(build_smart_groups(empty, SmartGroupKind::Artist).empty());
    CHECK(build_smart_groups(empty, SmartGroupKind::Album).empty());
    CHECK(build_smart_groups(empty, SmartGroupKind::Genre).empty());
    CHECK(tracks_for_artist(empty, L"Alpha").empty());
    CHECK(tracks_for_album(empty, L"First", L"Alpha").empty());
    CHECK(tracks_for_genre(empty, L"Rock").empty());

    // Genre display names: ID3v1 numeric codes map, everything else
    // (names, unknown codes, malformed forms) passes through unchanged.
    CHECK_EQ(genre_display_name(L"(17)"), std::wstring(L"Rock"));
    CHECK_EQ(genre_display_name(L"(31)"), std::wstring(L"Trance"));
    CHECK_EQ(genre_display_name(L"(0)"), std::wstring(L"Blues"));
    CHECK_EQ(genre_display_name(L"(147)"), std::wstring(L"Synthpop"));
    CHECK_EQ(genre_display_name(L"(999)"), std::wstring(L"(999)"));
    CHECK_EQ(genre_display_name(L"(17)Custom"), std::wstring(L"Rock"));
    CHECK_EQ(genre_display_name(L"Rock"), std::wstring(L"Rock"));
    CHECK_EQ(genre_display_name(L"()"), std::wstring(L"()"));
    CHECK_EQ(genre_display_name(L"(abc)"), std::wstring(L"(abc)"));
    CHECK_EQ(genre_display_name(L""), std::wstring(L""));

    // Synthetic library covering case variants, album_artist fallback,
    // unknown fallbacks and same album names by different artists.
    const std::vector<Track> tracks = {
        // 0: Alpha / First / Rock
        make_track(L"C:\\m\\a1.mp3", L"Alpha", L"", L"First", L"Rock", 100.0, 1000),
        // 1: case variants merge into Alpha / First / Rock
        make_track(L"C:\\m\\a2.flac", L"alpha", L"", L"FIRST", L"rock", 200.0, 2000),
        // 2: artist fallback to album_artist; album_artist preferred for album; unknown genre
        make_track(L"C:\\m\\a3.ogg", L"", L"Alpha", L"First", L"", 50.0, 500),
        // 3: Beta / First (same album name, different artist -> separate album group)
        make_track(L"C:\\m\\b1.mp3", L"Beta", L"Beta", L"First", L"", 30.0, 300),
        // 4: fully unknown artist/album, Jazz
        make_track(L"C:\\m\\u1.mp3", L"", L"", L"", L"Jazz", 10.0, 100),
        // 5: Beta / Second / Jazz
        make_track(L"C:\\m\\b2.wav", L"Beta", L"", L"Second", L"Jazz", 20.0, 200),
        // 6: Alpha / second (lowercase) / jazz (lowercase) -> separate album, same genre/artist
        make_track(L"C:\\m\\a4.m4a", L"Alpha", L"Alpha", L"second", L"jazz", 5.0, 50),
        // 7: lowercase artist, uppercase album, album_artist empty -> album artist from artist
        make_track(L"C:\\m\\b3.mp3", L"beta", L"", L"FIRST", L"", 5.0, 50),
    };

    // --- Artists ---
    const std::vector<SmartGroup> artists = build_smart_groups(tracks, SmartGroupKind::Artist);
    CHECK_EQ(artists.size(), 3u);
    // Sorted case-insensitively: Alpha, Beta, Unknown Artist.
    // Alpha: tracks 0, 1, 2, 6.
    CHECK(artists[0].name == L"Alpha");
    CHECK(artists[0].artist == L"Alpha");
    CHECK_EQ(artists[0].track_count, 4u);
    CHECK(artists[0].total_duration_sec == 355.0);
    CHECK_EQ(artists[0].total_bytes, static_cast<uint64_t>(3550));
    CHECK(artists[0].sample_path == L"C:\\m\\a1.mp3");

    // Beta: tracks 3, 5, 7.
    CHECK(artists[1].name == L"Beta");
    CHECK(artists[1].artist == L"Beta");
    CHECK_EQ(artists[1].track_count, 3u);
    CHECK(artists[1].total_duration_sec == 55.0);
    CHECK_EQ(artists[1].total_bytes, static_cast<uint64_t>(550));
    CHECK(artists[1].sample_path == L"C:\\m\\b1.mp3");

    CHECK(artists[2].name == L"Unknown Artist");
    CHECK(artists[2].artist == L"Unknown Artist");
    CHECK_EQ(artists[2].track_count, 1u);
    CHECK(artists[2].total_duration_sec == 10.0);
    CHECK_EQ(artists[2].total_bytes, static_cast<uint64_t>(100));
    CHECK(artists[2].sample_path == L"C:\\m\\u1.mp3");

    // Artist filters cross-check every group and match counts.
    for (const SmartGroup& group : artists) {
        const std::vector<uint32_t> hits = tracks_for_artist(tracks, group.name);
        CHECK_EQ(hits.size(), static_cast<size_t>(group.track_count));
    }
    CHECK(tracks_for_artist(tracks, L"ALPHA") == std::vector<uint32_t>({0, 1, 2, 6}));
    CHECK(tracks_for_artist(tracks, L"beta") == std::vector<uint32_t>({3, 5, 7}));
    CHECK(tracks_for_artist(tracks, L"Unknown Artist") == std::vector<uint32_t>({4}));
    CHECK(tracks_for_artist(tracks, L"Nobody").empty());

    // --- Albums ---
    const std::vector<SmartGroup> albums = build_smart_groups(tracks, SmartGroupKind::Album);
    CHECK_EQ(albums.size(), 5u);

    // First/Alpha: tracks 0, 1, 2 (first-seen casing "First" / "Alpha").
    CHECK(albums[0].name == L"First");
    CHECK(albums[0].artist == L"Alpha");
    CHECK_EQ(albums[0].track_count, 3u);
    CHECK(albums[0].total_duration_sec == 350.0);
    CHECK_EQ(albums[0].total_bytes, static_cast<uint64_t>(3500));
    CHECK(albums[0].sample_path == L"C:\\m\\a1.mp3");

    // First/Beta: tracks 3 and 7.
    CHECK(albums[1].name == L"First");
    CHECK(albums[1].artist == L"Beta");
    CHECK_EQ(albums[1].track_count, 2u);
    CHECK(albums[1].total_duration_sec == 35.0);
    CHECK_EQ(albums[1].total_bytes, static_cast<uint64_t>(350));
    CHECK(albums[1].sample_path == L"C:\\m\\b1.mp3");

    // Second/Alpha: track 6 only ("Alpha" preferred over no album_artist).
    CHECK(albums[2].name == L"second");
    CHECK(albums[2].artist == L"Alpha");
    CHECK_EQ(albums[2].track_count, 1u);
    CHECK(albums[2].total_duration_sec == 5.0);
    CHECK_EQ(albums[2].total_bytes, static_cast<uint64_t>(50));
    CHECK(albums[2].sample_path == L"C:\\m\\a4.m4a");

    // Second/Beta: track 5 only.
    CHECK(albums[3].name == L"Second");
    CHECK(albums[3].artist == L"Beta");
    CHECK_EQ(albums[3].track_count, 1u);
    CHECK(albums[3].total_duration_sec == 20.0);
    CHECK_EQ(albums[3].total_bytes, static_cast<uint64_t>(200));
    CHECK(albums[3].sample_path == L"C:\\m\\b2.wav");

    // Unknown Album/Unknown Artist: track 4.
    CHECK(albums[4].name == L"Unknown Album");
    CHECK(albums[4].artist == L"Unknown Artist");
    CHECK_EQ(albums[4].track_count, 1u);
    CHECK(albums[4].total_duration_sec == 10.0);
    CHECK_EQ(albums[4].total_bytes, static_cast<uint64_t>(100));
    CHECK(albums[4].sample_path == L"C:\\m\\u1.mp3");

    // Album filters cross-check every group and respect the artist key.
    for (const SmartGroup& group : albums) {
        const std::vector<uint32_t> hits = tracks_for_album(tracks, group.name, group.artist);
        CHECK_EQ(hits.size(), static_cast<size_t>(group.track_count));
    }
    CHECK(tracks_for_album(tracks, L"first", L"alpha") == std::vector<uint32_t>({0, 1, 2}));
    CHECK(tracks_for_album(tracks, L"FIRST", L"BETA") == std::vector<uint32_t>({3, 7}));
    CHECK(tracks_for_album(tracks, L"second", L"ALPHA") == std::vector<uint32_t>({6}));
    CHECK(tracks_for_album(tracks, L"second", L"Beta") == std::vector<uint32_t>({5}));
    CHECK(tracks_for_album(tracks, L"Unknown Album", L"Unknown Artist") == std::vector<uint32_t>({4}));
    CHECK(tracks_for_album(tracks, L"First", L"Nobody").empty());
    // Wrong artist for an existing album does not match.
    CHECK(tracks_for_album(tracks, L"First", L"Unknown Artist").empty());

    // --- Genres ---
    const std::vector<SmartGroup> genres = build_smart_groups(tracks, SmartGroupKind::Genre);
    CHECK_EQ(genres.size(), 3u);

    // Jazz: 4, 5, 6.
    CHECK(genres[0].name == L"Jazz");
    CHECK(genres[0].artist.empty());
    CHECK_EQ(genres[0].track_count, 3u);
    CHECK(genres[0].total_duration_sec == 35.0);
    CHECK_EQ(genres[0].total_bytes, static_cast<uint64_t>(350));
    CHECK(genres[0].sample_path == L"C:\\m\\u1.mp3");

    // Rock: 0, 1.
    CHECK(genres[1].name == L"Rock");
    CHECK(genres[1].artist.empty());
    CHECK_EQ(genres[1].track_count, 2u);
    CHECK(genres[1].total_duration_sec == 300.0);
    CHECK_EQ(genres[1].total_bytes, static_cast<uint64_t>(3000));
    CHECK(genres[1].sample_path == L"C:\\m\\a1.mp3");

    // Unknown Genre: 2, 3, 7.
    CHECK(genres[2].name == L"Unknown Genre");
    CHECK(genres[2].artist.empty());
    CHECK_EQ(genres[2].track_count, 3u);
    CHECK(genres[2].total_duration_sec == 85.0);
    CHECK_EQ(genres[2].total_bytes, static_cast<uint64_t>(850));
    CHECK(genres[2].sample_path == L"C:\\m\\a3.ogg");

    // Genre filters cross-check every group.
    for (const SmartGroup& group : genres) {
        const std::vector<uint32_t> hits = tracks_for_genre(tracks, group.name);
        CHECK_EQ(hits.size(), static_cast<size_t>(group.track_count));
    }
    CHECK(tracks_for_genre(tracks, L"JAZZ") == std::vector<uint32_t>({4, 5, 6}));
    CHECK(tracks_for_genre(tracks, L"rock") == std::vector<uint32_t>({0, 1}));
    CHECK(tracks_for_genre(tracks, L"Unknown Genre") == std::vector<uint32_t>({2, 3, 7}));
    CHECK(tracks_for_genre(tracks, L"Classical").empty());

    // --- Sorting, whitespace blanks and artist tie-breaks ---
    const std::vector<Track> sort_tracks = {
        make_track(L"C:\\s\\1.mp3", L"  ", L"", L"Zebra", L"", 1.0, 1),
        make_track(L"C:\\s\\2.mp3", L"Gamma", L"", L"Same", L"", 1.0, 1),
        make_track(L"C:\\s\\3.mp3", L"beta", L"", L"Same", L"", 1.0, 1),
        make_track(L"C:\\s\\4.mp3", L"Delta", L"", L"alpha", L"", 1.0, 1),
    };

    // Whitespace-only artist counts as unknown.
    const std::vector<SmartGroup> sort_artists = build_smart_groups(sort_tracks, SmartGroupKind::Artist);
    CHECK_EQ(sort_artists.size(), 4u);
    CHECK(sort_artists[0].name == L"beta"); // case-insensitive: beta < Delta < Gamma
    CHECK(sort_artists[1].name == L"Delta");
    CHECK(sort_artists[2].name == L"Gamma");
    CHECK(sort_artists[3].name == L"Unknown Artist");
    CHECK(find_group(sort_artists, L"Unknown Artist", L"Unknown Artist") != nullptr);
    CHECK(tracks_for_artist(sort_tracks, L"Unknown Artist") == std::vector<uint32_t>({0}));

    // Same album name ordered by artist; whitespace-only artist resolves to unknown.
    const std::vector<SmartGroup> sort_albums = build_smart_groups(sort_tracks, SmartGroupKind::Album);
    CHECK_EQ(sort_albums.size(), 4u);
    CHECK(sort_albums[0].name == L"alpha"); // alpha < Same < Zebra
    CHECK(sort_albums[0].artist == L"Delta");
    CHECK(sort_albums[1].name == L"Same");
    CHECK(sort_albums[1].artist == L"beta");
    CHECK(sort_albums[2].name == L"Same");
    CHECK(sort_albums[2].artist == L"Gamma");
    CHECK(sort_albums[3].name == L"Zebra");
    CHECK(sort_albums[3].artist == L"Unknown Artist");
    CHECK(tracks_for_album(sort_tracks, L"Zebra", L"Unknown Artist") == std::vector<uint32_t>({0}));

    // Genre: all blank -> single Unknown Genre group.
    const std::vector<SmartGroup> sort_genres = build_smart_groups(sort_tracks, SmartGroupKind::Genre);
    CHECK_EQ(sort_genres.size(), 1u);
    CHECK(sort_genres[0].name == L"Unknown Genre");
    CHECK_EQ(sort_genres[0].track_count, 4u);
    CHECK(tracks_for_genre(sort_tracks, L"Unknown Genre") == std::vector<uint32_t>({0, 1, 2, 3}));

    // --- Canonical keys: generic tag-mess tolerance ---
    CHECK(smart_view_artist_key(L"Artist feat. Guest") == smart_view_artist_key(L"Artist"));
    CHECK(smart_view_artist_key(L"Artist (ft. Guest)") == smart_view_artist_key(L"Artist"));
    CHECK(smart_view_artist_key(L"B & A") == smart_view_artist_key(L"A, B"));
    CHECK(smart_view_artist_key(L"Beyonc\u00E9") == smart_view_artist_key(L"Beyonce"));
    CHECK(smart_view_artist_key(L"The Beatles") == smart_view_artist_key(L"Beatles"));
    CHECK(smart_view_artist_key(L"VA") == smart_view_artist_key(L"Various Artists"));
    CHECK(smart_view_artist_key(L"Unknown") == smart_view_artist_key(L"Unknown Artist"));
    CHECK(smart_view_artist_key(L"AC/DC") != smart_view_artist_key(L"A & C & DC"));
    CHECK(smart_view_album_key(L"The Wall") == smart_view_album_key(L"Wall"));
    CHECK(smart_view_genre_key(L"Rock ") == smart_view_genre_key(L"rock"));
    CHECK(smart_view_genre_key(L"R&B") == smart_view_genre_key(L"R and B"));

    // --- Folder fallback (grouping layer only) ---
    const std::vector<std::wstring> roots = { L"C:\\Music" };
    Track f1 = make_track(L"C:\\Music\\Pink Floyd\\Animals\\01.mp3", L"", L"", L"", L"", 1.0, 1);
    f1.root_id = 0;
    Track f2 = make_track(L"C:\\Music\\Pink Floyd\\Animals\\02.mp3", L"Pink Floyd", L"", L"", L"",
                          1.0, 1);
    f2.root_id = 0;
    Track f3 = make_track(L"C:\\Music\\loose.mp3", L"", L"", L"", L"", 1.0, 1);
    f3.root_id = 0;
    const std::vector<Track> folder_tracks = { f1, f2, f3 };
    const SmartViewOptions with_folders{ &roots, true };

    const std::vector<SmartGroup> folder_artists =
        build_smart_groups(folder_tracks, SmartGroupKind::Artist, with_folders);
    CHECK_EQ(folder_artists.size(), 2u);
    CHECK(find_group(folder_artists, L"Pink Floyd", L"Pink Floyd") != nullptr);
    CHECK_EQ(find_group(folder_artists, L"Pink Floyd", L"Pink Floyd")->track_count, 2u);
    CHECK(find_group(folder_artists, L"Unknown Artist", L"Unknown Artist") != nullptr);
    CHECK(tracks_for_artist(folder_tracks, L"Pink Floyd", with_folders) ==
          std::vector<uint32_t>({ 0, 1 }));
    // Without roots there is no folder fallback: only the tagged track matches.
    CHECK(tracks_for_artist(folder_tracks, L"Pink Floyd") == std::vector<uint32_t>({ 1 }));

    const std::vector<SmartGroup> folder_albums =
        build_smart_groups(folder_tracks, SmartGroupKind::Album, with_folders);
    CHECK_EQ(folder_albums.size(), 2u);
    CHECK(find_group(folder_albums, L"Animals", L"Pink Floyd") != nullptr);
    CHECK_EQ(find_group(folder_albums, L"Animals", L"Pink Floyd")->track_count, 2u);
}
