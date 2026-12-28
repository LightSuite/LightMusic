#include "main_window.h"
#include "main_window_internal.h"
#include "platform/util.h"
#include "playlist_prompt.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "app.h"
#include "playlist_store.h"
#include "radio_catalog.h"
#include "scan.h"
#include "sections.h"
#include "text_fold.h"

namespace {

std::wstring prefixed_dir(const std::wstring& dir)
{
    if (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/'))
        return dir;
    return dir + L"\\";
}

} // namespace

SidebarSelection MainWindow::current_sidebar_selection() const
{
    SidebarSelection sel;
    if (!app_)
        return sel;
    if (app_->view_mode() == ViewMode::YouTubeSearch) {
        const int idx = app_->active_last_search_index();
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = app_->youtube_search_songs() ? 0 : 1;
            sel.last_index = static_cast<size_t>(idx);
            return sel;
        }
        sel.kind = SidebarSelection::YouTubeSearch;
        return sel;
    }

    if (app_->explorer_mode()) {
        if (app_->explorer_root().empty()) {
            sel.kind = SidebarSelection::None;
            return sel;
        }
        const std::vector<std::wstring>& roots = app_->settings().library_roots;
        int root = -1;
        for (size_t i = 0; i < roots.size() && i < sidebar_.root_count(); ++i) {
            if (path_equals(roots[i], app_->explorer_root()) ||
                path_equals(sidebar_.root_path(i), app_->explorer_root())) {
                root = static_cast<int>(i);
                break;
            }
        }
        if (root >= 0) {
            const std::wstring& folder = app_->explorer_folder();
            for (size_t c = 0; c < sidebar_.child_count(static_cast<size_t>(root)); ++c) {
                const std::wstring& child_path = sidebar_.child_path(static_cast<size_t>(root), c);
                if (path_equals(child_path, folder) || path_is_within_folder(folder, child_path)) {
                    sel.kind = SidebarSelection::Child;
                    sel.root = static_cast<size_t>(root);
                    sel.child = c;
                    return sel;
                }
            }
            sel.kind = SidebarSelection::Root;
            sel.root = static_cast<size_t>(root);
            return sel;
        }
        sel.kind = SidebarSelection::None;
        return sel;
    }
    if (app_->view_mode() == ViewMode::SmartList) {
        sel.kind = SidebarSelection::SmartList;
        sel.smart_kind = app_->smart_view_kind();
        return sel;
    }
    if (view_mode_is_smart(app_->view_mode())) {
        sel.kind = SidebarSelection::SmartGroup;
        sel.smart_kind = app_->smart_view_kind();
        sel.smart_name = app_->smart_view_name();
        sel.smart_artist = app_->smart_view_artist();
        return sel;
    }
    if (app_->view_mode() == ViewMode::RadioSearch) {
        const int idx = app_->active_last_search_index();
        if (idx >= 0) {
            sel.kind = SidebarSelection::LastSearch;
            sel.last_source = 2;
            sel.last_index = static_cast<size_t>(idx);
            return sel;
        }
        sel.kind = SidebarSelection::RadioSearch;
        return sel;
    }
    if (app_->view_mode() == ViewMode::Radio) {
        if (app_->radio_user_view()) {
            sel.kind = SidebarSelection::RadioUser;
        } else if (active_radio_station_ >= 0) {
            sel.kind = SidebarSelection::RadioDefault;
            sel.root = static_cast<size_t>(active_radio_station_);
        } else {
            // Catalog opened without picking a station row: no row stands in.
            sel.kind = SidebarSelection::None;
        }
        return sel;
    }
    if (app_->view_mode() == ViewMode::YouTubePlaylist) {
        if (app_->youtube_preview_active()) {
            sel.kind = SidebarSelection::None;
            return sel;
        }
        const int index = app_->active_youtube_playlist();
        if (index >= 0) {
            sel.kind = SidebarSelection::YouTubePlaylist;
            sel.youtube = static_cast<size_t>(index);
            return sel;
        }
    }
    if (app_->view_mode() == ViewMode::SavedPlaylist) {
        const int index = app_->active_saved_playlist();
        if (index >= 0 && static_cast<size_t>(index) < app_->saved_playlists().size()) {
            sel.kind = SidebarSelection::Playlist;
            sel.playlist = static_cast<size_t>(index);
            return sel;
        }
    }
    if (app_->view_mode() == ViewMode::Folder) {
        const int root = static_cast<int>(app_->folder_root_id());
        if (root >= 0 && root < static_cast<int>(sidebar_.root_count())) {
            const std::wstring prefix = app_->folder_prefix();
            for (size_t c = 0; c < sidebar_.child_count(static_cast<size_t>(root)); ++c) {
                // Folded containment, like the Explorer branch above: sidebar
                // children are only IMMEDIATE subfolders, so a nested folder
                // view (root\A\B via Open Folder) must resolve to its
                // immediate ancestor child, not fall back to Root. Exact
                // wstring equality also missed case/slash variants.
                const std::wstring child = sidebar_.child_path(static_cast<size_t>(root), c);
                if (path_is_within_folder(prefix, child)) {
                    sel.kind = SidebarSelection::Child;
                    sel.root = static_cast<size_t>(root);
                    sel.child = c;
                    return sel;
                }
            }
            sel.kind = SidebarSelection::Root;
            sel.root = static_cast<size_t>(root);
            return sel;
        }
    }
    sel.kind = SidebarSelection::AllTracks;
    return sel;
}

