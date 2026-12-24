#pragma once

#include <cstdint>
#include <string>

// One audio file in the library. Path is the identity (absolute, UTF-16).
struct Track {
    std::wstring path;
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring album_artist;
    std::wstring genre;
    std::wstring format_ext; // lower-case extension without dot, e.g. L"flac"

    uint32_t track_no = 0;
    uint32_t year = 0;
    uint32_t sample_rate = 0;
    uint32_t channels = 0;
    uint32_t bitrate_kbps = 0;
    uint32_t bits_per_sample = 0;

    double duration_sec = 0.0;
    double replaygain_track_gain_db = 0.0;
    double replaygain_album_gain_db = 0.0;
    bool has_replaygain_track = false;
    bool has_replaygain_album = false;
    uint64_t file_size = 0;
    int64_t mtime_unix = 0;
    int64_t root_id = -1; // watched library root id, -1 = none
};

// Fallbacks used by the UI when tags are missing.
std::wstring track_display_title(const Track& track);
std::wstring track_display_artist(const Track& track);
std::wstring track_display_album(const Track& track);
