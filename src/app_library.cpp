#include "app.h"
#include "app_internal.h"
#include "platform/action_log.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cwctype>
#include <unordered_map>
#include <unordered_set>

#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "cue.h"
#include "scan.h"
#include "storage.h"
#include "tags.h"

using lm_app::normalize_root;
using lm_app::track_indices_under_folder;

namespace {

bool stat_file(const std::wstring& path, uint64_t& size, int64_t& mtime)
{
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data))
        return false;
    size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    ULARGE_INTEGER ticks;
    ticks.LowPart = data.ftLastWriteTime.dwLowDateTime;
    ticks.HighPart = data.ftLastWriteTime.dwHighDateTime;
    const uint64_t epoch = 116444736000000000ull;
    mtime = ticks.QuadPart >= epoch
                ? static_cast<int64_t>((ticks.QuadPart - epoch) / 10000000ull)
                : 0;
    return true;
}

// Worker-thread variant: resolves a root id against a copied roots snapshot.
static int find_root_in(const std::vector<std::wstring>& roots, const std::wstring& path)
{
    int best = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < roots.size(); ++i) {
        const std::wstring root = normalize_root(roots[i]);
        if (root.empty() || !path_is_within_folder(path, root))
            continue;
        const size_t len = path_fold_key(root).size();
        if (len > best_len) {
            best = static_cast<int>(i);
            best_len = len;
        }
    }
    return best;
}

} // namespace

namespace lm_app {

std::wstring normalize_root(std::wstring path)
{
    while (!path.empty() && std::iswspace(path.front()))
        path.erase(path.begin());
    while (!path.empty() && std::iswspace(path.back()))
        path.pop_back();
    for (wchar_t& c : path) {
        if (c == L'/')
            c = L'\\';
    }
    // Keep short drive roots ("F:\") and bare drives ("F:") intact.
    if (path.size() > 3)
        path = path_trimmed_dir(path);
    if (path.size() == 2 && path[1] == L':')
        path.push_back(L'\\');
    return path;
}

// Canonical recursive folder index: tracks inside folder_path, ordered
// case-insensitively by folded path with an exact-path tie-break. The folder is
// normalized once here so every folder action shares the same collection policy.
std::vector<uint32_t> track_indices_under_folder(const std::vector<Track>& tracks,
                                                 const std::wstring& folder)
{
    std::vector<uint32_t> indices;
    const std::wstring path = normalize_root(folder);
    if (path.empty())
        return indices;
    std::vector<std::pair<std::wstring, uint32_t>> keyed;
    for (size_t i = 0; i < tracks.size(); ++i) {
        if (path_is_within_folder(tracks[i].path, path))
            keyed.emplace_back(path_fold_key(tracks[i].path), static_cast<uint32_t>(i));
    }
    std::stable_sort(keyed.begin(), keyed.end(),
                     [&tracks](const std::pair<std::wstring, uint32_t>& a,
                               const std::pair<std::wstring, uint32_t>& b) {
                         if (a.first != b.first)
                             return a.first < b.first;
                         return tracks[a.second].path < tracks[b.second].path;
                     });
    indices.reserve(keyed.size());
    for (const auto& item : keyed)
        indices.push_back(item.second);
    return indices;
}

} // namespace lm_app

// ---------------------------------------------------------------------------
// Background scan
// ---------------------------------------------------------------------------

