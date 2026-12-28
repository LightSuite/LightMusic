#include "app.h"
#include "app_internal.h"
#include <algorithm>
#include <unordered_set>

#include <objbase.h>
#include <shobjidl.h>

#include "format.h"
#include "playlist_prompt.h"
#include "text_fold.h"

using lm_app::sanitize_radio_field;
using lm_app::toggle_sort_state;

namespace {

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

} // namespace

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
    const std::wstring clean_name =
        sanitize_radio_field(station.title.empty() ? station.path : station.title);
    const std::wstring clean_url = sanitize_radio_field(station.path);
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
    if (has_queue_origin_ && queue_origin_view_.kind == TabViewKind::SavedPlaylist &&
        queue_origin_view_.playlist_index == index) {
        queue_origin_view_.title = unique;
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

bool App::add_folder_to_saved_playlist(int index, const std::wstring& folder)
{
    return add_tracks_to_saved_playlist(index, tracks_under_folder(folder));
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
