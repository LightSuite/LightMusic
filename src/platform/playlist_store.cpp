#include "platform/playlist_store.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/format.h"
#include "core/m3u.h"
#include "core/scan.h"
#include "core/tags.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

namespace {

constexpr size_t kMaxPlaylistNameChars = 80;
constexpr int kMaxUniqueAttempts = 100000;

void truncate_name(std::wstring& value, size_t max_len)
{
    if (value.size() <= max_len)
        return;
    size_t cut = max_len;
    if (cut > 0 && value[cut - 1] >= 0xD800 && value[cut - 1] <= 0xDBFF && cut < value.size() &&
        value[cut] >= 0xDC00 && value[cut] <= 0xDFFF) {
        --cut;
    }
    value.resize(cut);
}

std::wstring fold_ci(const std::wstring& value)
{
    if (value.empty())
        return std::wstring();
    bool ascii = true;
    for (wchar_t c : value) {
        if (c >= 0x80) {
            ascii = false;
            break;
        }
    }
    std::wstring out = value;
    if (ascii) {
        for (wchar_t& c : out) {
            if (c >= L'A' && c <= L'Z')
                c = static_cast<wchar_t>(c - L'A' + L'a');
        }
        return out;
    }
    const int len = static_cast<int>(value.size());
    int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.c_str(), len, nullptr,
                               0, nullptr, nullptr, 0);
    if (needed <= 0) {
        for (wchar_t& c : out) {
            if (c >= L'A' && c <= L'Z')
                c = static_cast<wchar_t>(c - L'A' + L'a');
        }
        return out;
    }
    std::wstring mapped(static_cast<size_t>(needed), L'\0');
    const int written = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.c_str(), len,
                                      &mapped[0], needed, nullptr, nullptr, 0);
    if (written <= 0) {
        for (wchar_t& c : out) {
            if (c >= L'A' && c <= L'Z')
                c = static_cast<wchar_t>(c - L'A' + L'a');
        }
        return out;
    }
    mapped.resize(static_cast<size_t>(written));
    return mapped;
}

std::wstring trim_name_edges(const std::wstring& value, bool dots)
{
    size_t begin = 0;
    size_t end = value.size();
    auto is_trim = [dots](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || (dots && c == L'.');
    };
    while (begin < end && is_trim(value[begin]))
        ++begin;
    while (end > begin && is_trim(value[end - 1]))
        --end;
    return value.substr(begin, end - begin);
}

bool is_reserved_device_name(const std::wstring& stem)
{
    std::wstring upper;
    upper.reserve(stem.size());
    for (wchar_t c : stem) {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
        upper.push_back(c);
    }
    if (upper == L"CON" || upper == L"PRN" || upper == L"AUX" || upper == L"NUL")
        return true;
    if (upper.size() == 4 && (upper.compare(0, 3, L"COM") == 0 || upper.compare(0, 3, L"LPT") == 0) &&
        upper[3] >= L'1' && upper[3] <= L'9') {
        return true;
    }
    return false;
}

std::wstring path_key(const std::wstring& path)
{
    std::wstring out;
    out.reserve(path.size());
    for (wchar_t c : path) {
        if (c == L'/')
            c = L'\\';
        out.push_back(c);
    }
    out = fold_ci(out);
    while (out.size() > 3 && out.back() == L'\\')
        out.pop_back();
    return out;
}

struct PlaylistFile {
    std::wstring file_name;
    std::wstring stem;
    std::wstring full_path;
};

std::vector<PlaylistFile> list_playlist_files(const std::wstring& dir)
{
    std::vector<PlaylistFile> files;
    if (dir.empty())
        return files;
    const std::wstring pattern = join_path(dir, L"*.m3u8");
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileW(pattern.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE)
        return files;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        const std::wstring file_name = data.cFileName;
        if (file_name.size() <= 5)
            continue;
        PlaylistFile file;
        file.file_name = file_name;
        file.stem = file_name.substr(0, file_name.size() - 5);
        file.full_path = join_path(dir, file_name);
        files.push_back(std::move(file));
    } while (FindNextFileW(handle, &data));
    FindClose(handle);

    std::sort(files.begin(), files.end(), [](const PlaylistFile& a, const PlaylistFile& b) {
        const std::wstring fa = fold_ci(a.file_name);
        const std::wstring fb = fold_ci(b.file_name);
        if (fa != fb)
            return fa < fb;
        return a.file_name < b.file_name;
    });
    return files;
}

