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
        "\"nested\":{\"a\":[1,2,null,\"x\\\"y\"]}},"
        "{\"name\":\"Caf\\u00e9 AAC\",\"url\":\"https://stream.example/cafe\","
        "\"url_resolved\":\"\",\"tags\":\"\",\"country\":\"France\",\"language\":\"french\","
        "\"codec\":\"AAC+\",\"bitrate\":128,\"hls\":0,\"lastcheckok\":1,\"votes\":5,"
        "\"stationuuid\":\"uuid-2\"},"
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
    CHECK_EQ(results[1].name, std::wstring(L"Caf\u00E9 AAC"));
    CHECK_EQ(results[1].url, std::wstring(L"https://stream.example/cafe"));
    CHECK_EQ(results[1].codec, std::wstring(L"aacp"));
    CHECK_EQ(results[2].name, std::wstring(L"No codec"));
    CHECK_EQ(results[2].codec, std::wstring(L"mp3"));

    CHECK(!parse_radio_search_json("", results));
    CHECK(results.empty());
    CHECK(!parse_radio_search_json("{\"not\":\"array\"}", results));
    CHECK(parse_radio_search_json("[]", results));
    CHECK(results.empty());
}

} // namespace

void run_radio_search_tests()
{
    test_radio_search_path();
    test_radio_search_json();
}
