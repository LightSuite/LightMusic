#include "test_util.h"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>

#include "youtube.h"
#include "youtube_policy.h"
#include "platform/youtube_ytdlp.h"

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

    // Long mixes are capped to one batch; identical normalized songs dedupe
    // across uploads, while unique titles all fit (second pass ignores the
    // per-artist cap when no other artists exist).
    std::vector<YouTubeEntry> many;
    for (int i = 0; i < 60; ++i) {
        YouTubeEntry entry;
        entry.id = L"vid" + std::to_wstring(i);
        entry.title = L"Track " + std::to_wstring(i);
        entry.channel = L"Artist";
        many.push_back(entry);
    }
    CHECK_EQ(autoplay_continuation_entries(many, {}).size(), size_t{20});
    CHECK_EQ(autoplay_continuation_entries(many, {}, 3).size(), size_t{3});
    CHECK(autoplay_continuation_entries(many, {}, 0).empty());

    // Artist/channel normalization + title dedupe across official/Topic/VEVO
    // uploads with bracket annotations.
    CHECK_EQ(youtube_artist_key(L"Korn - Topic"), std::wstring(L"korn"));
    CHECK_EQ(youtube_artist_key(L"KornVEVO"), std::wstring(L"korn"));
    CHECK_EQ(youtube_artist_key(L"Gnarly Korn"), std::wstring(L"gnarly korn"));
    CHECK_EQ(youtube_song_key(L"Korn", L"Freak on a Leash (Official Video)"),
             youtube_song_key(L"Korn - Topic", L"Freak On A Leash"));
    CHECK(youtube_song_key(L"Korn", L"Freak on a Leash") !=
          youtube_song_key(L"Korn", L"Blind"));

    const std::vector<YouTubeEntry> diverse_mix = {
        { L"k1", L"Korn One", L"Korn", 100.0 },
        { L"k2", L"Korn Two (Official Video)", L"Korn - Topic", 100.0 },
        { L"k2b", L"Korn Two", L"KornVEVO", 100.0 },
        { L"k3", L"Korn Three", L"Korn", 100.0 },
        { L"s1", L"Slipknot One", L"Slipknot", 100.0 },
        { L"s1b", L"Slipknot One (Live)", L"Slipknot - Topic", 100.0 },
        { L"s2", L"Slipknot Two", L"Slipknot", 100.0 },
        { L"d1", L"Deftones One", L"Deftones", 100.0 },
        { L"d2", L"Deftones Two", L"Deftones", 100.0 },
        { L"d3", L"Deftones Three", L"Deftones", 100.0 },
        { L"q1", L"Queens One", L"Queens of the Stone Age", 100.0 },
        { L"q2", L"Queens Two", L"Queens of the Stone Age", 100.0 },
    };
    const std::unordered_set<std::wstring> no_ids;
    const std::vector<YouTubeEntry> diverse =
        autoplay_continuation_entries(diverse_mix, no_ids, 8, 2);
    int korn_count = 0, slipknot_count = 0;
    bool has_duplicate = false;
    for (const YouTubeEntry& entry : diverse) {
        if (youtube_artist_key(entry.channel) == L"korn")
            ++korn_count;
        if (youtube_artist_key(entry.channel) == L"slipknot")
            ++slipknot_count;
        if (entry.id == L"k2b" || entry.id == L"s1b")
            has_duplicate = true;
    }
    CHECK_EQ(diverse.size(), size_t{8});
    CHECK(korn_count <= 2);
    CHECK(slipknot_count <= 2);
    CHECK(!has_duplicate);

    // Entries whose title normalizes to empty must still never be duplicated
    // when the second pass runs after the artist cap skipped them.
    const std::vector<YouTubeEntry> empty_titles = {
        { L"e1", L"(Official Video)", L"Korn", 10.0 },
        { L"e2", L"...", L"Korn", 10.0 },
    };
    const std::vector<YouTubeEntry> empty_picked =
        autoplay_continuation_entries(empty_titles, no_ids, 5, 1);
    CHECK_EQ(empty_picked.size(), size_t{2});
    CHECK(empty_picked[0].id != empty_picked[1].id);

    const std::vector<std::vector<YouTubeEntry>> interleave_input = {
        { { L"i1", L"A", L"C", 10.0 }, { L"i2", L"B", L"C", 10.0 } },
        { { L"j1", L"C", L"D", 10.0 } },
    };
    const std::vector<YouTubeEntry> interleaved =
        youtube_interleave_listings(interleave_input);
    CHECK_EQ(interleaved.size(), size_t{3});
    CHECK_EQ(interleaved[0].id, std::wstring(L"i1"));
    CHECK_EQ(interleaved[1].id, std::wstring(L"j1"));
    CHECK_EQ(interleaved[2].id, std::wstring(L"i2"));

    const std::unordered_set<std::wstring> excluded_song = {
        youtube_song_key(L"Korn", L"Korn One")
    };
    const std::vector<YouTubeEntry> filtered = autoplay_continuation_entries(
        diverse_mix, no_ids, 20, 2, excluded_song);
    bool has_excluded_song = false;
    for (const YouTubeEntry& entry : filtered)
        if (youtube_song_key(entry.channel, entry.title) ==
            youtube_song_key(L"Korn", L"Korn One"))
            has_excluded_song = true;
    CHECK(!has_excluded_song);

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

    // Era anchor: top rows' median year keeps a 90s seed in the 90s lane when
    // enough candidates exist; unknown-year entries remain eligible.
    std::vector<YouTubeEntry> era_mix;
    for (int i = 0; i < 10; ++i) {
        era_mix.push_back(YouTubeEntry{ L"old" + std::to_wstring(i),
                                        L"Old Song " + std::to_wstring(i),
                                        L"Old Artist " + std::to_wstring(i), 100.0, 1993 });
    }
    for (int i = 0; i < 10; ++i) {
        era_mix.push_back(YouTubeEntry{ L"new" + std::to_wstring(i),
                                        L"New Song " + std::to_wstring(i),
                                        L"New Artist " + std::to_wstring(i), 100.0, 2010 });
    }
    era_mix.push_back(YouTubeEntry{ L"unknown1", L"Unknown Year", L"Old Artist 0", 100.0, 0 });
    const std::vector<YouTubeEntry> era_picked =
        autoplay_continuation_entries(era_mix, {}, 10, 4);
    CHECK_EQ(era_picked.size(), size_t{10});
    bool era_all_old = true;
    for (const YouTubeEntry& entry : era_picked)
        if (entry.year != 1993)
            era_all_old = false;
    CHECK(era_all_old);
    // An explicit seed year (resolved from YTM metadata) shifts the soft 70/30
    // score toward the matching era without hard-excluding other subgenre-
    // adjacent ranks.
    const std::vector<YouTubeEntry> era_explicit =
        autoplay_continuation_entries(era_mix, {}, 10, 4, {}, 2010);
    CHECK_EQ(era_explicit.size(), size_t{10});
    size_t era_new_explicit = 0;
    size_t era_new_inferred = 0;
    for (const YouTubeEntry& entry : era_explicit)
        if (entry.year == 2010)
            ++era_new_explicit;
    for (const YouTubeEntry& entry : era_picked)
        if (entry.year == 2010)
            ++era_new_inferred;
    CHECK(era_new_explicit > era_new_inferred);
    CHECK(era_new_explicit > 0);
    // User weight extremes: 100% subgenre keeps rank order, 100% era takes
    // the matching-year lane.
    const std::vector<YouTubeEntry> rank_only =
        autoplay_continuation_entries(era_mix, {}, 10, 4, {}, 2010, 100);
    CHECK_EQ(rank_only.size(), size_t{10});
    bool rank_all_old = true;
    for (const YouTubeEntry& entry : rank_only)
        if (entry.year != 1993)
            rank_all_old = false;
    CHECK(rank_all_old);
    const std::vector<YouTubeEntry> era_only =
        autoplay_continuation_entries(era_mix, {}, 10, 4, {}, 2010, 0);
    CHECK_EQ(era_only.size(), size_t{10});
    bool era_all_new = true;
    for (const YouTubeEntry& entry : era_only)
        if (entry.year != 2010)
            era_all_new = false;
    CHECK(era_all_new);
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

    // Add-to-playlist picker/menus only offer Liked Songs + user playlists:
    // every shipped curated/catalogue/feed playlist stays anchored/hidden.
    CHECK(is_curated_youtube_playlist_id(L"local_mtv2000"));
    CHECK(is_curated_youtube_playlist_id(L"local_tatw200_249"));
    CHECK(is_curated_youtube_playlist_id(L"PLPwcQHNSUbNw"));
    CHECK(is_curated_youtube_playlist_id(L"PL9tY0BWXOZFu4vlBOzIOmvT6wjYb2jNiV"));
    CHECK(is_curated_youtube_playlist_id(L"PLAEfXHuNOsEaRu0IaaAuBOR-CNAPpE1jW"));
    CHECK(is_curated_youtube_playlist_id(L"PLAEfXHuNOsEZu0Y42QOQ_GN88aUglZ8vN"));
    CHECK(is_curated_youtube_playlist_id(L"local_favs"));
    CHECK(is_curated_youtube_playlist_id(kYouTubeHomePlaylistId));
    CHECK(!is_curated_youtube_playlist_id(kYouTubeLikedPlaylistId));
    CHECK(!is_curated_youtube_playlist_id(L"local_1"));
    CHECK(!is_curated_youtube_playlist_id(L"PLsaved0001"));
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

