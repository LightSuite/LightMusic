#include "platform/profile_store.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
#include <cwchar>
#include <map>
#include <set>
#include <utility>

#include "core/explorer.h"
#include "core/format.h"
#include "core/scan.h"
#include "core/utf8.h"
#include "core/youtube.h"
#include "platform/platform_internal.h"
#include "platform/playlist_store.h"
#include "platform/util.h"

namespace {

std::wstring lower_key(const std::wstring& value)
{
    return path_fold_key(value);
}

bool ensure_dir_tree(const std::wstring& dir)
{
    if (dir.empty())
        return false;
    if (profile_path_is_dir(dir))
        return true;
    return ensure_dir(dir);
}

std::wstring known_folder_path(REFKNOWNFOLDERID id)
{
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p) {
        std::wstring out = p;
        CoTaskMemFree(p);
        return out;
    }
    return std::wstring();
}

std::wstring file_name_no_ext(const std::wstring& path)
{
    std::wstring name = file_name_of(path);
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0)
        name.resize(dot);
    return name;
}

std::vector<std::wstring> list_m3u8(const std::wstring& dir)
{
    std::vector<std::wstring> out;
    if (dir.empty())
        return out;
    WIN32_FIND_DATAW data{};
    const std::wstring pattern = join_path(dir, L"*.m3u8");
    HANDLE h = FindFirstFileW(pattern.c_str(), &data);
    if (h == INVALID_HANDLE_VALUE)
        return out;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        out.push_back(data.cFileName);
    } while (FindNextFileW(h, &data));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return lower_key(a) < lower_key(b);
    });
    return out;
}

struct FileSnapshot {
    bool existed = false;
    std::string bytes;
};

struct Transaction {
    std::vector<std::pair<std::wstring, FileSnapshot>> files;

    void snapshot(const std::wstring& path)
    {
        for (const auto& item : files) {
            if (lower_key(item.first) == lower_key(path))
                return;
        }
        FileSnapshot snap;
        snap.existed = profile_path_is_file(path);
        if (snap.existed)
            lm_read_file_bytes(path, snap.bytes);
        files.emplace_back(path, std::move(snap));
    }

    bool write_atomic(const std::wstring& path, const std::string& bytes)
    {
        snapshot(path);
        const std::wstring parent = parent_dir_of(path);
        if (!parent.empty())
            ensure_dir(parent);
        return lm_write_file_atomic(path, bytes);
    }

    bool erase_file(const std::wstring& path)
    {
        snapshot(path);
        if (!profile_path_is_file(path))
            return true;
        return DeleteFileW(lm_extend_path(path).c_str()) != 0;
    }

    void rollback()
    {
        for (auto it = files.rbegin(); it != files.rend(); ++it) {
            if (it->second.existed) {
                const std::wstring parent = parent_dir_of(it->first);
                if (!parent.empty())
                    ensure_dir(parent);
                lm_write_file_atomic(it->first, it->second.bytes);
            } else {
                DeleteFileW(lm_extend_path(it->first).c_str());
            }
        }
    }
};

std::wstring timestamp_for_path()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[32];
    swprintf(buf, 32, L"%04d%02d%02d-%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond);
    return buf;
}

std::wstring timestamp_text()
{
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[40];
    swprintf(buf, 40, L"%04d-%02d-%02d %02d:%02d:%02d", st.wYear, st.wMonth, st.wDay, st.wHour,
             st.wMinute, st.wSecond);
    return buf;
}

