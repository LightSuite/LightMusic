#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "track.h"

// One audio file section of a cue sheet with its indexed tracks.
struct CueFileEntry {
    std::wstring file_name; // as written in the FILE line (may be relative)
    struct CueTrack {
        int number = 0;
        std::wstring title;
        std::wstring performer;
        double start_sec = 0.0;
        bool has_index = false;
    };
    std::vector<CueTrack> tracks;
};

struct CueSheet {
    std::wstring album_title;
    std::wstring album_performer;
    std::vector<CueFileEntry> files;
};

// Parses cue sheet bytes (UTF-8 with/without BOM, else Windows-1252).
// Returns false when no FILE/TRACK structure is found.
bool parse_cue_sheet(const std::vector<uint8_t>& bytes, CueSheet& out);

// Cue import modes (settings.cue_import_mode).
inline constexpr int kCueModeIgnore = 0;
inline constexpr int kCueModeReplace = 1; // virtuals replace covered files (default)
inline constexpr int kCueModeAdd = 2;     // virtuals added alongside physical files

// Expands physical library tracks with cue virtual segments.
// `cue_dirs` are the directories whose .cue files were parsed, given as
// (cue file path, parsed sheet) pairs in scan order. Physical tracks
// covered by a cue that yields at least one virtual segment are dropped
// in Replace mode; in Add mode the virtuals follow their physical track.
// Virtuals take the covered file's slot in the output order.
std::vector<Track> expand_cue_tracks(
    const std::vector<Track>& physical,
    const std::vector<std::pair<std::wstring, CueSheet>>& cue_sheets, int mode);