std::wstring display_name_of_file(const PlaylistFile& file)
{
    std::string bytes;
    if (!lm_read_file_bytes(file.full_path, bytes))
        return normalize_playlist_name(file.stem);
    return read_playlist_display_name(bytes, file.stem);
}

const PlaylistFile* find_file_by_name(const std::vector<PlaylistFile>& files,
                                      const std::wstring& display_name)
{
    const std::wstring wanted = fold_ci(normalize_playlist_name(display_name));
    for (const PlaylistFile& file : files) {
        if (fold_ci(display_name_of_file(file)) == wanted)
            return &file;
    }
    return nullptr;
}

std::vector<std::wstring> existing_display_names(const std::wstring& dir)
{
    std::vector<std::wstring> names;
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    names.reserve(files.size());
    for (const PlaylistFile& file : files)
        names.push_back(display_name_of_file(file));
    return names;
}

std::string build_playlist_file(const std::wstring& display_name,
                                const std::vector<Track>& tracks)
{
    const std::string m3u = format_m3u8(tracks);
    std::string header = "#PLAYLIST:";
    header += lm_wide_to_utf8(normalize_playlist_name(display_name));
    header += "\r\n";
    const size_t first_end = m3u.find("\r\n");
    if (first_end == std::string::npos)
        return "#EXTM3U\r\n" + header + m3u;
    return m3u.substr(0, first_end + 2) + header + m3u.substr(first_end + 2);
}

std::wstring choose_target_file(const std::wstring& dir, const std::wstring& display,
                                const std::wstring& exclude_path)
{
    const std::wstring base = sanitize_playlist_filename(display);
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    auto same_as_exclude = [&exclude_path](const std::wstring& candidate) {
        return !exclude_path.empty() && fold_ci(candidate) == fold_ci(exclude_path);
    };
    auto taken = [&](const std::wstring& candidate) {
        if (same_as_exclude(candidate))
            return false;
        for (const PlaylistFile& file : files) {
            if (fold_ci(file.full_path) == fold_ci(candidate))
                return true;
        }
        return GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES;
    };

    for (int attempt = 1; attempt < kMaxUniqueAttempts; ++attempt) {
        std::wstring stem = base;
        if (attempt > 1) {
            const std::wstring suffix = L" (" + std::to_wstring(attempt) + L")";
            if (stem.size() + suffix.size() > kMaxPlaylistNameChars) {
                truncate_name(stem, kMaxPlaylistNameChars - suffix.size());
                stem = trim_name_edges(stem, true);
                if (stem.empty())
                    stem = L"Playlist";
            }
            stem += suffix;
        }
        const std::wstring candidate = join_path(dir, stem + L".m3u8");
        if (!taken(candidate))
            return candidate;
    }
    return std::wstring();
}

std::wstring default_playlists_dir()
{
    const std::wstring data = app_data_dir();
    if (data.empty())
        return std::wstring();
    return join_path(data, L"playlists");
}

} // namespace

// ---------------------------------------------------------------------------
// Pure naming helpers
// ---------------------------------------------------------------------------

std::wstring normalize_playlist_name(const std::wstring& name)
{
    std::wstring out;
    out.reserve(name.size());
    for (wchar_t c : name) {
        if (c == L'\r' || c == L'\n' || c == L'\t' || c == L'\v' || c == L'\f') {
            out.push_back(L' ');
        } else if (c < 0x20 || c == 0x7F) {
            continue;
        } else {
            out.push_back(c);
        }
    }
    out = trim_name_edges(out, false);
    truncate_name(out, kMaxPlaylistNameChars);
    out = trim_name_edges(out, false);
    if (out.empty())
        out = L"Playlist";
    return out;
}

std::wstring sanitize_playlist_filename(const std::wstring& name)
{
    std::wstring out;
    out.reserve(name.size());
    for (wchar_t c : name) {
        if (c < 0x20 || c == 0x7F || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
            c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
            out.push_back(L'_');
        } else {
            out.push_back(c);
        }
    }
    out = trim_name_edges(out, true);
    truncate_name(out, kMaxPlaylistNameChars);
    out = trim_name_edges(out, true);
    if (out.empty() || out == L"." || out == L"..")
        out = L"Playlist";
    if (is_reserved_device_name(out))
        out += L"_";
    return out;
}