void test_youtube_policy_search_context()
{
    // YouTube Music search uses WEB_REMIX and its own songs/playlists filters.
    CHECK_EQ(youtube_search_params(false),
             std::wstring(L"EgWKAQIIAWoQEAMQBBAJEAoQBRAREBAQFQ%3D%3D"));
    CHECK_EQ(youtube_search_params(true),
             std::wstring(L"EgeKAQQoADgBahIQAxAEEAkQDhAKEAUQERAQEBU%3D"));

    const std::string song_body =
        build_innertube_search_body(L"80s rock", false, L"", L"1.20261229.01.00", L"VISITOR-12345");
    CHECK(song_body.find("\"params\":\"EgWKAQIIAWoQEAMQBBAJEAoQBRAREBAQFQ%3D%3D\"") !=
          std::string::npos);
    CHECK(song_body.find("\"visitorData\":\"VISITOR-12345\"") != std::string::npos);
    CHECK(song_body.find("\"clientVersion\":\"1.20261229.01.00\"") != std::string::npos);
    CHECK(song_body.find("\"clientName\":\"WEB_REMIX\"") != std::string::npos);
    CHECK(song_body.find("\"platform\":\"DESKTOP\"") != std::string::npos);
    CHECK(song_body.find("\"originalUrl\":\"https://music.youtube.com\"") != std::string::npos);
    CHECK(song_body.find("\"lockedSafetyMode\":false") != std::string::npos);
    const std::string playlist_body =
        build_innertube_search_body(L"80s rock", true, L"", L"1.1", L"");
    CHECK(playlist_body.find("\"params\":\"EgeKAQQoADgBahIQAxAEEAkQDhAKEAUQERAQEBU%3D\"") !=
          std::string::npos);
    CHECK(playlist_body.find("visitorData") == std::string::npos);
    const std::string cont_body =
        build_innertube_search_body(L"ignored", true, L"TOKEN", L"1.1", L"V");
    CHECK(cont_body.find("\"continuation\":\"TOKEN\"") != std::string::npos);
    CHECK(cont_body.find("\"query\"") == std::string::npos);

    const std::wstring headers = build_innertube_headers(L"2.1", L"VISITOR-12345", kYtWebClientId);
    CHECK(headers.find(L"X-Goog-Visitor-Id: VISITOR-12345\r\n") != std::wstring::npos);
    CHECK(headers.find(L"X-YouTube-Client-Name: 1\r\n") != std::wstring::npos);
    CHECK(headers.find(L"X-YouTube-Client-Version: 2.1\r\n") != std::wstring::npos);
    CHECK(headers.find(L"Accept-Language:") != std::wstring::npos);
    CHECK(headers.find(L"Content-Type: application/json") != std::wstring::npos);
    const std::wstring music_headers =
        build_innertube_headers(L"1.2", L"VISITOR-12345", kYtMusicWebClientId);
    CHECK(music_headers.find(L"X-YouTube-Client-Name: 67\r\n") != std::wstring::npos);
    CHECK(music_headers.find(L"Origin: https://music.youtube.com\r\n") != std::wstring::npos);
    CHECK(music_headers.find(L"Cookie: SOCS=CAISAiAD\r\n") != std::wstring::npos);
    const std::wstring music_default_headers =
        build_innertube_headers(L"", L"V", kYtMusicWebClientId);
    CHECK(music_default_headers.find(L"X-YouTube-Client-Version: 1.20261006.10.00\r\n") !=
          std::wstring::npos);

    const std::string radio_body =
        build_innertube_radio_body(L"dQw4w9WgXcQ", L"1.2", L"VISITOR-12345");
    CHECK(radio_body.find("\"clientName\":\"WEB_REMIX\"") != std::string::npos);
    CHECK(radio_body.find("\"playlistId\":\"RDAMVMdQw4w9WgXcQ\"") != std::string::npos);
    CHECK(radio_body.find("wAEB8gECeAE%3D") != std::string::npos);
    CHECK(radio_body.find("AUTOMIX_SETTING_NORMAL") != std::string::npos);
    CHECK(radio_body.find("\"isAudioOnly\":true") != std::string::npos);
    const std::string seed_body =
        build_innertube_music_video_body(L"dQw4w9WgXcQ", L"1.2", L"VISITOR-12345");
    CHECK(seed_body.find("\"clientName\":\"WEB_REMIX\"") != std::string::npos);
    CHECK(seed_body.find("\"videoId\":\"dQw4w9WgXcQ\"") != std::string::npos);
    CHECK(seed_body.find("\"isAudioOnly\":true") != std::string::npos);

    const std::wstring html =
        L"<html><script>ytcfg.set({\"INNERTUBE_CLIENT_VERSION\":\"2.20261229.01.00\","
        L"\"VISITOR_DATA\":\"CgtAbCdEfGhIjKlMnOpQ==\"});</script></html>";
    std::wstring version;
    std::wstring visitor;
    CHECK(parse_ytcfg_from_html(html, version, visitor));
    CHECK_EQ(version, std::wstring(L"2.20261229.01.00"));
    CHECK_EQ(visitor, std::wstring(L"CgtAbCdEfGhIjKlMnOpQ=="));
    CHECK(!parse_ytcfg_from_html(L"<html>nothing</html>", version, visitor));
    const std::wstring escaped =
        L"{\\\"INNERTUBE_CLIENT_VERSION\\\":\\\"2.99\\\",\\\"VISITOR_DATA\\\":\\\"VisitorEscaped123\\\"}";
    CHECK(parse_ytcfg_from_html(escaped, version, visitor));
    CHECK_EQ(version, std::wstring(L"2.99"));
    CHECK_EQ(visitor, std::wstring(L"VisitorEscaped123"));
    CHECK(!parse_ytcfg_from_html(L"\"INNERTUBE_CLIENT_VERSION\":\"2.1\",\"VISITOR_DATA\":\"short\"",
                                 version, visitor));

    const std::string cached =
        serialize_yt_client_context(L"2.20261229.01.00", L"VISITOR-12345", 1000);
    uint64_t fetched = 0;
    CHECK(parse_yt_client_context(cached, 1000 + kYtClientContextTtlSec, kYtClientContextTtlSec,
                                  version, visitor, fetched));
    CHECK_EQ(version, std::wstring(L"2.20261229.01.00"));
    CHECK_EQ(visitor, std::wstring(L"VISITOR-12345"));
    CHECK_EQ(fetched, uint64_t{1000});
    CHECK(!parse_yt_client_context(cached, 1000 + kYtClientContextTtlSec + 1,
                                   kYtClientContextTtlSec, version, visitor, fetched));
    CHECK(parse_yt_client_context(cached, 99999999, UINT64_MAX, version, visitor, fetched));
    CHECK(!parse_yt_client_context("not a cache\n", 1000, 3600, version, visitor, fetched));

    const std::string player_body =
        build_innertube_player_body(L"dQw4w9WgXcQ", kVisionosClientVersion, L"VISITOR-12345");
    CHECK(player_body.find("\"clientName\":\"VISIONOS\"") != std::string::npos);
    CHECK(player_body.find("\"clientVersion\":\"1.02\"") != std::string::npos);
    CHECK(player_body.find("\"videoId\":\"dQw4w9WgXcQ\"") != std::string::npos);
    CHECK(player_body.find("\"visitorData\":\"VISITOR-12345\"") != std::string::npos);
    const std::wstring player_headers =
        build_innertube_headers(kVisionosClientVersion, L"VISITOR-12345", kYtVisionosClientId);
    CHECK(player_headers.find(L"X-YouTube-Client-Name: 101\r\n") != std::wstring::npos);
    CHECK(player_headers.find(L"X-YouTube-Client-Version: 1.02\r\n") != std::wstring::npos);
}

