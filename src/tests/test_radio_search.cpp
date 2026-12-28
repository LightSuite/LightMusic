#include "test_util.h"

#include <string>
#include <vector>

#include "radio_search.h"

namespace {

void test_radio_search_path()
{
    CHECK_EQ(radio_search_api_path(L"jazz", 3),
             std::wstring(L"/json/stations/search?name=jazz&limit=3&hidebroken=true&order=votes&reverse=true"));
    CHECK_EQ(radio_search_api_path(L"  rock & roll  ", 40),
             std::wstring(L"/json/stations/search?name=rock%20%26%20roll&limit=40&hidebroken=true&order=votes&reverse=true"));
    CHECK_EQ(radio_search_api_path(L"", 1000),
             std::wstring(L"/json/stations/search?name=&limit=100&hidebroken=true&order=votes&reverse=true"));
}

void test_radio_search_json()
{
    const std::string json =
        "["
        "{\"name\":\"  101 SMOOTH JAZZ \",\"url\":\"http://a.example/list.m3u\","
        "\"url_resolved\":\"http://stream.example/jazz.mp3\",\"tags\":\"jazz,smooth\","
        "\"country\":\"USA\",\"language\":\"english\",\"codec\":\"MP3\",\"bitrate\":192,"
        "\"hls\":0,\"lastcheckok\":1,\"votes\":220,\"stationuuid\":\"uuid-1\","
        "\"favicon\":\" https://img.example/logo.png \","
        "\"homepage\":\"https://station.example/ \","
        "\"nested\":{\"a\":[1,2,null,\"x\\\"y\"]}},"
        "{\"name\":\"Caf\\u00e9 AAC\",\"url\":\"https://stream.example/cafe\","
        "\"url_resolved\":\"\",\"tags\":\"\",\"country\":\"France\",\"language\":\"french\","
        "\"codec\":\"AAC+\",\"bitrate\":128,\"hls\":0,\"lastcheckok\":1,\"votes\":5,"
        "\"stationuuid\":\"uuid-2\",\"favicon\":\"javascript:alert(1)\",\"homepage\":\"\"},"
        "{\"name\":\"Broken\",\"url\":\"http://down.example/x\",\"url_resolved\":"
        "\"http://down.example/x\",\"codec\":\"MP3\",\"hls\":0,\"lastcheckok\":0},"
        "{\"name\":\"HLS only\",\"url\":\"https://hls.example/live.m3u8\",\"url_resolved\":\"\","
        "\"codec\":\"MP3\",\"hls\":1,\"lastcheckok\":1},"
        "{\"name\":\"OGG station\",\"url\":\"http://ogg.example/live\",\"url_resolved\":\"\","
        "\"codec\":\"OGG\",\"hls\":0,\"lastcheckok\":1},"
        "{\"name\":\"Duplicate\",\"url\":\"http://stream.example/jazz.mp3\","
        "\"url_resolved\":\"http://stream.example/jazz.mp3\",\"codec\":\"MP3\","
        "\"hls\":0,\"lastcheckok\":1},"
        "{\"name\":\"No codec\",\"url\":\"http://nocodec.example/live\",\"url_resolved\":\"\","
        "\"codec\":\"\",\"hls\":0,\"lastcheckok\":1}"
        "]";
    std::vector<RadioStationResult> results;
    CHECK(parse_radio_search_json(json, results));
    CHECK_EQ(results.size(), size_t{3});
    CHECK_EQ(results[0].name, std::wstring(L"101 SMOOTH JAZZ"));
    CHECK_EQ(results[0].url, std::wstring(L"http://stream.example/jazz.mp3"));
    CHECK_EQ(results[0].codec, std::wstring(L"mp3"));
    CHECK_EQ(results[0].bitrate_kbps, 192);
    CHECK_EQ(results[0].votes, 220);
    CHECK_EQ(results[0].country, std::wstring(L"USA"));
    CHECK_EQ(results[0].stationuuid, std::wstring(L"uuid-1"));
    CHECK_EQ(results[0].favicon, std::wstring(L"https://img.example/logo.png"));
    CHECK_EQ(results[0].homepage, std::wstring(L"https://station.example/"));
    CHECK_EQ(results[1].name, std::wstring(L"Caf\u00E9 AAC"));
    CHECK_EQ(results[1].url, std::wstring(L"https://stream.example/cafe"));
    CHECK_EQ(results[1].codec, std::wstring(L"aacp"));
    CHECK(results[1].favicon.empty());
    CHECK(results[1].homepage.empty());

    // Radio artwork keys: http(s) logos become synthetic artwork paths.
    CHECK_EQ(radio_logo_artwork_path(L"  https://img.example/logo.png "),
             std::wstring(L"radioart:https://img.example/logo.png"));
    CHECK(radio_logo_artwork_path(L"javascript:alert(1)").empty());
    CHECK(radio_logo_artwork_path(L"").empty());
    CHECK(is_radio_artwork_path(L"radioart:https://img.example/logo.png"));
    CHECK(!is_radio_artwork_path(L"https://img.example/logo.png"));
    CHECK_EQ(radio_logo_url_from_artwork_path(L"radioart:http://img.example/a.ico"),
             std::wstring(L"http://img.example/a.ico"));
    CHECK(radio_logo_url_from_artwork_path(L"radioart:not-http").empty());
    const std::wstring station_key =
        radio_station_artwork_path(L"Aspen 102.3", L"https://stream.example/a|b.mp3",
                                   L"https://fmaspen.com/", L"");
    CHECK(is_radio_artwork_path(station_key));
    RadioArtworkRequest parsed;
    CHECK(parse_radio_station_artwork_path(station_key, parsed));
    CHECK_EQ(parsed.name, std::wstring(L"Aspen 102.3"));
    CHECK_EQ(parsed.stream_url, std::wstring(L"https://stream.example/a|b.mp3"));
    CHECK_EQ(parsed.homepage, std::wstring(L"https://fmaspen.com/"));
    CHECK(parsed.favicon_url.empty());
    CHECK(!parse_radio_station_artwork_path(L"radioart:https://img.example/a.png", parsed));
    CHECK_EQ(results[2].name, std::wstring(L"No codec"));
    CHECK_EQ(results[2].codec, std::wstring(L"mp3"));

    CHECK(!parse_radio_search_json("", results));
    CHECK(results.empty());
    CHECK(!parse_radio_search_json("{\"not\":\"array\"}", results));
    CHECK(parse_radio_search_json("[]", results));
    CHECK(results.empty());
}

void test_tunein_fallback()
{
    CHECK_EQ(tunein_search_api_path(L"rock & roll"),
             std::wstring(L"/Search.ashx?query=rock%20%26%20roll&render=json&formats=mp3,aac&filter=s"));
    const std::string json =
        "{\"head\":{\"title\":\"Search Results: aspen 102.3\",\"status\":\"200\"},\"body\":["
        "{\"element\":\"outline\",\"type\":\"link\",\"text\":\"Mundo Aspen\","
        "\"item\":\"show\",\"image\":\"http://cdn.example/show.jpg\"},"
        "{\"element\":\"outline\",\"type\":\"audio\",\"text\":\"Aspen 102.3 (Buenos Aires)\","
        "\"subtext\":\"Mundo Aspen\",\"item\":\"station\",\"bitrate\":\"96\","
        "\"image\":\"http://cdn.example/aspen.jpg?t=1\"},"
        "{\"element\":\"outline\",\"type\":\"audio\",\"text\":\"Aspen FM Punta del Este\","
        "\"item\":\"station\",\"image\":\"http://cdn.example/punta.png\"}]}";
    std::vector<TuneInStation> stations;
    CHECK(parse_tunein_search_json(json, stations));
    CHECK_EQ(stations.size(), size_t{2});
    CHECK_EQ(pick_tunein_logo_url(L"Aspen 102.3", stations),
             std::wstring(L"http://cdn.example/aspen.jpg?t=1"));
    CHECK_EQ(pick_tunein_logo_url(L"ASPIRE 102.3", stations), std::wstring(L""));
    CHECK(pick_tunein_logo_url(L"Aspen FM Punta del Este", stations).find(L"punta") !=
          std::wstring::npos);
    CHECK(parse_tunein_search_json("{\"head\":{},\"body\":[]}", stations));
    CHECK(stations.empty());
    CHECK(!parse_tunein_search_json("", stations));
}

} // namespace

void run_radio_search_tests()
{
    test_radio_search_path();
    test_radio_search_json();
    test_tunein_fallback();
}
