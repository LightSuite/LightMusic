#pragma once

#include <string>
#include <vector>

// One station returned by the Radio Browser directory search.
struct RadioStationResult {
    std::wstring name;
    std::wstring url;
    std::wstring tags;
    std::wstring country;
    std::wstring language;
    std::wstring codec; // mp3, aac, aacp
    std::wstring stationuuid;
    int bitrate_kbps = 0;
    int votes = 0;
};

// Request path + query for the Radio Browser API (host is prepended by the
// platform HTTP client). Uses the playlist-name search with broken stations
// hidden, ordered by votes.
std::wstring radio_search_api_path(const std::wstring& query, int limit = 25, int offset = 0);

// Parses the Radio Browser /json/stations/search array response, keeping only
// playable, checked MP3/AAC stations (no HLS, no OGG/Opus/FLAC/WMA).
bool parse_radio_search_json(const std::string& utf8, std::vector<RadioStationResult>& out);