std::wstring make_unique_playlist_name(const std::vector<std::wstring>& existing_names,
                                       const std::wstring& desired)
{
    std::vector<std::wstring> taken;
    taken.reserve(existing_names.size());
    for (const std::wstring& name : existing_names)
        taken.push_back(fold_ci(trim_name_edges(name, false)));

    const std::wstring base = normalize_playlist_name(desired);
    auto is_taken = [&taken](const std::wstring& candidate) {
        const std::wstring folded = fold_ci(candidate);
        return std::find(taken.begin(), taken.end(), folded) != taken.end();
    };
    if (!is_taken(base))
        return base;

    for (int attempt = 2; attempt < kMaxUniqueAttempts; ++attempt) {
        const std::wstring suffix = L" (" + std::to_wstring(attempt) + L")";
        std::wstring stem = base;
        if (stem.size() + suffix.size() > kMaxPlaylistNameChars) {
            truncate_name(stem, kMaxPlaylistNameChars - suffix.size());
            stem = trim_name_edges(stem, false);
        }
        const std::wstring candidate = stem + suffix;
        if (!is_taken(candidate))
            return candidate;
    }
    return base + L" (2)";
}

std::wstring read_playlist_display_name(const std::string& utf8_m3u8,
                                        const std::wstring& fallback)
{
    size_t start = 0;
    if (utf8_m3u8.size() >= 3 && static_cast<unsigned char>(utf8_m3u8[0]) == 0xEF &&
        static_cast<unsigned char>(utf8_m3u8[1]) == 0xBB &&
        static_cast<unsigned char>(utf8_m3u8[2]) == 0xBF) {
        start = 3;
    }
    const std::wstring text = lm_utf8_to_wide(utf8_m3u8.substr(start));
    static const wchar_t kPrefix[] = L"#playlist:";
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find(L'\n', pos);
        std::wstring line = nl == std::wstring::npos ? text.substr(pos) : text.substr(pos, nl - pos);
        pos = nl == std::wstring::npos ? text.size() + 1 : nl + 1;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        line = trim_ws(line);
        if (line.size() < 10)
            continue;
        bool match = true;
        for (size_t i = 0; i < 10; ++i) {
            wchar_t c = line[i];
            if (c >= L'A' && c <= L'Z')
                c = static_cast<wchar_t>(c - L'A' + L'a');
            if (c != kPrefix[i]) {
                match = false;
                break;
            }
        }
        if (!match)
            continue;
        const std::wstring value = trim_ws(line.substr(10));
        if (!value.empty())
            return normalize_playlist_name(value);
    }
    return normalize_playlist_name(fallback);
}

// ---------------------------------------------------------------------------
// Directory-scoped storage
// ---------------------------------------------------------------------------

std::vector<SavedPlaylist> load_all_playlists_from(const std::wstring& dir)
{
    std::vector<SavedPlaylist> out;
    if (dir.empty())
        return out;
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    out.reserve(files.size());
    for (const PlaylistFile& file : files) {
        std::string bytes;
        if (!lm_read_file_bytes(file.full_path, bytes))
            continue;
        std::vector<M3uEntry> entries;
        if (!parse_m3u8(bytes, dir, entries))
            continue;
        SavedPlaylist playlist;
        playlist.name = read_playlist_display_name(bytes, file.stem);
        playlist.tracks.reserve(entries.size());
        for (const M3uEntry& entry : entries) {
            Track track;
            if (inspect_audio_file(entry.path, -1, track))
                playlist.tracks.push_back(std::move(track));
        }
        out.push_back(std::move(playlist));
    }
    std::stable_sort(out.begin(), out.end(), [](const SavedPlaylist& a, const SavedPlaylist& b) {
        const std::wstring fa = fold_ci(a.name);
        const std::wstring fb = fold_ci(b.name);
        if (fa != fb)
            return fa < fb;
        return a.name < b.name;
    });
    return out;
}

bool save_playlist_to(const std::wstring& dir, const std::wstring& name,
                      const std::vector<Track>& tracks)
{
    if (dir.empty() || !ensure_dir(dir))
        return false;
    const std::wstring display = normalize_playlist_name(name);
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    std::wstring target;
    if (const PlaylistFile* existing = find_file_by_name(files, display))
        target = existing->full_path;
    else
        target = choose_target_file(dir, display, std::wstring());
    if (target.empty())
        return false;
    return lm_write_file_atomic(target, build_playlist_file(display, tracks));
}

bool delete_playlist_from(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty())
        return false;
    const std::wstring display = normalize_playlist_name(name);
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    std::wstring target;
    if (const PlaylistFile* existing = find_file_by_name(files, display)) {
        target = existing->full_path;
    } else {
        const std::wstring fallback = join_path(dir, sanitize_playlist_filename(display) + L".m3u8");
        if (GetFileAttributesW(fallback.c_str()) != INVALID_FILE_ATTRIBUTES)
            target = fallback;
    }
    if (target.empty())
        return false;
    return DeleteFileW(target.c_str()) != 0;
}

