#pragma once

#include <string>
#include <vector>

#include "track.h"

// One playable entry parsed from an M3U/M3U8 file.
struct M3uEntry {
    std::wstring path;         // absolute Windows path (relative entries resolved against base_dir)
    double duration_sec = -1;  // from #EXTINF, -1 when unknown
    std::wstring title;        // display title from #EXTINF (e.g. "Artist - Title"), empty when missing
};

// Serializes tracks as UTF-8 extended M3U8 (#EXTM3U + #EXTINF lines) with
// CRLF line endings. Newlines inside metadata are flattened to spaces.
std::string format_m3u8(const std::vector<Track>& tracks);

// Parses UTF-8 M3U/M3U8 text (optional BOM, CRLF or LF). Comments and blank
// lines are ignored except #EXTINF (duration + display title). Relative paths
// resolve against base_dir, forward slashes are accepted, and file:/// URLs
// are decoded. Non-audio or malformed entries are skipped. Never throws.
// Returns false only when the input exceeds safe caps; out_entries is cleared
// at the start either way.
bool parse_m3u8(const std::string& text, const std::wstring& base_dir,
                std::vector<M3uEntry>& out_entries);