void App::rescan()
{
    if (quitting_)
        return;
    if (scan_active_) {
        scan_pending_ = true;
        scan_cancel_.store(true);
        return;
    }
    if (settings_.library_roots.empty() && settings_.imported_files.empty()) {
        library_.clear();
        invalidate_smart_groups();
        save_library_cache(library_.tracks());
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    start_scan_worker();
}

void App::start_scan_worker()
{
    scan_cancel_.store(false);
    scan_active_ = true;
    const uint64_t generation = ++scan_generation_;
    scan_done_generation_.store(0);
    std::vector<std::wstring> roots = settings_.library_roots;
    std::vector<std::wstring> imported = settings_.imported_files;
    lm_log(L"scan", L"start roots=" + std::to_wstring(roots.size()) +
                        L" imported=" + std::to_wstring(imported.size()));
    scan_thread_ = std::thread(&App::scan_worker, this, generation, std::move(roots),
                               std::move(imported), library_.snapshot(),
                               settings_.cue_import_mode);
    main_window_.invalidate_header();
}

void App::scan_worker(uint64_t generation, std::vector<std::wstring> roots,
                      std::vector<std::wstring> imported,
                      std::shared_ptr<const std::vector<Track>> snapshot, int cue_mode)
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

    // Shared immutable snapshot: no full-library copy is kept for rescans.
    static const std::vector<Track> kEmptyTracks;
    const std::vector<Track>& cached_tracks = snapshot ? *snapshot : kEmptyTracks;
    std::unordered_map<std::wstring, size_t> cache_index;
    cache_index.reserve(cached_tracks.size() * 2 + 8);
    for (size_t i = 0; i < cached_tracks.size(); ++i) {
        // Cue virtuals from the previous scan are re-derived below; their
        // covered physical files re-inspect instead of hitting a segment.
        if (!is_cue_track_path(cached_tracks[i].path))
            cache_index.emplace(path_fold_key(cached_tracks[i].path), i);
    }

    // Tracks included once by case-insensitive path, across roots and imported.
    std::unordered_set<std::wstring> seen;
    seen.reserve(cached_tracks.size() + imported.size() + 16);

    auto try_cached = [&](const std::wstring& path, const std::wstring& key, int64_t root_id,
                          Track& out) -> bool {
        auto it = cache_index.find(key);
        if (it == cache_index.end() || it->second >= cached_tracks.size())
            return false;
        const Track& cached = cached_tracks[it->second];
        uint64_t size = 0;
        int64_t mtime = 0;
        if (!stat_file(path, size, mtime) || size != cached.file_size ||
            std::llabs(mtime - cached.mtime_unix) > 2)
            return false;
        out = cached;
        out.root_id = root_id;
        return true;
    };

    std::vector<Track> out;
    for (size_t r = 0; r < roots.size(); ++r) {
        if (scan_cancel_.load())
            break;
        std::vector<std::wstring> files = list_audio_files(roots[r]);
        for (const std::wstring& path : files) {
            if (scan_cancel_.load())
                break;
            const std::wstring key = path_fold_key(path);
            if (!seen.insert(key).second)
                continue;
            Track cached;
            if (try_cached(path, key, static_cast<int64_t>(r), cached)) {
                out.push_back(std::move(cached));
                continue;
            }
            Track track;
            if (inspect_audio_file(path, static_cast<int64_t>(r), track))
                out.push_back(std::move(track));
        }
    }

    // Persisted loose files added to the library (not inside a scanned root).
    for (const std::wstring& path : imported) {
        if (scan_cancel_.load())
            break;
        if (path.empty() || !is_supported_audio_ext(extension_of(path)))
            continue;
        const std::wstring key = path_fold_key(path);
        if (!seen.insert(key).second)
            continue;
        const DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        Track cached;
        if (try_cached(path, key, -1, cached)) {
            out.push_back(std::move(cached));
            continue;
        }
        Track track;
        if (inspect_audio_file(path, -1, track))
            out.push_back(std::move(track));
    }

    if (!scan_cancel_.load()) {
        // Cue expansion: virtual segments replace (or accompany) the
        // physical files they cover. The cache always stores the physical
        // list; expansion is re-derived on every scan.
        std::vector<Track> physical = std::move(out);
        std::vector<Track> expanded = physical;
        if (cue_mode != kCueModeIgnore) {
            std::vector<std::pair<std::wstring, CueSheet>> cue_sheets;
            std::vector<std::wstring> cue_dirs = roots;
            for (const std::wstring& path : imported) {
                const size_t slash = path.find_last_of(L"\\/");
                if (slash != std::wstring::npos)
                    cue_dirs.push_back(path.substr(0, slash));
            }
            std::unordered_set<std::wstring> seen_dirs;
            for (const std::wstring& dir : cue_dirs) {
                if (!seen_dirs.insert(path_fold_key(dir)).second)
                    continue;
                for (const std::wstring& cue_path : list_cue_files(dir)) {
                    if (scan_cancel_.load())
                        break;
                    std::ifstream in(std::filesystem::path(cue_path), std::ios::binary);
                    if (!in)
                        continue;
                    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)),
                                                std::istreambuf_iterator<char>());
                    if (bytes.empty() || bytes.size() > 4u * 1024u * 1024u)
                        continue;
                    CueSheet sheet;
                    if (parse_cue_sheet(bytes, sheet))
                        cue_sheets.emplace_back(cue_path, std::move(sheet));
                }
            }
            if (!cue_sheets.empty()) {
                expanded = expand_cue_tracks(physical, cue_sheets, cue_mode);
                lm_log(L"scan", L"cue expanded sheets=" + std::to_wstring(cue_sheets.size()) +
                                    L" tracks=" + std::to_wstring(expanded.size()));
            }
        }
        // Build the smart groups here (3 O(n) passes with canonical keys) so
        // the UI thread does not repeat them right after a scan completes.
        const SmartViewOptions options{ &roots, true };
        scan_smart_artists_ = build_smart_groups(expanded, SmartGroupKind::Artist, options);
        scan_smart_albums_ = build_smart_groups(expanded, SmartGroupKind::Album, options);
        scan_smart_genres_ = build_smart_groups(expanded, SmartGroupKind::Genre, options);
        scan_output_ = std::move(expanded);
        // Serialize and write the updated library cache on the worker thread:
        // avoids a large UI-thread stall when the scan finishes. The cache
        // holds physical tracks only (cue segments re-derive next scan).
        save_library_cache(physical);
    }
    scan_done_generation_.store(generation, std::memory_order_release);
    if (main_window_.hwnd())
        PostMessageW(main_window_.hwnd(), WM_APP_SCAN_DONE, 0, 0);
}