SidebarSelection MainWindow::current_playing_source() const
{
    MarkerData data;
    data.stopped = !app_ || app_->player_state() == PlayerState::Stopped;
    if (!data.stopped) {
        if (app_->radio_active()) {
            data.radio_active = true;
            const Track* radio = app_->current_radio_track();
            data.has_radio = radio != nullptr;
            if (radio) {
                const std::wstring key = path_fold_key(radio->path);
                for (const UserRadio& item : app_->settings().user_radios) {
                    if (path_fold_key(item.url) == key) {
                        data.radio_user_match = true;
                        break;
                    }
                }
                data.radio_default_url = app_->is_default_radio_url(radio->path);
                if (!data.radio_user_match && !data.radio_default_url) {
                    for (const Track& hit : app_->radio_search_tracks()) {
                        if (path_fold_key(hit.path) == key) {
                            data.radio_search_match = true;
                            break;
                        }
                    }
                }
                data.radio_default_index = app_->radio_default_index_for_url(radio->path);
            }
            data.queue_origin = app_->queue_origin_selection();
        } else {
            const int qi = app_->queue_current_index();
            const Track* current = qi >= 0 ? app_->queue_track(static_cast<size_t>(qi)) : nullptr;
            data.has_current = current != nullptr;
            if (current) {
                data.queue_origin = app_->queue_origin_selection();
                if (is_youtube_track_path(current->path)) {
                    data.youtube_current = true;
                    const std::wstring video = youtube_video_id_from_path(current->path);
                    const std::vector<YouTubePlaylist>& lists = app_->youtube_playlists();
                    for (size_t i = 0; i < lists.size(); ++i) {
                        bool found = false;
                        for (const YouTubeEntry& entry : lists[i].entries) {
                            if (entry.id == video) {
                                found = true;
                                break;
                            }
                        }
                        if (found) {
                            data.youtube_playlist_match = static_cast<int>(i);
                            break;
                        }
                    }
                    if (data.youtube_playlist_match < 0 && app_->youtube_preview_active()) {
                        for (const YouTubeEntry& entry : app_->youtube_preview_playlist().entries) {
                            if (entry.id == video) {
                                data.youtube_preview_match = true;
                                break;
                            }
                        }
                    }
                } else if (current->root_id >= 0) {
                    const size_t root = static_cast<size_t>(current->root_id);
                    if (root < app_->settings().library_roots.size() &&
                        root < sidebar_.root_count()) {
                        data.local_root_valid = true;
                        data.local_root = root;
                        for (size_t child = 0; child < sidebar_.child_count(root); ++child) {
                            if (path_is_within_folder(current->path, sidebar_.child_path(root, child)) ||
                                path_equals(current->path, sidebar_.child_path(root, child))) {
                                data.local_child_match = static_cast<int>(child);
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    return resolve_playing_marker(data);
}

void MainWindow::sync_sidebar()
{
    if (!app_)
        return;
    // Tab follows the concrete view kind (collection lists included):
    // a YouTube breadcrumb jump to a FavGroups/FavGroupPlaylists list must
    // keep the YouTube tab, not fall back to Local.
    const TabViewMemory snap = app_->snapshot_current_view();
    const int wanted_idx = tab_index_for_kind(snap.kind, snap.collection_kind);
    if (!has_last_sidebar_tab_ || wanted_idx != last_sidebar_tab_) {
        has_last_sidebar_tab_ = true;
        last_sidebar_tab_ = wanted_idx;
        const SidebarTab wanted = static_cast<SidebarTab>(wanted_idx);
        if (sidebar_.tab() != wanted) {
            sidebar_playlist_anchor_valid_ = false;
            sidebar_folder_anchor_path_.clear();
        }
        sidebar_.set_tab(wanted);
    }
    sidebar_.set_roots(app_->settings().library_roots);
    sidebar_.set_counts(app_->library_count());
    std::vector<std::wstring> names;
    std::vector<size_t> counts;
    std::vector<std::wstring> art_paths;
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    names.reserve(playlists.size());
    counts.reserve(playlists.size());
    art_paths.reserve(playlists.size());
    int liked_local_index = -1;
    for (const SavedPlaylist& playlist : playlists) {
        if (liked_local_index < 0 && text_fold_equals(playlist.name, kLikedSongsName))
            liked_local_index = static_cast<int>(names.size());
        names.push_back(playlist.name);
        counts.push_back(playlist.tracks.size());
        art_paths.push_back(playlist.tracks.empty() ? std::wstring()
                                                    : playlist.tracks.front().path);
    }
    sidebar_.set_playlists(names, counts, art_paths, liked_local_index);
    {
        std::vector<std::wstring> radio_names;
        std::vector<std::wstring> radio_formats;
        const std::vector<Track>& defaults = app_->radio_default_tracks();
        radio_names.reserve(defaults.size());
        radio_formats.reserve(defaults.size());
        for (const Track& track : defaults) {
            radio_names.push_back(track.title);
            radio_formats.push_back(track.format_ext);
        }
        // Catalog subgroups in display order: countries first
        // (Argentina, USA, Germany, Netherlands, Russia, England), then
        // the genre categories. Starts are flat indices into defaults
        // (the catalog order App built the tracks from).
        std::vector<std::wstring> group_names;
        std::vector<size_t> group_starts;
        std::vector<size_t> group_counts;
        const RadioCatalogSidebarOrder order = radio_catalog_sidebar_order();
        const int country_count = static_cast<int>(order.country_count);
        {
            const std::vector<RadioCategory>& catalog = radio_catalog();
            std::vector<size_t> starts(catalog.size(), 0);
            size_t flat = 0;
            for (size_t i = 0; i < catalog.size(); ++i) {
                starts[i] = flat;
                flat += catalog[i].stations.size();
            }
            for (const size_t i : order.indices) {
                if (i >= catalog.size())
                    continue;
                group_names.push_back(catalog[i].name);
                group_starts.push_back(starts[i]);
                group_counts.push_back(catalog[i].stations.size());
            }
        }
        sidebar_.set_radio_counts(app_->radio_default_count(), app_->radio_user_count(),
                                  radio_names, radio_formats, group_names,
                                  group_starts, group_counts, country_count);
    }
    {
        const std::vector<YouTubePlaylist>& youtube = app_->youtube_playlists();
        std::vector<std::wstring> yt_names;
        std::vector<size_t> yt_counts;
        std::vector<std::wstring> yt_art_paths;
        yt_names.reserve(youtube.size());
        yt_counts.reserve(youtube.size());
        yt_art_paths.reserve(youtube.size());
        int liked_yt_index = -1;
        int hidden_yt_index = -1;
        std::vector<int> mtv_yt_indices;
        std::vector<int> tatw_yt_indices;
        std::vector<int> numetal_yt_indices;
        std::vector<int> pop_yt_indices;
        std::vector<int> dnb_yt_indices;
        std::vector<int> liquid_yt_indices;
        for (const YouTubePlaylist& playlist : youtube) {
            if (liked_yt_index < 0 && playlist.id == kYouTubeLikedPlaylistId)
                liked_yt_index = static_cast<int>(yt_names.size());
            if (hidden_yt_index < 0 && playlist.id == kYouTubeLegacyFavsPlaylistId)
                hidden_yt_index = static_cast<int>(yt_names.size());
            if (is_default_youtube_playlist_id(playlist.id))
                mtv_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_tatw_playlist_id(playlist.id))
                tatw_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_numetal_playlist_id(playlist.id))
                numetal_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_pop_playlist_id(playlist.id))
                pop_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_dnb_playlist_id(playlist.id))
                dnb_yt_indices.push_back(static_cast<int>(yt_names.size()));
            if (is_liquid_playlist_id(playlist.id))
                liquid_yt_indices.push_back(static_cast<int>(yt_names.size()));
            yt_names.push_back(playlist.title);
            yt_counts.push_back(playlist.entries.size());
            if (playlist.id.rfind(L"OLAK", 0) == 0) {
                yt_art_paths.push_back(youtube_playlist_thumb_path(playlist.id));
            } else if (!playlist.entries.empty()) {
                yt_art_paths.push_back(youtube_track_path(playlist.entries.front().id));
            } else {
                yt_art_paths.push_back(std::wstring());
            }
        }
        sidebar_.set_youtube_playlists(yt_names, yt_counts, yt_art_paths,
                                       liked_yt_index, mtv_yt_indices,
                                       tatw_yt_indices, numetal_yt_indices,
                                       pop_yt_indices, dnb_yt_indices, liquid_yt_indices, hidden_yt_index);
    }
    {
        // RECENT shows merged newest-first entries (labels resolved
        // here; sidebar rows keep source+index into the stored lists).
        auto to_entries = [this](const std::vector<RecentSearchItem>& items) {
            std::vector<SidebarRecentEntry> out;
            out.reserve(items.size());
            for (const RecentSearchItem& item : items) {
                SidebarRecentEntry entry;
                entry.source = item.source;
                entry.index = item.index;
                entry.label = app_->last_search_label(item.source, item.index);
                out.push_back(std::move(entry));
            }
            return out;
        };
        sidebar_.set_recent_searches(
            to_entries(merge_recent_searches(app_->last_youtube_song_searches(), 0,
                                             app_->last_youtube_playlist_searches(), 1, 5)),
            to_entries(merge_recent_searches(app_->last_radio_searches(), 2, {}, 2, 5)));
    }
    // The playlist Shift-range anchor is index-based (in this class); a
    // replaced list makes it point at a different playlist — invalidate it
    // here, where the sidebar already clears the multi-selection itself.
    const int lists_changed = sidebar_.consume_playlist_lists_changed();
    if (sidebar_playlist_anchor_valid_ &&
        (((lists_changed & 1) != 0 && !sidebar_playlist_anchor_youtube_) ||
         ((lists_changed & 2) != 0 && sidebar_playlist_anchor_youtube_))) {
        sidebar_playlist_anchor_valid_ = false;
    }
    sidebar_.set_selection(current_sidebar_selection());
    if (sidebar_.set_playing_source(current_playing_source()) && hwnd_ &&
        rc_sidebar_.right > rc_sidebar_.left) {
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
    }
    // Persistent "playing from" marker follows the loaded queue's
    // origin collection, independent of the current selection.
    sidebar_.set_queue_origin(app_->queue_origin_selection(),
                              should_show_queue_origin(app_->has_queue_origin(),
                                                       app_->queue_count()));
}

// ---------------------------------------------------------------------------
// Selection helpers
// ---------------------------------------------------------------------------

void MainWindow::reveal_playlist_track(int queue_row)
{
    if (!app_ || queue_row < 0)
        return;
    playlist_.reveal_queue_row(queue_row, app_->queue_count());
    invalidate_playlist();
}

void MainWindow::reveal_youtube_favs_path(int playlist_index)
{
    if (!app_ || playlist_index < 0 ||
        playlist_index >= static_cast<int>(app_->youtube_playlists().size()))
        return;
    const std::wstring& id =
        app_->youtube_playlists()[static_cast<size_t>(playlist_index)].id;
    int group = -1;
    if (is_default_youtube_playlist_id(id))
        group = 0;
    else if (is_tatw_playlist_id(id))
        group = 1;
    else if (is_numetal_playlist_id(id))
        group = 2;
    else if (is_pop_playlist_id(id))
        group = 3;
    else if (is_dnb_playlist_id(id))
        group = 4;
    else if (is_liquid_playlist_id(id))
        group = 5;
    if (group < 0)
        return;
    sidebar_.expand_youtube_favs_group(group);
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::reveal_radio_favs()
{
    sidebar_.expand_radio_favs();
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::reveal_queue_origin()
{
    if (!app_)
        return;
    const SidebarSelection sel = app_->queue_origin_selection();
    switch (sel.kind) {
    case SidebarSelection::Playlist:
        if (!sidebar_.is_section_expanded(SidebarSection::Playlists))
            sidebar_.toggle_section(SidebarSection::Playlists);
        break;
    case SidebarSelection::YouTubePlaylist: {
        const int idx = static_cast<int>(sel.youtube);
        const std::wstring& id =
            idx >= 0 && static_cast<size_t>(idx) < app_->youtube_playlists().size()
                ? app_->youtube_playlists()[static_cast<size_t>(idx)].id
                : std::wstring();
        const bool in_favs = is_default_youtube_playlist_id(id) ||
                             is_tatw_playlist_id(id) || is_numetal_playlist_id(id) ||
                             is_pop_playlist_id(id) || is_dnb_playlist_id(id) ||
                             is_liquid_playlist_id(id);
        if (in_favs)
            reveal_youtube_favs_path(idx);
        else if (!sidebar_.is_section_expanded(SidebarSection::MyYouTube))
            sidebar_.toggle_section(SidebarSection::MyYouTube);
        break;
    }
    case SidebarSelection::RadioDefault:
        if (!app_->radio_view_group_name().empty())
            sidebar_.expand_radio_group(app_->radio_view_group_name());
        else
            reveal_radio_favs();
        break;
    case SidebarSelection::Root:
    case SidebarSelection::Child:
        if (!sidebar_.is_section_expanded(SidebarSection::Folders))
            sidebar_.toggle_section(SidebarSection::Folders);
        sidebar_.set_expanded(sel.root, true);
        break;
    default:
        break;
    }
    sidebar_.ensure_visible();
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

bool MainWindow::go_to_playing_origin()
{
    if (!app_ || !app_->can_go_to_playing_origin())
        return false;
    if (app_->player_mode())
        app_->set_player_mode(false);
    if (!app_->queue_origin_view_is_current() && !app_->restore_queue_origin_view())
        return false;
    reveal_queue_origin();
    // F5c: mark the origin row in the sidebar (when the origin has one) and
    // center it in the sidebar viewport; skip gracefully for transient
    // origins without a sidebar row (search query, preview without saving).
    const SidebarSelection view_sel = current_sidebar_selection();
    sidebar_.set_selection(view_sel);
    bool sidebar_marked = sidebar_.center_selected_row();
    if (!sidebar_marked) {
        const SidebarSelection origin_sel = app_->queue_origin_selection();
        sidebar_.set_selection(origin_sel);
        sidebar_marked = sidebar_.center_selected_row();
        if (!sidebar_marked)
            sidebar_.set_selection(view_sel);
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
    const Track* current =
        app_->radio_active()
            ? app_->current_radio_track()
            : (app_->queue_current_index() >= 0
                   ? app_->queue_track(static_cast<size_t>(app_->queue_current_index()))
                   : nullptr);
    if (current) {
        layout();
        int row = app_->find_visible_row_by_path(current->path);
        if (row < 0 && !app_->radio_active() &&
            app_->current_belongs_to_recommendations()) {
            // Promoting an autoplay recommendation moves it out of the
            // origin collection: show it in the main list together with
            // the following recommendations.
            app_->open_recommended_view();
            layout();
            row = app_->find_visible_row_by_path(current->path);
        }
        const size_t count = app_->row_count();
        if (row >= 0) {
            track_list_.set_selection({ row }, row, row, count);
            track_list_.scroll_to_show(row, count);
            capture_selection_paths();
        }
    }
    if (hwnd_)
        InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void MainWindow::on_roots_changed()
{
    if (!app_ || !hwnd_)
        return;
    sidebar_.set_roots(app_->settings().library_roots);
    on_view_changed(false, true);
}

void MainWindow::on_saved_playlists_changed()
{
    if (!app_ || !hwnd_)
        return;
    layout();
    sync_sidebar();
    sidebar_.ensure_visible();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::sidebar_playlist_protected(bool youtube, size_t index) const
{
    if (!app_)
        return true;
    if (youtube) {
        if (index >= app_->youtube_playlists().size())
            return true;
        return app_->youtube_playlists()[index].id == kYouTubeLikedPlaylistId;
    }
    if (index >= app_->saved_playlists().size())
        return true;
    return text_fold_equals(app_->saved_playlists()[index].name, kLikedSongsName);
}

void MainWindow::clear_sidebar_playlist_selection()
{
    const bool had =
        !sidebar_.playlist_multi_selection(false).empty() ||
        !sidebar_.playlist_multi_selection(true).empty();
    if (sidebar_playlist_anchor_valid_)
        sidebar_playlist_anchor_valid_ = false;
    sidebar_.set_playlist_multi_selection(false, {});
    sidebar_.set_playlist_multi_selection(true, {});
    if (had && hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

std::wstring MainWindow::sidebar_folder_path(const SidebarHit& hit) const
{
    if (hit.kind == SidebarHit::Child)
        return sidebar_.child_path(hit.root, hit.child);
    if (hit.kind == SidebarHit::Root)
        return sidebar_.root_path(hit.root);
    return std::wstring();
}

void MainWindow::clear_sidebar_folder_selection()
{
    sidebar_folder_anchor_path_.clear();
    if (sidebar_.folder_multi_selection().empty())
        return;
    sidebar_.set_folder_multi_selection({});
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

std::vector<std::wstring> MainWindow::sidebar_folder_seed() const
{
    if (!sidebar_.folder_multi_selection().empty())
        return sidebar_.folder_multi_selection();
    // Seed from the REAL open folder path, not the sidebar derivation: when
    // the root is collapsed/unloaded the derivation falls back to Root,
    // which would seed the whole root instead of the folder actually open.
    if (app_) {
        std::wstring view_path;
        if (app_->explorer_mode())
            view_path = app_->explorer_folder();
        else if (app_->view_mode() == ViewMode::Folder)
            view_path = app_->folder_prefix();
        while (!view_path.empty() &&
               (view_path.back() == L'\\' || view_path.back() == L'/'))
            view_path.pop_back();
        if (!view_path.empty())
            return { view_path };
    }
    const SidebarSelection sel = current_sidebar_selection();
    if (sel.kind == SidebarSelection::Root && sel.root < sidebar_.root_count())
        return { sidebar_.root_path(sel.root) };
    if (sel.kind == SidebarSelection::Child && sel.root < sidebar_.root_count() &&
        sel.child < sidebar_.child_count(sel.root))
        return { sidebar_.child_path(sel.root, sel.child) };
    return {};
}

void MainWindow::toggle_sidebar_folder(const std::wstring& path)
{
    std::vector<std::wstring> selection = sidebar_folder_seed();
    bool present = false;
    for (const std::wstring& kept : selection) {
        if (path_equals(kept, path)) {
            present = true;
            break;
        }
    }
    if (present) {
        selection.erase(std::remove_if(selection.begin(), selection.end(),
                                       [&path](const std::wstring& kept) {
                                           return path_equals(kept, path);
                                       }),
                        selection.end());
    } else {
        selection.push_back(path);
    }
    sidebar_.set_folder_multi_selection(selection);
    sidebar_folder_anchor_path_ = path;
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::select_sidebar_folder_range(const std::wstring& anchor,
                                             const std::wstring& target, bool additive,
                                             const std::vector<std::wstring>& base)
{
    const std::vector<std::wstring> ordered = sidebar_.folder_paths_in_order();
    int lo = -1;
    int hi = -1;
    for (int i = 0; i < static_cast<int>(ordered.size()); ++i) {
        if (path_equals(ordered[static_cast<size_t>(i)], anchor) ||
            path_equals(ordered[static_cast<size_t>(i)], target)) {
            if (lo < 0)
                lo = i;
            hi = i;
        }
    }
    if (lo < 0 || hi < lo)
        return;
    std::vector<std::wstring> selection = additive ? base : std::vector<std::wstring>();
    for (int i = lo; i <= hi; ++i)
        selection.push_back(ordered[static_cast<size_t>(i)]);
    sidebar_.set_folder_multi_selection(selection);
    sidebar_folder_anchor_path_ = anchor;
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

std::vector<std::wstring> MainWindow::selected_sidebar_folder_paths() const
{
    const std::vector<std::wstring>& stored = sidebar_.folder_multi_selection();
    std::vector<std::wstring> out;
    // Tree order first (what the user sees), then any stored paths whose
    // row is currently collapsed/hidden.
    for (const std::wstring& path : sidebar_.folder_paths_in_order()) {
        if (sidebar_.is_folder_multi_selected(path))
            out.push_back(path);
    }
    for (const std::wstring& path : stored) {
        bool listed = false;
        for (const std::wstring& kept : out) {
            if (path_equals(kept, path)) {
                listed = true;
                break;
            }
        }
        if (!listed)
            out.push_back(path);
    }
    return out;
}

std::vector<Track> MainWindow::tracks_for_sidebar_folders(
    const std::vector<std::wstring>& folders) const
{
    std::vector<Track> out;
    if (!app_)
        return out;
    std::vector<std::wstring> seen;
    for (const std::wstring& folder : folders) {
        for (const Track& track : app_->tracks_under_folder(folder)) {
            bool duplicate = false;
            for (const std::wstring& kept : seen) {
                if (path_equals(kept, track.path)) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                seen.push_back(track.path);
                out.push_back(track);
            }
        }
    }
    return out;
}

bool MainWindow::delete_sidebar_playlist_selection()
{
    if (!app_)
        return false;
    const bool youtube = sidebar_.tab() == SidebarTab::YouTube;
    const std::vector<size_t> selection = sidebar_.playlist_multi_selection(youtube);
    if (selection.empty())
        return false;
    confirm_delete_sidebar_playlists(youtube, selection);
    return true;
}

void MainWindow::confirm_delete_sidebar_playlists(bool youtube,
                                                  const std::vector<size_t>& indices)
{
    if (!app_)
        return;
    std::vector<int> targets;
    for (size_t index : indices) {
        if (sidebar_playlist_protected(youtube, index))
            continue;
        const int value = static_cast<int>(index);
        if (std::find(targets.begin(), targets.end(), value) == targets.end())
            targets.push_back(value);
    }
    if (targets.empty())
        return;
    std::wstring title;
    std::wstring message;
    if (targets.size() == 1) {
        const size_t index = static_cast<size_t>(targets.front());
        if (youtube) {
            title = L"Remove Playlist";
            message = L"Remove playlist \"" +
                      app_->youtube_playlists()[index].title +
                      L"\"?\n\nIt will be removed from LightMusic.";
        } else {
            title = L"Delete Playlist";
            message = L"Delete playlist \"" +
                      app_->saved_playlists()[index].name +
                      L"\"?\n\nThe audio files will not be deleted.";
        }
    } else {
        const std::wstring count = std::to_wstring(targets.size());
        if (youtube) {
            title = L"Remove Playlists";
            message = L"Remove " + count +
                      L" playlists?\n\nThey will be removed from LightMusic.";
        } else {
            title = L"Delete Playlists";
            message = L"Delete " + count +
                      L" playlists?\n\nThe audio files will not be deleted.";
        }
    }
    if (!confirm_dialog(hwnd_, app_->theme(), title, message))
        return;
    if (youtube)
        app_->remove_youtube_playlists(targets);
    else
        app_->delete_saved_playlists(targets);
    clear_sidebar_playlist_selection();
}

SidebarRow MainWindow::sidebar_row_from_hit(const SidebarHit& hit) const
{
    SidebarRow row;
    row.last_source = hit.last_source;
    row.fav_group = hit.fav_group;
    row.chevron = hit.chevron;
    switch (hit.kind) {
    case SidebarHit::None: row.kind = SidebarRowKind::None; break;
    case SidebarHit::AllTracks: row.kind = SidebarRowKind::AllTracks; break;
    case SidebarHit::AddFolder: row.kind = SidebarRowKind::AddFolder; break;
    case SidebarHit::LibraryHeader: row.kind = SidebarRowKind::LibraryHeader; break;
    case SidebarHit::MyRadiosHeader: row.kind = SidebarRowKind::MyRadiosHeader; break;
    case SidebarHit::RecentHeader: row.kind = SidebarRowKind::RecentHeader; break;
    case SidebarHit::Root: row.kind = SidebarRowKind::Root; break;
    case SidebarHit::Child: row.kind = SidebarRowKind::Child; break;
    case SidebarHit::CountriesHeader: row.kind = SidebarRowKind::CountriesHeader; break;
    case SidebarHit::CategoriesHeader: row.kind = SidebarRowKind::CategoriesHeader; break;
    case SidebarHit::PlaylistsAdd: row.kind = SidebarRowKind::PlaylistsAdd; break;
    case SidebarHit::PlaylistsHeader: row.kind = SidebarRowKind::PlaylistsHeader; break;
    case SidebarHit::FoldersHeader: row.kind = SidebarRowKind::FoldersHeader; break;
    case SidebarHit::Playlist: row.kind = SidebarRowKind::Playlist; break;
    case SidebarHit::SmartList: row.kind = SidebarRowKind::SmartList; break;
    case SidebarHit::RadioDefault: row.kind = SidebarRowKind::RadioDefault; break;
    case SidebarHit::RadioUser: row.kind = SidebarRowKind::RadioUser; break;
    case SidebarHit::RadioGroupHeader: row.kind = SidebarRowKind::RadioGroupHeader; break;
    case SidebarHit::RadioAdd: row.kind = SidebarRowKind::RadioAdd; break;
    case SidebarHit::LastSearch: row.kind = SidebarRowKind::LastSearch; break;
    case SidebarHit::LastSearchClear: row.kind = SidebarRowKind::LastSearchClear; break;
    case SidebarHit::YouTubeHeader: row.kind = SidebarRowKind::YouTubeHeader; break;
    case SidebarHit::FavsHeader: row.kind = SidebarRowKind::FavsHeader; break;
    case SidebarHit::FavsGroupHeader: row.kind = SidebarRowKind::FavsGroupHeader; break;
    case SidebarHit::YouTubeAdd: row.kind = SidebarRowKind::YouTubeAdd; break;
    case SidebarHit::YouTubePlaylist: row.kind = SidebarRowKind::YouTubePlaylist; break;
    case SidebarHit::TabLocal: row.kind = SidebarRowKind::TabLocal; break;
    case SidebarHit::TabRadio: row.kind = SidebarRowKind::TabRadio; break;
    case SidebarHit::TabYouTube: row.kind = SidebarRowKind::TabYouTube; break;
    }
    return row;
}

SidebarActionState MainWindow::sidebar_action_state(const SidebarHit& hit) const
{
    SidebarActionState state;
    if (!app_)
        return state;
    state.tab = sidebar_.tab();
    state.shuffle = app_->settings().shuffle;
    state.explorer_mode = app_->explorer_mode();
    state.loading = app_->main_view_loading();
    state.error = !app_->main_view_error().empty();
    const SidebarRow row = sidebar_row_from_hit(hit);
    switch (row.kind) {
    case SidebarRowKind::LibraryHeader:
    case SidebarRowKind::PlaylistsHeader:
    case SidebarRowKind::FoldersHeader:
    case SidebarRowKind::MyRadiosHeader:
    case SidebarRowKind::RecentHeader:
    case SidebarRowKind::CountriesHeader:
    case SidebarRowKind::CategoriesHeader:
    case SidebarRowKind::FavsHeader:
    case SidebarRowKind::FavsGroupHeader:
    case SidebarRowKind::YouTubeHeader:
        state.expanded = sidebar_.is_section_expanded(sidebar_section_for_row(row));
        break;
    case SidebarRowKind::RadioGroupHeader:
        state.expanded = sidebar_.is_radio_group_expanded(hit.fav_group);
        break;
    case SidebarRowKind::Root:
    case SidebarRowKind::Child: {
        state.expanded = sidebar_.is_expanded(hit.root);
        const std::wstring folder = sidebar_folder_path(hit);
        state.folder_clicked_selected =
            !folder.empty() && sidebar_.is_folder_multi_selected(folder);
        state.folder_multi_count =
            static_cast<int>(selected_sidebar_folder_paths().size());
        break;
    }
    case SidebarRowKind::AllTracks: {
        const std::shared_ptr<const std::vector<Track>> snapshot = app_->library_snapshot();
        state.empty = !snapshot || snapshot->empty();
        break;
    }
    case SidebarRowKind::Playlist: {
        const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
        if (hit.playlist < playlists.size()) {
            state.empty = playlists[hit.playlist].tracks.empty();
            state.is_liked = text_fold_equals(playlists[hit.playlist].name, kLikedSongsName);
        }
        state.protected_row = sidebar_playlist_protected(false, hit.playlist);
        const std::vector<size_t>& selection = sidebar_.playlist_multi_selection(false);
        state.playlist_multi_count = static_cast<int>(selection.size());
        state.playlist_clicked_selected =
            !state.protected_row &&
            std::find(selection.begin(), selection.end(), hit.playlist) != selection.end();
        break;
    }
    case SidebarRowKind::YouTubePlaylist: {
        const std::vector<YouTubePlaylist>& playlists = app_->youtube_playlists();
        if (hit.youtube < playlists.size()) {
            state.empty = playlists[hit.youtube].entries.empty();
            state.is_liked = playlists[hit.youtube].id == kYouTubeLikedPlaylistId;
            state.local_youtube = is_youtube_local_playlist_id(playlists[hit.youtube].id);
        }
        state.protected_row = sidebar_playlist_protected(true, hit.youtube);
        const std::vector<size_t>& selection = sidebar_.playlist_multi_selection(true);
        state.playlist_multi_count = static_cast<int>(selection.size());
        state.playlist_clicked_selected =
            !state.protected_row &&
            std::find(selection.begin(), selection.end(), hit.youtube) != selection.end();
        break;
    }
    case SidebarRowKind::LastSearch:
        state.recent = app_->recent_search_state(hit.last_source, hit.last_index);
        break;
    default:
        break;
    }
    return state;
}

void MainWindow::open_sidebar_row(const SidebarHit& hit, const SidebarAction& action)
{
    if (!app_)
        return;
    playlist_active_ = false;
    switch (action.open) {
    case SidebarOpen::AllTracks:
        if (app_->explorer_mode())
            app_->set_explorer_view(false);
        app_->set_view_all();
        break;
    case SidebarOpen::SavedPlaylist:
        app_->open_saved_playlist(static_cast<int>(hit.playlist));
        break;
    case SidebarOpen::FolderView:
        if (hit.kind == SidebarHit::Root) {
            app_->set_view_folder(static_cast<int64_t>(hit.root),
                                  prefixed_dir(sidebar_.root_path(hit.root)),
                                  sidebar_.root_name(hit.root));
        } else if (hit.kind == SidebarHit::Child) {
            app_->set_view_folder(static_cast<int64_t>(hit.root),
                                  prefixed_dir(sidebar_.child_path(hit.root, hit.child)),
                                  sidebar_.child_name(hit.root, hit.child));
        }
        break;
    case SidebarOpen::ExplorerOpenRoot:
        app_->explorer_open_root(hit.root);
        break;
    case SidebarOpen::ExplorerEnterChild:
        app_->explorer_enter_folder(sidebar_.child_path(hit.root, hit.child));
        break;
    case SidebarOpen::RadioUser:
        app_->open_user_radios();
        break;
    case SidebarOpen::YouTubePlaylist:
        app_->open_youtube_playlist(static_cast<int>(hit.youtube));
        break;
    case SidebarOpen::LastSearchFocus:
        app_->open_last_search(hit.last_source, hit.last_index);
        if (action.focus_search)
            set_search_focus(true);
        break;
    case SidebarOpen::SmartList:
        app_->open_smart_list(hit.smart_kind);
        break;
    case SidebarOpen::RadioGroup:
        app_->open_radio_group_by_index(hit.fav_group);
        break;
    case SidebarOpen::None:
    default:
        break;
    }
}

void MainWindow::play_sidebar_row_all(const SidebarHit& hit, const SidebarAction& action)
{
    if (!app_)
        return;
    switch (action.play) {
    case SidebarPlay::None:
        return;
    case SidebarPlay::AllTracksStart: {
        const std::shared_ptr<const std::vector<Track>> snapshot = app_->library_snapshot();
        SidebarActionState post;
        post.empty = !snapshot || snapshot->empty();
        if (!sidebar_play_ready(action, post) || !snapshot)
            break;
        TabViewMemory origin;
        origin.kind = TabViewKind::AllTracks;
        origin.title = L"All Tracks";
        const int start = action.shuffle_random_start && snapshot->size() > 1
                              ? app_->random_start_index(static_cast<int>(snapshot->size()))
                              : 0;
        app_->play_tracks(*snapshot, start, &origin);
        break;
    }
    case SidebarPlay::AllTracksMenuStartZero: {
        const std::shared_ptr<const std::vector<Track>> snapshot = app_->library_snapshot();
        SidebarActionState post;
        post.empty = !snapshot || snapshot->empty();
        if (!sidebar_play_ready(action, post) || !snapshot)
            break;
        TabViewMemory origin;
        origin.kind = TabViewKind::AllTracks;
        origin.title = L"All Tracks";
        app_->play_tracks(*snapshot, 0, &origin);
        break;
    }
    case SidebarPlay::SavedPlaylistStart: {
        app_->open_saved_playlist(static_cast<int>(hit.playlist));
        const int count = static_cast<int>(app_->row_count());
        SidebarActionState post;
        post.empty = count == 0;
        if (!sidebar_play_ready(action, post))
            break;
        const int start = action.shuffle_random_start && count > 1
                              ? app_->random_start_index(count)
                              : 0;
        app_->play_visible_rows({ start }, start);
        break;
    }
    case SidebarPlay::SavedPlaylistMenuStartZero:
        app_->play_saved_playlist(static_cast<int>(hit.playlist));
        break;
    case SidebarPlay::FolderRecursive:
        if (hit.kind == SidebarHit::Root)
            app_->play_folder(sidebar_.root_path(hit.root));
        else if (hit.kind == SidebarHit::Child)
            app_->play_folder(sidebar_.child_path(hit.root, hit.child));
        break;
    case SidebarPlay::FolderMultiMenuStartZero: {
        std::vector<Track> tracks =
            tracks_for_sidebar_folders(selected_sidebar_folder_paths());
        SidebarActionState post;
        post.empty = tracks.empty();
        if (sidebar_play_ready(action, post))
            app_->play_tracks(std::move(tracks), 0);
        break;
    }
    case SidebarPlay::LikedRadios:
        app_->play_liked_radios();
        break;
    case SidebarPlay::YouTubePlaylistStart: {
        app_->open_youtube_playlist(static_cast<int>(hit.youtube));
        const int count = static_cast<int>(app_->row_count());
        SidebarActionState post;
        post.loading = app_->main_view_loading();
        post.error = !app_->main_view_error().empty();
        post.empty = count == 0;
        if (!sidebar_play_ready(action, post))
            break;
        const int start = action.shuffle_random_start && count > 1
                              ? app_->random_start_index(count)
                              : 0;
        app_->play_visible_rows({ start }, start);
        break;
    }
    case SidebarPlay::YouTubePlaylistMenuStartZero: {
        SidebarActionState post;
        post.empty = app_->row_count() == 0;
        if (sidebar_play_ready(action, post))
            app_->play_visible_rows({ 0 }, 0);
        break;
    }
    case SidebarPlay::RecentPlay: {
        SidebarActionState post;
        post.recent = app_->recent_search_state(hit.last_source, hit.last_index);
        if (sidebar_play_ready(action, post))
            app_->play_last_search(hit.last_source, hit.last_index);
        break;
    }
    case SidebarPlay::StationGroupCurrentClicked:
        app_->play_radio_station_group(static_cast<int>(hit.root));
        break;
    }
}

void MainWindow::run_sidebar_menu_play(const SidebarHit& hit, const SidebarAction& action)
{
    if (!app_)
        return;
    // Menu Play paths perform their own open (exact same App calls as before:
    // no playlist_active_ reset through open_sidebar_row).
    if (action.open == SidebarOpen::RadioUser)
        app_->open_user_radios();
    else if (action.open == SidebarOpen::YouTubePlaylist)
        app_->open_youtube_playlist(static_cast<int>(hit.youtube));
    play_sidebar_row_all(hit, action);
}

void MainWindow::queue_sidebar_row(const SidebarHit& hit, const SidebarAction& action)
{
    if (!app_)
        return;
    switch (action.queue) {
    case SidebarQueue::None:
        return;
    case SidebarQueue::AllTracks: {
        const std::shared_ptr<const std::vector<Track>> snapshot = app_->library_snapshot();
        if (snapshot && !snapshot->empty())
            app_->add_to_queue_tracks(*snapshot);
        break;
    }
    case SidebarQueue::SavedPlaylist: {
        const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
        if (hit.playlist < playlists.size())
            app_->add_to_queue_tracks(playlists[hit.playlist].tracks);
        break;
    }
    case SidebarQueue::YouTubePlaylist:
        app_->queue_youtube_playlist(static_cast<int>(hit.youtube));
        break;
    case SidebarQueue::Folder:
        app_->add_folder_to_queue(sidebar_folder_path(hit));
        break;
    case SidebarQueue::FolderMulti:
        app_->add_to_queue_tracks(tracks_for_sidebar_folders(selected_sidebar_folder_paths()));
        break;
    case SidebarQueue::Recent:
        app_->queue_last_search(hit.last_source, hit.last_index);
        break;
    }
}

void MainWindow::toggle_sidebar_group(SidebarSection section)
{
    if (!app_)
        return;
    sidebar_.toggle_section(section);
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::expand_collapse_sidebar_row(const SidebarHit& hit, bool expand)
{
    if (!app_)
        return;
    const SidebarRow row = sidebar_row_from_hit(hit);
    const SidebarActionState state = sidebar_action_state(hit);
    const SidebarAction action = resolve_sidebar_action(
        row, expand ? SidebarEvent::KeyRight : SidebarEvent::KeyLeft, state);
    apply_sidebar_expand_collapse(hit, action);
}

void MainWindow::apply_sidebar_expand_collapse(const SidebarHit& hit,
                                               const SidebarAction& action)
{
    if (!app_)
        return;
    switch (action.kind) {
    case SidebarActionKind::ExpandSection:
    case SidebarActionKind::CollapseSection: {
        const bool expand = action.kind == SidebarActionKind::ExpandSection;
        if (sidebar_.is_section_expanded(action.section) != expand)
            sidebar_.toggle_section(action.section);
        break;
    }
    case SidebarActionKind::ExpandRadioGroup:
    case SidebarActionKind::CollapseRadioGroup: {
        const bool expand = action.kind == SidebarActionKind::ExpandRadioGroup;
        if (sidebar_.is_radio_group_expanded(hit.fav_group) != expand)
            sidebar_.toggle_radio_group(hit.fav_group);
        break;
    }
    case SidebarActionKind::ExpandFolder:
    case SidebarActionKind::CollapseFolder: {
        const bool expand = action.kind == SidebarActionKind::ExpandFolder;
        if (sidebar_.is_expanded(hit.root) != expand)
            sidebar_.set_expanded(hit.root, expand);
        break;
    }
    case SidebarActionKind::CollapseParentFolder:
        if (sidebar_.is_expanded(hit.root))
            sidebar_.set_expanded(hit.root, false);
        break;
    default:
        return;
    }
    if (hwnd_)
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
}

void MainWindow::apply_sidebar_action(const SidebarHit& hit, const SidebarAction& action)
{
    if (!app_)
        return;
    if (action.cancel_pending)
        app_->cancel_pending_sidebar_play();
    switch (action.kind) {
    case SidebarActionKind::None:
    case SidebarActionKind::Consume:
        return;
    case SidebarActionKind::ToggleSection:
        toggle_sidebar_group(action.section);
        return;
    case SidebarActionKind::ToggleRadioGroup:
        sidebar_.toggle_radio_group(hit.fav_group);
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        return;
    case SidebarActionKind::ToggleFolder:
        if (hit.root < sidebar_.root_count()) {
            sidebar_.toggle_expanded(hit.root);
            if (hwnd_)
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        }
        return;
    case SidebarActionKind::ActivateRow:
        if (action.open != SidebarOpen::None)
            open_sidebar_row(hit, action);
        if (action.play != SidebarPlay::None)
            play_sidebar_row_all(hit, action);
        return;
    case SidebarActionKind::SelectStation:
    case SidebarActionKind::SelectAndPlayStation:
        // Click selects the station row only; main view, scroll, selection,
        // history and playback stay untouched. Double click adds playback.
        active_radio_station_ = static_cast<int>(hit.root);
        {
            SidebarSelection station_sel;
            station_sel.kind = SidebarSelection::RadioDefault;
            station_sel.root = hit.root;
            sidebar_.set_selection(station_sel);
        }
        if (action.kind == SidebarActionKind::SelectAndPlayStation)
            app_->play_radio_station_from_sidebar(static_cast<int>(hit.root));
        if (hwnd_)
            InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        return;
    default:
        return;
    }
}

void MainWindow::activate_sidebar_row(const SidebarHit& hit, bool double_click)
{
    if (!app_)
        return;
    const SidebarRow row = sidebar_row_from_hit(hit);
    const SidebarActionState state = sidebar_action_state(hit);
    const SidebarAction action = resolve_sidebar_action(
        row, double_click ? SidebarEvent::DoubleClick : SidebarEvent::Click, state);
    apply_sidebar_action(hit, action);
}
