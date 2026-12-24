#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "track.h"

// One row in the optional Explorer (folder) view: either an immediate child
// folder or an audio file directly inside the currently browsed folder.
struct ExplorerEntry {
    bool is_folder = false;
    std::wstring name;       // folder name or file name (display)
    std::wstring full_path;  // full Windows path
    uint32_t track_index = 0; // index into the library tracks when !is_folder
};

// Canonical path helpers shared by library, explorer, grouping and UI:
// separators '\' and '/' are equivalent, trailing separators are ignored
// (drive/UNC roots stay intact), and case folding is locale-independent.

// Trims trailing separators while keeping roots such as "F:\" intact.
std::wstring path_trimmed_dir(const std::wstring& path);

// Last path component of the trimmed path ("F:\A\B\" -> "B"); returns the
// trimmed path itself for drive/UNC roots and empty input for empty input.
std::wstring path_display_name(const std::wstring& path);

// Folded comparison key: trimmed, normalized separators ('/' -> '\') and
// case-folded. Use for equality/sort of full paths.
std::wstring path_fold_key(const std::wstring& path);

// Case- and separator-insensitive equality of two full paths.
bool path_equals(const std::wstring& a, const std::wstring& b);

// Case-insensitive Windows path prefix check with separator boundary.
bool path_is_within_folder(const std::wstring& path, const std::wstring& folder_path);

// Lists immediate subfolders (folders first) and audio files of folder_path
// from the library index. Paths keep their real casing; folders are ordered
// case-insensitively by name, then files by name. Deterministic.
std::vector<ExplorerEntry> list_folder_entries(const std::vector<Track>& tracks,
                                               const std::wstring& folder_path);

// Path segments of folder_path relative to root_path:
// ("F:\\SoulseekQt", "F:\\SoulseekQt\\Korn\\Issues") -> {"Korn", "Issues"}.
// Returns empty when folder_path equals root_path or is not under root_path.
std::vector<std::wstring> relative_path_segments(const std::wstring& root_path,
                                                 const std::wstring& folder_path);

// Parent folder path; returns empty when folder_path is already a filesystem
// root (e.g. "F:\\").
std::wstring parent_folder_path(const std::wstring& folder_path);