void App::abandon_session_restore()
{
    // Never join: the worker may be stuck inspecting a dead drive. It owns a
    // shared_ptr copy of its state and touches no App members, so detaching is
    // safe and lets the process exit immediately.
    session_restore_state_.reset();
    if (session_restore_thread_.joinable())
        session_restore_thread_.detach();
}

void App::on_scan_done()
{
    if (scan_thread_.joinable())
        scan_thread_.join();
    scan_active_ = false;

    const uint64_t done = scan_done_generation_.load(std::memory_order_acquire);
    const bool fresh = done == scan_generation_ && !scan_cancel_.load();

    if (scan_pending_) {
        lm_log(L"scan", L"superseded before adopt, restarting");
        scan_pending_ = false;
        scan_output_.clear();
        scan_smart_artists_.clear();
        scan_smart_albums_.clear();
        scan_smart_genres_.clear();
        rescan();
        main_window_.invalidate_header();
        return;
    }

    if (fresh) {
        auto snapshot = std::make_shared<const std::vector<Track>>(std::move(scan_output_));
        scan_output_.clear();
        lm_log(L"scan", L"done tracks=" + std::to_wstring(snapshot->size()));
        library_.set_snapshot(snapshot);
        smart_artists_ = std::move(scan_smart_artists_);
        smart_albums_ = std::move(scan_smart_albums_);
        smart_genres_ = std::move(scan_smart_genres_);
        smart_groups_dirty_ = false;
        recompute_view();
        main_window_.on_view_changed(true, false);
    } else {
        scan_smart_artists_.clear();
        scan_smart_albums_.clear();
        scan_smart_genres_.clear();
    }
    main_window_.invalidate_header();
}

// ---------------------------------------------------------------------------
// Library roots
// ---------------------------------------------------------------------------

int App::find_root_for_path(const std::wstring& path) const
{
    return find_root_in(settings_.library_roots, path);
}

bool App::add_root_internal(const std::wstring& raw_path)
{
    std::wstring path = normalize_root(raw_path);
    if (path.empty())
        return false;
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY))
        return false;
    for (const std::wstring& existing : settings_.library_roots) {
        if (path_equals(normalize_root(existing), path))
            return false;
    }
    settings_.library_roots.push_back(path);
    return true;
}

bool App::is_imported_file_path(const std::wstring& path) const
{
    const std::wstring key = path_fold_key(path);
    for (const std::wstring& imported : settings_.imported_files) {
        if (path_fold_key(imported) == key)
            return true;
    }
    return false;
}

