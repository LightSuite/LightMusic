#include "app.h"
#include "app_icon.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "themed_menu.h"
#include "tray_panel.h"
#include "session_store.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <limits>
#include <random>
#include <unordered_map>
#include <unordered_set>

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "cache.h"
#include "core/profile.h"
#include "cue.h"
#include "decoder.h"
#include "decoder_internal.h"
#include "dialog_component.h"
#include "format.h"
#include "options_dialog.h"
#include "platform/profile_store.h"
#include "playlist_prompt.h"
#include "radio_browser.h"
#include "shell_integration.h"
#include "scan.h"
#include "storage.h"
#include "tags.h"
#include "text_fold.h"
#include "utf8.h"
#include "win_foreground.h"
#include "youtube_ytdlp.h"

namespace {

constexpr UINT_PTR kTickTimerId = 1;
constexpr UINT kTickIntervalMs = 100;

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

using SearchResultCache = std::vector<std::pair<std::wstring, std::vector<Track>>>;

const std::vector<Track>* find_search_cache(const SearchResultCache& cache,
                                            const std::wstring& query)
{
    for (const auto& entry : cache) {
        if (entry.first == query)
            return &entry.second;
    }
    return nullptr;
}

void store_search_cache(SearchResultCache& cache, const std::wstring& query,
                        const std::vector<Track>& results)
{
    for (size_t i = 0; i < cache.size(); ++i) {
        if (cache[i].first == query) {
            cache[i].second = results;
            return;
        }
    }
    cache.insert(cache.begin(), { query, results });
    if (cache.size() > kLastSearchLimit)
        cache.resize(kLastSearchLimit);
}

// Same column flips sort direction; a new column starts ascending.
void toggle_sort_state(int& column, bool& descending, int next_column)
{
    if (column == next_column) {
        descending = !descending;
    } else {
        column = next_column;
        descending = false;
    }
}

TrackSortKey explorer_sort_key(int column)
{
    // Explorer now shares the Library column order (# Title Artist Album
    // Duration Format Bitrate Size Path).
    switch (column) {
    case 1: return TrackSortKey::Title;
    case 2: return TrackSortKey::Artist;
    case 3: return TrackSortKey::Album;
    case 4: return TrackSortKey::Duration;
    case 5: return TrackSortKey::Format;
    case 6: return TrackSortKey::Bitrate;
    case 7: return TrackSortKey::Size;
    case 8: return TrackSortKey::Path;
    case 0:
    default:
        return TrackSortKey::Title;
    }
}

TrackSortKey playlist_sort_key(int column)
{
    switch (column) {
    case 2: return TrackSortKey::Artist;
    case 3: return TrackSortKey::Album;
    case 4: return TrackSortKey::Duration;
    case 5: return TrackSortKey::Format;
    case 1:
    default:
        return TrackSortKey::Title;
    }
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

// Slider percent (0..100, 5-step) to linear gain. Logarithmic mode uses a
// square law so low slider positions stay finely controllable.
float volume_gain_from_percent(int percent, bool logarithmic)
{
    const float t = static_cast<float>(std::clamp(percent, 0, 100)) / 100.0f;
    return logarithmic ? t * t : t;
}

double db_to_linear(double db)
{
    return std::pow(10.0, db / 20.0);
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

void reveal_path(const std::wstring& path)
{
    if (path.empty())
        return;
    const std::wstring params = L"/select,\"" + path + L"\"";
    ShellExecuteW(nullptr, nullptr, L"explorer.exe", params.c_str(), nullptr, SW_SHOWNORMAL);
}

} // namespace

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

// ---------------------------------------------------------------------------
// TrackRowModel
// ---------------------------------------------------------------------------

size_t App::row_count() const
{
    if (view_mode_ == ViewMode::CollectionList)
        return list_entries_.size();
    if (view_mode_ == ViewMode::SmartList)
        return smart_list_groups_.size();
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_))
        return explorer_entries_.size();
    return visible_.size();
}

const Track& App::row_track(size_t row) const
{
    static const Track empty;
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        const Track* track = explorer_track_at(row);
        return track ? *track : empty;
    }
    if (row >= visible_.size())
        return empty;
    const uint32_t index = visible_[row];
    const std::vector<Track>& tracks = active_tracks();
    if (index >= tracks.size())
        return empty;
    return tracks[index];
}

const std::vector<Track>& App::active_tracks() const
{
    if (view_mode_ == ViewMode::SavedPlaylist)
        return playlist_library_.tracks();
    if (view_mode_is_smart(view_mode_))
        return smart_library_.tracks();
    if (view_mode_ == ViewMode::Radio) {
        if (radio_view_user_)
            return radio_user_tracks_;
        if (!radio_view_group_id_.empty())
            return radio_group_tracks_;
        return radio_default_tracks_;
    }
    if (view_mode_ == ViewMode::RadioSearch)
        return radio_search_tracks_;
    if (view_mode_ == ViewMode::YouTubePlaylist)
        return youtube_library_.tracks();
    if (view_mode_ == ViewMode::YouTubeSearch)
        return youtube_search_tracks_;
    if (view_mode_ == ViewMode::Recommended)
        return recommended_view_tracks_;
    return library_.tracks();
}

std::shared_ptr<const std::vector<Track>> App::active_snapshot() const
{
    if (view_mode_ == ViewMode::SavedPlaylist)
        return playlist_library_.snapshot();
    if (view_mode_is_smart(view_mode_))
        return smart_library_.snapshot();
    if (view_mode_ == ViewMode::YouTubePlaylist)
        return youtube_library_.snapshot();
    if (view_mode_ == ViewMode::YouTubeSearch || view_mode_ == ViewMode::RadioSearch ||
        view_mode_ == ViewMode::Recommended)
        return nullptr;
    return library_.snapshot();
}

bool App::row_is_current(size_t row) const
{
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_))
        return explorer_row_is_current(row);
    return static_cast<int>(row) == current_row_;
}

const ExplorerEntry& App::explorer_entry(size_t row) const
{
    static const ExplorerEntry empty;
    if (row >= explorer_entries_.size())
        return empty;
    return explorer_entries_[row];
}

const Track* App::explorer_track_at(size_t row) const
{
    if (row >= explorer_entries_.size())
        return nullptr;
    const ExplorerEntry& entry = explorer_entries_[row];
    if (entry.is_folder)
        return nullptr;
    const std::vector<Track>& tracks = library_.tracks();
    if (entry.track_index >= tracks.size())
        return nullptr;
    return &tracks[entry.track_index];
}

bool App::explorer_row_is_current(size_t row) const
{
    if (row >= explorer_entries_.size())
        return false;
    const ExplorerEntry& entry = explorer_entries_[row];
    if (entry.is_folder)
        return false;
    const Track* current = active_playback_track();
    return current && current->path == entry.full_path;
}

bool App::explorer_top_level() const
{
    return explorer_root_.empty();
}

bool App::row_is_queue() const
{
    return false;
}

bool App::row_is_dimmed(size_t row) const
{
    if ((view_mode_ != ViewMode::Radio && view_mode_ != ViewMode::RadioSearch) ||
        row >= visible_.size())
        return false;
    const uint32_t index = visible_[row];
    const std::vector<Track>& tracks = active_tracks();
    if (index >= tracks.size())
        return false;
    return radio_failed_urls_.find(tracks[index].path) != radio_failed_urls_.end();
}

bool App::row_is_liked(size_t row) const
{
    const Track& track = row_track(row);
    if (track.path.empty())
        return false;
    // In YouTube playlist search, the row action is Save Playlist: the check
    // means the playlist already lives in the YouTube sidebar, not liked songs.
    if (view_mode_ == ViewMode::YouTubeSearch &&
        youtube_search_kind_ == YouTubeSearchKind::Playlists) {
        return youtube_playlist_index_for_url(track.path) >= 0;
    }
    return is_track_liked(track);
}

int App::youtube_playlist_index_for_url(const std::wstring& url) const
{
    if (url.empty())
        return -1;
    const YouTubeUrlInfo info = parse_youtube_url(url);
    if (!info.valid || info.playlist_id.empty())
        return -1;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == info.playlist_id)
            return static_cast<int>(i);
    }
    return -1;
}

namespace {

// Allocation-free case-insensitive http(s) prefix check (called per visible
// row per repaint; the previous to_lower_ascii copy allocated per row).
bool starts_with_http_ci(const std::wstring& s)
{
    auto eq = [](const wchar_t* p, const wchar_t* lit, size_t n) {
        for (size_t i = 0; i < n; ++i) {
            wchar_t a = p[i];
            if (a >= L'A' && a <= L'Z')
                a = static_cast<wchar_t>(a - L'A' + L'a');
            if (a != lit[i])
                return false;
        }
        return true;
    };
    return (s.size() >= 7 && eq(s.data(), L"http://", 7)) ||
           (s.size() >= 8 && eq(s.data(), L"https://", 8));
}

} // namespace

std::wstring App::radio_artwork_key(const Track& track) const
{
    if (starts_with_http_ci(track.path)) {
        if (track.title.empty() && track.radio_homepage.empty() && track.artwork_url.empty())
            return std::wstring();
        return radio_station_artwork_path(track.title, track.path, track.radio_homepage,
                                          track.artwork_url);
    }
    if (track.artwork_url.empty())
        return std::wstring();
    return radio_logo_artwork_path(track.artwork_url);
}

std::wstring App::track_artwork_path(const Track& track) const
{
    if (const std::wstring logo = radio_artwork_key(track); !logo.empty())
        return logo;
    if (track.path.empty())
        return std::wstring();
    // YouTube tracks keep their synthetic "youtube:<videoId>" path: the
    // artwork cache resolves it to the downloaded thumbnail on a worker.
    if (starts_with_http_ci(track.path))
        return std::wstring();
    return track.path;
}

std::wstring App::row_artwork_path(size_t row) const
{
    return track_artwork_path(row_track(row));
}

bool App::is_track_liked(const Track& track) const
{
    if (track.path.empty())
        return false;

    // Liked membership is queried for every visible row on every repaint.
    // The previous implementation rescanned all liked tracks (recomputing
    // path_fold_key with allocations) per row. Cache folded keys in sets,
    // keyed by a stamp over the liked collections (sizes + path hashes);
    // any mutation of those collections changes the stamp and rebuilds.
    const auto mix = [](uint64_t h, uint64_t v) {
        h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    };
    const std::hash<std::wstring> hash_str;
    uint64_t stamp = 1469598103934665603ULL;
    const int liked_index = find_saved_playlist(kLikedSongsName);
    const bool has_liked = liked_index >= 0 &&
                           static_cast<size_t>(liked_index) < saved_playlists_.size();
    if (has_liked) {
        const auto& tracks = saved_playlists_[static_cast<size_t>(liked_index)].tracks;
        stamp = mix(stamp, tracks.size());
        for (const Track& liked : tracks)
            stamp = mix(stamp, hash_str(liked.path));
    }
    stamp = mix(stamp, settings_.user_radios.size());
    for (const UserRadio& radio : settings_.user_radios)
        stamp = mix(stamp, hash_str(radio.url));
    const YouTubePlaylist* yt_liked = nullptr;
    for (const YouTubePlaylist& playlist : youtube_playlists_) {
        if (playlist.id == kYouTubeLikedPlaylistId) {
            yt_liked = &playlist;
            break;
        }
    }
    if (yt_liked) {
        stamp = mix(stamp, yt_liked->entries.size());
        for (const YouTubeEntry& entry : yt_liked->entries)
            stamp = mix(stamp, hash_str(entry.id));
    }
    if (!liked_cache_built_ || stamp != liked_cache_stamp_) {
        liked_cache_stamp_ = stamp;
        liked_cache_built_ = true;
        liked_path_keys_.clear();
        liked_radio_keys_.clear();
        liked_youtube_ids_.clear();
        if (has_liked) {
            for (const Track& liked : saved_playlists_[static_cast<size_t>(liked_index)].tracks)
                liked_path_keys_.insert(path_fold_key(liked.path));
        }
        for (const UserRadio& radio : settings_.user_radios)
            liked_radio_keys_.insert(path_fold_key(radio.url));
        if (yt_liked) {
            for (const YouTubeEntry& entry : yt_liked->entries)
                liked_youtube_ids_.insert(entry.id);
        }
    }

    if (is_youtube_track_path(track.path)) {
        const std::wstring id = youtube_video_id_from_path(track.path);
        return liked_youtube_ids_.find(id) != liked_youtube_ids_.end();
    }
    const std::wstring key = path_fold_key(track.path);
    if (starts_with_http_ci(track.path))
        return liked_radio_keys_.find(key) != liked_radio_keys_.end();
    return liked_path_keys_.find(key) != liked_path_keys_.end();
}

bool App::radio_failed(const std::wstring& url) const
{
    return radio_failed_urls_.find(url) != radio_failed_urls_.end();
}

void App::build_radio_catalog_tracks()
{
    radio_default_tracks_.clear();
    const std::vector<RadioCategory>& catalog = radio_catalog();
    for (const RadioCategory& category : catalog) {
        for (const RadioStation& station : category.stations) {
            Track track;
            track.path = station.url;
            track.title = station.name;
            track.format_ext = station.format;
            track.artwork_url = station.favicon;
            radio_default_tracks_.push_back(std::move(track));
        }
    }
    rebuild_user_radio_tracks();
}

void App::rebuild_user_radio_tracks()
{
    radio_user_tracks_.clear();
    radio_user_tracks_.reserve(settings_.user_radios.size());
    for (const UserRadio& radio : settings_.user_radios) {
        if (radio.name.empty() || radio.url.empty())
            continue;
        Track track;
        track.path = radio.url;
        track.title = radio.name;
        track.format_ext = radio.format.empty() ? L"mp3" : radio.format;
        track.artwork_url = radio.favicon;
        track.radio_homepage = radio.homepage;
        radio_user_tracks_.push_back(std::move(track));
    }
}

void App::mark_radio_failed(const std::wstring& url)
{
    if (!url.empty())
        radio_failed_urls_.insert(url);
}

void App::clear_radio_failed(const std::wstring& url)
{
    if (!url.empty())
        radio_failed_urls_.erase(url);
}

int App::row_number(size_t row) const
{
    const Track* track = nullptr;
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        track = explorer_track_at(row);
    } else if (row < visible_.size()) {
        const uint32_t index = visible_[row];
        const std::vector<Track>& tracks = active_tracks();
        if (index < tracks.size())
            track = &tracks[index];
    }
    // The tag number only means something inside a single album;
    // everywhere else (All Tracks, mixed lists) # is list position.
    if (!track || track->track_no == 0 || view_mode_ != ViewMode::SmartAlbum)
        return static_cast<int>(row) + 1;
    return static_cast<int>(track->track_no);
}

size_t App::queue_size() const
{
    return queue_.size();
}

const Track* App::queue_track(size_t index) const
{
    return queue_.track_at(index);
}

std::vector<int> App::queue_playback_order() const
{
    const std::vector<int>& order = queue_.order();
    if (order.size() == queue_.size())
        return order;
    std::vector<int> identity(queue_.size());
    for (size_t i = 0; i < identity.size(); ++i)
        identity[i] = static_cast<int>(i);
    return identity;
}

int App::queue_current_index() const
{
    return queue_.current_index();
}

bool App::queue_row_is_liked(size_t index) const
{
    const Track* track = queue_.track_at(index);
    return track && is_track_liked(*track);
}

const Track* App::visible_track(int row) const
{
    if (view_mode_ == ViewMode::SmartList)
        return nullptr; // group rows are not tracks
    if (row < 0 || static_cast<size_t>(row) >= row_count())
        return nullptr;
    if (settings_.explorer_view)
        return explorer_track_at(static_cast<size_t>(row));
    return &row_track(static_cast<size_t>(row));
}

std::wstring App::visible_path(int row) const
{
    if (row < 0 || static_cast<size_t>(row) >= row_count())
        return std::wstring();
    if (settings_.explorer_view)
        return explorer_entries_[static_cast<size_t>(row)].full_path;
    const Track* t = visible_track(row);
    return t ? t->path : std::wstring();
}

int App::find_visible_row_by_path(const std::wstring& path) const
{
    if (path.empty())
        return -1;
    const size_t count = row_count();
    if (settings_.explorer_view) {
        for (size_t r = 0; r < count; ++r) {
            if (path_equals(explorer_entries_[r].full_path, path))
                return static_cast<int>(r);
        }
        return -1;
    }
    for (size_t r = 0; r < count; ++r) {
        if (row_track(r).path == path)
            return static_cast<int>(r);
    }
    return -1;
}

namespace {
HHOOK g_volume_wheel_hook = nullptr;
std::atomic<HWND> g_volume_wheel_target{ nullptr };
HANDLE g_volume_wheel_thread = nullptr;
std::atomic<DWORD> g_volume_wheel_thread_id{ 0 };
HANDLE g_volume_wheel_ready = nullptr;
std::atomic<bool> g_volume_wheel_ok{ false };

// Global Ctrl+Alt+mouse-wheel volume shortcut. The low-level mouse hook runs on its own
// message-pumped thread: installing it on the UI thread made every physical wheel event in
// every app wait for LightMusic's UI queue (heavy scans/repaints stalled scrolling in Edge,
// OpenCode, etc.). Normal wheel events pass straight through; only Ctrl+Alt is consumed and
// forwarded asynchronously to the UI window.
LRESULT CALLBACK volume_wheel_hook_proc(int code, WPARAM wparam, LPARAM lparam)
{
    if (code == HC_ACTION && wparam == WM_MOUSEWHEEL) {
        const HWND target = g_volume_wheel_target.load(std::memory_order_acquire);
        if (target) {
            const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lparam);
            if (info) {
                const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                if (ctrl && alt) {
                    const int delta = static_cast<short>(HIWORD(info->mouseData));
                    if (delta != 0) {
                        PostMessageW(target, WM_APP_VOLUME_WHEEL,
                                     static_cast<WPARAM>(static_cast<short>(delta)), 0);
                        return 1;
                    }
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wparam, lparam);
}

DWORD WINAPI volume_wheel_thread_proc(LPVOID)
{
    MSG msg{};
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE);
    g_volume_wheel_thread_id.store(GetCurrentThreadId(), std::memory_order_release);
    g_volume_wheel_hook = SetWindowsHookExW(WH_MOUSE_LL, volume_wheel_hook_proc,
                                            GetModuleHandleW(nullptr), 0);
    g_volume_wheel_ok.store(g_volume_wheel_hook != nullptr, std::memory_order_release);
    if (g_volume_wheel_ready)
        SetEvent(g_volume_wheel_ready);
    if (!g_volume_wheel_hook)
        return 0;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    UnhookWindowsHookEx(g_volume_wheel_hook);
    g_volume_wheel_hook = nullptr;
    return 0;
}

void start_volume_wheel_hook(HWND target)
{
    if (g_volume_wheel_thread || !target)
        return;
    g_volume_wheel_target.store(target, std::memory_order_release);
    g_volume_wheel_thread_id.store(0, std::memory_order_relaxed);
    g_volume_wheel_ok.store(false, std::memory_order_release);
    g_volume_wheel_ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_volume_wheel_ready) {
        g_volume_wheel_target.store(nullptr, std::memory_order_release);
        return;
    }
    g_volume_wheel_thread = CreateThread(nullptr, 0, volume_wheel_thread_proc, nullptr, 0, nullptr);
    if (!g_volume_wheel_thread) {
        CloseHandle(g_volume_wheel_ready);
        g_volume_wheel_ready = nullptr;
        g_volume_wheel_target.store(nullptr, std::memory_order_release);
        return;
    }
    WaitForSingleObject(g_volume_wheel_ready, 2000);
    CloseHandle(g_volume_wheel_ready);
    g_volume_wheel_ready = nullptr;
    if (!g_volume_wheel_ok.load(std::memory_order_acquire)) {
        const DWORD tid = g_volume_wheel_thread_id.load(std::memory_order_acquire);
        if (tid)
            PostThreadMessageW(tid, WM_QUIT, 0, 0);
        WaitForSingleObject(g_volume_wheel_thread, 1000);
        CloseHandle(g_volume_wheel_thread);
        g_volume_wheel_thread = nullptr;
        g_volume_wheel_thread_id.store(0, std::memory_order_release);
        g_volume_wheel_target.store(nullptr, std::memory_order_release);
    }
}

void stop_volume_wheel_hook()
{
    g_volume_wheel_target.store(nullptr, std::memory_order_release);
    if (!g_volume_wheel_thread)
        return;
    const DWORD tid = g_volume_wheel_thread_id.load(std::memory_order_acquire);
    if (tid)
        PostThreadMessageW(tid, WM_QUIT, 0, 0);
    if (WaitForSingleObject(g_volume_wheel_thread, 1500) == WAIT_TIMEOUT)
        TerminateThread(g_volume_wheel_thread, 0);
    CloseHandle(g_volume_wheel_thread);
    g_volume_wheel_thread = nullptr;
    g_volume_wheel_thread_id.store(0, std::memory_order_release);
    g_volume_wheel_hook = nullptr;
    g_volume_wheel_ok.store(false, std::memory_order_release);
}
} // namespace

// ---------------------------------------------------------------------------
// Startup / shutdown
// ---------------------------------------------------------------------------

bool App::init(HINSTANCE instance, bool start_minimized, bool start_silent)
{
    lm_startup_mark(L"init begin");
    instance_ = instance;
    silent_ = start_silent;
    youtube_cleanup_temp();
    lm_startup_mark(L"youtube_cleanup_temp done");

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
    lm_startup_mark(L"init: settings+theme loaded");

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
    start_playlist_load_thread();
    lm_startup_mark(L"init: library cache loaded");

    // Fresh profile (no store file yet): seed the curated default playlists
    // shipped with the app alongside the built-in Liked Songs.
    const bool youtube_store_existed =
        file_exists(youtube_playlist_store_path());
    youtube_playlists_ = load_youtube_playlists();
    if (!youtube_store_existed)
        seed_default_youtube_playlists(youtube_playlists_);
    ensure_youtube_liked_playlist();
    ensure_youtube_home_playlist();
    restore_play_history_from_settings();
    youtube_egress_restore_state(settings_.youtube_egress_state);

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
                // Only YouTube queue entries that actually need restoring are
                // materialized from the playlist store (not the whole library).
                std::unordered_map<std::wstring, Track> youtube_tracks;
                {
                    std::unordered_set<std::wstring> needed;
                    for (const std::wstring& path : paths) {
                        if (is_youtube_track_path(path))
                            needed.insert(path);
                    }
                    if (!needed.empty()) {
                        for (const YouTubePlaylist& playlist : youtube_playlists_) {
                            for (const YouTubeEntry& entry : playlist.entries) {
                                std::wstring path = youtube_track_path(entry.id);
                                if (needed.erase(path) > 0)
                                    youtube_tracks.emplace(std::move(path),
                                                           youtube_entry_to_track(entry, playlist.title));
                                if (needed.empty())
                                    break;
                            }
                            if (needed.empty())
                                break;
                        }
                    }
                }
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

    lm_startup_mark(L"init: playlists+youtube+session restored");
    build_radio_catalog_tracks();
    if (settings_.explorer_view)
        reset_explorer_location();
    recompute_view();
    lm_startup_mark(L"init: view recomputed");
    lightapo_ = lightapo_query();
    // DEV runs beside the installed app: LightLink state/commands are shared
    // under one key, so a DEV instance must not publish or consume them.
    lightlink_ready_ = !lm_dev_mode() && lightlink_init("music") != 0;
    lm_startup_mark(L"init: lightapo+lightlink");

    main_window_.create(this, instance_);
    if (!main_window_.hwnd())
        return false;
    lm_startup_mark(L"init: window created");
    apply_window_theme(main_window_.hwnd(), theme_);
    apply_rounded_corners(main_window_.hwnd());
    main_window_.on_view_changed(false, true);
    lm_startup_mark(L"init: window view applied");

    apply_tray_visibility();
    if (settings_.shortcut_start_menu)
        shell_integration::apply_shortcut(true, true);
    if (settings_.shortcut_desktop)
        shell_integration::apply_shortcut(false, true);
    shell_integration::ensure_openwith_registration();
    bool seed_associations_after_show = false;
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
            if (HKEY key = nullptr; RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\LightMusic", 0,
                                                    nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                                                    nullptr) == ERROR_SUCCESS) {
                DWORD value = 1;
                RegSetValueExW(key, L"AssocSeeded", 0, REG_DWORD,
                               reinterpret_cast<const BYTE*>(&value), sizeof(value));
                RegCloseKey(key);
            }
            // Apply as one batch on a worker after the first frame is shown
            // so seeding never blocks startup/paint.
            seed_associations_after_show = true;
            lm_log(L"app", L"first-launch file association seed queued");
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
        start_volume_wheel_hook(main_window_.hwnd());
    }
    SetTimer(main_window_.hwnd(), kTickTimerId, kTickIntervalMs, nullptr);
    initialized_ = true;
    heap_trim_due_ms_ = GetTickCount64() + 3500;

    lm_startup_mark(L"init: tray+shell+hotkeys+timer done");
    if (!settings_.library_roots.empty() || !settings_.imported_files.empty())
        rescan();
    lm_startup_mark(L"init: rescan kicked");

    if (!start_minimized && !silent_)
        main_window_.show(settings_.window_maximized);
    if (seed_associations_after_show) {
        std::thread([]() {
            const HRESULT com =
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            shell_integration::seed_file_associations();
            if (SUCCEEDED(com))
                CoUninitialize();
        }).detach();
    }
    lm_startup_mark(L"init: window show returned");
    update_taskbar_buttons(true);
    lm_startup_mark(L"init: taskbar buttons updated");
    return true;
}

void App::schedule_youtube_playlists_save()
{
    if (!youtube_playlists_save_pending_) {
        youtube_playlists_save_pending_ = true;
        youtube_playlists_save_due_ms_ = GetTickCount64() + 800;
    }
}

void App::flush_youtube_playlists_save()
{
    if (!youtube_playlists_save_pending_)
        return;
    youtube_playlists_save_pending_ = false;
    youtube_playlists_save_due_ms_ = 0;
    save_youtube_playlists(youtube_playlists_);
}

void App::shutdown()
{
    if (initialized_) {
        flush_youtube_playlists_save();
        save_window_state();
        save_settings_now();
        save_session_now();
        // Window first, then detach (never join) background threads: a
        // worker stuck in network/file I/O must not block process exit.
        if (main_window_.hwnd()) {
            UnregisterHotKey(main_window_.hwnd(), kHotkeyPlayPause);
            UnregisterHotKey(main_window_.hwnd(), kHotkeyNext);
            UnregisterHotKey(main_window_.hwnd(), kHotkeyPrev);
            stop_volume_wheel_hook();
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

void App::update_tray_icon()
{
    if (HICON icon = main_window_.tray_icon())
        tray_.update_icon(icon);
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
    if (const Track* current = active_playback_track())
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
    const Track* current = active_playback_track();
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
        ShowWindow(existing, IsIconic(existing) ? SW_RESTORE : SW_SHOWNORMAL);
        force_window_foreground(existing);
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
    ProfileImportRequest import_request;
    ::show_options_dialog(hwnd, theme_, main_window_.fonts(), main_window_.dpi(), settings_,
                          on_change, &import_request);
    if (import_request.has_staged)
        apply_staged_profile(import_request);
}

void App::start_playlist_load_thread()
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

void App::apply_staged_profile(const ProfileImportRequest& request)
{
    flush_youtube_playlists_save();
    HWND hwnd = main_window_.hwnd();
    status_error_.clear();
    status_note_ = L"Importing profile...";
    if (hwnd) {
        main_window_.invalidate_transport();
        main_window_.invalidate_header();
    }
    const AppSettings old = settings_;
    ProfileApplyResult result;
    std::wstring error;
    const KnownFolders known = current_known_folders();
    if (!apply_profile_bundle(request.bundle, app_data_dir(), known, result, error)) {
        status_note_.clear();
        status_error_ = error.empty() ? L"Could not apply the profile." : error;
        if (hwnd) {
            main_window_.invalidate_transport();
            dialog_alert(hwnd, theme_, L"Import profile", status_error_);
        }
        return;
    }
    // Replace live playback/queue with the imported profile's session (applied
    // after the background rescan so local/YouTube paths resolve).
    player_.stop();
    cancel_pending_playback();
    queue_.clear();
    was_active_ = false;
    settings_ = result.settings;
    settings_.youtube_egress_state.clear();

    theme_ = load_theme(settings_.theme_mode);
    if (hwnd) {
        apply_window_theme(hwnd, theme_);
        main_window_.apply_themed_icons(theme_);
    }
    update_tray_icon();
    if (taskbar_buttons_.initialized())
        update_taskbar_buttons(true);
    if (old.zoom_percent != settings_.zoom_percent)
        main_window_.on_font_scale_changed();
    text_set_numbered_first(settings_.sort_numbered_first);
    main_window_.reload_settings_layout();
    apply_tray_visibility();
    apply_audio_settings();

    // Radio/youtube/liked/history state from the imported profile.
    build_radio_catalog_tracks();
    radio_active_ = false;
    radio_track_ = Track{};
    radio_failed_urls_.clear();
    radio_search_tracks_.clear();
    radio_search_state_.reset();
    radio_page_state_.reset();
    radio_view_group_id_.clear();
    radio_view_group_name_.clear();
    radio_group_tracks_.clear();
    youtube_playlists_ = load_youtube_playlists();
    ensure_youtube_liked_playlist();
    ensure_youtube_home_playlist();
    restore_play_history_from_settings();
    youtube_egress_restore_state(settings_.youtube_egress_state);
    youtube_playlist_index_ = -1;
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_library_.clear();
    youtube_search_tracks_.clear();
    youtube_search_state_.reset();
    youtube_playlist_search_state_.reset();
    youtube_page_state_.reset();
    youtube_song_search_cache_.clear();
    youtube_playlist_search_cache_.clear();
    youtube_song_result_cache_.clear();
    youtube_playlist_result_cache_.clear();
    radio_result_cache_.clear();
    dead_youtube_ids_.clear();
    autoplay_played_.clear();
    autoplay_discarded_.clear();
    recommended_.clear();
    recommended_view_tracks_.clear();
    clear_autoplay_recommendations();
    autoplay_pending_for_.clear();
    autoplay_failed_for_.clear();
    liked_cache_built_ = false;
    liked_path_keys_.clear();
    liked_radio_keys_.clear();
    liked_youtube_ids_.clear();
    invalidate_smart_groups();
    saved_playlists_.clear();
    saved_playlist_index_ = -1;
    playlist_library_.clear();
    smart_library_.clear();
    // Profile playlists load immediately (in parallel with the rescan below)
    // instead of waiting for the library scan to finish.
    start_playlist_load_thread();
    profile_reload_playlists_on_scan_ = false;

    profile_import_result_ = result;
    profile_import_summary_pending_ = true;
    profile_import_session_pending_ = true;

    // Reset stale view indices, then let recompute_view/on_view_changed show
    // the refreshed profile (theme/columns/sidebars already updated above).
    ViewStateSpec spec;
    spec.mode = ViewMode::AllTracks;
    spec.title = L"All Tracks";
    spec.reset_library_view = true;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    filter_text_.clear();
    if (settings_.explorer_view) {
        reset_explorer_location();
        recompute_explorer_entries();
    }
    update_current_row();
    main_window_.on_queue_changed();
    main_window_.on_saved_playlists_changed();
    if (!settings_.library_roots.empty() || !settings_.imported_files.empty()) {
        status_note_ = L"Scanning library...";
        rescan();
        main_window_.on_view_changed(true, true);
        main_window_.on_saved_playlists_changed();
    } else {
        lose_library_after_profile_import();
    }
    if (hwnd) {
        main_window_.invalidate_header();
        main_window_.invalidate_transport();
    }
}

void App::lose_library_after_profile_import()
{
    library_.clear();
    invalidate_smart_groups();
    save_library_cache(library_.tracks());
    last_scan_ms_ = 0;
    last_scan_tracks_ = 0;
    recompute_view();
    main_window_.on_view_changed(true, true);
    if (profile_reload_playlists_on_scan_) {
        profile_reload_playlists_on_scan_ = false;
        start_playlist_load_thread();
    }
    restore_profile_session_after_import();
    finish_profile_import_summary();
}

void App::restore_profile_session_after_import()
{
    if (!profile_import_session_pending_)
        return;
    profile_import_session_pending_ = false;
    QueueSession session;
    if (!load_queue_session(session) || session.paths.empty()) {
        if (session.valid && !session.tracks.empty()) {
            int current = session.current_index;
            if (current < 0 || current >= static_cast<int>(session.tracks.size()))
                current = 0;
            queue_.set_items(std::move(session.tracks), current);
            if (queue_.current()) {
                restore_position_path_ = queue_.current()->path;
                restore_position_sec_ = session.position_sec;
            }
            apply_restored_origin(session);
        } else {
            update_current_row();
            main_window_.on_queue_changed();
            return;
        }
    } else {
        const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
        std::unordered_map<std::wstring, uint32_t> index_by_path;
        if (snapshot && !snapshot->empty()) {
            index_by_path.reserve(snapshot->size() * 2 + 8);
            for (size_t i = 0; i < snapshot->size(); ++i)
                index_by_path.emplace(path_fold_key((*snapshot)[i].path),
                                      static_cast<uint32_t>(i));
        }
        std::unordered_map<std::wstring, Track> youtube_tracks;
        std::unordered_set<std::wstring> needed;
        for (const std::wstring& path : session.paths) {
            if (is_youtube_track_path(path))
                needed.insert(path);
        }
        if (!needed.empty()) {
            for (const YouTubePlaylist& playlist : youtube_playlists_) {
                for (const YouTubeEntry& entry : playlist.entries) {
                    std::wstring path = youtube_track_path(entry.id);
                    if (needed.erase(path) > 0)
                        youtube_tracks.emplace(std::move(path),
                                               youtube_entry_to_track(entry, playlist.title));
                    if (needed.empty())
                        break;
                }
                if (needed.empty())
                    break;
            }
        }
        std::vector<Track> items;
        items.reserve(session.paths.size());
        int mapped_current = -1;
        for (size_t i = 0; i < session.paths.size(); ++i) {
            const std::wstring& path = session.paths[i];
            Track track;
            bool found = false;
            const auto it = index_by_path.find(path_fold_key(path));
            if (it != index_by_path.end() && snapshot && it->second < snapshot->size()) {
                track = (*snapshot)[it->second];
                found = true;
            } else if (is_youtube_track_path(path)) {
                const auto yt = youtube_tracks.find(path);
                if (yt != youtube_tracks.end()) {
                    track = yt->second;
                    found = true;
                }
            }
            if (!found)
                continue;
            if (static_cast<int>(i) == session.current_index)
                mapped_current = static_cast<int>(items.size());
            items.push_back(std::move(track));
        }
        if (!items.empty()) {
            if (mapped_current < 0)
                mapped_current = std::min(session.current_index,
                                          static_cast<int>(items.size()) - 1);
            auto queue_snapshot =
                std::make_shared<const std::vector<Track>>(std::move(items));
            std::vector<uint32_t> indices(queue_snapshot->size());
            for (size_t i = 0; i < indices.size(); ++i)
                indices[i] = static_cast<uint32_t>(i);
            queue_.set_snapshot_items(queue_snapshot, indices, mapped_current);
            if (queue_.current()) {
                restore_position_path_ = queue_.current()->path;
                restore_position_sec_ = session.position_sec;
            }
            apply_restored_origin(session);
        }
    }
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    update_current_row();
    main_window_.on_queue_changed();
    save_session_now();
}

void App::finish_profile_import_summary()
{
    if (!profile_import_summary_pending_)
        return;
    profile_import_summary_pending_ = false;
    status_note_.clear();
    status_error_.clear();
    update_current_row();
    main_window_.on_queue_changed();
    main_window_.invalidate_header();
    main_window_.invalidate_transport();
    lm_trim_process_memory();
    // Silent success: the window already refreshed to the imported profile; details stay in
    // profile-import-meta.txt / the backup folder. Only apply failures raise a dialog.
    status_note_ = L"Profile imported.";
}

void App::apply_tray_visibility()
{
    HWND hwnd = main_window_.hwnd();
    if (!hwnd)
        return;
    if (settings_.tray_enabled && !silent_) {
        if (!tray_.added()) {
            tray_.add(hwnd,
                      main_window_.tray_icon() ? main_window_.tray_icon()
                                                : LoadIconW(instance_, MAKEINTRESOURCEW(101)),
                      lm_dev_mode() ? L"LightMusic (DEV)" : L"LightMusic");
        }
    } else if (tray_.added()) {
        tray_.remove();
    }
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
    // For you/autoplay and radio play outside the user's queue; they are still
    // active playback, so taskbar Previous/Play-Pause/Next must stay enabled
    // (otherwise the disabled buttons fall through to thumbnail activation).
    const bool has_queue = !queue_.empty() || autoplay_playing_ || radio_active_;
    const bool playing = info.state == PlayerState::Playing;
    taskbar_buttons_.update(has_queue, playing, theme_.text, force);
}

// ---------------------------------------------------------------------------
// Background scan
// ---------------------------------------------------------------------------

void App::on_taskbar_recreated()
{
    // The shell recreated the taskbar (explorer restart / crash): our tray
    // icon and ITaskbarList3 registration belonged to the old one.
    if (tray_.added())
        tray_.recreate();
    taskbar_buttons_.shutdown();
    last_taskbar_init_ms_ = 0;
    update_taskbar_buttons(true);
}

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

    const ULONGLONG scan_t0 = GetTickCount64();
    IO_COUNTERS scan_io0{};
    GetProcessIoCounters(GetCurrentProcess(), &scan_io0);
    FILETIME scan_ct0{}, scan_et0{}, scan_kt0{}, scan_ut0{};
    GetThreadTimes(GetCurrentThread(), &scan_ct0, &scan_et0, &scan_kt0, &scan_ut0);
    // Shared immutable snapshot: no full-library copy is kept for rescans.
    static const std::vector<Track> kEmptyTracks;
    const std::vector<Track>& cached_tracks = snapshot ? *snapshot : kEmptyTracks;
    std::vector<Track> out;
    size_t cached_index_count = 0;
    size_t inspected_count = 0;
    size_t missing_roots = 0;
    std::vector<std::pair<std::wstring, std::vector<std::wstring>>> root_cue_lists;
    {
        // Path lookup indexes live only while matching files; releasing them
        // before cue expansion / smart views keeps scan peak memory bounded.
        std::unordered_map<std::wstring, size_t> cache_index;
        cache_index.reserve(cached_tracks.size() * 2 + 8);
        for (size_t i = 0; i < cached_tracks.size(); ++i) {
            // Cue virtuals from the previous scan are re-derived below; their
            // covered physical files re-inspect instead of hitting a segment.
            if (!is_cue_track_path(cached_tracks[i].path))
                cache_index.emplace(path_fold_key(cached_tracks[i].path), i);
        }
        cached_index_count = cache_index.size();

        // Tracks included once by case-insensitive path, across roots and imported.
        std::unordered_set<std::wstring> seen;
        seen.reserve(cached_tracks.size() + imported.size() + 16);

        auto try_cached = [&](const std::wstring& path, const std::wstring& key, int64_t root_id,
                              Track& out_track) -> bool {
            auto it = cache_index.find(key);
            if (it == cache_index.end() || it->second >= cached_tracks.size())
                return false;
            const Track& cached = cached_tracks[it->second];
            uint64_t size = 0;
            int64_t mtime = 0;
            if (!stat_file(path, size, mtime) || size != cached.file_size ||
                std::llabs(mtime - cached.mtime_unix) > 2)
                return false;
            out_track = cached;
            out_track.root_id = root_id;
            return true;
        };

        out.reserve(cached_tracks.size() + imported.size());
        for (size_t r = 0; r < roots.size(); ++r) {
            if (scan_cancel_.load())
                break;
            if (roots[r].empty()) {
                ++missing_roots;
                continue;
            }
            const DWORD root_attrs = GetFileAttributesW(roots[r].c_str());
            if (root_attrs == INVALID_FILE_ATTRIBUTES ||
                (root_attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                ++missing_roots;
                continue;
            }
            std::vector<std::wstring> files;
            std::vector<std::wstring> cues;
            list_audio_and_cue_files(roots[r], files, cues);
            root_cue_lists.emplace_back(roots[r], std::move(cues));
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
                ++inspected_count;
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
            ++inspected_count;
            Track track;
            if (inspect_audio_file(path, -1, track))
                out.push_back(std::move(track));
        }
    }

    if (!scan_cancel_.load()) {
        // Cue expansion: virtual segments replace (or accompany) the
        // physical files they cover. The cache always stores the physical
        // list; expansion is re-derived on every scan.
        std::vector<Track> physical = std::move(out);
        const bool cache_unchanged = inspected_count == 0 && missing_roots == 0 &&
                                     physical.size() == cached_index_count &&
                                     cached_index_count > 0;
        std::vector<Track> expanded;
        if (cue_mode != kCueModeIgnore) {
            bool expanded_from_cue = false;
            {
                std::vector<std::pair<std::wstring, CueSheet>> cue_sheets;
                std::vector<std::pair<std::wstring, std::vector<std::wstring>>> extra_cues;
                std::vector<std::wstring> cue_dirs = roots;
                for (const std::wstring& path : imported) {
                    const size_t slash = path.find_last_of(L"\\/");
                    if (slash != std::wstring::npos)
                        cue_dirs.push_back(path.substr(0, slash));
                }
                std::unordered_set<std::wstring> seen_dirs;
                for (const std::wstring& dir : cue_dirs) {
                    const std::wstring dir_key = path_fold_key(dir);
                    if (!seen_dirs.insert(dir_key).second)
                        continue;
                    const std::vector<std::wstring>* cue_list = nullptr;
                    for (const auto& item : root_cue_lists) {
                        if (path_fold_key(item.first) == dir_key) {
                            cue_list = &item.second;
                            break;
                        }
                    }
                    if (!cue_list) {
                        std::vector<std::wstring> listed = list_cue_files(dir);
                        extra_cues.emplace_back(dir, std::move(listed));
                        cue_list = &extra_cues.back().second;
                    }
                    for (const std::wstring& cue_path : *cue_list) {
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
                    expanded_from_cue = true;
                }
            }
            if (!expanded_from_cue)
                expanded = physical;
        }
        // Serialize and write the updated library cache on the worker thread:
        // avoids a large UI-thread stall when the scan finishes. The cache
        // holds physical tracks only (cue segments re-derive next scan).
        if (!cache_unchanged)
            save_library_cache(physical);
        if (cue_mode == kCueModeIgnore)
            expanded = std::move(physical);
        physical.clear();
        physical.shrink_to_fit();
        scan_output_ = std::move(expanded);
        last_scan_ms_ = static_cast<int>(GetTickCount64() - scan_t0);
        last_scan_tracks_ = static_cast<int>(scan_output_.size());
        IO_COUNTERS scan_io1{};
        GetProcessIoCounters(GetCurrentProcess(), &scan_io1);
        FILETIME scan_ct1{}, scan_et1{}, scan_kt1{}, scan_ut1{};
        GetThreadTimes(GetCurrentThread(), &scan_ct1, &scan_et1, &scan_kt1, &scan_ut1);
        auto ft_ms = [](const FILETIME& a, const FILETIME& b) -> unsigned long long {
            const ULARGE_INTEGER ua{ a.dwLowDateTime, a.dwHighDateTime };
            const ULARGE_INTEGER ub{ b.dwLowDateTime, b.dwHighDateTime };
            return ub.QuadPart >= ua.QuadPart ? (ub.QuadPart - ua.QuadPart) / 10000ull : 0ull;
        };
        const unsigned long long cpu_ms =
            ft_ms(scan_kt0, scan_kt1) + ft_ms(scan_ut0, scan_ut1);
        const unsigned long long read_kb =
            scan_io1.ReadTransferCount >= scan_io0.ReadTransferCount
                ? (scan_io1.ReadTransferCount - scan_io0.ReadTransferCount) / 1024ull
                : 0ull;
        const unsigned long long write_kb =
            scan_io1.WriteTransferCount >= scan_io0.WriteTransferCount
                ? (scan_io1.WriteTransferCount - scan_io0.WriteTransferCount) / 1024ull
                : 0ull;
        lm_log(L"scan", L"worker done tracks=" + std::to_wstring(scan_output_.size()) +
                            L" inspected=" + std::to_wstring(inspected_count) +
                            L" missing_roots=" + std::to_wstring(missing_roots) +
                            L" cache_write=" + std::wstring(cache_unchanged ? L"no" : L"yes") +
                            L" ms=" + std::to_wstring(last_scan_ms_) +
                            L" cpu_ms=" + std::to_wstring(cpu_ms) +
                            L" read_kb=" + std::to_wstring(read_kb) +
                            L" write_kb=" + std::to_wstring(write_kb));
    } else {
        last_scan_ms_ = 0;
        last_scan_tracks_ = 0;
    }
    scan_done_generation_.store(generation, std::memory_order_release);
    if (main_window_.hwnd())
        PostMessageW(main_window_.hwnd(), WM_APP_SCAN_DONE, 0, 0);
}

void App::stop_scan_thread()
{
    scan_cancel_.store(true);
    scan_pending_ = false;
    if (scan_thread_.joinable())
        scan_thread_.join();
    scan_active_ = false;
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
        rescan();
        main_window_.invalidate_header();
        return;
    }

    if (fresh) {
        auto snapshot = std::make_shared<const std::vector<Track>>(std::move(scan_output_));
        scan_output_.clear();
        lm_log(L"scan", L"done tracks=" + std::to_wstring(snapshot->size()));
        library_.set_snapshot(snapshot);
        // Smart groups are built lazily per kind on first use instead of
        // keeping three full group lists alive after every scan.
        invalidate_smart_groups();
        recompute_view();
        main_window_.on_view_changed(true, false);
        lm_trim_process_memory();
        if (profile_reload_playlists_on_scan_) {
            profile_reload_playlists_on_scan_ = false;
            saved_playlists_.clear();
            saved_playlist_index_ = -1;
            start_playlist_load_thread();
        }
        restore_profile_session_after_import();
        finish_profile_import_summary();
    }
    main_window_.invalidate_header();
}

// ---------------------------------------------------------------------------
// Library roots
// ---------------------------------------------------------------------------

int App::find_root_for_path(const std::wstring& path) const
{
    int best = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < settings_.library_roots.size(); ++i) {
        const std::wstring root = normalize_root(settings_.library_roots[i]);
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

void App::add_root(const std::wstring& path)
{
    if (!add_root_internal(path))
        return;
    save_settings_now();
    if (settings_.explorer_view && explorer_root_.empty())
        recompute_explorer_entries();
    main_window_.on_roots_changed();
    rescan();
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
        lm_log(L"app", L"add_folder_dialog show");
        const HRESULT shown = dialog->Show(owner);
        lm_log(L"app", L"add_folder_dialog closed hr=" + std::to_wstring(static_cast<long>(shown)));
        if (SUCCEEDED(shown)) {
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

// ---------------------------------------------------------------------------
// View, filter, sort
// ---------------------------------------------------------------------------

TabViewMemory App::capture_current_view() const
{
    TabViewMemory memory;
    memory.explorer_root = explorer_root_;
    memory.explorer_folder = explorer_folder_;
    switch (view_mode_) {
    case ViewMode::AllTracks:
        memory.kind = TabViewKind::AllTracks;
        break;
    case ViewMode::Folder:
        memory.kind = TabViewKind::Folder;
        memory.root_id = source_root_id_;
        memory.folder_prefix = source_folder_prefix_;
        break;
    case ViewMode::SavedPlaylist:
        memory.kind = TabViewKind::SavedPlaylist;
        memory.playlist_index = saved_playlist_index_;
        if (saved_playlist_index_ >= 0 &&
            static_cast<size_t>(saved_playlist_index_) < saved_playlists_.size())
            memory.playlist_key =
                saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        break;
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre:
        memory.kind = TabViewKind::SmartGroup;
        memory.smart_kind = static_cast<int>(smart_kind_);
        memory.smart_name = smart_name_;
        memory.smart_artist = smart_artist_;
        break;
    case ViewMode::SmartList:
        memory.kind = TabViewKind::SmartList;
        memory.smart_kind = static_cast<int>(smart_kind_);
        break;
    case ViewMode::CollectionList:
        memory.kind = TabViewKind::CollectionList;
        memory.collection_kind = static_cast<int>(collection_kind_);
        memory.collection_param = collection_param_;
        break;
    case ViewMode::Radio:
        memory.kind = radio_view_user_             ? TabViewKind::RadioUser
                      : !radio_view_group_id_.empty() ? TabViewKind::RadioGroup
                                                       : TabViewKind::RadioCatalog;
        memory.radio_group_id = radio_view_group_id_;
        break;
    case ViewMode::RadioSearch:
        memory.kind = TabViewKind::RadioSearch;
        memory.query = radio_query_;
        break;
    case ViewMode::YouTubePlaylist:
        if (youtube_preview_) {
            memory.kind = TabViewKind::YTPreview;
            memory.preview_playlist = youtube_preview_playlist_;
            memory.query = youtube_query_;
            memory.search_kind = static_cast<int>(youtube_search_kind_);
        } else {
            memory.kind = TabViewKind::YTPlaylist;
            memory.playlist_index = youtube_playlist_index_;
            if (youtube_playlist_index_ >= 0 &&
                static_cast<size_t>(youtube_playlist_index_) < youtube_playlists_.size())
                memory.playlist_key =
                    youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id;
        }
        break;
    case ViewMode::YouTubeSearch:
        memory.kind = youtube_search_kind_ == YouTubeSearchKind::Songs
                          ? TabViewKind::YTSongsSearch
                          : TabViewKind::YTPlaylistsSearch;
        memory.query = youtube_query_;
        memory.search_kind = static_cast<int>(youtube_search_kind_);
        break;
    case ViewMode::Recommended:
        memory.kind = TabViewKind::Recommended;
        break;
    }
    // Display name of the collection (queue header "Queue · <name>").
    switch (memory.kind) {
    case TabViewKind::AllTracks:
        memory.title = L"All Tracks";
        break;
    case TabViewKind::Folder: {
        const std::wstring leaf = path_display_name(memory.folder_prefix);
        memory.title = leaf.empty() ? memory.folder_prefix : leaf;
        break;
    }
    case TabViewKind::SavedPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < saved_playlists_.size())
            memory.title = saved_playlists_[static_cast<size_t>(memory.playlist_index)].name;
        break;
    case TabViewKind::SmartGroup:
        memory.title = memory.smart_kind == static_cast<int>(SmartGroupKind::Album) &&
                               !memory.smart_artist.empty()
                           ? memory.smart_name + L" · " + memory.smart_artist
                           : memory.smart_name;
        break;
    case TabViewKind::SmartList:
        memory.title = memory.smart_kind == static_cast<int>(SmartGroupKind::Artist)
                           ? L"Artists"
                           : memory.smart_kind == static_cast<int>(SmartGroupKind::Album)
                                 ? L"Albums"
                                 : L"Genres";
        break;
    case TabViewKind::CollectionList:
        memory.title = list_header();
        break;
    case TabViewKind::RadioCatalog:
        memory.title = L"LightMusic Radios";
        break;
    case TabViewKind::RadioUser:
        memory.title = L"Liked Radios";
        break;
    case TabViewKind::RadioGroup:
        memory.title = radio_view_group_name_;
        break;
    case TabViewKind::RadioSearch:
        memory.title = memory.query.empty() ? L"Radio" : L"Radio: " + memory.query;
        break;
    case TabViewKind::YTPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < youtube_playlists_.size())
            memory.title =
                youtube_playlists_[static_cast<size_t>(memory.playlist_index)].title;
        break;
    case TabViewKind::YTPreview:
        memory.title = memory.preview_playlist.title;
        break;
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        memory.title = memory.query.empty()
                           ? (memory.kind == TabViewKind::YTSongsSearch
                                  ? L"YouTube Songs"
                                  : L"YouTube Playlists")
                           : L"YouTube: " + memory.query;
        break;
    case TabViewKind::Recommended:
        memory.title = L"Recommended for you";
        break;
    case TabViewKind::None:
        break;
    }
    return memory;
}

SidebarSelection App::derive_origin_selection(const TabViewMemory& memory) const
{
    SidebarSelection sel;
    sel.kind = SidebarSelection::None;
    switch (memory.kind) {
    case TabViewKind::AllTracks:
        sel.kind = SidebarSelection::AllTracks;
        break;
    case TabViewKind::Folder:
        if (memory.root_id >= 0) {
            sel.kind = SidebarSelection::Root;
            sel.root = static_cast<size_t>(memory.root_id);
        }
        break;
    case TabViewKind::SavedPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < saved_playlists_.size()) {
            sel.kind = SidebarSelection::Playlist;
            sel.playlist = static_cast<size_t>(memory.playlist_index);
        }
        break;
    case TabViewKind::SmartGroup:
        sel.kind = SidebarSelection::SmartGroup;
        sel.smart_kind = static_cast<SmartGroupKind>(memory.smart_kind);
        sel.smart_name = memory.smart_name;
        sel.smart_artist = memory.smart_artist;
        break;
    case TabViewKind::SmartList:
        sel.kind = SidebarSelection::SmartList;
        sel.smart_kind = static_cast<SmartGroupKind>(memory.smart_kind);
        break;
    case TabViewKind::CollectionList:
        break; // collection lists are not queue origins
    case TabViewKind::Recommended:
        break; // transient recommendation view is not a sidebar origin
    case TabViewKind::RadioCatalog:
        sel.kind = SidebarSelection::RadioDefault;
        sel.root = 0;
        break;
    case TabViewKind::RadioUser:
        sel.kind = SidebarSelection::RadioUser;
        break;
    case TabViewKind::RadioGroup: {
        sel.kind = SidebarSelection::RadioDefault;
        size_t flat = 0;
        for (const RadioCategory& category : radio_catalog()) {
            if (category.id == memory.radio_group_id) {
                sel.root = flat;
                break;
            }
            flat += category.stations.size();
        }
        break;
    }
    case TabViewKind::RadioSearch: {
        const int idx = find_last_search(settings_.radio_last_searches, memory.query);
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = 2;
            sel.last_index = static_cast<size_t>(idx);
        } else {
            sel.kind = SidebarSelection::RadioSearch;
        }
        break;
    }
    case TabViewKind::YTPlaylist:
        if (memory.playlist_index >= 0 &&
            static_cast<size_t>(memory.playlist_index) < youtube_playlists_.size()) {
            sel.kind = SidebarSelection::YouTubePlaylist;
            sel.youtube = static_cast<size_t>(memory.playlist_index);
        }
        break;
    case TabViewKind::YTPreview:
        sel.kind = SidebarSelection::YouTubeSearch;
        break;
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch: {
        const bool songs = memory.kind == TabViewKind::YTSongsSearch;
        const int idx = find_last_search(
            songs ? settings_.youtube_last_song_searches
                  : settings_.youtube_last_playlist_searches,
            memory.query);
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = songs ? 0 : 1;
            sel.last_index = static_cast<size_t>(idx);
        } else {
            sel.kind = SidebarSelection::YouTubeSearch;
        }
        break;
    }
    case TabViewKind::None:
        break;
    }
    return sel;
}

void App::capture_queue_origin(const TabViewMemory* origin_override)
{
    queue_origin_view_ = origin_override ? *origin_override : capture_current_view();
    queue_origin_selection_ = derive_origin_selection(queue_origin_view_);
    has_queue_origin_ = true;
}

void App::clear_pending_theme_queue()
{
    pending_theme_queue_.clear();
    pending_origin_view_ = TabViewMemory{};
}

bool App::restore_view_memory(const TabViewMemory& memory)
{
    switch (memory.kind) {
    case TabViewKind::None:
        return false;
    case TabViewKind::AllTracks:
        set_view_all();
        break;
    case TabViewKind::Folder: {
        const std::wstring title = path_display_name(memory.folder_prefix);
        set_view_folder(memory.root_id, memory.folder_prefix,
                        title.empty() ? memory.folder_prefix : title);
        break;
    }
    case TabViewKind::SavedPlaylist: {
        int resolved = -1;
        if (!memory.playlist_key.empty()) {
            for (size_t i = 0; i < saved_playlists_.size(); ++i) {
                if (text_fold_equals(saved_playlists_[i].name, memory.playlist_key)) {
                    resolved = static_cast<int>(i);
                    break;
                }
            }
        } else if (memory.playlist_index >= 0 &&
                   static_cast<size_t>(memory.playlist_index) < saved_playlists_.size()) {
            resolved = memory.playlist_index;
        }
        if (resolved < 0)
            return false;
        open_saved_playlist(resolved);
        break;
    }
    case TabViewKind::SmartGroup: {
        const SmartGroupKind kind = static_cast<SmartGroupKind>(memory.smart_kind);
        if (smart_group_tracks(kind, memory.smart_name, memory.smart_artist).empty())
            return false;
        open_smart_group(kind, memory.smart_name, memory.smart_artist);
        break;
    }
    case TabViewKind::SmartList:
        open_smart_list(static_cast<SmartGroupKind>(memory.smart_kind));
        break;
    case TabViewKind::CollectionList:
        open_collection_list(static_cast<CollectionKind>(memory.collection_kind),
                             memory.collection_param);
        break;
    case TabViewKind::RadioCatalog:
        open_radio_all();
        break;
    case TabViewKind::RadioUser:
        open_user_radios();
        break;
    case TabViewKind::RadioGroup: {
        bool found = false;
        for (const RadioCategory& category : radio_catalog()) {
            if (category.id == memory.radio_group_id)
                found = true;
        }
        if (!found)
            return false;
        open_radio_group(memory.radio_group_id);
        break;
    }
    case TabViewKind::RadioSearch:
        if (memory.query.empty())
            return false;
        if (radio_query_ == memory.query)
            restore_radio_search();
        else if (!start_radio_search(memory.query))
            return false;
        break;
    case TabViewKind::YTPlaylist: {
        int resolved = -1;
        if (!memory.playlist_key.empty()) {
            for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                if (youtube_playlists_[i].id == memory.playlist_key) {
                    resolved = static_cast<int>(i);
                    break;
                }
            }
        } else if (memory.playlist_index >= 0 &&
                   static_cast<size_t>(memory.playlist_index) < youtube_playlists_.size()) {
            resolved = memory.playlist_index;
        }
        if (resolved < 0)
            return false;
        open_youtube_playlist(resolved);
        break;
    }
    case TabViewKind::Recommended:
        open_recommended_view();
        break;
    case TabViewKind::YTPreview:
        youtube_preview_playlist_ = memory.preview_playlist;
        youtube_preview_ = true;
        open_youtube_preview_view();
        break;
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        youtube_search_kind_ =
            memory.kind == TabViewKind::YTSongsSearch ? YouTubeSearchKind::Songs
                                                      : YouTubeSearchKind::Playlists;
        if (memory.query.empty()) {
            open_youtube_search();
        } else if (youtube_query_ == memory.query) {
            restore_youtube_search();
        } else if (!start_youtube_search(memory.query)) {
            open_youtube_search();
        }
        break;
    }
    if (!memory.explorer_root.empty() && settings_.explorer_view &&
        view_mode_allows_explorer(view_mode_)) {
        explorer_root_ = memory.explorer_root;
        explorer_folder_ = memory.explorer_folder;
        recompute_view();
        main_window_.on_view_changed(false, false);
    }
    return true;
}

bool App::restore_tab_view(int tab)
{
    if (tab < 0 || tab >= 3 || !tab_memory_valid_[tab])
        return false;
    return restore_view_memory(tab_memory_[tab]);
}

std::wstring App::queue_header_title() const
{
    if (queue_.empty() || !has_queue_origin_ || queue_origin_view_.title.empty())
        return L"Queue";
    return L"Queue · " + queue_origin_view_.title;
}

bool App::origin_view_resolvable(const TabViewMemory& memory) const
{
    switch (memory.kind) {
    case TabViewKind::None:
        return false;
    case TabViewKind::SavedPlaylist:
        if (!memory.playlist_key.empty()) {
            for (const SavedPlaylist& playlist : saved_playlists_) {
                if (text_fold_equals(playlist.name, memory.playlist_key))
                    return true;
            }
            return false;
        }
        return memory.playlist_index >= 0 &&
               static_cast<size_t>(memory.playlist_index) < saved_playlists_.size();
    case TabViewKind::YTPlaylist:
        if (!memory.playlist_key.empty()) {
            for (const YouTubePlaylist& playlist : youtube_playlists_) {
                if (playlist.id == memory.playlist_key)
                    return true;
            }
            return false;
        }
        return memory.playlist_index >= 0 &&
               static_cast<size_t>(memory.playlist_index) < youtube_playlists_.size();
    case TabViewKind::SmartGroup:
        return !smart_group_tracks(static_cast<SmartGroupKind>(memory.smart_kind),
                                   memory.smart_name, memory.smart_artist)
                    .empty();
    case TabViewKind::RadioGroup: {
        for (const RadioCategory& category : radio_catalog()) {
            if (category.id == memory.radio_group_id)
                return true;
        }
        return false;
    }
    case TabViewKind::RadioSearch:
        // Only the cached search still active: never trigger a fresh fetch.
        return radio_query_ == memory.query && !memory.query.empty();
    case TabViewKind::YTSongsSearch:
    case TabViewKind::YTPlaylistsSearch:
        // Only the cached in-memory results of the same query/kind.
        return youtube_query_ == memory.query && !memory.query.empty() &&
               static_cast<int>(youtube_search_kind_) == memory.search_kind;
    case TabViewKind::Recommended:
        return !recommended_view_tracks_.empty();
    case TabViewKind::AllTracks:
    case TabViewKind::Folder:
    case TabViewKind::SmartList:
    case TabViewKind::RadioCatalog:
    case TabViewKind::RadioUser:
    case TabViewKind::YTPreview:
    case TabViewKind::CollectionList:
        return true;
    }
    return false;
}

bool App::can_go_to_playing_origin() const
{
    if (!has_queue_origin_ || !origin_view_resolvable(queue_origin_view_))
        return false;
    if (radio_active_)
        return !radio_track_.path.empty();
    return !queue_.empty() && queue_.current_index() >= 0;
}

const wchar_t* App::go_to_playing_origin_label() const
{
    // F5: one label for every source/view kind; hidden without a resolvable origin.
    return can_go_to_playing_origin() ? L"Go to song" : nullptr;
}

bool App::queue_origin_view_is_current() const
{
    return has_queue_origin_ &&
           tab_view_equal(capture_current_view(), queue_origin_view_);
}

bool App::restore_queue_origin_view()
{
    if (!has_queue_origin_ || !origin_view_resolvable(queue_origin_view_))
        return false;
    return restore_view_memory(queue_origin_view_);
}

bool App::current_belongs_to_recommendations() const
{
    const Track* current = active_playback_track();
    return current && !autoplay_current_path_.empty() &&
           current->path == autoplay_current_path_;
}

void App::switch_view(ViewStateSpec spec)
{
    if (spec.reset_library_view) {
        TabViewMemory outgoing = capture_current_view();
        const int tab = tab_index_for_kind(outgoing.kind);
        tab_memory_[tab] = std::move(outgoing);
        tab_memory_valid_[tab] = true;
    }
    if (spec.reset_library_view) {
        view_mode_ = spec.mode;
        saved_playlist_index_ = -1;
        playlist_library_.clear();
        youtube_playlist_index_ = -1;
        youtube_preview_ = false;
        youtube_preview_playlist_ = YouTubePlaylist{};
        youtube_library_.clear();
        smart_library_.clear();
        smart_kind_ = SmartGroupKind::Artist;
        smart_name_.clear();
        smart_artist_.clear();
        source_root_id_ = -1;
        source_folder_prefix_.clear();
        view_title_ = spec.title;
        switch (spec.mode) {
        case ViewMode::Folder:
            source_root_id_ = spec.source_root_id;
            source_folder_prefix_ = std::move(spec.source_folder_prefix);
            if (view_title_.empty())
                view_title_ = L"Folder";
            break;
        case ViewMode::SavedPlaylist:
            saved_playlist_index_ = spec.saved_playlist_index;
            if (spec.load_playlist_tracks)
                playlist_library_.set_tracks(std::move(spec.playlist_tracks));
            break;
        case ViewMode::SmartArtist:
        case ViewMode::SmartAlbum:
        case ViewMode::SmartGenre:
            smart_kind_ = spec.smart_kind;
            smart_name_ = std::move(spec.smart_name);
            smart_artist_ = std::move(spec.smart_artist);
            if (view_title_.empty())
                view_title_ = smart_view_title();
            break;
        case ViewMode::SmartList:
            smart_kind_ = spec.smart_kind;
            smart_name_.clear();
            smart_artist_.clear();
            break;
        case ViewMode::CollectionList:
            collection_kind_ = static_cast<CollectionKind>(spec.collection_kind);
            collection_param_ = spec.collection_param;
            break;
        default:
            break;
        }
        if (view_title_.empty())
            view_title_ = L"All Tracks";
    }
    if (spec.reset_explorer_view) {
        explorer_root_.clear();
        explorer_folder_.clear();
        explorer_root_name_.clear();
        explorer_sort_column_ = 1; // Title, matching Library default
        explorer_sort_desc_ = false;
        explorer_entries_.clear();
    }
}

void App::recompute_view()
{
    ++view_revision_;
    displayed_duration_ = 0.0;
    visible_.clear();
    if (view_mode_ == ViewMode::YouTubeSearch) {
        const bool songs = youtube_search_kind_ == YouTubeSearchKind::Songs;
        view_title_ = youtube_search_title_.empty()
                          ? (songs ? L"YouTube Songs" : L"YouTube Playlists")
                          : L"YouTube: " + youtube_search_title_;
        const size_t shown =
            std::min(youtube_search_shown_, youtube_search_tracks_.size());
        visible_.reserve(shown);
        for (uint32_t i = 0; i < shown; ++i)
            visible_.push_back(i);
        displayed_count_ = visible_.size();
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::Recommended) {
        recommended_view_tracks_ = recommended_;
        if (const Track* current = active_playback_track()) {
            if (autoplay_index_for_path(current->path) < 0)
                recommended_view_tracks_.insert(recommended_view_tracks_.begin(), *current);
        }
        view_title_ = L"Recommended for you";
        const std::wstring needle = text_fold_key(filter_text_);
        visible_.reserve(recommended_view_tracks_.size());
        for (uint32_t i = 0; i < recommended_view_tracks_.size(); ++i) {
            const Track& track = recommended_view_tracks_[i];
            if (!needle.empty()) {
                const bool match =
                    text_fold_key(track.title).find(needle) != std::wstring::npos ||
                    text_fold_key(track.artist).find(needle) != std::wstring::npos ||
                    text_fold_key(track.album).find(needle) != std::wstring::npos ||
                    text_fold_key(track.path).find(needle) != std::wstring::npos;
                if (!match)
                    continue;
            }
            visible_.push_back(i);
            displayed_duration_ += track.duration_sec;
        }
        displayed_count_ = visible_.size();
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::RadioSearch) {
        view_title_ = radio_search_title_.empty() ? L"Radio Stations"
                                                  : L"Radio: " + radio_search_title_;
        const size_t shown =
            std::min(radio_search_shown_, radio_search_tracks_.size());
        visible_.reserve(shown);
        for (uint32_t i = 0; i < shown; ++i)
            visible_.push_back(i);
        displayed_count_ = visible_.size();
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::Radio) {
        view_title_ = radio_view_user_ ? L"Liked Radios" : L"LightMusic Radios";
        const std::vector<Track>& tracks = active_tracks();
        std::vector<TrackSortFields> fields;
        fields.reserve(tracks.size());
        for (const Track& track : tracks)
            fields.push_back(make_track_sort_fields(track, false));
        const int sort_column =
            radio_sort_column_ == 4 ? 4 : 0;
        const TrackSortKey key = track_sort_key_from_column(sort_column);
        const std::vector<uint32_t> order =
            sort_track_indices(fields, key, radio_sort_desc_);
        for (uint32_t index : order) {
            if (index < tracks.size())
                visible_.push_back(index);
        }
        displayed_count_ = visible_.size();
        displayed_duration_ = 0.0;
        update_current_row();
        if (settings_.explorer_view)
            recompute_explorer_entries();
        return;
    }
    if (view_mode_ == ViewMode::SmartList) {
        view_title_ = smart_kind_ == SmartGroupKind::Artist  ? L"Artists"
                      : smart_kind_ == SmartGroupKind::Album ? L"Albums"
                                                             : L"Genres";
        smart_list_groups_ = smart_groups(smart_kind_);
        list_entries_.clear();
        list_entries_.reserve(smart_list_groups_.size());
        for (const SmartGroup& group : smart_list_groups_) {
            CollectionEntry entry;
            entry.title = smart_kind_ == SmartGroupKind::Genre
                              ? genre_display_name(group.name)
                              : group.name;
            entry.subtitle =
                smart_kind_ == SmartGroupKind::Album ? group.artist : std::wstring();
            entry.glyph = smart_kind_ == SmartGroupKind::Artist  ? glyph::kArtist
                            : smart_kind_ == SmartGroupKind::Album ? glyph::kAlbum
                                                                    : glyph::kGenre;
            entry.art_path =
                smart_kind_ == SmartGroupKind::Album ? group.sample_path : std::wstring();
            entry.count = group.track_count;
            entry.show_count = true;
            list_entries_.push_back(std::move(entry));
        }
        displayed_count_ = smart_list_groups_.size();
        displayed_duration_ = 0.0;
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::CollectionList) {
        view_title_ = list_header();
        build_collection_entries();
        displayed_count_ = list_entries_.size();
        displayed_duration_ = 0.0;
        update_current_row();
        return;
    }
    if (view_mode_ == ViewMode::SavedPlaylist &&
        (saved_playlist_index_ < 0 ||
         saved_playlist_index_ >= static_cast<int>(saved_playlists_.size()))) {
        ViewStateSpec spec;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
    }
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        (youtube_playlist_index_ < 0 ||
         youtube_playlist_index_ >= static_cast<int>(youtube_playlists_.size()))) {
        ViewStateSpec spec;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
    }
    // Same reconciliation for smart views: a group whose tracks all left
    // the library (rescan/root removal) must not linger as an empty view
    // with a stale title.
    if (view_mode_is_smart(view_mode_) &&
        smart_group_tracks(smart_kind_, smart_name_, smart_artist_).empty()) {
        ViewStateSpec spec;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
    }
    TrackQuery query;
    query.filter = filter_text_;
    query.sort_column = settings_.sort_column;
    query.sort_descending = settings_.sort_descending;
    const std::vector<Track>* tracks = &library_.tracks();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        query.sort_column = saved_playlist_sort_column(saved_playlist_index_);
        query.sort_descending = saved_playlist_sort_descending(saved_playlist_index_);
        playlist_library_.query(query, visible_);
        tracks = &playlist_library_.tracks();
    } else if (view_mode_ == ViewMode::YouTubePlaylist) {
        if (youtube_preview_) {
            view_title_ = youtube_preview_playlist_.title;
        } else {
            view_title_ = youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].title;
        }
        tracks = &youtube_library_.tracks();
        if (youtube_sort_column_ < 0) {
            // Playlist order: keep the imported sequence until a column is clicked.
            visible_.reserve(tracks->size());
            for (uint32_t i = 0; i < tracks->size(); ++i)
                visible_.push_back(i);
        } else {
            query.filter.clear();
            query.sort_column = youtube_sort_column_;
            query.sort_descending = youtube_sort_desc_;
            youtube_library_.query(query, visible_);
        }
    } else if (view_mode_is_smart(view_mode_)) {
        rebuild_smart_library();
        smart_library_.query(query, visible_);
        tracks = &smart_library_.tracks();
        view_title_ = smart_view_title();
    } else {
        if (view_mode_ == ViewMode::Folder) {
            query.root_id = source_root_id_;
            query.folder_prefix = source_folder_prefix_;
        }
        library_.query(query, visible_);
        if (view_mode_ == ViewMode::Folder && visible_.size() > 1) {
            // Folder view is filesystem-ordered: folders group in natural
            // order (Vol 2 before Vol 10, Vol.(121) after Vol (120), special
            // mixes before numbered volumes) and tracks inside each folder
            // follow natural file-name order so album/mix sequences stay in
            // their original track order.
            const std::vector<Track>& lib = library_.tracks();
            std::stable_sort(visible_.begin(), visible_.end(), [&](uint32_t ia, uint32_t ib) {
                if (ia >= lib.size() || ib >= lib.size())
                    return ia < ib;
                const Track& ta = lib[ia];
                const Track& tb = lib[ib];
                const int folder_cmp =
                    text_path_compare(parent_folder_path(ta.path), parent_folder_path(tb.path));
                if (folder_cmp != 0)
                    return folder_cmp < 0;
                const int name_cmp =
                    text_name_compare(path_display_name(ta.path), path_display_name(tb.path));
                if (name_cmp != 0)
                    return name_cmp < 0;
                return text_path_compare(ta.path, tb.path) < 0;
            });
        }
    }
    displayed_count_ = visible_.size();
    for (uint32_t idx : visible_) {
        if (idx < tracks->size())
            displayed_duration_ += (*tracks)[idx].duration_sec;
    }
    update_current_row();
    if (settings_.explorer_view)
        recompute_explorer_entries();
}

void App::update_current_row()
{
    current_row_ = -1;
    const Track* current = radio_active_ ? &radio_track_ : active_playback_track();
    if (!current)
        return;
    const std::vector<Track>& tracks = active_tracks();
    for (size_t r = 0; r < visible_.size(); ++r) {
        const uint32_t idx = visible_[r];
        if (idx < tracks.size() && tracks[idx].path == current->path) {
            current_row_ = static_cast<int>(r);
            break;
        }
    }
}

void App::set_view_all()
{
    if (view_mode_ == ViewMode::AllTracks && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    ViewStateSpec spec;
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::open_radio_all()
{
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    radio_query_.clear();
    radio_search_state_.reset();
    ViewStateSpec spec;
    spec.mode = ViewMode::Radio;
    spec.title = L"LightMusic Radios";
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    radio_view_user_ = false;
    radio_view_group_id_.clear();
    radio_view_group_name_.clear();
    radio_group_tracks_.clear();
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::open_user_radios()
{
    if (view_mode_ == ViewMode::Radio && radio_view_user_ && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    radio_query_.clear();
    radio_search_state_.reset();
    ViewStateSpec spec;
    spec.mode = ViewMode::Radio;
    spec.title = L"Liked Radios";
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    radio_view_user_ = true;
    radio_view_group_id_.clear();
    radio_view_group_name_.clear();
    radio_group_tracks_.clear();
    recompute_view();
    main_window_.on_view_changed(false, true);
}

namespace {

// Finds the catalog category containing a flat default-track index and
// returns its position within the category (-1 when out of range).
int radio_category_for_flat_index(int flat_index, const RadioCategory*& category_out)
{
    category_out = nullptr;
    if (flat_index < 0)
        return -1;
    int base = 0;
    for (const RadioCategory& category : radio_catalog()) {
        const int count = static_cast<int>(category.stations.size());
        if (flat_index < base + count) {
            category_out = &category;
            return flat_index - base;
        }
        base += count;
    }
    return -1;
}

std::vector<Track> tracks_for_radio_category(const RadioCategory& category)
{
    std::vector<Track> tracks;
    tracks.reserve(category.stations.size());
    for (const RadioStation& station : category.stations) {
        Track track;
        track.path = station.url;
        track.title = station.name;
        track.format_ext = station.format;
        track.artwork_url = station.favicon;
        tracks.push_back(std::move(track));
    }
    return tracks;
}

} // namespace

void App::open_radio_group(const std::wstring& category_id)
{
    const RadioCategory* found = nullptr;
    for (const RadioCategory& category : radio_catalog()) {
        if (category.id == category_id)
            found = &category;
    }
    if (!found)
        return;
    if (view_mode_ == ViewMode::Radio && !radio_view_user_ &&
        radio_view_group_id_ == found->id && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    radio_query_.clear();
    radio_search_state_.reset();
    ViewStateSpec spec;
    spec.mode = ViewMode::Radio;
    spec.title = found->name;
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    radio_view_user_ = false;
    radio_view_group_id_ = found->id;
    radio_view_group_name_ = found->name;
    radio_group_tracks_ = tracks_for_radio_category(*found);
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::open_radio_group_by_index(int group_index)
{
    const RadioCatalogSidebarOrder order = radio_catalog_sidebar_order();
    if (group_index < 0 || static_cast<size_t>(group_index) >= order.indices.size())
        return;
    const std::vector<RadioCategory>& catalog = radio_catalog();
    const size_t index = order.indices[static_cast<size_t>(group_index)];
    if (index >= catalog.size())
        return;
    open_radio_group(catalog[index].id);
}

void App::open_radio_group_for_station(int flat_index)
{
    const RadioCategory* category = nullptr;
    if (radio_category_for_flat_index(flat_index, category) < 0 || !category)
        return;
    open_radio_group(category->id);
}

void App::open_radio_search()
{
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    radio_query_.clear();
    radio_search_title_.clear();
    radio_search_tracks_.clear();
    radio_search_state_.reset();
    ViewStateSpec spec;
    spec.mode = ViewMode::RadioSearch;
    spec.title = L"Radio Stations";
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

void App::restore_radio_search()
{
    // Tab back from another source: the last radio search (query/results)
    // is preserved in memory, so re-show it instead of a fresh empty view.
    radio_search_error_.clear();
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::RadioSearch;
    spec.title = radio_search_title_.empty() ? L"Radio Stations" : radio_search_title_;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

bool App::start_radio_search(const std::wstring& query)
{
    std::wstring trimmed;
    for (wchar_t ch : query) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            trimmed.push_back(ch);
    }
    const size_t first = trimmed.find_first_not_of(L" ");
    if (first == std::wstring::npos)
        return false;
    const size_t last = trimmed.find_last_not_of(L" ");
    trimmed = trimmed.substr(first, last - first + 1);
    if (trimmed.empty())
        return false;
    cancel_pending_sidebar_play();
    radio_query_ = trimmed;
    radio_search_shown_ = 25;
    radio_has_more_ = true;
    radio_search_error_.clear();
    radio_search_tracks_.clear();
    radio_search_title_.clear();
    lm_log(L"radio-search", L"start q=" + trimmed);
    auto state = std::make_shared<RadioPendingSearch>();
    state->query = trimmed;
    radio_search_state_ = state;
    status_error_.clear();
    status_note_ = L"Searching radio stations...";
    ViewStateSpec spec;
    spec.mode = ViewMode::RadioSearch;
    spec.title = L"Radio: " + trimmed;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.invalidate_transport();
    main_window_.invalidate_all();
    std::thread([state, trimmed]() {
        std::vector<RadioStationResult> hits;
        std::wstring error;
        const bool ok = search_radio_stations(trimmed, hits, error);
        std::vector<Track> tracks;
        tracks.reserve(hits.size());
        for (const RadioStationResult& hit : hits) {
            Track track;
            track.path = hit.url;
            track.title = hit.name;
            track.artist = hit.tags;
            track.album = hit.country;
            track.format_ext = hit.codec.empty() ? L"mp3" : hit.codec;
            track.bitrate_kbps = hit.bitrate_kbps > 0 ? static_cast<uint32_t>(hit.bitrate_kbps) : 0;
            track.artwork_url = hit.favicon;
            track.radio_homepage = hit.homepage;
            tracks.push_back(std::move(track));
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->results = std::move(tracks);
        state->error = std::move(error);
        state->ok = ok;
        state->done = true;
    }).detach();
    return true;
}

bool App::is_default_radio_url(const std::wstring& url) const
{
    return radio_default_index_for_url(url) >= 0;
}

int App::radio_default_index_for_url(const std::wstring& url) const
{
    const std::wstring key = path_fold_key(url);
    for (size_t i = 0; i < radio_default_tracks_.size(); ++i) {
        if (path_fold_key(radio_default_tracks_[i].path) == key)
            return static_cast<int>(i);
    }
    return -1;
}

void App::report_status_error(const std::wstring& message)
{
    status_note_.clear();
    status_error_ = message;
    main_window_.invalidate_transport();
    main_window_.on_playback_changed();
}

void App::clear_last_searches(int source)
{
    if (source == 0)
        settings_.youtube_last_song_searches.clear();
    else if (source == 1)
        settings_.youtube_last_playlist_searches.clear();
    else if (source == 2)
        settings_.radio_last_searches.clear();
    else
        return;
    save_settings_now();
    main_window_.on_saved_playlists_changed();
}

namespace {

std::vector<std::wstring>* last_search_list(AppSettings& settings, int source)
{
    if (source == 0)
        return &settings.youtube_last_song_searches;
    if (source == 1)
        return &settings.youtube_last_playlist_searches;
    if (source == 2)
        return &settings.radio_last_searches;
    return nullptr;
}

} // namespace

std::wstring App::last_search_label(int source, size_t index) const
{
    const std::vector<std::wstring>* list =
        source == 0   ? &settings_.youtube_last_song_searches
        : source == 1 ? &settings_.youtube_last_playlist_searches
        : source == 2 ? &settings_.radio_last_searches
                      : nullptr;
    if (!list || index >= list->size())
        return std::wstring();
    return last_search_label_of((*list)[index]);
}

std::wstring App::last_search_query(int source, size_t index) const
{
    const std::vector<std::wstring>* list =
        source == 0   ? &settings_.youtube_last_song_searches
        : source == 1 ? &settings_.youtube_last_playlist_searches
        : source == 2 ? &settings_.radio_last_searches
                      : nullptr;
    if (!list || index >= list->size())
        return std::wstring();
    return last_search_query_of((*list)[index]);
}

bool App::rename_last_search(int source, size_t index, const std::wstring& label)
{
    std::vector<std::wstring>* list = last_search_list(settings_, source);
    if (!list || !rename_last_search_entry(*list, index, label))
        return false;
    save_settings_now();
    main_window_.on_saved_playlists_changed();
    return true;
}

bool App::remove_last_search(int source, size_t index)
{
    std::vector<std::wstring>* list = last_search_list(settings_, source);
    if (!list || !remove_last_search_entry(*list, index))
        return false;
    save_settings_now();
    main_window_.on_saved_playlists_changed();
    return true;
}

void App::refresh_last_search(int source, size_t index)
{
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return;
    if (source == 2) {
        start_radio_search(query);
        return;
    }
    youtube_search_kind_ =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    start_youtube_search(query);
}

bool App::current_youtube_search_pending() const
{
    if (youtube_query_.empty())
        return false;
    const std::shared_ptr<YouTubePendingSearch>& slot =
        youtube_search_kind_ == YouTubeSearchKind::Songs ? youtube_search_state_
                                                         : youtube_playlist_search_state_;
    return slot && slot->query == youtube_query_;
}

bool App::current_radio_search_pending() const
{
    return radio_search_state_ && !radio_query_.empty() &&
           radio_search_state_->query == radio_query_;
}

bool App::main_view_loading() const
{
    if (view_mode_ == ViewMode::YouTubeSearch)
        return current_youtube_search_pending();
    if (view_mode_ == ViewMode::RadioSearch)
        return current_radio_search_pending();
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_) {
        const int active = active_youtube_playlist();
        if (active >= 0) {
            for (const auto& imp : youtube_imports_) {
                if (imp && !imp->autoplay && imp->replace_index == active)
                    return true;
            }
        }
    }
    if (youtube_home_view() && youtube_home_fetch_ && youtube_playlist_index_ >= 0 &&
        static_cast<size_t>(youtube_playlist_index_) < youtube_playlists_.size() &&
        youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].entries.empty())
        return true;
    return false;
}

std::wstring App::main_view_error() const
{
    if (view_mode_ == ViewMode::YouTubeSearch)
        return youtube_search_error_;
    if (view_mode_ == ViewMode::RadioSearch)
        return radio_search_error_;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_error_index_ == active_youtube_playlist())
        return youtube_playlist_error_;
    if (youtube_home_view() && !youtube_home_fetch_ && !youtube_home_error_.empty() &&
        youtube_playlist_index_ >= 0 &&
        static_cast<size_t>(youtube_playlist_index_) < youtube_playlists_.size() &&
        youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].entries.empty())
        return youtube_home_error_;
    return std::wstring();
}

void App::retry_current_view()
{
    if (view_mode_ == ViewMode::YouTubeSearch && !youtube_query_.empty()) {
        start_youtube_search(youtube_query_);
    } else if (view_mode_ == ViewMode::RadioSearch && !radio_query_.empty()) {
        start_radio_search(radio_query_);
    } else if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
               active_youtube_playlist() >= 0 &&
               youtube_playlist_error_index_ == active_youtube_playlist()) {
        refresh_youtube_playlist(active_youtube_playlist());
    } else if (youtube_home_view()) {
        refresh_youtube_home();
    }
}

void App::cancel_pending_sidebar_play()
{
    pending_search_action_ = PendingSearchAction::None;
    pending_search_source_ = -1;
    pending_search_query_.clear();
    youtube_pending_play_ = false;
    youtube_pending_queue_ = false;
    youtube_pending_play_url_.clear();
    youtube_pending_queue_url_.clear();
    // Unsaved preview imports exist only to open/play a previous row; a newer
    // sidebar navigation supersedes them. Playlist saves and autoplay mixes
    // are independent and keep running.
    youtube_imports_.erase(
        std::remove_if(youtube_imports_.begin(), youtube_imports_.end(),
                       [](const std::shared_ptr<YouTubePendingImport>& imp) {
                           return imp && !imp->save && !imp->autoplay;
                       }),
        youtube_imports_.end());
}

bool App::pending_search_settled(int source, const std::wstring& query) const
{
    if (row_count() == 0)
        return false;
    if (source == 2) {
        return view_mode_ == ViewMode::RadioSearch && radio_query_ == query &&
               !current_radio_search_pending() && radio_search_error_.empty();
    }
    const YouTubeSearchKind kind =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    return view_mode_ == ViewMode::YouTubeSearch && youtube_search_kind_ == kind &&
           youtube_query_ == query && !current_youtube_search_pending() &&
           youtube_search_error_.empty();
}

void App::play_settled_last_search(int source, const std::wstring& query)
{
    if (source == 1) {
        play_youtube_search_playlist(0);
        return;
    }
    if (source == 2) {
        if (radio_search_tracks_.empty())
            return;
        const int start = settings_.shuffle && radio_search_tracks_.size() > 1
                              ? random_start_index(static_cast<int>(radio_search_tracks_.size()))
                              : 0;
        play_radio_context(radio_search_tracks_, start, true, L"Radio: " + query);
        return;
    }
    if (!youtube_search_tracks_.empty()) {
        const int start = settings_.shuffle && youtube_search_tracks_.size() > 1
                              ? random_start_index(static_cast<int>(youtube_search_tracks_.size()))
                              : 0;
        play_tracks(youtube_search_tracks_, start);
    }
}

void App::play_last_search(int source, size_t index)
{
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return;
    open_last_search(source, index);
    if (pending_search_settled(source, query)) {
        play_settled_last_search(source, query);
        return;
    }
    const bool loading =
        source == 2
            ? (view_mode_ == ViewMode::RadioSearch && radio_query_ == query &&
               current_radio_search_pending())
            : (view_mode_ == ViewMode::YouTubeSearch && youtube_query_ == query &&
               youtube_search_kind_ ==
                   (source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs) &&
               current_youtube_search_pending());
    if (!loading)
        return; // empty or failed content never touches the queue
    // Still loading: play automatically when the results land, unless
    // the user chooses something else meanwhile (generation check).
    pending_search_action_ = PendingSearchAction::Play;
    pending_search_source_ = source;
    pending_search_query_ = query;
    pending_search_generation_ = user_play_generation_;
}

void App::queue_last_search(int source, size_t index)
{
    if (source == 2)
        return; // stations never enter a theme queue
    const std::wstring query = last_search_query(source, index);
    if (query.empty())
        return;
    open_last_search(source, index);
    if (pending_search_settled(source, query)) {
        if (source == 1) {
            queue_youtube_search_playlist(0);
        } else {
            std::vector<Track> tracks;
            const int count = static_cast<int>(row_count());
            for (int r = 0; r < count; ++r) {
                const Track* visible = visible_track(r);
                if (visible)
                    tracks.push_back(*visible);
            }
            add_to_queue_tracks(tracks);
        }
        return;
    }
    pending_search_action_ = PendingSearchAction::Queue;
    pending_search_source_ = source;
    pending_search_query_ = query;
    pending_search_generation_ = user_play_generation_;
}

void App::settle_pending_search_action()
{
    if (pending_search_action_ == PendingSearchAction::None)
        return;
    const PendingSearchAction action = pending_search_action_;
    const int source = pending_search_source_;
    const std::wstring query = pending_search_query_;
    const uint64_t generation = pending_search_generation_;
    pending_search_action_ = PendingSearchAction::None;
    pending_search_source_ = -1;
    pending_search_query_.clear();
    if (generation != user_play_generation_)
        return; // the user chose something else while it loaded
    if (!pending_search_settled(source, query))
        return;
    if (action == PendingSearchAction::Play) {
        play_settled_last_search(source, query);
    } else {
        if (source == 1) {
            queue_youtube_search_playlist(0);
        } else {
            std::vector<Track> tracks;
            const int count = static_cast<int>(row_count());
            for (int r = 0; r < count; ++r) {
                const Track* visible = visible_track(r);
                if (visible)
                    tracks.push_back(*visible);
            }
            add_to_queue_tracks(tracks);
        }
    }
}

void App::queue_youtube_playlist(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= youtube_playlists_.size())
        return;
    const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    std::vector<Track> tracks;
    tracks.reserve(playlist.entries.size());
    for (const YouTubeEntry& entry : playlist.entries)
        tracks.push_back(youtube_entry_to_track(entry, playlist.title));
    add_to_queue_tracks(tracks);
}

void App::queue_youtube_search_playlist(int row)
{
    if (view_mode_ != ViewMode::YouTubeSearch ||
        youtube_search_kind_ == YouTubeSearchKind::Songs)
        return;
    if (row < 0 || static_cast<size_t>(row) >= visible_.size())
        return;
    const uint32_t index = visible_[static_cast<size_t>(row)];
    if (index >= youtube_search_tracks_.size())
        return;
    const YouTubeUrlInfo info = parse_youtube_url(youtube_search_tracks_[index].path);
    if (!info.valid)
        return;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == info.playlist_id) {
            queue_youtube_playlist(static_cast<int>(i));
            return;
        }
    }
    // Unsaved: import as preview in the background and queue its tracks
    // when it lands (drain_youtube_imports), without opening or saving.
    youtube_pending_play_ = false;
    youtube_pending_play_url_.clear();
    youtube_pending_queue_ = true;
    youtube_pending_queue_url_ = info.canonical_url;
    youtube_pending_generation_ = user_play_generation_;
    launch_youtube_import(info.canonical_url, info.playlist_id, -1, false);
}

bool App::add_user_radio(const std::wstring& name, const std::wstring& url,
                         std::wstring* error_out, const std::wstring& format_hint,
                         bool open_view)
{
    auto sanitize = [](const std::wstring& value) {
        std::wstring out;
        out.reserve(value.size());
        for (wchar_t ch : value) {
            if (ch == L'\t' || ch == L'\r' || ch == L'\n')
                out.push_back(L' ');
            else
                out.push_back(ch);
        }
        const size_t first = out.find_first_not_of(L" \t");
        if (first == std::wstring::npos)
            return std::wstring();
        const size_t last = out.find_last_not_of(L" \t");
        return out.substr(first, last - first + 1);
    };
    const std::wstring clean_name = sanitize(name);
    std::wstring clean_url = sanitize(url);
    if (clean_name.empty()) {
        if (error_out)
            *error_out = L"Station name cannot be empty.";
        return false;
    }
    const std::wstring lower = to_lower_ascii(clean_url);
    const size_t scheme_len =
        lower.rfind(L"https://", 0) == 0 ? 8
        : (lower.rfind(L"http://", 0) == 0 ? 7 : 0);
    if (scheme_len == 0 || lower.size() <= scheme_len) {
        if (error_out)
            *error_out = L"Stream URL must start with http:// or https://.";
        return false;
    }
    for (const UserRadio& existing : settings_.user_radios) {
        if (path_fold_key(existing.url) == path_fold_key(clean_url)) {
            if (error_out)
                *error_out = L"This radio is already in Liked Radios.";
            return false;
        }
    }
    for (const Track& existing : radio_default_tracks_) {
        if (path_fold_key(existing.path) == path_fold_key(clean_url)) {
            if (error_out)
                *error_out = L"This radio is already in LightMusic Radios.";
            return false;
        }
    }
    std::wstring format = L"mp3";
    const std::wstring hint = to_lower_ascii(format_hint);
    if (hint == L"aac" || hint == L"aacp" || hint == L"mp3") {
        format = hint;
    } else {
        std::wstring path = lower;
        const size_t query = path.find_first_of(L"?#");
        if (query != std::wstring::npos)
            path.resize(query);
        if ((path.size() >= 4 && path.compare(path.size() - 4, 4, L".aac") == 0) ||
            lower.find(L"aac") != std::wstring::npos) {
            format = L"aac";
        }
    }
    UserRadio radio;
    radio.name = clean_name;
    radio.url = clean_url;
    radio.format = format;
    settings_.user_radios.push_back(std::move(radio));
    save_settings_now();
    rebuild_user_radio_tracks();
    if (open_view) {
        open_user_radios();
    } else {
        main_window_.on_saved_playlists_changed();
        main_window_.on_playback_changed();
    }
    return true;
}

bool App::rename_user_radio(const std::wstring& url, const std::wstring& new_name)
{
    if (url.empty())
        return false;
    std::wstring clean;
    for (wchar_t ch : new_name) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            clean.push_back(ch);
    }
    const size_t first = clean.find_first_not_of(L" \t");
    if (first == std::wstring::npos)
        return false;
    const size_t last = clean.find_last_not_of(L" \t");
    clean = clean.substr(first, last - first + 1);
    if (clean.empty())
        return false;
    const std::wstring key = path_fold_key(url);
    bool found = false;
    for (UserRadio& radio : settings_.user_radios) {
        if (path_fold_key(radio.url) == key) {
            radio.name = clean;
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    save_settings_now();
    rebuild_user_radio_tracks();
    if (radio_active_ && path_fold_key(radio_track_.path) == key)
        radio_track_.title = clean;
    if (view_mode_ == ViewMode::Radio && radio_view_user_) {
        recompute_view();
        main_window_.on_view_changed(true, false);
    }
    main_window_.on_saved_playlists_changed();
    main_window_.on_playback_changed();
    return true;
}

void App::remove_user_radio(const std::wstring& url)
{
    if (url.empty())
        return;
    const std::wstring key = path_fold_key(url);
    auto& radios = settings_.user_radios;
    const size_t before = radios.size();
    radios.erase(
        std::remove_if(radios.begin(), radios.end(), [&key](const UserRadio& radio) {
            return path_fold_key(radio.url) == key;
        }),
        radios.end());
    if (radios.size() == before)
        return;
    save_settings_now();
    clear_radio_failed(url);
    rebuild_user_radio_tracks();
    // Removing a station from Liked Radios is a library edit only: an active
    // stream keeps playing (unlike/toggle from the current-song shortcut or
    // menu must never cut playback).
    if (view_mode_ == ViewMode::Radio && radio_view_user_) {
        recompute_view();
        main_window_.on_view_changed(false, false);
    }
    main_window_.on_saved_playlists_changed();
    main_window_.on_playback_changed();
}

void App::ensure_youtube_library(int index)
{
    std::vector<Track> tracks;
    const YouTubePlaylist* playlist = nullptr;
    if (youtube_preview_)
        playlist = &youtube_preview_playlist_;
    else if (index >= 0 && static_cast<size_t>(index) < youtube_playlists_.size())
        playlist = &youtube_playlists_[static_cast<size_t>(index)];
    if (playlist) {
        tracks.reserve(playlist->entries.size());
        for (const YouTubeEntry& entry : playlist->entries)
            tracks.push_back(youtube_entry_to_track(entry, playlist->title));
    }
    youtube_library_.set_tracks(std::move(tracks));
}

bool App::launch_youtube_import(const std::wstring& url, const std::wstring& playlist_id,
                                int replace_index, bool save, bool open_after, bool autoplay,
                                int playlist_limit, const std::wstring& autoplay_key,
                                const std::wstring& autoplay_query, bool autoplay_append)
{
    auto state = std::make_shared<YouTubePendingImport>();
    state->id = playlist_id;
    state->url = url;
    state->replace_index = replace_index;
    state->save = save;
    state->open_after = open_after;
    state->autoplay = autoplay;
    state->autoplay_append = autoplay && autoplay_append;
    state->autoplay_after_index = autoplay && autoplay_append ? autoplay_current_index() : -1;
    // Autoplay playlist ids are the mix id itself: RD<videoId>.
    const std::wstring mix_video_id =
        autoplay && playlist_id.size() > 2 ? playlist_id.substr(2) : std::wstring();
    state->autoplay_for = mix_video_id;
    state->autoplay_key = autoplay ? (autoplay_key.empty() ? mix_video_id : autoplay_key)
                                   : std::wstring();
    state->autoplay_query = autoplay ? autoplay_query : std::wstring();
    state->autoplay_seed_title = autoplay ? autoplay_pending_title_ : std::wstring();
    youtube_imports_.push_back(state);
    if (!autoplay) {
        status_error_.clear();
        if (find_ytdlp_path().empty())
            status_note_ = L"Setting up YouTube support...";
        else
            status_note_ = replace_index >= 0 ? L"Refreshing YouTube playlist..."
                                              : L"Loading YouTube playlist...";
        main_window_.invalidate_transport();
    }
    std::thread([state, url, playlist_id, playlist_limit, autoplay_query]() {
        std::wstring effective_url = url;
        std::wstring effective_id = playlist_id;
        std::wstring resolve_error;
        if (!autoplay_query.empty()) {
            // Local seed: resolve "artist title" to a YouTube video first.
            std::vector<YouTubeEntry> results;
            std::wstring search_error;
            if (search_youtube_songs(autoplay_query, results, search_error, 5) &&
                !results.empty()) {
                effective_id = L"RD" + results.front().id;
                effective_url = youtube_mix_url(results.front().id);
            } else {
                resolve_error = search_error.empty() ? L"YouTube: no recommendations found."
                                                     : search_error;
            }
        }
        std::wstring title;
        std::vector<YouTubeEntry> entries;
        std::wstring error;
        int seed_year = 0;
        const bool ok = !effective_url.empty() &&
                        fetch_youtube_listing(effective_url, title, entries, error,
                                              playlist_limit, &seed_year);
        std::lock_guard<std::mutex> lock(state->mutex);
        if (ok) {
            state->playlist.id = effective_id;
            state->playlist.url = effective_url;
            state->playlist.title = title.empty() ? L"YouTube" : title;
            state->playlist.entries = std::move(entries);
            state->autoplay_seed_year = seed_year;
            state->autoplay_for =
                effective_id.size() > 2 ? effective_id.substr(2) : std::wstring();
        } else {
            state->error = error.empty() ? resolve_error : error;
        }
        state->ok = ok;
        state->done = true;
    }).detach();
    return true;
}

bool App::add_youtube_playlist(const std::wstring& url, std::wstring* error_out,
                               bool open_after)
{
    const YouTubeUrlInfo info = parse_youtube_url(url);
    if (!info.valid) {
        if (error_out)
            *error_out = L"Paste a YouTube playlist or video link.";
        return false;
    }
    for (const YouTubePlaylist& playlist : youtube_playlists_) {
        if (playlist.id == info.playlist_id) {
            if (error_out)
                *error_out = L"This playlist is already in YouTube.";
            return false;
        }
    }
    for (const auto& pending : youtube_imports_) {
        if (pending->replace_index < 0 && pending->id == info.playlist_id) {
            if (error_out)
                *error_out = L"This playlist is already loading.";
            return false;
        }
    }
    return launch_youtube_import(info.canonical_url, info.playlist_id, -1, true, open_after);
}

void App::refresh_youtube_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return;
    const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    if (is_youtube_local_playlist_id(playlist.id)) {
        status_note_.clear();
        status_error_ = L"This playlist is stored locally and has no YouTube link to refresh.";
        youtube_playlist_error_index_ = index;
        youtube_playlist_error_ = status_error_;
        main_window_.invalidate_all();
        main_window_.on_playback_changed();
        return;
    }
    for (const auto& pending : youtube_imports_) {
        if (pending->id == playlist.id) {
            status_error_.clear();
            status_note_ = L"This playlist is already loading.";
            main_window_.invalidate_transport();
            return;
        }
    }
    if (youtube_playlist_error_index_ == index) {
        youtube_playlist_error_index_ = -1;
        youtube_playlist_error_.clear();
    }
    launch_youtube_import(playlist.url, playlist.id, index);
    main_window_.invalidate_all();
}

void App::set_youtube_search_kind(YouTubeSearchKind kind)
{
    if (kind == youtube_search_kind_)
        return;
    youtube_search_kind_ = kind;
    if (view_mode_ != ViewMode::YouTubeSearch)
        return;
    const std::wstring query = youtube_query_;
    // Seed the per-kind single cache from the per-query result cache when
    // this query was fetched for the target kind earlier (history clicks
    // and previous switches), so the switch below stays instant.
    {
        std::vector<Track>& mutable_cache =
            kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                             : youtube_playlist_search_cache_;
        std::wstring& mutable_query = kind == YouTubeSearchKind::Songs
                                          ? youtube_song_search_cache_query_
                                          : youtube_playlist_search_cache_query_;
        const SearchResultCache& result_cache =
            kind == YouTubeSearchKind::Songs ? youtube_song_result_cache_
                                             : youtube_playlist_result_cache_;
        if (mutable_query != query) {
            if (const std::vector<Track>* hit = find_search_cache(result_cache, query)) {
                mutable_cache = *hit;
                mutable_query = query;
            }
        }
    }
    // Instant switch when this query was already fetched for the target
    // kind (searches run for both kinds in parallel, see start_youtube_search).
    const std::vector<Track>& cache =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                         : youtube_playlist_search_cache_;
    const std::wstring& cache_query =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_query_
                                         : youtube_playlist_search_cache_query_;
    if (!query.empty() && cache_query == query && !cache.empty()) {
        youtube_search_tracks_ = cache;
        youtube_search_shown_ = std::min<size_t>(25, cache.size());
        youtube_search_title_ = query;
        ViewStateSpec spec;
        spec.mode = ViewMode::YouTubeSearch;
        spec.title = L"YouTube: " + query;
        spec.reset_explorer_view = !settings_.explorer_view;
        switch_view(std::move(spec));
        recompute_view();
        main_window_.on_view_changed(false, true);
        main_window_.on_playback_changed();
        return;
    }
    youtube_search_tracks_.clear();
    youtube_search_title_.clear();
    recompute_view();
    main_window_.on_view_changed(false, true);
    if (!query.empty()) {
        start_youtube_search(query);
        return;
    }
    main_window_.on_playback_changed();
}

bool App::start_youtube_search(const std::wstring& query)
{
    std::wstring trimmed;
    for (wchar_t ch : query) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            trimmed.push_back(ch);
    }
    const size_t first = trimmed.find_first_not_of(L" ");
    if (first == std::wstring::npos)
        return false;
    const size_t last = trimmed.find_last_not_of(L" ");
    trimmed = trimmed.substr(first, last - first + 1);
    if (trimmed.empty())
        return false;
    cancel_pending_sidebar_play();
    // One view switch + one history entry for the row open; results landing
    // later keep the same snapshot and never duplicate history.
    {
        ViewStateSpec spec;
        spec.mode = ViewMode::YouTubeSearch;
        spec.title = L"YouTube: " + trimmed;
        spec.reset_explorer_view = true;
        switch_view(std::move(spec));
    }
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_query_ = trimmed;
    youtube_search_title_.clear();
    youtube_search_tracks_.clear();
    youtube_search_error_.clear();
    lm_log(L"search", L"start kind=" +
                          std::wstring(youtube_search_kind_ == YouTubeSearchKind::Songs
                                           ? L"Songs"
                                           : L"Playlists") +
                          L" q=" + trimmed);
    youtube_search_shown_ = 25;
    youtube_has_more_[static_cast<int>(youtube_search_kind_)] = true;
    youtube_continuation_[static_cast<int>(youtube_search_kind_)].clear();
    // Fetch only the visible kind; the other kind is fetched when the user
    // switches (and cached per query), so a search never queues behind the
    // other kind's run.
    launch_youtube_search_kind(youtube_search_kind_, trimmed);
    const YouTubeSearchKind kind = youtube_search_kind_;
    status_error_.clear();
    status_note_ = find_ytdlp_path().empty()
                       ? L"Setting up YouTube support..."
                       : (kind == YouTubeSearchKind::Songs ? L"Searching YouTube songs..."
                                                           : L"Searching YouTube playlists...");
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.invalidate_transport();
    main_window_.invalidate_all();
    return true;
}

bool App::launch_youtube_search_kind(YouTubeSearchKind kind, const std::wstring& query)
{
    std::shared_ptr<YouTubePendingSearch>& slot =
        kind == YouTubeSearchKind::Songs ? youtube_search_state_
                                         : youtube_playlist_search_state_;
    if (slot && slot->query == query)
        return true; // already fetching this kind for this query
    auto state = std::make_shared<YouTubePendingSearch>();
    state->kind = kind;
    state->query = query;
    slot = state;
    const std::wstring trimmed = query;
    std::thread([state, trimmed, kind]() {
        std::vector<Track> tracks;
        std::wstring error;
        std::wstring continuation;
        bool ok = false;
        if (kind == YouTubeSearchKind::Songs) {
            std::vector<YouTubeEntry> hits;
            ok = search_youtube_songs(trimmed, hits, error, 25, &continuation);
            tracks.reserve(hits.size());
            for (const YouTubeEntry& hit : hits)
                tracks.push_back(youtube_entry_to_track(hit, std::wstring()));
        } else {
            std::vector<YouTubeSearchResult> hits;
            ok = search_youtube_playlists(trimmed, hits, error, 25, &continuation);
            tracks.reserve(hits.size());
            for (const YouTubeSearchResult& hit : hits) {
                Track track;
                track.path = hit.url;
                track.title = hit.title;
                track.artist = hit.channel;
                tracks.push_back(std::move(track));
            }
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->results = std::move(tracks);
        state->error = std::move(error);
        state->continuation = std::move(continuation);
        state->ok = ok;
        state->done = true;
    }).detach();
    return true;
}

void App::open_youtube_search()
{
    youtube_pending_play_ = false;
    youtube_pending_play_url_.clear();
    youtube_pending_queue_ = false;
    youtube_pending_queue_url_.clear();
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    youtube_preview_ = false;
    youtube_pending_play_ = false;
    youtube_pending_queue_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_query_.clear();
    youtube_search_kind_ = YouTubeSearchKind::Songs;
    youtube_search_title_.clear();
    youtube_search_tracks_.clear();
    youtube_search_state_.reset();
    youtube_playlist_search_state_.reset();
    youtube_search_error_.clear();
    youtube_song_search_cache_.clear();
    youtube_playlist_search_cache_.clear();
    youtube_song_search_cache_query_.clear();
    youtube_playlist_search_cache_query_.clear();
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubeSearch;
    spec.title = L"YouTube Songs";
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

void App::restore_youtube_search()
{
    // Breadcrumb back from a playlist preview: the search query/kind/results
    // are preserved (preview opening no longer clears them), so return to
    // the exact results the user came from instead of an empty search.
    youtube_search_error_.clear();
    youtube_preview_ = false;
    youtube_pending_play_ = false;
    youtube_pending_queue_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    youtube_search_error_.clear();
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubeSearch;
    spec.title = !youtube_search_title_.empty()
                     ? youtube_search_title_
                     : (youtube_search_kind_ == YouTubeSearchKind::Playlists
                            ? L"YouTube Playlists"
                            : L"YouTube Songs");
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

void App::open_last_search(int source, size_t index)
{
    if (source == 2) {
        if (index >= settings_.radio_last_searches.size())
            return;
        const std::wstring query =
            last_search_query_of(settings_.radio_last_searches[index]);
        // Already open (including loading / empty / error): never reload.
        if (view_mode_ == ViewMode::RadioSearch && radio_query_ == query)
            return;
        if (query == radio_query_ && !radio_search_title_.empty() &&
            !radio_search_tracks_.empty()) {
            restore_radio_search();
            return;
        }
        // Cached results reopen instantly; only a freshly typed search
        // (start_radio_search from the search box) bypasses this cache.
        if (const std::vector<Track>* hit = find_search_cache(radio_result_cache_, query)) {
            radio_query_ = query;
            radio_search_tracks_ = *hit;
            radio_search_title_ = query;
            radio_search_shown_ = std::min<size_t>(25, hit->size());
            radio_has_more_ = hit->size() >= 25;
            radio_search_error_.clear();
            restore_radio_search();
            return;
        }
        start_radio_search(query);
        return;
    }
    const YouTubeSearchKind kind =
        source == 1 ? YouTubeSearchKind::Playlists : YouTubeSearchKind::Songs;
    const std::vector<std::wstring>& history =
        kind == YouTubeSearchKind::Songs ? settings_.youtube_last_song_searches
                                         : settings_.youtube_last_playlist_searches;
    if (index >= history.size())
        return;
    const std::wstring query = last_search_query_of(history[index]);
    // Already open (including loading / empty / error): never reload.
    if (view_mode_ == ViewMode::YouTubeSearch && youtube_search_kind_ == kind &&
        youtube_query_ == query)
        return;
    if (query == youtube_query_ && youtube_search_kind_ == kind &&
        !youtube_search_title_.empty() && !youtube_search_tracks_.empty()) {
        restore_youtube_search();
        return;
    }
    // Cached results reopen instantly (sidebar history click); a freshly
    // typed search in the search box always runs a new network search.
    const SearchResultCache& result_cache =
        kind == YouTubeSearchKind::Songs ? youtube_song_result_cache_
                                         : youtube_playlist_result_cache_;
    if (const std::vector<Track>* hit = find_search_cache(result_cache, query)) {
        youtube_search_kind_ = kind;
        youtube_query_ = query;
        youtube_search_tracks_ = *hit;
        youtube_search_title_ = query;
        youtube_search_shown_ = std::min<size_t>(25, hit->size());
        youtube_has_more_[static_cast<int>(kind)] = hit->size() >= 25;
        std::vector<Track>& single_cache =
            kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                             : youtube_playlist_search_cache_;
        std::wstring& single_query = kind == YouTubeSearchKind::Songs
                                         ? youtube_song_search_cache_query_
                                         : youtube_playlist_search_cache_query_;
        single_cache = *hit;
        single_query = query;
        youtube_search_error_.clear();
        restore_youtube_search();
        return;
    }
    // Assign the kind directly: set_youtube_search_kind() would switch or
    // re-run for the old query first. start_youtube_search then performs
    // the view switch for the new query/kind.
    youtube_search_kind_ = kind;
    start_youtube_search(query);
}

int App::active_last_search_index() const
{
    if (view_mode_ == ViewMode::YouTubeSearch && !youtube_search_title_.empty()) {
        return find_last_search(youtube_search_kind_ == YouTubeSearchKind::Songs
                                    ? settings_.youtube_last_song_searches
                                    : settings_.youtube_last_playlist_searches,
                                youtube_search_title_);
    }
    if (view_mode_ == ViewMode::RadioSearch && !radio_search_title_.empty())
        return find_last_search(settings_.radio_last_searches, radio_search_title_);
    return -1;
}

void App::play_youtube_search_playlist(int row)
{
    if (view_mode_ != ViewMode::YouTubeSearch ||
        youtube_search_kind_ == YouTubeSearchKind::Songs)
        return;
    if (row < 0 || static_cast<size_t>(row) >= visible_.size())
        return;
    const uint32_t index = visible_[static_cast<size_t>(row)];
    if (index >= youtube_search_tracks_.size())
        return;
    const YouTubeUrlInfo info = parse_youtube_url(youtube_search_tracks_[index].path);
    if (!info.valid)
        return;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == info.playlist_id) {
            open_youtube_playlist(static_cast<int>(i));
            if (!visible_.empty())
                play_visible_rows({ 0 }, 0);
            return;
        }
    }
    // Unsaved playlist: import as preview, then play from the top when the
    // import lands (see drain_youtube_imports).
    youtube_pending_play_ = true;
    youtube_pending_play_url_ = info.canonical_url;
    youtube_pending_queue_ = false;
    youtube_pending_queue_url_.clear();
    youtube_pending_generation_ = user_play_generation_;
    launch_youtube_import(info.canonical_url, info.playlist_id, -1, false);
}

void App::open_youtube_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return;
    const bool home = youtube_playlists_[static_cast<size_t>(index)].id == kYouTubeHomePlaylistId;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index && !settings_.explorer_view) {
        if (home)
            maybe_start_youtube_home_refresh(false);
        return; // already open: never reload or reset scroll
    }
    if (youtube_playlist_error_index_ == index) {
        youtube_playlist_error_index_ = -1;
        youtube_playlist_error_.clear();
    }
    youtube_query_.clear();
    youtube_search_state_.reset();
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubePlaylist;
    spec.title = youtube_playlists_[static_cast<size_t>(index)].title;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    youtube_playlist_index_ = index;
    youtube_sort_column_ = -1;
    youtube_sort_desc_ = false;
    if (home)
        maybe_start_youtube_home_refresh(false);
    ensure_youtube_library(index);
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

namespace {

std::wstring sanitize_history_field(const std::wstring& value)
{
    std::wstring out;
    out.reserve(value.size());
    for (wchar_t ch : value) {
        out.push_back(ch == L'\t' || ch == L'\r' || ch == L'\n' ? L' ' : ch);
    }
    return out;
}

std::wstring format_play_history_entry(const Track& track, bool radio)
{
    std::wstring entry = radio ? L"1" : L"0";
    entry += L'\t' + sanitize_history_field(track.path);
    entry += L'\t' + sanitize_history_field(track.title);
    entry += L'\t' + sanitize_history_field(track.artist);
    entry += L'\t' + sanitize_history_field(track.album);
    entry += L'\t' + sanitize_history_field(track.format_ext);
    entry += L'\t' + std::to_wstring(track.duration_sec);
    // INI values are trimmed, so only emit trailing optional fields when set.
    const std::wstring artwork = sanitize_history_field(track.artwork_url);
    const std::wstring homepage = sanitize_history_field(track.radio_homepage);
    if (!homepage.empty())
        entry += L'\t' + artwork + L'\t' + homepage;
    else if (!artwork.empty())
        entry += L'\t' + artwork;
    return entry;
}

bool parse_play_history_entry(const std::wstring& entry, Track& track, bool& radio)
{
    std::vector<std::wstring> fields;
    size_t begin = 0;
    while (fields.size() < 9) {
        const size_t tab = entry.find(L'\t', begin);
        if (tab == std::wstring::npos) {
            fields.push_back(entry.substr(begin));
            break;
        }
        fields.push_back(entry.substr(begin, tab - begin));
        begin = tab + 1;
    }
    if (fields.size() < 2 || fields[1].empty())
        return false;
    radio = fields[0] == L"1";
    track = Track{};
    track.path = fields[1];
    if (fields.size() > 2)
        track.title = fields[2];
    if (fields.size() > 3)
        track.artist = fields[3];
    if (fields.size() > 4)
        track.album = fields[4];
    if (fields.size() > 5)
        track.format_ext = fields[5];
    if (fields.size() > 6) {
        wchar_t* end = nullptr;
        const double value = std::wcstod(fields[6].c_str(), &end);
        if (end && end != fields[6].c_str() && value >= 0.0 && value < 1e9)
            track.duration_sec = value;
    }
    if (fields.size() > 7)
        track.artwork_url = fields[7];
    if (fields.size() > 8)
        track.radio_homepage = fields[8];
    return true;
}

} // namespace

void App::persist_play_history()
{
    std::vector<std::wstring> items;
    const size_t start = play_history_.size() > 50 ? play_history_.size() - 50 : 0;
    items.reserve(play_history_.size() - start);
    for (size_t i = start; i < play_history_.size(); ++i)
        items.push_back(format_play_history_entry(play_history_[i].track,
                                                 play_history_[i].radio));
    if (items == settings_.playback_history)
        return;
    settings_.playback_history = std::move(items);
    save_settings_now();
}

void App::restore_play_history_from_settings()
{
    play_history_.clear();
    for (const std::wstring& entry : settings_.playback_history) {
        PlaybackHistoryEntry item;
        if (parse_play_history_entry(entry, item.track, item.radio))
            play_history_.push_back(std::move(item));
    }
    if (play_history_.size() > 50) {
        play_history_.erase(play_history_.begin(),
                            play_history_.end() - static_cast<std::ptrdiff_t>(50));
    }
}

void App::record_play_history(const Track& track, bool radio)
{
    if (suppress_play_history_ || track.path.empty())
        return;
    if (!play_history_.empty() && play_history_.back().radio == radio &&
        play_history_.back().track.path == track.path)
        return;
    PlaybackHistoryEntry entry;
    entry.track = track;
    entry.radio = radio;
    play_history_.push_back(std::move(entry));
    if (play_history_.size() > 100)
        play_history_.erase(play_history_.begin());
    persist_play_history();
}

void App::refresh_youtube_home()
{
    maybe_start_youtube_home_refresh(true);
    if (youtube_home_view()) {
        recompute_view();
        main_window_.on_view_changed(false, false);
    }
    main_window_.invalidate_all();
}

int App::youtube_home_index() const
{
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == kYouTubeHomePlaylistId)
            return static_cast<int>(i);
    }
    return -1;
}

bool App::youtube_home_view() const
{
    if (view_mode_ != ViewMode::YouTubePlaylist || youtube_preview_)
        return false;
    return youtube_playlist_index_ >= 0 &&
           static_cast<size_t>(youtube_playlist_index_) < youtube_playlists_.size() &&
           youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id ==
               kYouTubeHomePlaylistId;
}

bool App::queue_origin_is_youtube_home() const
{
    if (!has_queue_origin_ || queue_origin_view_.kind != TabViewKind::YTPlaylist)
        return false;
    const int home_index = youtube_home_index();
    return home_index >= 0 && queue_origin_view_.playlist_index == home_index;
}

void App::maybe_extend_youtube_home()
{
    if (youtube_home_fetch_ || youtube_home_exhausted_)
        return;
    const int home_index = youtube_home_index();
    if (home_index < 0)
        return;
    const bool origin_home =
        has_queue_origin_ && queue_origin_view_.kind == TabViewKind::YTPlaylist &&
        queue_origin_view_.playlist_index == home_index && !radio_active_;
    if (!youtube_home_view() && !origin_home)
        return;
    YouTubePlaylist& home = youtube_playlists_[static_cast<size_t>(home_index)];
    if (home.entries.empty())
        return;
    if (home.entries.size() >= 200) {
        youtube_home_exhausted_ = true;
        return;
    }
    std::vector<std::wstring> seeds;
    std::unordered_set<std::wstring> excluded;
    std::unordered_set<std::wstring> excluded_songs;
    for (const YouTubeEntry& entry : home.entries) {
        if (!entry.id.empty())
            excluded.insert(entry.id);
        const std::wstring key = youtube_song_key(entry.channel, entry.title);
        if (!key.empty())
            excluded_songs.insert(key);
    }
    for (size_t i = home.entries.size(); i-- > 0 && seeds.size() < 1;) {
        const std::wstring& id = home.entries[i].id;
        if (youtube_mix_url(id).empty())
            continue;
        if (std::find(seeds.begin(), seeds.end(), id) == seeds.end())
            seeds.push_back(id);
    }
    for (const std::wstring& entry : settings_.youtube_listen_history) {
        const std::wstring id = youtube_listen_id_of(entry);
        if (!id.empty())
            excluded.insert(id);
        const std::wstring key = youtube_song_key(youtube_listen_artist_of(entry),
                                                  youtube_listen_title_of(entry));
        if (!key.empty())
            excluded_songs.insert(key);
    }
    for (const std::wstring& entry : settings_.local_listen_history) {
        const std::wstring query = local_listen_query_of(entry);
        if (query.empty())
            continue;
        const std::wstring key =
            youtube_song_key(local_listen_artist_of(entry), local_listen_title_of(entry));
        if (!key.empty())
            excluded_songs.insert(key);
    }
    if (seeds.empty())
        return;
    auto state = std::make_shared<YouTubeHomeFetch>();
    state->append = true;
    youtube_home_fetch_ = state;
    const int subgenre_pct =
        settings_.recommend_custom_balance ? settings_.recommend_subgenre_pct : -1;
    std::thread([state, seeds, excluded, excluded_songs, subgenre_pct]() {
        std::vector<std::vector<YouTubeEntry>> listings;
        int seed_year = 0;
        for (const std::wstring& id : seeds) {
            const std::wstring url = youtube_mix_url(id);
            if (url.empty())
                continue;
            std::wstring title;
            std::vector<YouTubeEntry> entries;
            std::wstring error;
            int fetched_year = 0;
            if (fetch_youtube_listing(url, title, entries, error, 40, &fetched_year) &&
                !entries.empty()) {
                if (!seed_year)
                    seed_year = fetched_year;
                listings.push_back(std::move(entries));
            }
        }
        std::vector<YouTubeEntry> merged =
            youtube_home_entries(listings, excluded, 24, 4, excluded_songs, seed_year,
                                 subgenre_pct);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->entries = std::move(merged);
        state->ok = !state->entries.empty();
        state->done = true;
    }).detach();
    if (youtube_home_view())
        main_window_.invalidate_toolbar(false);
}

void App::record_youtube_listened(const std::wstring& video_id, const std::wstring& artist,
                                  const std::wstring& title)
{
    if (push_youtube_listen_history(settings_.youtube_listen_history, video_id,
                                    static_cast<long long>(std::time(nullptr)), artist,
                                    title))
        save_settings_now();
}

void App::record_local_listened(const Track& track)
{
    const std::wstring title =
        track.title.empty() ? path_display_name(track.path) : track.title;
    if (push_local_listen_history(settings_.local_listen_history, track.artist, title,
                                  static_cast<long long>(std::time(nullptr))))
        save_settings_now();
}

void App::maybe_start_youtube_home_refresh(bool force)
{
    if (youtube_home_fetch_)
        return;
    int home_index = -1;
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == kYouTubeHomePlaylistId) {
            home_index = static_cast<int>(i);
            break;
        }
    }
    if (home_index < 0)
        return;
    YouTubePlaylist& home = youtube_playlists_[static_cast<size_t>(home_index)];
    struct HomeSeed {
        long long ts = 0;
        std::wstring video_id; // YouTube history seed
        std::wstring query;    // local history seed (resolved via YouTube search)
    };
    std::vector<HomeSeed> all;
    std::unordered_set<std::wstring> excluded;
    std::unordered_set<std::wstring> excluded_songs;
    for (const std::wstring& entry : settings_.youtube_listen_history) {
        const std::wstring id = youtube_listen_id_of(entry);
        if (id.empty() || youtube_mix_url(id).empty())
            continue;
        excluded.insert(id);
        HomeSeed seed;
        seed.ts = youtube_listen_ts_of(entry);
        seed.video_id = id;
        const std::wstring song = youtube_song_key(youtube_listen_artist_of(entry),
                                                   youtube_listen_title_of(entry));
        if (!song.empty())
            excluded_songs.insert(song);
        all.push_back(std::move(seed));
    }
    for (const std::wstring& entry : settings_.local_listen_history) {
        const std::wstring query = local_listen_query_of(entry);
        if (query.empty())
            continue;
        HomeSeed seed;
        seed.ts = local_listen_ts_of(entry);
        seed.query = query;
        const std::wstring song = youtube_song_key(local_listen_artist_of(entry),
                                                   local_listen_title_of(entry));
        if (!song.empty())
            excluded_songs.insert(song);
        all.push_back(std::move(seed));
    }
    std::stable_sort(all.begin(), all.end(),
                     [](const HomeSeed& a, const HomeSeed& b) { return a.ts > b.ts; });
    // One recent seed keeps For you in the same genre lane (no cross-genre
    // jumps from merging unrelated listening history).
    std::vector<HomeSeed> seeds;
    if (!all.empty())
        seeds.push_back(all.front());
    if (seeds.empty())
        return;
    const std::wstring top_key = seeds.front().video_id.empty()
                                     ? L"local:" + text_fold_key(seeds.front().query)
                                     : seeds.front().video_id;
    if (!force && top_key == settings_.youtube_home_seed && !home.entries.empty())
        return;
    youtube_home_error_.clear();
    youtube_home_exhausted_ = false;
    auto state = std::make_shared<YouTubeHomeFetch>();
    state->seed = top_key;
    youtube_home_fetch_ = state;
    const int subgenre_pct =
        settings_.recommend_custom_balance ? settings_.recommend_subgenre_pct : -1;
    std::thread([state, seeds, excluded, excluded_songs, subgenre_pct]() {
        std::unordered_set<std::wstring> local_excluded = excluded;
        std::vector<std::vector<YouTubeEntry>> listings;
        int seed_year = 0;
        for (const HomeSeed& seed : seeds) {
            std::wstring video_id = seed.video_id;
            std::vector<YouTubeEntry> fallback;
            if (video_id.empty()) {
                // Local seed: resolve "artist title" to a YouTube video first.
                std::vector<YouTubeEntry> results;
                std::wstring error;
                if (search_youtube_songs(seed.query, results, error, 5) &&
                    !results.empty()) {
                    video_id = results.front().id;
                    local_excluded.insert(video_id);
                    fallback = std::move(results);
                }
            }
            if (video_id.empty()) {
                if (!fallback.empty())
                    listings.push_back(std::move(fallback));
                continue;
            }
            const std::wstring url = youtube_mix_url(video_id);
            bool fetched = false;
            if (!url.empty()) {
                std::wstring title;
                std::vector<YouTubeEntry> entries;
                std::wstring error;
                int fetched_year = 0;
                if (fetch_youtube_listing(url, title, entries, error, 40, &fetched_year) &&
                    !entries.empty()) {
                    if (!seed_year)
                        seed_year = fetched_year;
                    listings.push_back(std::move(entries));
                    fetched = true;
                }
            }
            if (!fetched && !fallback.empty())
                listings.push_back(std::move(fallback));
        }
        std::vector<YouTubeEntry> merged =
            youtube_home_entries(listings, local_excluded, 40, 4, excluded_songs, seed_year,
                                 subgenre_pct);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->entries = std::move(merged);
        state->ok = !state->entries.empty();
        state->done = true;
    }).detach();
    if (youtube_home_view()) {
        main_window_.on_view_changed(false, false);
        main_window_.invalidate_toolbar(false);
    }
}

void App::drain_youtube_home()
{
    if (!youtube_home_fetch_)
        return;
    const std::shared_ptr<YouTubeHomeFetch> state = youtube_home_fetch_;
    std::vector<YouTubeEntry> entries;
    std::wstring seed;
    bool ok = false;
    bool append = false;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        append = state->append;
        seed = state->seed;
        entries = std::move(state->entries);
    }
    youtube_home_fetch_.reset();
    const int home_index = youtube_home_index();
    if (home_index < 0)
        return;
    if (append) {
        YouTubePlaylist& home = youtube_playlists_[static_cast<size_t>(home_index)];
        std::vector<YouTubeEntry> added_entries;
        if (ok) {
            std::unordered_set<std::wstring> existing;
            for (const YouTubeEntry& entry : home.entries) {
                if (!entry.id.empty())
                    existing.insert(entry.id);
            }
            for (const YouTubeEntry& entry : entries) {
                if (entry.id.empty() || !existing.insert(entry.id).second)
                    continue;
                home.entries.push_back(entry);
                added_entries.push_back(entry);
            }
        }
        if (!added_entries.empty()) {
            save_youtube_playlists(youtube_playlists_);
            if (youtube_home_view() && youtube_playlist_index_ == home_index) {
                ensure_youtube_library(home_index);
                recompute_view();
                main_window_.on_view_changed(true, false);
            }
            const bool origin_home =
                has_queue_origin_ && queue_origin_view_.kind == TabViewKind::YTPlaylist &&
                queue_origin_view_.playlist_index == home_index && !radio_active_;
            if (origin_home && queue_.size() > 1) {
                for (const YouTubeEntry& entry : added_entries)
                    queue_.append(youtube_entry_to_track(entry, home.title));
                main_window_.on_queue_changed();
            }
            main_window_.on_saved_playlists_changed();
        } else {
            youtube_home_exhausted_ = true;
            status_note_ = ok ? L"No more recommendations right now."
                              : L"Could not load more recommendations.";
            main_window_.invalidate_transport();
        }
        if (youtube_home_view())
            main_window_.invalidate_toolbar(false);
        return;
    }
    if (ok) {
        youtube_playlists_[static_cast<size_t>(home_index)].entries = std::move(entries);
        settings_.youtube_home_seed = seed;
        youtube_home_error_.clear();
        save_youtube_playlists(youtube_playlists_);
        save_settings_now();
        if (youtube_home_view() && youtube_playlist_index_ == home_index) {
            ensure_youtube_library(home_index);
            recompute_view();
            main_window_.on_view_changed(true, false);
        }
        main_window_.on_saved_playlists_changed();
    } else {
        if (youtube_playlists_[static_cast<size_t>(home_index)].entries.empty())
            youtube_home_error_ = L"Could not load recommendations.";
        if (youtube_home_view())
            main_window_.on_view_changed(false, false);
    }
    if (youtube_home_view())
        main_window_.invalidate_toolbar(false);
}

void App::open_youtube_preview_view()
{
    if (!youtube_preview_)
        return;
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    // Keep youtube_query_/kind/tracks/title: breadcrumb back from the
    // preview restores this exact search (restore_youtube_search).
    youtube_search_state_.reset();
    YouTubePlaylist preview = youtube_preview_playlist_;
    ViewStateSpec spec;
    spec.mode = ViewMode::YouTubePlaylist;
    spec.title = preview.title;
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    youtube_preview_ = true;
    youtube_preview_playlist_ = std::move(preview);
    youtube_sort_column_ = -1;
    youtube_sort_desc_ = false;
    ensure_youtube_library(-1);
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_saved_playlists_changed();
}

bool App::save_youtube_preview()
{
    if (!youtube_preview_)
        return false;
    for (const YouTubePlaylist& existing : youtube_playlists_) {
        if (existing.id == youtube_preview_playlist_.id) {
            status_error_ = L"This playlist is already in YouTube.";
            main_window_.on_playback_changed();
            return false;
        }
    }
    youtube_playlists_.push_back(youtube_preview_playlist_);
    youtube_playlist_index_ = static_cast<int>(youtube_playlists_.size()) - 1;
    youtube_preview_ = false;
    youtube_preview_playlist_ = YouTubePlaylist{};
    save_youtube_playlists(youtube_playlists_);
    ensure_youtube_library(youtube_playlist_index_);
    recompute_view();
    status_error_.clear();
    main_window_.on_view_changed(false, false);
    main_window_.on_saved_playlists_changed();
    main_window_.on_playback_changed();
    return true;
}

bool App::rename_youtube_playlist(int index, const std::wstring& name)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return false;
    const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    if (playlist.id == kYouTubeLikedPlaylistId || playlist.id == kYouTubeHomePlaylistId)
        return false;
    if (!youtube_playlist_rename_error(index, name).empty())
        return false;
    std::wstring title;
    for (wchar_t ch : name) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            title.push_back(ch);
    }
    const size_t first = title.find_first_not_of(L" ");
    if (first == std::wstring::npos)
        return false;
    const size_t last = title.find_last_not_of(L" ");
    title = title.substr(first, last - first + 1);
    if (title.empty())
        return false;
    if (title == playlist.title)
        return true;
    youtube_playlists_[static_cast<size_t>(index)].title = title;
    save_youtube_playlists(youtube_playlists_);
    // Keep "Queue · <name>" and the queue-origin label in sync with the
    // renamed playlist (same as local playlist renames).
    if (has_queue_origin_ && queue_origin_view_.kind == TabViewKind::YTPlaylist &&
        (queue_origin_view_.playlist_key == playlist.id ||
         queue_origin_view_.playlist_index == index)) {
        queue_origin_view_.title = title;
        save_session_now();
        main_window_.on_queue_changed();
    }
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index) {
        ensure_youtube_library(index);
        recompute_view();
        main_window_.on_view_changed(true, false);
    }
    main_window_.on_saved_playlists_changed();
    return true;
}

std::wstring App::youtube_playlist_rename_error(int index,
                                                const std::wstring& new_name) const
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()))
        return L"Playlist not found.";
    const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    if (playlist.id == kYouTubeLikedPlaylistId)
        return L"Liked Songs cannot be renamed.";
    if (playlist.id == kYouTubeHomePlaylistId)
        return L"For you cannot be renamed.";
    std::wstring title;
    for (wchar_t ch : new_name) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            title.push_back(ch);
    }
    const size_t first = title.find_first_not_of(L" ");
    if (first == std::wstring::npos)
        return L"Enter a name.";
    const size_t last = title.find_last_not_of(L" ");
    title = title.substr(first, last - first + 1);
    if (title.empty())
        return L"Enter a name.";
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (static_cast<int>(i) == index)
            continue;
        if (text_fold_equals(youtube_playlists_[i].title, title))
            return L"A playlist named \"" + title + L"\" already exists.";
    }
    return std::wstring();
}

int App::remove_youtube_playlists(const std::vector<int>& indices)
{
    const int count = static_cast<int>(youtube_playlists_.size());
    std::vector<size_t> remove;
    for (int index : indices) {
        if (index < 0 || index >= count)
            continue;
        const size_t pos = static_cast<size_t>(index);
        if (youtube_playlists_[pos].id == kYouTubeLikedPlaylistId ||
            youtube_playlists_[pos].id == kYouTubeHomePlaylistId)
            continue;
        if (std::find(remove.begin(), remove.end(), pos) == remove.end())
            remove.push_back(pos);
    }
    if (remove.empty())
        return 0;
    std::sort(remove.begin(), remove.end());
    std::vector<std::wstring> removed_ids;
    removed_ids.reserve(remove.size());
    for (size_t pos : remove)
        removed_ids.push_back(youtube_playlists_[pos].id);
    std::wstring active_id;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ >= 0 && youtube_playlist_index_ < count) {
        active_id = youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id;
    }

    for (auto it = youtube_imports_.begin(); it != youtube_imports_.end();) {
        const std::shared_ptr<YouTubePendingImport>& pending = *it;
        const bool removed_id =
            std::find(removed_ids.begin(), removed_ids.end(), pending->id) != removed_ids.end();
        const bool removed_index =
            pending->replace_index >= 0 &&
            std::binary_search(remove.begin(), remove.end(),
                               static_cast<size_t>(pending->replace_index));
        if (removed_id || removed_index) {
            it = youtube_imports_.erase(it);
            continue;
        }
        if (pending->replace_index >= 0) {
            int shift = 0;
            for (size_t pos : remove) {
                if (static_cast<int>(pos) < pending->replace_index)
                    ++shift;
            }
            pending->replace_index -= shift;
        }
        ++it;
    }

    // Keep the queue-origin view pointing at the same playlist (or drop it
    // when that playlist itself was removed) so "Go to song" can never
    // resolve to a different playlist after index shifts.
    bool origin_removed = false;
    int origin_shift = 0;
    if (queue_origin_view_.kind == TabViewKind::YTPlaylist) {
        for (size_t pos : remove) {
            if (static_cast<int>(pos) == queue_origin_view_.playlist_index)
                origin_removed = true;
            else if (static_cast<int>(pos) < queue_origin_view_.playlist_index)
                ++origin_shift;
        }
    }
    for (auto it = remove.rbegin(); it != remove.rend(); ++it) {
        youtube_playlists_.erase(
            youtube_playlists_.begin() +
            static_cast<std::vector<YouTubePlaylist>::difference_type>(*it));
    }
    if (origin_removed) {
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
    } else if (origin_shift > 0) {
        queue_origin_view_.playlist_index -= origin_shift;
    }
    // Drop remembered tab views pointing at the removed playlists so a later
    // tab switch can never resolve to a stale/wrong playlist.
    for (int tab = 0; tab < 3; ++tab) {
        if (!tab_memory_valid_[tab])
            continue;
        if (tab_memory_[tab].kind == TabViewKind::YTPlaylist &&
            std::find(removed_ids.begin(), removed_ids.end(),
                      tab_memory_[tab].playlist_key) != removed_ids.end()) {
            tab_memory_valid_[tab] = false;
        }
    }
    save_youtube_playlists(youtube_playlists_);
    if (origin_removed && main_window_.hwnd())
        main_window_.on_queue_changed();
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_) {
        int active_index = -1;
        if (!active_id.empty()) {
            for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                if (youtube_playlists_[i].id == active_id) {
                    active_index = static_cast<int>(i);
                    break;
                }
            }
        }
        if (!active_id.empty() && active_index < 0) {
            // The playlist being viewed was removed: stay in YouTube (open
            // Liked Songs) instead of dropping to the local library/tab.
            youtube_playlist_index_ = -1;
            const int liked = ensure_youtube_liked_playlist();
            if (liked >= 0) {
                open_youtube_playlist(liked);
            } else {
                ViewStateSpec spec;
                spec.reset_explorer_view = !settings_.explorer_view;
                switch_view(std::move(spec));
                recompute_view();
                main_window_.on_view_changed(false, true);
            }
        } else if (active_index >= 0) {
            youtube_playlist_index_ = active_index;
        }
    }
    main_window_.on_saved_playlists_changed();
    return static_cast<int>(remove.size());
}

void App::remove_youtube_playlist(int index)
{
    remove_youtube_playlists({ index });
}

int App::create_youtube_playlist(const std::wstring& name)
{
    std::vector<std::wstring> existing;
    existing.reserve(youtube_playlists_.size());
    for (const YouTubePlaylist& playlist : youtube_playlists_)
        existing.push_back(playlist.title);
    YouTubePlaylist playlist;
    playlist.title = make_unique_playlist_name(existing, name);
    playlist.id = next_local_youtube_playlist_id(youtube_playlists_);
    playlist.url = kYouTubeLocalPlaylistUrl;
    youtube_playlists_.push_back(std::move(playlist));
    save_youtube_playlists(youtube_playlists_);
    status_note_.clear();
    status_error_.clear();
    main_window_.on_saved_playlists_changed();
    return static_cast<int>(youtube_playlists_.size()) - 1;
}

int App::ensure_youtube_liked_playlist()
{
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == kYouTubeLikedPlaylistId)
            return static_cast<int>(i);
    }
    YouTubePlaylist playlist;
    playlist.id = kYouTubeLikedPlaylistId;
    playlist.url = kYouTubeLocalPlaylistUrl;
    playlist.title = kLikedSongsName;
    youtube_playlists_.insert(youtube_playlists_.begin(), std::move(playlist));
    save_youtube_playlists(youtube_playlists_);
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ >= 0) {
        ++youtube_playlist_index_;
    }
    main_window_.on_saved_playlists_changed();
    return 0;
}

int App::ensure_youtube_home_playlist()
{
    for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
        if (youtube_playlists_[i].id == kYouTubeHomePlaylistId) {
            if (youtube_playlists_[i].title != kYouTubeHomeName) {
                youtube_playlists_[i].title = kYouTubeHomeName;
                save_youtube_playlists(youtube_playlists_);
            }
            return static_cast<int>(i);
        }
    }
    YouTubePlaylist playlist;
    playlist.id = kYouTubeHomePlaylistId;
    playlist.url = kYouTubeLocalPlaylistUrl;
    playlist.title = kYouTubeHomeName;
    youtube_playlists_.push_back(std::move(playlist));
    save_youtube_playlists(youtube_playlists_);
    main_window_.on_saved_playlists_changed();
    return static_cast<int>(youtube_playlists_.size()) - 1;
}

int App::ensure_local_liked_playlist()
{
    const int existing = find_saved_playlist(kLikedSongsName);
    if (existing >= 0)
        return existing;
    SavedPlaylist playlist;
    playlist.name = kLikedSongsName;
    if (!save_playlist(playlist.name, playlist.tracks))
        return -1;
    const std::wstring active_name = active_saved_playlist_name();
    saved_playlists_.push_back(std::move(playlist));
    sort_saved_playlists();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        saved_playlist_index_ =
            active_name.empty() ? -1 : find_saved_playlist(active_name);
        if (saved_playlist_index_ >= 0)
            view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    main_window_.on_saved_playlists_changed();
    return find_saved_playlist(kLikedSongsName);
}

int App::add_tracks_to_liked_songs(const std::vector<Track>& tracks)
{
    std::vector<Track> local;
    std::vector<Track> youtube;
    std::vector<Track> radio;
    for (const Track& track : tracks) {
        if (track.path.empty())
            continue;
        if (is_youtube_track_path(track.path)) {
            youtube.push_back(track);
            continue;
        }
        const std::wstring lower = to_lower_ascii(track.path);
        if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0) {
            radio.push_back(track);
            continue;
        }
        local.push_back(track);
    }
    int added = 0;
    if (!local.empty()) {
        const int index = ensure_local_liked_playlist();
        if (index >= 0) {
            const int local_added = add_tracks_to_saved_playlist(index, local);
            added += local_added;
            status_error_.clear();
            if (local_added <= 0) {
                status_note_ = L"Already in Liked Songs.";
            } else {
                status_note_ = L"Added " + std::to_wstring(local_added) +
                               (local_added == 1 ? L" track to Liked Songs."
                                                 : L" tracks to Liked Songs.");
            }
            main_window_.on_playback_changed();
        }
    }
    if (!youtube.empty()) {
        const int index = ensure_youtube_liked_playlist();
        if (index >= 0)
            added += add_tracks_to_youtube_playlist(index, youtube);
    }
    for (const Track& station : radio) {
        if (add_radio_to_liked_songs(station))
            ++added;
    }
    return added;
}

int App::remove_tracks_from_saved_playlist(int index, const std::vector<std::wstring>& paths)
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()) || paths.empty())
        return 0;
    std::vector<std::wstring> keys;
    keys.reserve(paths.size());
    for (const std::wstring& path : paths) {
        if (!path.empty())
            keys.push_back(path_fold_key(path));
    }
    if (keys.empty())
        return 0;
    SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(index)];
    const std::vector<Track> backup = playlist.tracks;
    playlist.tracks.erase(
        std::remove_if(playlist.tracks.begin(), playlist.tracks.end(), [&keys](const Track& item) {
            return std::find(keys.begin(), keys.end(), path_fold_key(item.path)) != keys.end();
        }),
        playlist.tracks.end());
    const int removed = static_cast<int>(backup.size() - playlist.tracks.size());
    if (removed <= 0)
        return 0;
    if (!save_playlist(playlist.name, playlist.tracks)) {
        playlist.tracks = backup;
        return 0;
    }
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ == index) {
        playlist_library_.set_tracks(std::vector<Track>(playlist.tracks));
        recompute_view();
        main_window_.on_view_changed(true, false);
    } else {
        main_window_.on_saved_playlists_changed();
    }
    return removed;
}

PlaylistChoiceData App::playlist_choice_data(const Track& track) const
{
    PlaylistChoiceData data;
    if (track.path.empty())
        return data;
    if (is_youtube_track_path(track.path)) {
        data.source = PlaylistChoiceSource::YouTube;
        const std::wstring video = youtube_video_id_from_path(track.path);
        for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
            const YouTubePlaylist& playlist = youtube_playlists_[i];
            // Only the user's own playlists are manipulable; the shipped
            // curated catalogue/feed stay anchored and never appear here.
            if (playlist.id != kYouTubeLikedPlaylistId &&
                is_curated_youtube_playlist_id(playlist.id))
                continue;
            PlaylistChoiceEntry entry;
            entry.id = static_cast<int>(i);
            entry.name = playlist.title;
            entry.song_count = playlist.entries.size();
            entry.liked = playlist.id == kYouTubeLikedPlaylistId;
            for (const YouTubeEntry& item : playlist.entries) {
                if (item.id == video) {
                    entry.checked = true;
                    break;
                }
            }
            data.entries.push_back(std::move(entry));
        }
        return data;
    }
    const std::wstring lower = to_lower_ascii(track.path);
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0) {
        data.source = PlaylistChoiceSource::Radio;
        PlaylistChoiceEntry entry;
        entry.id = 0;
        entry.name = kLikedSongsName;
        entry.song_count = settings_.user_radios.size();
        entry.checked = is_track_liked(track);
        entry.liked = true;
        data.entries.push_back(std::move(entry));
        return data;
    }
    data.source = PlaylistChoiceSource::Local;
    const std::wstring key = path_fold_key(track.path);
    auto make_entry = [&](size_t i) {
        const SavedPlaylist& playlist = saved_playlists_[i];
        PlaylistChoiceEntry entry;
        entry.id = static_cast<int>(i);
        entry.name = playlist.name;
        entry.song_count = playlist.tracks.size();
        entry.liked = text_fold_equals(playlist.name, kLikedSongsName);
        for (const Track& item : playlist.tracks) {
            if (path_fold_key(item.path) == key) {
                entry.checked = true;
                break;
            }
        }
        return entry;
    };
    for (size_t i = 0; i < saved_playlists_.size(); ++i) {
        if (text_fold_equals(saved_playlists_[i].name, kLikedSongsName))
            data.entries.push_back(make_entry(i));
    }
    for (size_t i = 0; i < saved_playlists_.size(); ++i) {
        if (!text_fold_equals(saved_playlists_[i].name, kLikedSongsName))
            data.entries.push_back(make_entry(i));
    }
    return data;
}

void App::apply_playlist_choice(const Track& track, const std::vector<int>& selected_ids)
{
    if (track.path.empty())
        return;
    std::unordered_set<int> selected(selected_ids.begin(), selected_ids.end());
    if (is_youtube_track_path(track.path)) {
        const std::wstring video = youtube_video_id_from_path(track.path);
        const size_t count = youtube_playlists_.size();
        for (size_t i = 0; i < count; ++i) {
            // Hidden curated playlists were not offered: never toggle them.
            if (youtube_playlists_[i].id != kYouTubeLikedPlaylistId &&
                is_curated_youtube_playlist_id(youtube_playlists_[i].id))
                continue;
            bool have = false;
            for (const YouTubeEntry& item : youtube_playlists_[i].entries) {
                if (item.id == video) {
                    have = true;
                    break;
                }
            }
            const bool want = selected.count(static_cast<int>(i)) != 0;
            if (want == have)
                continue;
            if (want)
                add_tracks_to_youtube_playlist(static_cast<int>(i), { track });
            else
                remove_tracks_from_youtube_playlist(static_cast<int>(i), { track.path });
        }
        return;
    }
    const std::wstring lower = to_lower_ascii(track.path);
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0) {
        const bool have = is_track_liked(track);
        const bool want = selected.count(0) != 0;
        if (want && !have)
            add_radio_to_liked_songs(track);
        else if (!want && have)
            remove_track_from_liked_songs(track);
        return;
    }
    const std::wstring key = path_fold_key(track.path);
    const size_t count = saved_playlists_.size();
    for (size_t i = 0; i < count; ++i) {
        bool have = false;
        for (const Track& item : saved_playlists_[i].tracks) {
            if (path_fold_key(item.path) == key) {
                have = true;
                break;
            }
        }
        const bool want = selected.count(static_cast<int>(i)) != 0;
        if (want == have)
            continue;
        if (want)
            add_tracks_to_saved_playlist(static_cast<int>(i), { track });
        else
            remove_tracks_from_saved_playlist(static_cast<int>(i), { track.path });
    }
}

bool App::toggle_track_liked_songs(const Track& track)
{
    if (track.path.empty())
        return false;
    const bool changed = is_track_liked(track)
                             ? remove_track_from_liked_songs(track)
                             : add_tracks_to_liked_songs({ track }) > 0;
    if (changed) {
        // Keep the visible row heart/check, transport indicator, queue rows
        // and tray snapshot in sync without touching playback state.
        main_window_.on_saved_playlists_changed();
        main_window_.on_playback_changed();
    }
    return changed;
}

bool App::remove_track_from_liked_songs(const Track& track)
{
    if (track.path.empty())
        return false;
    if (is_youtube_track_path(track.path)) {
        for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
            if (youtube_playlists_[i].id == kYouTubeLikedPlaylistId)
                return remove_tracks_from_youtube_playlist(static_cast<int>(i),
                                                           { track.path }) > 0;
        }
        return false;
    }
    const std::wstring lower = to_lower_ascii(track.path);
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0) {
        const bool was_liked = is_track_liked(track);
        if (!was_liked)
            return false;
        status_error_.clear();
        status_note_ = L"Removed \"" + track.title + L"\" from Liked Radios.";
        remove_user_radio(track.path);
        main_window_.on_playback_changed();
        return true;
    }
    const int index = find_saved_playlist(kLikedSongsName);
    if (index < 0 || static_cast<size_t>(index) >= saved_playlists_.size())
        return false;
    const std::wstring key = path_fold_key(track.path);
    SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(index)];
    const std::vector<Track> backup = playlist.tracks;
    playlist.tracks.erase(
        std::remove_if(playlist.tracks.begin(), playlist.tracks.end(),
                       [&key](const Track& item) {
                           return path_fold_key(item.path) == key;
                       }),
        playlist.tracks.end());
    if (playlist.tracks.size() == backup.size())
        return false;
    if (!save_playlist(playlist.name, playlist.tracks)) {
        playlist.tracks = backup;
        return false;
    }
    status_error_.clear();
    status_note_ = L"Removed 1 track from Liked Songs.";
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ == index) {
        playlist_library_.set_tracks(std::vector<Track>(playlist.tracks));
        recompute_view();
        main_window_.on_view_changed(true, false);
    } else {
        main_window_.on_saved_playlists_changed();
    }
    main_window_.on_playback_changed();
    return true;
}

bool App::add_radio_to_liked_songs(const Track& station, std::wstring* error_out)
{
    auto sanitize = [](const std::wstring& value) {
        std::wstring out;
        out.reserve(value.size());
        for (wchar_t ch : value) {
            if (ch == L'\t' || ch == L'\r' || ch == L'\n')
                out.push_back(L' ');
            else
                out.push_back(ch);
        }
        const size_t first = out.find_first_not_of(L" \t");
        if (first == std::wstring::npos)
            return std::wstring();
        const size_t last = out.find_last_not_of(L" \t");
        return out.substr(first, last - first + 1);
    };
    const std::wstring clean_name = sanitize(station.title.empty() ? station.path : station.title);
    const std::wstring clean_url = sanitize(station.path);
    if (clean_name.empty() || clean_url.empty()) {
        if (error_out)
            *error_out = L"Station name or URL cannot be empty.";
        return false;
    }
    const std::wstring lower = to_lower_ascii(clean_url);
    if (lower.rfind(L"http://", 0) != 0 && lower.rfind(L"https://", 0) != 0) {
        if (error_out)
            *error_out = L"Stream URL must start with http:// or https://.";
        return false;
    }
    const std::wstring key = path_fold_key(clean_url);
    for (const UserRadio& existing : settings_.user_radios) {
        if (path_fold_key(existing.url) == key) {
            status_error_.clear();
            status_note_ = L"Already in Liked Radios.";
            main_window_.on_playback_changed();
            return false;
        }
    }
    std::wstring format = L"mp3";
    const std::wstring hint = to_lower_ascii(station.format_ext);
    if (hint == L"aac" || hint == L"aacp" || hint == L"mp3")
        format = hint;
    UserRadio radio;
    radio.name = clean_name;
    radio.url = clean_url;
    radio.format = format;
    {
        std::wstring logo;
        for (wchar_t ch : station.artwork_url) {
            if (ch != L'\t' && ch != L'\r' && ch != L'\n')
                logo.push_back(ch);
        }
        const size_t first = logo.find_first_not_of(L" \t");
        const size_t last = logo.find_last_not_of(L" \t");
        if (first != std::wstring::npos)
            logo = logo.substr(first, last - first + 1);
        else
            logo.clear();
        const std::wstring logo_lower = to_lower_ascii(logo);
        if (logo_lower.rfind(L"http://", 0) == 0 || logo_lower.rfind(L"https://", 0) == 0)
            radio.favicon = logo;
    }
    {
        std::wstring home;
        for (wchar_t ch : station.radio_homepage) {
            if (ch != L'\t' && ch != L'\r' && ch != L'\n')
                home.push_back(ch);
        }
        const size_t first = home.find_first_not_of(L" \t");
        const size_t last = home.find_last_not_of(L" \t");
        if (first != std::wstring::npos)
            home = home.substr(first, last - first + 1);
        else
            home.clear();
        const std::wstring home_lower = to_lower_ascii(home);
        if (home_lower.rfind(L"http://", 0) == 0 || home_lower.rfind(L"https://", 0) == 0)
            radio.homepage = home;
    }
    settings_.user_radios.push_back(std::move(radio));
    save_settings_now();
    rebuild_user_radio_tracks();
    status_error_.clear();
    status_note_ = L"Added \"" + clean_name + L"\" to Liked Radios.";
    if (view_mode_ == ViewMode::Radio && radio_view_user_) {
        recompute_view();
        main_window_.on_view_changed(true, false);
    } else {
        main_window_.on_saved_playlists_changed();
    }
    main_window_.on_playback_changed();
    return true;
}

int App::add_tracks_to_youtube_playlist(int index, const std::vector<Track>& tracks)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()) || tracks.empty())
        return 0;
    YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    std::vector<YouTubeEntry> incoming;
    incoming.reserve(tracks.size());
    for (const Track& track : tracks) {
        if (!is_youtube_track_path(track.path))
            continue;
        YouTubeEntry entry;
        entry.id = youtube_video_id_from_path(track.path);
        if (entry.id.empty())
            continue;
        entry.title = track.title.empty() ? entry.id : track.title;
        entry.channel = track.artist;
        entry.duration_sec = track.duration_sec;
        incoming.push_back(std::move(entry));
    }
    const int added = add_youtube_entries(playlist, incoming);
    status_error_.clear();
    if (added <= 0) {
        status_note_ = L"Already in \"" + playlist.title + L"\".";
        main_window_.on_playback_changed();
        return 0;
    }
    schedule_youtube_playlists_save();
    const int skipped = static_cast<int>(incoming.size()) - added;
    status_note_ = L"Added " + std::to_wstring(added) + (added == 1 ? L" track to \"" : L" tracks to \"") +
                   playlist.title + L"\"" +
                   (skipped > 0 ? L" (" + std::to_wstring(skipped) + L" duplicates skipped)." : L".");
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index) {
        ensure_youtube_library(index);
        recompute_view();
        main_window_.on_view_changed(true, false);
        main_window_.on_saved_playlists_changed();
    } else {
        main_window_.on_saved_playlists_changed();
    }
    main_window_.on_playback_changed();
    return added;
}

int App::remove_tracks_from_youtube_playlist(int index,
                                             const std::vector<std::wstring>& paths)
{
    if (index < 0 || index >= static_cast<int>(youtube_playlists_.size()) || paths.empty())
        return 0;
    std::unordered_set<std::wstring> remove_ids;
    for (const std::wstring& path : paths) {
        const std::wstring id = youtube_video_id_from_path(path);
        if (!id.empty())
            remove_ids.insert(id);
    }
    if (remove_ids.empty())
        return 0;
    YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(index)];
    const size_t old_size = playlist.entries.size();
    playlist.entries.erase(
        std::remove_if(playlist.entries.begin(), playlist.entries.end(),
                       [&remove_ids](const YouTubeEntry& entry) {
                           return remove_ids.count(entry.id) != 0;
                       }),
        playlist.entries.end());
    const int removed = static_cast<int>(old_size - playlist.entries.size());
    if (removed <= 0)
        return 0;
    schedule_youtube_playlists_save();
    status_error_.clear();
    status_note_ = L"Removed " + std::to_wstring(removed) +
                   (removed == 1 ? L" track from \"" : L" tracks from \"") + playlist.title + L"\".";
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ == index) {
        ensure_youtube_library(index);
        recompute_view();
        main_window_.on_view_changed(true, false);
        main_window_.on_saved_playlists_changed();
    } else {
        main_window_.on_saved_playlists_changed();
    }
    main_window_.on_playback_changed();
    return removed;
}

void App::play_radio_station(const Track& station)
{
    if (station.path.empty())
        return;
    play_radio_context(std::vector<Track>{ station }, 0, false);
}

void App::play_liked_radios()
{
    if (radio_user_tracks_.empty())
        return;
    const int start = settings_.shuffle && radio_user_tracks_.size() > 1
                          ? random_start_index(static_cast<int>(radio_user_tracks_.size()))
                          : 0;
    play_radio_context(radio_user_tracks_, start, true, L"Liked Radios");
}

int App::random_start_index(int count) const
{
    if (count <= 1)
        return 0;
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int> dist(0, count - 1);
    return dist(gen);
}

void App::play_radio_context(const std::vector<Track>& stations, int current,
                             bool group_queue, const std::wstring& queue_title,
                             const TabViewMemory* origin_override)
{
    if (stations.empty())
        return;
    leave_autoplay_playback();
    queue_title_ = queue_title;
    current = std::clamp(current, 0, static_cast<int>(stations.size()) - 1);
    const Track& station = stations[static_cast<size_t>(current)];
    if (station.path.empty())
        return;
    cancel_pending_sidebar_play(); // explicit playback wins over deferred rows
    ++user_play_generation_;
    cancel_pending_playback();
    error_skip_streak_ = 0;
    clear_playlist_order_backup();
    clear_pending_theme_queue(); // a station context replaces any pending themes
    capture_queue_origin(origin_override);
    radio_active_ = true;
    radio_group_queue_ = group_queue;
    radio_track_ = station;
    record_play_history(station, true);
    status_error_.clear();
    status_note_ = L"Loading radio station...";
    last_player_error_.clear();
    session_.active = true;
    session_.is_radio = true;
    session_.expect_path = station.path;
    session_.restore_path.clear();
    session_.restore_sec = 0.0;
    // The right playlist shows the station context (a single station for
    // search/liked plays, the whole group for catalog plays) so the queue
    // never keeps showing an unrelated track as current.
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    // Queued rows keep only the station identity (no tag/country text in
    // the artist/album fields, which would create bogus playlist sections).
    std::vector<Track> queued_items;
    queued_items.reserve(stations.size());
    for (const Track& item : stations) {
        Track queued = item;
        queued.artist.clear();
        // Group contexts preset album = group name, which becomes the
        // queue section header ("Argentina" over its stations).
        if (!group_queue)
            queued.album.clear();
        queued_items.push_back(std::move(queued));
    }
    queue_.set_items(std::move(queued_items), current);
    restore_position_path_.clear();
    restore_position_sec_ = 0.0;
    player_.set_next_file(std::wstring());
    apply_audio_settings();
    player_.play_file_async(station.path);
    update_current_row();
    main_window_.on_queue_changed();
    main_window_.on_playback_changed();
    main_window_.reveal_playlist_track(current);
}

void App::play_radio_queue_current()
{
    const Track* current = queue_.current();
    if (!current || current->path.empty())
        return;
    radio_track_ = *current;
    radio_active_ = true;
    record_play_history(*current, true);
    status_error_.clear();
    status_note_ = L"Loading radio station...";
    last_player_error_.clear();
    session_.active = true;
    session_.is_radio = true;
    session_.expect_path = current->path;
    player_.set_next_file(std::wstring());
    apply_audio_settings();
    player_.play_file_async(current->path);
    update_current_row();
    main_window_.on_playback_changed();
}

void App::play_radio_station_group(int flat_index)
{
    const RadioCategory* category = nullptr;
    const int pos = radio_category_for_flat_index(flat_index, category);
    if (pos < 0 || !category)
        return;
    std::vector<Track> tracks = tracks_for_radio_category(*category);
    for (Track& track : tracks)
        track.album = category->name;
    open_radio_group(category->id);
    play_radio_context(tracks, pos, true, category->name);
}

void App::play_radio_station_from_sidebar(int flat_index)
{
    const RadioCategory* category = nullptr;
    const int pos = radio_category_for_flat_index(flat_index, category);
    if (pos < 0 || !category)
        return;
    std::vector<Track> tracks = tracks_for_radio_category(*category);
    for (Track& track : tracks)
        track.album = category->name;
    TabViewMemory origin;
    origin.kind = TabViewKind::RadioGroup;
    origin.radio_group_id = category->id;
    origin.title = category->name;
    // Sidebar station playback keeps the main view untouched; the queue still
    // carries the station's group context for Next/Prev.
    play_radio_context(tracks, pos, true, category->name, &origin);
}

void App::play_radio_group_by_index(int group_index)
{
    const RadioCatalogSidebarOrder order = radio_catalog_sidebar_order();
    if (group_index < 0 || static_cast<size_t>(group_index) >= order.indices.size())
        return;
    const std::vector<RadioCategory>& catalog = radio_catalog();
    const size_t catalog_index = order.indices[static_cast<size_t>(group_index)];
    if (catalog_index >= catalog.size() || catalog[catalog_index].stations.empty())
        return;
    size_t flat_start = 0;
    for (size_t i = 0; i < catalog_index; ++i)
        flat_start += catalog[i].stations.size();
    play_radio_station_group(static_cast<int>(flat_start));
}

void App::play_youtube_playlist_from_start(int index)
{
    open_youtube_playlist(index);
    if (row_count() > 0)
        play_visible_rows({ 0 }, 0);
}

void App::set_player_mode(bool on)
{
    if (settings_.player_mode == on)
        return;
    settings_.player_mode = on;
    save_settings_now();
    main_window_.on_player_mode_changed();
    if (!on && !scan_active_ && library_.tracks().empty() &&
        (!settings_.library_roots.empty() || !settings_.imported_files.empty())) {
        rescan();
    }
}

void App::toggle_playlist_sidebar()
{
    if (settings_.player_mode)
        return; // the queue is always visible in the Player workspace
    settings_.playlist_sidebar = !settings_.playlist_sidebar;
    save_settings_now();
    main_window_.on_playlist_sidebar_changed();
}

void App::set_visible_columns(uint32_t mask)
{
    mask &= kVisibleColumnsAllowed;
    if (mask == 0 || mask == settings_.visible_columns)
        return;
    settings_.visible_columns = mask;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_visible_columns(uint32_t mask)
{
    mask &= kYouTubeColumnsAllowed;
    if (mask == 0 || mask == settings_.youtube_visible_columns)
        return;
    settings_.youtube_visible_columns = mask;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_search_visible_columns(uint32_t mask)
{
    mask &= kYouTubeSearchColumnsAllowed;
    if (mask == 0 || mask == settings_.youtube_search_visible_columns)
        return;
    settings_.youtube_search_visible_columns = mask;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_song_search_visible_columns(uint32_t mask)
{
    mask &= kYouTubeSongSearchColumnsAllowed;
    if (mask == 0 || mask == settings_.youtube_song_search_visible_columns)
        return;
    settings_.youtube_song_search_visible_columns = mask;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_library_column_widths(std::vector<int> widths)
{
    if (widths == settings_.library_column_widths)
        return;
    settings_.library_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_explorer_column_widths(std::vector<int> widths)
{
    if (widths == settings_.explorer_column_widths)
        return;
    settings_.explorer_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_playlist_column_widths(std::vector<int> widths)
{
    if (widths == settings_.playlist_column_widths)
        return;
    settings_.playlist_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_column_widths(std::vector<int> widths)
{
    if (widths == settings_.youtube_column_widths)
        return;
    settings_.youtube_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_search_column_widths(std::vector<int> widths)
{
    if (widths == settings_.youtube_search_column_widths)
        return;
    settings_.youtube_search_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_youtube_song_search_column_widths(std::vector<int> widths)
{
    if (widths == settings_.youtube_song_search_column_widths)
        return;
    settings_.youtube_song_search_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_radio_visible_columns(uint32_t mask)
{
    mask &= kRadioColumnsAllowed;
    if (mask == 0 || mask == settings_.radio_visible_columns)
        return;
    settings_.radio_visible_columns = mask;
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_radio_column_widths(std::vector<int> widths)
{
    if (widths == settings_.radio_column_widths)
        return;
    settings_.radio_column_widths = std::move(widths);
    save_settings_now();
    main_window_.on_columns_changed();
}

void App::set_sidebar_width(int width)
{
    width = std::clamp(width, kSidebarWidthMin, kSidebarWidthMax);
    if (width == settings_.sidebar_width)
        return;
    settings_.sidebar_width = width;
    save_settings_now();
}

void App::set_playlist_sidebar_width(int width)
{
    width = std::clamp(width, kPlaylistWidthMin, kPlaylistWidthMax);
    if (width == settings_.playlist_sidebar_width)
        return;
    settings_.playlist_sidebar_width = width;
    save_settings_now();
}

void App::set_view_folder(int64_t root_id, const std::wstring& prefix, const std::wstring& title)
{
    if (view_mode_ == ViewMode::Folder && source_root_id_ == root_id &&
        path_equals(source_folder_prefix_, prefix) && !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    ViewStateSpec spec;
    spec.mode = ViewMode::Folder;
    spec.source_root_id = root_id;
    spec.source_folder_prefix = prefix;
    spec.title = title;
    spec.reset_explorer_view = !settings_.explorer_view;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::set_filter(const std::wstring& text)
{
    if (text == filter_text_)
        return;
    filter_text_ = text;
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::clear_filter()
{
    set_filter(std::wstring());
}

void App::toggle_sort(int ui_column)
{
    const int sort_column = track_sort_column_for_ui(ui_column);
    if (sort_column < 0)
        return;
    if (view_mode_ == ViewMode::RadioSearch)
        return;
    if (view_mode_ == ViewMode::Recommended)
        return;
    if (view_mode_ == ViewMode::Radio) {
        if (sort_column != 0 && sort_column != 4)
            return;
        toggle_sort_state(radio_sort_column_, radio_sort_desc_, sort_column);
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch)
        return;
    if (view_mode_ == ViewMode::YouTubePlaylist) {
        toggle_sort_state(youtube_sort_column_, youtube_sort_desc_, sort_column);
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
        saved_playlist_index_ < static_cast<int>(saved_playlists_.size())) {
        int column = saved_playlist_sort_column(saved_playlist_index_);
        bool descending = saved_playlist_sort_descending(saved_playlist_index_);
        toggle_sort_state(column, descending, sort_column);
        const std::wstring name =
            saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        bool updated = false;
        for (SavedPlaylistSort& entry : settings_.saved_playlist_sorts) {
            if (text_fold_equals(entry.name, name)) {
                entry.column = column;
                entry.descending = descending;
                updated = true;
                break;
            }
        }
        if (!updated) {
            SavedPlaylistSort entry;
            entry.name = name;
            entry.column = column;
            entry.descending = descending;
            settings_.saved_playlist_sorts.push_back(std::move(entry));
        }
        save_settings_now();
        recompute_view();
        main_window_.on_view_changed(true, false);
        return;
    }
    toggle_sort_state(settings_.sort_column, settings_.sort_descending, sort_column);
    save_settings_now();
    recompute_view();
    main_window_.on_view_changed(true, false);
}

// ---------------------------------------------------------------------------
// Smart views (Artists / Albums / Genres)
// ---------------------------------------------------------------------------

void App::invalidate_smart_groups()
{
    smart_artists_.clear();
    smart_albums_.clear();
    smart_genres_.clear();
    smart_artists_dirty_ = true;
    smart_albums_dirty_ = true;
    smart_genres_dirty_ = true;
}

void App::ensure_smart_groups(SmartGroupKind kind)
{
    const std::vector<Track>& tracks = library_.tracks();
    const SmartViewOptions options{ &settings_.library_roots, true };
    switch (kind) {
    case SmartGroupKind::Artist:
        if (smart_artists_dirty_) {
            smart_artists_ = build_smart_groups(tracks, SmartGroupKind::Artist, options);
            smart_artists_dirty_ = false;
        }
        break;
    case SmartGroupKind::Album:
        if (smart_albums_dirty_) {
            smart_albums_ = build_smart_groups(tracks, SmartGroupKind::Album, options);
            smart_albums_dirty_ = false;
        }
        break;
    case SmartGroupKind::Genre:
        if (smart_genres_dirty_) {
            smart_genres_ = build_smart_groups(tracks, SmartGroupKind::Genre, options);
            smart_genres_dirty_ = false;
        }
        break;
    }
}

const std::vector<SmartGroup>& App::smart_groups(SmartGroupKind kind)
{
    ensure_smart_groups(kind);
    switch (kind) {
    case SmartGroupKind::Artist:
        return smart_artists_;
    case SmartGroupKind::Album:
        return smart_albums_;
    case SmartGroupKind::Genre:
        return smart_genres_;
    }
    return smart_artists_;
}

std::vector<Track> App::smart_group_tracks(SmartGroupKind kind, const std::wstring& name,
                                           const std::wstring& artist) const
{
    const std::vector<Track>& tracks = library_.tracks();
    if (tracks.empty())
        return std::vector<Track>();
    const SmartViewOptions options{ &settings_.library_roots, true };
    std::vector<uint32_t> indices;
    switch (kind) {
    case SmartGroupKind::Artist:
        indices = tracks_for_artist(tracks, name, options);
        break;
    case SmartGroupKind::Album:
        indices = tracks_for_album(tracks, name, artist, options);
        break;
    case SmartGroupKind::Genre:
        indices = tracks_for_genre(tracks, name, options);
        break;
    }
    std::vector<Track> out;
    out.reserve(indices.size());
    for (uint32_t index : indices) {
        if (index < tracks.size())
            out.push_back(tracks[index]);
    }
    return out;
}

std::wstring App::smart_view_title() const
{
    if (smart_kind_ == SmartGroupKind::Album && !smart_artist_.empty())
        return smart_name_ + L" \u00B7 " + smart_artist_;
    return smart_name_;
}

void App::rebuild_smart_library()
{
    smart_library_.set_tracks(smart_group_tracks(smart_kind_, smart_name_, smart_artist_));
}

void App::open_smart_group(SmartGroupKind kind, const std::wstring& name,
                           const std::wstring& artist)
{
    if (name.empty())
        return;
    const ViewMode next_mode = kind == SmartGroupKind::Artist  ? ViewMode::SmartArtist
                               : kind == SmartGroupKind::Album ? ViewMode::SmartAlbum
                                                               : ViewMode::SmartGenre;
    if (view_mode_ == next_mode && smart_kind_ == kind && smart_name_ == name &&
        (kind != SmartGroupKind::Album || smart_artist_ == artist) &&
        !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    switch (kind) {
    case SmartGroupKind::Artist:
        spec.mode = ViewMode::SmartArtist;
        break;
    case SmartGroupKind::Album:
        spec.mode = ViewMode::SmartAlbum;
        break;
    case SmartGroupKind::Genre:
        spec.mode = ViewMode::SmartGenre;
        break;
    }
    spec.smart_kind = kind;
    spec.smart_name = name;
    spec.smart_artist = kind == SmartGroupKind::Album ? artist : std::wstring();
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::open_smart_list(SmartGroupKind kind)
{
    if (view_mode_ == ViewMode::SmartList && smart_kind_ == kind &&
        !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::SmartList;
    spec.smart_kind = kind;
    spec.title = kind == SmartGroupKind::Artist  ? L"Artists"
                 : kind == SmartGroupKind::Album ? L"Albums"
                                                  : L"Genres";
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

const SmartGroup& App::smart_list_group(size_t row) const
{
    static const SmartGroup empty;
    return row < smart_list_groups_.size() ? smart_list_groups_[row] : empty;
}

namespace {

const wchar_t* fav_group_label(int group)
{
    static const wchar_t* const kLabels[6] = { L"MTV",     L"TATW",  L"NU METAL",
                                               L"POP",     L"DRUM AND BASS",
                                               L"LIQUID DRUM AND BASS" };
    return group >= 0 && group < 6 ? kLabels[group] : L"";
}

bool fav_group_contains(int group, const std::wstring& playlist_id)
{
    switch (group) {
    case 0: return is_default_youtube_playlist_id(playlist_id);
    case 1: return is_tatw_playlist_id(playlist_id);
    case 2: return is_numetal_playlist_id(playlist_id);
    case 3: return is_pop_playlist_id(playlist_id);
    case 4: return is_dnb_playlist_id(playlist_id);
    case 5: return is_liquid_playlist_id(playlist_id);
    default: return false;
    }
}

} // namespace

std::wstring App::list_header() const
{
    if (view_mode_ == ViewMode::SmartList) {
        return smart_kind_ == SmartGroupKind::Artist  ? L"Artists"
               : smart_kind_ == SmartGroupKind::Album ? L"Albums"
                                                       : L"Genres";
    }
    if (view_mode_ != ViewMode::CollectionList)
        return std::wstring();
    switch (collection_kind_) {
    case CollectionKind::FavGroups: return L"LIGHTMUSIC FAVS";
    case CollectionKind::FavGroupPlaylists: return fav_group_label(collection_param_);
    case CollectionKind::YTSavedPlaylists: return L"My YouTube";
    case CollectionKind::LocalSavedPlaylists: return L"Playlists";
    case CollectionKind::RadioCountries: return L"Countries";
    case CollectionKind::RadioCategories: return L"Categories";
    case CollectionKind::RecentYT:
    case CollectionKind::RecentRadio: return L"Recent";
    }
    return std::wstring();
}

const CollectionEntry& App::list_entry(size_t row) const
{
    static const CollectionEntry empty;
    return row < list_entries_.size() ? list_entries_[row] : empty;
}

void App::build_collection_entries()
{
    list_entries_.clear();
    const auto fav_indices = [this](int group) {
        std::vector<int> out;
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(i)];
            if (playlist.id == kYouTubeLegacyFavsPlaylistId)
                continue;
            if (fav_group_contains(group, playlist.id))
                out.push_back(i);
        }
        return out;
    };
    const auto yt_entry = [this](int idx) {
        const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(idx)];
        CollectionEntry entry;
        entry.title = playlist.title;
        entry.glyph = glyph::kQueue;
        if (!playlist.entries.empty())
            entry.art_path = youtube_track_path(playlist.entries.front().id);
        entry.count = playlist.entries.size();
        entry.show_count = true;
        entry.action_id = idx;
        return entry;
    };
    switch (collection_kind_) {
    case CollectionKind::FavGroups:
        for (int g = 0; g < 6; ++g) {
            const std::vector<int> indices = fav_indices(g);
            if (indices.empty())
                continue;
            CollectionEntry entry;
            entry.title = fav_group_label(g);
            entry.glyph = glyph::kQueue;
            entry.count = indices.size();
            entry.show_count = true;
            entry.action_id = g;
            list_entries_.push_back(std::move(entry));
        }
        break;
    case CollectionKind::FavGroupPlaylists:
        for (const int idx : fav_indices(collection_param_))
            list_entries_.push_back(yt_entry(idx));
        break;
    case CollectionKind::YTSavedPlaylists: {
        int liked = -1;
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            if (youtube_playlists_[static_cast<size_t>(i)].id == kYouTubeLikedPlaylistId)
                liked = i;
        }
        const auto push_one = [&](int idx) {
            const YouTubePlaylist& playlist = youtube_playlists_[static_cast<size_t>(idx)];
            if (playlist.id == kYouTubeLegacyFavsPlaylistId)
                return;
            for (int g = 0; g < 6; ++g) {
                if (fav_group_contains(g, playlist.id))
                    return;
            }
            list_entries_.push_back(yt_entry(idx));
        };
        if (liked >= 0)
            list_entries_.push_back(yt_entry(liked));
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            if (i != liked)
                push_one(i);
        }
        break;
    }
    case CollectionKind::LocalSavedPlaylists: {
        const int liked = find_saved_playlist(kLikedSongsName);
        const auto push_saved = [&](int idx) {
            const SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(idx)];
            CollectionEntry entry;
            entry.title = playlist.name;
            entry.glyph = glyph::kQueue;
            entry.art_path =
                playlist.tracks.empty() ? std::wstring() : playlist.tracks.front().path;
            entry.count = playlist.tracks.size();
            entry.show_count = true;
            entry.action_id = idx;
            list_entries_.push_back(std::move(entry));
        };
        if (liked >= 0)
            push_saved(liked);
        for (int i = 0; i < static_cast<int>(saved_playlists_.size()); ++i) {
            if (i != liked)
                push_saved(i);
        }
        break;
    }
    case CollectionKind::RadioCountries:
    case CollectionKind::RadioCategories: {
        static const wchar_t* const kCountryIds[] = { L"ar", L"us", L"de", L"nl", L"ru", L"uk" };
        const std::vector<RadioCategory>& catalog = radio_catalog();
        const auto is_country = [&](const std::wstring& id) {
            for (const wchar_t* cid : kCountryIds) {
                if (id == cid)
                    return true;
            }
            return false;
        };
        const bool want_countries = collection_kind_ == CollectionKind::RadioCountries;
        const auto push_category = [&](int catalog_index) {
            const RadioCategory& category = catalog[static_cast<size_t>(catalog_index)];
            CollectionEntry entry;
            entry.title = category.name;
            entry.glyph = glyph::kMusicNote;
            entry.count = category.stations.size();
            entry.show_count = true;
            entry.action_id = catalog_index;
            list_entries_.push_back(std::move(entry));
        };
        if (want_countries) {
            for (const wchar_t* cid : kCountryIds) {
                for (int i = 0; i < static_cast<int>(catalog.size()); ++i) {
                    if (catalog[static_cast<size_t>(i)].id == cid)
                        push_category(i);
                }
            }
        } else {
            for (int i = 0; i < static_cast<int>(catalog.size()); ++i) {
                if (!is_country(catalog[static_cast<size_t>(i)].id))
                    push_category(i);
            }
        }
        break;
    }
    case CollectionKind::RecentYT: {
        const std::vector<RecentSearchItem> merged = merge_recent_searches(
            settings_.youtube_last_song_searches, 0,
            settings_.youtube_last_playlist_searches, 1, 10);
        for (const RecentSearchItem& item : merged) {
            CollectionEntry entry;
            entry.title = last_search_label(item.source, item.index);
            entry.subtitle = item.source == 1 ? L"YouTube playlists" : L"YouTube songs";
            entry.glyph = item.source == 1 ? glyph::kQueue : glyph::kMusicNote;
            entry.action_id = item.source;
            entry.action_index = static_cast<int>(item.index);
            list_entries_.push_back(std::move(entry));
        }
        break;
    }
    case CollectionKind::RecentRadio: {
        const std::vector<RecentSearchItem> merged =
            merge_recent_searches(settings_.radio_last_searches, 2, {}, 2, 10);
        for (const RecentSearchItem& item : merged) {
            CollectionEntry entry;
            entry.title = last_search_label(2, item.index);
            entry.subtitle = L"Radio";
            entry.glyph = glyph::kSearch;
            entry.action_id = 2;
            entry.action_index = static_cast<int>(item.index);
            list_entries_.push_back(std::move(entry));
        }
        break;
    }
    }
}

void App::open_collection_list(CollectionKind kind, int param)
{
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    collection_kind_ = kind;
    collection_param_ = param;
    ViewStateSpec spec;
    spec.mode = ViewMode::CollectionList;
    spec.collection_kind = static_cast<int>(kind);
    spec.collection_param = param;
    spec.title = list_header();
    spec.reset_explorer_view = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::activate_list_row(size_t row)
{
    if (row >= list_entries_.size())
        return;
    const CollectionEntry entry = list_entries_[row];
    if (view_mode_ == ViewMode::SmartList) {
        const SmartGroup& group = smart_list_group(row);
        open_smart_group(smart_kind_, group.name, group.artist);
        return;
    }
    if (view_mode_ != ViewMode::CollectionList)
        return;
    switch (collection_kind_) {
    case CollectionKind::FavGroups:
        open_collection_list(CollectionKind::FavGroupPlaylists, entry.action_id);
        break;
    case CollectionKind::FavGroupPlaylists:
    case CollectionKind::YTSavedPlaylists:
        open_youtube_playlist(entry.action_id);
        break;
    case CollectionKind::LocalSavedPlaylists:
        open_saved_playlist(entry.action_id);
        break;
    case CollectionKind::RadioCountries:
    case CollectionKind::RadioCategories:
        if (entry.action_id >= 0 &&
            static_cast<size_t>(entry.action_id) < radio_catalog().size())
            open_radio_group(
                radio_catalog()[static_cast<size_t>(entry.action_id)].id);
        break;
    case CollectionKind::RecentYT:
        open_last_search(entry.action_id, static_cast<size_t>(entry.action_index));
        break;
    case CollectionKind::RecentRadio:
        open_last_search(2, static_cast<size_t>(entry.action_index));
        break;
    }
}

void App::play_list_row(size_t row)
{
    if (row >= list_entries_.size())
        return;
    const CollectionEntry entry = list_entries_[row];
    if (view_mode_ == ViewMode::SmartList) {
        const SmartGroup& group = smart_list_group(row);
        play_smart_group(smart_kind_, group.name, group.artist);
        return;
    }
    if (view_mode_ != ViewMode::CollectionList)
        return;
    switch (collection_kind_) {
    case CollectionKind::FavGroups: {
        for (int i = 0; i < static_cast<int>(youtube_playlists_.size()); ++i) {
            if (fav_group_contains(entry.action_id,
                                   youtube_playlists_[static_cast<size_t>(i)].id)) {
                play_youtube_playlist_from_start(i);
                break;
            }
        }
        break;
    }
    case CollectionKind::FavGroupPlaylists:
    case CollectionKind::YTSavedPlaylists:
        play_youtube_playlist_from_start(entry.action_id);
        break;
    case CollectionKind::LocalSavedPlaylists:
        play_saved_playlist(entry.action_id);
        break;
    case CollectionKind::RadioCountries:
    case CollectionKind::RadioCategories: {
        int flat = 0;
        const std::vector<RadioCategory>& catalog = radio_catalog();
        for (int i = 0; i < entry.action_id && i < static_cast<int>(catalog.size()); ++i)
            flat += static_cast<int>(catalog[static_cast<size_t>(i)].stations.size());
        play_radio_station_group(flat);
        break;
    }
    case CollectionKind::RecentYT:
        play_last_search(entry.action_id, static_cast<size_t>(entry.action_index));
        break;
    case CollectionKind::RecentRadio:
        play_last_search(2, static_cast<size_t>(entry.action_index));
        break;
    }
}

void App::open_track_album(const Track& track)
{
    if (track.path.empty())
        return;
    const SmartViewOptions options{ &settings_.library_roots, true };
    const SmartEffectiveFields eff = smart_effective_fields(track, options);
    const std::wstring album_key = smart_view_album_key(eff.album);
    const std::wstring artist_key = smart_view_artist_key(eff.album_artist);
    const std::vector<SmartGroup>& albums = smart_groups(SmartGroupKind::Album);
    for (const SmartGroup& group : albums) {
        if (smart_view_album_key(group.name) == album_key &&
            smart_view_artist_key(group.artist) == artist_key) {
            const std::wstring name = group.name;
            const std::wstring artist = group.artist;
            open_smart_group(SmartGroupKind::Album, name, artist);
            return;
        }
    }
    open_smart_group(SmartGroupKind::Album,
                     eff.album.empty() ? std::wstring(kUnknownAlbum) : eff.album,
                     eff.album_artist.empty() ? std::wstring(kUnknownArtist) : eff.album_artist);
}

void App::open_track_artist(const Track& track)
{
    if (track.path.empty())
        return;
    const SmartViewOptions options{ &settings_.library_roots, true };
    const SmartEffectiveFields eff = smart_effective_fields(track, options);
    const std::wstring artist_key = smart_view_artist_key(eff.artist);
    const std::vector<SmartGroup>& artists = smart_groups(SmartGroupKind::Artist);
    for (const SmartGroup& group : artists) {
        if (smart_view_artist_key(group.name) == artist_key) {
            open_smart_group(SmartGroupKind::Artist, group.name, std::wstring());
            return;
        }
    }
    open_smart_group(SmartGroupKind::Artist,
                     eff.artist.empty() ? std::wstring(kUnknownArtist) : eff.artist,
                     std::wstring());
}

bool App::can_open_track_folder(const std::wstring& file_path) const
{
    if (file_path.empty())
        return false;
    const std::wstring lower = to_lower_ascii(file_path);
    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0)
        return false;
    const std::wstring folder = normalize_root(parent_folder_path(file_path));
    if (folder.empty())
        return false;
    return find_root_for_path(folder) >= 0;
}

void App::open_track_folder(const std::wstring& file_path)
{
    if (!can_open_track_folder(file_path))
        return;
    const std::wstring folder = normalize_root(parent_folder_path(file_path));
    if (settings_.explorer_view) {
        explorer_enter_folder(folder);
        return;
    }
    const int root = find_root_for_path(folder);
    if (root < 0)
        return;
    std::wstring prefix = folder;
    if (!prefix.empty() && prefix.back() != L'\\' && prefix.back() != L'/')
        prefix.push_back(L'\\');
    set_view_folder(static_cast<int64_t>(root), prefix, path_display_name(folder));
}

void App::play_smart_group(SmartGroupKind kind, const std::wstring& name,
                           const std::wstring& artist)
{
    const std::vector<Track>& tracks = library_.tracks();
    if (tracks.empty())
        return;
    const SmartViewOptions options{ &settings_.library_roots, true };
    std::vector<uint32_t> indices;
    switch (kind) {
    case SmartGroupKind::Artist:
        indices = tracks_for_artist(tracks, name, options);
        break;
    case SmartGroupKind::Album:
        indices = tracks_for_album(tracks, name, artist, options);
        break;
    case SmartGroupKind::Genre:
        indices = tracks_for_genre(tracks, name, options);
        break;
    }
    if (indices.empty())
        return;
    TabViewMemory origin;
    origin.kind = TabViewKind::SmartGroup;
    origin.smart_kind = static_cast<int>(kind);
    origin.smart_name = name;
    origin.smart_artist = kind == SmartGroupKind::Album ? artist : std::wstring();
    origin.title = kind == SmartGroupKind::Album && !artist.empty()
                       ? name + L" \u00B7 " + artist
                       : name;
    play_snapshot_tracks(library_.snapshot(), indices, 0, &origin);
}

void App::add_smart_group_to_queue(SmartGroupKind kind, const std::wstring& name,
                                   const std::wstring& artist)
{
    const std::vector<Track> items = smart_group_tracks(kind, name, artist);
    if (items.empty())
        return;
    add_to_queue_tracks(items);
}

// ---------------------------------------------------------------------------
// Explorer (folder) view
// ---------------------------------------------------------------------------

void App::reset_explorer_location()
{
    if (settings_.library_roots.size() == 1) {
        explorer_root_ = normalize_root(settings_.library_roots[0]);
        explorer_folder_ = explorer_root_;
        explorer_root_name_ = path_display_name(explorer_root_);
    } else {
        explorer_root_.clear();
        explorer_folder_.clear();
        explorer_root_name_.clear();
    }
}

void App::set_explorer_view(bool on)
{
    if (on && (view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch)) {
        open_radio_all();
        return;
    }
    if (on && (view_mode_ == ViewMode::YouTubePlaylist || view_mode_ == ViewMode::YouTubeSearch))
        set_view_all();
    if (settings_.explorer_view == on)
        return;
    settings_.explorer_view = on;
    save_settings_now();
    if (on) {
        // Smart views belong to Library mode; entering Explorer falls back to
        // All Tracks so leaving Explorer never lands on a stale smart view.
        const bool left_smart = view_mode_is_smart(view_mode_);
        ViewStateSpec spec;
        spec.reset_library_view = left_smart;
        switch_view(std::move(spec));
        reset_explorer_location();
        if (left_smart)
            recompute_view();
        else
            recompute_explorer_entries();
    } else {
        ViewStateSpec spec;
        spec.reset_library_view = false;
        switch_view(std::move(spec));
        update_current_row();
    }
    main_window_.on_view_changed(false, true);
}

void App::explorer_enter_folder(const std::wstring& full_path)
{
    if (full_path.empty())
        return;
    const std::wstring path = normalize_root(full_path);
    if (path.empty())
        return;
    if (settings_.explorer_view && path_equals(explorer_folder_, path))
        return; // already open: never reload or reset scroll
    const std::vector<std::wstring>& roots = settings_.library_roots;
    int root = -1;
    size_t best_len = 0;
    for (size_t i = 0; i < roots.size(); ++i) {
        const std::wstring candidate = normalize_root(roots[i]);
        if (candidate.empty() || !path_is_within_folder(path, candidate))
            continue;
        if (candidate.size() >= best_len) {
            best_len = candidate.size();
            root = static_cast<int>(i);
        }
    }
    if (root < 0)
        return;
    explorer_root_ = normalize_root(roots[static_cast<size_t>(root)]);
    explorer_root_name_ = path_display_name(explorer_root_);
    explorer_folder_ = path;
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

void App::explorer_open_root(size_t root_index)
{
    if (root_index >= settings_.library_roots.size())
        return;
    const std::wstring root = normalize_root(settings_.library_roots[root_index]);
    if (root.empty())
        return;
    if (settings_.explorer_view && path_equals(explorer_root_, root) &&
        path_equals(explorer_folder_, root))
        return; // already open: never reload or reset scroll
    explorer_root_ = root;
    explorer_root_name_ = path_display_name(root);
    explorer_folder_ = root;
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

bool App::explorer_can_go_up() const
{
    if (explorer_root_.empty())
        return false;
    if (path_equals(explorer_folder_, explorer_root_))
        return settings_.library_roots.size() > 1;
    return true;
}

void App::explorer_go_up()
{
    if (!explorer_can_go_up())
        return;
    if (path_equals(explorer_folder_, explorer_root_)) {
        explorer_root_.clear();
        explorer_folder_.clear();
        explorer_root_name_.clear();
    } else {
        const std::wstring parent = parent_folder_path(explorer_folder_);
        if (!parent.empty() && path_is_within_folder(parent, explorer_root_))
            explorer_folder_ = parent;
        else
            explorer_folder_ = explorer_root_;
    }
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

std::vector<std::wstring> App::explorer_breadcrumb_segments() const
{
    std::vector<std::wstring> segments;
    if (explorer_root_.empty())
        return segments;
    segments.push_back(explorer_root_name_.empty() ? path_display_name(explorer_root_)
                                                   : explorer_root_name_);
    const std::vector<std::wstring> rel = relative_path_segments(explorer_root_, explorer_folder_);
    segments.insert(segments.end(), rel.begin(), rel.end());
    return segments;
}

std::wstring App::explorer_breadcrumb_target(size_t index) const
{
    if (explorer_root_.empty())
        return std::wstring();
    if (index == 0)
        return explorer_root_;
    const std::vector<std::wstring> rel = relative_path_segments(explorer_root_, explorer_folder_);
    if (index > rel.size())
        return explorer_root_;
    std::wstring path = explorer_root_;
    for (size_t i = 0; i < index; ++i) {
        if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
            path.push_back(L'\\');
        path += rel[i];
    }
    return path;
}

void App::explorer_open_breadcrumb_segment(size_t index)
{
    if (explorer_root_.empty())
        return;
    if (index == 0) {
        explorer_folder_ = explorer_root_;
    } else {
        const std::wstring target = explorer_breadcrumb_target(index);
        if (target.empty())
            return;
        explorer_folder_ = target;
    }
    recompute_explorer_entries();
    main_window_.on_view_changed(false, true);
}

std::wstring App::folder_view_root_path() const
{
    if (source_root_id_ < 0 ||
        source_root_id_ >= static_cast<int64_t>(settings_.library_roots.size()))
        return std::wstring();
    return normalize_root(settings_.library_roots[static_cast<size_t>(source_root_id_)]);
}

std::wstring App::folder_breadcrumb_target(size_t index) const
{
    const std::wstring root = folder_view_root_path();
    if (root.empty())
        return std::wstring();
    if (index == 0)
        return root;
    const std::vector<std::wstring> rel =
        relative_path_segments(root, path_trimmed_dir(source_folder_prefix_));
    if (index > rel.size())
        return root;
    std::wstring path = root;
    for (size_t i = 0; i < index; ++i) {
        if (!path.empty() && path.back() != L'\\' && path.back() != L'/')
            path.push_back(L'\\');
        path += rel[i];
    }
    return path;
}

namespace {

// FAVS subgroup name for a curated default playlist id (empty when the
// playlist is not one of the shipped FAVS entries).
std::wstring youtube_favs_group_name(const std::wstring& playlist_id)
{
    if (is_default_youtube_playlist_id(playlist_id))
        return L"MTV";
    if (is_tatw_playlist_id(playlist_id))
        return L"TATW";
    if (is_numetal_playlist_id(playlist_id))
        return L"NU METAL";
    if (is_pop_playlist_id(playlist_id))
        return L"POP";
    if (is_dnb_playlist_id(playlist_id))
        return L"DRUM AND BASS";
    if (is_liquid_playlist_id(playlist_id))
        return L"LIQUID DRUM AND BASS";
    return std::wstring();
}

} // namespace

std::vector<std::wstring> App::breadcrumb_segments() const
{
    if (settings_.explorer_view)
        return explorer_breadcrumb_segments();
    std::vector<std::wstring> segments;
    switch (view_mode_) {
    case ViewMode::Folder: {
        const std::wstring root = folder_view_root_path();
        const std::wstring folder = path_trimmed_dir(source_folder_prefix_);
        if (!root.empty() && !folder.empty() && path_is_within_folder(folder, root)) {
            const std::wstring root_name = path_display_name(root);
            segments.push_back(root_name.empty() ? root : root_name);
            const std::vector<std::wstring> rel = relative_path_segments(root, folder);
            segments.insert(segments.end(), rel.begin(), rel.end());
        } else if (!folder.empty()) {
            const std::wstring name = path_display_name(folder);
            segments.push_back(name.empty() ? folder : name);
        } else {
            segments.push_back(view_title_.empty() ? L"Folder" : view_title_);
        }
        break;
    }
    case ViewMode::SavedPlaylist: {
        segments.push_back(L"Playlists");
        std::wstring name = view_title_;
        if (saved_playlist_index_ >= 0 &&
            saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
            name = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        if (!name.empty())
            segments.push_back(name);
        break;
    }
    case ViewMode::SmartList: {
        segments.push_back(L"Library");
        segments.push_back(smart_kind_ == SmartGroupKind::Artist  ? L"Artists"
                           : smart_kind_ == SmartGroupKind::Album ? L"Albums"
                                                                  : L"Genres");
        break;
    }
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre: {
        segments.push_back(L"Library");
        segments.push_back(view_mode_ == ViewMode::SmartArtist  ? L"Artists"
                           : view_mode_ == ViewMode::SmartAlbum ? L"Albums"
                                                                : L"Genres");
        std::wstring current = smart_view_title();
        if (current.empty())
            current = smart_name_;
        if (current.empty())
            current = view_title_;
        if (smart_kind_ == SmartGroupKind::Genre)
            current = genre_display_name(current);
        if (!current.empty() && current != segments.front())
            segments.push_back(current);
        break;
    }
    case ViewMode::CollectionList:
        if (collection_kind_ == CollectionKind::FavGroupPlaylists) {
            segments.push_back(L"LIGHTMUSIC FAVS");
            segments.push_back(fav_group_label(collection_param_));
        } else {
            segments.push_back(list_header());
        }
        break;
    case ViewMode::Radio:
        if (radio_view_user_) {
            segments.push_back(L"My Radios");
            segments.push_back(L"Liked Radios");
        } else if (!radio_view_group_id_.empty()) {
            static const wchar_t* const kCountryIds[] = { L"ar", L"us", L"de",
                                                          L"nl", L"ru", L"uk" };
            bool is_country = false;
            for (const wchar_t* cid : kCountryIds) {
                if (radio_view_group_id_ == cid)
                    is_country = true;
            }
            segments.push_back(is_country ? L"Countries" : L"Categories");
            segments.push_back(radio_view_group_name_);
        } else {
            segments.push_back(L"LightMusic Radios");
        }
        break;
    case ViewMode::RadioSearch:
        segments.push_back(L"Recent");
        if (!radio_query_.empty())
            segments.push_back(radio_query_);
        break;
    case ViewMode::Recommended:
        segments.push_back(L"Recommended for you");
        break;
    case ViewMode::YouTubePlaylist: {
        // No source prefix (the tab says it): the chain starts at the
        // sidebar section and ends at the playlist.
        std::wstring title = view_title_;
        std::wstring favs_group;
        if (youtube_preview_) {
            title = youtube_preview_playlist_.title;
        } else if (youtube_playlist_index_ >= 0 &&
                   youtube_playlist_index_ < static_cast<int>(youtube_playlists_.size())) {
            const YouTubePlaylist& playlist =
                youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)];
            title = playlist.title;
            favs_group = youtube_favs_group_name(playlist.id);
        }
        if (!favs_group.empty()) {
            segments.push_back(L"LIGHTMUSIC FAVS");
            segments.push_back(favs_group);
        } else if (youtube_preview_) {
            segments.push_back(L"Recent");
            if (!youtube_query_.empty())
                segments.push_back(youtube_query_);
        } else {
            segments.push_back(L"My YouTube");
        }
        if (!title.empty())
            segments.push_back(title);
        break;
    }
    case ViewMode::YouTubeSearch: {
        segments.push_back(L"Recent");
        if (!youtube_query_.empty())
            segments.push_back(youtube_query_);
        break;
    }
    case ViewMode::AllTracks:
    default:
        segments.push_back(view_title_.empty() ? L"All Tracks" : view_title_);
        break;
    }
    return segments;
}

void App::open_breadcrumb_segment(size_t index)
{
    if (settings_.explorer_view) {
        explorer_open_breadcrumb_segment(index);
        return;
    }
    const std::vector<std::wstring> segments = breadcrumb_segments();
    if (segments.empty() || index >= segments.size())
        return;
    // Section segments open their collection list in main; the last
    // segment is the current view.
    if (view_mode_ == ViewMode::CollectionList) {
        if (collection_kind_ == CollectionKind::FavGroupPlaylists && index == 0)
            open_collection_list(CollectionKind::FavGroups);
        return;
    }
    if (view_mode_ == ViewMode::SavedPlaylist) {
        if (index == 0)
            open_collection_list(CollectionKind::LocalSavedPlaylists);
        return;
    }
    if (view_mode_ == ViewMode::YouTubePlaylist) {
        if (!youtube_preview_ && youtube_playlist_index_ >= 0 &&
            youtube_playlist_index_ < static_cast<int>(youtube_playlists_.size()) &&
            !youtube_favs_group_name(
                 youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id)
                 .empty()) {
            // LIGHTMUSIC FAVS > Group > Playlist: section segment lists
            // the groups, group segment lists its playlists.
            if (index == 0) {
                open_collection_list(CollectionKind::FavGroups);
            } else if (index == 1) {
                const std::wstring& pid =
                    youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id;
                for (int g = 0; g < 6; ++g) {
                    if (fav_group_contains(g, pid)) {
                        open_collection_list(CollectionKind::FavGroupPlaylists, g);
                        break;
                    }
                }
            }
            return;
        }
        if (youtube_preview_) {
            if (index == 0) {
                open_collection_list(CollectionKind::RecentYT);
            } else if (index == 1 && segments.size() > 2) {
                // Query segment: back to that playlist search.
                youtube_search_kind_ = YouTubeSearchKind::Playlists;
                if (youtube_query_ == segments[1])
                    restore_youtube_search();
                else
                    start_youtube_search(segments[1]);
            }
            return;
        }
        if (index == 0)
            open_collection_list(CollectionKind::YTSavedPlaylists);
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        if (index == 0)
            open_collection_list(CollectionKind::RecentYT);
        return;
    }
    if (view_mode_ == ViewMode::Radio) {
        if (radio_view_user_)
            return; // [My Radios, Liked Radios]: section click = this view
        if (!radio_view_group_id_.empty()) {
            if (index == 0) {
                static const wchar_t* const kCountryIds[] = { L"ar", L"us", L"de",
                                                              L"nl", L"ru", L"uk" };
                bool is_country = false;
                for (const wchar_t* cid : kCountryIds) {
                    if (radio_view_group_id_ == cid)
                        is_country = true;
                }
                open_collection_list(is_country ? CollectionKind::RadioCountries
                                                : CollectionKind::RadioCategories);
            }
            return;
        }
        return; // catalog: single current segment
    }
    if (view_mode_ == ViewMode::RadioSearch) {
        if (index == 0)
            open_collection_list(CollectionKind::RecentRadio);
        return;
    }
    if (view_mode_ == ViewMode::SmartList) {
        // Library > Artists|Albums|Genres: Library goes to All Tracks.
        if (index == 0)
            set_view_all();
        return;
    }
    if (view_mode_is_smart(view_mode_)) {
        // Library > Artists|Albums|Genres > <group>: Library goes to
        // All Tracks, the kind segment to its group list, the group
        // segment is the current view.
        if (index == 0)
            set_view_all();
        else if (index == 1)
            open_smart_list(smart_kind_);
        return;
    }
    if (index + 1 == segments.size())
        return;
    switch (view_mode_) {
    case ViewMode::Folder: {
        const std::wstring target = folder_breadcrumb_target(index);
        if (target.empty())
            return;
        std::wstring prefix = target;
        if (!prefix.empty() && prefix.back() != L'\\' && prefix.back() != L'/')
            prefix.push_back(L'\\');
        const std::wstring title = path_display_name(target);
        set_view_folder(source_root_id_, prefix, title.empty() ? view_title_ : title);
        break;
    }
    case ViewMode::SavedPlaylist:
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre:
    case ViewMode::Recommended:
        set_view_all();
        break;
    case ViewMode::Radio:
    case ViewMode::RadioSearch:
        open_radio_all();
        break;
    default:
        break;
    }
}

std::wstring App::explorer_root_display_name(size_t root_index) const
{
    if (root_index >= settings_.library_roots.size())
        return std::wstring();
    return path_display_name(normalize_root(settings_.library_roots[root_index]));
}

size_t App::explorer_folder_count() const
{
    size_t count = 0;
    for (const ExplorerEntry& entry : explorer_entries_) {
        if (entry.is_folder)
            ++count;
    }
    return count;
}

size_t App::explorer_file_count() const
{
    size_t count = 0;
    for (const ExplorerEntry& entry : explorer_entries_) {
        if (!entry.is_folder)
            ++count;
    }
    return count;
}

void App::explorer_toggle_sort(int column)
{
    if (column <= COL_NUMBER || column >= COL_COUNT)
        return;
    toggle_sort_state(explorer_sort_column_, explorer_sort_desc_, column);
    recompute_explorer_entries();
    main_window_.on_view_changed(true, false);
}

void App::recompute_explorer_entries()
{
    explorer_entries_.clear();
    if (!settings_.explorer_view)
        return;

    const std::vector<Track>& tracks = library_.tracks();

    if (!filter_text_.empty()) {
        // Recursive search under the current folder (or all roots at top level).
        TrackQuery query;
        query.filter = filter_text_;
        query.sort_column = 0;
        query.sort_descending = false;
        if (!explorer_root_.empty()) {
            const int root = find_root_for_path(explorer_root_);
            query.root_id = root >= 0 ? static_cast<int64_t>(root) : -1;
            query.folder_prefix = explorer_folder_;
        }
        std::vector<uint32_t> matches;
        library_.query(query, matches);
        explorer_entries_.reserve(matches.size());
        for (uint32_t idx : matches) {
            if (idx >= tracks.size())
                continue;
            const Track& track = tracks[idx];
            ExplorerEntry entry;
            entry.is_folder = false;
            entry.name = path_display_name(track.path);
            entry.full_path = track.path;
            entry.track_index = idx;
            explorer_entries_.push_back(std::move(entry));
        }
        sort_explorer_entries();
        return;
    }

    if (!explorer_root_.empty()) {
        // Keep the location valid after root removal or a rescan.
        if (find_root_for_path(explorer_root_) < 0) {
            reset_explorer_location();
        } else if (explorer_folder_.empty() ||
                   !path_is_within_folder(explorer_folder_, explorer_root_)) {
            explorer_folder_ = explorer_root_;
        }
    }

    if (explorer_root_.empty()) {
        for (const std::wstring& raw : settings_.library_roots) {
            const std::wstring path = normalize_root(raw);
            if (path.empty())
                continue;
            ExplorerEntry entry;
            entry.is_folder = true;
            entry.name = path_display_name(path);
            entry.full_path = path;
            explorer_entries_.push_back(std::move(entry));
        }
    } else {
        explorer_entries_ = list_folder_entries(tracks, explorer_folder_);
    }
    sort_explorer_entries();
}

void App::sort_explorer_entries()
{
    if (explorer_entries_.size() < 2)
        return;
    const std::vector<Track>& tracks = library_.tracks();
    const int column = explorer_sort_column_;
    const bool desc = explorer_sort_desc_;

    std::vector<uint32_t> folder_indices;
    std::vector<uint32_t> file_indices;
    std::vector<TrackSortFields> file_fields;
    for (size_t i = 0; i < explorer_entries_.size(); ++i) {
        const ExplorerEntry& entry = explorer_entries_[i];
        if (entry.is_folder) {
            folder_indices.push_back(static_cast<uint32_t>(i));
            continue;
        }
        TrackSortFields fields;
        if (entry.track_index >= tracks.size()) {
            fields.name = text_fold_key(entry.name);
            fields.path = path_fold_key(entry.full_path);
            fields.exact_path = entry.full_path;
        } else {
            fields = make_track_sort_fields(tracks[entry.track_index]);
        }
        file_fields.push_back(std::move(fields));
        file_indices.push_back(static_cast<uint32_t>(i));
    }

    // Folders always stay before files, regardless of column or direction.
    std::stable_sort(folder_indices.begin(), folder_indices.end(),
                     [&](uint32_t a, uint32_t b) {
                         const ExplorerEntry& ea = explorer_entries_[a];
                         const ExplorerEntry& eb = explorer_entries_[b];
                         int c = text_name_compare(ea.name, eb.name);
                         if (desc)
                             c = -c;
                         if (c != 0)
                             return c < 0;
                         return ea.full_path < eb.full_path;
                     });
    const std::vector<uint32_t> file_order =
        sort_track_indices(file_fields, explorer_sort_key(column), desc);

    std::vector<ExplorerEntry> sorted;
    sorted.reserve(explorer_entries_.size());
    for (uint32_t index : folder_indices)
        sorted.push_back(std::move(explorer_entries_[index]));
    for (uint32_t local : file_order)
        sorted.push_back(std::move(explorer_entries_[file_indices[local]]));
    explorer_entries_ = std::move(sorted);
}

// ---------------------------------------------------------------------------
// Saved playlists
// ---------------------------------------------------------------------------

int App::find_saved_playlist(const std::wstring& name) const
{
    for (size_t i = 0; i < saved_playlists_.size(); ++i) {
        if (text_fold_equals(saved_playlists_[i].name, name))
            return static_cast<int>(i);
    }
    return -1;
}

std::wstring App::active_saved_playlist_name() const
{
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
        saved_playlist_index_ < static_cast<int>(saved_playlists_.size())) {
        return saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    return std::wstring();
}

int App::saved_playlist_sort_column(int index) const
{
    if (index >= 0 && index < static_cast<int>(saved_playlists_.size())) {
        const std::wstring& name = saved_playlists_[static_cast<size_t>(index)].name;
        for (const SavedPlaylistSort& entry : settings_.saved_playlist_sorts) {
            if (text_fold_equals(entry.name, name))
                return std::clamp(entry.column, kSortColumnMin, kSortColumnMax);
        }
    }
    return settings_.sort_column;
}

bool App::saved_playlist_sort_descending(int index) const
{
    if (index >= 0 && index < static_cast<int>(saved_playlists_.size())) {
        const std::wstring& name = saved_playlists_[static_cast<size_t>(index)].name;
        for (const SavedPlaylistSort& entry : settings_.saved_playlist_sorts) {
            if (text_fold_equals(entry.name, name))
                return entry.descending;
        }
    }
    return settings_.sort_descending;
}

int App::active_saved_playlist_sort_column() const
{
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
        saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
        return saved_playlist_sort_column(saved_playlist_index_);
    return settings_.sort_column;
}

bool App::active_saved_playlist_sort_descending() const
{
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
        saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
        return saved_playlist_sort_descending(saved_playlist_index_);
    return settings_.sort_descending;
}

void App::sort_saved_playlists()
{
    const std::vector<std::wstring>& order = settings_.saved_playlist_order;
    if (!order.empty()) {
        auto rank = [&order](const std::wstring& name) {
            for (size_t i = 0; i < order.size(); ++i) {
                if (text_fold_equals(order[i], name))
                    return static_cast<int>(i);
            }
            return static_cast<int>(order.size()) + 1;
        };
        std::stable_sort(saved_playlists_.begin(), saved_playlists_.end(),
                         [&rank](const SavedPlaylist& a, const SavedPlaylist& b) {
                             const int ra = rank(a.name);
                             const int rb = rank(b.name);
                             if (ra != rb)
                                 return ra < rb;
                             const int cmp = text_name_compare(a.name, b.name);
                             return cmp != 0 ? cmp < 0 : a.name < b.name;
                         });
        return;
    }
    std::stable_sort(saved_playlists_.begin(), saved_playlists_.end(),
                     [](const SavedPlaylist& a, const SavedPlaylist& b) {
                         const int cmp = text_name_compare(a.name, b.name);
                         return cmp != 0 ? cmp < 0 : a.name < b.name;
                     });
}

void App::move_saved_playlist(int from, int to)
{
    const int count = static_cast<int>(saved_playlists_.size());
    if (from < 0 || from >= count || to < 0 || to >= count || from == to)
        return;
    const std::wstring active_name = active_saved_playlist_name();
    SavedPlaylist moved = std::move(saved_playlists_[static_cast<size_t>(from)]);
    saved_playlists_.erase(saved_playlists_.begin() + from);
    saved_playlists_.insert(saved_playlists_.begin() + to, std::move(moved));
    settings_.saved_playlist_order.clear();
    settings_.saved_playlist_order.reserve(saved_playlists_.size());
    for (const SavedPlaylist& playlist : saved_playlists_)
        settings_.saved_playlist_order.push_back(playlist.name);
    save_settings_now();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        saved_playlist_index_ = active_name.empty() ? -1 : find_saved_playlist(active_name);
        if (saved_playlist_index_ >= 0)
            view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    main_window_.on_saved_playlists_changed();
}

void App::move_youtube_playlist(int from, int to)
{
    const int count = static_cast<int>(youtube_playlists_.size());
    if (from < 0 || from >= count || to < 0 || to >= count || from == to)
        return;
    std::wstring active_id;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ >= 0 && youtube_playlist_index_ < count) {
        active_id = youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id;
    }
    YouTubePlaylist moved = std::move(youtube_playlists_[static_cast<size_t>(from)]);
    youtube_playlists_.erase(youtube_playlists_.begin() + from);
    youtube_playlists_.insert(youtube_playlists_.begin() + to, std::move(moved));
    if (!active_id.empty()) {
        for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
            if (youtube_playlists_[i].id == active_id) {
                youtube_playlist_index_ = static_cast<int>(i);
                break;
            }
        }
    }
    save_youtube_playlists(youtube_playlists_);
    main_window_.on_saved_playlists_changed();
}

int App::create_saved_playlist(const std::wstring& name)
{
    std::vector<std::wstring> existing;
    existing.reserve(saved_playlists_.size());
    for (const SavedPlaylist& playlist : saved_playlists_)
        existing.push_back(playlist.name);

    SavedPlaylist playlist;
    playlist.name = make_unique_playlist_name(existing, name);
    const std::wstring created_name = playlist.name;
    if (!save_playlist(playlist.name, playlist.tracks))
        return -1;

    const std::wstring active_name = active_saved_playlist_name();
    saved_playlists_.push_back(std::move(playlist));
    if (!settings_.saved_playlist_order.empty()) {
        settings_.saved_playlist_order.push_back(created_name);
        save_settings_now();
    }
    sort_saved_playlists();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        saved_playlist_index_ =
            active_name.empty() ? -1 : find_saved_playlist(active_name);
        if (saved_playlist_index_ >= 0)
            view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    main_window_.on_saved_playlists_changed();
    return find_saved_playlist(created_name);
}

std::wstring App::saved_playlist_rename_error(int index, const std::wstring& new_name) const
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
        return L"Playlist not found.";
    if (text_fold_equals(saved_playlists_[static_cast<size_t>(index)].name, kLikedSongsName))
        return L"Liked Songs cannot be renamed.";
    if (trim_ws(new_name).empty())
        return L"Enter a name.";
    const std::wstring normalized = normalize_playlist_name(new_name);
    for (size_t i = 0; i < saved_playlists_.size(); ++i) {
        if (static_cast<int>(i) == index)
            continue;
        if (text_fold_equals(saved_playlists_[i].name, normalized))
            return L"A playlist named \"" + normalized + L"\" already exists.";
    }
    return std::wstring();
}

bool App::rename_saved_playlist(int index, const std::wstring& new_name)
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
        return false;
    if (text_fold_equals(saved_playlists_[static_cast<size_t>(index)].name, kLikedSongsName))
        return false;
    if (trim_ws(new_name).empty())
        return false;
    const std::wstring unique = normalize_playlist_name(new_name);
    const std::wstring old_name = saved_playlists_[static_cast<size_t>(index)].name;
    if (text_fold_equals(unique, old_name))
        return true;
    if (!saved_playlist_rename_error(index, new_name).empty())
        return false;
    if (!rename_playlist(old_name, unique, saved_playlists_[static_cast<size_t>(index)].tracks))
        return false;

    const std::wstring active_name = active_saved_playlist_name();
    saved_playlists_[static_cast<size_t>(index)].name = unique;
    bool settings_changed = false;
    for (std::wstring& entry : settings_.saved_playlist_order) {
        if (text_fold_equals(entry, old_name)) {
            entry = unique;
            settings_changed = true;
            break;
        }
    }
    for (SavedPlaylistSort& entry : settings_.saved_playlist_sorts) {
        if (text_fold_equals(entry.name, old_name)) {
            entry.name = unique;
            settings_changed = true;
            break;
        }
    }
    // The saved playlist identity is its name: follow the rename in remembered
    // tab views and in the queue origin so later restores never miss it.
    for (int tab = 0; tab < 3; ++tab) {
        if (tab_memory_valid_[tab] && tab_memory_[tab].kind == TabViewKind::SavedPlaylist &&
            text_fold_equals(tab_memory_[tab].playlist_key, old_name))
            tab_memory_[tab].playlist_key = unique;
    }
    if (has_queue_origin_ && queue_origin_view_.kind == TabViewKind::SavedPlaylist &&
        (queue_origin_view_.playlist_index == index ||
         text_fold_equals(queue_origin_view_.playlist_key, old_name))) {
        queue_origin_view_.title = unique;
        if (text_fold_equals(queue_origin_view_.playlist_key, old_name))
            queue_origin_view_.playlist_key = unique;
        if (text_fold_equals(queue_title_, old_name))
            queue_title_ = unique;
        save_session_now();
    }
    if (settings_changed)
        save_settings_now();
    sort_saved_playlists();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        const std::wstring wanted =
            text_fold_equals(active_name, old_name) ? unique : active_name;
        saved_playlist_index_ = wanted.empty() ? -1 : find_saved_playlist(wanted);
        if (saved_playlist_index_ >= 0)
            view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        if (text_fold_equals(active_name, old_name)) {
            recompute_view();
            main_window_.on_view_changed(true, false);
            return true;
        }
    }
    main_window_.on_saved_playlists_changed();
    return true;
}

int App::duplicate_saved_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
        return -1;
    const SavedPlaylist& source = saved_playlists_[static_cast<size_t>(index)];
    if (text_fold_equals(source.name, kLikedSongsName))
        return -1;
    std::vector<std::wstring> existing;
    existing.reserve(saved_playlists_.size());
    for (const SavedPlaylist& playlist : saved_playlists_)
        existing.push_back(playlist.name);
    SavedPlaylist copy;
    copy.name = make_unique_playlist_name(existing, L"Copy of " + source.name);
    copy.tracks = source.tracks;
    const std::wstring created_name = copy.name;
    if (!save_playlist(copy.name, copy.tracks))
        return -1;
    const std::wstring active_name = active_saved_playlist_name();
    saved_playlists_.push_back(std::move(copy));
    if (!settings_.saved_playlist_order.empty()) {
        settings_.saved_playlist_order.push_back(created_name);
        save_settings_now();
    }
    sort_saved_playlists();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        saved_playlist_index_ =
            active_name.empty() ? -1 : find_saved_playlist(active_name);
        if (saved_playlist_index_ >= 0)
            view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    main_window_.on_saved_playlists_changed();
    return find_saved_playlist(created_name);
}

int App::delete_saved_playlists(const std::vector<int>& indices)
{
    const int count = static_cast<int>(saved_playlists_.size());
    std::vector<size_t> remove;
    for (int index : indices) {
        if (index < 0 || index >= count)
            continue;
        const size_t pos = static_cast<size_t>(index);
        if (text_fold_equals(saved_playlists_[pos].name, kLikedSongsName))
            continue;
        if (std::find(remove.begin(), remove.end(), pos) == remove.end())
            remove.push_back(pos);
    }
    if (remove.empty())
        return 0;
    std::sort(remove.begin(), remove.end());
    const std::wstring active_name = active_saved_playlist_name();
    std::vector<std::wstring> removed_names;
    removed_names.reserve(remove.size());
    for (size_t pos : remove)
        removed_names.push_back(saved_playlists_[pos].name);
    // Keep the queue-origin view pointing at the same playlist (or drop it
    // when that playlist itself was removed) so "Go to song" can never
    // resolve to a different playlist after index shifts.
    bool origin_removed = false;
    int origin_shift = 0;
    if (queue_origin_view_.kind == TabViewKind::SavedPlaylist) {
        for (size_t pos : remove) {
            if (static_cast<int>(pos) == queue_origin_view_.playlist_index)
                origin_removed = true;
            else if (static_cast<int>(pos) < queue_origin_view_.playlist_index)
                ++origin_shift;
        }
    }
    for (auto it = remove.rbegin(); it != remove.rend(); ++it) {
        saved_playlists_.erase(
            saved_playlists_.begin() +
            static_cast<std::vector<SavedPlaylist>::difference_type>(*it));
    }
    if (origin_removed) {
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        // The queue and playback stay intact; only the origin label is gone.
        if (main_window_.hwnd())
            main_window_.on_queue_changed();
    } else if (origin_shift > 0) {
        queue_origin_view_.playlist_index -= origin_shift;
    }
    for (int tab = 0; tab < 3; ++tab) {
        if (!tab_memory_valid_[tab])
            continue;
        if (tab_memory_[tab].kind != TabViewKind::SavedPlaylist)
            continue;
        for (const std::wstring& removed : removed_names) {
            if (text_fold_equals(tab_memory_[tab].playlist_key, removed) ||
                (tab_memory_[tab].playlist_key.empty() &&
                 std::find(remove.begin(), remove.end(),
                           static_cast<size_t>(tab_memory_[tab].playlist_index)) != remove.end())) {
                tab_memory_valid_[tab] = false;
                break;
            }
        }
    }
    for (const std::wstring& name : removed_names)
        delete_playlist(name);
    auto& order = settings_.saved_playlist_order;
    const size_t before_order = order.size();
    order.erase(
        std::remove_if(order.begin(), order.end(),
                       [&removed_names](const std::wstring& name) {
                           for (const std::wstring& removed : removed_names) {
                               if (text_fold_equals(name, removed))
                                   return true;
                           }
                           return false;
                       }),
        order.end());
    auto& sorts = settings_.saved_playlist_sorts;
    const size_t before_sorts = sorts.size();
    sorts.erase(
        std::remove_if(sorts.begin(), sorts.end(),
                       [&removed_names](const SavedPlaylistSort& entry) {
                           for (const std::wstring& removed : removed_names) {
                               if (text_fold_equals(entry.name, removed))
                                   return true;
                           }
                           return false;
                       }),
        sorts.end());
    if (order.size() != before_order || sorts.size() != before_sorts)
        save_settings_now();

    if (view_mode_ == ViewMode::SavedPlaylist) {
        saved_playlist_index_ = active_name.empty() ? -1 : find_saved_playlist(active_name);
        if (saved_playlist_index_ < 0) {
            ViewStateSpec spec;
            spec.reset_explorer_view = !settings_.explorer_view;
            switch_view(std::move(spec));
            recompute_view();
            main_window_.on_view_changed(false, true);
            main_window_.on_saved_playlists_changed();
            return static_cast<int>(remove.size());
        }
        view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    main_window_.on_saved_playlists_changed();
    return static_cast<int>(remove.size());
}

bool App::delete_saved_playlist(int index)
{
    return delete_saved_playlists({ index }) > 0;
}

int App::add_tracks_to_saved_playlist(int index, const std::vector<Track>& tracks)
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()) || tracks.empty())
        return 0;
    SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(index)];
    const size_t old_size = playlist.tracks.size();
    std::vector<std::wstring> keys;
    keys.reserve(playlist.tracks.size() + tracks.size());
    for (const Track& track : playlist.tracks)
        keys.push_back(path_fold_key(track.path));
    for (const Track& track : tracks) {
        if (track.path.empty())
            continue;
        const std::wstring key = path_fold_key(track.path);
        if (std::find(keys.begin(), keys.end(), key) != keys.end())
            continue;
        keys.push_back(key);
        playlist.tracks.push_back(track);
    }
    const int added = static_cast<int>(playlist.tracks.size() - old_size);
    if (added <= 0)
        return 0;
    if (!save_playlist(playlist.name, playlist.tracks)) {
        playlist.tracks.resize(old_size);
        return 0;
    }
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ == index) {
        playlist_library_.set_tracks(std::vector<Track>(playlist.tracks));
        recompute_view();
        main_window_.on_view_changed(true, false);
    } else {
        main_window_.on_saved_playlists_changed();
    }
    return added;
}

int App::remove_tracks_from_current_playlist(const std::vector<std::wstring>& paths)
{
    if (view_mode_ != ViewMode::SavedPlaylist || saved_playlist_index_ < 0 ||
        saved_playlist_index_ >= static_cast<int>(saved_playlists_.size()) || paths.empty()) {
        return 0;
    }
    std::vector<std::wstring> keys;
    keys.reserve(paths.size());
    for (const std::wstring& path : paths) {
        if (!path.empty())
            keys.push_back(path_fold_key(path));
    }
    if (keys.empty())
        return 0;
    SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(saved_playlist_index_)];
    const std::vector<Track> backup = playlist.tracks;
    playlist.tracks.erase(
        std::remove_if(playlist.tracks.begin(), playlist.tracks.end(), [&keys](const Track& track) {
            return std::find(keys.begin(), keys.end(), path_fold_key(track.path)) != keys.end();
        }),
        playlist.tracks.end());
    const int removed = static_cast<int>(backup.size() - playlist.tracks.size());
    if (removed <= 0)
        return 0;
    if (!save_playlist(playlist.name, playlist.tracks)) {
        playlist.tracks = backup;
        return 0;
    }
    playlist_library_.set_tracks(std::vector<Track>(playlist.tracks));
    recompute_view();
    main_window_.on_view_changed(true, false);
    return removed;
}

void App::play_saved_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
        return;
    std::vector<Track> items = saved_playlists_[static_cast<size_t>(index)].tracks;
    if (items.empty())
        return;
    TabViewMemory origin;
    origin.kind = TabViewKind::SavedPlaylist;
    origin.playlist_index = index;
    origin.title = saved_playlists_[static_cast<size_t>(index)].name;
    play_tracks(std::move(items), 0, &origin);
}

void App::play_folder(const std::wstring& folder)
{
    // Sidebar Play and Explorer Play All share the same recursive folder
    // collection and snapshot-backed replacement playback.
    explorer_play_all(folder);
}

void App::open_saved_playlist(int index)
{
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
        return;
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ == index &&
        !settings_.explorer_view)
        return; // already open: never reload or reset scroll
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    ViewStateSpec spec;
    spec.mode = ViewMode::SavedPlaylist;
    spec.saved_playlist_index = index;
    spec.title = saved_playlists_[static_cast<size_t>(index)].name;
    spec.playlist_tracks = saved_playlists_[static_cast<size_t>(index)].tracks;
    spec.load_playlist_tracks = true;
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::open_recommended_view()
{
    if (settings_.explorer_view) {
        settings_.explorer_view = false;
        save_settings_now();
    }
    filter_text_.clear();
    ViewStateSpec spec;
    spec.mode = ViewMode::Recommended;
    spec.title = L"Recommended for you";
    switch_view(std::move(spec));
    recompute_view();
    main_window_.on_view_changed(false, true);
}

void App::refresh_recommended_view()
{
    if (view_mode_ != ViewMode::Recommended)
        return;
    recompute_view();
    main_window_.on_view_changed(true, false);
}

void App::export_saved_playlist_dialog(int index)
{
    if (!initialized_ || quitting_)
        return;
    if (index < 0 || index >= static_cast<int>(saved_playlists_.size()))
        return;
    const SavedPlaylist& playlist = saved_playlists_[static_cast<size_t>(index)];
    HWND owner = main_window_.hwnd();

    std::wstring target;
    IFileSaveDialog* dialog = nullptr;
    const HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_IFileSaveDialog, reinterpret_cast<void**>(&dialog));
    if (SUCCEEDED(hr) && dialog) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_OVERWRITEPROMPT | FOS_FORCEFILESYSTEM |
                               FOS_PATHMUSTEXIST);
        }
        dialog->SetTitle(L"Export playlist");
        dialog->SetDefaultExtension(L"m3u8");
        const COMDLG_FILTERSPEC types[] = {
            { L"M3U8 Playlist (*.m3u8)", L"*.m3u8" },
            { L"M3U Playlist (*.m3u)", L"*.m3u" },
        };
        dialog->SetFileTypes(2, types);
        dialog->SetFileTypeIndex(1);
        const std::wstring default_name = sanitize_playlist_filename(playlist.name) + L".m3u8";
        dialog->SetFileName(default_name.c_str());
        if (SUCCEEDED(dialog->Show(owner))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    target = path;
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dialog->Release();
    }
    if (target.empty())
        return;
    if (!export_playlist_m3u8(target, playlist.tracks)) {
        error_dialog(owner, theme_, L"Export M3U8",
                     L"The playlist could not be exported to the selected location.");
    }
}

void App::export_current_playlist_dialog()
{
    const int index = active_saved_playlist();
    if (index >= 0)
        export_saved_playlist_dialog(index);
}

void App::import_saved_playlist_dialog()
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
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_ALLOWMULTISELECT |
                               FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
        }
        dialog->SetTitle(L"Import playlist");
        const COMDLG_FILTERSPEC types[] = {
            { L"M3U8 Playlists (*.m3u8;*.m3u)", L"*.m3u8;*.m3u" },
            { L"All files (*.*)", L"*.*" },
        };
        dialog->SetFileTypes(2, types);
        dialog->SetFileTypeIndex(1);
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
    }
    if (picked.empty())
        return;

    const std::wstring active_name = active_saved_playlist_name();
    std::vector<std::wstring> imported_names;
    for (const std::wstring& source : picked) {
        SavedPlaylist playlist;
        if (!import_playlist_m3u8(source, library_.tracks(), L"", playlist))
            continue;
        if (!save_playlist(playlist.name, playlist.tracks))
            continue;
        imported_names.push_back(playlist.name);
        saved_playlists_.push_back(std::move(playlist));
    }
    if (imported_names.empty()) {
        if (!active_name.empty())
            main_window_.on_saved_playlists_changed();
        error_dialog(owner, theme_, L"Import M3U8",
                     L"None of the selected playlists could be imported.");
        return;
    }
    if (!settings_.saved_playlist_order.empty()) {
        for (const std::wstring& name : imported_names)
            settings_.saved_playlist_order.push_back(name);
        save_settings_now();
    }
    sort_saved_playlists();
    if (view_mode_ == ViewMode::SavedPlaylist) {
        saved_playlist_index_ = active_name.empty() ? -1 : find_saved_playlist(active_name);
        if (saved_playlist_index_ >= 0)
            view_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
    }
    const int first_index = find_saved_playlist(imported_names.front());
    if (first_index >= 0)
        open_saved_playlist(first_index);
    else
        main_window_.on_saved_playlists_changed();
}

// ---------------------------------------------------------------------------
// Playback
// ---------------------------------------------------------------------------

App::NextDecision App::decide_next_playback(bool natural_end) const
{
    NextDecision decision;
    if (radio_active_)
        return decision;
    if (autoplay_playing_) {
        const int idx = autoplay_current_index();
        if (idx >= 0) {
            const Track* current = &recommended_[static_cast<size_t>(idx)];
            if (natural_end && queue_.repeat() == RepeatMode::One) {
                decision.kind = NextDecision::AutoplayTrack;
                decision.track = current;
                return decision;
            }
            if (idx + 1 < static_cast<int>(recommended_.size())) {
                decision.kind = NextDecision::AutoplayTrack;
                decision.track = &recommended_[static_cast<size_t>(idx + 1)];
                return decision;
            }
            if (settings_.autoplay_youtube && !queue_origin_is_youtube_home()) {
                const std::wstring id = youtube_video_id_from_path(current->path);
                if (id.empty() || id != autoplay_failed_for_)
                    decision.kind = NextDecision::LoadingRecommendations;
            }
            return decision;
        }
    }
    const Track* current = queue_.current();
    if (!current)
        return decision;
    const auto& order = queue_.order();
    const int current_index = queue_.current_index();
    const int count = static_cast<int>(queue_.size());
    if (count <= 0 || order.empty() || current_index < 0)
        return decision;
    auto valid_track = [this, count](int index) -> const Track* {
        if (index < 0 || index >= count)
            return nullptr;
        return queue_.track_at(static_cast<size_t>(index));
    };
    if (natural_end && queue_.repeat() == RepeatMode::One) {
        decision.kind = NextDecision::QueueTrack;
        decision.track = current;
        return decision;
    }
    int pos = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == current_index) {
            pos = static_cast<int>(i);
            break;
        }
    }
    if (pos >= 0 && pos + 1 < static_cast<int>(order.size())) {
        if (const Track* next = valid_track(order[static_cast<size_t>(pos) + 1])) {
            decision.kind = NextDecision::QueueTrack;
            decision.track = next;
            return decision;
        }
    }
    if (queue_.repeat() == RepeatMode::All) {
        if (const Track* next = valid_track(order[0])) {
            decision.kind = NextDecision::QueueTrack;
            decision.track = next;
            return decision;
        }
    }
    if (settings_.autoplay_youtube && !queue_origin_is_youtube_home()) {
        if (!recommended_.empty()) {
            decision.kind = NextDecision::Recommendation;
            decision.track = &recommended_.front();
            return decision;
        }
        if (is_youtube_track_path(current->path)) {
            const std::wstring id = youtube_video_id_from_path(current->path);
            if (id.empty() || id != autoplay_failed_for_)
                decision.kind = NextDecision::LoadingRecommendations;
        }
    }
    return decision;
}

const Track* App::next_queue_track() const
{
    const int current = queue_.current_index();
    const auto& order = queue_.order();
    if (current < 0 || order.empty() || queue_.empty())
        return nullptr;
    int pos = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] == current) {
            pos = static_cast<int>(i);
            break;
        }
    }
    if (pos < 0)
        return nullptr;
    if (pos + 1 < static_cast<int>(order.size())) {
        const int next = order[static_cast<size_t>(pos) + 1];
        return next >= 0 && static_cast<size_t>(next) < queue_.size()
                   ? queue_.track_at(static_cast<size_t>(next))
                   : nullptr;
    }
    if (queue_.repeat() == RepeatMode::All) {
        const int next = order[0];
        return next >= 0 && static_cast<size_t>(next) < queue_.size()
                   ? queue_.track_at(static_cast<size_t>(next))
                   : nullptr;
    }
    return nullptr;
}

// While track N plays, warm track N+1: resolve its stream URL and start its
// cache download when the single download/resolve jobs are idle. Bounded to
// one target; reuses job cancellation so skips/queue changes never race.
void App::maybe_prefetch_next_youtube()
{
    if (player_.info_fast().state != PlayerState::Playing)
        return;
    const Track* current = nullptr;
    const Track* next = nullptr;
    if (autoplay_playing_) {
        current = active_playback_track();
        const int idx = autoplay_current_index();
        if (idx >= 0 && static_cast<size_t>(idx + 1) < recommended_.size())
            next = &recommended_[static_cast<size_t>(idx + 1)];
    } else {
        current = queue_.current();
        next = next_queue_track();
    }
    YoutubePrefetchInput in;
    in.radio_active = radio_active_;
    in.player_playing = true;
    in.current_is_youtube = current && is_youtube_track_path(current->path);
    in.has_next = next != nullptr;
    in.next_is_youtube = next && is_youtube_track_path(next->path);
    in.repeat_one = queue_.repeat() == RepeatMode::One;
    if (current)
        in.current_id = youtube_video_id_from_path(current->path);
    if (next)
        in.next_id = youtube_video_id_from_path(next->path);
    if (in.next_id.empty())
        return;
    if (prefetch_target_id_ != in.next_id) {
        prefetch_target_id_ = in.next_id;
        prefetch_resolve_pending_id_.clear();
        prefetch_download_attempted_id_.clear();
    }
    in.next_cached = !find_cached_youtube_file(in.next_id).empty();
    in.next_resolve_inflight = prefetch_resolve_pending_id_ == in.next_id;
    const bool have_prefetched =
        prefetched_stream_.id == in.next_id && !prefetched_stream_.info.url.empty() &&
        GetTickCount64() - prefetched_stream_.resolved_at_ms < 4u * 60u * 1000u;
    in.next_resolve_attempted = in.next_resolve_inflight || have_prefetched;
    // One prefetch download attempt per target (bounded rate/egress use).
    in.any_download_active = !youtube_downloads_.empty() ||
                             prefetch_download_attempted_id_ == in.next_id;
    in.current_settled = !session_.active;
    const YoutubePrefetchDecision decision = decide_youtube_next_prefetch(in);
    if (decision.video_id.empty())
        return;
    if (decision.resolve_stream) {
        start_youtube_stream(decision.video_id);
        prefetch_resolve_pending_id_ = decision.video_id;
    }
    if (decision.start_download) {
        prefetch_download_attempted_id_ = decision.video_id;
        start_youtube_download(decision.video_id);
    }
}

void App::preload_next()
{
    const Track* next = next_queue_track();
    if (!next) {
        player_.set_next_file(std::wstring());
        return;
    }
    if (is_youtube_track_path(next->path)) {
        player_.set_next_file(std::wstring());
        const std::wstring id = youtube_video_id_from_path(next->path);
        // One download job at a time: starting another cancels the current one.
        if (!id.empty() && find_cached_youtube_file(id).empty() && youtube_downloads_.empty())
            start_youtube_download(id);
        return;
    }
    player_.set_next_file(next->path);
}

std::wstring App::resolved_play_path(const Track& track) const
{
    if (!is_youtube_track_path(track.path))
        return cue_real_path(track.path);
    const std::wstring cached = find_cached_youtube_file(youtube_video_id_from_path(track.path));
    return cached.empty() ? track.path : cached;
}

bool App::play_current(bool from_error_skip)
{
    if (!from_error_skip)
        error_skip_streak_ = 0;
    const Track* track = active_playback_track();
    if (!track) {
        cancel_pending_playback();
        player_.stop();
        status_error_.clear();
        status_note_.clear();
        update_current_row();
        return false;
    }
    status_error_.clear();
    last_player_error_.clear();
    if (!radio_active_ && !from_error_skip)
        record_play_history(*track, false);
    if (is_youtube_track_path(track->path)) {
        const std::wstring id = youtube_video_id_from_path(track->path);
        record_youtube_listened(id, track->artist, track_display_title(*track));
        record_autoplay_played(id);
    } else if (!radio_active_ && track->path.find(L"://") == std::wstring::npos) {
        record_local_listened(*track);
    }
    if (!radio_active_ && !autoplay_playing_ && queue_origin_is_youtube_home()) {
        const std::vector<int>& order = queue_.order();
        const int current = queue_.current_index();
        const auto it = std::find(order.begin(), order.end(), current);
        if (current >= 0 && it != order.end() &&
            static_cast<int>(order.end() - it) <= 3)
            maybe_extend_youtube_home();
    }
    if (is_youtube_track_path(track->path)) {
        const std::wstring id = youtube_video_id_from_path(track->path);
        if (dead_youtube_ids_.count(id) && find_cached_youtube_file(id).empty()) {
            lm_log(L"app", L"skip known-dead youtube id " + id);
            skip_after_error(L"YouTube: this video is unavailable.");
            return true;
        }
        if (find_cached_youtube_file(id).empty()) {
            // Stream-first for every uncached track: resolve the native
            // visionOS URL and play immediately while the cache download runs
            // in the background; a mid-stream failure resumes from cache.
            status_note_ = find_ytdlp_path().empty() ? L"Setting up YouTube support..."
                                                     : L"Loading YouTube audio...";
            session_ = PlaySession{}; // fresh request: no stale flags/counters
            session_.active = true;
            session_.is_radio = false;
            session_.is_youtube = true;
            session_.video_id = id;
            session_.expect_path = track->path;
            session_.restore_path.clear();
            session_.restore_sec = 0.0;
            player_.stop();
            player_.set_next_file(std::wstring());
            // Progressive playback first: resolve the direct stream URL and
            // start buffering/playing right away (essential for hours-long
            // tracks). The cache download starts only once the stream is
            // playing, and a new track cancels the previous download unless
            // this track's next-track prefetch download is already running.
            if (youtube_downloads_.find(id) == youtube_downloads_.end())
                youtube_cancel_download();
            youtube_cancel_resolve();
            session_.resolve_retries = 0;
            start_youtube_stream(id);
            update_current_row();
            main_window_.on_playback_changed();
            return true;
        }
    }
    status_note_.clear();
    const std::wstring play_path = resolved_play_path(*track);
    session_ = PlaySession{};
    session_.active = true;
    session_.is_radio = false;
    session_.is_youtube = false;
    session_.is_stream = false;
    session_.video_id.clear();
    session_.expect_path = play_path;
    session_.restore_path = restore_position_path_;
    session_.restore_sec = restore_position_sec_;
    apply_audio_settings();
    player_.play_file_async(play_path);
    // Cue segment: seek to the segment start once the open lands (the
    // session-restore path below applies it). A pending session restore
    // for this same track wins (mid-segment resume).
    if (track->cue_start_sec >= 0.0 && restore_position_path_ != track->path) {
        session_.restore_path = play_path;
        session_.restore_sec = track->cue_start_sec;
    }
    update_current_row();
    main_window_.on_playback_changed();
    return true;
}

void App::skip_after_error(const std::wstring& error)
{
    const std::wstring message =
        error.empty() ? L"Unable to play this track." : error;
    const size_t count = queue_.size();
    if (error_skip_streak_ + 1 < count && queue_.advance(false)) {
        ++error_skip_streak_;
        status_error_ = message;
        status_note_.clear();
        play_current(true);
        return;
    }
    error_skip_streak_ = 0;
    cancel_pending_playback();
    player_.stop();
    player_.set_next_file(std::wstring());
    status_note_.clear();
    status_error_ = message;
    was_active_ = false;
    update_current_row();
    main_window_.on_playback_changed();
    save_session_now();
}

void App::cancel_pending_playback()
{
    // One in-flight request at a time: cancelling drops the whole session
    // (flags, paths, counters, stream transport) so nothing stale can be
    // attributed to the next play.
    session_ = PlaySession{};
}

namespace {

QueueSessionOrigin to_session_origin(const TabViewMemory& memory,
                                     const std::wstring& title)
{
    QueueSessionOrigin origin;
    origin.kind = static_cast<int>(memory.kind);
    origin.root_id = memory.root_id;
    origin.index = memory.playlist_index;
    origin.smart_kind = memory.smart_kind;
    origin.search_kind = memory.search_kind;
    origin.coll_kind = memory.collection_kind;
    origin.coll_param = memory.collection_param;
    origin.query = memory.query;
    origin.title = title;
    switch (memory.kind) {
    case TabViewKind::Folder:
        origin.name = memory.folder_prefix;
        break;
    case TabViewKind::SmartGroup:
        origin.name = memory.smart_name;
        origin.artist = memory.smart_artist;
        break;
    case TabViewKind::RadioGroup:
        origin.name = memory.radio_group_id;
        break;
    default:
        break;
    }
    return origin;
}

TabViewMemory from_session_origin(const QueueSessionOrigin& origin)
{
    TabViewMemory memory;
    memory.kind = static_cast<TabViewKind>(origin.kind);
    memory.root_id = origin.root_id;
    memory.playlist_index = origin.index;
    memory.smart_kind = origin.smart_kind;
    memory.search_kind = origin.search_kind;
    memory.query = origin.query;
    memory.title = origin.title;
    memory.collection_kind = origin.coll_kind;
    memory.collection_param = origin.coll_param;
    switch (memory.kind) {
    case TabViewKind::Folder:
        memory.folder_prefix = origin.name;
        break;
    case TabViewKind::SmartGroup:
        memory.smart_name = origin.name;
        memory.smart_artist = origin.artist;
        break;
    case TabViewKind::RadioGroup:
        memory.radio_group_id = origin.name;
        break;
    case TabViewKind::YTPreview:
        // Preview playlists are not persisted; restore as the search
        // that produced the preview instead.
        memory.kind = origin.search_kind == static_cast<int>(YouTubeSearchKind::Playlists)
                          ? TabViewKind::YTPlaylistsSearch
                          : TabViewKind::YTSongsSearch;
        break;
    default:
        break;
    }
    return memory;
}

} // namespace

void App::apply_restored_origin(const QueueSession& session)
{
    if (!session.has_origin)
        return;
    queue_origin_view_ = from_session_origin(session.origin);
    queue_origin_selection_ = derive_origin_selection(queue_origin_view_);
    has_queue_origin_ = true;
    if (!session.origin.title.empty())
        queue_title_ = session.origin.title;
}

void App::save_session_now()
{
    if (!initialized_ || !main_window_.hwnd())
        return;
    // Do not overwrite the persisted session while the async restore is still
    // pending and the queue has not been populated yet.
    if (queue_.empty() && session_restore_state_)
        return;
    const int current = queue_.current_index();
    double position = 0.0;
    if (const Track* current_track = queue_.current()) {
        const PlayerInfo info = player_.info();
        const std::wstring play_path = resolved_play_path(*current_track);
        if (info.state != PlayerState::Stopped && !info.path.empty() &&
            (info.path == current_track->path || info.path == play_path)) {
            position = info.position_sec;
        }
    }
    // Compact session stores only paths; library metadata is already cached.
    std::vector<std::wstring> paths;
    paths.reserve(queue_.size());
    for (size_t i = 0; i < queue_.size(); ++i) {
        if (const Track* track = queue_.track_at(i))
            paths.push_back(track->path);
    }
    QueueSessionOrigin origin;
    const QueueSessionOrigin* origin_ptr = nullptr;
    if (has_queue_origin_ && !queue_.empty()) {
        origin = to_session_origin(queue_origin_view_, queue_origin_view_.title);
        if (origin.kind != 0)
            origin_ptr = &origin;
    }
    save_queue_session(paths, current, position, origin_ptr);
}

void App::after_queue_changed()
{
    update_current_row();
    main_window_.on_queue_changed();
    save_session_now();
}

void App::clear_playlist_order_backup()
{
    has_playlist_order_backup_ = false;
    playlist_order_backup_.clear();
    playlist_order_current_path_.clear();
    playlist_sort_column_ = -1;
    playlist_sort_desc_ = false;
}

void App::reset_view_sort_default()
{
    if (settings_.explorer_view) {
        explorer_sort_column_ = 1;
        explorer_sort_desc_ = false;
        recompute_explorer_entries();
        main_window_.on_view_changed(true, false);
        return;
    }
    if (settings_.sort_column == 0 && !settings_.sort_descending)
        return;
    settings_.sort_column = 0;
    settings_.sort_descending = false;
    save_settings_now();
    recompute_view();
    main_window_.on_view_changed(true, false);
}

void App::play_visible_row(int row)
{
    if (view_mode_ == ViewMode::Recommended) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        if (index >= recommended_view_tracks_.size())
            return;
        const std::wstring& path = recommended_view_tracks_[index].path;
        for (size_t i = 0; i < recommended_.size(); ++i) {
            if (recommended_[i].path == path) {
                if (autoplay_playing_ && autoplay_current_path_ == path) {
                    const PlayerFastInfo info = player_.info_fast();
                    if (info.state == PlayerState::Paused) {
                        player_.resume();
                        main_window_.on_playback_changed();
                    } else if (info.state == PlayerState::Stopped) {
                        play_autoplay_row(static_cast<int>(i));
                    }
                    return;
                }
                play_autoplay_row(static_cast<int>(i));
                return;
            }
        }
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        if (index >= youtube_search_tracks_.size())
            return;
        if (youtube_search_kind_ == YouTubeSearchKind::Songs) {
            // A song search result plays on its own; it must not replace the
            // queue with every search hit.
            play_tracks(std::vector<Track>{ youtube_search_tracks_[index] }, 0);
            return;
        }
        const YouTubeUrlInfo info = parse_youtube_url(youtube_search_tracks_[index].path);
        if (!info.valid)
            return;
        for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
            if (youtube_playlists_[i].id == info.playlist_id) {
                open_youtube_playlist(static_cast<int>(i));
                return;
            }
        }
        // Open the playlist as a temporary preview: playing/searching does not
        // save it to the sidebar until the user clicks Save Playlist.
        launch_youtube_import(info.canonical_url, info.playlist_id, -1, false);
        return;
    }
    if (view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        const std::vector<Track>& tracks = active_tracks();
        if (index >= tracks.size())
            return;
        if (view_mode_ == ViewMode::RadioSearch || radio_view_user_) {
            play_radio_station(tracks[index]);
            return;
        }
        // Catalog/liked play loads the whole visible list as the queue
        // context (the filtered group when a group view is active), so
        // Next/Prev walk the stations the user is looking at.
        std::vector<Track> context;
        context.reserve(visible_.size());
        int current = -1;
        std::vector<char> seen(tracks.size(), 0);
        for (size_t vi = 0; vi < visible_.size(); ++vi) {
            const uint32_t idx = visible_[vi];
            if (idx >= tracks.size() || seen[idx])
                continue;
            seen[idx] = 1;
            if (static_cast<int>(vi) == row)
                current = static_cast<int>(context.size());
            Track item = tracks[idx];
            // Album = section name in the queue (group pages show one
            // header; the full catalog sections by category).
            if (!radio_view_group_id_.empty()) {
                item.album = radio_view_group_name_;
            } else if (radio_view_user_) {
                item.album = L"Liked Radios";
            } else {
                const RadioCategory* category = nullptr;
                if (radio_category_for_flat_index(static_cast<int>(idx), category) >= 0 &&
                    category)
                    item.album = category->name;
            }
            context.push_back(std::move(item));
        }
        if (current < 0) {
            play_radio_station(tracks[index]);
            return;
        }
        play_radio_context(context, current, true,
                           !radio_view_group_id_.empty() ? radio_view_group_name_
                           : radio_view_user_              ? std::wstring(L"Liked Radios")
                                                           : std::wstring(L"LightMusic Radios"));
        return;
    }
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        explorer_play_row(row);
        return;
    }
    if (row < 0 || static_cast<size_t>(row) >= visible_.size())
        return;
    if (reuse_existing_playlist_queue(row))
        return;
    const std::shared_ptr<const std::vector<Track>> snapshot = active_snapshot();
    if (!snapshot || snapshot->empty())
        return;
    play_snapshot_tracks(snapshot, visible_, row);
}

bool App::reuse_existing_playlist_queue(int current_row)
{
    if (view_mode_ != ViewMode::SavedPlaylist && view_mode_ != ViewMode::YouTubePlaylist)
        return false;
    if (current_row < 0 || static_cast<size_t>(current_row) >= visible_.size())
        return false;
    const std::shared_ptr<const std::vector<Track>> snapshot = active_snapshot();
    if (!snapshot || snapshot->empty() || queue_.size() != visible_.size())
        return false;
    for (size_t i = 0; i < visible_.size(); ++i) {
        const uint32_t index = visible_[i];
        const Track* queued = queue_.track_at(i);
        if (index >= snapshot->size() || !queued ||
            queued->path != (*snapshot)[index].path)
            return false;
    }
    const uint32_t wanted_index = visible_[static_cast<size_t>(current_row)];
    if (wanted_index >= snapshot->size())
        return false;
    const std::wstring& wanted_path = (*snapshot)[wanted_index].path;
    for (size_t i = 0; i < queue_.size(); ++i) {
        const Track* queued = queue_.track_at(i);
        if (queued && queued->path == wanted_path) {
            play_queue_row(static_cast<int>(i));
            return true;
        }
    }
    return false;
}

void App::play_visible_rows(const std::vector<int>& rows, int current_row)
{
    if (rows.empty())
        return;
    if (view_mode_ == ViewMode::Recommended) {
        play_visible_row(current_row);
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        if (youtube_search_kind_ != YouTubeSearchKind::Songs) {
            play_visible_row(current_row); // playlist result: open/preview it
            return;
        }
        if (current_row < 0 || static_cast<size_t>(current_row) >= visible_.size())
            return;
        std::vector<Track> picked;
        int current = -1;
        auto append = [&](int row) {
            if (row < 0 || static_cast<size_t>(row) >= visible_.size())
                return;
            const uint32_t index = visible_[static_cast<size_t>(row)];
            if (index >= youtube_search_tracks_.size())
                return;
            if (row == current_row)
                current = static_cast<int>(picked.size());
            picked.push_back(youtube_search_tracks_[index]);
        };
        if (rows.size() > 1) {
            for (int row : rows)
                append(row);
        }
        if (picked.empty() || current < 0) {
            picked.clear();
            current = -1;
            append(current_row);
        }
        if (picked.empty() || current < 0)
            return;
        play_tracks(std::move(picked), current);
        return;
    }
    if (view_mode_ == ViewMode::Radio || view_mode_ == ViewMode::RadioSearch) {
        play_visible_row(current_row);
        return;
    }
    if (settings_.explorer_view && view_mode_allows_explorer(view_mode_)) {
        if (current_row < 0 || static_cast<size_t>(current_row) >= explorer_entries_.size())
            return;
        if (explorer_entries_[static_cast<size_t>(current_row)].is_folder) {
            play_visible_row(current_row);
            return;
        }
        const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
        if (!snapshot)
            return;
        std::vector<uint32_t> indices;
        indices.reserve(rows.size());
        int current = -1;
        auto append = [&](int row) {
            if (row < 0 || static_cast<size_t>(row) >= explorer_entries_.size())
                return;
            const ExplorerEntry& entry = explorer_entries_[static_cast<size_t>(row)];
            if (entry.is_folder || entry.track_index >= snapshot->size())
                return;
            if (row == current_row)
                current = static_cast<int>(indices.size());
            indices.push_back(entry.track_index);
        };
        if (rows.size() > 1) {
            for (int row : rows)
                append(row);
        }
        if (indices.empty() || current < 0) {
            indices.clear();
            current = -1;
            append(current_row);
        }
        if (indices.empty() || current < 0)
            return;
        play_snapshot_tracks(snapshot, indices, current);
        return;
    }
    if (current_row < 0 || static_cast<size_t>(current_row) >= visible_.size())
        return;
    const std::shared_ptr<const std::vector<Track>> snapshot = active_snapshot();
    if (!snapshot || snapshot->empty())
        return;
    // Playing a track inside a saved/local or YouTube playlist loads that
    // playlist into the queue (starting at the chosen track); ctrl/shift
    // multi-selection still queues just the selected rows. When that same
    // playlist is already the queue, just jump within it so recommendations
    // are not regenerated on every click.
    if (rows.size() <= 1 &&
        (view_mode_ == ViewMode::SavedPlaylist || view_mode_ == ViewMode::YouTubePlaylist)) {
        if (reuse_existing_playlist_queue(current_row))
            return;
        play_snapshot_tracks(snapshot, visible_, current_row);
        return;
    }
    std::vector<uint32_t> indices;
    indices.reserve(rows.size());
    int current = -1;
    auto append = [&](int row) {
        if (row < 0 || static_cast<size_t>(row) >= visible_.size())
            return;
        const uint32_t index = visible_[static_cast<size_t>(row)];
        if (index >= snapshot->size())
            return;
        if (row == current_row)
            current = static_cast<int>(indices.size());
        indices.push_back(index);
    };
    if (rows.size() > 1) {
        for (int row : rows)
            append(row);
    }
    if (indices.empty() || current < 0) {
        indices.clear();
        current = -1;
        append(current_row);
    }
    if (indices.empty() || current < 0)
        return;
    play_snapshot_tracks(snapshot, indices, current);
}

void App::play_tracks(std::vector<Track> items, int current,
                      const TabViewMemory* origin_override)
{
    if (items.empty())
        return;
    leave_autoplay_playback();
    cancel_pending_sidebar_play(); // explicit playback cancels deferred rows
    ++user_play_generation_;
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue(); // playing themes replaces the radio context
    clear_autoplay_recommendations(); // a fresh user queue drops the old mix
    capture_queue_origin(origin_override);
    queue_title_.clear();
    clear_playlist_order_backup();
    current = std::clamp(current, 0, static_cast<int>(items.size()) - 1);
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_items(std::move(items), current);
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    main_window_.reveal_playlist_track(current);
}

void App::play_snapshot_tracks(std::shared_ptr<const std::vector<Track>> snapshot,
                               const std::vector<uint32_t>& indices, int current,
                               const TabViewMemory* origin_override)
{
    if (!snapshot || snapshot->empty() || indices.empty())
        return;
    bool has_valid = false;
    for (uint32_t index : indices) {
        if (index < snapshot->size()) {
            has_valid = true;
            break;
        }
    }
    if (!has_valid)
        return;
    leave_autoplay_playback();
    cancel_pending_sidebar_play(); // explicit playback cancels deferred rows
    ++user_play_generation_;
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue(); // playing themes replaces the radio context
    clear_autoplay_recommendations(); // a fresh user queue drops the old mix
    capture_queue_origin(origin_override);
    // The queue header names its context (playlist/group/view title).
    queue_title_.clear();
    switch (view_mode_) {
    case ViewMode::SavedPlaylist:
        if (saved_playlist_index_ >= 0 &&
            saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
            queue_title_ = saved_playlists_[static_cast<size_t>(saved_playlist_index_)].name;
        break;
    case ViewMode::YouTubePlaylist:
        if (youtube_preview_) {
            queue_title_ = youtube_preview_playlist_.title;
        } else if (youtube_playlist_index_ >= 0 &&
                   youtube_playlist_index_ <
                       static_cast<int>(youtube_playlists_.size())) {
            queue_title_ =
                youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].title;
        }
        break;
    case ViewMode::SmartArtist:
    case ViewMode::SmartAlbum:
    case ViewMode::SmartGenre:
    case ViewMode::Folder:
    case ViewMode::AllTracks:
        queue_title_ = view_title_;
        break;
    default:
        break;
    }
    clear_playlist_order_backup();
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_snapshot_items(std::move(snapshot), indices, current);
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    main_window_.reveal_playlist_track(current);
}

void App::explorer_play_row(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= explorer_entries_.size())
        return;
    if (explorer_entries_[static_cast<size_t>(row)].is_folder) {
        explorer_enter_folder(explorer_entries_[static_cast<size_t>(row)].full_path);
        return;
    }
    const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
    if (!snapshot)
        return;
    std::vector<uint32_t> indices;
    indices.reserve(explorer_entries_.size());
    int current = -1;
    for (size_t i = 0; i < explorer_entries_.size(); ++i) {
        const ExplorerEntry& entry = explorer_entries_[i];
        if (entry.is_folder || entry.track_index >= snapshot->size())
            continue;
        if (static_cast<int>(i) == row)
            current = static_cast<int>(indices.size());
        indices.push_back(entry.track_index);
    }
    if (indices.empty() || current < 0)
        return;
    play_snapshot_tracks(snapshot, indices, current);
}

void App::explorer_play_all(const std::wstring& folder_path)
{
    if (folder_path.empty())
        return;
    const std::shared_ptr<const std::vector<Track>> snapshot = library_.snapshot();
    if (!snapshot || snapshot->empty())
        return;
    const std::vector<uint32_t> indices = track_indices_under_folder(*snapshot, folder_path);
    if (indices.empty())
        return;
    const std::wstring normalized = normalize_root(folder_path);
    if (normalized.empty())
        return;
    TabViewMemory origin;
    origin.kind = TabViewKind::Folder;
    origin.root_id = find_root_for_path(normalized);
    origin.folder_prefix = normalized;
    if (origin.folder_prefix.back() != L'\\' && origin.folder_prefix.back() != L'/')
        origin.folder_prefix.push_back(L'\\');
    origin.title = path_display_name(normalized);
    if (origin.title.empty())
        origin.title = origin.folder_prefix;
    const int start = settings_.shuffle && indices.size() > 1
                          ? random_start_index(static_cast<int>(indices.size()))
                          : 0;
    play_snapshot_tracks(snapshot, indices, start, &origin);
}

void App::play_queue_row(int row)
{
    if (row < 0 || static_cast<size_t>(row) >= queue_.size())
        return;
    leave_autoplay_playback();
    cancel_pending_sidebar_play(); // explicit queue playback cancels deferred rows
    ++user_play_generation_;
    if (radio_group_queue_ && radio_active_) {
        // Station-list context: jumping to a queue row plays that station
        // and keeps the group queue/radio state intact.
        queue_.set_current(row);
        play_radio_queue_current();
        main_window_.on_queue_changed();
        save_session_now();
        return;
    }
    if (!radio_active_ && row == queue_.current_index()) {
        const PlayerFastInfo info = player_.info_fast();
        if (info.state != PlayerState::Stopped) {
            if (info.state == PlayerState::Paused) {
                player_.resume();
                main_window_.on_playback_changed();
            }
            return;
        }
    }
    // Jump within the existing playlist: keep every queue item, rebuild the
    // playback order around the chosen row and play it.
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue();
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_current(row);
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    save_session_now();
}

void App::play_next_track(const Track& track)
{
    ++user_play_generation_;
    clear_playlist_order_backup();
    if (radio_active_) {
        // Radio keeps sounding; the track waits at the head of the
        // pending theme queue (Next starts it).
        if (pending_theme_queue_.empty())
            pending_origin_view_ = capture_current_view();
        pending_theme_queue_.insert(pending_theme_queue_.begin(), track);
        main_window_.invalidate_transport();
        return;
    }
    if (queue_.empty()) {
        radio_active_ = false;
        capture_queue_origin();
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_items(std::vector<Track>{ track }, 0);
        update_current_row();
        play_current();
        main_window_.on_queue_changed();
        return;
    }
    queue_.insert_next(track);
    after_queue_changed();
    main_window_.invalidate_transport();
}

void App::play_next_tracks(const std::vector<Track>& tracks)
{
    if (tracks.empty())
        return;
    ++user_play_generation_;
    clear_playlist_order_backup();
    if (radio_active_) {
        // Play Next during radio: the block goes to the head of the
        // pending theme queue, order preserved, radio untouched.
        if (pending_theme_queue_.empty())
            pending_origin_view_ = capture_current_view();
        pending_theme_queue_.insert(pending_theme_queue_.begin(), tracks.begin(),
                                    tracks.end());
        main_window_.invalidate_transport();
        return;
    }
    if (queue_.empty()) {
        radio_active_ = false;
        capture_queue_origin();
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_items(tracks, 0);
        update_current_row();
        play_current();
        main_window_.on_queue_changed();
        return;
    }
    // insert_next places each track right after the current one, so insert in
    // reverse to keep the caller's selection order.
    if (queue_.has_current()) {
        for (auto it = tracks.rbegin(); it != tracks.rend(); ++it)
            queue_.insert_next(*it);
    } else {
        for (const Track& track : tracks)
            queue_.append(track);
    }
    after_queue_changed();
    main_window_.invalidate_transport();
}

void App::add_to_queue(const Track& track)
{
    clear_playlist_order_backup();
    if (radio_active_) {
        if (pending_theme_queue_.empty())
            pending_origin_view_ = capture_current_view();
        pending_theme_queue_.push_back(track);
        main_window_.invalidate_transport();
        return;
    }
    queue_.append(track);
    after_queue_changed();
    main_window_.invalidate_transport();
}

void App::add_to_queue_tracks(const std::vector<Track>& tracks)
{
    if (tracks.empty())
        return;
    clear_playlist_order_backup();
    if (radio_active_) {
        // Enqueue during radio: themes wait in the pending queue and
        // the radio keeps sounding (never mixed into the station list).
        if (pending_theme_queue_.empty())
            pending_origin_view_ = capture_current_view();
        pending_theme_queue_.insert(pending_theme_queue_.end(), tracks.begin(),
                                    tracks.end());
        main_window_.invalidate_transport();
        return;
    }
    const int first_added = static_cast<int>(queue_.size());
    for (const Track& track : tracks)
        queue_.append(track);
    after_queue_changed();
    main_window_.reveal_playlist_track(first_added);
    main_window_.invalidate_transport();
}

std::vector<Track> App::tracks_under_folder(const std::wstring& folder) const
{
    std::vector<Track> out;
    const std::vector<Track>& tracks = library_.tracks();
    const std::vector<uint32_t> indices = track_indices_under_folder(tracks, folder);
    out.reserve(indices.size());
    for (uint32_t index : indices) {
        if (index < tracks.size())
            out.push_back(tracks[index]);
    }
    return out;
}

void App::add_folder_to_queue(const std::wstring& folder)
{
    add_to_queue_tracks(tracks_under_folder(folder));
}

bool App::add_folder_to_saved_playlist(int index, const std::wstring& folder)
{
    return add_tracks_to_saved_playlist(index, tracks_under_folder(folder));
}

void App::move_queue_row(int from, int to)
{
    if (from < 0 || to < 0 || from >= static_cast<int>(queue_.size()) ||
        to >= static_cast<int>(queue_.size()) || from == to) {
        return;
    }
    clear_playlist_order_backup();
    queue_.move_item(static_cast<size_t>(from), static_cast<size_t>(to));
    update_current_row();
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    save_session_now();
}

void App::sort_playlist_by_column(int column)
{
    if (column <= 0) {
        reset_playlist_order();
        return;
    }
    if (column > kSortColumnMax)
        return;
    const size_t n = queue_.size();
    if (n <= 1)
        return;
    const int previous_sort_column = playlist_sort_column_;
    const bool previous_sort_desc = playlist_sort_desc_;
    toggle_sort_state(playlist_sort_column_, playlist_sort_desc_, column);
    bool created_backup = false;
    if (!has_playlist_order_backup_) {
        playlist_order_backup_ = queue_.materialize();
        if (const Track* current = queue_.current())
            playlist_order_current_path_ = current->path;
        has_playlist_order_backup_ = true;
        created_backup = true;
    }
    std::vector<TrackSortFields> fields;
    fields.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const Track* t = queue_.track_at(i);
        fields.push_back(t ? make_track_sort_fields(*t) : TrackSortFields{});
    }
    const std::vector<uint32_t> sorted =
        sort_track_indices(fields, playlist_sort_key(column), playlist_sort_desc_);
    std::vector<int> order(n);
    for (size_t i = 0; i < n; ++i)
        order[i] = static_cast<int>(sorted[i]);
    if (!queue_.reorder(order)) {
        if (created_backup) {
            has_playlist_order_backup_ = false;
            playlist_order_backup_.clear();
            playlist_order_current_path_.clear();
        }
        playlist_sort_column_ = previous_sort_column;
        playlist_sort_desc_ = previous_sort_desc;
        return;
    }
    update_current_row();
    if (queue_.current())
        main_window_.reveal_playlist_track(queue_.current_index());
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    save_session_now();
}

void App::reset_playlist_order()
{
    if (playlist_sort_column_ < 0 && !has_playlist_order_backup_)
        return;
    playlist_sort_column_ = -1;
    playlist_sort_desc_ = false;
    if (has_playlist_order_backup_) {
        std::wstring keep_path;
        if (const Track* current = queue_.current())
            keep_path = current->path;
        if (keep_path.empty())
            keep_path = playlist_order_current_path_;
        int current = 0;
        for (size_t i = 0; i < playlist_order_backup_.size(); ++i) {
            if (playlist_order_backup_[i].path == keep_path) {
                current = static_cast<int>(i);
                break;
            }
        }
        std::vector<Track> items = playlist_order_backup_;
        has_playlist_order_backup_ = false;
        playlist_order_backup_.clear();
        playlist_order_current_path_.clear();
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_items(std::move(items), current);
        update_current_row();
        main_window_.on_queue_changed();
        main_window_.invalidate_transport();
        save_session_now();
    }
}

void App::remove_queue_row(int row)
{
    if (row < 0 || row >= static_cast<int>(queue_.size()))
        return;
    clear_playlist_order_backup();
    const bool was_current = row == queue_.current_index();
    const bool was_active =
        !radio_active_ && player_.info_fast().state != PlayerState::Stopped;
    queue_.remove_at(static_cast<size_t>(row));
    if (queue_.empty()) {
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
    }
    update_current_row();
    if (was_current && was_active) {
        if (queue_.has_current())
            play_current();
        else
            stop_playback();
    }
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    save_session_now();
}

void App::clear_queue()
{
    cancel_pending_sidebar_play();
    clear_playlist_order_backup();
    const bool was_radio = radio_active_;
    radio_group_queue_ = false;
    clear_pending_theme_queue();
    queue_title_.clear();
    queue_.clear();
    // The queue origin lasts exactly as long as the queue itself.
    has_queue_origin_ = false;
    queue_origin_view_ = TabViewMemory{};
    queue_origin_selection_ = SidebarSelection{};
    clear_autoplay_recommendations(); // Clear drops the autoplay section too
    restore_position_path_.clear();
    restore_position_sec_ = 0.0;
    if (!was_radio) {
        const bool had_pending = session_.active;
        cancel_pending_playback();
        status_error_.clear();
        if (had_pending || player_.info_fast().state != PlayerState::Stopped)
            stop_playback();
    }
    update_current_row();
    main_window_.on_queue_changed();
    save_session_now();
}

bool App::autoplay_row_is_liked(size_t index) const
{
    const Track* track = autoplay_track_at(index);
    return track && is_track_liked(*track);
}

int App::autoplay_index_for_path(const std::wstring& path) const
{
    if (path.empty())
        return -1;
    for (size_t i = 0; i < recommended_.size(); ++i) {
        if (recommended_[i].path == path)
            return static_cast<int>(i);
    }
    return -1;
}

int App::autoplay_current_index() const
{
    return autoplay_playing_ ? autoplay_index_for_path(autoplay_current_path_) : -1;
}

const Track* App::active_playback_track() const
{
    if (autoplay_playing_) {
        const int idx = autoplay_current_index();
        if (idx >= 0)
            return &recommended_[static_cast<size_t>(idx)];
        return nullptr;
    }
    return queue_.current();
}

void App::leave_autoplay_playback()
{
    autoplay_playing_ = false;
    autoplay_current_path_.clear();
}

void App::clear_autoplay_recommendations()
{
    recommended_.clear();
    autoplay_seed_title_.clear();
    autoplay_playing_ = false;
    autoplay_current_path_.clear();
    // Drop the in-flight fetch identity as well so a new queue/seed is not
    // blocked by (or receives results from) the previous track's fetch.
    autoplay_pending_for_.clear();
    autoplay_pending_title_.clear();
    autoplay_failed_for_.clear();
    autoplay_waiting_ = false;
    ++recommended_revision_;
}

void App::record_autoplay_played(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    const auto it = std::find(autoplay_played_.begin(), autoplay_played_.end(), video_id);
    if (it != autoplay_played_.end())
        autoplay_played_.erase(it);
    autoplay_played_.push_back(video_id);
    while (autoplay_played_.size() > 50)
        autoplay_played_.pop_front();
}

int App::promote_autoplay_row(int index, bool play_now)
{
    if (radio_active_ || index < 0 || static_cast<size_t>(index) >= recommended_.size())
        return -1;
    const Track track = recommended_[static_cast<size_t>(index)];
    const std::wstring path = track.path;
    recommended_.erase(recommended_.begin() + index);
    ++recommended_revision_;
    clear_playlist_order_backup();
    queue_.append(track);
    const int queue_row = static_cast<int>(queue_.size()) - 1;
    if (play_now) {
        leave_autoplay_playback();
        ++user_play_generation_;
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_current(queue_row);
        update_current_row();
        play_current();
    } else if (autoplay_current_path_ == path) {
        leave_autoplay_playback();
    }
    after_queue_changed();
    refresh_recommended_view();
    return queue_row;
}

void App::play_autoplay_row(int index)
{
    if (radio_active_ || index < 0 || static_cast<size_t>(index) >= recommended_.size())
        return;
    cancel_pending_sidebar_play();
    ++user_play_generation_;
    autoplay_playing_ = true;
    autoplay_current_path_ = recommended_[static_cast<size_t>(index)].path;
    update_current_row();
    play_current();
    if (static_cast<size_t>(index) + 1 >= recommended_.size() && settings_.autoplay_youtube &&
        !queue_origin_is_youtube_home())
        maybe_start_autoplay_prefetch(true, true);
    main_window_.on_queue_changed();
    main_window_.on_playback_changed();
    refresh_recommended_view();
    save_session_now();
}

void App::discard_autoplay_row(int index)
{
    if (index < 0 || static_cast<size_t>(index) >= recommended_.size())
        return;
    const std::wstring path = recommended_[static_cast<size_t>(index)].path;
    const std::wstring id = youtube_video_id_from_path(path);
    const bool was_current = autoplay_playing_ && path == autoplay_current_path_;
    if (!id.empty()) {
        const auto it = std::find(autoplay_discarded_.begin(), autoplay_discarded_.end(), id);
        if (it != autoplay_discarded_.end())
            autoplay_discarded_.erase(it);
        autoplay_discarded_.push_back(id);
        while (autoplay_discarded_.size() > 200)
            autoplay_discarded_.pop_front();
    }
    recommended_.erase(recommended_.begin() + index);
    ++recommended_revision_;
    if (was_current) {
        if (!recommended_.empty()) {
            const int next = std::min(index, static_cast<int>(recommended_.size()) - 1);
            play_autoplay_row(next);
        } else {
            leave_autoplay_playback();
            update_current_row();
            main_window_.on_playback_changed();
        }
    }
    main_window_.on_queue_changed();
    refresh_recommended_view();
}

void App::set_autoplay_enabled(bool on)
{
    settings_.autoplay_youtube = on;
    save_settings_now();
    if (!on)
        clear_autoplay_recommendations(); // OFF drops pending recommendations only
    main_window_.on_queue_changed();
    main_window_.invalidate_transport();
    refresh_recommended_view();
}

void App::set_autoplay_collapsed(bool collapsed)
{
    if (settings_.autoplay_collapsed == collapsed)
        return;
    settings_.autoplay_collapsed = collapsed;
    save_settings_now();
    main_window_.on_queue_changed();
}

void App::show_queue_sidebar()
{
    if (!settings_.playlist_sidebar && !settings_.player_mode) {
        settings_.playlist_sidebar = true;
        save_settings_now();
    }
    main_window_.on_queue_changed();
    if (queue_.has_current())
        main_window_.reveal_playlist_track(queue_.current_index());
}

void App::toggle_play_pause()
{
    const PlayerFastInfo info = player_.info_fast();
    if (info.state == PlayerState::Playing) {
        player_.pause();
        main_window_.on_playback_changed();
        if (!radio_active_)
            save_session_now();
        return;
    }
    if (info.state == PlayerState::Paused) {
        player_.resume();
        main_window_.on_playback_changed();
        if (!radio_active_)
            save_session_now();
        return;
    }
    if (radio_active_) {
        if (radio_group_queue_)
            play_radio_queue_current();
        else
            play_radio_station(radio_track_);
        return;
    }
    if (queue_.has_current()) {
        play_current();
        return;
    }
    if (!queue_.empty()) {
        queue_.set_shuffle(settings_.shuffle);
        queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
        queue_.set_current(0);
        play_current();
        main_window_.on_queue_changed();
        return;
    }
    // Nothing loaded yet: Play/Space starts the selected (or first listed)
    // track in the current view, like Spotify.
    main_window_.play_selected();
}

// Generates/replenishes YouTube autoplay recommendations (a list separate
// from the user's queue) while a YouTube track plays. Polled from on_timer;
// idempotent via autoplay_pending_for_. One fetch per seed track: a failed
// or empty fetch is not retried until the seed (playing track) changes.
bool App::main_autoplay_section_visible() const
{
    if (settings_.explorer_view || radio_active_)
        return false;
    // Trailing "Recommended for you" list belongs to saved collection views
    // (Liked Songs and saved playlists), not search/single-song/For you views.
    if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
        saved_playlist_index_ < static_cast<int>(saved_playlists_.size()))
        return true;
    if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
        youtube_playlist_index_ >= 0 &&
        youtube_playlist_index_ < static_cast<int>(youtube_playlists_.size()))
        return youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)].id !=
               kYouTubeHomePlaylistId;
    return false;
}

bool App::autoplay_row_is_current(size_t index) const
{
    const Track* track = autoplay_track_at(index);
    return track && !autoplay_current_path_.empty() && track->path == autoplay_current_path_;
}

void App::maybe_start_autoplay_prefetch(bool force, bool append)
{
    if (!settings_.autoplay_youtube || radio_active_ || !autoplay_pending_for_.empty())
        return;
    // For you is its own recommendation feed (and auto-extends at the tail);
    // never run the legacy per-track RD autoplay on top of it.
    if (queue_origin_is_youtube_home())
        return;
    if (append) {
        const int idx = autoplay_current_index();
        if (idx < 0 || !is_youtube_track_path(recommended_[static_cast<size_t>(idx)].path))
            return;
        const Track& seed = recommended_[static_cast<size_t>(idx)];
        const std::wstring id = youtube_video_id_from_path(seed.path);
        if (id.empty() || youtube_mix_url(id).empty() || id == autoplay_failed_for_)
            return;
        autoplay_failed_for_.clear();
        autoplay_pending_for_ = id;
        autoplay_pending_title_ = track_display_title(seed);
        launch_youtube_import(youtube_mix_url(id), L"RD" + id, -1, false, false, true, 40,
                              id, std::wstring(), true);
        main_window_.invalidate_transport();
        return;
    }
    // While playing the recommendation feed, only the explicit end-of-feed
    // extension (append) requests another mix; timer ticks never refetch.
    if (autoplay_playing_ && !force)
        return;
    const bool surface_visible = main_autoplay_section_visible();
    // Timer-driven generation only while actually playing/paused, or while a
    // collection view with a recommended section is open (so it fills even
    // before playback starts); natural queue end (force) is already stopped.
    if (!force && player_.info_fast().state == PlayerState::Stopped && !surface_visible)
        return;
    if (recommended_.size() > 5)
        return; // replenish threshold: top up only when few remain

    auto local_query_for = [](const Track& track) {
        std::wstring title =
            track.title.empty() ? path_display_name(track.path) : track.title;
        if (!track.artist.empty()) {
            const std::wstring sep = L" - ";
            const size_t pos = title.find(sep);
            if (pos != std::wstring::npos &&
                text_fold_equals(trim_ws(title.substr(0, pos)), track.artist))
                title = trim_ws(title.substr(pos + sep.size()));
            return trim_ws(track.artist + L" " + title);
        }
        return trim_ws(title);
    };
    auto local_path = [](const std::wstring& path) {
        const std::wstring lower = to_lower_ascii(path);
        return !path.empty() && lower.rfind(L"http://", 0) != 0 &&
               lower.rfind(L"https://", 0) != 0;
    };
    std::wstring video_id;
    std::wstring query;
    std::wstring key;
    std::wstring title;
    const Track* track = queue_.current();
    if (track && is_youtube_track_path(track->path)) {
        video_id = youtube_video_id_from_path(track->path);
        key = video_id;
        title = track_display_title(*track);
        // Resolve the canonical song version for the radio seed; the worker
        // falls back to the video's own RD mix if search fails.
        if (!track->artist.empty())
            query = local_query_for(*track);
    } else if (track && local_path(track->path)) {
        query = local_query_for(*track);
        if (!query.empty()) {
            key = L"local:" + text_fold_key(query);
            title = track_display_title(*track);
        }
    }
    if (key.empty() && surface_visible) {
        // Nothing current to seed from: use the open saved playlist itself.
        if (view_mode_ == ViewMode::YouTubePlaylist && !youtube_preview_ &&
            youtube_playlist_index_ >= 0 &&
            youtube_playlist_index_ < static_cast<int>(youtube_playlists_.size())) {
            const YouTubePlaylist& playlist =
                youtube_playlists_[static_cast<size_t>(youtube_playlist_index_)];
            if (!playlist.entries.empty()) {
                video_id = playlist.entries.back().id;
                key = video_id;
                title = playlist.entries.back().title;
            }
        } else if (view_mode_ == ViewMode::SavedPlaylist && saved_playlist_index_ >= 0 &&
                   saved_playlist_index_ < static_cast<int>(saved_playlists_.size())) {
            const SavedPlaylist& playlist =
                saved_playlists_[static_cast<size_t>(saved_playlist_index_)];
            for (auto it = playlist.tracks.rbegin(); it != playlist.tracks.rend(); ++it) {
                if (is_youtube_track_path(it->path)) {
                    video_id = youtube_video_id_from_path(it->path);
                    key = video_id;
                    title = track_display_title(*it);
                } else if (local_path(it->path)) {
                    query = local_query_for(*it);
                    if (!query.empty()) {
                        key = L"local:" + text_fold_key(query);
                        title = track_display_title(*it);
                    }
                }
                if (!key.empty())
                    break;
            }
        }
    }
    if (key.empty())
        return;
    if (!video_id.empty() && youtube_mix_url(video_id).empty())
        return;
    if (key == autoplay_failed_for_)
        return;
    if (!autoplay_failed_for_.empty())
        autoplay_failed_for_.clear();
    autoplay_pending_for_ = key;
    autoplay_pending_title_ = title;
    // One seed, one RD mix: coherent with the current song's artist/genre.
    // 40 entries empirically cover a full 20-track batch after the diversity
    // filter without pulling unrelated deep-tail entries. Local seeds are
    // resolved to a YouTube video in the worker first.
    if (!video_id.empty()) {
        launch_youtube_import(youtube_mix_url(video_id), L"RD" + video_id, -1, false, false,
                              true, 40, key, query);
    } else {
        launch_youtube_import(std::wstring(), std::wstring(), -1, false, false, true, 40, key,
                              query);
    }
    main_window_.invalidate_transport();
}

// Advances the queue (natural track end or manual Next) and plays the new
// current track, or stops cleanly at the end of the queue.
void App::advance_and_play(bool natural_end)
{
    const NextDecision next = decide_next_playback(natural_end);
    if (next.kind == NextDecision::QueueTrack) {
        if (natural_end && queue_.repeat() == RepeatMode::One) {
            play_current();
            return;
        }
        if (queue_.advance(natural_end)) {
            play_current();
            return;
        }
    }
    if (next.kind == NextDecision::AutoplayTrack) {
        const int idx = next.track ? autoplay_index_for_path(next.track->path) : -1;
        if (idx >= 0)
            play_autoplay_row(idx);
        return;
    }
    if (next.kind == NextDecision::Recommendation) {
        const int idx = next.track ? autoplay_index_for_path(next.track->path) : -1;
        if (idx >= 0)
            play_autoplay_row(idx);
        else if (!recommended_.empty())
            play_autoplay_row(0);
        return;
    }
    if (next.kind == NextDecision::LoadingRecommendations) {
        const bool append = autoplay_playing_;
        maybe_start_autoplay_prefetch(true, append);
        if (!autoplay_pending_for_.empty()) {
            cancel_pending_playback();
            player_.stop();
            player_.set_next_file(std::wstring());
            was_active_ = false;
            autoplay_waiting_ = true;
            autoplay_generation_ = user_play_generation_;
            status_error_.clear();
            status_note_.clear(); // up_next shows "Finding recommendations..."
            update_current_row();
            main_window_.on_playback_changed();
            save_session_now();
            return;
        }
    }
    cancel_pending_playback();
    player_.stop();
    player_.set_next_file(std::wstring());
    status_error_.clear();
    status_note_.clear();
    was_active_ = false;
    main_window_.on_playback_changed();
    save_session_now();
}

bool App::start_pending_theme_queue()
{
    if (pending_theme_queue_.empty())
        return false;
    // The pending themes keep the origin captured at first enqueue.
    if (pending_origin_view_.kind != TabViewKind::None) {
        queue_origin_view_ = pending_origin_view_;
        queue_origin_selection_ = derive_origin_selection(queue_origin_view_);
        has_queue_origin_ = true;
    } else {
        capture_queue_origin();
    }
    radio_active_ = false;
    radio_group_queue_ = false;
    queue_title_.clear();
    clear_playlist_order_backup();
    queue_.set_shuffle(settings_.shuffle);
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    queue_.set_items(std::move(pending_theme_queue_), 0);
    clear_pending_theme_queue();
    update_current_row();
    play_current();
    main_window_.on_queue_changed();
    main_window_.on_playback_changed();
    main_window_.reveal_playlist_track(0);
    save_session_now();
    return true;
}

void App::next_track()
{
    cancel_pending_sidebar_play();
    ++user_play_generation_;
    // Themes enqueued during radio take over on Next: the
    // pending queue starts instead of walking/stopping the station.
    if (radio_active_ && start_pending_theme_queue())
        return;
    if (radio_active_ && radio_group_queue_) {
        if (queue_.advance(false)) {
            play_radio_queue_current();
            main_window_.on_queue_changed();
            save_session_now();
        } else {
            // End of the station list: stop, keep the queue displayed.
            cancel_pending_playback();
            player_.stop();
            player_.set_next_file(std::wstring());
            radio_active_ = false;
            radio_group_queue_ = false;
            status_error_.clear();
            status_note_.clear();
            update_current_row();
            main_window_.on_queue_changed();
            main_window_.on_playback_changed();
            save_session_now();
        }
        return;
    }
    if (radio_active_) {
        cancel_pending_playback();
        player_.stop();
        player_.set_next_file(std::wstring());
        radio_active_ = false;
        radio_group_queue_ = false;
        queue_.clear();
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        status_error_.clear();
        status_note_.clear();
        update_current_row();
        main_window_.on_queue_changed();
        main_window_.on_playback_changed();
        save_session_now();
        return;
    }
    if (autoplay_playing_) {
        advance_and_play(false);
        return;
    }
    advance_and_play(false);
}

void App::prev_track()
{
    cancel_pending_sidebar_play();
    ++user_play_generation_;
    // Prev never starts the pending theme queue: it keeps walking
    // stations (only Next takes over the pending themes).
    if (radio_active_ && radio_group_queue_) {
        // Previous station in the group (restart the current one at the
        // start of the list).
        queue_.previous();
        play_radio_queue_current();
        main_window_.on_queue_changed();
        save_session_now();
        return;
    }
    if (radio_active_) {
        cancel_pending_playback();
        player_.stop();
        player_.set_next_file(std::wstring());
        radio_active_ = false;
        radio_group_queue_ = false;
        queue_.clear();
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        status_error_.clear();
        status_note_.clear();
        update_current_row();
        main_window_.on_queue_changed();
        main_window_.on_playback_changed();
        save_session_now();
        return;
    }
    if (autoplay_playing_) {
        const int idx = autoplay_current_index();
        if (idx >= 0)
            play_autoplay_row(idx > 0 ? idx - 1 : idx);
        return;
    }
    // Prev walks the real playback history (source-independent): the last
    // track actually played, even across local/YouTube/For you/search/radio.
    if (play_history_.size() >= 2) {
        const PlaybackHistoryEntry previous =
            play_history_[play_history_.size() - 2];
        play_history_.pop_back(); // current becomes the previous entry
        persist_play_history();
        suppress_play_history_ = true;
        bool played = false;
        if (previous.radio) {
            play_radio_station(previous.track);
            played = true;
        } else if (!radio_active_) {
            // Keep the current queue/context when that track is still in it.
            int found = -1;
            for (size_t i = 0; i < queue_.size(); ++i) {
                const Track* item = queue_.track_at(i);
                if (item && item->path == previous.track.path) {
                    found = static_cast<int>(i);
                    break;
                }
            }
            if (found >= 0) {
                queue_.set_shuffle(settings_.shuffle);
                queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
                queue_.set_current(found);
                update_current_row();
                play_current();
                main_window_.on_queue_changed();
                main_window_.reveal_playlist_track(found);
                played = true;
            }
        }
        if (!played) {
            play_tracks(std::vector<Track>{ previous.track }, 0);
            played = true;
        }
        suppress_play_history_ = false;
        save_session_now();
        return;
    }
    // No previous entry yet (fresh session): fall back to the queue order.
    if (queue_.previous())
        play_current();
}

void App::stop_playback()
{
    cancel_pending_sidebar_play();
    const bool was_radio = radio_active_;
    const bool was_group_queue = radio_group_queue_;
    radio_active_ = false;
    radio_group_queue_ = false;
    clear_pending_theme_queue(); // explicit Stop discards the pending themes
    youtube_cancel_download();
    youtube_cancel_resolve();
    cancel_pending_playback();
    player_.stop();
    player_.set_next_file(std::wstring());
    status_error_.clear();
    status_note_.clear();
    last_player_error_.clear();
    was_active_ = false;
    if (was_radio && !was_group_queue) {
        queue_.clear();
        has_queue_origin_ = false;
        queue_origin_view_ = TabViewMemory{};
        queue_origin_selection_ = SidebarSelection{};
        main_window_.on_queue_changed();
    }
    update_current_row();
    main_window_.on_playback_changed();
    save_session_now();
}

void App::seek_to(double seconds)
{
    if (radio_active_)
        return;
    if (player_.info_fast().state == PlayerState::Stopped)
        return;
    // The decoder owns seeking: local files seek in place, YouTube streams
    // kill + relaunch ffmpeg at the target (bounded, cancellable). This
    // call only posts the request; it never waits on the worker.
    // Dragging the seek bar calls this many times per second: never rewrite the
    // session file here; MainWindow flushes it once on mouse up.
    // Cue segments seek inside their physical file (UI seconds are
    // segment-relative; the player thinks in absolute file position).
    double target = seconds > 0.0 ? seconds : 0.0;
    const Track* current = active_playback_track();
    if (current != nullptr && current->cue_start_sec >= 0.0)
        target += current->cue_start_sec;
    player_.seek(target);
    main_window_.invalidate_transport();
}

void App::persist_session()
{
    save_session_now();
}

void App::set_volume(int volume, bool save)
{
    volume = std::clamp(volume, 0, 100);
    // DEV sandbox: volume is hard-capped at 1 no matter which surface
    // (slider, wheel, mute restore, keyboard) asks for more.
    if (lm_dev_mode())
        volume = std::min(volume, 1);
    settings_.volume = volume;
    if (volume > 0)
        volume_before_mute_ = volume;
    player_.set_volume(volume_gain_from_percent(volume, settings_.log_volume));
    if (save)
        save_settings_now();
    main_window_.invalidate_transport();
}

void App::adjust_volume_by_wheel_delta(int wheel_delta)
{
    const int old = settings_.volume;
    const int next = volume_after_wheel_delta(old, wheel_delta);
    if (next == old)
        return;
    set_volume(next, true);
    main_window_.show_volume_indicator();
}

void App::toggle_mute()
{
    if (settings_.volume > 0) {
        volume_before_mute_ = settings_.volume;
        set_volume(0, true);
    } else {
        set_volume(volume_before_mute_ > 0 ? volume_before_mute_ : kVolumeDefault, true);
    }
}

void App::toggle_log_volume()
{
    settings_.log_volume = !settings_.log_volume;
    save_settings_now();
    apply_audio_settings();
}

void App::toggle_replaygain()
{
    settings_.replaygain_enabled = !settings_.replaygain_enabled;
    save_settings_now();
    apply_audio_settings();
}

void App::toggle_shuffle()
{
    settings_.shuffle = !settings_.shuffle;
    queue_.set_shuffle(settings_.shuffle);
    preload_next();
    save_settings_now();
    main_window_.invalidate_transport();
}

void App::cycle_repeat()
{
    settings_.repeat_mode = (settings_.repeat_mode + 1) % 3;
    queue_.set_repeat(static_cast<RepeatMode>(settings_.repeat_mode));
    preload_next();
    save_settings_now();
    main_window_.invalidate_transport();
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

void App::start_youtube_download(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    if (!find_cached_youtube_file(video_id).empty())
        return;
    if (youtube_downloads_.find(video_id) != youtube_downloads_.end())
        return;
    auto state = std::make_shared<YouTubeDownloadState>();
    state->id = video_id;
    youtube_downloads_.emplace(video_id, state);
    std::thread([state]() {
        std::wstring file;
        std::wstring error;
        const bool ok = download_youtube_audio(state->id, file, error);
        double gain_db = 0.0;
        bool has_gain = false;
        if (ok && !file.empty()) {
            // Pre-analyse so ReplayGain is already applied on the first sample.
            const double analysed = analyse_track_gain_db(file);
            if (!std::isnan(analysed)) {
                gain_db = analysed;
                has_gain = true;
            }
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->ok = ok;
        state->has_gain = has_gain;
        state->gain_db = gain_db;
        state->file_path = std::move(file);
        state->error = std::move(error);
        state->done = true;
    }).detach();
}

void App::start_youtube_stream(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    if (!find_cached_youtube_file(video_id).empty())
        return;
    if (prefetch_resolve_pending_id_ == video_id)
        prefetch_resolve_pending_id_.clear();
    // Consume a fresh prefetched resolve (from the N+1 prefetch) so the
    // track opens without waiting for another resolve.
    if (prefetched_stream_.id == video_id && !prefetched_stream_.info.url.empty()) {
        const uint64_t age_ms = GetTickCount64() - prefetched_stream_.resolved_at_ms;
        if (age_ms < 4u * 60u * 1000u) {
            auto done_state = std::make_shared<YouTubeStreamState>();
            done_state->id = video_id;
            done_state->ok = true;
            done_state->info = prefetched_stream_.info;
            done_state->done = true;
            prefetched_stream_ = PrefetchedStreamInfo{};
            youtube_streams_[video_id] = done_state;
            return;
        }
        prefetched_stream_ = PrefetchedStreamInfo{};
    }
    if (auto it = youtube_streams_.find(video_id); it != youtube_streams_.end()) {
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(it->second->mutex);
            done = it->second->done;
        }
        if (!done)
            return; // resolve still running for this id
        // A finished (e.g. cancelled by a newer track's resolve) entry must
        // not block a fresh resolve when the user comes back to this track
        // (A -> B -> A): drop it and resolve again below.
        youtube_streams_.erase(it);
    }
    auto state = std::make_shared<YouTubeStreamState>();
    state->id = video_id;
    youtube_streams_.emplace(video_id, state);
    std::thread([state]() {
        YoutubeStreamInfo info;
        std::wstring error;
        const bool ok = resolve_youtube_stream_info(state->id, info, error);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->ok = ok;
        state->info = std::move(info);
        state->error = std::move(error);
        state->done = true;
    }).detach();
}

void App::drain_youtube_streams()
{
    struct FinishedStream {
        std::wstring id;
        bool ok = false;
        YoutubeStreamInfo info;
    };
    std::vector<FinishedStream> finished;
    for (auto it = youtube_streams_.begin(); it != youtube_streams_.end();) {
        const std::shared_ptr<YouTubeStreamState> state = it->second;
        FinishedStream done;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            done.id = state->id;
            done.ok = state->ok;
            done.info = std::move(state->info);
        }
        it = youtube_streams_.erase(it);
        finished.push_back(std::move(done));
    }
    for (const FinishedStream& done : finished) {
        if (done.ok && !done.info.url.empty() && done.id == prefetch_resolve_pending_id_)
            prefetched_stream_ = PrefetchedStreamInfo{ done.id, done.info, GetTickCount64() };
        const Track* current = active_playback_track();
        const bool waiting = session_.active && session_.is_youtube &&
                             session_.video_id == done.id && current &&
                             current->path == session_.expect_path;
        if (!done.ok || done.info.url.empty()) {
            // Stream unavailable: fall back to the cache download (started
            // only now, so no concurrent extractions compete).
            if (waiting)
                start_youtube_download(done.id);
            continue;
        }
        if (!waiting)
            continue;
        session_.is_youtube = false;
        session_.is_stream = true;
        session_.expect_path = done.info.url;
        // Mid-stream-error resume: seek the fresh stream to the position
        // where the old one died (restore-seek runs on open completion).
        // session_.restart_count intentionally survives so resumes stay
        // bounded; fresh plays (resume sec 0) reset it below.
        session_.restore_path = session_.resume_sec > 0.0 ? done.info.url : std::wstring();
        session_.restore_sec = session_.resume_sec;
        const bool resumed = session_.resume_sec > 0.0;
        session_.resume_sec = 0.0;
        session_.stream_url = done.info.url;
        session_.stream_ua = done.info.user_agent;
        session_.stream_duration = done.info.duration_sec;
        session_.stream_source_address = done.info.source_address;
        session_.stream_proxy_url = done.info.proxy_url;
        session_.video_id = done.id;
        session_.download_retries = 0;
        if (!resumed)
            session_.restart_count = 0;
        status_error_.clear();
        status_note_.clear();
        apply_audio_settings();
        player_.play_file_async(
            done.info.url,
            DecoderOpenInfo{ done.info.user_agent, done.info.duration_sec,
                             done.info.source_address, done.info.proxy_url });
        update_current_row();
        main_window_.on_playback_changed();
    }
}

// yt-dlp/YouTube wording for permanently dead ids (vs transient errors).
static bool youtube_dead_error(const std::wstring& error)
{
    return error.find(L"unavailable") != std::wstring::npos ||
           error.find(L"not available") != std::wstring::npos ||
           error.find(L"Private video") != std::wstring::npos ||
           error.find(L"Deleted video") != std::wstring::npos;
}

void App::drain_youtube_downloads()
{
    struct FinishedDownload {
        std::wstring id;
        bool ok = false;
        bool has_gain = false;
        double gain_db = 0.0;
        std::wstring file;
        std::wstring error;
    };
    std::vector<FinishedDownload> finished;
    for (auto it = youtube_downloads_.begin(); it != youtube_downloads_.end();) {
        const std::shared_ptr<YouTubeDownloadState> state = it->second;
        FinishedDownload done;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            done.id = state->id;
            done.ok = state->ok;
            done.has_gain = state->has_gain;
            done.gain_db = state->gain_db;
            done.file = std::move(state->file_path);
            done.error = std::move(state->error);
        }
        it = youtube_downloads_.erase(it);
        finished.push_back(std::move(done));
    }
    for (const FinishedDownload& done : finished) {
        // Cache the pre-analysed gain even when playback already started from
        // the stream (the download then only serves as a fallback/next play).
        if (done.ok && done.has_gain)
            rg_analysis_cache_[youtube_track_path(done.id)] = done.gain_db;
        // A failed background download while streaming gets a few retries
        // (transient throttle or the search-priority kill must not lose the
        // cache fallback; yt-dlp resumes from the .part file).
        if (!done.ok && !session_.is_youtube && done.id == session_.video_id &&
            session_.download_retries < 4) {
            ++session_.download_retries;
            start_youtube_download(done.id);
            continue;
        }
        const Track* current = active_playback_track();
        const bool waiting = session_.active && session_.is_youtube &&
                             session_.video_id == done.id && current &&
                             current->path == session_.expect_path;
        if (!waiting) {
            if (session_.active && session_.is_youtube && session_.video_id == done.id) {
                session_.active = false;
                session_.is_youtube = false;
                session_.video_id.clear();
                session_.expect_path.clear();
                status_note_.clear();
                update_current_row();
                main_window_.on_playback_changed();
            }
            continue;
        }
        if (done.ok && !done.file.empty()) {
            if (done.has_gain)
                rg_analysis_cache_[youtube_track_path(done.id)] = done.gain_db;
            session_.is_youtube = false;
            session_.video_id.clear();
            session_.expect_path = done.file;
            // Keep a mid-stream resume position when falling back to cache.
            session_.restore_path = session_.resume_sec > 0.0 ? done.file : std::wstring();
            session_.restore_sec = session_.resume_sec;
            session_.resume_sec = 0.0;
            status_error_.clear();
            status_note_.clear();
            apply_audio_settings();
            player_.play_file_async(done.file);
        } else {
            session_.active = false;
            session_.is_youtube = false;
            session_.video_id.clear();
            session_.expect_path.clear();
            status_note_.clear();
            player_.stop();
            player_.set_next_file(std::wstring());
            last_player_error_ = done.error;
            last_player_error_seq_ = player_.info_fast().error_seq;
            if (youtube_dead_error(done.error))
                dead_youtube_ids_.insert(done.id);
            skip_after_error(done.error.empty() ? L"Unable to play this YouTube track."
                                                : done.error);
            continue;
        }
        update_current_row();
        main_window_.on_playback_changed();
    }
}

void App::drain_youtube_imports()
{
    for (auto it = youtube_imports_.begin(); it != youtube_imports_.end();) {
        const std::shared_ptr<YouTubePendingImport> state = *it;
        bool ok = false;
        bool save = true;
        bool open_after = true;
        bool autoplay = false;
        bool autoplay_append = false;
        int autoplay_after_index = -1;
        std::wstring autoplay_for;
        std::wstring autoplay_key;
        int autoplay_seed_year = 0;
        std::wstring autoplay_seed_title;
        std::wstring import_url;
        int replace_index = -1;
        YouTubePlaylist playlist;
        std::wstring error;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            if (!state->done) {
                ++it;
                continue;
            }
            ok = state->ok;
            save = state->save;
            open_after = state->open_after;
            autoplay = state->autoplay;
            autoplay_append = state->autoplay_append;
            autoplay_after_index = state->autoplay_after_index;
            autoplay_for = state->autoplay_for;
            autoplay_key = state->autoplay_key;
            autoplay_seed_year = state->autoplay_seed_year;
            autoplay_seed_title = state->autoplay_seed_title;
            import_url = state->url;
            replace_index = state->replace_index;
            playlist = std::move(state->playlist);
            error = std::move(state->error);
        }
        it = youtube_imports_.erase(it);
        if (autoplay) {
            const bool waiting = autoplay_waiting_;
            const uint64_t generation = autoplay_generation_;
            autoplay_waiting_ = false;
            const bool current_key = autoplay_pending_for_ == autoplay_key;
            if (current_key) {
                autoplay_pending_for_.clear();
                autoplay_pending_title_.clear();
            }
            // Results belonging to a superseded seed/queue (or autoplay off)
            // are dropped instead of blocking or overwriting the new fetch.
            if (!autoplay_key.empty() && !current_key) {
                status_note_.clear();
                main_window_.invalidate_transport();
                continue;
            }
            status_note_.clear();
            main_window_.invalidate_transport();
            const bool generation_ok = !waiting || generation == user_play_generation_;
            // Stale continuations (user moved on, autoplay off, radio) are
            // dropped instead of hijacking the current queue.
            const bool context_ok =
                generation_ok && settings_.autoplay_youtube && !radio_active_;
            auto stop_clean = [this]() {
                cancel_pending_playback();
                player_.stop();
                player_.set_next_file(std::wstring());
                was_active_ = false;
                update_current_row();
                main_window_.on_playback_changed();
                save_session_now();
            };
            if (!ok || playlist.entries.empty()) {
                autoplay_failed_for_ = autoplay_key;
                if (waiting && generation_ok)
                    stop_clean();
                continue;
            }
            if (!context_ok) {
                if (waiting && !generation_ok)
                    autoplay_failed_for_ = autoplay_key;
                continue;
            }
            std::unordered_set<std::wstring> excluded;
            std::unordered_set<std::wstring> excluded_songs;
            if (!autoplay_for.empty())
                excluded.insert(autoplay_for);
            auto exclude_track = [&](const Track& item) {
                if (is_youtube_track_path(item.path))
                    excluded.insert(youtube_video_id_from_path(item.path));
                const std::wstring title =
                    item.title.empty() ? path_display_name(item.path) : item.title;
                const std::wstring key = youtube_song_key(item.artist, title);
                if (!key.empty())
                    excluded_songs.insert(key);
            };
            for (const Track& queued : queue_.materialize())
                exclude_track(queued);
            for (const Track& pending : recommended_)
                exclude_track(pending);
            for (const std::wstring& played : autoplay_played_)
                excluded.insert(played);
            for (const std::wstring& dropped : autoplay_discarded_)
                excluded.insert(dropped);
            const size_t limit = autoplay_append ? 20 : 20;
            const int balance_pct =
                settings_.recommend_custom_balance ? settings_.recommend_subgenre_pct : -1;
            const std::vector<YouTubeEntry> additions =
                autoplay_continuation_entries(playlist.entries, excluded, limit, 4,
                                              excluded_songs, autoplay_seed_year, balance_pct);
            if (additions.empty())
                autoplay_failed_for_ = autoplay_key;
            const size_t room = autoplay_append
                                    ? additions.size()
                                    : (recommended_.size() < 20 ? 20 - recommended_.size() : 0);
            size_t added = 0;
            for (const YouTubeEntry& entry : additions) {
                if (added >= room)
                    break;
                recommended_.push_back(youtube_entry_to_track(entry, playlist.title));
                ++added;
            }
            if (added > 0) {
                if (!autoplay_append || autoplay_seed_title_.empty())
                    autoplay_seed_title_ = autoplay_seed_title;
                ++recommended_revision_;
                main_window_.on_queue_changed();
            }
            if (waiting && player_.info_fast().state != PlayerState::Playing) {
                if (autoplay_playing_) {
                    int cur_idx = autoplay_current_index();
                    if (cur_idx < 0 && autoplay_after_index >= 0)
                        cur_idx = autoplay_after_index;
                    const int next_idx =
                        added > 0 ? cur_idx + 1 : static_cast<int>(recommended_.size());
                    if (next_idx >= 0 && next_idx < static_cast<int>(recommended_.size()))
                        play_autoplay_row(next_idx);
                    else
                        stop_clean();
                } else if (!recommended_.empty()) {
                    play_autoplay_row(0);
                } else {
                    stop_clean();
                }
            }
            continue;
        }
        bool pending_play_for_import = false;
        bool pending_queue_for_import = false;
        const bool preview_import = !save && !autoplay;
        if (preview_import) {
            const bool any_pending = youtube_pending_play_ || youtube_pending_queue_;
            const bool url_play = youtube_pending_play_ &&
                                  import_url == youtube_pending_play_url_;
            const bool url_queue = youtube_pending_queue_ &&
                                   import_url == youtube_pending_queue_url_;
            const bool generation_ok = user_play_generation_ == youtube_pending_generation_;
            if ((url_play || url_queue) && !generation_ok) {
                if (url_play) {
                    youtube_pending_play_ = false;
                    youtube_pending_play_url_.clear();
                }
                if (url_queue) {
                    youtube_pending_queue_ = false;
                    youtube_pending_queue_url_.clear();
                }
            }
            pending_play_for_import = url_play && generation_ok;
            pending_queue_for_import = url_queue && generation_ok;
            if (any_pending && !pending_play_for_import && !pending_queue_for_import) {
                // Superseded by a newer pending row/import or explicit playback:
                // drop the stale preview without opening or touching the queue.
                status_note_.clear();
                continue;
            }
        }
        if (!ok || playlist.entries.empty()) {
            if (preview_import) {
                if (pending_play_for_import) {
                    youtube_pending_play_ = false;
                    youtube_pending_play_url_.clear();
                }
                if (pending_queue_for_import) {
                    youtube_pending_queue_ = false;
                    youtube_pending_queue_url_.clear();
                }
            } else {
                youtube_pending_play_ = false;
                youtube_pending_queue_ = false;
                youtube_pending_play_url_.clear();
                youtube_pending_queue_url_.clear();
            }
            status_note_.clear();
            status_error_ =
                !error.empty() ? error : L"YouTube: no playable tracks found.";
            if (replace_index >= 0) {
                youtube_playlist_error_index_ = replace_index;
                youtube_playlist_error_ = status_error_;
                if (view_mode_ == ViewMode::YouTubePlaylist &&
                    youtube_playlist_index_ == replace_index)
                    main_window_.invalidate_all();
            }
            main_window_.on_playback_changed();
            continue;
        }
        if (!save) {
            status_note_.clear();
            status_error_.clear();
            if (pending_queue_for_import) {
                // Add to Queue from search results: queue the imported
                // tracks without opening (or saving) the preview.
                youtube_pending_queue_ = false;
                youtube_pending_queue_url_.clear();
                std::vector<Track> tracks;
                tracks.reserve(playlist.entries.size());
                for (const YouTubeEntry& entry : playlist.entries)
                    tracks.push_back(youtube_entry_to_track(entry, playlist.title));
                add_to_queue_tracks(tracks);
                continue;
            }
            if (pending_play_for_import) {
                youtube_pending_play_ = false;
                youtube_pending_play_url_.clear();
            }
            youtube_preview_playlist_ = std::move(playlist);
            youtube_preview_ = true;
            open_youtube_preview_view();
            main_window_.on_playback_changed();
            if (pending_play_for_import) {
                if (!visible_.empty())
                    play_visible_rows({ 0 }, 0);
            }
            continue;
        }
        if (replace_index >= 0) {
            int target = -1;
            if (replace_index < static_cast<int>(youtube_playlists_.size()) &&
                youtube_playlists_[static_cast<size_t>(replace_index)].id == playlist.id) {
                target = replace_index;
            } else {
                for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                    if (youtube_playlists_[i].id == playlist.id) {
                        target = static_cast<int>(i);
                        break;
                    }
                }
            }
            if (target < 0) {
                // The playlist was removed while its refresh was in flight.
                continue;
            }
            replace_index = target;
            youtube_playlists_[static_cast<size_t>(replace_index)] = std::move(playlist);
            if (youtube_playlist_error_index_ == replace_index) {
                youtube_playlist_error_index_ = -1;
                youtube_playlist_error_.clear();
            }
        } else {
            replace_index = -1;
            bool exists = false;
            for (const YouTubePlaylist& existing : youtube_playlists_) {
                if (existing.id == playlist.id) {
                    exists = true;
                    break;
                }
            }
            if (exists) {
                status_note_.clear();
                continue;
            }
            youtube_playlists_.push_back(std::move(playlist));
        }
        save_youtube_playlists(youtube_playlists_);
        const int open_index = replace_index >= 0 ? replace_index
                                                  : static_cast<int>(youtube_playlists_.size()) - 1;
        status_note_.clear();
        status_error_.clear();
        main_window_.on_saved_playlists_changed();
        if (view_mode_ == ViewMode::YouTubePlaylist && youtube_playlist_index_ == open_index) {
            ensure_youtube_library(open_index);
            recompute_view();
            main_window_.on_view_changed(false, true);
        } else if (replace_index < 0 && open_index >= 0 && open_after) {
            open_youtube_playlist(open_index);
        }
        main_window_.on_playback_changed();
    }
}

void App::drain_one_youtube_search(std::shared_ptr<YouTubePendingSearch>& slot)
{
    if (!slot)
        return;
    const std::shared_ptr<YouTubePendingSearch> state = slot;
    bool ok = false;
    YouTubeSearchKind kind = YouTubeSearchKind::Songs;
    std::wstring query;
    std::vector<Track> results;
    std::wstring error;
    std::wstring continuation;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        kind = state->kind;
        query = state->query;
        continuation = state->continuation;
        results = std::move(state->results);
        error = std::move(state->error);
    }
    slot.reset();
    youtube_continuation_[static_cast<int>(kind)] = continuation;
    lm_log(L"search", L"done kind=" +
                          std::wstring(kind == YouTubeSearchKind::Songs ? L"Songs" : L"Playlists") +
                          L" q=" + query + (ok ? L" ok n=" : L" FAIL err=") +
                          (ok ? std::to_wstring(results.size()) : error));
    const bool active_kind = kind == youtube_search_kind_ && query == youtube_query_ &&
                             view_mode_ == ViewMode::YouTubeSearch;
    if (!active_kind) {
        // The user moved to another row/search while this was in flight:
        // discard the stale response completely (no cache, history or play).
        if (!current_youtube_search_pending())
            status_note_.clear();
        return;
    }
    std::vector<Track>& cache =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_
                                         : youtube_playlist_search_cache_;
    std::wstring& cache_query =
        kind == YouTubeSearchKind::Songs ? youtube_song_search_cache_query_
                                         : youtube_playlist_search_cache_query_;
    status_note_.clear();
    if (!ok || results.empty()) {
        cache.clear();
        cache_query.clear();
        youtube_search_tracks_.clear();
        youtube_search_title_.clear();
        if (!ok) {
            const std::wstring message =
                error.empty() ? (kind == YouTubeSearchKind::Songs
                                     ? L"YouTube: unable to search songs."
                                     : L"YouTube: unable to search playlists.")
                              : error;
            youtube_search_error_ = message;
            status_error_ = message;
        } else {
            youtube_search_error_.clear();
            status_error_.clear();
        }
        recompute_view();
        main_window_.on_view_changed(false, false);
        main_window_.on_playback_changed();
        return;
    }
    // Completed searches enter their kind's history (songs/playlists are
    // independent lists); the sidebar last-searches section and tab-switch
    // restore read from here.
    push_last_search(kind == YouTubeSearchKind::Songs
                         ? settings_.youtube_last_song_searches
                         : settings_.youtube_last_playlist_searches,
                     query, static_cast<long long>(std::time(nullptr)));
    save_settings_now();
    store_search_cache(kind == YouTubeSearchKind::Songs ? youtube_song_result_cache_
                                                        : youtube_playlist_result_cache_,
                       query, results);
    cache = results;
    cache_query = query;
    status_error_.clear();
    youtube_search_error_.clear();
    youtube_search_tracks_ = std::move(results);
    youtube_search_title_ = query;
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_playback_changed();
}

void App::launch_youtube_page(YouTubeSearchKind kind)
{
    if (youtube_page_state_)
        return;
    const int ki = static_cast<int>(kind);
    if (!youtube_has_more_[ki])
        return;
    const std::vector<Track>& cache = kind == YouTubeSearchKind::Songs
                                          ? youtube_song_search_cache_
                                          : youtube_playlist_search_cache_;
    const std::wstring& cache_query = kind == YouTubeSearchKind::Songs
                                          ? youtube_song_search_cache_query_
                                          : youtube_playlist_search_cache_query_;
    if (cache_query != youtube_query_ || cache.empty())
        return;
    const int end_index = static_cast<int>(cache.size()) + 25;
    if (end_index > 1000) {
        youtube_has_more_[ki] = false;
        return;
    }
    auto state = std::make_shared<YouTubePendingSearch>();
    state->kind = kind;
    state->query = youtube_query_;
    state->end_index = end_index;
    state->had_token = !youtube_continuation_[ki].empty();
    youtube_page_state_ = state;
    const std::wstring query = youtube_query_;
    lm_log(L"search", L"page start kind=" +
                          std::wstring(kind == YouTubeSearchKind::Songs ? L"Songs" : L"Playlists") +
                          L" end=" + std::to_wstring(end_index));
    std::wstring token = youtube_continuation_[ki];
    std::thread([state, query, kind, end_index, token]() mutable {
        std::vector<Track> tracks;
        std::wstring error;
        bool ok = false;
        if (kind == YouTubeSearchKind::Songs) {
            std::vector<YouTubeEntry> hits;
            ok = search_youtube_songs(query, hits, error, end_index, &token);
            tracks.reserve(hits.size());
            for (const YouTubeEntry& hit : hits)
                tracks.push_back(youtube_entry_to_track(hit, std::wstring()));
        } else {
            std::vector<YouTubeSearchResult> hits;
            ok = search_youtube_playlists(query, hits, error, end_index, &token);
            tracks.reserve(hits.size());
            for (const YouTubeSearchResult& hit : hits) {
                Track track;
                track.path = hit.url;
                track.title = hit.title;
                track.artist = hit.channel;
                tracks.push_back(std::move(track));
            }
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->results = std::move(tracks);
        state->error = std::move(error);
        state->continuation = std::move(token);
        state->ok = ok;
        state->done = true;
    }).detach();
}

void App::drain_youtube_page()
{
    if (!youtube_page_state_)
        return;
    const std::shared_ptr<YouTubePendingSearch> state = youtube_page_state_;
    bool ok = false;
    YouTubeSearchKind kind = YouTubeSearchKind::Songs;
    std::wstring query;
    std::wstring error;
    std::wstring continuation;
    std::vector<Track> results;
    bool had_token = false;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        kind = state->kind;
        query = state->query;
        error = std::move(state->error);
        continuation = state->continuation;
        results = std::move(state->results);
        had_token = state->had_token;
    }
    youtube_page_state_.reset();
    youtube_continuation_[static_cast<int>(kind)] = continuation;
    const int ki = static_cast<int>(kind);
    lm_log(L"search", L"page done kind=" +
                          std::wstring(kind == YouTubeSearchKind::Songs ? L"Songs" : L"Playlists") +
                          (ok ? L" ok n=" : L" FAIL err=") +
                          (ok ? std::to_wstring(results.size()) : error));
    if (!ok) {
        youtube_has_more_[ki] = false;
        return;
    }
    std::vector<Track>& cache = kind == YouTubeSearchKind::Songs
                                    ? youtube_song_search_cache_
                                    : youtube_playlist_search_cache_;
    std::wstring& cache_query = kind == YouTubeSearchKind::Songs
                                    ? youtube_song_search_cache_query_
                                    : youtube_playlist_search_cache_query_;
    if (cache_query != query)
        return; // superseded by a newer search
    std::unordered_set<std::wstring> have;
    have.reserve(cache.size() * 2 + 16);
    for (const Track& t : cache)
        have.insert(t.path);
    size_t appended = 0;
    for (Track& t : results) {
        if (have.insert(t.path).second) {
            cache.push_back(std::move(t));
            ++appended;
        }
    }
    // Direct token paging continues while a token remains and the page brought
    // new entries; yt-dlp prefix refetches (no token) continue while new rows
    // are appended.
    youtube_has_more_[ki] =
        had_token ? (!continuation.empty() && appended > 0) : (appended > 0);
    lm_log(L"search", L"page append added=" + std::to_wstring(appended) +
                          L" total=" + std::to_wstring(cache.size()) +
                          L" more=" + (youtube_has_more_[ki] ? L"1" : L"0"));
    const bool active = kind == youtube_search_kind_ && query == youtube_query_ &&
                        view_mode_ == ViewMode::YouTubeSearch;
    if (active && appended > 0) {
        youtube_search_tracks_ = cache;
        recompute_view();
        main_window_.on_view_changed(false, false); // keep scroll position
    }
}

void App::drain_youtube_search()
{
    drain_one_youtube_search(youtube_search_state_);
    drain_one_youtube_search(youtube_playlist_search_state_);
    drain_youtube_page();
    settle_pending_search_action();
}

void App::maybe_extend_search(int last_visible_row)
{
    if (last_visible_row < 0)
        return;
    if (view_mode_ == ViewMode::YouTubePlaylist && youtube_home_view()) {
        const int count = static_cast<int>(row_count());
        if (count > 0 && last_visible_row >= count - 2)
            maybe_extend_youtube_home();
        return;
    }
    if (view_mode_ == ViewMode::YouTubeSearch) {
        // Effective shown rows can be below the cap when flat results
        // contained filtered-out playlists; drive paging off that so the
        // view auto-fills to a full batch of playable songs.
        const size_t effective =
            std::min(youtube_search_shown_, youtube_search_tracks_.size());
        if (effective >= 6 &&
            last_visible_row < static_cast<int>(effective) - 6)
            return;
        if (youtube_search_shown_ < youtube_search_tracks_.size()) {
            youtube_search_shown_ =
                std::min(youtube_search_tracks_.size(), youtube_search_shown_ + 25);
            recompute_view();
            main_window_.on_view_changed(false, false); // keep scroll position
        }
        if (youtube_search_shown_ >= youtube_search_tracks_.size())
            launch_youtube_page(youtube_search_kind_);
        return;
    }
    if (view_mode_ == ViewMode::RadioSearch) {
        const size_t effective =
            std::min(radio_search_shown_, radio_search_tracks_.size());
        if (effective >= 6 &&
            last_visible_row < static_cast<int>(effective) - 6)
            return;
        if (radio_search_shown_ < radio_search_tracks_.size()) {
            radio_search_shown_ =
                std::min(radio_search_tracks_.size(), radio_search_shown_ + 25);
            recompute_view();
            main_window_.on_view_changed(false, false); // keep scroll position
        }
        if (radio_search_shown_ >= radio_search_tracks_.size())
            launch_radio_page();
    }
}

void App::launch_radio_page()
{
    if (radio_page_state_ || !radio_has_more_)
        return;
    const int offset = static_cast<int>(radio_search_tracks_.size());
    if (offset >= 1000) {
        radio_has_more_ = false;
        return;
    }
    auto state = std::make_shared<RadioPendingSearch>();
    state->query = radio_query_;
    radio_page_state_ = state;
    const std::wstring query = radio_query_;
    lm_log(L"radio-search", L"page start offset=" + std::to_wstring(offset));
    std::thread([state, query, offset]() {
        std::vector<RadioStationResult> hits;
        std::wstring error;
        const bool ok = search_radio_stations(query, hits, error, 25, offset);
        std::vector<Track> tracks;
        tracks.reserve(hits.size());
        for (const RadioStationResult& hit : hits) {
            Track track;
            track.path = hit.url;
            track.title = hit.name;
            track.artist = hit.tags;
            track.album = hit.country;
            track.format_ext = hit.codec.empty() ? L"mp3" : hit.codec;
            track.bitrate_kbps = hit.bitrate_kbps > 0 ? static_cast<uint32_t>(hit.bitrate_kbps) : 0;
            track.artwork_url = hit.favicon;
            track.radio_homepage = hit.homepage;
            tracks.push_back(std::move(track));
        }
        std::lock_guard<std::mutex> lock(state->mutex);
        state->results = std::move(tracks);
        state->error = std::move(error);
        state->ok = ok;
        state->done = true;
    }).detach();
}

void App::drain_radio_page()
{
    if (!radio_page_state_)
        return;
    const std::shared_ptr<RadioPendingSearch> state = radio_page_state_;
    bool ok = false;
    std::wstring query;
    std::wstring error;
    std::vector<Track> results;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        query = state->query;
        error = std::move(state->error);
        results = std::move(state->results);
    }
    radio_page_state_.reset();
    lm_log(L"radio-search", L"page done q=" + query +
                                (ok ? L" ok n=" : L" FAIL err=") +
                                (ok ? std::to_wstring(results.size()) : error));
    if (!ok) {
        radio_has_more_ = false;
        return;
    }
    radio_has_more_ = results.size() >= 25;
    if (query != radio_query_ || view_mode_ != ViewMode::RadioSearch)
        return;
    std::unordered_set<std::wstring> have;
    have.reserve(radio_search_tracks_.size() * 2 + 16);
    for (const Track& t : radio_search_tracks_)
        have.insert(t.path);
    size_t appended = 0;
    for (Track& t : results) {
        if (have.insert(t.path).second) {
            radio_search_tracks_.push_back(std::move(t));
            ++appended;
        }
    }
    if (appended > 0) {
        recompute_view();
        main_window_.on_view_changed(false, false); // keep scroll position
    }
}

void App::drain_radio_search()
{
    drain_radio_page();
    if (!radio_search_state_) {
        settle_pending_search_action();
        return;
    }
    const std::shared_ptr<RadioPendingSearch> state = radio_search_state_;
    bool ok = false;
    std::wstring query;
    std::vector<Track> results;
    std::wstring error;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        if (!state->done)
            return;
        ok = state->ok;
        query = state->query;
        results = std::move(state->results);
        error = std::move(state->error);
    }
    radio_search_state_.reset();
    lm_log(L"radio-search", L"done q=" + query +
                                (ok ? L" ok n=" : L" FAIL err=") +
                                (ok ? std::to_wstring(results.size()) : error));
    const bool active = view_mode_ == ViewMode::RadioSearch && query == radio_query_;
    if (!active) {
        // Superseded by a newer row/search while loading: discard completely.
        if (!current_radio_search_pending())
            status_note_.clear();
        settle_pending_search_action();
        return;
    }
    status_note_.clear();
    if (!ok || results.empty()) {
        radio_search_tracks_.clear();
        radio_search_title_.clear();
        if (!ok) {
            const std::wstring message =
                error.empty() ? L"Radio: unable to search stations." : error;
            radio_search_error_ = message;
            status_error_ = message;
        } else {
            radio_search_error_.clear();
            status_error_.clear();
        }
        recompute_view();
        main_window_.on_view_changed(false, false);
        main_window_.on_playback_changed();
        settle_pending_search_action();
        return;
    }
    push_last_search(settings_.radio_last_searches, query,
                     static_cast<long long>(std::time(nullptr)));
    save_settings_now();
    store_search_cache(radio_result_cache_, query, results);
    status_error_.clear();
    radio_search_error_.clear();
    radio_has_more_ = results.size() >= 25;
    radio_search_tracks_ = std::move(results);
    radio_search_title_ = query;
    recompute_view();
    main_window_.on_view_changed(false, true);
    main_window_.on_playback_changed();
    settle_pending_search_action();
}

void App::append_tracks_to_queue(std::vector<Track> tracks)
{
    if (tracks.empty())
        return;
    if (radio_active_) {
        add_to_queue_tracks(tracks);
        return;
    }
    if (queue_.empty() && player_.info_fast().state == PlayerState::Stopped) {
        play_tracks(std::move(tracks), 0);
        return;
    }
    clear_playlist_order_backup();
    const int first_added = static_cast<int>(queue_.size());
    for (const Track& track : tracks)
        queue_.append(track);
    after_queue_changed();
    main_window_.reveal_playlist_track(first_added);
    main_window_.invalidate_transport();
}

void App::show_drop_status(const std::wstring& message)
{
    status_error_ = message;
    main_window_.invalidate_transport();
}

void App::open_external_paths(const std::vector<std::wstring>& paths)
{
    // Folder walks and tag inspection run on a worker; playback starts when
    // the result is drained from on_timer.
    start_track_import(0, -1, paths);
}

void App::enqueue_external_paths(const std::vector<std::wstring>& paths)
{
    // Shell "Add to LightMusic queue": append without interrupting playback.
    start_track_import(1, -1, paths);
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

// ---------------------------------------------------------------------------
// Timer, tray, transport state
// ---------------------------------------------------------------------------

void App::rebuild_transport_strings(const Track& track, const PlayerFastInfo& fast) const
{
    // Track changes / format changes are infrequent: copy the full player info
    // once here instead of on every transport paint.
    const PlayerInfo info = player_.info();
    cached_transport_.now_title = track_display_title(track);
    // Queue-style strings: no invented "Unknown Artist/Album" in the
    // transport bar or Player mode. Radio uses its stream format (or
    // "Radio") as the artist slot; missing tags stay empty.
    cached_transport_.now_artist = track_queue_subtitle(track);
    cached_transport_.now_album = track_queue_album(track);
    cached_transport_.now_path = track.path;
    cached_transport_.now_art_path = track_artwork_path(track);
    const std::wstring play_path = resolved_play_path(track);
    const bool same_track = !info.path.empty() && (info.path == track.path || info.path == play_path);
    const uint32_t sample_rate = (same_track && info.sample_rate > 0) ? info.sample_rate
                                                                     : track.sample_rate;
    const uint32_t channels = (same_track && info.channels > 0) ? info.channels : track.channels;
    const std::wstring ext = format_extension_upper(
        (same_track && !info.format_ext.empty()) ? info.format_ext : track.format_ext,
        track.path);
    const std::wstring audio = format_audio_info(sample_rate, channels, track.bits_per_sample);
    // Format/frequency detail is for local files only; YouTube tracks leave
    // the info line to the "Recommended for you" label computed in
    // transport_state() when no queued track follows.
    if (is_youtube_track_path(track.path))
        cached_transport_.info_line.clear();
    else if (!ext.empty() && !audio.empty())
        cached_transport_.info_line = ext + L" \u00B7 " + audio;
    else if (!ext.empty())
        cached_transport_.info_line = ext;
    else
        cached_transport_.info_line = audio;
    cached_transport_track_ = &track;
    cached_transport_has_strings_ = true;
    cached_transport_revision_ = queue_.revision();
    cached_transport_media_seq_ = fast.media_seq;
}

const TransportState& App::transport_state() const
{
    const PlayerFastInfo fast = player_.info_fast();
    TransportState& state = cached_transport_;
    state.player_state = fast.state;
    state.position_sec = fast.position_sec;
    state.live = radio_active_;
    const Track* current = radio_active_ ? &radio_track_ : active_playback_track();
    state.duration_sec = radio_active_
                             ? 0.0
                             : (fast.duration_sec > 0.0 ? fast.duration_sec
                                                        : (current ? current->duration_sec : 0.0));
    if (!radio_active_ && current != nullptr && current->cue_start_sec >= 0.0) {
        // Segment-relative position/duration for cue tracks (the player
        // reports absolute positions inside the physical file).
        const double rel = fast.position_sec - current->cue_start_sec;
        state.position_sec = rel > 0.0 ? rel : 0.0;
        if (current->duration_sec > 0.0)
            state.duration_sec = current->duration_sec;
    }
    state.has_track = current != nullptr;
    state.now_liked = current != nullptr && is_track_liked(*current);
    state.has_queue = !queue_.empty() || radio_active_;
    state.shuffle = settings_.shuffle;
    state.repeat = static_cast<RepeatMode>(settings_.repeat_mode);
    state.queue_view = settings_.playlist_sidebar || settings_.player_mode;
    state.player_mode = settings_.player_mode;
    state.volume = settings_.volume;
    state.error = status_error_;
    state.status = status_note_;
    // Up-next line comes from the same resolver that decides what Next /
    // natural end will play (queue next, recommendation or loading).
    state.up_next.clear();
    if (!radio_active_ && current) {
        const NextDecision next = decide_next_playback(false);
        const bool youtube_current = is_youtube_track_path(current->path);
        if (next.kind == NextDecision::QueueTrack && next.track && youtube_current) {
            state.up_next = L"\u221E Next: " + track_display_title(*next.track) + L" \u203A";
        } else if ((next.kind == NextDecision::Recommendation ||
                    next.kind == NextDecision::AutoplayTrack) &&
                   next.track) {
            state.up_next = L"\u221E Next: " + track_display_title(*next.track) + L" \u203A";
        } else if (next.kind == NextDecision::LoadingRecommendations) {
            state.up_next = L"\u221E Finding recommendations\u2026";
        }
    }
    const uint64_t revision = queue_.revision();
    if (!current) {
        if (cached_transport_has_strings_) {
            state.now_title.clear();
            state.now_artist.clear();
            state.now_album.clear();
            state.now_path.clear();
            state.now_art_path.clear();
            state.info_line.clear();
            cached_transport_track_ = nullptr;
            cached_transport_has_strings_ = false;
            cached_transport_revision_ = revision;
            cached_transport_media_seq_ = fast.media_seq;
        }
    } else if (!cached_transport_has_strings_ || cached_transport_revision_ != revision ||
               cached_transport_media_seq_ != fast.media_seq || cached_transport_track_ != current ||
               (radio_active_ &&
                (cached_transport_.now_title != radio_track_.title ||
                 cached_transport_.now_path != radio_track_.path))) {
        rebuild_transport_strings(*current, fast);
        if (radio_active_) {
            // The stream format already rides in now_artist (the subtitle
            // slot); duplicating it in the info line would show it twice.
            cached_transport_.info_line.clear();
        }
    }
    return state;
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

void App::on_timer()
{
    static bool first_tick = true;
    if (first_tick) {
        first_tick = false;
        lm_startup_mark(L"first WM_TIMER tick");
    }
    if (!initialized_ || quitting_)
        return;
    const uint64_t now_ms = GetTickCount64();
    if (youtube_playlists_save_pending_ && now_ms >= youtube_playlists_save_due_ms_)
        flush_youtube_playlists_save();

    drain_replaygain_results();
    const bool had_playlist_load = playlist_load_state_ != nullptr;
    drain_playlist_load();
    if (had_playlist_load && !playlist_load_state_)
        lm_trim_process_memory();
    {
        std::vector<std::wstring> egress_state;
        if (youtube_egress_take_state_changes(egress_state)) {
            settings_.youtube_egress_state = std::move(egress_state);
            save_settings_now();
        }
    }
    drain_pending_imports();
    drain_youtube_imports();
    const bool had_youtube_home_fetch = youtube_home_fetch_ != nullptr;
    drain_youtube_home();
    if (had_youtube_home_fetch && !youtube_home_fetch_)
        lm_trim_process_memory();
    if (!youtube_home_startup_done_) {
        youtube_home_startup_done_ = true;
        // Do not spawn yt-dlp at startup for a local-only profile: For you
        // refreshes lazily when its view is opened (open_youtube_playlist) or
        // when a restored session is actually watching/extending it.
        if (youtube_home_view() || queue_origin_is_youtube_home())
            maybe_start_youtube_home_refresh(false);
    }
    maybe_start_autoplay_prefetch();
    drain_youtube_streams();
    drain_youtube_downloads();
    maybe_prefetch_next_youtube();
    drain_youtube_search();
    drain_radio_search();

    if (session_restore_state_) {
        auto state = session_restore_state_;
        bool finished = false;
        bool apply = false;
        std::vector<Track> items;
        int mapped_current = -1;
        std::wstring restore_path;
        double restore_sec = 0.0;
        {
            std::lock_guard<std::mutex> lock(state->m);
            if (state->done) {
                finished = true;
                if (!state->applied) {
                    state->applied = true;
                    apply = true;
                    items = std::move(state->items);
                    mapped_current = state->mapped_current;
                    restore_path = state->restore_path;
                    restore_sec = state->restore_sec;
                }
            }
        }
        if (finished) {
            if (session_restore_thread_.joinable())
                session_restore_thread_.join();
            if (apply && !items.empty() && queue_.empty() && !queue_.current()) {
                mapped_current = std::clamp(
                    mapped_current, 0, static_cast<int>(items.size()) - 1);
                queue_.set_items(std::move(items), mapped_current);
                restore_position_path_ = restore_path;
                restore_position_sec_ = restore_sec;
                update_current_row();
                main_window_.on_playback_changed();
            }
            session_restore_state_.reset();
        }
    }

    {
        std::wstring done_path;
        std::wstring done_error;
        bool done_ok = false;
        if (player_.take_async_play_result(done_path, done_ok, done_error)) {
            if (session_.active && done_path == session_.expect_path) {
                const bool is_radio = session_.is_radio;
                const bool was_yt_stream = session_.is_stream;
                session_.is_stream = false;
                const std::wstring restore_path = session_.restore_path;
                const double restore_sec = session_.restore_sec;
                session_.active = false;
                session_.is_radio = false;
                session_.expect_path.clear();
                session_.restore_path.clear();
                session_.restore_sec = 0.0;
                if (!done_ok) {
                    if (is_radio) {
                        status_error_ =
                            done_error.empty() ? L"Radio station unavailable." : done_error;
                        status_note_.clear();
                        mark_radio_failed(done_path);
                        update_current_row();
                        main_window_.on_playback_changed();
                    } else {
                        // A failed progressive YouTube stream must not skip the
                        // track: replay from the finished cache download, or
                        // keep waiting for that download if it is still running.
                        const Track* cur = active_playback_track();
                        const bool stream_open =
                            done_path.rfind(L"http://", 0) == 0 ||
                            done_path.rfind(L"https://", 0) == 0;
                        const std::wstring yt_id =
                            (stream_open && cur) ? youtube_video_id_from_path(cur->path)
                                                 : std::wstring();
                        const std::wstring cached =
                            yt_id.empty() ? std::wstring() : find_cached_youtube_file(yt_id);
                        if (!cached.empty()) {
                            session_.active = true;
                            session_.is_radio = false;
                            session_.is_youtube = false;
                            session_.is_stream = false;
                            session_.stream_url.clear();
                            session_.video_id.clear();
                            session_.expect_path = cached;
                            session_.restore_path = cached;
                            session_.restore_sec = 0.0;
                            status_error_.clear();
                            status_note_.clear();
                            apply_audio_settings();
                            player_.play_file_async(cached);
                            update_current_row();
                            main_window_.on_playback_changed();
                        } else if (!yt_id.empty() && session_.resolve_retries < 2) {
                            // A fresh URL can be refused (403): resolve again.
                            OutputDebugStringW(done_error.c_str()); // ffmpeg reason
                            ++session_.resolve_retries;
                            session_.active = true;
                            session_.is_radio = false;
                            session_.is_youtube = true;
                            session_.is_stream = false;
                            session_.video_id = yt_id;
                            session_.expect_path = cur->path;
                            // Keep a mid-stream resume position across re-resolves.
                            session_.resume_sec = restore_sec;
                            status_note_ = L"Retrying YouTube stream...";
                            start_youtube_stream(yt_id);
                            update_current_row();
                            main_window_.on_playback_changed();
                        } else if (!yt_id.empty()) {
                            // Keep waiting for the cache download (starting it
                            // now if the stream failed before it ever began).
                            start_youtube_download(yt_id);
                            session_.active = true;
                            session_.is_stream = false;
                            session_.is_radio = false;
                            session_.is_youtube = true;
                            session_.video_id = yt_id;
                            session_.expect_path = cur->path;
                            status_note_ = L"Loading YouTube audio...";
                            player_.stop();
                            player_.set_next_file(std::wstring());
                            update_current_row();
                            main_window_.on_playback_changed();
                        } else {
                            player_.stop();
                            player_.set_next_file(std::wstring());
                            last_player_error_ = done_error;
                            last_player_error_seq_ = player_.info_fast().error_seq;
                            if (!yt_id.empty() && youtube_dead_error(done_error))
                                dead_youtube_ids_.insert(yt_id);
                            skip_after_error(done_error.empty() ? L"Unable to play this track."
                                                                : done_error);
                        }
                    }
                } else if (is_radio) {
                    error_skip_streak_ = 0;
                    status_error_.clear();
                    status_note_.clear();
                    clear_radio_failed(done_path);
                    apply_audio_settings();
                    if (player_.info_fast().state != PlayerState::Stopped)
                        was_active_ = true;
                    update_current_row();
                    main_window_.on_playback_changed();
                } else {
                    error_skip_streak_ = 0;
                    apply_audio_settings();
                    status_note_.clear();
                    if (!restore_path.empty()) {
                        const Track* current = active_playback_track();
                        const bool restore_match =
                            restore_path == done_path ||
                            (current && restore_path == current->path);
                        if (restore_match && restore_sec > 0.0)
                            player_.seek(restore_sec);
                        restore_position_path_.clear();
                        restore_position_sec_ = 0.0;
                    }
                    if (was_yt_stream && !session_.video_id.empty())
                        start_youtube_download(session_.video_id);
                    preload_next();
                    if (player_.info_fast().state != PlayerState::Stopped)
                        was_active_ = true;
                    update_current_row();
                    main_window_.on_playback_changed();
                    save_session_now();
                }
            }
        }
    }

    if (player_.take_track_finished()) {
        if (radio_active_) {
            mark_radio_failed(radio_track_.path);
            status_error_ = L"Radio stream ended.";
            status_note_.clear();
            main_window_.on_playback_changed();
        } else {
            advance_and_play(true);
        }
    }

    // Cue segment end: the physical file keeps playing past the segment,
    // so advance manually when the playhead crosses the segment end.
    if (!radio_active_) {
        const Track* current = active_playback_track();
        if (current != nullptr && current->cue_start_sec >= 0.0 && current->cue_end_sec > 0.0) {
            const PlayerFastInfo cue_info = player_.info_fast();
            if (cue_info.state == PlayerState::Playing &&
                cue_info.position_sec >= current->cue_end_sec - 0.05) {
                advance_and_play(true);
            }
        }
    }

    const PlayerFastInfo info = player_.info_fast();
    if (info.error_seq != last_player_error_seq_) {
        last_player_error_seq_ = info.error_seq;
        const PlayerInfo full = player_.info();
        if (!full.error.empty() && full.error != last_player_error_) {
            last_player_error_ = full.error;
            // Only surface the error once handled below: resume branches
            // clear it, and a superseded open (session_.active) must never
            // flash "Failed to decode audio" while the next track opens.
            if (radio_active_) {
                status_error_ = full.error;
                status_note_.clear();
                mark_radio_failed(radio_track_.path);
                main_window_.on_playback_changed();
            } else if (info.state == PlayerState::Stopped && !session_.active) {
                // Mid-play stream failure: resume from the completed cache
                // download at the current position instead of skipping.
                const Track* cur = active_playback_track();
                const bool streamed = full.path.rfind(L"http://", 0) == 0 ||
                                      full.path.rfind(L"https://", 0) == 0;
                const std::wstring yt_id =
                    (streamed && cur) ? youtube_video_id_from_path(cur->path) : std::wstring();
                const std::wstring cached =
                    yt_id.empty() ? std::wstring() : find_cached_youtube_file(yt_id);
                if (!cached.empty()) {
                    lm_log(L"app", L"decode error -> resume from cache: " + full.error);
                    status_error_.clear();
                    last_player_error_.clear();
                    session_.active = true;
                    session_.is_radio = false;
                    session_.is_youtube = false;
                    session_.is_stream = false;
                    session_.stream_url.clear();
                    session_.video_id.clear();
                    session_.video_id.clear();
                    session_.expect_path = cached;
                    session_.restore_path = cached;
                    session_.restore_sec = info.position_sec;
                    apply_audio_settings();
                    player_.play_file_async(cached);
                    update_current_row();
                    main_window_.on_playback_changed();
                } else if (!yt_id.empty() && session_.restart_count < 2) {
                    // Mid-stream failure (e.g. 403 after a seek): resolve a
                    // fresh URL and resume at the same position.
                    lm_log(L"app", L"decode error -> resume stream: " + full.error);
                    ++session_.restart_count;
                    status_error_.clear();
                    last_player_error_.clear();
                    session_.active = true;
                    session_.is_radio = false;
                    session_.is_youtube = true;
                    session_.is_stream = false;
                    session_.video_id = yt_id;
                    session_.expect_path = cur->path;
                    session_.resume_sec = info.position_sec;
                    status_note_ = L"Retrying YouTube stream...";
                    start_youtube_stream(yt_id);
                    update_current_row();
                    main_window_.on_playback_changed();
                } else {
                    lm_log(L"app", L"decode error -> skip track: " + full.error);
                    if (!yt_id.empty() && youtube_dead_error(full.error))
                        dead_youtube_ids_.insert(yt_id);
                    status_error_ = full.error;
                    skip_after_error(full.error);
                }
            } else {
                // Superseded/new play already pending: stay silent.
                main_window_.invalidate_transport();
            }
        }
    }
    if (info.media_seq != last_seen_media_seq_ ||
        info.state != last_seen_player_state_) {
        last_seen_media_seq_ = info.media_seq;
        last_seen_player_state_ = info.state;
        // Artwork workers finish and release their transient WIC buffers a
        // couple of seconds after a track switch/pause; trim the heap once
        // afterwards so idle/playing memory does not retain those pages.
        heap_trim_due_ms_ = now_ms + 3500;
    }
    if (heap_trim_due_ms_ != 0 && now_ms >= heap_trim_due_ms_ &&
        !scan_active_ && !youtube_home_fetch_ && !playlist_load_state_) {
        heap_trim_due_ms_ = 0;
        lm_trim_process_memory();
    }
    // Background/inactive long-run maintenance: keep the decoded UI caches
    // (text/artwork stay valid, so returning is instant and pixel-identical)
    // and let Windows page out/idle-trim resident working-set pages instead
    // of clearing caches. This bounds RAM without re-decoding or visible
    // placeholder/flicker on return.
    if (!main_window_.is_foreground_active()) {
        if (background_trim_due_ms_ == 0)
            background_trim_due_ms_ = now_ms + 5000;
        else if (now_ms >= background_trim_due_ms_) {
            background_trim_due_ms_ = now_ms + 30000;
            lm_trim_process_memory();
        }
    } else {
        background_trim_due_ms_ = 0;
    }
    if (info.state == PlayerState::Stopped && was_active_ && !session_.active) {
        was_active_ = false;
        player_.set_next_file(std::wstring());
        if (radio_active_)
            mark_radio_failed(radio_track_.path);
        main_window_.on_playback_changed();
        lm_trim_process_memory();
    } else if (info.state != PlayerState::Stopped && !session_.active) {
        was_active_ = true;
    }

    // LightAPO status: poll faster while foreground, back off when background.
    const uint64_t lightapo_interval_ms =
        lightapo_.installed ? (main_window_.is_foreground_active() ? 5000u : 15000u) : 30000u;
    if (last_lightapo_poll_ms_ == 0 || now_ms - last_lightapo_poll_ms_ >= lightapo_interval_ms) {
        last_lightapo_poll_ms_ = now_ms;
        refresh_lightapo(false);
    }

    // Only animate the seek/progress area while the app is actually in front;
    // hidden, minimized or background windows skip the repaint work.
    if (main_window_.is_foreground_active() && info.state == PlayerState::Playing &&
        !radio_active_) {
        main_window_.invalidate_transport_progress();
    }

    update_taskbar_buttons(false);

    // Keep the session (current track + position) fresh even if the process is
    // terminated abruptly by a rebuild/update.
    if (info.state == PlayerState::Playing && !radio_active_) {
        if (last_session_save_ms_ == 0 || now_ms - last_session_save_ms_ >= 300000u) {
            last_session_save_ms_ = now_ms;
            save_session_now();
        }
    } else {
        last_session_save_ms_ = 0;
    }

    poll_lightlink_commands(now_ms);
    publish_lightlink_state(now_ms);
}

void App::lightlink_command_callback(const char* cmd, const char* arg, void* user)
{
    if (!cmd || !user)
        return;
    static_cast<App*>(user)->handle_lightlink_command(cmd, arg ? arg : "");
}

void App::poll_lightlink_commands(uint64_t now_ms)
{
    if (!lightlink_ready_)
        return;
    // Poll on every 100 ms UI tick so hub controls (sliders, transport) act
    // without the old 250-500 ms lag; draining an empty command folder is cheap.
    const uint64_t interval_ms = 100u;
    if (last_lightlink_poll_ms_ != 0 && now_ms - last_lightlink_poll_ms_ < interval_ms)
        return;
    last_lightlink_poll_ms_ = now_ms;
    lightlink_poll_commands("music", &App::lightlink_command_callback, this);
}

void App::publish_lightlink_state(uint64_t now_ms)
{
    if (!lightlink_ready_)
        return;
    // lightlink_publish() is change-gated internally; 200 ms keeps the hub
    // replica in step with commands without spamming the state file.
    if (last_lightlink_publish_ms_ != 0 && now_ms - last_lightlink_publish_ms_ < 200u)
        return;
    last_lightlink_publish_ms_ = now_ms;

    const TransportState ts = transport_state();
    const bool stopped = ts.player_state == PlayerState::Stopped;
    std::wstring title_w;
    std::wstring artist_w;
    int position = 0;
    int duration = 0;
    if (!stopped) {
        const Track* current = radio_active_ ? &radio_track_ : active_playback_track();
        if (current) {
            title_w = track_display_title(*current);
            if (!current->artist.empty() && current->artist != kUnknownArtist)
                artist_w = current->artist;
        }
        if (ts.position_sec > 0.0)
            position = static_cast<int>(std::llround(ts.position_sec));
        if (ts.duration_sec > 0.0)
            duration = static_cast<int>(std::llround(ts.duration_sec));
    }
    const int volume = std::clamp(settings_.volume, 0, 100);
    const int repeat = std::clamp(settings_.repeat_mode, 0, 2);
    // Cheap change signature first: skip state build/serialize when nothing
    // changed since the last publish (5 s heartbeat covers hub restarts).
    std::wstring key = title_w;
    key += L'\x1f';
    key += artist_w;
    for (const int value : { static_cast<int>(ts.player_state), position, duration, volume,
                             static_cast<int>(queue_.size()), repeat,
                             static_cast<int>(settings_.shuffle), static_cast<int>(settings_.log_volume),
                             static_cast<int>(settings_.replaygain_enabled),
                             static_cast<int>(silent_) }) {
        key += L'\x1f';
        key += std::to_wstring(value);
    }
    if (key == lightlink_publish_key_ && lightlink_publish_heartbeat_ms_ != 0 &&
        now_ms - lightlink_publish_heartbeat_ms_ < 5000u)
        return;
    lightlink_publish_key_ = std::move(key);
    lightlink_publish_heartbeat_ms_ = now_ms;

    const std::string title = wide_to_utf8(title_w);
    const std::string artist = wide_to_utf8(artist_w);
    LightLinkState st;
    lightlink_state_clear(&st);
    lightlink_state_set(&st, "playing", ts.player_state == PlayerState::Playing ? "1" : "0");
    lightlink_state_set(&st, "paused", ts.player_state == PlayerState::Paused ? "1" : "0");
    lightlink_state_set(&st, "track", title.c_str());
    lightlink_state_set(&st, "artist", artist.c_str());
    lightlink_state_set_int(&st, "position", position);
    lightlink_state_set_int(&st, "duration", duration);
    lightlink_state_set_int(&st, "volume", volume);
    lightlink_state_set_int(&st, "queue_count", static_cast<long long>(queue_.size()));
    lightlink_state_set(&st, "shuffle", settings_.shuffle ? "1" : "0");
    lightlink_state_set_int(&st, "repeat", repeat);
    lightlink_state_set(&st, "log_volume", settings_.log_volume ? "1" : "0");
    lightlink_state_set(&st, "replaygain_enabled", settings_.replaygain_enabled ? "1" : "0");
    lightlink_state_set(&st, "visible", silent_ ? "0" : "1");
    lightlink_publish("music", &st);
}

void App::handle_lightlink_command(const char* cmd, const char* arg)
{
    if (!cmd)
        return;
    if (std::strcmp(cmd, "play_pause") == 0) {
        toggle_play_pause();
        // Stopped with no queue: behave like Play on the selected main-list row.
        if (player_.info_fast().state == PlayerState::Stopped && !radio_active_ &&
            queue_.empty() && row_count() > 0) {
            main_window_.play_selected();
        }
    } else if (std::strcmp(cmd, "next") == 0) {
        next_track();
    } else if (std::strcmp(cmd, "prev") == 0) {
        prev_track();
    } else if (std::strcmp(cmd, "stop") == 0) {
        stop_playback();
    } else if (std::strcmp(cmd, "volume_set") == 0) {
        const char* text = arg ? arg : "";
        char* end = nullptr;
        const long value = std::strtol(text, &end, 10);
        if (end == text)
            return;
        set_volume(static_cast<int>(std::clamp<long>(value, 0, 100)), true);
    } else if (std::strcmp(cmd, "seek") == 0) {
        if (radio_active_)
            return;
        const char* text = arg ? arg : "";
        char* end = nullptr;
        const long value = std::strtol(text, &end, 10);
        if (end == text)
            return;
        const TransportState ts = transport_state();
        if (ts.player_state == PlayerState::Stopped || ts.duration_sec <= 0.0)
            return;
        const double target = std::clamp(static_cast<double>(value), 0.0, ts.duration_sec);
        seek_to(target);
        persist_session();
    } else if (std::strcmp(cmd, "toggle_shuffle") == 0) {
        toggle_shuffle();
    } else if (std::strcmp(cmd, "toggle_repeat") == 0) {
        cycle_repeat();
    } else if (std::strcmp(cmd, "toggle_log_volume") == 0) {
        toggle_log_volume();
    } else if (std::strcmp(cmd, "toggle_replaygain") == 0) {
        toggle_replaygain();
    } else if (std::strcmp(cmd, "show_window") == 0) {
        show_main();
    }
}

void App::show_tray_menu()
{
    HWND hwnd = main_window_.hwnd();
    if (!hwnd)
        return;
    constexpr int kIdOpen = 1;
    constexpr int kIdShowQuickPanel = 2;
    constexpr int kIdStartup = 3;
    constexpr int kIdQuit = 4;
    const bool startup_on = shell_integration::autostart_enabled();
    const std::vector<ThemedMenuSpec> specs = {
        { L"Open", kIdOpen },
        { L"Show quick panel", kIdShowQuickPanel, false, settings_.tray_quick_panel },
        { L"Start with Windows", kIdStartup, false, startup_on },
        { L"", 0, true },
        { L"Quit", kIdQuit },
    };

    POINT pt{};
    GetCursorPos(&pt);
    const int cmd = show_themed_menu(hwnd, theme_, main_window_.fonts(), main_window_.dpi(), pt, specs);

    if (cmd == kIdOpen) {
        show_main();
    } else if (cmd == kIdShowQuickPanel) {
        settings_.tray_quick_panel = !settings_.tray_quick_panel;
        save_settings_now();
    } else if (cmd == kIdStartup) {
        shell_integration::apply_autostart(!startup_on);
    } else if (cmd == kIdQuit) {
        request_quit();
    }
}

void App::on_tray_message(WPARAM wparam, LPARAM lparam)
{
    (void)wparam;
    HWND hwnd = main_window_.hwnd();
    if (!hwnd)
        return;
    const UINT event = LOWORD(lparam);
    switch (event) {
    case WM_LBUTTONUP:
        if (GetTickCount64() - last_tray_dblclick_tick_ >
            static_cast<uint64_t>(GetDoubleClickTime())) {
            SetTimer(hwnd, kTrayClickTimerId,
                     static_cast<UINT>(GetDoubleClickTime()), nullptr);
        }
        break;
    case WM_LBUTTONDBLCLK:
        KillTimer(hwnd, kTrayClickTimerId);
        last_tray_dblclick_tick_ = GetTickCount64();
        show_main();
        break;
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        KillTimer(hwnd, kTrayClickTimerId);
        show_tray_menu();
        break;
    default:
        break;
    }
}

void App::on_tray_click_timer()
{
    HWND hwnd = main_window_.hwnd();
    if (!hwnd)
        return;
    KillTimer(hwnd, kTrayClickTimerId);
    if (quitting_ || !settings_.tray_enabled || !settings_.tray_quick_panel)
        return;
    show_quick_panel();
}

void App::show_quick_panel()
{
    if (quitting_ || !main_window_.hwnd())
        return;
    TrayPanelCallbacks cb;
    cb.snapshot = [this]() { return tray_panel_state(); };
    cb.toggle_play_pause = [this]() { toggle_play_pause(); };
    cb.next = [this]() { next_track(); };
    cb.prev = [this]() { prev_track(); };
    cb.set_volume = [this](int volume, bool commit) { set_volume(volume, commit); };
    cb.toggle_shuffle = [this]() { toggle_shuffle(); };
    cb.toggle_mute = [this]() { toggle_mute(); };
    cb.seek_to = [this](double seconds) {
        seek_to(seconds);
        persist_session();
    };

    POINT liked_anchor{};
    const TrayPanelRow choice =
        show_tray_panel(theme_, main_window_.fonts(), main_window_.dpi(), cb, &liked_anchor);
    if (quitting_)
        return;
    if (choice == TrayPanelRow::Open) {
        show_main();
    } else if (choice == TrayPanelRow::OpenOrigin) {
        show_main();
        if (has_queue_origin_) {
            restore_queue_origin_view();
            main_window_.reveal_queue_origin();
        }
    } else if (choice == TrayPanelRow::Liked) {
        // Already liked opens the selector: bring the main window up first
        // so the picker has a visible owner; adding stays silent in tray.
        if (tray_panel_state().liked)
            show_main();
        main_window_.toggle_current_liked(liked_anchor);
    }
}

TrayPanelState App::tray_panel_state() const
{
    const TransportState& ts = transport_state();
    TrayPanelState out;
    out.has_track = ts.has_track;
    out.player_state = ts.player_state;
    out.volume = settings_.volume;
    out.shuffle = settings_.shuffle;
    out.muted = settings_.volume == 0;
    out.live = ts.live;
    out.liked = ts.now_liked;
    out.position_sec = ts.position_sec;
    out.duration_sec = ts.duration_sec;
    out.has_origin = has_queue_origin_ && (!queue_.empty() || radio_active_);
    if (ts.has_track) {
        out.title = ts.now_title.empty() ? (ts.live ? L"Radio" : L"Nothing playing")
                                         : ts.now_title;
        if (const Track* current = radio_active_ ? &radio_track_ : active_playback_track()) {
            out.art_path = radio_artwork_key(*current);
            if (out.art_path.empty()) {
                out.art_path = is_youtube_track_path(current->path)
                                   ? current->path
                                   : resolved_play_path(*current);
            }
        }
        // Empty artist stays empty (the panel skips the line); radio
        // already carries its stream format in now_artist.
        out.artist = !ts.now_artist.empty() ? ts.now_artist : ts.info_line;
        if (!ts.live) {
            // "From: <origin>" when the queue origin is known (Player-mode
            // queue-origin line); otherwise the track album, as in Player.
            const std::wstring origin_title = queue_origin_title();
            if (out.has_origin && !origin_title.empty()) {
                out.origin_text = L"From: " + origin_title;
            } else if (!ts.now_album.empty()) {
                out.origin_text = ts.now_album;
            }
        }
    } else if (!radio_active_ && !queue_.empty()) {
        // Stopped with a queue loaded but no current row: show the track
        // Play would start (toggle_play_pause falls back to row 0).
        const Track* fallback = queue_.current();
        if (!fallback && queue_current_index() >= 0)
            fallback = queue_track(static_cast<size_t>(queue_current_index()));
        if (!fallback)
            fallback = queue_track(0);
        if (fallback) {
            out.has_track = true;
            out.title = track_display_title(*fallback);
            out.artist = track_queue_subtitle(*fallback);
            if (const std::wstring album = track_queue_album(*fallback); !album.empty())
                out.origin_text = album;
            if (out.has_origin && !queue_origin_title().empty())
                out.origin_text = L"From: " + queue_origin_title();
            out.art_path = radio_artwork_key(*fallback);
            if (out.art_path.empty()) {
                out.art_path = is_youtube_track_path(fallback->path)
                                   ? fallback->path
                                   : resolved_play_path(*fallback);
            }
            out.liked = is_track_liked(*fallback);
            out.position_sec = 0.0;
            out.duration_sec = fallback->duration_sec;
        } else {
            out.title = L"Nothing playing";
        }
    } else {
        out.title = L"Nothing playing";
    }
    // Status chip only for Playing/Paused; stopped/error shows no chip.
    if (ts.player_state == PlayerState::Playing) {
        out.status_label = L"Playing";
        out.status_kind = 1;
    } else if (ts.player_state == PlayerState::Paused) {
        out.status_label = L"Paused";
        out.status_kind = 0;
    }
    const bool has_queue = !queue_.empty() || radio_active_;
    out.can_play = ts.has_track || has_queue;
    out.can_prev = out.has_track;
    out.can_next = ts.has_track || has_queue;
    return out;
}