void test_youtube_policy_errors()
{
    CHECK(classify_youtube_error(L"ERROR: Sign in to confirm you're not a bot") ==
          YoutubeErrorKind::BotCheck);
    CHECK(classify_youtube_error(L"ERROR: Sign in to confirm your age") ==
          YoutubeErrorKind::NeedsAccount);
    CHECK(classify_youtube_error(L"ERROR: [youtube] x: Video unavailable") ==
          YoutubeErrorKind::NotAvailable);
    CHECK(classify_youtube_error(L"ERROR: Join this channel to get access") ==
          YoutubeErrorKind::NeedsAccount);
    CHECK(classify_youtube_error(L"ERROR: This video is available to this channel's members") ==
          YoutubeErrorKind::NeedsAccount);
    CHECK(classify_youtube_error(L"ERROR: Failed to establish a new connection") ==
          YoutubeErrorKind::Network);
    CHECK(classify_youtube_error(L"ERROR: Requested format is not available") ==
          YoutubeErrorKind::Cipher);
    CHECK(classify_youtube_error(L"ERROR: Private video") == YoutubeErrorKind::NotAvailable);
    CHECK(classify_youtube_error(L"YouTube: request cancelled") == YoutubeErrorKind::Cancelled);
    CHECK(classify_youtube_error(L"") == YoutubeErrorKind::None);

    CHECK(youtube_error_blames_egress(YoutubeErrorKind::BotCheck));
    CHECK(youtube_error_blames_egress(YoutubeErrorKind::Network));
    CHECK(!youtube_error_blames_egress(YoutubeErrorKind::NeedsAccount));
    CHECK(!youtube_error_blames_egress(YoutubeErrorKind::NotAvailable));

    YoutubeErrorKind kind = YoutubeErrorKind::None;
    const std::wstring bot_msg =
        youtube_error_user_message(L"YouTube: Sign in to confirm you're not a bot", &kind);
    CHECK(kind == YoutubeErrorKind::BotCheck);
    CHECK(bot_msg.find(L"bot check") != std::wstring::npos);
    const std::wstring signin_msg =
        youtube_error_user_message(L"YouTube: Sign in to confirm your age", &kind);
    CHECK(kind == YoutubeErrorKind::NeedsAccount);
    CHECK(signin_msg.find(L"requires signing in") != std::wstring::npos);
    const std::wstring cooling =
        youtube_error_user_message(L"YouTube: all egress routes are cooling down (rate-limited).", &kind);
    CHECK(kind == YoutubeErrorKind::Network);
    CHECK(cooling.find(L"all egress routes are cooling down") != std::wstring::npos);
    const std::wstring dead = youtube_error_user_message(L"ERROR: Video unavailable", &kind);
    CHECK(kind == YoutubeErrorKind::NotAvailable);
    CHECK(dead.find(L"unavailable") != std::wstring::npos);
}