void App::add_folder_dialog()
{
    if (!initialized_ || quitting_)
        return;
    HWND owner = main_window_.hwnd();
    std::vector<std::wstring> picked;

    IFileOpenDialog* dialog = nullptr;
    const HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_IFileOpenDialog, reinterpret_cast<void**>(&dialog));
    if (SUCCEEDED(hr) && dialog) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM |
                               FOS_ALLOWMULTISELECT | FOS_PATHMUSTEXIST);
        }
        dialog->SetTitle(L"Add music folder");
        if (SUCCEEDED(dialog->Show(owner))) {
            IShellItemArray* results = nullptr;
            if (SUCCEEDED(dialog->GetResults(&results)) && results) {
                DWORD count = 0;
                results->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem* item = nullptr;
                    if (FAILED(results->GetItemAt(i, &item)) || !item)
                        continue;
                    PWSTR path = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                        picked.emplace_back(path);
                        CoTaskMemFree(path);
                    }
                    item->Release();
                }
                results->Release();
            }
        }
        dialog->Release();
    } else {
        BROWSEINFOW info{};
        info.hwndOwner = owner;
        info.lpszTitle = L"Add music folder";
        info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&info);
        if (pidl) {
            wchar_t path[MAX_PATH] = {};
            if (SHGetPathFromIDListW(pidl, path) && path[0])
                picked.emplace_back(path);
            CoTaskMemFree(pidl);
        }
    }

    bool added = false;
    for (const std::wstring& path : picked) {
        if (add_root_internal(path))
            added = true;
    }
    if (added) {
        save_settings_now();
        if (settings_.explorer_view && explorer_root_.empty())
            recompute_explorer_entries();
        main_window_.on_roots_changed();
        rescan();
    }
}

void App::remove_root(size_t index)
{
    if (index >= settings_.library_roots.size())
        return;
    settings_.library_roots.erase(settings_.library_roots.begin() + static_cast<ptrdiff_t>(index));

    if (view_mode_ == ViewMode::Folder) {
        if (source_root_id_ == static_cast<int64_t>(index)) {
            ViewStateSpec spec;
            spec.reset_explorer_view = !settings_.explorer_view;
            switch_view(std::move(spec));
        } else if (source_root_id_ > static_cast<int64_t>(index)) {
            --source_root_id_;
        }
    }
    if (settings_.explorer_view && !explorer_root_.empty()) {
        const int new_root = find_root_for_path(explorer_root_);
        if (new_root < 0)
            reset_explorer_location();
    }

    // Reflect the removal immediately in the live library; the rescan that
    // follows rebuilds everything from the cached snapshot.
    if (!scan_active_) {
        std::vector<Track> kept;
        const std::vector<Track>& src = library_.tracks();
        kept.reserve(src.size());
        for (const Track& t : src) {
            if (t.root_id == static_cast<int64_t>(index))
                continue;
            Track copy = t;
            if (copy.root_id > static_cast<int64_t>(index))
                --copy.root_id;
            kept.push_back(std::move(copy));
        }
        library_.set_tracks(std::move(kept));
        invalidate_smart_groups();
    }

    save_settings_now();
    recompute_view();
    main_window_.on_roots_changed();
    rescan();
}

void App::start_track_import(int action, int saved_playlist,
                             const std::vector<std::wstring>& paths)
{
    if (paths.empty())
        return;
    auto state = std::make_shared<PendingTrackImport>();
    state->action = action;
    state->saved_playlist = saved_playlist;
    pending_imports_.push_back(state);
    std::vector<std::wstring> roots = settings_.library_roots;
    std::thread([state, roots = std::move(roots), paths]() {
        std::vector<Track> resolved;
        auto add_file = [&resolved, &roots](const std::wstring& path) {
            if (path.empty() || !is_supported_audio_ext(extension_of(path)))
                return;
            Track track;
            if (inspect_audio_file(path, find_root_in(roots, path), track))
                resolved.push_back(std::move(track));
        };
        for (const std::wstring& path : paths) {
            if (path.empty())
                continue;
            const DWORD attrs = GetFileAttributesW(path.c_str());
            if (attrs == INVALID_FILE_ATTRIBUTES)
                continue;
            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                for (const std::wstring& file : list_audio_files(path))
                    add_file(file);
            } else {
                add_file(path);
            }
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->tracks = std::move(resolved);
        state->done = true;
    }).detach();
}