void normalize_imported_settings(AppSettings& s)
{
    s.volume = std::clamp(s.volume, 0, 100);
    s.repeat_mode = std::clamp(s.repeat_mode, 0, 2);
    s.sort_column = std::clamp(s.sort_column, kSortColumnMin, kSortColumnMax);
    s.zoom_percent = std::clamp(s.zoom_percent, kZoomMinPercent, kZoomMaxPercent);
    s.cue_import_mode = std::clamp(s.cue_import_mode, 0, 2);
    s.theme_mode = std::clamp(s.theme_mode, 0, 2);
    s.fade_seconds = std::clamp(s.fade_seconds, 0, 30);
    s.window_w = s.window_w > 0 ? s.window_w : kWindowDefaultWidth;
    s.window_h = s.window_h > 0 ? s.window_h : kWindowDefaultHeight;
    s.sidebar_width = std::clamp(s.sidebar_width, kSidebarWidthMin, kSidebarWidthMax);
    s.playlist_sidebar_width =
        std::clamp(s.playlist_sidebar_width, kPlaylistWidthMin, kPlaylistWidthMax);
    s.visible_columns &= kVisibleColumnsAllowed;
    if (s.visible_columns == 0)
        s.visible_columns = kVisibleColumnsDefault;
    s.youtube_visible_columns &= kYouTubeColumnsAllowed;
    if (s.youtube_visible_columns == 0)
        s.youtube_visible_columns = kYouTubeColumnsDefault;
    s.youtube_search_visible_columns &= kYouTubeSearchColumnsAllowed;
    if (s.youtube_search_visible_columns == 0)
        s.youtube_search_visible_columns = kYouTubeSearchColumnsDefault;
    s.youtube_song_search_visible_columns &= kYouTubeSongSearchColumnsAllowed;
    if (s.youtube_song_search_visible_columns == 0)
        s.youtube_song_search_visible_columns = kYouTubeSongSearchColumnsDefault;
    s.radio_visible_columns &= kRadioColumnsAllowed;
    if (s.radio_visible_columns == 0)
        s.radio_visible_columns = kRadioColumnsDefault;
    // Route cooldowns are machine/network state, never part of a portable profile.
    s.youtube_egress_state.clear();
}

bool resolve_existing_local_path(const std::wstring& raw, const KnownFolders& known, bool want_dir,
                                 std::wstring& out_active, bool& remapped)
{
    out_active.clear();
    remapped = false;
    if (raw.empty())
        return false;
    const std::wstring extended = lm_extend_path(raw);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(extended.c_str(), GetFileExInfoStandard, &data)) {
        const bool is_dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (is_dir == want_dir) {
            out_active = raw;
            return true;
        }
    }
    std::wstring candidate;
    if (!remap_known_folder_path(raw, known, candidate))
        return false;
    WIN32_FILE_ATTRIBUTE_DATA cand{};
    const std::wstring cand_ext = lm_extend_path(candidate);
    if (GetFileAttributesExW(cand_ext.c_str(), GetFileExInfoStandard, &cand)) {
        const bool is_dir = (cand.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (is_dir == want_dir) {
            out_active = candidate;
            remapped = true;
            return true;
        }
    }
    return false;
}

int parse_playlist_entry_count(const std::string& bytes)
{
    int count = 0;
    size_t pos = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF)
        pos = 3;
    while (pos < bytes.size()) {
        const size_t nl = bytes.find('\n', pos);
        const size_t end = nl == std::string::npos ? bytes.size() : nl;
        std::string line = bytes.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        pos = nl == std::string::npos ? bytes.size() : nl + 1;
        const size_t start = line.find_first_not_of(" \t");
        if (start != std::string::npos && line[start] != '#')
            ++count;
    }
    return count;
}

} // namespace

KnownFolders current_known_folders()
{
    KnownFolders kf;
    kf.user_profile = known_folder_path(FOLDERID_Profile);
    if (kf.user_profile.empty()) {
        wchar_t buf[MAX_PATH] = {};
        if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH) > 0)
            kf.user_profile = buf;
    }
    kf.music = known_folder_path(FOLDERID_Music);
    kf.desktop = known_folder_path(FOLDERID_Desktop);
    kf.documents = known_folder_path(FOLDERID_Documents);
    kf.downloads = known_folder_path(FOLDERID_Downloads);
    kf.pictures = known_folder_path(FOLDERID_Pictures);
    kf.videos = known_folder_path(FOLDERID_Videos);
    auto fallback = [&](std::wstring& slot, const wchar_t* leaf) {
        if (slot.empty() && !kf.user_profile.empty())
            slot = join_path(kf.user_profile, leaf);
    };
    fallback(kf.music, L"Music");
    fallback(kf.desktop, L"Desktop");
    fallback(kf.documents, L"Documents");
    fallback(kf.downloads, L"Downloads");
    fallback(kf.pictures, L"Pictures");
    fallback(kf.videos, L"Videos");
    return kf;
}