void test_youtube_policy_player()
{
    const std::wstring json =
        L"{\"playabilityStatus\":{\"status\":\"OK\"},"
        L"\"videoDetails\":{\"videoId\":\"x\",\"lengthSeconds\":\"213\"},"
        L"\"streamingData\":{\"adaptiveFormats\":["
        L"{\"itag\":140,\"url\":\"https://rr1.googlevideo.com/aac\",\"mimeType\":\"audio/mp4; codecs=\\\"mp4a.40.2\\\"\",\"bitrate\":129000},"
        L"{\"itag\":251,\"url\":\"https://rr1.googlevideo.com/opus\",\"mimeType\":\"audio/webm; codecs=\\\"opus\\\"\",\"bitrate\":130000},"
        L"{\"itag\":248,\"signatureCipher\":\"s=abc\",\"mimeType\":\"audio/webm\",\"bitrate\":160000},"
        L"{\"itag\":137,\"url\":\"https://rr1.googlevideo.com/video\",\"mimeType\":\"video/mp4\",\"bitrate\":2000000}"
        L"]}}";
    YoutubeStreamChoice choice;
    CHECK(parse_youtube_player_response(json, choice));
    CHECK(choice.ok);
    CHECK_EQ(choice.itag, std::wstring(L"251"));
    CHECK_EQ(choice.url, std::wstring(L"https://rr1.googlevideo.com/opus"));
    CHECK_EQ(choice.duration_sec, 213.0);

    // Opus ciphered-only -> falls back to plain AAC 140.
    const std::wstring aac_only =
        L"{\"playabilityStatus\":{\"status\":\"OK\"},\"streamingData\":{\"adaptiveFormats\":["
        L"{\"itag\":251,\"signatureCipher\":\"s=abc\",\"mimeType\":\"audio/webm\"},"
        L"{\"itag\":140,\"url\":\"https://rr1.googlevideo.com/aac\",\"mimeType\":\"audio/mp4\"}]}}";
    CHECK(parse_youtube_player_response(aac_only, choice));
    CHECK_EQ(choice.itag, std::wstring(L"140"));
    CHECK_EQ(choice.url, std::wstring(L"https://rr1.googlevideo.com/aac"));

    // All audio ciphered -> no native success, yt-dlp fallback stays in charge.
    const std::wstring cipher_only =
        L"{\"playabilityStatus\":{\"status\":\"OK\"},\"streamingData\":{\"adaptiveFormats\":["
        L"{\"itag\":251,\"signatureCipher\":\"s=abc\",\"mimeType\":\"audio/webm\"}]}}";
    CHECK(!parse_youtube_player_response(cipher_only, choice));
    CHECK(choice.has_cipher_only);
    CHECK(choice.error_kind == YoutubeErrorKind::Cipher);

    const std::wstring bot =
        L"{\"playabilityStatus\":{\"status\":\"LOGIN_REQUIRED\",\"reason\":\"Sign in to confirm you're not a bot\"}}";
    CHECK(!parse_youtube_player_response(bot, choice));
    CHECK(choice.error_kind == YoutubeErrorKind::BotCheck);
    const std::wstring age =
        L"{\"playabilityStatus\":{\"status\":\"LOGIN_REQUIRED\",\"reason\":\"Sign in to confirm your age\"}}";
    CHECK(!parse_youtube_player_response(age, choice));
    CHECK(choice.error_kind == YoutubeErrorKind::NeedsAccount);
    const std::wstring dead =
        L"{\"playabilityStatus\":{\"status\":\"ERROR\",\"reason\":\"Video unavailable\"}}";
    CHECK(!parse_youtube_player_response(dead, choice));
    CHECK(choice.error_kind == YoutubeErrorKind::NotAvailable);
    CHECK(!parse_youtube_player_response(L"{not json", choice));
}

void test_youtube_policy_refusals()
{
    YoutubeRefusalMemory memory;
    const uint64_t t0 = 1000;
    memory.mark_refused(L"vidA", YoutubeSource::VisionOs, YoutubeErrorKind::BotCheck, t0);
    CHECK(memory.is_cooling(L"vidA", YoutubeSource::VisionOs, t0 + 10));
    CHECK_EQ(memory.last_kind(L"vidA", YoutubeSource::VisionOs, t0 + 10),
             YoutubeErrorKind::BotCheck);
    CHECK(!memory.is_cooling(L"vidA", YoutubeSource::YtDlp, t0 + 10));
    CHECK(!memory.is_cooling(L"vidB", YoutubeSource::VisionOs, t0 + 10));
    CHECK(!memory.is_cooling(L"vidA", YoutubeSource::VisionOs,
                             t0 + youtube_refusal_cooldown_sec(YoutubeErrorKind::BotCheck) + 1));
    // NeedsAccount gets a longer cooldown and does not expire with botcheck.
    memory.mark_refused(L"vidA", YoutubeSource::VisionOs, YoutubeErrorKind::NeedsAccount, t0);
    CHECK(memory.is_cooling(L"vidA", YoutubeSource::VisionOs, t0 + 1000));
    CHECK(!memory.is_cooling(L"vidA", YoutubeSource::VisionOs,
                             t0 + youtube_refusal_cooldown_sec(YoutubeErrorKind::NeedsAccount) + 1));
    // Other/cancelled errors are never remembered.
    memory.mark_refused(L"vidC", YoutubeSource::VisionOs, YoutubeErrorKind::Other, t0);
    memory.mark_refused(L"vidC", YoutubeSource::VisionOs, YoutubeErrorKind::Cancelled, t0);
    CHECK_EQ(memory.size(), size_t{1});
    // Clearing a video drops all its sources, leaving other videos.
    memory.mark_refused(L"vidA", YoutubeSource::YtDlp, YoutubeErrorKind::BotCheck, t0);
    memory.mark_refused(L"vidB", YoutubeSource::YtDlp, YoutubeErrorKind::NotAvailable, t0);
    CHECK_EQ(memory.size(), size_t{3});
    memory.clear_video(L"vidA");
    CHECK(!memory.is_cooling(L"vidA", YoutubeSource::YtDlp, t0 + 10));
    CHECK(memory.is_cooling(L"vidB", YoutubeSource::YtDlp, t0 + 10));
    memory.prune(t0 + 100000);
    CHECK_EQ(memory.size(), size_t{0});

    // Platform seam: injected fake visionOS payload resolves without network.
    youtube_reset_runtime_state_for_tests();
    youtube_set_player_http_hook_for_tests(
        [](const std::string& body, const std::wstring&, std::string& response, int& status) {
            if (body.find("\"videoId\":\"dQw4w9WgXcQ\"") == std::string::npos ||
                body.find("VISIONOS") == std::string::npos)
                return false;
            response =
                "{\"playabilityStatus\":{\"status\":\"OK\"},"
                "\"videoDetails\":{\"lengthSeconds\":\"213\"},"
                "\"streamingData\":{\"adaptiveFormats\":["
                "{\"itag\":140,\"url\":\"https://rr1.googlevideo.com/aac\",\"mimeType\":\"audio/mp4\"},"
                "{\"itag\":251,\"url\":\"https://rr1.googlevideo.com/opus\",\"mimeType\":\"audio/webm\"}]}}";
            status = 200;
            return true;
        });
    YoutubeStreamInfo info;
    std::wstring error;
    CHECK(resolve_youtube_stream_info(L"dQw4w9WgXcQ", info, error));
    CHECK_EQ(info.url, std::wstring(L"https://rr1.googlevideo.com/opus"));
    CHECK_EQ(info.user_agent, std::wstring(kVisionosUserAgent));
    CHECK_EQ(info.duration_sec, 213.0);
    CHECK(info.proxy_url.empty());
    youtube_reset_runtime_state_for_tests();
}