void App::drain_playlist_load()
{
    if (!playlist_load_state_)
        return;
    std::vector<SavedPlaylist> loaded;
    {
        std::lock_guard<std::mutex> lock(playlist_load_state_->mutex);
        if (!playlist_load_state_->done)
            return;
        loaded = std::move(playlist_load_state_->playlists);
    }
    playlist_load_state_.reset();
    // A playlist created before the load finished wins over the stale disk set.
    if (!saved_playlists_.empty()) {
        ensure_local_liked_playlist();
        return;
    }
    saved_playlists_ = std::move(loaded);
    sort_saved_playlists();
    ensure_local_liked_playlist();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        recompute_view();
        main_window_.on_view_changed(true, false);
    }
    main_window_.on_saved_playlists_changed();
}

void App::drain_pending_imports()
{
    for (auto it = pending_imports_.begin(); it != pending_imports_.end();) {
        const std::shared_ptr<PendingTrackImport> state = *it;
        std::vector<Track> tracks;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            tracks = std::move(state->tracks);
        }
        it = pending_imports_.erase(it);
        if (state->action == 0) {
            if (!tracks.empty())
                play_tracks(std::move(tracks), 0);
        } else if (state->action == 1) {
            append_tracks_to_queue(std::move(tracks));
        } else {
            const int index = state->saved_playlist;
            if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
                continue;
            if (tracks.empty()) {
                show_drop_status(L"No supported audio files found.");
                continue;
            }
            const int added = add_tracks_to_saved_playlist(index, tracks);
            if (added <= 0) {
                show_drop_status(L"No new tracks were added to the playlist.");
                continue;
            }
            status_error_.clear();
            main_window_.invalidate_transport();
        }
    }
}

void App::open_external_paths(const std::vector<std::wstring>& paths)
{
    // Folder walks and tag inspection run on a worker; playback starts when
    // the result is drained from on_timer.
    start_track_import(0, -1, paths);
}

void App::on_files_dropped(const DropTarget& target,
                           const std::vector<std::wstring>& folders,
                           const std::vector<std::wstring>& files)
{
    // Saved playlist row: append resolved tracks to that saved playlist.
    if (target.kind == DropTargetKind::SavedPlaylist) {
        const int index = target.saved_playlist;
        if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
            return;
        std::vector<std::wstring> paths = folders;
        paths.insert(paths.end(), files.begin(), files.end());
        start_track_import(2, index, paths);
        return;
    }

    // Library pane / left sidebar: folders become watched roots, loose audio
    // files become persisted imported library entries.
    if (target.kind == DropTargetKind::Library && !settings_.player_mode) {
        bool roots_changed = false;
        for (const std::wstring& folder : folders) {
            if (add_root_internal(folder))
                roots_changed = true;
        }
        bool imported_changed = false;
        if (!files.empty()) {
            std::unordered_set<std::wstring> known;
            known.reserve(settings_.imported_files.size() * 2 + 8);
            for (const std::wstring& existing : settings_.imported_files)
                known.insert(path_fold_key(existing));
            for (const std::wstring& file : files) {
                if (file.empty() || !is_supported_audio_ext(extension_of(file)))
                    continue;
                const DWORD attrs = GetFileAttributesW(file.c_str());
                if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))
                    continue;
                // Files already covered by a watched root come in via the scan.
                if (find_root_for_path(file) >= 0)
                    continue;
                if (!known.insert(path_fold_key(file)).second)
                    continue;
                settings_.imported_files.push_back(file);
                imported_changed = true;
            }
        }
        if (roots_changed || imported_changed) {
            save_settings_now();
            if (settings_.explorer_view && explorer_root_.empty())
                recompute_explorer_entries();
            main_window_.on_roots_changed();
            rescan();
        }
        return;
    }

    // Queue target (Player workspace, right playlist sidebar, or the rest of
    // the window): append dropped tracks without interrupting playback.
    {
        std::vector<std::wstring> paths = folders;
        paths.insert(paths.end(), files.begin(), files.end());
        start_track_import(1, -1, paths);
    }
}
