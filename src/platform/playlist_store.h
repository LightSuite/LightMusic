#pragma once

#include <string>
#include <vector>

#include "core/track.h"

// A named, persistent playlist saved as %APPDATA%\LightMusic\playlists\<name>.m3u8.
struct SavedPlaylist {
    std::wstring name; // exact display name (Unicode-safe, stored as a #PLAYLIST: comment)
    std::vector<Track> tracks;
};

// --- Pure naming helpers (deterministic, no I/O) ---

// Trims whitespace, flattens control characters, caps at 80 UTF-16 units
// (never splitting a surrogate pair) and falls back to "Playlist" when empty.
std::wstring normalize_playlist_name(const std::wstring& name);

// Safe Windows file stem: invalid <>:"/\|?* and control characters become
// '_', leading/trailing spaces and dots are trimmed, reserved device names get
// a trailing '_', length is limited to 80 characters, never empty.
std::wstring sanitize_playlist_filename(const std::wstring& name);

// Returns desired (normalized) when free, otherwise "Name (2)", "Name (3)"...
// Comparisons are case-insensitive.
std::wstring make_unique_playlist_name(const std::vector<std::wstring>& existing_names,
                                       const std::wstring& desired);

// Reads the "#PLAYLIST:<name>" comment from UTF-8 M3U8 bytes, falling back to
// the supplied file stem when the line is missing or empty.
std::wstring read_playlist_display_name(const std::string& utf8_m3u8,
                                        const std::wstring& fallback);

// --- Storage (default directory: %APPDATA%\LightMusic\playlists) ---

std::vector<SavedPlaylist> load_all_playlists();
bool save_playlist(const std::wstring& name, const std::vector<Track>& tracks);
bool delete_playlist(const std::wstring& name);
bool rename_playlist(const std::wstring& old_name, const std::wstring& new_name,
                     const std::vector<Track>& tracks);
// Existing .m3u8 file backing a playlist display name; empty when absent.
std::wstring playlist_file_path(const std::wstring& name);

bool export_playlist_m3u8(const std::wstring& target_path, const std::vector<Track>& tracks);
// Resolves relative entries against the source file's folder, matches paths
// case-insensitively against existing_tracks, inspects unresolved but existing
// supported audio files, skips everything else. Name = desired_name (or source
// stem) made unique among the playlists in the default directory.
bool import_playlist_m3u8(const std::wstring& source_path,
                          const std::vector<Track>& existing_tracks,
                          const std::wstring& desired_name, SavedPlaylist& out);

// --- Directory-scoped variants (used by the default API and tests) ---

std::vector<SavedPlaylist> load_all_playlists_from(const std::wstring& dir);
bool save_playlist_to(const std::wstring& dir, const std::wstring& name,
                      const std::vector<Track>& tracks);
bool delete_playlist_from(const std::wstring& dir, const std::wstring& name);
bool rename_playlist_in(const std::wstring& dir, const std::wstring& old_name,
                        const std::wstring& new_name, const std::vector<Track>& tracks);
std::wstring playlist_file_path_in(const std::wstring& dir, const std::wstring& name);
bool import_playlist_m3u8_from(const std::wstring& dir, const std::wstring& source_path,
                               const std::vector<Track>& existing_tracks,
                               const std::wstring& desired_name, SavedPlaylist& out);