void test_youtube_policy_ytdlp_prefetch()
{
    const std::vector<std::wstring> def_args = youtube_ytdlp_extractor_args(L"");
    CHECK_EQ(def_args.size(), size_t{2});
    CHECK_EQ(def_args[0], std::wstring(L"--extractor-args"));
    CHECK_EQ(def_args[1], std::wstring(L"youtube:player_client=default,web_safari"));
    const std::vector<std::wstring> custom = youtube_ytdlp_extractor_args(L"tv,web");
    CHECK_EQ(custom[1], std::wstring(L"youtube:player_client=tv,web"));

    const std::vector<std::wstring> js =
        youtube_js_runtime_args({ L"node", L"deno", L"quickjs", L"bogus" });
    CHECK_EQ(js.size(), size_t{6});
    CHECK_EQ(js[0], std::wstring(L"--js-runtimes"));
    CHECK_EQ(js[1], std::wstring(L"node"));
    CHECK_EQ(js[3], std::wstring(L"deno"));
    CHECK_EQ(js[5], std::wstring(L"quickjs"));
    CHECK(youtube_js_runtime_args({}).empty());

    CHECK(ytdlp_needs_refresh(0, 100000));
    CHECK(!ytdlp_needs_refresh(1000, 1000));
    CHECK(!ytdlp_needs_refresh(1000, 1000 + kYtDlpMaxAgeSec));
    CHECK(ytdlp_needs_refresh(1000, 1000 + kYtDlpMaxAgeSec + 1));

    const std::wstring hex(64, L'a');
    const std::wstring sums = L"0123  yt-dlp.exe\r\n" + hex + L"  yt-dlp.exe\r\n";
    CHECK(verify_sha256_in_sums(sums, L"yt-dlp.exe", hex));
    CHECK(!verify_sha256_in_sums(sums, L"yt-dlp.exe", std::wstring(64, L'b')));
    CHECK(!verify_sha256_in_sums(sums, L"other.exe", hex));
    const std::wstring star_sums = hex + L" *yt-dlp.exe\n";
    CHECK(verify_sha256_in_sums(star_sums, L"yt-dlp.exe", hex));
    CHECK(!verify_sha256_in_sums(sums, L"yt-dlp.exe", L"abc"));

    YoutubePrefetchInput in;
    in.player_playing = true;
    in.current_is_youtube = true;
    in.has_next = true;
    in.next_is_youtube = true;
    in.current_id = L"vidA";
    in.next_id = L"vidB";
    YoutubePrefetchDecision d = decide_youtube_next_prefetch(in);
    CHECK(d.resolve_stream);
    CHECK(d.start_download);
    CHECK_EQ(d.video_id, std::wstring(L"vidB"));

    auto blocked = [&](auto mutate) {
        YoutubePrefetchInput copy = in;
        mutate(copy);
        const YoutubePrefetchDecision r = decide_youtube_next_prefetch(copy);
        return !r.resolve_stream && !r.start_download;
    };
    CHECK(blocked([](YoutubePrefetchInput& i) { i.radio_active = true; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.player_playing = false; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.current_is_youtube = false; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.has_next = false; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.next_is_youtube = false; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.next_cached = true; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.repeat_one = true; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.next_id = i.current_id; }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.next_id.clear(); }));
    CHECK(blocked([](YoutubePrefetchInput& i) { i.current_settled = false; }));

    in.next_resolve_inflight = true;
    d = decide_youtube_next_prefetch(in);
    CHECK(!d.resolve_stream);
    CHECK(d.start_download);
    in.any_download_active = true;
    d = decide_youtube_next_prefetch(in);
    CHECK(!d.resolve_stream);
    CHECK(!d.start_download);
    in = YoutubePrefetchInput{};
    in.player_playing = true;
    in.current_is_youtube = true;
    in.has_next = true;
    in.next_is_youtube = true;
    in.current_id = L"vidA";
    in.next_id = L"vidB";
    in.next_resolve_attempted = true;
    d = decide_youtube_next_prefetch(in);
    CHECK(!d.resolve_stream);
    CHECK(d.start_download);
}

void test_youtube_policy_format_cache()
{
    const std::vector<std::wstring>& exts = youtube_cache_extensions();
    CHECK_EQ(exts.size(), size_t{4});
    CHECK_EQ(exts[0], std::wstring(L".opus"));
    CHECK(std::find(exts.begin(), exts.end(), L".webm") != exts.end());
    CHECK(std::find(exts.begin(), exts.end(), L".m4a") != exts.end());
    CHECK(std::find(exts.begin(), exts.end(), L".mp4") != exts.end());

    const std::wstring resolve = youtube_ytdlp_resolve_format_selector();
    CHECK(resolve.rfind(L"251/140/", 0) == 0);
    CHECK(resolve.find(L"bestaudio[acodec=opus]") != std::wstring::npos);
    CHECK(resolve.find(L"bestaudio[ext=m4a]") != std::wstring::npos);
    CHECK_EQ(youtube_ytdlp_download_format_selector(true), resolve);
    const std::wstring safe = youtube_ytdlp_download_format_selector(false);
    CHECK(safe.rfind(L"140/", 0) == 0);
    CHECK(safe.find(L"251") == std::wstring::npos);

    const std::vector<std::wstring> extra =
        youtube_ytdlp_download_extra_args(true, L"C:\\ff\\ffmpeg.exe");
    CHECK_EQ(extra.size(), size_t{4});
    CHECK_EQ(extra[0], std::wstring(L"--remux-video"));
    CHECK_EQ(extra[1], std::wstring(L"opus"));
    CHECK_EQ(extra[2], std::wstring(L"--ffmpeg-location"));
    CHECK_EQ(extra[3], std::wstring(L"C:\\ff\\ffmpeg.exe"));
    CHECK_EQ(youtube_ytdlp_download_extra_args(true, L"").size(), size_t{2});
    CHECK(youtube_ytdlp_download_extra_args(false, L"C:\\ff\\ffmpeg.exe").empty());

    CHECK_EQ(youtube_ytdlp_extractor_args(kYtDlpAltPlayerClients)[1],
             std::wstring(L"youtube:player_client=web_safari,tv"));

    CHECK(youtube_visionos_should_retry(YoutubeErrorKind::BotCheck, L""));
    CHECK(youtube_visionos_should_retry(YoutubeErrorKind::Network, L""));
    CHECK(youtube_visionos_should_retry(YoutubeErrorKind::NeedsAccount, L"LOGIN_REQUIRED"));
    CHECK(youtube_visionos_should_retry(YoutubeErrorKind::NotAvailable, L"UNPLAYABLE"));
    CHECK(!youtube_visionos_should_retry(YoutubeErrorKind::NeedsAccount, L"OK"));
    CHECK(!youtube_visionos_should_retry(YoutubeErrorKind::NotAvailable, L"ERROR"));
    CHECK(!youtube_visionos_should_retry(YoutubeErrorKind::Cipher, L""));
    CHECK(youtube_native_botcheck_refusal(YoutubeErrorKind::BotCheck));
    CHECK(youtube_native_botcheck_refusal(YoutubeErrorKind::Network));
    CHECK(!youtube_native_botcheck_refusal(YoutubeErrorKind::NeedsAccount));
    CHECK(youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind::BotCheck,
                                                 YoutubeErrorKind::BotCheck, false));
    CHECK(youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind::Network,
                                                 YoutubeErrorKind::Other, false));
    CHECK(!youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind::BotCheck,
                                                  YoutubeErrorKind::BotCheck, true));
    CHECK(!youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind::BotCheck,
                                                  YoutubeErrorKind::NeedsAccount, false));
    CHECK(!youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind::NeedsAccount,
                                                  YoutubeErrorKind::BotCheck, false));
}

