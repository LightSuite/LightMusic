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
    std::wstring favicon;  // station logo URL (http/https), empty when none
    std::wstring homepage; // station website URL (http/https), empty when none
    int bitrate_kbps = 0;
    int votes = 0;
};

// Synthetic artwork-cache key for a radio logo: "radioart:<favicon-url>".
// Empty when the URL is missing or not http(s).
inline constexpr const wchar_t* kRadioArtworkPrefix = L"radioart:";
inline constexpr const wchar_t* kRadioStationArtworkPrefix = L"radiolook:";
std::wstring radio_logo_artwork_path(const std::wstring& favicon_url);
bool is_radio_artwork_path(const std::wstring& path);
std::wstring radio_logo_url_from_artwork_path(const std::wstring& path);

// Station-scoped artwork key: "radiolook:<name>|<stream>|<homepage>|<favicon>"
// (each field percent-encoded) so the worker can resolve a fallback logo even
// when the primary favicon URL is missing or fails to download.
struct RadioArtworkRequest {
    std::wstring name;
    std::wstring stream_url;
    std::wstring homepage;
    std::wstring favicon_url;
};
std::wstring radio_station_artwork_path(const std::wstring& name,
                                        const std::wstring& stream_url,
                                        const std::wstring& homepage,
                                        const std::wstring& favicon_url);
bool parse_radio_station_artwork_path(const std::wstring& path, RadioArtworkRequest& out);

// TuneIn OPML search fallback (station-only filter). Returns station items
// with their image/logo URLs; used only for logo resolution, not playback.
struct TuneInStation {
    std::wstring name;
    std::wstring image_url;
};
std::wstring tunein_search_api_path(const std::wstring& query);
bool parse_tunein_search_json(const std::string& utf8, std::vector<TuneInStation>& out);
std::wstring pick_tunein_logo_url(const std::wstring& station_name,
                                  const std::vector<TuneInStation>& stations);

// Request path + query for the Radio Browser API (host is prepended by the
// platform HTTP client). Uses the playlist-name search with broken stations
// hidden, ordered by votes.
std::wstring radio_search_api_path(const std::wstring& query, int limit = 25, int offset = 0);

// Parses the Radio Browser /json/stations/search array response, keeping only
// playable, checked MP3/AAC stations (no HLS, no OGG/Opus/FLAC/WMA).
bool parse_radio_search_json(const std::string& utf8, std::vector<RadioStationResult>& out);