bool profile_path_is_dir(const std::wstring& path)
{
    if (path.empty())
        return false;
    const WIN32_FILE_ATTRIBUTE_DATA data = [&]() {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        GetFileAttributesExW(lm_extend_path(path).c_str(), GetFileExInfoStandard, &d);
        return d;
    }();
    return data.dwFileAttributes != INVALID_FILE_ATTRIBUTES &&
           data.dwFileAttributes != 0 && (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool profile_path_is_file(const std::wstring& path)
{
    if (path.empty())
        return false;
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(lm_extend_path(path).c_str(), GetFileExInfoStandard, &data))
        return false;
    return (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

ProfileBundle collect_profile_bundle(const AppSettings& settings,
                                     const std::wstring& app_data_dir,
                                     const std::wstring& app_version)
{
    ProfileBundle bundle;
    bundle.app_version = app_version;
    bundle.exported_at_unix = unix_now();
    AppSettings exported = settings;
    // Portable settings: no network route cooldowns or off-screen window coords.
    exported.youtube_egress_state.clear();
    exported.window_x = -32000;
    exported.window_y = -32000;
    bundle.settings_ini = settings_to_ini(exported);
    const std::wstring playlists_dir = join_path(app_data_dir, L"playlists");
    for (const std::wstring& file_name : list_m3u8(playlists_dir)) {
        std::string bytes;
        if (!lm_read_file_bytes(join_path(playlists_dir, file_name), bytes))
            continue;
        ProfilePlaylistFile playlist;
        playlist.name = file_name_no_ext(file_name);
        playlist.bytes = std::move(bytes);
        bundle.playlists.push_back(std::move(playlist));
    }
    lm_read_file_bytes(join_path(app_data_dir, L"youtube_playlists.txt"),
                       bundle.youtube_playlists);
    lm_read_file_bytes(join_path(app_data_dir, L"session.dat"), bundle.session);
    return bundle;
}

bool write_profile_file(const std::wstring& path, const ProfileBundle& bundle,
                        std::wstring& error)
{
    error.clear();
    if (path.empty()) {
        error = L"No destination path selected.";
        return false;
    }
    const std::string data = serialize_profile(bundle);
    if (data.size() > 64ull * 1024ull * 1024ull) {
        error = L"The profile is too large to export.";
        return false;
    }
    if (!lm_write_file_atomic(path, data)) {
        error = L"Could not write the profile file. Check the folder permissions.";
        return false;
    }
    return true;
}

bool read_profile_file(const std::wstring& path, ProfileBundle& out, std::wstring& error)
{
    error.clear();
    if (path.empty()) {
        error = L"No profile file selected.";
        return false;
    }
    std::string bytes;
    if (!lm_read_file_bytes(path, bytes)) {
        error = L"Could not read the selected profile file.";
        return false;
    }
    return parse_profile(bytes, out, error);
}

ProfilePreview preview_profile_bundle(const ProfileBundle& bundle, const KnownFolders& known)
{
    ProfilePreview preview;
    preview.app_version = bundle.app_version;
    preview.exported_at_unix = bundle.exported_at_unix;
    const AppSettings s = settings_from_ini(bundle.settings_ini);
    preview.library_roots = static_cast<int>(s.library_roots.size());
    for (const std::wstring& root : s.library_roots) {
        std::wstring active;
        bool remapped = false;
        if (resolve_existing_local_path(root, known, true, active, remapped)) {
            if (remapped)
                ++preview.roots_remapped;
        } else {
            ++preview.roots_missing;
            if (preview.missing_roots.size() < 8)
                preview.missing_roots.push_back(root);
        }
    }
    for (const std::wstring& file : s.imported_files) {
        std::wstring active;
        bool remapped = false;
        if (!resolve_existing_local_path(file, known, false, active, remapped))
            ++preview.imported_files_missing;
    }
    auto exists = [](const std::wstring& path) { return profile_path_is_file(path); };
    preview.saved_playlists = static_cast<int>(bundle.playlists.size());
    for (const ProfilePlaylistFile& playlist : bundle.playlists) {
        preview.playlist_entries += parse_playlist_entry_count(playlist.bytes);
        int remapped = 0;
        ProfilePlaylistFile rewritten = rewrite_playlist_paths(playlist, known, exists, remapped);
        preview.playlist_entries_remapped += remapped;
        preview.playlist_entries_missing += count_missing_playlist_entries(rewritten, exists);
    }
    preview.user_radios = static_cast<int>(s.user_radios.size());
    if (!bundle.youtube_playlists.empty()) {
        std::vector<YouTubePlaylist> playlists;
        if (parse_youtube_playlists(bundle.youtube_playlists, playlists)) {
            preview.youtube_playlists = static_cast<int>(playlists.size());
            for (const YouTubePlaylist& playlist : playlists)
                preview.youtube_entries += static_cast<int>(playlist.entries.size());
        }
    }
    preview.youtube_history = static_cast<int>(s.youtube_listen_history.size());
    preview.local_history = static_cast<int>(s.local_listen_history.size());
    preview.playback_history = static_cast<int>(s.playback_history.size());
    preview.has_home_seed = !s.youtube_home_seed.empty();

    wchar_t line[512];
    swprintf(line, 512, L"v%ls · %d plists · %d roots · %d radio · %d YT (%d items)",
             bundle.app_version.c_str(), preview.saved_playlists, preview.library_roots,
             preview.user_radios, preview.youtube_playlists, preview.youtube_entries);
    preview.summary_line = line;
    const int ignored = preview.roots_missing + preview.imported_files_missing +
                        preview.playlist_entries_missing;
    const int remapped = preview.roots_remapped + preview.playlist_entries_remapped;
    if (ignored > 0) {
        swprintf(line, 512, L"Close applies · Discard cancels · %d missing, %d remapped",
                 ignored, remapped);
        preview.detail_line = line;
    } else if (remapped > 0) {
        swprintf(line, 512, L"Close applies · Discard cancels · %d remapped", remapped);
        preview.detail_line = line;
    } else {
        preview.detail_line =
            L"History & seeds included · Close applies · Discard cancels";
    }
    return preview;
}

bool apply_profile_bundle(const ProfileBundle& bundle, const std::wstring& app_data_dir,
                          const KnownFolders& known, ProfileApplyResult& result,
                          std::wstring& error)
{
    error.clear();
    result = ProfileApplyResult{};
    if (app_data_dir.empty()) {
        error = L"LightMusic data folder is unavailable.";
        return false;
    }
    if (!ensure_dir_tree(app_data_dir)) {
        error = L"Could not access the LightMusic data folder.";
        return false;
    }
    if (bundle.settings_ini.empty()) {
        error = L"The profile has no settings to apply.";
        return false;
    }
    AppSettings s = settings_from_ini(bundle.settings_ini);
    normalize_imported_settings(s);
    // Validate YouTube section before touching any file.
    std::vector<YouTubePlaylist> yt_playlists;
    if (!bundle.youtube_playlists.empty() &&
        !parse_youtube_playlists(bundle.youtube_playlists, yt_playlists)) {
        error = L"The profile's YouTube data is corrupt.";
        return false;
    }
    result.youtube_playlists = static_cast<int>(yt_playlists.size());
    for (const YouTubePlaylist& playlist : yt_playlists)
        result.youtube_entries += static_cast<int>(playlist.entries.size());

    // Resolve active library paths deterministically; preserve unresolved roots
    // in metadata and do not keep them as active scan roots.
    std::vector<std::wstring> active_roots;
    std::set<std::wstring> root_keys;
    for (const std::wstring& raw : s.library_roots) {
        std::wstring active;
        bool remapped = false;
        if (!resolve_existing_local_path(raw, known, true, active, remapped)) {
            ++result.roots_missing;
            if (result.missing_roots.size() < 64)
                result.missing_roots.push_back(raw);
            continue;
        }
        if (!root_keys.insert(lower_key(active)).second)
            continue;
        active_roots.push_back(active);
        ++result.roots_applied;
        if (remapped)
            ++result.roots_remapped;
        else
            ++result.roots_direct;
    }
    std::vector<std::wstring> active_imported;
    std::set<std::wstring> imported_keys;
    for (const std::wstring& raw : s.imported_files) {
        std::wstring active;
        bool remapped = false;
        if (!resolve_existing_local_path(raw, known, false, active, remapped) ||
            !is_supported_audio_ext(extension_of(active))) {
            ++result.imported_files_missing;
            continue;
        }
        if (!imported_keys.insert(lower_key(active)).second)
            continue;
        active_imported.push_back(active);
        ++result.imported_files_applied;
    }
    s.library_roots = std::move(active_roots);
    s.imported_files = std::move(active_imported);
    s.youtube_egress_state.clear();
    result.user_radios = static_cast<int>(s.user_radios.size());

    // Prepare remapped playlists in memory.
    const std::wstring playlists_dir = join_path(app_data_dir, L"playlists");
    auto exists = [](const std::wstring& path) { return profile_path_is_file(path); };
    std::vector<std::pair<std::wstring, std::string>> new_playlists;
    std::set<std::wstring> target_names;
    for (const ProfilePlaylistFile& playlist : bundle.playlists) {
        int remapped = 0;
        ProfilePlaylistFile rewritten = rewrite_playlist_paths(playlist, known, exists, remapped);
        result.playlist_entries_remapped += remapped;
        result.playlist_entries_missing += count_missing_playlist_entries(rewritten, exists);
        const std::wstring stem = sanitize_playlist_filename(rewritten.name);
        if (!target_names.insert(lower_key(stem)).second) {
            error = L"The profile contains duplicate playlist names.";
            return false;
        }
        new_playlists.emplace_back(join_path(playlists_dir, stem + L".m3u8"),
                                   std::move(rewritten.bytes));
        ++result.playlists_imported;
    }
    result.ignored_missing = result.roots_missing + result.imported_files_missing +
                             result.playlist_entries_missing;

    // Backup current profile on disk (best effort but required before replace).
    const std::wstring backup_root = join_path(join_path(app_data_dir, L"profile-backups"),
                                               L"backup-" + timestamp_for_path());
    std::wstring backup_dir = backup_root;
    for (int suffix = 2; profile_path_is_dir(backup_dir) && suffix < 100; ++suffix)
        backup_dir = backup_root + L"-" + std::to_wstring(suffix);
    if (!ensure_dir_tree(backup_dir)) {
        error = L"Could not create a safety backup of the current profile.";
        return false;
    }
    const std::wstring config_path = join_path(app_data_dir, L"config.ini");
    const std::wstring youtube_path = join_path(app_data_dir, L"youtube_playlists.txt");
    const std::wstring session_path = join_path(app_data_dir, L"session.dat");
    const std::wstring meta_path = join_path(app_data_dir, L"profile-import-meta.txt");
    auto backup_file = [&](const std::wstring& path, const std::wstring& name) {
        std::string bytes;
        if (profile_path_is_file(path) && lm_read_file_bytes(path, bytes)) {
            const std::wstring dest = join_path(backup_dir, name);
            ensure_dir(parent_dir_of(dest));
            lm_write_file_atomic(dest, bytes);
        }
    };
    backup_file(config_path, L"config.ini");
    backup_file(youtube_path, L"youtube_playlists.txt");
    backup_file(session_path, L"session.dat");
    backup_file(meta_path, L"profile-import-meta.txt");
    const std::vector<std::wstring> old_playlist_files = list_m3u8(playlists_dir);
    for (const std::wstring& name : old_playlist_files)
        backup_file(join_path(playlists_dir, name), join_path(L"playlists", name));
    result.backup_dir = backup_dir;

    // Prepare metadata text before the transaction.
    std::wstring meta = L"LIGHTMUSIC IMPORT METADATA\r\n";
    meta += L"source_app_version=" + bundle.app_version + L"\r\n";
    meta += L"exported_at=" + std::to_wstring(bundle.exported_at_unix) + L"\r\n";
    meta += L"applied_at=" + timestamp_text() + L"\r\n";
    meta += L"roots_applied=" + std::to_wstring(result.roots_applied) + L"\r\n";
    meta += L"roots_remapped=" + std::to_wstring(result.roots_remapped) + L"\r\n";
    meta += L"roots_missing=" + std::to_wstring(result.roots_missing) + L"\r\n";
    meta += L"imported_files_missing=" + std::to_wstring(result.imported_files_missing) +
            L"\r\n";
    meta += L"playlist_entries_remapped=" + std::to_wstring(result.playlist_entries_remapped) +
            L"\r\n";
    meta += L"playlist_entries_missing=" + std::to_wstring(result.playlist_entries_missing) +
            L"\r\n";
    for (const std::wstring& missing : result.missing_roots)
        meta += L"unresolved_root=" + missing + L"\r\n";
    const std::string meta_utf8 = wide_to_utf8(meta);
    const std::string settings_utf8 = wide_to_utf8(settings_to_ini(s));

    // Atomic multi-file write with in-memory rollback.
    Transaction tx;
    if (!ensure_dir_tree(playlists_dir)) {
        error = L"Could not access the playlists folder.";
        return false;
    }
    const std::wstring config_path_x = config_path;
    if (!tx.write_atomic(config_path_x, settings_utf8)) {
        tx.rollback();
        error = L"Could not write settings; current profile was restored.";
        return false;
    }
    bool ok = true;
    for (auto& item : new_playlists) {
        if (!tx.write_atomic(item.first, item.second)) {
            ok = false;
            break;
        }
    }
    if (ok) {
        for (const std::wstring& old_name : old_playlist_files) {
            if (target_names.count(lower_key(file_name_no_ext(old_name))) == 0) {
                if (!tx.erase_file(join_path(playlists_dir, old_name))) {
                    ok = false;
                    break;
                }
            }
        }
    }
    if (ok) {
        if (bundle.youtube_playlists.empty())
            ok = tx.erase_file(youtube_path);
        else
            ok = tx.write_atomic(youtube_path, bundle.youtube_playlists);
    }
    if (ok) {
        if (bundle.session.empty())
            ok = tx.erase_file(session_path);
        else
            ok = tx.write_atomic(session_path, bundle.session);
    }
    if (ok)
        ok = tx.write_atomic(meta_path, meta_utf8);
    if (!ok) {
        tx.rollback();
        error = L"Could not apply the profile; the previous profile was restored.";
        return false;
    }
    result.settings = std::move(s);
    result.meta_path = meta_path;
    return true;
}

std::wstring format_profile_apply_summary(const ProfileApplyResult& result, int scanned_tracks,
                                          int scan_ms)
{
    wchar_t buf[512];
    swprintf(buf, 512,
             L"Profile imported.\r\n\r\n"
             L"Applied: %d library roots (%d remapped), %d loose files, %d playlists, %d radio favorites, "
             L"%d YouTube playlists (%d items).\r\n"
             L"Ignored missing local paths: %d (%d missing roots, %d missing playlist entries).\r\n"
             L"Library scan: %d tracks in %d ms.",
             result.roots_applied, result.roots_remapped, result.imported_files_applied,
             result.playlists_imported, result.user_radios, result.youtube_playlists,
             result.youtube_entries, result.ignored_missing, result.roots_missing,
             result.playlist_entries_missing, scanned_tracks, scan_ms);
    std::wstring text = buf;
    if (!result.missing_roots.empty()) {
        text += L"\r\n\r\nUnresolved library roots (kept in profile-import-meta.txt):";
        const size_t listed = std::min<size_t>(result.missing_roots.size(), 8);
        for (size_t i = 0; i < listed; ++i)
            text += L"\r\n• " + result.missing_roots[i];
        if (result.missing_roots.size() > listed)
            text += L"\r\n• +" + std::to_wstring(result.missing_roots.size() - listed) + L" more";
        text += L"\r\nRe-add or re-link these folders from the library roots controls.";
    }
    if (!result.backup_dir.empty())
        text += L"\r\n\r\nBackup: " + result.backup_dir;
    return text;
}