void test_youtube_policy_visionos_retry()
{
    const std::string bot_json =
        "{\"playabilityStatus\":{\"status\":\"LOGIN_REQUIRED\","
        "\"reason\":\"Sign in to confirm you're not a bot\"}}";
    const std::string ok_json =
        "{\"playabilityStatus\":{\"status\":\"OK\"},"
        "\"videoDetails\":{\"lengthSeconds\":\"213\"},"
        "\"streamingData\":{\"adaptiveFormats\":["
        "{\"itag\":140,\"url\":\"https://rr1.googlevideo.com/aac\",\"mimeType\":\"audio/mp4\"},"
        "{\"itag\":251,\"url\":\"https://rr1.googlevideo.com/opus\",\"mimeType\":\"audio/webm\"}]}}";

    // Bot check -> one retry with fresh visitorData on IPv6, then success.
    youtube_reset_runtime_state_for_tests();
    youtube_set_egress_endpoints_for_tests({ L"127.0.0.1", L"::1" });
    std::vector<std::pair<std::string, std::wstring>> calls;
    youtube_set_player_http_hook_for_tests(
        [&](const std::string& body, const std::wstring& proxy, std::string& response,
            int& status) {
            calls.emplace_back(body, proxy);
            response = calls.size() == 1 ? bot_json : ok_json;
            status = 200;
            return true;
        });
    YoutubeStreamInfo info;
    YoutubeErrorKind kind = YoutubeErrorKind::Other;
    std::wstring error;
    CHECK(youtube_test_try_visionos_resolve(L"vidRetry", info, kind, error));
    CHECK(kind == YoutubeErrorKind::None);
    CHECK_EQ(calls.size(), size_t{2});
    CHECK(calls[0].first.find("test-visitor-data") != std::string::npos);
    CHECK(calls[0].first.find("test-visitor-data-fresh") == std::string::npos);
    CHECK(calls[1].first.find("test-visitor-data-fresh") != std::string::npos);
    CHECK(!calls[0].second.empty());
    CHECK(!calls[1].second.empty());
    CHECK(calls[0].second != calls[1].second);
    CHECK_EQ(info.url, std::wstring(L"https://rr1.googlevideo.com/opus"));
    CHECK_EQ(info.source_address, std::wstring(L"::1"));
    youtube_reset_runtime_state_for_tests();

    // Success on the first attempt: no retry loop.
    youtube_set_egress_endpoints_for_tests({ L"127.0.0.1", L"::1" });
    size_t success_calls = 0;
    youtube_set_player_http_hook_for_tests(
        [&](const std::string&, const std::wstring&, std::string& response, int& status) {
            ++success_calls;
            response = ok_json;
            status = 200;
            return true;
        });
    info = YoutubeStreamInfo{};
    kind = YoutubeErrorKind::Other;
    error.clear();
    CHECK(youtube_test_try_visionos_resolve(L"vidOnce", info, kind, error));
    CHECK_EQ(success_calls, size_t{1});
    CHECK_EQ(info.source_address, std::wstring(L"127.0.0.1"));
    youtube_reset_runtime_state_for_tests();

    // Two refusals: bounded to exactly one retry.
    youtube_set_egress_endpoints_for_tests({ L"127.0.0.1", L"::1" });
    size_t bot_calls = 0;
    youtube_set_player_http_hook_for_tests(
        [&](const std::string&, const std::wstring&, std::string& response, int& status) {
            ++bot_calls;
            response = bot_json;
            status = 200;
            return true;
        });
    info = YoutubeStreamInfo{};
    kind = YoutubeErrorKind::Other;
    error.clear();
    CHECK(!youtube_test_try_visionos_resolve(L"vidBounded", info, kind, error));
    CHECK_EQ(bot_calls, size_t{2});
    CHECK(kind == YoutubeErrorKind::BotCheck);
    CHECK(error.find(L"not a bot") != std::wstring::npos);
    youtube_reset_runtime_state_for_tests();

    // UNPLAYABLE refusal also retries once with a fresh visitor.
    const std::string unplayable =
        "{\"playabilityStatus\":{\"status\":\"UNPLAYABLE\",\"reason\":\"Refused\"}}";
    youtube_set_egress_endpoints_for_tests({ L"127.0.0.1", L"::1" });
    calls.clear();
    youtube_set_player_http_hook_for_tests(
        [&](const std::string& body, const std::wstring& proxy, std::string& response,
            int& status) {
            calls.emplace_back(body, proxy);
            response = calls.size() == 1 ? unplayable : ok_json;
            status = 200;
            return true;
        });
    info = YoutubeStreamInfo{};
    kind = YoutubeErrorKind::Other;
    error.clear();
    CHECK(youtube_test_try_visionos_resolve(L"vidUnplayable", info, kind, error));
    CHECK_EQ(calls.size(), size_t{2});
    CHECK(calls[1].first.find("test-visitor-data-fresh") != std::string::npos);
    youtube_reset_runtime_state_for_tests();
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

void test_youtube_direct_search_parse()
{
    std::vector<std::wstring> ids, titles, channels;
    std::wstring token;
    // Modern songs page: videoRenderer entries + continuationItemRenderer token.
    const std::wstring songs =
        L"{\"contents\":{\"a\":{\"videoRenderer\":{\"videoId\":\"VID1\","
        L"\"title\":{\"runs\":[{\"text\":\"Song One\"}]},"
        L"\"ownerText\":{\"runs\":[{\"text\":\"Chan A\"}]},"
        L"\"lengthText\":{\"simpleText\":\"3:05\"}}},"
        L"\"b\":{\"videoRenderer\":{\"videoId\":\"VID2\","
        L"\"title\":{\"runs\":[{\"text\":\"Song Two\"}]},"
        L"\"ownerText\":{\"runs\":[{\"text\":\"Chan B\"}]}}},"
        L"\"c\":{\"continuationItemRenderer\":{\"trigger\":\"CONTINUATION_TRIGGER_ON_ITEM_SHOWN\","
        L"\"continuationEndpoint\":{\"continuationCommand\":{\"token\":\"TOK_NEXT\"}}}}}}";
    youtube_test_parse_direct_search(songs, false, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{2});
    CHECK_EQ(ids[0], std::wstring(L"VID1"));
    CHECK_EQ(titles[0], std::wstring(L"Song One"));
    CHECK_EQ(channels[0], std::wstring(L"Chan A"));
    CHECK_EQ(ids[1], std::wstring(L"VID2"));
    CHECK_EQ(token, std::wstring(L"TOK_NEXT"));

    // Legacy reply: continuations[].nextContinuationData.continuation token.
    const std::wstring legacy =
        L"{\"contents\":{\"videoRenderer\":{\"videoId\":\"VIDL\","
        L"\"title\":{\"simpleText\":\"Legacy Song\"},"
        L"\"ownerText\":{\"runs\":[{\"text\":\"Chan L\"}]}}},"
        L"\"continuations\":[{\"nextContinuationData\":{\"continuation\":\"LEG_TOK\","
        L"\"clickTrackingParams\":\"x\"}}]}";
    youtube_test_parse_direct_search(legacy, false, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{1});
    CHECK_EQ(ids[0], std::wstring(L"VIDL"));
    CHECK_EQ(token, std::wstring(L"LEG_TOK"));

    // Modern playlist page: lockupViewModel entries (contentId, title, channel).
    const std::wstring playlists =
        L"{\"contents\":{\"a\":{\"lockupViewModel\":{"
        L"\"contentImage\":{\"x\":{\"title\":{\"content\":\"Wrong\"}}},"
        L"\"metadata\":{\"lockupMetadataViewModel\":{\"title\":{\"content\":\"Korn Mix\"},"
        L"\"metadata\":{\"contentMetadataViewModel\":{\"metadataRows\":["
        L"{\"metadataParts\":[{\"text\":{\"content\":\"KornVEVO\",\"commandRuns\":[]}}]},"
        L"{\"metadataParts\":[{\"text\":{\"content\":\"Byline\",\"commandRuns\":[{\"onTap\":"
        L"{\"innertubeCommand\":{\"watchEndpoint\":{\"playlistId\":\"PLOTHER\"}}}}]}}]}"
        L"]}}}},\"contentId\":\"PLabc123\",\"contentType\":\"LOCKUP_CONTENT_TYPE_PLAYLIST\"}},"
        L"\"b\":{\"continuationItemRenderer\":{\"continuationEndpoint\":"
        L"{\"continuationCommand\":{\"token\":\"PL_TOK\"}}}}}}";
    youtube_test_parse_direct_search(playlists, true, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{1});
    CHECK_EQ(ids[0], std::wstring(L"PLabc123"));
    CHECK_EQ(titles[0], std::wstring(L"Korn Mix"));
    CHECK_EQ(channels[0], std::wstring(L"KornVEVO"));
    CHECK_EQ(token, std::wstring(L"PL_TOK"));
    // Lockups are ignored in the songs scanner.
    youtube_test_parse_direct_search(playlists, false, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{0});
    CHECK_EQ(token, std::wstring(L"PL_TOK"));

    // YouTube Music search rows: musicResponsiveListItemRenderer with
    // flexColumns title/artist • album • duration and playlistItemData.
    const std::wstring ytm_songs =
        L"{\"contents\":{\"musicShelfRenderer\":{\"contents\":["
        L"{\"musicResponsiveListItemRenderer\":{\"flexColumns\":["
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"Toxicity\"}]}}},"
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"System Of A Down\"},{\"text\":\" \\u2022 \"},"
        L"{\"text\":\"Toxicity\"},{\"text\":\" \\u2022 \"},{\"text\":\"3:39\"}]}}}],"
        L"\"playlistItemData\":{\"videoId\":\"mUEsqQpact0\"}}},"
        L"{\"continuationItemRenderer\":{\"continuationEndpoint\":"
        L"{\"continuationCommand\":{\"token\":\"YT_TOK\"}}}}]}}}";
    youtube_test_parse_direct_search(ytm_songs, false, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{1});
    CHECK_EQ(ids[0], std::wstring(L"mUEsqQpact0"));
    CHECK_EQ(titles[0], std::wstring(L"Toxicity"));
    CHECK_EQ(channels[0], std::wstring(L"System Of A Down"));
    CHECK_EQ(token, std::wstring(L"YT_TOK"));

    // Song row with only navigationEndpoint (no playlistItemData) and a
    // metadata bullet without surrounding spaces.
    const std::wstring ytm_nav_only =
        L"{\"contents\":{\"musicResponsiveListItemRenderer\":{\"flexColumns\":["
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"Only Nav\"}]}}},"
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"Artist X\"},{\"text\":\"\\u2022\"},{\"text\":\"2:01\"}]}}}],"
        L"\"navigationEndpoint\":{\"watchEndpoint\":{\"videoId\":\"NAVONLY1\"}}}}}";
    youtube_test_parse_direct_search(ytm_nav_only, false, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{1});
    CHECK_EQ(ids[0], std::wstring(L"NAVONLY1"));
    CHECK_EQ(channels[0], std::wstring(L"Artist X"));

    const std::wstring ytm_playlists =
        L"{\"contents\":{\"musicShelfRenderer\":{\"contents\":["
        L"{\"musicResponsiveListItemRenderer\":{\"flexColumns\":["
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"Rage Rock\"}]}}},"
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"YouTube Music\"},{\"text\":\" \\u2022 \"},"
        L"{\"text\":\"100 songs\"}]}}}],"
        L"\"navigationEndpoint\":{\"browseEndpoint\":"
        L"{\"browseId\":\"VLRDCLAK5uy_mPqT1su7A0jeg2kTWdhj7I6JyDfwD4O-4\"}}}},"
        L"{\"musicResponsiveListItemRenderer\":{\"flexColumns\":["
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"Not a playlist\"}]}}}],"
        L"\"navigationEndpoint\":{\"browseEndpoint\":{\"browseId\":\"UC123\"}}}}]}}}";
    youtube_test_parse_direct_search(ytm_playlists, true, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{1});
    CHECK_EQ(ids[0], std::wstring(L"RDCLAK5uy_mPqT1su7A0jeg2kTWdhj7I6JyDfwD4O-4"));
    CHECK_EQ(titles[0], std::wstring(L"Rage Rock"));
    CHECK_EQ(channels[0], std::wstring(L"YouTube Music"));

    // Truncated reply must not emit bogus hits.
    youtube_test_parse_direct_search(L"{\"contents\":{\"musicResponsiveListItemRenderer\":{\"flexColumns\":[",
                                     false, ids, titles, channels, token);
    CHECK_EQ(ids.size(), size_t{0});

    // YouTube Music radio queue rows: playlistPanelVideoRenderer with both
    // videoId and playlistId (videoId wins), a wrapped primary/counterpart
    // entry, and a stray responsive row that radio mode must ignore.
    const std::wstring radio =
        L"{\"contents\":{\"musicQueueRenderer\":{\"content\":{\"playlistPanelRenderer\":"
        L"{\"contents\":[{\"playlistPanelVideoRenderer\":{\"videoId\":\"VIDR1\","
        L"\"playlistId\":\"RDAMVMRADIO\","
        L"\"title\":{\"runs\":[{\"text\":\"Aerials\"}]},"
        L"\"longBylineText\":{\"runs\":[{\"text\":\"System Of A Down\"},"
        L"{\"text\":\" \\u2022 \"},{\"text\":\"Toxicity\"},"
        L"{\"text\":\" \\u2022 \"},{\"text\":\"2001\"}]},"
        L"\"lengthText\":{\"runs\":[{\"text\":\"3:39\"}]}}},"
        L"{\"playlistPanelVideoRenderer\":{\"playlistId\":\"RDAMVMRADIO\","
        L"\"videoId\":\"VIDR2\",\"title\":{\"simpleText\":\"Chop Suey!\"}}},"
        L"{\"playlistPanelVideoWrapperRenderer\":{\"primaryRenderer\":"
        L"{\"playlistPanelVideoRenderer\":{\"videoId\":\"VIDR3\","
        L"\"title\":{\"runs\":[{\"text\":\"Faint\"}]}}},"
        L"\"counterpart\":[{\"playlistPanelVideoRenderer\":{\"videoId\":\"CP1\","
        L"\"title\":{\"runs\":[{\"text\":\"Counterpart\"}]}}}]}},"
        L"{\"playlistPanelVideoRenderer\":{\"videoId\":\"VIDVID1\","
        L"\"title\":{\"runs\":[{\"text\":\"Official Video\"}]},"
        L"\"navigationEndpoint\":{\"watchEndpoint\":{\"videoId\":\"VIDVID1\","
        L"\"watchEndpointMusicSupportedConfigs\":{\"watchEndpointMusicConfig\":"
        L"{\"musicVideoType\":\"MUSIC_VIDEO_TYPE_OMV\"}}}}}},"
        L"{\"musicResponsiveListItemRenderer\":{\"flexColumns\":["
        L"{\"musicResponsiveListItemFlexColumnRenderer\":{\"text\":{\"runs\":["
        L"{\"text\":\"Stray\"}]}}}],\"playlistItemData\":{\"videoId\":\"NOPE\"}}}]}}}}}";
    std::vector<YouTubeEntry> radio_entries;
    youtube_test_parse_direct_radio(radio, radio_entries);
    CHECK_EQ(radio_entries.size(), size_t{3});
    CHECK_EQ(radio_entries[0].id, std::wstring(L"VIDR1"));
    CHECK_EQ(radio_entries[0].title, std::wstring(L"Aerials"));
    CHECK_EQ(radio_entries[0].channel, std::wstring(L"System Of A Down"));
    CHECK(radio_entries[0].duration_sec == 219.0);
    CHECK_EQ(radio_entries[0].year, 2001);
    CHECK_EQ(radio_entries[1].id, std::wstring(L"VIDR2"));
    CHECK_EQ(radio_entries[2].id, std::wstring(L"VIDR3"));
    CHECK_EQ(radio_entries[2].title, std::wstring(L"Faint"));
    bool counterpart_leaked = false;
    for (const YouTubeEntry& e : radio_entries)
        if (e.id == L"CP1" || e.id == L"NOPE" || e.id == L"RDAMVMRADIO" || e.id == L"VIDVID1")
            counterpart_leaked = true;
    CHECK(!counterpart_leaked);

    // When a radio page has only videos, keep them rather than returning none.
    const std::wstring only_video =
        L"{\"contents\":{\"playlistPanelRenderer\":{\"contents\":["
        L"{\"playlistPanelVideoRenderer\":{\"videoId\":\"VIDONLY\","
        L"\"title\":{\"runs\":[{\"text\":\"Only Video\"}]},"
        L"\"navigationEndpoint\":{\"watchEndpoint\":{\"videoId\":\"VIDONLY\","
        L"\"watchEndpointMusicSupportedConfigs\":{\"watchEndpointMusicConfig\":"
        L"{\"musicVideoType\":\"MUSIC_VIDEO_TYPE_OMV\"}}}}}}]}}}}";
    std::vector<YouTubeEntry> video_only_entries;
    youtube_test_parse_direct_radio(only_video, video_only_entries);
    CHECK_EQ(video_only_entries.size(), size_t{1});
    CHECK_EQ(video_only_entries[0].id, std::wstring(L"VIDONLY"));

    CHECK_EQ(youtube_test_rd_mix_video_id(
                 L"https://www.youtube.com/watch?v=iywaBOMvYLI&list=RDiywaBOMvYLI"),
             std::wstring(L"iywaBOMvYLI"));
    CHECK_EQ(youtube_test_rd_mix_video_id(
                 L"https://music.youtube.com/watch?v=iywaBOMvYLI&list=RDiywaBOMvYLI&index=3"),
             std::wstring(L"iywaBOMvYLI"));
    CHECK(youtube_test_rd_mix_video_id(
              L"https://www.youtube.com/watch?v=iywaBOMvYLI&list=PLabc").empty());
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
    test_youtube_policy_search_context();
    test_youtube_direct_search_parse();
    test_youtube_policy_errors();
    test_youtube_policy_player();
    test_youtube_policy_refusals();
    test_youtube_policy_ytdlp_prefetch();
    test_youtube_policy_format_cache();
    test_youtube_policy_visionos_retry();
}
