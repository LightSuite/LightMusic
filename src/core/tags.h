#pragma once

#include <string>

#include "track.h"

// Reads fast header metadata for one audio file (no full decode). Fills path,
// format_ext, file_size, mtime_unix, root_id, tags, duration and audio format
// info; falls back title to the file stem when no title tag exists.
// Missing fields stay empty/zero. Returns false only when the file cannot be
// read/stat'ed. Never throws.
bool inspect_audio_file(const std::wstring& path, int64_t root_id, Track& out);