bool rename_playlist_in(const std::wstring& dir, const std::wstring& old_name,
                        const std::wstring& new_name, const std::vector<Track>& tracks)
{
    if (dir.empty() || !ensure_dir(dir))
        return false;
    const std::wstring old_display = normalize_playlist_name(old_name);
    const std::wstring new_display = normalize_playlist_name(new_name);
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    std::wstring old_path;
    if (const PlaylistFile* existing = find_file_by_name(files, old_display))
        old_path = existing->full_path;

    std::wstring target = choose_target_file(dir, new_display, old_path);
    if (target.empty())
        return false;
    if (!lm_write_file_atomic(target, build_playlist_file(new_display, tracks)))
        return false;
    if (!old_path.empty() && fold_ci(old_path) != fold_ci(target))
        DeleteFileW(old_path.c_str());
    return true;
}

std::wstring playlist_file_path_in(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty())
        return std::wstring();
    const std::vector<PlaylistFile> files = list_playlist_files(dir);
    if (const PlaylistFile* existing = find_file_by_name(files, name))
        return existing->full_path;
    return std::wstring();
}

bool import_playlist_m3u8_from(const std::wstring& dir, const std::wstring& source_path,
                               const std::vector<Track>& existing_tracks,
                               const std::wstring& desired_name, SavedPlaylist& out)
{
    out = SavedPlaylist{};
    if (source_path.empty())
        return false;
    std::string bytes;
    if (!lm_read_file_bytes(source_path, bytes))
        return false;
    std::vector<M3uEntry> entries;
    if (!parse_m3u8(bytes, parent_dir_of(source_path), entries))
        return false;

    std::wstring desired = desired_name;
    if (desired.empty()) {
        desired = stem_of(source_path);
        if (desired.empty())
            desired = L"Playlist";
    }
    out.name = make_unique_playlist_name(existing_display_names(dir), desired);
    out.tracks.reserve(entries.size());

    std::unordered_map<std::wstring, size_t> lookup;
    lookup.reserve(existing_tracks.size() * 2 + 8);
    for (size_t i = 0; i < existing_tracks.size(); ++i) {
        const std::wstring key = path_key(existing_tracks[i].path);
        if (!key.empty())
            lookup.emplace(key, i);
    }

    for (const M3uEntry& entry : entries) {
        if (entry.path.empty())
            continue;
        const std::wstring key = path_key(entry.path);
        if (!key.empty()) {
            const auto it = lookup.find(key);
            if (it != lookup.end()) {
                out.tracks.push_back(existing_tracks[it->second]);
                continue;
            }
        }
        if (!is_supported_audio_ext(extension_of(entry.path)))
            continue;
        const DWORD attrs = GetFileAttributesW(entry.path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
            continue;
        Track track;
        if (inspect_audio_file(entry.path, -1, track))
            out.tracks.push_back(std::move(track));
    }
    return true;
}

// ---------------------------------------------------------------------------
// Default (%APPDATA%\LightMusic\playlists) API
// ---------------------------------------------------------------------------

std::vector<SavedPlaylist> load_all_playlists()
{
    return load_all_playlists_from(default_playlists_dir());
}

bool save_playlist(const std::wstring& name, const std::vector<Track>& tracks)
{
    return save_playlist_to(default_playlists_dir(), name, tracks);
}

bool delete_playlist(const std::wstring& name)
{
    return delete_playlist_from(default_playlists_dir(), name);
}

bool rename_playlist(const std::wstring& old_name, const std::wstring& new_name,
                     const std::vector<Track>& tracks)
{
    return rename_playlist_in(default_playlists_dir(), old_name, new_name, tracks);
}

std::wstring playlist_file_path(const std::wstring& name)
{
    return playlist_file_path_in(default_playlists_dir(), name);
}

bool export_playlist_m3u8(const std::wstring& target_path, const std::vector<Track>& tracks)
{
    if (target_path.empty())
        return false;
    return lm_write_file_atomic(target_path, format_m3u8(tracks));
}

bool import_playlist_m3u8(const std::wstring& source_path,
                          const std::vector<Track>& existing_tracks,
                          const std::wstring& desired_name, SavedPlaylist& out)
{
    return import_playlist_m3u8_from(default_playlists_dir(), source_path, existing_tracks,
                                     desired_name, out);
}
