#include "app.h"
#include "app_internal.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "session_store.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include <shellapi.h>

#include "decoder.h"
#include "decoder_internal.h"
#include "options_dialog.h"
#include "shell_integration.h"
#include "storage.h"
#include "tags.h"
#include "text_fold.h"
#include "youtube_ytdlp.h"

using lm_app::analyse_track_gain_db;
using lm_app::volume_gain_from_percent;

namespace {

constexpr UINT_PTR kTickTimerId = 1;

constexpr UINT kTickIntervalMs = 100;

// Seeds the curated default YouTube playlists embedded in the exe (the MTV
// year lists) into a profile store: missing ids are appended, existing
// playlists are untouched, and the store is saved only when something was
// added. Callers gate this to once per profile (fresh store file, or the
// installer first-launch flag), so a default the user deleted stays deleted.
int seed_default_youtube_playlists(std::vector<YouTubePlaylist>& playlists)
{
    const int added = merge_missing_youtube_playlists(
        playlists, load_default_youtube_playlists());
    if (added > 0) {
        save_youtube_playlists(playlists);
        lm_log(L"app", L"default YouTube playlists seeded");
    }
    return added;
}

double db_to_linear(double db)
{
    return std::pow(10.0, db / 20.0);
}

void reveal_path(const std::wstring& path)
{
    if (path.empty())
        return;
    const std::wstring params = L"/select,\"" + path + L"\"";
    ShellExecuteW(nullptr, nullptr, L"explorer.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
}

HHOOK g_volume_wheel_hook = nullptr;

App* g_volume_wheel_owner = nullptr;

// Global Ctrl+Alt+mouse-wheel volume shortcut. Low-level mouse hooks are
// dispatched on the installing UI thread; normal wheel events pass through
// untouched and only the consumed shortcut combo changes volume.
LRESULT CALLBACK volume_wheel_hook_proc(int code, WPARAM wparam, LPARAM lparam)
{
    if (code == HC_ACTION && wparam == WM_MOUSEWHEEL && g_volume_wheel_owner) {
        const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lparam);
        if (info) {
            const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            if (ctrl && alt) {
                const int delta = static_cast<short>(HIWORD(info->mouseData));
                if (delta != 0) {
                    g_volume_wheel_owner->adjust_volume_by_wheel_delta(delta);
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(g_volume_wheel_hook, code, wparam, lparam);
}

} // namespace

namespace lm_app {

// Slider percent (0..100, 5-step) to linear gain. Logarithmic mode uses a
// square law so low slider positions stay finely controllable.
float volume_gain_from_percent(int percent, bool logarithmic)
{
    const float t = static_cast<float>(std::clamp(percent, 0, 100)) / 100.0f;
    return logarithmic ? t * t : t;
}

// On-the-fly ReplayGain estimate: RMS level of up to the first 120 seconds,
// normalized to -18 dBFS RMS. Returns NaN when the file cannot be decoded.
double analyse_track_gain_db(const std::wstring& path)
{
    std::wstring error;
    std::unique_ptr<AudioDecoder> dec = open_audio_decoder(path, error);
    if (!dec)
        return std::numeric_limits<double>::quiet_NaN();
    const DecodedFormat fmt = dec->format();
    if (fmt.sample_rate == 0 || fmt.channels == 0)
        return std::numeric_limits<double>::quiet_NaN();
    const uint64_t max_frames = static_cast<uint64_t>(fmt.sample_rate) * 120;
    std::vector<float> buf(8192 * fmt.channels);
    double sum_sq = 0.0;
    uint64_t samples = 0;
    uint64_t frames = 0;
    while (frames < max_frames) {
        const int got = dec->read(buf.data(), 8192);
        if (got <= 0)
            break;
        const size_t count = static_cast<size_t>(got) * fmt.channels;
        for (size_t i = 0; i < count; ++i) {
            const double v = buf[i];
            sum_sq += v * v;
        }
        samples += count;
        frames += static_cast<uint64_t>(got);
    }
    dec->close();
    if (samples == 0)
        return std::numeric_limits<double>::quiet_NaN();
    const double ms = sum_sq / static_cast<double>(samples);
    if (!(ms > 1e-12))
        return 0.0;
    const double rms_db = 10.0 * std::log10(ms);
    return std::clamp(-18.0 - rms_db, -30.0, 18.0);
}

} // namespace lm_app

 // namespace

UINT app_show_main_message()
{
    static const UINT message = RegisterWindowMessageW(L"LightMusic.ShowMain");
    return message;
}

App::App() = default;

App::~App()
{
    shutdown();
}

 // namespace

// ---------------------------------------------------------------------------
// Startup / shutdown
// ---------------------------------------------------------------------------

bool App::init(HINSTANCE instance, bool start_minimized, bool start_silent)
{
    instance_ = instance;
    silent_ = start_silent;
    youtube_cleanup_temp();

    theme_ = load_theme();

    if (!load_settings(settings_))
        settings_ = AppSettings{};
    theme_ = load_theme(settings_.theme_mode);
    settings_.volume = std::clamp(settings_.volume, 0, 100);
    settings_.repeat_mode = std::clamp(settings_.repeat_mode, 0, 2);
    settings_.sort_column = std::clamp(settings_.sort_column, kSortColumnMin, kSortColumnMax);
    settings_.zoom_percent =
        std::clamp(settings_.zoom_percent, kZoomMinPercent, kZoomMaxPercent);
    settings_.window_w = settings_.window_w > 0 ? settings_.window_w : kWindowDefaultWidth;
    settings_.window_h = settings_.window_h > 0 ? settings_.window_h : kWindowDefaultHeight;
    settings_.visible_columns &= kVisibleColumnsAllowed;
    if (settings_.visible_columns == 0)
        settings_.visible_columns = kVisibleColumnsDefault;
    if (settings_.layout_version < 2) {
        // Spotify-style list layout: artist/channel now shows under the title,
        // so drop the duplicate standalone columns from existing configs.
        constexpr uint32_t kArtistColumnBit = 1u << 2;
        settings_.visible_columns &= ~kArtistColumnBit;
        settings_.youtube_visible_columns &= ~kArtistColumnBit;
        settings_.youtube_search_visible_columns &= ~kArtistColumnBit;
        settings_.youtube_song_search_visible_columns &= ~kArtistColumnBit;
        if (settings_.visible_columns == 0)
            settings_.visible_columns = kVisibleColumnsDefault;
        if ((settings_.youtube_visible_columns & kYouTubeColumnsAllowed) == 0)
            settings_.youtube_visible_columns = kYouTubeColumnsDefault;
        if ((settings_.youtube_search_visible_columns & kYouTubeSearchColumnsAllowed) == 0)
            settings_.youtube_search_visible_columns = kYouTubeSearchColumnsDefault;
        if ((settings_.youtube_song_search_visible_columns & kYouTubeSongSearchColumnsAllowed) == 0)
            settings_.youtube_song_search_visible_columns = kYouTubeSongSearchColumnsDefault;
        settings_.layout_version = 2;
        save_settings_now();
    }
    text_set_numbered_first(settings_.sort_numbered_first);

    // Show cached tracks immediately, keeping entries that still live under a
    // configured root (re-mapping their root id) or that are persisted imported
    // files (root id -1). Duplicate paths are skipped case-insensitively.
    std::vector<Track> cached;
    if (load_library_cache(cached)) {
        std::vector<Track> remapped;
        remapped.reserve(cached.size());
        std::unordered_set<std::wstring> seen;
        seen.reserve(cached.size() * 2 + 8);
        for (Track& track : cached) {
            const int root = find_root_for_path(track.path);
            if (root < 0 && !is_imported_file_path(track.path))
                continue;
            if (!seen.insert(path_fold_key(track.path)).second)
                continue;
            track.root_id = root >= 0 ? static_cast<int64_t>(root) : -1;
            remapped.push_back(std::move(track));
        }
        library_.set_tracks(std::move(remapped));
        invalidate_smart_groups();
    }
    {
        auto state = std::make_shared<PlaylistLoadState>();
        playlist_load_state_ = state;
        std::thread([state]() {
            std::vector<SavedPlaylist> loaded = load_all_playlists();
            std::lock_guard<std::mutex> lock(state->mutex);
            state->playlists = std::move(loaded);
            state->done = true;
        }).detach();
    }

    // Fresh profile (no store file yet): seed the curated default playlists
    // shipped with the app alongside the built-in Liked Songs.
    const bool youtube_store_existed =
        file_exists(youtube_playlist_store_path());
    youtube_playlists_ = load_youtube_playlists();
    if (!youtube_store_existed)
        seed_default_youtube_playlists(youtube_playlists_);
    ensure_youtube_liked_playlist();
    std::unordered_map<std::wstring, Track> youtube_tracks;
    for (const YouTubePlaylist& playlist : youtube_playlists_) {
        for (const YouTubeEntry& entry : playlist.entries) {
            youtube_tracks.emplace(youtube_track_path(entry.id),
                                   youtube_entry_to_track(entry, playlist.title));
        }
    }

    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    {
        QueueSession session;
        const bool loaded_session = load_queue_session(session);
        if (loaded_session && !session.paths.empty()) {
            int current = session.current_index;
            if (current < 0 || current >= static_cast<int>(session.paths.size()))
                current = 0;
            const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
            std::unordered_map<std::wstring, uint32_t> index_by_path;
            if (snapshot && !snapshot->empty()) {
                index_by_path.reserve(snapshot->size() * 2 + 8);
                for (size_t i = 0; i < snapshot->size(); ++i) {
                    index_by_path.emplace(path_fold_key((*snapshot)[i].path),
                                          static_cast<uint32_t>(i));
                }
            }
            std::vector<uint32_t> indices;
            indices.reserve(session.paths.size());
            bool all_found = snapshot && !snapshot->empty();
            if (all_found) {
                for (const std::wstring& item : session.paths) {
                    const auto it = index_by_path.find(path_fold_key(item));
                    if (it == index_by_path.end()) {
                        all_found = false;
                        break;
                    }
                    indices.push_back(it->second);
                }
            }
            bool restored = false;
            if (all_found && !indices.empty()) {
                queue_.set_snapshot_items(snapshot, indices, current);
                restored = true;
            } else {
                // Tracks missing from the cached library are re-inspected from
                // disk; this can block on dead/slow drives, so run it off the
                // UI thread and apply the result from on_timer. The worker
                // captures only values + shared state, never App.
                auto state = std::make_shared<SessionRestoreState>();
                const double restore_sec = session.position_sec;
                std::vector<std::wstring> paths = std::move(session.paths);
                std::unordered_map<std::wstring, uint32_t> path_index =
                    std::move(index_by_path);
                session_restore_state_ = state;
                session_restore_thread_ = std::thread(
                    [state, paths = std::move(paths), current, snapshot,
                     index_by_path = std::move(path_index), restore_sec,
                     youtube_tracks = std::move(youtube_tracks)]() mutable {
                        std::vector<Track> items;
                        items.reserve(paths.size());
                        int mapped_current = -1;
                        for (size_t i = 0; i < paths.size(); ++i) {
                            const std::wstring& item = paths[i];
                            const auto it = index_by_path.find(path_fold_key(item));
                            Track track;
                            bool ok = false;
                            if (is_youtube_track_path(item)) {
                                const auto yt = youtube_tracks.find(item);
                                if (yt != youtube_tracks.end()) {
                                    track = yt->second;
                                    ok = true;
                                }
                            } else if (it != index_by_path.end() && snapshot &&
                                       it->second < snapshot->size()) {
                                track = (*snapshot)[it->second];
                                ok = true;
                            } else {
                                ok = inspect_audio_file(item, -1, track);
                            }
                            if (!ok)
                                continue;
                            if (static_cast<int>(i) == current)
                                mapped_current = static_cast<int>(items.size());
                            items.push_back(std::move(track));
                        }
                        std::wstring restore_path;
                        if (!items.empty()) {
                            if (mapped_current < 0)
                                mapped_current = std::min(
                                    current, static_cast<int>(items.size()) - 1);
                            restore_path =
                                items[static_cast<size_t>(mapped_current)].path;
                        }
                        std::lock_guard<std::mutex> lock(state->m);
                        state->items = std::move(items);
                        state->mapped_current = mapped_current;
                        state->restore_path = std::move(restore_path);
                        state->restore_sec = restore_sec;
                        state->done = true;
                    });
            }
            if (restored && queue_.current()) {
                restore_position_path_ = queue_.current()->path;
                restore_position_sec_ = session.position_sec;
            }
            apply_restored_origin(session);
        } else if (loaded_session && !session.tracks.empty()) {
            int current = session.current_index;
            if (current < 0 || current >= static_cast<int>(session.tracks.size()))
                current = 0;
            bool restored_from_snapshot = false;
            // Legacy session format: reuse the library snapshot when every
            // restored path still exists there.
            if (const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
                snapshot && !snapshot->empty()) {
                std::unordered_map<std::wstring, uint32_t> index_by_path;
                index_by_path.reserve(snapshot->size() * 2 + 8);
                for (size_t i = 0; i < snapshot->size(); ++i) {
                    index_by_path.emplace(path_fold_key((*snapshot)[i].path),
                                          static_cast<uint32_t>(i));
                }
                std::vector<uint32_t> indices;
                indices.reserve(session.tracks.size());
                bool all_found = true;
                for (const Track& track : session.tracks) {
                    const auto it = index_by_path.find(path_fold_key(track.path));
                    if (it == index_by_path.end()) {
                        all_found = false;
                        break;
                    }
                    indices.push_back(it->second);
                }
                if (all_found) {
                    queue_.set_snapshot_items(snapshot, indices, current);
                    restored_from_snapshot = true;
                }
            }
            if (!restored_from_snapshot)
                queue_.set_items(std::move(session.tracks), current);
            if (queue_.current()) {
                restore_position_path_ = queue_.current()->path;
                restore_position_sec_ = session.position_sec;
            }
            apply_restored_origin(session);
        }
    }
    // DEV instances are for parallel testing: always start near-silent so a
    // stray play is never heard over the installed app.
    if (lm_dev_mode())
        settings_.volume = 1;
    player_.set_volume(volume_gain_from_percent(settings_.volume, settings_.log_volume));
    player_.set_fade_ms(settings_.fade_enabled ? settings_.fade_seconds * 1000 : 0);
    volume_before_mute_ = settings_.volume > 0 ? settings_.volume : kVolumeDefault;

    build_radio_catalog_tracks();
    if (settings_.explorer_view)
        reset_explorer_location();
    recompute_view();
    lightapo_ = lightapo_query();
    // DEV runs beside the installed app: LightLink state/commands are shared
    // under one key, so a DEV instance must not publish or consume them.
    lightlink_ready_ = !lm_dev_mode() && lightlink_init("music") != 0;

    main_window_.create(this, instance_);
    if (!main_window_.hwnd())
        return false;
    apply_window_theme(main_window_.hwnd(), theme_);
    apply_rounded_corners(main_window_.hwnd());
    main_window_.on_view_changed(false, true);

    apply_tray_visibility();
    if (settings_.shortcut_start_menu)
        shell_integration::apply_shortcut(true, true);
    if (settings_.shortcut_desktop)
        shell_integration::apply_shortcut(false, true);
    shell_integration::ensure_openwith_registration();
    if (!lm_dev_mode()) {
        // Installer opt-in: seed default associations on first launch
        // after install (flag dropped by setup, consumed once here). The
        // flag file cannot be deleted unelevated under Program Files, so
        // consumption is also recorded in HKCU (writable unelevated);
        // without it the seed would re-assert defaults on every launch.
        const std::wstring seed_flag = join_path(exe_dir(), L"seed-associations.flag");
        bool already_seeded = false;
        if (HKEY key = nullptr; RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\LightMusic", 0,
                                              KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
            DWORD value = 0;
            DWORD size = sizeof(value);
            already_seeded =
                RegQueryValueExW(key, L"AssocSeeded", nullptr, nullptr,
                                 reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS &&
                value != 0;
            RegCloseKey(key);
        }
        if (!already_seeded && file_exists(seed_flag)) {
            DeleteFileW(seed_flag.c_str()); // best effort (may need elevation)
            shell_integration::seed_file_associations();
            if (HKEY key = nullptr; RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\LightMusic", 0,
                                                    nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                                                    nullptr) == ERROR_SUCCESS) {
                DWORD value = 1;
                RegSetValueExW(key, L"AssocSeeded", 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&value), sizeof(value));
                RegCloseKey(key);
            }
            lm_log(L"app", L"first-launch file associations seeded");
        }
        // Same one-time installer moment: seed the curated default YouTube
        // playlists into existing profiles too (separate HKCU marker, so it
        // runs once even though AssocSeeded was consumed by an older build).
        bool mtv_seeded = false;
        if (HKEY key = nullptr; RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\LightMusic", 0,
                                              KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
            DWORD value = 0;
            DWORD size = sizeof(value);
            mtv_seeded =
                RegQueryValueExW(key, L"MTVPlaylistsSeeded", nullptr, nullptr,
                                 reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS &&
                value != 0;
            RegCloseKey(key);
        }
        if (!mtv_seeded && file_exists(seed_flag)) {
            if (seed_default_youtube_playlists(youtube_playlists_) > 0)
                main_window_.on_saved_playlists_changed();
            if (HKEY key = nullptr; RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\LightMusic", 0,
                                                    nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                                                    nullptr) == ERROR_SUCCESS) {
                DWORD value = 1;
                RegSetValueExW(key, L"MTVPlaylistsSeeded", 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&value), sizeof(value));
                RegCloseKey(key);
            }
        }
    }
    // DEV registers no global media keys: the installed app keeps owning
    // play/pause/next/prev (Windows media controls included) while the
    // sandbox runs beside it for testing.
    if (!lm_dev_mode()) {
        if (HWND hwnd = main_window_.hwnd()) {
            RegisterHotKey(hwnd, kHotkeyPlayPause, MOD_NOREPEAT, VK_MEDIA_PLAY_PAUSE);
            RegisterHotKey(hwnd, kHotkeyNext, MOD_NOREPEAT, VK_MEDIA_NEXT_TRACK);
            RegisterHotKey(hwnd, kHotkeyPrev, MOD_NOREPEAT, VK_MEDIA_PREV_TRACK);
        }
        g_volume_wheel_owner = this;
        g_volume_wheel_hook = SetWindowsHookExW(WH_MOUSE_LL, volume_wheel_hook_proc,
                                                GetModuleHandleW(nullptr), 0);
        if (!g_volume_wheel_hook)
            g_volume_wheel_owner = nullptr;
    }
    SetTimer(main_window_.hwnd(), kTickTimerId, kTickIntervalMs, nullptr);
    initialized_ = true;

    if (!settings_.library_roots.empty() || !settings_.imported_files.empty())
        rescan();

    if (!start_minimized && !silent_)
        main_window_.show(settings_.window_maximized);
    update_taskbar_buttons(true);
    return true;
}

void App::shutdown()
{
    if (initialized_) {
        save_window_state();
        save_settings_now();
        save_session_now();
        // Window first, then detach (never join) background threads: a
        // worker stuck in network/file I/O must not block process exit.
        if (main_window_.hwnd()) {
            UnregisterHotKey(main_window_.hwnd(), kHotkeyPlayPause);
            UnregisterHotKey(main_window_.hwnd(), kHotkeyNext);
            UnregisterHotKey(main_window_.hwnd(), kHotkeyPrev);
            if (g_volume_wheel_hook) {
                UnhookWindowsHookEx(g_volume_wheel_hook);
                g_volume_wheel_hook = nullptr;
            }
            g_volume_wheel_owner = nullptr;
            KillTimer(main_window_.hwnd(), kTickTimerId);
            if (tray_.added())
                tray_.remove();
            main_window_.destroy();
        }
        if (tray_.added())
            tray_.remove();
        taskbar_buttons_.shutdown();
        scan_cancel_.store(true);
        scan_pending_ = false;
        if (scan_thread_.joinable())
            scan_thread_.detach();
        scan_active_ = false;
        youtube_cancel_active_processes();
        abort_pending_audio_opens();
        cancel_pending_playback();
        initialized_ = false;
    }
    abandon_session_restore();
    window_destroyed_ = true;
}

void App::request_quit()
{
    if (quitting_)
        return;
    quitting_ = true;
    lm_log(L"app", L"quit requested");
    save_window_state();
    save_settings_now();
    save_session_now();
    abandon_session_restore();
    // Never join a thread that might be stuck in network/file I/O: cancel
    // and detach instead. The window dies first; process exit reclaims the
    // rest. Quit must complete under every circumstance.
    scan_cancel_.store(true);
    scan_pending_ = false;
    if (scan_thread_.joinable())
        scan_thread_.detach();
    scan_active_ = false;
    youtube_cancel_active_processes();
    abort_pending_audio_opens();
    cancel_pending_playback();
    taskbar_buttons_.shutdown();
    if (main_window_.hwnd())
        KillTimer(main_window_.hwnd(), kTickTimerId);
    if (tray_.added())
        tray_.remove();
    if (main_window_.hwnd())
        main_window_.destroy();
    // The window is gone; exit now. Waiting for player/scan threads could
    // hang forever on a stuck network read (see ~Player: detach + leak).
    // TerminateProcess, not ExitProcess: everything is already saved, and
    // ExitProcess runs DLL teardown that can hang on threads cut mid-flight,
    // leaving a windowless zombie that blocks the next launch (single-
    // instance check in main.cpp).
    TerminateProcess(GetCurrentProcess(), 0);
}

void App::on_main_destroyed()
{
    window_destroyed_ = true;
    PostQuitMessage(0);
}

void App::on_close_requested()
{
    if (quitting_)
        return;
    if (settings_.close_to_tray) {
        save_window_state();
        save_settings_now();
        save_session_now();
        taskbar_buttons_.shutdown();
        main_window_.hide();
    } else {
        request_quit();
    }
}

void App::show_main()
{
    if (quitting_)
        return;
    if (silent_) {
        // Leaving --silent startup: restore the tray and republish visible=1.
        silent_ = false;
        apply_tray_visibility();
        last_lightlink_publish_ms_ = 0;
    }
    main_window_.show();
    taskbar_buttons_.shutdown();
    update_taskbar_buttons(true);
}

void App::on_window_moved_or_resized()
{
    save_window_state();
    save_settings_now();
}

void App::save_window_state()
{
    const HWND hwnd = main_window_.hwnd();
    if (!hwnd)
        return;
    if (IsZoomed(hwnd)) {
        // Remember the maximized state while keeping the last normal rect.
        settings_.window_maximized = true;
        return;
    }
    if (IsIconic(hwnd))
        return;
    settings_.window_maximized = false;
    const RECT r = main_window_.window_rect();
    if (r.right <= r.left || r.bottom <= r.top)
        return;
    settings_.window_x = r.left;
    settings_.window_y = r.top;
    settings_.window_w = r.right - r.left;
    settings_.window_h = r.bottom - r.top;
}

void App::save_settings_now()
{
    save_settings(settings_);
}

float App::replaygain_linear_gain(const Track& track)
{
    if (!settings_.replaygain_enabled)
        return 1.0f;
    const AppSettings& s = settings_;
    double db = 0.0;
    bool have = false;
    if (s.replaygain_use_tags) {
        if (s.replaygain_album_source && track.has_replaygain_album) {
            db = track.replaygain_album_gain_db + s.replaygain_preamp_tags_db;
            have = true;
        } else if (track.has_replaygain_track) {
            db = track.replaygain_track_gain_db + s.replaygain_preamp_tags_db;
            have = true;
        }
    }
    if (!have && s.replaygain_analyse_on_fly) {
        // YouTube tracks resolve to their cached m4a for analysis; the cache
        // and pending set stay keyed by the stable track path.
        const std::wstring analysis_path = resolved_play_path(track);
        const bool analysable =
            !analysis_path.empty() && !is_youtube_track_path(analysis_path);
        auto it = rg_analysis_cache_.find(track.path);
        if (it == rg_analysis_cache_.end() && analysable) {
            if (!rg_analysis_state_)
                rg_analysis_state_ = std::make_shared<RgAnalysisState>();
            bool request = false;
            {
                std::lock_guard<std::mutex> lock(rg_analysis_state_->mutex);
                request = rg_analysis_state_->pending.insert(track.path).second;
            }
            if (request) {
                const std::shared_ptr<RgAnalysisState> state = rg_analysis_state_;
                const std::wstring key = track.path;
                std::thread([state, key, analysis_path]() {
                    const double analysed = analyse_track_gain_db(analysis_path);
                    std::lock_guard<std::mutex> lock(state->mutex);
                    if (std::isnan(analysed))
                        state->pending.erase(key);
                    else
                        state->results.emplace_back(key, analysed);
                }).detach();
            }
        }
        if (it != rg_analysis_cache_.end()) {
            db = it->second + s.replaygain_preamp_analyse_db;
            have = true;
        }
    }
    if (!have)
        db = s.replaygain_default_db;
    return static_cast<float>(std::clamp(db_to_linear(db), 0.0, 8.0));
}

void App::apply_audio_settings()
{
    player_.set_volume(volume_gain_from_percent(settings_.volume, settings_.log_volume));
    player_.set_fade_ms(settings_.fade_enabled ? settings_.fade_seconds * 1000 : 0);
    if (radio_active_) {
        // Streams have no tags and cannot be analysed on the fly; use the
        // ReplayGain default value instead of a stale queue track's gain.
        const float gain = settings_.replaygain_enabled
                               ? static_cast<float>(
                                     std::clamp(db_to_linear(settings_.replaygain_default_db), 0.0, 8.0))
                               : 1.0f;
        player_.set_track_gain(gain);
        return;
    }
    if (const Track* current = queue_.current())
        player_.set_track_gain(replaygain_linear_gain(*current));
    else
        player_.set_track_gain(1.0f);
}

void App::drain_replaygain_results()
{
    if (!rg_analysis_state_)
        return;
    std::vector<std::pair<std::wstring, double>> ready;
    {
        std::lock_guard<std::mutex> lock(rg_analysis_state_->mutex);
        if (rg_analysis_state_->results.empty())
            return;
        ready.swap(rg_analysis_state_->results);
        for (const auto& item : ready)
            rg_analysis_state_->pending.erase(item.first);
    }
    const Track* current = queue_.current();
    bool affects_current = false;
    for (const auto& item : ready) {
        rg_analysis_cache_[item.first] = item.second;
        if (current && current->path == item.first)
            affects_current = true;
    }
    if (affects_current && settings_.replaygain_enabled && settings_.replaygain_analyse_on_fly)
        apply_audio_settings();
}

void App::show_options_dialog()
{
    HWND hwnd = main_window_.hwnd();
    if (!hwnd)
        return;
    if (HWND existing =
            FindWindowW(lm_dev_mode() ? L"LightMusic-DEV.OptionsWindow"
                                      : L"LightMusic.OptionsWindow",
                        nullptr)) {
        ShowWindow(existing, SW_SHOWNORMAL);
        SetForegroundWindow(existing);
        return;
    }
    auto on_change = [this, hwnd](const AppSettings& next) {
        const AppSettings old = settings_;
        settings_ = next;
        save_settings_now();
        if (old.theme_mode != next.theme_mode) {
            theme_ = load_theme(settings_.theme_mode);
            apply_window_theme(hwnd, theme_);
            main_window_.apply_themed_icons(theme_);
            update_tray_icon();
            if (taskbar_buttons_.initialized())
                update_taskbar_buttons(true);
            main_window_.invalidate_all();
        }
        if (old.zoom_percent != next.zoom_percent)
            main_window_.on_font_scale_changed();
        if (old.sort_numbered_first != next.sort_numbered_first) {
            text_set_numbered_first(settings_.sort_numbered_first);
            sort_saved_playlists();
            recompute_view();
            if (settings_.explorer_view)
                recompute_explorer_entries();
            main_window_.on_sort_mode_changed();
        }
        if (old.tray_enabled != next.tray_enabled)
            apply_tray_visibility();
        if (old.cue_import_mode != next.cue_import_mode)
            rescan(); // segment expansion changes with the mode
        if (old.autoplay_youtube && !next.autoplay_youtube) {
            clear_autoplay_recommendations(); // OFF drops pending recommendations
            main_window_.on_queue_changed();
        }
        const bool audio_changed =
            old.log_volume != next.log_volume || old.fade_enabled != next.fade_enabled ||
            old.fade_seconds != next.fade_seconds ||
            old.replaygain_enabled != next.replaygain_enabled ||
            old.replaygain_default_db != next.replaygain_default_db ||
            old.replaygain_analyse_on_fly != next.replaygain_analyse_on_fly ||
            old.replaygain_preamp_analyse_db != next.replaygain_preamp_analyse_db ||
            old.replaygain_use_tags != next.replaygain_use_tags ||
            old.replaygain_preamp_tags_db != next.replaygain_preamp_tags_db ||
            old.replaygain_album_source != next.replaygain_album_source;
        if (audio_changed)
            apply_audio_settings();
    };
    ::show_options_dialog(hwnd, theme_, main_window_.fonts(), main_window_.dpi(), settings_,
                          on_change);
}

void App::on_system_theme_changed()
{
    const Theme next = load_theme(settings_.theme_mode);
    if (theme_.dark == next.dark && theme_.accent == next.accent)
        return;
    theme_ = next;
    apply_window_theme(main_window_.hwnd(), theme_);
    main_window_.apply_themed_icons(theme_);
    update_tray_icon();
    if (taskbar_buttons_.initialized())
        update_taskbar_buttons(true);
    main_window_.invalidate_all();
}

void App::on_taskbar_created()
{
    if (!main_window_.hwnd())
        return;
    apply_tray_visibility();
    if (main_window_.is_visible()) {
        taskbar_buttons_.shutdown();
        update_taskbar_buttons(true);
    }
}

void App::on_taskbar_command(int id)
{
    switch (id) {
    case TaskbarButtons::kIdPrevious: prev_track(); break;
    case TaskbarButtons::kIdPlayPause: toggle_play_pause(); break;
    case TaskbarButtons::kIdNext: next_track(); break;
    default: break;
    }
    update_taskbar_buttons();
}

void App::update_taskbar_buttons(bool force)
{
    HWND hwnd = main_window_.hwnd();
    if (!hwnd || !IsWindow(hwnd))
        return;
    if (!taskbar_buttons_.initialized()) {
        if (!main_window_.is_visible())
            return;
        const uint64_t now_ms = GetTickCount64();
        if (last_taskbar_init_ms_ != 0 && now_ms - last_taskbar_init_ms_ < 5000)
            return;
        last_taskbar_init_ms_ = now_ms;
        const int dpi = static_cast<int>(GetDpiForWindow(hwnd));
        const int icon_size = std::max(12, MulDiv(16, dpi > 0 ? dpi : 96, 96));
        if (!taskbar_buttons_.init(hwnd, theme_.text, icon_size))
            return;
        force = true;
    }
    const PlayerFastInfo info = player_.info_fast();
    const bool has_queue = !queue_.empty();
    const bool playing = info.state == PlayerState::Playing;
    taskbar_buttons_.update(has_queue, playing, theme_.text, force);
}

void App::report_status_error(const std::wstring& message)
{
    status_note_.clear();
    status_error_ = message;
    main_window_.invalidate_transport();
    main_window_.on_playback_changed();
}

// ---------------------------------------------------------------------------
// LightAPO, shell helpers, drag and drop
// ---------------------------------------------------------------------------

std::wstring App::lightapo_chip_text() const
{
    if (!lightapo_.installed)
        return std::wstring();
    std::wstring text = L"LightAPO \u00B7 ";
    if (!lightapo_.eq_enabled) {
        text += L"EQ Off";
        return text;
    }
    text += L"EQ On";
    if (!lightapo_.preset.empty())
        text += L" \u00B7 " + lightapo_.preset;
    return text;
}

void App::open_lightapo()
{
    if (!lightapo_.installed)
        return;
    lightapo_open();
}

void App::reveal_in_explorer(const std::wstring& path)
{
    reveal_path(path);
}

void App::copy_to_clipboard(const std::wstring& text)
{
    if (!main_window_.hwnd())
        return;
    if (!OpenClipboard(main_window_.hwnd()))
        return;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (mem) {
        void* ptr = GlobalLock(mem);
        if (ptr) {
            std::memcpy(ptr, text.c_str(), bytes);
            GlobalUnlock(mem);
        }
        if (!SetClipboardData(CF_UNICODETEXT, mem))
            GlobalFree(mem);
    }
    CloseClipboard();
}

void App::show_drop_status(const std::wstring& message)
{
    status_error_ = message;
    main_window_.invalidate_transport();
}

void App::refresh_lightapo(bool force)
{
    const LightApoStatus status = lightapo_query();
    const bool changed = status.installed != lightapo_.installed ||
                         status.running != lightapo_.running ||
                         status.eq_enabled != lightapo_.eq_enabled ||
                         status.preset != lightapo_.preset || status.exe_path != lightapo_.exe_path;
    if (!changed && !force)
        return;
    lightapo_ = status;
    main_window_.invalidate_caption();
}
