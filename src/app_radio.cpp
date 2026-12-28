#include "app.h"
#include "app_internal.h"
#include "platform/action_log.h"

#include <algorithm>
#include <ctime>
#include <random>
#include <unordered_set>

#include "format.h"
#include "radio_browser.h"

using lm_app::radio_category_for_flat_index;
using lm_app::sanitize_radio_field;
using lm_app::sanitize_search_query;
using lm_app::store_search_cache;

namespace {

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

std::vector<Track> radio_hits_to_tracks(const std::vector<RadioStationResult>& hits)
{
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
    return tracks;
}

} // namespace

namespace lm_app {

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

std::wstring sanitize_radio_field(const std::wstring& value)
{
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
}

std::wstring sanitize_search_query(const std::wstring& query)
{
    std::wstring trimmed;
    for (wchar_t ch : query) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            trimmed.push_back(ch);
    }
    const size_t first = trimmed.find_first_not_of(L" ");
    if (first == std::wstring::npos)
        return std::wstring();
    const size_t last = trimmed.find_last_not_of(L" ");
    return trimmed.substr(first, last - first + 1);
}

} // namespace lm_app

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

 // namespace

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
    std::wstring trimmed = sanitize_search_query(query);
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
        std::vector<Track> tracks = radio_hits_to_tracks(hits);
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

bool App::add_user_radio(const std::wstring& name, const std::wstring& url,
                         std::wstring* error_out, const std::wstring& format_hint,
                         bool open_view)
{
    const std::wstring clean_name = sanitize_radio_field(name);
    std::wstring clean_url = sanitize_radio_field(url);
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
        main_window_.on_view_changed(false, true);
    }
    main_window_.on_saved_playlists_changed();
    main_window_.on_playback_changed();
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
    queue_title_ = queue_title;
    current = static_cast<int>(clamp_radio_current(current, stations.size()));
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
    for (const Track& item : stations)
        queued_items.push_back(normalize_radio_queue_item(item, group_queue));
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
        std::vector<Track> tracks = radio_hits_to_tracks(hits);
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
