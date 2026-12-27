#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "smart_views.h"
#include "track.h"

// One album/folder section header for an ordered track view (library folder
// view and queue/playlist sections share this rule):
//   - Key: a track with a parent folder is keyed by that folder's canonical
//     path key, so folder-mates stay together even when their tags differ.
//     A track with no parent folder falls back to the folded effective artist
//     and effective album keys.
//   - Label: "Artist - Album" when both effective fields are non-blank, else
//     the effective album, else the folder leaf name, else "Unknown album".
// Effective artist/album come from smart_effective_fields(): tags first, then
// album_artist/artist fallbacks, then folder structure (grandparent = artist,
// parent = album, trailing disc segment ignored) when options.roots is set and
// options.folder_fallback is true.
struct TrackSection {
    std::wstring key;
    std::wstring label;
};

// Per-track section key/label. Callers group adjacent rows by comparing key.
TrackSection track_section_for_track(const Track& track,
                                     const SmartViewOptions& options = {});

// Consecutive run grouping: one span per section run, starting where the
// section key changes compared with the previous track.
struct TrackSectionSpan {
    size_t row_start = 0;
    std::wstring key;
    std::wstring label;
};

std::vector<TrackSectionSpan> build_track_sections(const std::vector<Track>& tracks,
                                                   const SmartViewOptions& options = {});

// Queue group header rule (queue panel and Player queue only; the library
// folder sections above keep their folder/leaf labels): a header shows
// only for a local file track with a real, non-blank album tag. YouTube
// tracks (album is a synthetic playlist title), radio stations (stream
// paths) and untagged local tracks never show one -- and never an
// "Unknown album" fallback. Label is "Artist - Album" when an effective
// artist (artist tag, else album_artist) is present, else the album.
struct QueueGroup {
    bool show = false;
    std::wstring key;   // folded artist + album; empty when not shown
    std::wstring label; // empty when not shown
};

QueueGroup queue_group_for_track(const Track& track);
