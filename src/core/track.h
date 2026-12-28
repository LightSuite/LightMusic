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
    // Cue-sheet virtual track segment inside the physical file at `path`
    // (path carries a "#cueNN" fragment suffix). Negative start = not a
    // cue segment. Runtime-only: the library cache stores physical tracks
    // and cue expansion is re-derived on every scan.
    double cue_start_sec = -1.0;
    double cue_end_sec = -1.0; // -1 = to end of file / unknown
    double replaygain_track_gain_db = 0.0;
    double replaygain_album_gain_db = 0.0;
    bool has_replaygain_track = false;
    bool has_replaygain_album = false;
    uint64_t file_size = 0;
    int64_t mtime_unix = 0;
    int64_t root_id = -1; // watched library root id, -1 = none
    // Runtime-only remote artwork URL (radio station logos/favicons) and the
    // station website used as a logo fallback. Local covers still come from
    // the file or its folder; never serialized.
    std::wstring artwork_url;
    std::wstring radio_homepage;
};

// Cue virtual tracks append "#cueNN" to the real file path so every
// path-keyed system (queue, likes, caches) sees a unique identity while
// the physical file stays recoverable by stripping the fragment.
inline bool is_cue_track_path(const std::wstring& path)
{
    const size_t hash = path.rfind(L"#cue");
    if (hash == std::wstring::npos || hash + 4 >= path.size())
        return false;
    for (size_t i = hash + 4; i < path.size(); ++i) {
        if (path[i] < L'0' || path[i] > L'9')
            return false;
    }
    return true;
}

inline std::wstring cue_real_path(const std::wstring& path)
{
    return is_cue_track_path(path) ? path.substr(0, path.rfind(L"#cue")) : path;
}

// Canonical fallback labels for missing artist/album tags.
inline constexpr const wchar_t* kUnknownArtist = L"Unknown Artist";
inline constexpr const wchar_t* kUnknownAlbum = L"Unknown Album";

// Canonical display values: blank or whitespace-only tags fall back to the
// filename stem (title) or unknown labels, so UI never needs its own fallback.
std::wstring track_display_title(const Track& track);
std::wstring track_display_artist(const Track& track);
std::wstring track_display_album(const Track& track);
std::wstring track_path_stem(const std::wstring& path);

// Queue / now-playing display values (queue rows, Player queue, transport,
// tray panel). Unlike the canonical labels above, missing tags stay empty
// there: an untagged local or YouTube track has no subtitle (the caller
// vertically centers the title), and no album is ever invented. Radio
// stations (http/https paths) use the stream format as the subtitle, or
// "Radio" when the format is unknown, and "LIVE" as the duration text.
bool track_path_is_stream(const std::wstring& path);      // http/https/youtube:
bool track_path_is_radio(const std::wstring& path);       // http/https only
std::wstring track_queue_subtitle(const Track& track);    // artist, else "" (empty)
std::wstring track_queue_album(const Track& track);       // raw album tag, else ""
std::wstring track_queue_duration_text(const Track& track); // "LIVE" for radio
