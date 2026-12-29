#pragma once

#include <string>
#include <vector>

#include "core/profile.h"
#include "core/settings.h"

struct ProfilePreview {
    std::wstring app_version;
    long long exported_at_unix = 0;
    int saved_playlists = 0;
    int playlist_entries = 0;
    int playlist_entries_remapped = 0;
    int playlist_entries_missing = 0;
    int library_roots = 0;
    int roots_remapped = 0;
    int roots_missing = 0;
    std::vector<std::wstring> missing_roots;
    int imported_files_missing = 0;
    int user_radios = 0;
    int youtube_playlists = 0;
    int youtube_entries = 0;
    int youtube_history = 0;
    int local_history = 0;
    int playback_history = 0;
    bool has_home_seed = false;
    std::wstring summary_line;
    std::wstring detail_line;
};

struct ProfileApplyResult {
    AppSettings settings; // normalized active settings after import
    int roots_applied = 0;       // existing/remapped active roots
    int roots_direct = 0;        // roots that already existed unchanged
    int roots_remapped = 0;
    int roots_missing = 0;
    std::vector<std::wstring> missing_roots; // original paths preserved in metadata
    int imported_files_applied = 0;
    int imported_files_missing = 0;
    int playlists_imported = 0;
    int playlist_entries_remapped = 0;
    int playlist_entries_missing = 0;
    int user_radios = 0;
    int youtube_playlists = 0;
    int youtube_entries = 0;
    int ignored_missing = 0; // missing roots + imported files + playlist entries
    std::wstring backup_dir;
    std::wstring meta_path;
};

KnownFolders current_known_folders();
bool profile_path_is_dir(const std::wstring& path);
bool profile_path_is_file(const std::wstring& path);

// Collects the user-visible profile from an app data directory (settings,
// playlists/*.m3u8, youtube_playlists.txt, session.dat). Caches, thumbnails,
// logs, downloads and machine/egress state are excluded.
ProfileBundle collect_profile_bundle(const AppSettings& settings,
                                     const std::wstring& app_data_dir,
                                     const std::wstring& app_version);

bool write_profile_file(const std::wstring& path, const ProfileBundle& bundle,
                        std::wstring& error);
bool read_profile_file(const std::wstring& path, ProfileBundle& out, std::wstring& error);

ProfilePreview preview_profile_bundle(const ProfileBundle& bundle, const KnownFolders& known);

// Applies a validated bundle into app_data_dir: backs up the current profile,
// writes settings/playlists/YouTube/session atomically with rollback on error,
// performs deterministic known-folder remaps, drops missing roots from active
// settings while preserving them in profile-import-meta.txt, and leaves
// playlist files with unresolved entries intact.
bool apply_profile_bundle(const ProfileBundle& bundle, const std::wstring& app_data_dir,
                          const KnownFolders& known, ProfileApplyResult& result,
                          std::wstring& error);

std::wstring format_profile_apply_summary(const ProfileApplyResult& result, int scanned_tracks,
                                          int scan_ms);
