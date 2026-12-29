#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Self-contained LightMusic user profile bundle (`.lmprofile`).
// Line-oriented UTF-8 text with base64 payloads: readable header (schema,
// app version, export timestamp), robust for arbitrary playlist/session
// bytes, and dependency-free to read/write with the C++ standard library.
struct ProfilePlaylistFile {
    std::wstring name; // display/file name without path separators
    std::string bytes; // raw M3U8 bytes (may contain remapped local paths)
};

struct ProfileBundle {
    int schema = 1;
    std::wstring app_version;
    long long exported_at_unix = 0;
    std::wstring settings_ini; // UTF-16 INI text from settings_to_ini
    std::vector<ProfilePlaylistFile> playlists;
    std::string youtube_playlists; // raw youtube_playlists.txt bytes
    std::string session;           // raw session.dat bytes
};

// Staged Options import returned when the Options window closes.
struct ProfileImportRequest {
    bool has_staged = false;
    ProfileBundle bundle;
    std::wstring source_path;
};

// Stable close state machine for staged import: any normal close while a
// pending bundle exists applies it; an explicit Discard (or invalid bundle)
// closes without applying.
inline bool resolve_staged_import_on_close(bool pending, const ProfileBundle& bundle,
                                           const std::wstring& source_path, bool discarded,
                                           ProfileImportRequest& out)
{
    out = ProfileImportRequest{};
    if (!pending || discarded || bundle.settings_ini.empty())
        return false;
    out.has_staged = true;
    out.bundle = bundle;
    out.source_path = source_path;
    return true;
}

// Current machine's standard known folders used for deterministic remapping.
struct KnownFolders {
    std::wstring user_profile;
    std::wstring music;
    std::wstring desktop;
    std::wstring documents;
    std::wstring downloads;
    std::wstring pictures;
    std::wstring videos;
};

int profile_schema_version();
std::string base64_encode(const std::string& bytes);
bool base64_decode(const std::string& text, std::string& out);

std::string serialize_profile(const ProfileBundle& bundle);
bool parse_profile(const std::string& bytes, ProfileBundle& out, std::wstring& error);

// Deterministic standard remap only: maps an old user's known folders
// (Music/Desktop/Documents/Downloads/Pictures/Videos under
// `<drive>:\Users\<old>\` or `<drive>:\Users\<old>\OneDrive\`) to this
// machine's current known folders. Never searches drives or guesses custom
// directories. Returns true and fills out_path when a remap candidate exists.
bool remap_known_folder_path(const std::wstring& path, const KnownFolders& current,
                             std::wstring& out_path);

// Rewrites only existing, deterministically remapped absolute path lines in an
// M3U8 payload; all metadata and unresolved/missing entries stay untouched.
ProfilePlaylistFile rewrite_playlist_paths(
    const ProfilePlaylistFile& input, const KnownFolders& current,
    const std::function<bool(const std::wstring&)>& file_exists, int& remapped_entries);

// Counts non-comment local path entries that do not exist on this machine
// (after any rewrite already applied), without modifying the playlist.
int count_missing_playlist_entries(const ProfilePlaylistFile& playlist,
                                   const std::function<bool(const std::wstring&)>& file_exists);
