#include "test_util.h"

#include <string>
#include <unordered_set>
#include <vector>

#include "youtube.h"

namespace {

void test_youtube_urls()
{
    YouTubeUrlInfo info =
        parse_youtube_url(L"https://www.youtube.com/playlist?list=PL123abcDEF");
    CHECK(info.valid);
    CHECK(info.is_playlist);
    CHECK_EQ(info.id, std::wstring(L"PL123abcDEF"));
    CHECK_EQ(info.playlist_id, std::wstring(L"PL123abcDEF"));
    CHECK_EQ(info.canonical_url, std::wstring(L"https://www.youtube.com/playlist?list=PL123abcDEF"));

    info = parse_youtube_url(L"https://music.youtube.com/playlist?list=OLAK5uy_abc-123&si=x");
    CHECK(info.valid);
    CHECK(info.is_playlist);
    CHECK_EQ(info.playlist_id, std::wstring(L"OLAK5uy_abc-123"));

    info = parse_youtube_url(L"youtube.com/playlist?list=PLabc123");
    CHECK(info.valid);
    CHECK(info.is_playlist);
    CHECK_EQ(info.id, std::wstring(L"PLabc123"));

    info = parse_youtube_url(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ");
    CHECK(info.valid);
    CHECK(!info.is_playlist);
    CHECK_EQ(info.id, std::wstring(L"dQw4w9WgXcQ"));
    CHECK_EQ(info.playlist_id, std::wstring(L"v_dQw4w9WgXcQ"));
    CHECK_EQ(info.canonical_url, std::wstring(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ"));

    info = parse_youtube_url(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=PLabc123&index=2");
    CHECK(info.valid);
    CHECK(info.is_playlist);
    CHECK_EQ(info.id, std::wstring(L"PLabc123"));

    info = parse_youtube_url(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=RDdQw4w9WgXcQ");
    CHECK(info.valid);
    CHECK(!info.is_playlist);
    CHECK_EQ(info.id, std::wstring(L"dQw4w9WgXcQ"));

    info = parse_youtube_url(L"https://youtu.be/dQw4w9WgXcQ?t=10");
    CHECK(info.valid);
    CHECK(!info.is_playlist);
    CHECK_EQ(info.id, std::wstring(L"dQw4w9WgXcQ"));

    info = parse_youtube_url(L"https://www.youtube.com/shorts/dQw4w9WgXcQ");
    CHECK(info.valid);
    CHECK_EQ(info.id, std::wstring(L"dQw4w9WgXcQ"));

    CHECK(!parse_youtube_url(L"").valid);
    CHECK(!parse_youtube_url(L"not a url").valid);
    CHECK(!parse_youtube_url(L"https://example.com/playlist?list=PLabc123").valid);
    CHECK(!parse_youtube_url(L"https://notyoutube.com/playlist?list=PLabc123").valid);
    CHECK(!parse_youtube_url(L"https://www.youtube.com/playlist?list=bad list!").valid);
    CHECK(!parse_youtube_url(L"https://www.youtube.com/").valid);
    CHECK(!parse_youtube_url(L"https://www.youtube.com/watch?v=short").valid);
}

void test_youtube_tracks()
{
    CHECK(is_youtube_track_path(youtube_track_path(L"dQw4w9WgXcQ")));
    CHECK(!is_youtube_track_path(L"C:\\music\\song.mp3"));
    CHECK_EQ(youtube_track_path(L"abc123XYZ_-"), std::wstring(L"youtube:abc123XYZ_-"));
    CHECK_EQ(youtube_video_id_from_path(L"youtube:abc123XYZ_-"),
             std::wstring(L"abc123XYZ_-"));
    CHECK_EQ(youtube_video_id_from_path(L"C:\\song.mp3"), std::wstring());
    CHECK_EQ(youtube_watch_url(L"abc123XYZ_-"),
             std::wstring(L"https://www.youtube.com/watch?v=abc123XYZ_-"));

    CHECK(is_youtube_local_playlist_id(L"local_1"));
    CHECK(!is_youtube_local_playlist_id(L"PL123abc"));
    std::vector<YouTubePlaylist> existing(2);
    existing[0].id = L"local_1";
    existing[1].id = L"local_2";
    CHECK_EQ(next_local_youtube_playlist_id({}), std::wstring(L"local_1"));
    CHECK_EQ(next_local_youtube_playlist_id(existing), std::wstring(L"local_3"));

    YouTubePlaylist local;
    local.id = L"local_1";
    local.title = L"Road Trip";
    YouTubeEntry first;
    first.id = L"dQw4w9WgXcQ";
    first.title = L"Song One";
    YouTubeEntry second;
    second.id = L"fOT0BUpITw8";
    second.title = L"Song Two";
    CHECK_EQ(add_youtube_entries(local, { first, second }), 2);
    CHECK_EQ(local.entries.size(), size_t{2});
    CHECK_EQ(add_youtube_entries(local, { second, first }), 0);
    YouTubeEntry third;
    third.id = L"9bZkp7q19f0M";
    third.title = L"Song Three";
    CHECK_EQ(add_youtube_entries(local, { third, second }), 1);
    CHECK_EQ(local.entries.size(), size_t{3});
    CHECK_EQ(local.entries[2].id, std::wstring(L"9bZkp7q19f0M"));

    YouTubeEntry entry;
    entry.id = L"dQw4w9WgXcQ";
    entry.title = L"Never Gonna Give You Up";
    entry.channel = L"Rick Astley";
    entry.duration_sec = 213.5;
    const Track track = youtube_entry_to_track(entry, L"80s Mix");
    CHECK_EQ(track.path, std::wstring(L"youtube:dQw4w9WgXcQ"));
    CHECK_EQ(track.title, std::wstring(L"Never Gonna Give You Up"));
    CHECK_EQ(track.artist, std::wstring(L"Rick Astley"));
    CHECK_EQ(track.album, std::wstring(L"80s Mix"));
    CHECK_EQ(track.format_ext, std::wstring(L"m4a"));
    CHECK_EQ(track.duration_sec, 213.5);
}

void test_youtube_autoplay()
{
    CHECK_EQ(youtube_mix_url(L"dQw4w9WgXcQ"),
             std::wstring(L"https://www.youtube.com/watch?v=dQw4w9WgXcQ&list=RDdQw4w9WgXcQ"));
    CHECK(youtube_mix_url(L"").empty());
    CHECK(youtube_mix_url(L"bad id").empty());
    CHECK(youtube_mix_url(L"short").empty());

    const std::vector<YouTubeEntry> entries = {
        { L"abcdefghijk", L"Current", L"Channel", 100.0 },
        { L"bcdefghijkl", L"Next One", L"Channel", 100.0 },
        { L"abcdefghijk", L"Current Again", L"Channel", 100.0 },
        { L"cdefghijklm", L"Already Queued", L"Channel", 100.0 },
        { L"", L"No Id", L"Channel", 100.0 },
        { L"defghijklmn", L"Next Two", L"Channel", 100.0 },
    };
    const std::unordered_set<std::wstring> excluded = { L"abcdefghijk", L"cdefghijklm" };
    const std::vector<YouTubeEntry> cont = autoplay_continuation_entries(entries, excluded);
    CHECK_EQ(cont.size(), size_t{2});
    CHECK_EQ(cont[0].id, std::wstring(L"bcdefghijkl"));
    CHECK_EQ(cont[1].id, std::wstring(L"defghijklmn"));
    CHECK(autoplay_continuation_entries({}, excluded).empty());

    // Long mixes are capped to one batch.
    std::vector<YouTubeEntry> many;
    for (int i = 0; i < 60; ++i) {
        YouTubeEntry entry;
        entry.id = L"vid" + std::to_wstring(i);
        entry.title = L"Track";
        many.push_back(entry);
    }
    CHECK_EQ(autoplay_continuation_entries(many, {}).size(), size_t{20});
    CHECK_EQ(autoplay_continuation_entries(many, {}, 3).size(), size_t{3});
    CHECK(autoplay_continuation_entries(many, {}, 0).empty());

    // Home recommendations merge several seed mixes round-robin.
    const std::vector<std::vector<YouTubeEntry>> listings = {
        { { L"a1", L"A1", L"C", 10.0 }, { L"a2", L"A2", L"C", 10.0 }, { L"x1", L"X1", L"C", 10.0 } },
        { { L"b1", L"B1", L"C", 10.0 }, { L"a1", L"Dup", L"C", 10.0 }, { L"b3", L"B3", L"C", 10.0 } },
        { { L"", L"Empty", L"C", 10.0 } },
    };
    const std::unordered_set<std::wstring> home_excluded = { L"x1" };
    const std::vector<YouTubeEntry> home = youtube_home_entries(listings, home_excluded);
    CHECK_EQ(home.size(), size_t{4});
    CHECK_EQ(home[0].id, std::wstring(L"a1"));
    CHECK_EQ(home[1].id, std::wstring(L"b1"));
    CHECK_EQ(home[2].id, std::wstring(L"a2"));
    CHECK_EQ(home[3].id, std::wstring(L"b3"));
    CHECK_EQ(youtube_home_entries(listings, home_excluded, 2).size(), size_t{2});
    CHECK(youtube_home_entries({}, {}).empty());
    CHECK_EQ(kYouTubeHomePlaylistId, std::wstring(L"local_home"));
}

void test_youtube_listing()
{
    const std::wstring output =
        L"E\tfOT0BUpITw8\t\"BELLAKEO (Video Oficial) - Peso Pluma, Anitta\"\t\"Peso Pluma\"\t235\r\n"
        L"E\tNFvDHYMzj9U\t\"Arc\\u00e1ngel - FN8 \\\"Live\\\"\"\t\"Arcangel\"\tNA\n"
        L"E\tfOT0BUpITw8\tDuplicate entry\tSomeone\t100\n"
        L"E\t9bZkp7q19f0M\t\"NA\"\t\"NA\"\tNA\n"
        L"E\tbad id\tBad\tBad\t10\n"
        L"P\t\"Popular Music Videos\"\n";
    std::wstring title;
    std::vector<YouTubeEntry> entries;
    CHECK(parse_youtube_listing(output, title, entries));
    CHECK_EQ(title, std::wstring(L"Popular Music Videos"));
    CHECK_EQ(entries.size(), size_t{2});
    CHECK_EQ(entries[0].id, std::wstring(L"fOT0BUpITw8"));
    CHECK_EQ(entries[0].channel, std::wstring(L"Peso Pluma"));
    CHECK_EQ(entries[0].duration_sec, 235.0);
    CHECK_EQ(entries[1].title, std::wstring(L"Arc\u00E1ngel - FN8 \"Live\""));
    CHECK_EQ(entries[1].duration_sec, 0.0);

    // Missing playlist title falls back to the first entry; empty output fails.
    CHECK(parse_youtube_listing(L"E\tabcdefghijk\tSolo Track\tChannel\t12\n", title, entries));
    CHECK_EQ(title, std::wstring(L"Solo Track"));
    CHECK_EQ(entries.size(), size_t{1});
    CHECK(!parse_youtube_listing(L"", title, entries));
    CHECK(!parse_youtube_listing(L"P\tOnly title\n", title, entries));

    // Playlist entries mixed into song results are dropped (extractor_key tail).
    CHECK(parse_youtube_listing(
        L"E\tabcdefghijk\tReal Song\tChannel\t12\tYoutube\n"
        L"E\tPL1D9B38BFA\tSome Playlist\tOwner\tNA\tYoutubePlaylist\n",
        title, entries));
    CHECK_EQ(entries.size(), size_t{1});
    CHECK_EQ(entries[0].id, std::wstring(L"abcdefghijk"));
}

void test_youtube_search()
{
    CHECK_EQ(youtube_song_search_url(L"80s rock"),
             std::wstring(L"https://www.youtube.com/results?search_query=80s%20rock"));
    CHECK_EQ(youtube_song_search_url(L"  a&b=c  "),
             std::wstring(L"https://www.youtube.com/results?search_query=a%26b%3Dc"));
    CHECK_EQ(youtube_playlist_search_url(L"80s rock"),
             std::wstring(L"https://www.youtube.com/results?search_query=80s%20rock&sp=EgIQAw%3D%3D"));
    CHECK_EQ(youtube_playlist_search_url(L"  a&b=c  "),
             std::wstring(
                 L"https://www.youtube.com/results?search_query=a%26b%3Dc&sp=EgIQAw%3D%3D"));
    const std::wstring output =
        L"S\tPLabc123\t\"80s Rock Hits\"\t\"Redlist Decades\"\n"
        L"S\tPLabc123\t\"Duplicate\"\t\"Someone\"\n"
        L"S\tbad id\t\"Bad\"\t\"Bad\"\n"
        L"S\tPLdef456\t\"Arc\\u00e1ngel Mix\"\t\"NA\"\n";
    std::vector<YouTubeSearchResult> results;
    CHECK(parse_youtube_search_results(output, results));
    CHECK_EQ(results.size(), size_t{2});
    CHECK_EQ(results[0].id, std::wstring(L"PLabc123"));
    CHECK_EQ(results[0].title, std::wstring(L"80s Rock Hits"));
    CHECK_EQ(results[0].channel, std::wstring(L"Redlist Decades"));
    CHECK_EQ(results[0].url, std::wstring(L"https://www.youtube.com/playlist?list=PLabc123"));
    CHECK_EQ(results[1].title, std::wstring(L"Arc\u00E1ngel Mix"));
    CHECK_EQ(results[1].channel, std::wstring());
    CHECK(!parse_youtube_search_results(L"", results));
    CHECK(results.empty());
}

void test_youtube_store()
{
    YouTubePlaylist playlist;
    playlist.id = L"PL123abcDEF";
    playlist.url = L"https://www.youtube.com/playlist?list=PL123abcDEF";
    playlist.title = L"Mix \u00F1and\u00FA";
    YouTubeEntry first;
    first.id = L"dQw4w9WgXcQ";
    first.title = L"Song\tOne";
    first.channel = L"Artist One";
    first.duration_sec = 213.0;
    YouTubeEntry second;
    second.id = L"fOT0BUpITw8";
    second.title = L"Song Two";
    second.channel = L"Artist Two";
    second.duration_sec = 0.0;
    playlist.entries = { first, second };

    const std::string bytes = serialize_youtube_playlists({ playlist });
    std::vector<YouTubePlaylist> parsed;
    CHECK(parse_youtube_playlists(bytes, parsed));
    CHECK_EQ(parsed.size(), size_t{1});
    CHECK_EQ(parsed[0].id, playlist.id);
    CHECK_EQ(parsed[0].url, playlist.url);
    CHECK_EQ(parsed[0].title, playlist.title);
    CHECK_EQ(parsed[0].entries.size(), size_t{2});
    CHECK_EQ(parsed[0].entries[0].id, std::wstring(L"dQw4w9WgXcQ"));
    CHECK_EQ(parsed[0].entries[0].title, std::wstring(L"Song One"));
    CHECK_EQ(parsed[0].entries[1].id, std::wstring(L"fOT0BUpITw8"));
    CHECK_EQ(parsed[0].entries[1].duration_sec, 0.0);

    YouTubePlaylist local;
    local.id = L"local_1";
    local.url = kYouTubeLocalPlaylistUrl;
    local.title = L"Fresh Playlist";
    const std::string local_bytes = serialize_youtube_playlists({ local });
    CHECK(parse_youtube_playlists(local_bytes, parsed));
    CHECK_EQ(parsed.size(), size_t{1});
    CHECK_EQ(parsed[0].id, std::wstring(L"local_1"));
    CHECK_EQ(parsed[0].url, std::wstring(L"local"));
    CHECK_EQ(parsed[0].title, std::wstring(L"Fresh Playlist"));
    CHECK(parsed[0].entries.empty());

    CHECK(!parse_youtube_playlists("not a store\n", parsed));
    CHECK(parsed.empty());
    CHECK(parse_youtube_playlists("LMYOUTUBE 1\n", parsed));
    CHECK(parsed.empty());

    // Curated-default merge: only missing ids are appended, existing order
    // and content are untouched, and a second merge adds nothing.
    YouTubePlaylist mtv2000;
    mtv2000.id = L"local_mtv2000";
    mtv2000.url = kYouTubeLocalPlaylistUrl;
    mtv2000.title = L"MTV 2000";
    mtv2000.entries = { first };
    std::vector<YouTubePlaylist> merged{ playlist };
    CHECK_EQ(merge_missing_youtube_playlists(merged, { playlist, mtv2000 }), 1);
    CHECK_EQ(merged.size(), size_t{2});
    CHECK_EQ(merged[0].id, playlist.id);
    CHECK_EQ(merged[1].id, mtv2000.id);
    CHECK_EQ(merged[1].entries.size(), size_t{1});
    CHECK_EQ(merge_missing_youtube_playlists(merged, { playlist, mtv2000 }), 0);
    CHECK_EQ(merged.size(), size_t{2});

    // LightMusic Favs section membership: the seeded MTV year ids only.
    CHECK(is_default_youtube_playlist_id(L"local_mtv2000"));
    CHECK(is_default_youtube_playlist_id(L"local_mtv2005"));
    CHECK(!is_default_youtube_playlist_id(L"local_mtv1999"));
    CHECK(!is_default_youtube_playlist_id(L"local_mtv2006"));
    CHECK(!is_default_youtube_playlist_id(L"local_mtv200"));
    CHECK(!is_default_youtube_playlist_id(L"local_liked"));
    CHECK(!is_default_youtube_playlist_id(L"local_favs"));
    CHECK(!is_default_youtube_playlist_id(L"PL123abcDEF"));
    CHECK(is_tatw_playlist_id(L"local_tatw200_249"));
    CHECK(is_tatw_playlist_id(L"local_tatw350_400"));
    CHECK(!is_tatw_playlist_id(L"local_mtv2000"));
    CHECK(!is_tatw_playlist_id(L"local_liked"));
    CHECK(is_numetal_playlist_id(L"PLPwcQHNSUbNw"));
    CHECK(is_numetal_playlist_id(L"PLWZ1UDW1ir0k"));
    CHECK(!is_numetal_playlist_id(L"PL123abcDEF"));
    CHECK(!is_numetal_playlist_id(L"local_tatw200_249"));
    CHECK(is_pop_playlist_id(L"PL9tY0BWXOZFu4vlBOzIOmvT6wjYb2jNiV"));
    CHECK(!is_pop_playlist_id(L"PLPwcQHNSUbNw"));
    CHECK(is_dnb_playlist_id(L"PLAEfXHuNOsEaRu0IaaAuBOR-CNAPpE1jW"));
    CHECK(is_dnb_playlist_id(L"PLIEeU_WHsjR3pdp5ClA9j_mcvsonRQNw_"));
    CHECK(!is_dnb_playlist_id(L"PL9tY0BWXOZFu4vlBOzIOmvT6wjYb2jNiV"));
    CHECK(is_liquid_playlist_id(L"PLAEfXHuNOsEZu0Y42QOQ_GN88aUglZ8vN"));
    CHECK(is_liquid_playlist_id(L"PLiRVPTuEEcvEq3Krc2cY4XdlpdXq_vkK7"));
    CHECK(!is_liquid_playlist_id(L"PLAEfXHuNOsEaRu0IaaAuBOR-CNAPpE1jW"));
    CHECK(!is_dnb_playlist_id(L"PLAEfXHuNOsEZu0Y42QOQ_GN88aUglZ8vN"));
}

void test_youtube_stream_url()
{
    std::wstring url;
    CHECK(parse_youtube_stream_url(L"https://rr1---sn.googlevideo.com/videoplayback?expire=1&ei=x\n",
                                   url));
    CHECK_EQ(url, std::wstring(L"https://rr1---sn.googlevideo.com/videoplayback?expire=1&ei=x"));
    // Leading blank lines / CR are skipped; first URL line wins.
    CHECK(parse_youtube_stream_url(L"\r\n  https://example.com/a.m4a?x=1 \r\nhttps://example.com/b\n",
                                   url));
    CHECK_EQ(url, std::wstring(L"https://example.com/a.m4a?x=1"));
    CHECK(!parse_youtube_stream_url(L"", url));
    CHECK(!parse_youtube_stream_url(L"WARNING: something\nnot a url\n", url));
}

} // namespace

void test_youtube_thumbnails()
{
    CHECK_EQ(youtube_thumbnail_url(L"dQw4w9WgXcQ", L"mqdefault"),
             std::wstring(L"https://i.ytimg.com/vi/dQw4w9WgXcQ/mqdefault.jpg"));
    CHECK_EQ(youtube_thumbnail_url(L"dQw4w9WgXcQ", L"maxresdefault"),
             std::wstring(L"https://i.ytimg.com/vi/dQw4w9WgXcQ/maxresdefault.jpg"));
    CHECK(youtube_thumbnail_url(L"dQw4w9WgXcQ", L"huge").empty());
    CHECK(youtube_thumbnail_url(L"bad id!", L"mqdefault").empty());
    CHECK(youtube_thumbnail_url(L"", L"mqdefault").empty());

    const std::vector<std::wstring> small = youtube_thumbnail_candidates(48);
    CHECK_EQ(small.size(), size_t{2});
    CHECK_EQ(small[0], std::wstring(L"mqdefault"));
    CHECK_EQ(small[1], std::wstring(L"hqdefault"));
    const std::vector<std::wstring> large = youtube_thumbnail_candidates(512);
    CHECK_EQ(large.size(), size_t{4});
    CHECK_EQ(large[0], std::wstring(L"maxresdefault"));
    CHECK_EQ(large.back(), std::wstring(L"mqdefault"));

    CHECK(is_youtube_playlist_thumb_path(youtube_playlist_thumb_path(L"OLAK5uy_abc")));
    CHECK(is_youtube_artwork_path(L"youtube:dQw4w9WgXcQ"));
    CHECK(is_youtube_artwork_path(youtube_playlist_thumb_path(L"OLAK5uy_abc")));
    CHECK(!is_youtube_artwork_path(L"C:\\music\\song.mp3"));
    CHECK_EQ(youtube_playlist_id_from_thumb_path(L"youtubepl:OLAK5uy_abc"),
             std::wstring(L"OLAK5uy_abc"));
    CHECK_EQ(youtube_playlist_cover_url(L"OLAK5uy_abc123"),
             std::wstring(L"https://i9.ytimg.com/s_p/OLAK5uy_abc123/maxresdefault.jpg"));
    CHECK(youtube_playlist_cover_url(L"PL123abcDEF").empty());
    CHECK(youtube_playlist_cover_url(L"bad id!").empty());

    // Minimal JPEG: SOI, APP0 segment, SOF0 segment (height 180, width 320).
    std::vector<uint8_t> jpeg = { 0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x04, 0x00, 0x00,
                                  0xFF, 0xC0, 0x00, 0x0B, 0x08, 0x00, 0xB4, 0x01,
                                  0x40, 0x01, 0x01, 0x11, 0x00, 0xFF, 0xD9 };
    int width = 0;
    int height = 0;
    CHECK(jpeg_dimensions(jpeg, width, height));
    CHECK_EQ(width, 320);
    CHECK_EQ(height, 180);
    jpeg[1] = 0x00; // not a JPEG anymore
    CHECK(!jpeg_dimensions(jpeg, width, height));
    CHECK(!jpeg_dimensions({}, width, height));
    CHECK(!jpeg_dimensions({ 0xFF, 0xD8, 0xFF, 0xC0, 0x00 }, width, height));

    // The 120x90 grey placeholder is rejected for every size but "default".
    CHECK(!youtube_thumbnail_acceptable(L"maxresdefault", 120, 90));
    CHECK(!youtube_thumbnail_acceptable(L"mqdefault", 120, 90));
    CHECK(youtube_thumbnail_acceptable(L"default", 120, 90));
    CHECK(youtube_thumbnail_acceptable(L"mqdefault", 320, 180));
    CHECK(youtube_thumbnail_acceptable(L"hqdefault", 480, 360));
    CHECK(youtube_thumbnail_acceptable(L"maxresdefault", 1280, 720));
    CHECK(!youtube_thumbnail_acceptable(L"maxresdefault", 320, 180));
    CHECK(!youtube_thumbnail_acceptable(L"mqdefault", 0, 0));
}

void run_youtube_tests()
{
    test_youtube_urls();
    test_youtube_tracks();
    test_youtube_autoplay();
    test_youtube_listing();
    test_youtube_search();
    test_youtube_store();
    test_youtube_stream_url();
    test_youtube_thumbnails();
}
