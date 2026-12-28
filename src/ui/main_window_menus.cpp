#include "main_window.h"
#include "main_window_internal.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "themed_menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cwchar>

#include "app.h"
#include "format.h"
#include "playlist_picker.h"
#include "playlist_prompt.h"
#include "playlist_store.h"
#include "text_fold.h"

namespace {

constexpr int kMenuNewPlaylist = 100;
constexpr int kMenuNewYouTubePlaylist = 101;
constexpr int kMenuPlaylistBase = 200;
constexpr int kMenuYouTubePlaylistBase = 300;
constexpr int kMaxPlaylistMenuEntries = 700;

int shown_playlist_count(const std::vector<SavedPlaylist>& playlists)
{
    return static_cast<int>(
        std::min(playlists.size(), static_cast<size_t>(kMaxPlaylistMenuEntries)));
}

bool is_add_to_playlist_command(int cmd, const std::vector<SavedPlaylist>& playlists)
{
    return cmd >= kMenuPlaylistBase && cmd < kMenuPlaylistBase + shown_playlist_count(playlists);
}

// Shared "Add to Playlist" submenu used by every track/folder/group menu so the
// wording, ordering and playlist list stay identical across the app.
ThemedMenuSpec make_add_to_playlist_spec(const std::vector<SavedPlaylist>& playlists)
{
    ThemedMenuSpec spec;
    spec.text = L"Add to Playlist";
    const int shown = shown_playlist_count(playlists);
    for (int i = 0; i < shown; ++i) {
        ThemedMenuSpec sub;
        sub.text = playlists[static_cast<size_t>(i)].name;
        sub.id = kMenuPlaylistBase + i;
        spec.submenu.push_back(std::move(sub));
    }
    if (shown > 0)
        spec.submenu.push_back(ThemedMenuSpec{ L"", 0, true });
    spec.submenu.push_back(ThemedMenuSpec{ L"New Playlist...", kMenuNewPlaylist });
    return spec;
}

int shown_youtube_playlist_count(const std::vector<YouTubePlaylist>& playlists)
{
    return static_cast<int>(
        std::min(playlists.size(), static_cast<size_t>(kMaxPlaylistMenuEntries)));
}

bool is_add_to_youtube_playlist_command(int cmd,
                                        const std::vector<YouTubePlaylist>& playlists)
{
    return cmd >= kMenuYouTubePlaylistBase &&
           cmd < kMenuYouTubePlaylistBase + shown_youtube_playlist_count(playlists);
}

ThemedMenuSpec make_add_to_youtube_playlist_spec(
    const std::vector<YouTubePlaylist>& playlists)
{
    ThemedMenuSpec spec;
    spec.text = L"Add to YouTube Playlist";
    const int shown = shown_youtube_playlist_count(playlists);
    for (int i = 0; i < shown; ++i) {
        ThemedMenuSpec sub;
        sub.text = playlists[static_cast<size_t>(i)].title;
        sub.id = kMenuYouTubePlaylistBase + i;
        spec.submenu.push_back(std::move(sub));
    }
    if (shown > 0)
        spec.submenu.push_back(ThemedMenuSpec{ L"", 0, true });
    spec.submenu.push_back(ThemedMenuSpec{ L"New Playlist...", kMenuNewYouTubePlaylist });
    return spec;
}

// Appends one non-empty spec group to a menu spec list, inserting a single
// separator before it when the menu already has items (never leading,
// trailing or doubled separators).
void append_menu_group(std::vector<ThemedMenuSpec>& specs,
                       std::vector<ThemedMenuSpec> group)
{
    if (group.empty())
        return;
    if (!specs.empty())
        specs.push_back({ L"", 0, true });
    specs.insert(specs.end(), std::make_move_iterator(group.begin()),
                 std::make_move_iterator(group.end()));
}

// Builds a single-level submenu spec (e.g. "Go to ▸", "Share ▸").
ThemedMenuSpec make_submenu_spec(const wchar_t* label,
                                 std::vector<ThemedMenuSpec> items)
{
    ThemedMenuSpec spec;
    spec.text = label;
    spec.submenu = std::move(items);
    return spec;
}

void append_liked_group(std::vector<ThemedMenuSpec>& specs, bool liked,
                        ThemedMenuSpec add_spec, int liked_cmd)
{
    std::vector<ThemedMenuSpec> group = {
        { liked ? L"Remove from Liked Songs" : L"Add to Liked Songs", liked_cmd },
    };
    group.push_back(std::move(add_spec));
    append_menu_group(specs, std::move(group));
}

void append_go_to_group(std::vector<ThemedMenuSpec>& specs, bool local_track,
                        bool can_open_folder, const wchar_t* go_label, int artist_cmd,
                        int album_cmd, int folder_cmd, int origin_cmd)
{
    if (!local_track) {
        if (go_label)
            append_menu_group(specs, { { go_label, origin_cmd } });
        return;
    }
    std::vector<ThemedMenuSpec> go_items = {
        { L"Artist", artist_cmd },
        { L"Album", album_cmd },
    };
    if (can_open_folder)
        go_items.push_back({ L"Folder", folder_cmd });
    std::vector<ThemedMenuSpec> go_group = {
        make_submenu_spec(L"Go to", std::move(go_items)) };
    if (go_label)
        go_group.push_back({ go_label, origin_cmd });
    append_menu_group(specs, std::move(go_group));
}

void append_share_group(std::vector<ThemedMenuSpec>& specs, bool youtube_track,
                        bool local_track, int copy_cmd, int reveal_cmd)
{
    std::vector<ThemedMenuSpec> share_items = {
        { youtube_track ? L"Copy Link" : L"Copy Path", copy_cmd },
    };
    if (local_track)
        share_items.push_back({ L"Reveal in Explorer", reveal_cmd });
    append_menu_group(specs, { make_submenu_spec(L"Share", std::move(share_items)) });
}

} // namespace

void MainWindow::on_rbutton_up(POINT pt)
{
    if (!app_)
        return;
    POINT screen = pt;
    ClientToScreen(hwnd_, &screen);
    if (!point_in(rc_sidebar_, pt)) {
        clear_sidebar_playlist_selection();
        clear_sidebar_folder_selection();
    }

    if (point_in(rc_transport_, pt) && point_in(transport_.now_playing_rect(), pt)) {
        show_now_playing_menu(screen);
        return;
    }
    if (app_->player_mode() && point_in(rc_now_playing_, pt)) {
        show_now_playing_menu(screen);
        return;
    }

    if (point_in(rc_sidebar_, pt)) {
        const SidebarHit hit = sidebar_.hit_test(pt);
        const SidebarRow row = sidebar_row_from_hit(hit);
        const SidebarActionState state = sidebar_action_state(hit);
        const SidebarAction action =
            resolve_sidebar_action(row, SidebarEvent::RightClick, state);
        if (action.right_clear_playlist_multi)
            clear_sidebar_playlist_selection();
        if (action.right_clear_folder_multi)
            clear_sidebar_folder_selection();
        if (action.right_set_folder_single) {
            const std::wstring folder = sidebar_folder_path(hit);
            if (!folder.empty()) {
                sidebar_.set_folder_multi_selection({ folder });
                sidebar_folder_anchor_path_ = folder;
                InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
            }
        }
        if (action.right_set_playlist_anchor) {
            const bool youtube = hit.kind == SidebarHit::YouTubePlaylist;
            sidebar_playlist_anchor_valid_ = true;
            sidebar_playlist_anchor_youtube_ = youtube;
            sidebar_playlist_anchor_index_ = youtube ? hit.youtube : hit.playlist;
        }
        show_sidebar_menu(screen, hit, action);
        return;
    }
    if (playlist_visible() && point_in(rc_playlist_, pt)) {
        if (playlist_.full_mode() && point_in(playlist_.columns_rect(), pt)) {
            show_playlist_column_menu(screen);
            return;
        }
        const size_t count = app_->queue_count();
        const PlaylistHit hit = playlist_.hit_test(pt, count);
        if (hit.kind == PlaylistHit::AutoplayRow) {
            playlist_active_ = true;
            playlist_.set_selected_autoplay(hit.row);
            invalidate_playlist();
            show_autoplay_menu(screen, hit.row);
        } else if (hit.kind == PlaylistHit::Row) {
            playlist_active_ = true;
            if (playlist_.selected() != hit.row)
                playlist_.set_selected(hit.row, count, false);
            invalidate_playlist();
            show_playlist_menu(screen, hit.row);
        }
        return;
    }
    if (point_in(track_list_.header_rect(), pt)) {
        const ViewMode mode = app_->view_mode();
        if (!fixed_columns_view()) {
            if (mode == ViewMode::YouTubePlaylist || mode == ViewMode::YouTubeSearch)
                show_youtube_column_menu(screen);
            else if (mode == ViewMode::Radio || mode == ViewMode::RadioSearch)
                show_radio_column_menu(screen);
            else
                show_column_menu(screen);
        }
        return;
    }
    if (point_in(track_list_.bounds(), pt)) {
        const TrackListHit hit = track_list_.hit_test(pt, app_->row_count());
        if (hit.kind == TrackListHit::Row) {
            playlist_active_ = false;
            if (!track_list_.is_selected(hit.row))
                select_row(hit.row, false);
            if (app_->view_mode() == ViewMode::SmartList) {
                const SmartGroup& group =
                    app_->smart_list_group(static_cast<size_t>(hit.row));
                show_smart_group_menu(screen, app_->smart_view_kind(), group.name,
                                      group.artist);
            } else if (app_->view_mode() == ViewMode::CollectionList) {
                const CollectionEntry& entry =
                    app_->list_entry(static_cast<size_t>(hit.row));
                switch (app_->collection_kind()) {
                case CollectionKind::FavGroupPlaylists:
                case CollectionKind::YTSavedPlaylists:
                    show_youtube_playlist_menu(screen, entry.action_id);
                    break;
                case CollectionKind::LocalSavedPlaylists:
                    show_saved_playlist_row_menu(screen, entry.action_id);
                    break;
                case CollectionKind::RecentYT:
                    show_recent_search_menu(screen, entry.action_id,
                                            static_cast<size_t>(entry.action_index));
                    break;
                case CollectionKind::RecentRadio:
                    show_recent_search_menu(screen, 2,
                                            static_cast<size_t>(entry.action_index));
                    break;
                default:
                    break; // group lists have no row menu
                }
            } else if (app_->view_mode() == ViewMode::Radio ||
                app_->view_mode() == ViewMode::RadioSearch) {
                show_radio_row_menu(screen, hit.row);
            } else if (app_->explorer_mode()) {
                const ExplorerEntry& entry = app_->explorer_entry(static_cast<size_t>(hit.row));
                if (entry.is_folder)
                    show_explorer_folder_menu(screen, hit.row);
                else
                    show_track_menu(screen, hit.row);
            } else {
                show_track_menu(screen, hit.row);
            }
        }
    }
}

void MainWindow::show_explorer_folder_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    if (row < 0 || static_cast<size_t>(row) >= app_->explorer_entries().size())
        return;
    const ExplorerEntry entry = app_->explorer_entries()[static_cast<size_t>(row)];

    enum {
        CMD_OPEN = 1,
        CMD_PLAY_ALL,
        CMD_REVEAL,
        CMD_COPY_PATH,
        CMD_ADD_QUEUE_FOLDER,
    };
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Open", CMD_OPEN },
                        { L"Play All", CMD_PLAY_ALL },
                        { L"Add to Queue", CMD_ADD_QUEUE_FOLDER } });
    append_menu_group(specs, { make_add_to_playlist_spec(playlists) });
    append_menu_group(specs,
                      { make_submenu_spec(L"Share",
                                          { { L"Copy Path", CMD_COPY_PATH },
                                            { L"Reveal in Explorer", CMD_REVEAL } }) });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    switch (cmd) {
    case CMD_OPEN:
        app_->explorer_enter_folder(entry.full_path);
        break;
    case CMD_PLAY_ALL:
        app_->explorer_play_all(entry.full_path);
        break;
    case CMD_REVEAL:
        app_->reveal_in_explorer(entry.full_path);
        break;
    case CMD_COPY_PATH:
        app_->copy_to_clipboard(entry.full_path);
        break;
    case CMD_ADD_QUEUE_FOLDER:
        app_->add_folder_to_queue(entry.full_path);
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_folder_to_saved_playlist(index, entry.full_path);
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists))
            app_->add_folder_to_saved_playlist(cmd - kMenuPlaylistBase, entry.full_path);
        break;
    }
}

void MainWindow::show_radio_row_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->visible_track(row);
    if (!track)
        return;
    const Track copy = *track;
    const bool liked = app_->is_track_liked(copy);
    enum { CMD_PLAY = 1, CMD_COPY_URL, CMD_REMOVE, CMD_ADD_USER };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs, { { L"Play", CMD_PLAY } });
    append_menu_group(specs,
                      { { liked ? L"Remove from Liked Radios" : L"Add to Liked Radios",
                          liked ? CMD_REMOVE : CMD_ADD_USER } });
    append_menu_group(specs,
                      { make_submenu_spec(L"Share",
                                          { { L"Copy Stream URL", CMD_COPY_URL } }) });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    switch (cmd) {
    case CMD_PLAY:
        app_->play_visible_row(row);
        break;
    case CMD_COPY_URL:
        app_->copy_to_clipboard(copy.path);
        break;
    case CMD_REMOVE:
        app_->remove_user_radio(copy.path);
        break;
    case CMD_ADD_USER: {
        std::wstring error;
        if (!app_->add_radio_to_liked_songs(copy, &error) && !error.empty())
            app_->report_status_error(error);
        break;
    }
    default:
        break;
    }
}

void MainWindow::show_now_playing_menu(POINT screen_pt)
{
    if (!app_)
        return;
    const Track* current = current_playback_track();
    if (!current)
        return;
    const Track copy = *current;
    const bool youtube_track = is_youtube_track_path(copy.path);
    const std::wstring lower_path = to_lower_ascii(copy.path);
    const bool radio_track =
        !youtube_track && (lower_path.rfind(L"http://", 0) == 0 ||
                           lower_path.rfind(L"https://", 0) == 0);
    const bool local_track = !youtube_track && !radio_track;
    const bool can_open_folder = app_->can_open_track_folder(copy.path);
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();
    enum {
        CMD_PLAY = 1,
        CMD_PLAY_NEXT,
        CMD_ADD_QUEUE,
        CMD_ADD_LIKED,
        CMD_GO_ARTIST,
        CMD_GO_ALBUM,
        CMD_OPEN_FOLDER,
        CMD_COPY,
        CMD_REVEAL,
        CMD_GO_ORIGIN
    };
    const bool now_liked = app_->is_track_liked(copy);
    const wchar_t* go_label = app_->go_to_playing_origin_label();
    std::vector<ThemedMenuSpec> specs;
    if (radio_track) {
        // Radio current item: the radio menu (no queue/play-next for stations).
        append_menu_group(specs, { { L"Play", CMD_PLAY } });
        append_menu_group(specs,
                          { { now_liked ? L"Remove from Liked Radios"
                                        : L"Add to Liked Radios",
                              CMD_ADD_LIKED } });
        if (go_label)
            append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Stream URL", CMD_COPY } }) });
    } else {
        append_menu_group(specs,
                          { { L"Play", CMD_PLAY },
                            { L"Play Next", CMD_PLAY_NEXT },
                            { L"Add to Queue", CMD_ADD_QUEUE } });
        append_liked_group(specs, now_liked,
                           youtube_track
                               ? make_add_to_youtube_playlist_spec(youtube_playlists)
                               : make_add_to_playlist_spec(playlists),
                           CMD_ADD_LIKED);
        append_go_to_group(specs, local_track, can_open_folder, go_label, CMD_GO_ARTIST,
                           CMD_GO_ALBUM, CMD_OPEN_FOLDER, CMD_GO_ORIGIN);
        append_share_group(specs, youtube_track, local_track, CMD_COPY, CMD_REVEAL);
    }

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    switch (cmd) {
    case CMD_PLAY:
        if (radio_track) {
            if (app_->radio_group_queue() && app_->queue_current_index() >= 0)
                app_->play_queue_row(app_->queue_current_index());
            else
                app_->play_radio_station(copy);
        } else if (app_->queue_current_index() >= 0) {
            app_->play_queue_row(app_->queue_current_index());
        }
        break;
    case CMD_PLAY_NEXT:
        if (!radio_track)
            app_->play_next_tracks({ copy });
        break;
    case CMD_ADD_LIKED:
        app_->toggle_track_liked_songs(copy);
        break;
    case CMD_ADD_QUEUE:
        if (!radio_track)
            app_->add_to_queue_tracks({ copy });
        break;
    case CMD_GO_ARTIST:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_artist(copy);
        }
        break;
    case CMD_GO_ALBUM:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_album(copy);
        }
        break;
    case CMD_OPEN_FOLDER:
        if (local_track && can_open_folder) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_folder(copy.path);
        }
        break;
    case CMD_COPY:
        if (youtube_track)
            app_->copy_to_clipboard(
                youtube_watch_url(youtube_video_id_from_path(copy.path)));
        else
            app_->copy_to_clipboard(copy.path);
        break;
    case CMD_REVEAL:
        if (local_track)
            app_->reveal_in_explorer(copy.path);
        break;
    case CMD_GO_ORIGIN:
        go_to_playing_origin();
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, std::vector<Track>{ copy });
        break;
    }
    case kMenuNewYouTubePlaylist: {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists))
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase,
                                               std::vector<Track>{ copy });
        else if (is_add_to_youtube_playlist_command(cmd, youtube_playlists))
            app_->add_tracks_to_youtube_playlist(cmd - kMenuYouTubePlaylistBase,
                                                 std::vector<Track>{ copy });
        break;
    }
}

void MainWindow::show_track_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->visible_track(row);
    if (!track)
        return;
    const Track copy = *track;
    auto action_tracks = [this, &copy]() {
        std::vector<Track> tracks = selected_visible_tracks();
        if (tracks.empty())
            tracks.push_back(copy);
        return tracks;
    };
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();
    if (app_->view_mode() == ViewMode::YouTubeSearch) {
        if (app_->youtube_search_songs()) {
            enum {
                CMD_PLAY = 1,
                CMD_PLAY_NEXT,
                CMD_ADD_QUEUE,
                CMD_ADD_LIKED,
                CMD_COPY_LINK,
            };
            const bool yt_liked = app_->is_track_liked(copy);
            std::vector<ThemedMenuSpec> specs;
            {
                std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
                if (app_->queue_count() > 0 || app_->radio_active())
                    play_group.push_back({ L"Play Next", CMD_PLAY_NEXT });
                play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
                append_menu_group(specs, std::move(play_group));
            }
            append_menu_group(specs,
                              { { yt_liked ? L"Remove from Liked Songs"
                                           : L"Add to Liked Songs",
                                  CMD_ADD_LIKED },
                                make_add_to_youtube_playlist_spec(youtube_playlists) });
            append_menu_group(specs,
                              { make_submenu_spec(L"Share",
                                                  { { L"Copy Link", CMD_COPY_LINK } }) });
            const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
            switch (cmd) {
            case CMD_PLAY: {
                const std::vector<int> selected = track_list_.selected_rows();
                if (selected.size() > 1 &&
                    std::find(selected.begin(), selected.end(), row) != selected.end()) {
                    app_->play_visible_rows(selected, row);
                } else {
                    app_->play_visible_rows({ row }, row);
                }
                break;
            }
            case CMD_PLAY_NEXT:
                app_->play_next_tracks(action_tracks());
                break;
            case CMD_ADD_QUEUE:
                app_->add_to_queue_tracks(action_tracks());
                break;
            case CMD_ADD_LIKED:
                if (yt_liked) {
                    for (const Track& t : action_tracks())
                        app_->remove_track_from_liked_songs(t);
                } else {
                    app_->add_tracks_to_liked_songs(action_tracks());
                }
                break;
            case kMenuNewYouTubePlaylist: {
                const int index = prompt_create_youtube_playlist();
                if (index >= 0)
                    app_->add_tracks_to_youtube_playlist(index, action_tracks());
                break;
            }
            case CMD_COPY_LINK: {
                const std::wstring link =
                    youtube_watch_url(youtube_video_id_from_path(copy.path));
                app_->copy_to_clipboard(link.empty() ? copy.path : link);
                break;
            }
            default:
                if (is_add_to_youtube_playlist_command(cmd, youtube_playlists))
                    app_->add_tracks_to_youtube_playlist(cmd - kMenuYouTubePlaylistBase,
                                                         action_tracks());
                break;
            }
            return;
        }
        enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_SAVE, CMD_COPY_LINK };
        const bool saved = app_->youtube_playlist_index_for_url(copy.path) >= 0;
        std::vector<ThemedMenuSpec> specs;
        {
            std::vector<ThemedMenuSpec> play_group = {
                { L"Play", CMD_PLAY },
                { L"Add to Queue", CMD_ADD_QUEUE },
            };
            if (!saved)
                play_group.push_back({ L"Save Playlist", CMD_SAVE });
            append_menu_group(specs, std::move(play_group));
        }
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Link", CMD_COPY_LINK } }) });
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
        if (cmd == CMD_PLAY)
            app_->play_youtube_search_playlist(row);
        else if (cmd == CMD_ADD_QUEUE)
            app_->queue_youtube_search_playlist(row);
        else if (cmd == CMD_SAVE) {
            std::wstring error;
            if (!app_->add_youtube_playlist(copy.path, &error, false) && !error.empty())
                app_->report_status_error(error);
        } else if (cmd == CMD_COPY_LINK) {
            app_->copy_to_clipboard(copy.path);
        }
        return;
    }
    const bool youtube_track = is_youtube_track_path(copy.path);
    const std::wstring lower_path = to_lower_ascii(copy.path);
    const bool local_track =
        !youtube_track && lower_path.rfind(L"http://", 0) != 0 &&
        lower_path.rfind(L"https://", 0) != 0;
    const bool in_saved_playlist =
        app_->view_mode() == ViewMode::SavedPlaylist && !app_->explorer_mode();
    const bool in_youtube_playlist =
        app_->view_mode() == ViewMode::YouTubePlaylist && !app_->youtube_preview_active();
    const bool in_playlist_view =
        in_saved_playlist ||
        (app_->view_mode() == ViewMode::YouTubePlaylist && !app_->explorer_mode());
    const wchar_t* go_label =
        in_playlist_view ? app_->go_to_playing_origin_label() : nullptr;
    const bool can_open_folder = app_->can_open_track_folder(copy.path);
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();

    enum {
        CMD_PLAY = 1,
        CMD_PLAY_NEXT,
        CMD_ADD_QUEUE,
        CMD_ADD_LIKED,
        CMD_REMOVE_FROM_PLAYLIST,
        CMD_GO_ARTIST,
        CMD_GO_ALBUM,
        CMD_OPEN_FOLDER,
        CMD_COPY_PATH,
        CMD_REVEAL,
        CMD_GO_ORIGIN,
    };

    const bool liked = app_->is_track_liked(copy);
    std::vector<ThemedMenuSpec> specs;
    {
        std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
        if (app_->queue_count() > 0 || app_->radio_active())
            play_group.push_back({ L"Play Next", CMD_PLAY_NEXT });
        play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
        append_menu_group(specs, std::move(play_group));
    }
    append_liked_group(specs, liked,
                       youtube_track
                           ? make_add_to_youtube_playlist_spec(youtube_playlists)
                           : make_add_to_playlist_spec(playlists),
                       CMD_ADD_LIKED);
    append_go_to_group(specs, local_track, can_open_folder, go_label, CMD_GO_ARTIST,
                       CMD_GO_ALBUM, CMD_OPEN_FOLDER, CMD_GO_ORIGIN);
    append_share_group(specs, youtube_track, local_track, CMD_COPY_PATH, CMD_REVEAL);
    if (in_saved_playlist || in_youtube_playlist)
        append_menu_group(specs,
                          { { L"Remove from Playlist", CMD_REMOVE_FROM_PLAYLIST } });

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY: {
        std::vector<int> rows = track_list_.selected_rows();
        if (rows.size() > 1 &&
            std::find(rows.begin(), rows.end(), row) != rows.end()) {
            app_->play_visible_rows(rows, row);
        } else {
            app_->play_visible_rows({ row }, row);
        }
        break;
    }
    case CMD_PLAY_NEXT:
        app_->play_next_tracks(action_tracks());
        break;
    case CMD_ADD_QUEUE:
        app_->add_to_queue_tracks(action_tracks());
        break;
    case CMD_ADD_LIKED:
        if (liked) {
            for (const Track& t : action_tracks())
                app_->remove_track_from_liked_songs(t);
        } else {
            app_->add_tracks_to_liked_songs(action_tracks());
        }
        break;
    case CMD_GO_ARTIST:
        if (local_track)
            app_->open_track_artist(copy);
        break;
    case CMD_GO_ALBUM:
        if (local_track)
            app_->open_track_album(copy);
        break;
    case CMD_OPEN_FOLDER:
        if (can_open_folder)
            app_->open_track_folder(copy.path);
        break;
    case CMD_REMOVE_FROM_PLAYLIST: {
        std::vector<std::wstring> paths;
        for (int r : track_list_.selected_rows()) {
            const std::wstring path = app_->visible_path(r);
            if (!path.empty())
                paths.push_back(path);
        }
        if (paths.empty())
            paths.push_back(copy.path);
        if (in_youtube_playlist)
            app_->remove_tracks_from_youtube_playlist(app_->active_youtube_playlist(), paths);
        else
            app_->remove_tracks_from_current_playlist(paths);
        break;
    }
    case CMD_COPY_PATH: {
        std::wstring text;
        for (int r : track_list_.selected_rows()) {
            const std::wstring path = app_->visible_path(r);
            if (path.empty())
                continue;
            if (!text.empty())
                text += L"\r\n";
            text += youtube_track ? youtube_watch_url(youtube_video_id_from_path(path)) : path;
        }
        if (text.empty())
            text = youtube_track ? youtube_watch_url(youtube_video_id_from_path(copy.path))
                                 : copy.path;
        app_->copy_to_clipboard(text);
        break;
    }
    case CMD_REVEAL: {
        const std::vector<int> rows = track_list_.selected_rows();
        const std::wstring path =
            rows.empty() ? copy.path : app_->visible_path(rows.front());
        app_->reveal_in_explorer(path.empty() ? copy.path : path);
        break;
    }
    case CMD_GO_ORIGIN:
        go_to_playing_origin();
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, action_tracks());
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists)) {
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase, action_tracks());
        } else if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            app_->add_tracks_to_youtube_playlist(cmd - kMenuYouTubePlaylistBase,
                                                 action_tracks());
        } else if (cmd == kMenuNewYouTubePlaylist) {
            const int index = prompt_create_youtube_playlist();
            if (index >= 0)
                app_->add_tracks_to_youtube_playlist(index, action_tracks());
        }
        break;
    }
}

void MainWindow::show_playlist_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->queue_track(static_cast<size_t>(row));
    if (!track)
        return;
    const Track copy = *track;
    const std::wstring path = copy.path;
    const bool youtube_track = is_youtube_track_path(path);
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();

    enum {
        CMD_PLAY = 1,
        CMD_PLAY_NEXT,
        CMD_ADD_QUEUE,
        CMD_ADD_LIKED,
        CMD_REMOVE,
        CMD_COPY_PATH,
        CMD_REVEAL,
        CMD_OPEN_FOLDER,
        CMD_OPEN_ARTIST,
        CMD_OPEN_ALBUM,
        CMD_GO_ORIGIN
    };
    const std::wstring lower_path = to_lower_ascii(path);
    const bool local_track =
        !youtube_track && lower_path.rfind(L"http://", 0) != 0 &&
        lower_path.rfind(L"https://", 0) != 0;
    const bool radio_track =
        !youtube_track && (lower_path.rfind(L"http://", 0) == 0 ||
                           lower_path.rfind(L"https://", 0) == 0);
    const bool can_open_folder = app_->can_open_track_folder(path);
    const bool liked = app_->is_track_liked(copy);
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();
    const wchar_t* go_label = app_->go_to_playing_origin_label();
    std::vector<ThemedMenuSpec> specs;
    if (radio_track) {
        append_menu_group(specs, { { L"Play", CMD_PLAY } });
        append_menu_group(specs,
                          { { liked ? L"Remove from Liked Radios"
                                    : L"Add to Liked Radios",
                              CMD_ADD_LIKED } });
        if (go_label)
            append_menu_group(specs, { { go_label, CMD_GO_ORIGIN } });
        append_menu_group(specs,
                          { make_submenu_spec(
                              L"Share", { { L"Copy Stream URL", CMD_COPY_PATH } }) });
        append_menu_group(specs, { { L"Remove from Queue", CMD_REMOVE } });
    } else {
        // Same track-row menu as its row type (UI 5): Play, Play Next (with a
        // queue target), Add to Queue first; Remove from Queue closes it.
        std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
        if (app_->queue_count() > 0 || app_->radio_active())
            play_group.push_back({ L"Play Next", CMD_PLAY_NEXT });
        play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
        append_menu_group(specs, std::move(play_group));
        append_liked_group(specs, liked,
                           youtube_track
                               ? make_add_to_youtube_playlist_spec(youtube_playlists)
                               : make_add_to_playlist_spec(playlists),
                           CMD_ADD_LIKED);
        append_go_to_group(specs, local_track, can_open_folder, go_label, CMD_OPEN_ARTIST,
                           CMD_OPEN_ALBUM, CMD_OPEN_FOLDER, CMD_GO_ORIGIN);
        append_share_group(specs, youtube_track, local_track, CMD_COPY_PATH, CMD_REVEAL);
        append_menu_group(specs, { { L"Remove from Queue", CMD_REMOVE } });
    }
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_queue_row(row);
        break;
    case CMD_PLAY_NEXT:
        app_->play_next_tracks(std::vector<Track>{ copy });
        break;
    case CMD_ADD_QUEUE:
        app_->add_to_queue_tracks(std::vector<Track>{ copy });
        break;
    case CMD_ADD_LIKED:
        app_->toggle_track_liked_songs(copy);
        break;
    case CMD_OPEN_FOLDER:
        if (can_open_folder) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_folder(path);
        }
        break;
    case CMD_OPEN_ARTIST:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_artist(copy);
        }
        break;
    case CMD_OPEN_ALBUM:
        if (local_track) {
            if (app_->player_mode())
                app_->set_player_mode(false);
            app_->open_track_album(copy);
        }
        break;
    case CMD_REMOVE:
        app_->remove_queue_row(row);
        break;
    case CMD_COPY_PATH:
        app_->copy_to_clipboard(youtube_track
                                    ? youtube_watch_url(youtube_video_id_from_path(path))
                                    : path);
        break;
    case CMD_REVEAL:
        app_->reveal_in_explorer(path);
        break;
    case CMD_GO_ORIGIN:
        go_to_playing_origin();
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, std::vector<Track>{ copy });
        break;
    }
    case kMenuNewYouTubePlaylist: {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists)) {
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase,
                                               std::vector<Track>{ copy });
        } else if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            app_->add_tracks_to_youtube_playlist(cmd - kMenuYouTubePlaylistBase,
                                                 std::vector<Track>{ copy });
        }
        break;
    }
}

void MainWindow::show_autoplay_menu(POINT screen_pt, int row)
{
    if (!app_)
        return;
    const Track* track = app_->autoplay_track_at(static_cast<size_t>(row));
    if (!track)
        return;
    const Track copy = *track;
    const bool liked = app_->is_track_liked(copy);
    const std::vector<YouTubePlaylist>& youtube_playlists = app_->youtube_playlists();

    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_ADD_LIKED, CMD_COPY_LINK, CMD_DISCARD };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs, { { L"Play", CMD_PLAY }, { L"Add to Queue", CMD_ADD_QUEUE } });
    append_liked_group(specs, liked, make_add_to_youtube_playlist_spec(youtube_playlists),
                       CMD_ADD_LIKED);
    append_menu_group(specs,
                      { make_submenu_spec(L"Share", { { L"Copy Link", CMD_COPY_LINK } }) });
    append_menu_group(specs, { { L"Remove from Recommended", CMD_DISCARD } });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_autoplay_row(row);
        break;
    case CMD_ADD_QUEUE:
        app_->promote_autoplay_row(row);
        break;
    case CMD_ADD_LIKED:
        app_->toggle_track_liked_songs(copy);
        break;
    case CMD_COPY_LINK:
        app_->copy_to_clipboard(
            youtube_watch_url(youtube_video_id_from_path(copy.path)));
        break;
    case CMD_DISCARD:
        app_->discard_autoplay_row(row);
        break;
    case kMenuNewYouTubePlaylist: {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        break;
    }
    default:
        if (is_add_to_youtube_playlist_command(cmd, youtube_playlists)) {
            app_->add_tracks_to_youtube_playlist(cmd - kMenuYouTubePlaylistBase,
                                                 std::vector<Track>{ copy });
        }
        break;
    }
}

void MainWindow::show_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    if (track_list_.list_mode())
        return; // group-list rows have only the Title column
    const bool exp = app_->explorer_mode();
    const int ncols = COL_COUNT;
    const uint32_t mask = app_->settings().visible_columns;
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001, CMD_DEFAULT_SORT = 1002 };
    std::vector<ThemedMenuSpec> specs;
    for (int c = 0; c < ncols; ++c) {
        const bool checked = (mask & track_list_column_bit(c)) != 0;
        ThemedMenuSpec spec;
        spec.text = track_list_column_label(c);
        spec.id = c + 1;
        spec.checked = checked;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    specs.push_back({ L"Default sort order", CMD_DEFAULT_SORT });

    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    if (cmd == CMD_DEFAULT_SORT)
        app_->reset_view_sort_default();
    else if (cmd == CMD_AUTOFIT) {
        const std::vector<int> widths = track_list_.auto_fit_widths(*app_, exp ? app_ : nullptr);
        if (exp)
            app_->set_explorer_column_widths(widths);
        else
            app_->set_library_column_widths(widths);
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        if (exp)
            app_->set_explorer_column_widths({});
        else
            app_->set_library_column_widths({});
    } else if (cmd >= 1 && cmd <= ncols) {
        const uint32_t bit = track_list_column_bit(cmd - 1);
        const uint32_t next = mask ^ bit;
        // At least one column always stays visible.
        if (next != 0)
            app_->set_visible_columns(next);
    }
}

void MainWindow::show_playlist_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    static const wchar_t* const kLabels[PlaylistSidebar::FCOL_COUNT] = {
        L"#", L"Title", L"Artist", L"Album", L"Duration", L"Format",
    };
    const uint32_t mask = app_->settings().visible_columns;
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001, CMD_DEFAULT_ORDER = 1002 };
    std::vector<ThemedMenuSpec> specs;
    for (int c = 0; c < PlaylistSidebar::FCOL_COUNT; ++c) {
        if (queue_all_youtube_ &&
            (c == PlaylistSidebar::FCOL_FORMAT || c == PlaylistSidebar::FCOL_ALBUM))
            continue; // Format/Album columns are hidden for YouTube queues
        ThemedMenuSpec spec;
        spec.text = kLabels[c];
        spec.id = c + 1;
        spec.checked = (mask & track_list_column_bit(c)) != 0;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    specs.push_back({ L"Default order", CMD_DEFAULT_ORDER });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    if (cmd == CMD_DEFAULT_ORDER) {
        app_->reset_playlist_order();
        invalidate_playlist();
    } else if (cmd == CMD_AUTOFIT) {
        app_->set_playlist_column_widths(playlist_.auto_fit_widths(*app_));
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        app_->set_playlist_column_widths({});
    } else if (cmd >= 1 && cmd <= PlaylistSidebar::FCOL_COUNT) {
        const uint32_t next = mask ^ track_list_column_bit(cmd - 1);
        if ((next & kPlaylistVisibleColumnsMask) != 0)
            app_->set_visible_columns(next);
    }
}

void MainWindow::show_youtube_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    const bool playlist_search = app_->view_mode() == ViewMode::YouTubeSearch &&
                                 !app_->youtube_search_songs();
    const bool song_search = app_->view_mode() == ViewMode::YouTubeSearch &&
                             app_->youtube_search_songs();
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001 };
    struct ColumnSpec {
        int column;
        const wchar_t* label;
    };
    static const ColumnSpec kPlaylistColumns[] = {
        { COL_NUMBER, L"#" },       { COL_TITLE, L"Title" }, { COL_ARTIST, L"Channel" },
        { COL_ALBUM, L"Playlist" }, { COL_DURATION, L"Duration" },
    };
    static const ColumnSpec kSearchColumns[] = {
        { COL_NUMBER, L"#" },     { COL_TITLE, L"Playlist" },
        { COL_ARTIST, L"Channel" }, { COL_PATH, L"Link" },
    };
    static const ColumnSpec kSongSearchColumns[] = {
        { COL_NUMBER, L"#" }, { COL_TITLE, L"Title" }, { COL_ARTIST, L"Channel" },
        { COL_DURATION, L"Duration" },
    };
    const uint32_t mask = playlist_search
                              ? app_->settings().youtube_search_visible_columns
                              : (song_search
                                     ? app_->settings().youtube_song_search_visible_columns
                                     : app_->settings().youtube_visible_columns);
    const uint32_t allowed = playlist_search
                                 ? kYouTubeSearchColumnsAllowed
                                 : (song_search ? kYouTubeSongSearchColumnsAllowed
                                                : kYouTubeColumnsAllowed);
    const ColumnSpec* columns = playlist_search
                                    ? kSearchColumns
                                    : (song_search ? kSongSearchColumns : kPlaylistColumns);
    const int column_count = playlist_search ? 4 : (song_search ? 4 : 5);
    std::vector<ThemedMenuSpec> specs;
    for (int i = 0; i < column_count; ++i) {
        const ColumnSpec& col = columns[i];
        if (track_list_.hide_playlist_column() && col.column == COL_ALBUM)
            continue; // Playlist column is force-hidden in this view
        ThemedMenuSpec spec;
        spec.text = col.label;
        spec.id = col.column + 1;
        spec.checked = (mask & track_list_column_bit(col.column)) != 0;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    if (cmd == CMD_AUTOFIT) {
        const std::vector<int> widths = track_list_.auto_fit_widths(*app_, nullptr);
        if (playlist_search)
            app_->set_youtube_search_column_widths(widths);
        else if (song_search)
            app_->set_youtube_song_search_column_widths(widths);
        else
            app_->set_youtube_column_widths(widths);
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        if (playlist_search)
            app_->set_youtube_search_column_widths({});
        else if (song_search)
            app_->set_youtube_song_search_column_widths({});
        else
            app_->set_youtube_column_widths({});
    } else if (cmd >= 1) {
        const int column = cmd - 1;
        if (column < 0 || column >= COL_COUNT)
            return;
        const uint32_t bit = track_list_column_bit(column);
        if ((bit & allowed) == 0)
            return;
        const uint32_t next = mask ^ bit;
        if ((next & allowed) == 0)
            return; // keep at least one column visible
        if (playlist_search)
            app_->set_youtube_search_visible_columns(next);
        else if (song_search)
            app_->set_youtube_song_search_visible_columns(next);
        else
            app_->set_youtube_visible_columns(next);
    }
}

void MainWindow::show_radio_column_menu(POINT screen_pt)
{
    if (!app_)
        return;
    struct RadioColumnSpec {
        int column;
        const wchar_t* label;
    };
    static const RadioColumnSpec kColumns[] = {
        { COL_NUMBER, L"#" },       { COL_TITLE, L"Station" }, { COL_ARTIST, L"Tags" },
        { COL_ALBUM, L"Country" },  { COL_FORMAT, L"Format" },
    };
    const uint32_t mask = app_->settings().radio_visible_columns;
    enum { CMD_AUTOFIT = 1000, CMD_DEFAULT_WIDTHS = 1001 };
    std::vector<ThemedMenuSpec> specs;
    for (const RadioColumnSpec& col : kColumns) {
        ThemedMenuSpec spec;
        spec.text = col.label;
        spec.id = col.column + 1;
        spec.checked = (mask & track_list_column_bit(col.column)) != 0;
        specs.push_back(std::move(spec));
    }
    specs.push_back({ L"", 0, true });
    specs.push_back({ L"Auto-fit column widths", CMD_AUTOFIT });
    specs.push_back({ L"Default column widths", CMD_DEFAULT_WIDTHS });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    if (cmd == CMD_AUTOFIT) {
        app_->set_radio_column_widths(track_list_.auto_fit_widths(*app_, nullptr));
    } else if (cmd == CMD_DEFAULT_WIDTHS) {
        app_->set_radio_column_widths({});
    } else if (cmd >= 1) {
        const int column = cmd - 1;
        if (column < 0 || column >= COL_COUNT)
            return;
        const uint32_t bit = track_list_column_bit(column);
        if ((bit & kRadioColumnsAllowed) == 0)
            return;
        const uint32_t next = mask ^ bit;
        if ((next & kRadioColumnsAllowed) == 0)
            return;
        app_->set_radio_visible_columns(next);
    }
}

void MainWindow::show_playlists_header_menu(POINT screen_pt)
{
    if (!app_)
        return;
    enum { CMD_NEW = 1, CMD_IMPORT };
    const std::vector<ThemedMenuSpec> specs = {
        { L"New Playlist...", CMD_NEW },
        { L"Import M3U8...", CMD_IMPORT },
    };
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    switch (cmd) {
    case CMD_NEW:
        prompt_new_saved_playlist();
        break;
    case CMD_IMPORT:
        app_->import_saved_playlist_dialog();
        break;
    default:
        break;
    }
}

int MainWindow::prompt_create_saved_playlist()
{
    if (!app_)
        return -1;
    std::wstring name;
    if (!prompt_text(hwnd_, app_->theme(), L"New Playlist", L"Playlist name", L"", L"Create",
                     name)) {
        return -1;
    }
    return app_->create_saved_playlist(name);
}

void MainWindow::prompt_add_user_radio()
{
    if (!app_)
        return;
    std::wstring name;
    if (!prompt_text(hwnd_, app_->theme(), L"Add Radio", L"Station name", L"", L"Next",
                     name)) {
        return;
    }
    std::wstring label = L"Stream URL (http:// or https://)";
    for (int attempt = 0; attempt < 4; ++attempt) {
        std::wstring url;
        if (!prompt_text(hwnd_, app_->theme(), L"Add Radio", label, std::wstring(), L"Add",
                         url, 512)) {
            return;
        }
        std::wstring error;
        if (app_->add_user_radio(name, url, &error))
            return;
        label = error.empty() ? L"Stream URL (http:// or https://)" : error;
    }
}

void MainWindow::prompt_add_youtube_playlist()
{
    if (!app_)
        return;
    std::wstring label = L"Playlist link (YouTube or YouTube Music)";
    for (int attempt = 0; attempt < 4; ++attempt) {
        std::wstring url;
        if (!prompt_text(hwnd_, app_->theme(), L"Add YouTube Playlist", label, std::wstring(),
                         L"Add", url, 512))
            return;
        std::wstring error;
        if (app_->add_youtube_playlist(url, &error))
            return;
        label = error.empty() ? L"Playlist link (YouTube or YouTube Music)" : error;
    }
}

int MainWindow::prompt_create_youtube_playlist()
{
    if (!app_)
        return -1;
    std::wstring name;
    if (!prompt_text(hwnd_, app_->theme(), L"New YouTube Playlist", L"Playlist name",
                     std::wstring(), L"Create", name, 80, true)) {
        return -1;
    }
    return app_->create_youtube_playlist(name);
}

void MainWindow::show_youtube_add_menu(POINT screen_pt)
{
    if (!app_)
        return;
    enum { CMD_NEW = 1, CMD_URL };
    const std::vector<ThemedMenuSpec> specs = {
        { L"New Playlist...", CMD_NEW },
        { L"", 0, true },
        { L"Add Playlist by URL...", CMD_URL },
    };
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    if (cmd == CMD_NEW) {
        const int index = prompt_create_youtube_playlist();
        if (index >= 0)
            app_->open_youtube_playlist(index);
    } else if (cmd == CMD_URL) {
        prompt_add_youtube_playlist();
    }
}

void MainWindow::show_youtube_playlist_menu(POINT screen_pt, int index)
{
    if (!app_)
        return;
    if (index < 0 || index >= static_cast<int>(app_->youtube_playlists().size()))
        return;
    const YouTubePlaylist& playlist = app_->youtube_playlists()[static_cast<size_t>(index)];
    const std::wstring title = playlist.title;
    const std::wstring url = playlist.url;
    const bool local = is_youtube_local_playlist_id(playlist.id);
    const bool liked = playlist.id == kYouTubeLikedPlaylistId;
    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_REFRESH, CMD_RENAME, CMD_REMOVE, CMD_COPY_LINK };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Play", CMD_PLAY }, { L"Add to Queue", CMD_ADD_QUEUE } });
    if (!local && !url.empty())
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Link", CMD_COPY_LINK } }) });
    if (!local)
        append_menu_group(specs, { { L"Refresh", CMD_REFRESH } });
    if (!liked) {
        append_menu_group(specs, { { L"Rename...", CMD_RENAME } });
        append_menu_group(specs, { { L"Remove", CMD_REMOVE } });
    }
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    SidebarHit menu_hit;
    menu_hit.kind = SidebarHit::YouTubePlaylist;
    menu_hit.youtube = static_cast<size_t>(index);
    SidebarRow row;
    row.kind = SidebarRowKind::YouTubePlaylist;
    auto resolve_menu = [&](SidebarEvent event) {
        SidebarActionState state;
        state.shuffle = app_->settings().shuffle;
        state.is_liked = liked;
        state.local_youtube = local;
        state.protected_row =
            sidebar_playlist_protected(true, static_cast<size_t>(index));
        return resolve_sidebar_action(row, event, state);
    };
    switch (cmd) {
    case CMD_PLAY:
        // "Play" must play (like the saved-playlist and search-playlist
        // menus), not just open the view.
        run_sidebar_menu_play(menu_hit, resolve_menu(SidebarEvent::MenuPlay));
        break;
    case CMD_ADD_QUEUE:
        queue_sidebar_row(menu_hit, resolve_menu(SidebarEvent::MenuAddToQueue));
        break;
    case CMD_COPY_LINK:
        app_->copy_to_clipboard(url);
        break;
    case CMD_REFRESH:
        app_->refresh_youtube_playlist(index);
        break;
    case CMD_RENAME: {
        std::wstring value;
        if (prompt_text(hwnd_, app_->theme(), L"Rename Playlist", L"Playlist name", title,
                        L"Rename", value)) {
            app_->rename_youtube_playlist(index, value);
        }
        break;
    }
    case CMD_REMOVE:
        confirm_delete_sidebar_playlists(true, { static_cast<size_t>(index) });
        break;
    default:
        break;
    }
}

void MainWindow::prompt_new_saved_playlist()
{
    const int index = prompt_create_saved_playlist();
    if (index >= 0)
        app_->open_saved_playlist(index);
}

void MainWindow::prompt_rename_saved_playlist(int index)
{
    if (!app_)
        return;
    if (index < 0 || index >= static_cast<int>(app_->saved_playlists().size()))
        return;
    if (sidebar_playlist_protected(false, static_cast<size_t>(index)))
        return;
    const std::wstring name = app_->saved_playlists()[static_cast<size_t>(index)].name;
    std::wstring value;
    if (prompt_text(hwnd_, app_->theme(), L"Rename Playlist", L"Playlist name", name,
                    L"Rename", value, 80, false,
                    [this, index](const std::wstring& candidate) {
                        return app_->saved_playlist_rename_error(index, candidate);
                    })) {
        app_->rename_saved_playlist(index, value);
    }
}

const Track* MainWindow::current_playback_track() const
{
    if (!app_)
        return nullptr;
    if (app_->radio_active())
        return app_->current_radio_track();
    const int current = app_->queue_current_index();
    return current >= 0 ? app_->queue_track(static_cast<size_t>(current)) : nullptr;
}

void MainWindow::toggle_current_liked(POINT screen_chip_anchor)
{
    if (!app_)
        return;
    const Track* current = current_playback_track();
    if (!current)
        return;
    if (app_->is_track_liked(*current)) {
        // Open above the liked chip, left-aligned so the popover extends
        // right over the empty player pane instead of dropping over the
        // album art/bottom edge.
        open_playlist_picker(*current, screen_chip_anchor, true);
    } else {
        app_->add_tracks_to_liked_songs({ *current });
    }
}

void MainWindow::open_playlist_picker(const Track& track, POINT screen_anchor,
                                      bool open_above_right)
{
    if (!app_)
        return;
    const PlaylistChoiceData data = app_->playlist_choice_data(track);
    std::vector<PlaylistPickerItem> items;
    items.reserve(data.entries.size());
    for (const PlaylistChoiceEntry& entry : data.entries) {
        PlaylistPickerItem item;
        item.id = entry.id;
        item.name = entry.name;
        item.song_count = entry.song_count;
        item.checked = entry.checked;
        item.liked = entry.liked;
        items.push_back(std::move(item));
    }
    PlaylistPickerResult result;
    const bool allow_new = data.source != PlaylistChoiceSource::Radio;
    if (!pick_playlists(hwnd_, app_->theme(), dpi_, L"Add to playlist", items, allow_new,
                        screen_anchor, open_above_right, result)) {
        return;
    }
    if (result.create_new) {
        const Track copy = track;
        if (data.source == PlaylistChoiceSource::Local) {
            const int index = prompt_create_saved_playlist();
            if (index >= 0)
                app_->add_tracks_to_saved_playlist(index, std::vector<Track>{ copy });
        } else if (data.source == PlaylistChoiceSource::YouTube) {
            const int index = prompt_create_youtube_playlist();
            if (index >= 0)
                app_->add_tracks_to_youtube_playlist(index, std::vector<Track>{ copy });
        }
        return;
    }
    app_->apply_playlist_choice(track, result.selected_ids);
}

void MainWindow::show_saved_playlist_row_menu(POINT screen_pt, int index)
{
    if (!app_)
        return;
    if (index < 0 || index >= static_cast<int>(app_->saved_playlists().size()))
        return;
    const std::wstring name = app_->saved_playlists()[static_cast<size_t>(index)].name;
    const bool liked = text_fold_equals(name, kLikedSongsName);

    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_RENAME, CMD_DUPLICATE, CMD_EXPORT, CMD_DELETE, CMD_REVEAL };
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Play", CMD_PLAY }, { L"Add to Queue", CMD_ADD_QUEUE } });
    if (!liked) {
        // System Liked Songs keeps only Play / Add to Queue.
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Reveal in Explorer", CMD_REVEAL },
                                                { L"Export M3U8...", CMD_EXPORT } }) });
        append_menu_group(specs, { { L"Rename...", CMD_RENAME }, { L"Duplicate", CMD_DUPLICATE } });
        append_menu_group(specs, { { L"Delete", CMD_DELETE } });
    }
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    SidebarHit menu_hit;
    menu_hit.kind = SidebarHit::Playlist;
    menu_hit.playlist = static_cast<size_t>(index);
    SidebarRow row;
    row.kind = SidebarRowKind::Playlist;
    auto resolve_menu = [&](SidebarEvent event) {
        SidebarActionState state;
        state.shuffle = app_->settings().shuffle;
        state.is_liked = liked;
        state.protected_row =
            sidebar_playlist_protected(false, static_cast<size_t>(index));
        return resolve_sidebar_action(row, event, state);
    };
    switch (cmd) {
    case CMD_PLAY:
        run_sidebar_menu_play(menu_hit, resolve_menu(SidebarEvent::MenuPlay));
        break;
    case CMD_ADD_QUEUE:
        queue_sidebar_row(menu_hit, resolve_menu(SidebarEvent::MenuAddToQueue));
        break;
    case CMD_RENAME:
        prompt_rename_saved_playlist(index);
        break;
    case CMD_DUPLICATE:
        app_->duplicate_saved_playlist(index);
        break;
    case CMD_EXPORT:
        app_->export_saved_playlist_dialog(index);
        break;
    case CMD_DELETE:
        confirm_delete_sidebar_playlists(false, { static_cast<size_t>(index) });
        break;
    case CMD_REVEAL: {
        const std::wstring path = playlist_file_path(name);
        if (!path.empty())
            app_->reveal_in_explorer(path);
        break;
    }
    default:
        break;
    }
}

void MainWindow::show_sidebar_playlist_multi_menu(POINT screen_pt, bool youtube,
                                                  const std::vector<size_t>& indices)
{
    if (!app_)
        return;
    std::vector<size_t> targets;
    for (size_t index : indices) {
        if (!sidebar_playlist_protected(youtube, index))
            targets.push_back(index);
    }
    if (targets.empty())
        return;
    enum { CMD_DELETE = 1 };
    const std::wstring label =
        (youtube ? L"Remove " : L"Delete ") + std::to_wstring(targets.size()) +
        (targets.size() == 1 ? L" Playlist" : L" Playlists");
    const std::vector<ThemedMenuSpec> specs = {
        { label, CMD_DELETE },
    };
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);
    if (cmd == CMD_DELETE)
        confirm_delete_sidebar_playlists(youtube, targets);
}

void MainWindow::show_recent_search_menu(POINT screen_pt, int source, size_t index)
{
    if (!app_)
        return;
    const std::wstring label = app_->last_search_label(source, index);
    if (label.empty())
        return;
    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_REFRESH, CMD_RENAME, CMD_REMOVE };
    std::vector<ThemedMenuSpec> specs;
    {
        std::vector<ThemedMenuSpec> play_group = { { L"Play", CMD_PLAY } };
        // Stations never enter a theme queue: no Add to Queue for radio.
        if (source != 2)
            play_group.push_back({ L"Add to Queue", CMD_ADD_QUEUE });
        append_menu_group(specs, std::move(play_group));
    }
    append_menu_group(specs,
                      { { L"Refresh", CMD_REFRESH }, { L"Rename...", CMD_RENAME } });
    append_menu_group(specs, { { L"Remove", CMD_REMOVE } });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_,
                                     screen_pt, specs);
    SidebarHit menu_hit;
    menu_hit.kind = SidebarHit::LastSearch;
    menu_hit.last_source = source;
    menu_hit.last_index = index;
    SidebarRow row;
    row.kind = SidebarRowKind::LastSearch;
    row.last_source = source;
    auto resolve_menu = [&](SidebarEvent event) {
        SidebarActionState state;
        state.shuffle = app_->settings().shuffle;
        state.recent = app_->recent_search_state(source, index);
        return resolve_sidebar_action(row, event, state);
    };
    switch (cmd) {
    case CMD_PLAY:
        // Plays now when cached; when the search must load first,
        // App defers the play until results land (unless the user
        // chooses something else meanwhile).
        run_sidebar_menu_play(menu_hit, resolve_menu(SidebarEvent::MenuPlay));
        break;
    case CMD_ADD_QUEUE:
        queue_sidebar_row(menu_hit, resolve_menu(SidebarEvent::MenuAddToQueue));
        break;
    case CMD_REFRESH:
        app_->refresh_last_search(source, index);
        break;
    case CMD_RENAME: {
        std::wstring value;
        if (prompt_text(hwnd_, app_->theme(), L"Rename Recent Search",
                        L"Search name", label, L"Rename", value))
            app_->rename_last_search(source, index, value);
        break;
    }
    case CMD_REMOVE:
        if (confirm_dialog(hwnd_, app_->theme(), L"Remove Recent Search",
                           L"Remove this recent search?"))
            app_->remove_last_search(source, index);
        break;
    default:
        break;
    }
}

void MainWindow::show_sidebar_menu(POINT screen_pt, const SidebarHit& hit,
                                   const SidebarAction& action)
{
    if (!app_)
        return;
    const SidebarRow row = sidebar_row_from_hit(hit);
    auto resolve_menu = [&](SidebarEvent event) {
        const SidebarActionState state = sidebar_action_state(hit);
        return resolve_sidebar_action(row, event, state);
    };
    switch (action.menu) {
    case SidebarMenuKind::None:
        return;
    case SidebarMenuKind::PlaylistsAdd:
        show_playlists_header_menu(screen_pt);
        return;
    case SidebarMenuKind::YouTubeAdd:
        show_youtube_add_menu(screen_pt);
        return;
    case SidebarMenuKind::SavedPlaylist:
        show_saved_playlist_row_menu(screen_pt, static_cast<int>(hit.playlist));
        return;
    case SidebarMenuKind::SavedPlaylistMulti:
        show_sidebar_playlist_multi_menu(screen_pt, false,
                                         sidebar_.playlist_multi_selection(false));
        return;
    case SidebarMenuKind::YouTubePlaylist:
        show_youtube_playlist_menu(screen_pt, static_cast<int>(hit.youtube));
        return;
    case SidebarMenuKind::YouTubePlaylistMulti:
        show_sidebar_playlist_multi_menu(screen_pt, true,
                                         sidebar_.playlist_multi_selection(true));
        return;
    case SidebarMenuKind::AllTracks: {
        const std::shared_ptr<const std::vector<Track>> snapshot =
            app_->library_snapshot();
        if (!snapshot || snapshot->empty())
            return;
        enum { CMD_PLAY = 1, CMD_ADD_QUEUE };
        const std::vector<ThemedMenuSpec> specs = {
            { L"Play", CMD_PLAY },
            { L"Add to Queue", CMD_ADD_QUEUE },
        };
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_,
                                         screen_pt, specs);
        if (cmd == CMD_PLAY)
            run_sidebar_menu_play(hit, resolve_menu(SidebarEvent::MenuPlay));
        else if (cmd == CMD_ADD_QUEUE)
            queue_sidebar_row(hit, resolve_menu(SidebarEvent::MenuAddToQueue));
        return;
    }
    case SidebarMenuKind::RadioUser: {
        // Liked Radios row: Play only.
        enum { CMD_PLAY = 1 };
        const std::vector<ThemedMenuSpec> specs = {
            { L"Play", CMD_PLAY },
        };
        if (show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt,
                             specs) == CMD_PLAY)
            run_sidebar_menu_play(hit, resolve_menu(SidebarEvent::MenuPlay));
        return;
    }
    case SidebarMenuKind::RadioStation: {
        const std::vector<Track>& defaults = app_->radio_default_tracks();
        if (hit.root >= defaults.size())
            return;
        if (action.right_set_active_station)
            active_radio_station_ = static_cast<int>(hit.root);
        const Track station = defaults[hit.root];
        const bool liked = app_->is_track_liked(station);
        enum { CMD_PLAY = 1, CMD_COPY_URL, CMD_REMOVE, CMD_ADD_USER };
        std::vector<ThemedMenuSpec> specs;
        append_menu_group(specs, { { L"Play", CMD_PLAY } });
        append_menu_group(specs,
                          { { liked ? L"Remove from Liked Radios"
                                    : L"Add to Liked Radios",
                              liked ? CMD_REMOVE : CMD_ADD_USER } });
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Copy Stream URL", CMD_COPY_URL } }) });
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_,
                                         screen_pt, specs);
        if (cmd == CMD_PLAY)
            run_sidebar_menu_play(hit, resolve_menu(SidebarEvent::MenuPlay));
        else if (cmd == CMD_COPY_URL)
            app_->copy_to_clipboard(station.path);
        else if (cmd == CMD_REMOVE)
            app_->remove_user_radio(station.path);
        else if (cmd == CMD_ADD_USER) {
            std::wstring error;
            if (!app_->add_radio_to_liked_songs(station, &error) && !error.empty())
                app_->report_status_error(error);
        }
        return;
    }
    case SidebarMenuKind::Recent:
        show_recent_search_menu(screen_pt, hit.last_source, hit.last_index);
        return;
    case SidebarMenuKind::TreeFolders:
    case SidebarMenuKind::TreeCountries:
    case SidebarMenuKind::TreeCategories:
    case SidebarMenuKind::TreeFavs: {
        SidebarTree tree = SidebarTree::Folders;
        if (action.menu == SidebarMenuKind::TreeCountries)
            tree = SidebarTree::Countries;
        else if (action.menu == SidebarMenuKind::TreeCategories)
            tree = SidebarTree::Categories;
        else if (action.menu == SidebarMenuKind::TreeFavs)
            tree = SidebarTree::Favs;
        enum { CMD_COLLAPSE_ALL = 1, CMD_EXPAND_ALL };
        const std::vector<ThemedMenuSpec> specs = {
            { L"Collapse All", CMD_COLLAPSE_ALL },
            { L"Expand All", CMD_EXPAND_ALL },
        };
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_,
                                         screen_pt, specs);
        if (cmd == CMD_COLLAPSE_ALL)
            sidebar_.set_tree_expanded(tree, false);
        else if (cmd == CMD_EXPAND_ALL)
            sidebar_.set_tree_expanded(tree, true);
        hover_sidebar_ = SidebarHit{};
        InvalidateRect(hwnd_, &rc_sidebar_, FALSE);
        return;
    }
    case SidebarMenuKind::FolderMulti: {
        const std::vector<std::wstring> folders = selected_sidebar_folder_paths();
        enum { CMD_PLAY_SELECTED = 1, CMD_QUEUE_SELECTED };
        const std::wstring count = std::to_wstring(folders.size());
        const std::vector<ThemedMenuSpec> specs = {
            { L"Play " + count + L" Folders", CMD_PLAY_SELECTED },
            { L"Add to Queue", CMD_QUEUE_SELECTED },
        };
        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_,
                                         screen_pt, specs);
        if (cmd == CMD_PLAY_SELECTED) {
            const SidebarAction menu_action = resolve_menu(SidebarEvent::MenuPlay);
            if (menu_action.play == SidebarPlay::FolderMultiMenuStartZero) {
                std::vector<Track> tracks = tracks_for_sidebar_folders(folders);
                if (!tracks.empty())
                    app_->play_tracks(std::move(tracks), 0);
            }
        } else if (cmd == CMD_QUEUE_SELECTED) {
            const SidebarAction menu_action = resolve_menu(SidebarEvent::MenuAddToQueue);
            if (menu_action.queue == SidebarQueue::FolderMulti)
                app_->add_to_queue_tracks(tracks_for_sidebar_folders(folders));
        }
        return;
    }
    case SidebarMenuKind::Folder: {
        enum {
            CMD_PLAY_FOLDER = 1,
            CMD_ADD_QUEUE_FOLDER,
            CMD_RESCAN,
            CMD_REVEAL,
            CMD_REMOVE_ROOT,
        };
        const bool on_root = hit.kind == SidebarHit::Root;
        const bool on_child = hit.kind == SidebarHit::Child;
        const bool on_folder = on_root || on_child;
        const std::wstring folder_path =
            on_child ? sidebar_.child_path(hit.root, hit.child)
            : on_root ? sidebar_.root_path(hit.root)
                      : std::wstring();
        const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
        std::vector<ThemedMenuSpec> specs;
        append_menu_group(specs,
                          { { L"Play", CMD_PLAY_FOLDER },
                            { L"Add to Queue", CMD_ADD_QUEUE_FOLDER } });
        append_menu_group(specs, { make_add_to_playlist_spec(playlists) });
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Reveal in Explorer", CMD_REVEAL } }) });
        if (on_root)
            append_menu_group(specs, { { L"Rescan", CMD_RESCAN } });
        if (on_root)
            append_menu_group(specs, { { L"Remove from Library", CMD_REMOVE_ROOT } });

        const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

        switch (cmd) {
        case CMD_PLAY_FOLDER:
            if (on_folder)
                run_sidebar_menu_play(hit, resolve_menu(SidebarEvent::MenuPlay));
            break;
        case CMD_ADD_QUEUE_FOLDER:
            if (on_folder)
                queue_sidebar_row(hit, resolve_menu(SidebarEvent::MenuAddToQueue));
            break;
        case CMD_RESCAN:
            if (on_root)
                app_->rescan();
            break;
        case CMD_REVEAL:
            if (on_folder)
                app_->reveal_in_explorer(folder_path);
            break;
        case CMD_REMOVE_ROOT:
            if (on_root)
                app_->remove_root(hit.root);
            break;
        case kMenuNewPlaylist: {
            if (on_folder) {
                const int index = prompt_create_saved_playlist();
                if (index >= 0)
                    app_->add_folder_to_saved_playlist(index, folder_path);
            }
            break;
        }
        default:
            if (on_folder && is_add_to_playlist_command(cmd, playlists))
                app_->add_folder_to_saved_playlist(cmd - kMenuPlaylistBase, folder_path);
            break;
        }
        return;
    }
    }
}

void MainWindow::show_smart_group_menu(POINT screen_pt, SmartGroupKind kind,
                                       const std::wstring& name,
                                       const std::wstring& artist)
{
    if (!app_)
        return;
    if (name.empty())
        return;
    const std::vector<Track> tracks = app_->smart_group_tracks(kind, name, artist);
    if (tracks.empty())
        return;
    const std::wstring sample_path = tracks.front().path;

    enum { CMD_PLAY = 1, CMD_ADD_QUEUE, CMD_REVEAL };
    const std::vector<SavedPlaylist>& playlists = app_->saved_playlists();
    std::vector<ThemedMenuSpec> specs;
    append_menu_group(specs,
                      { { L"Play", CMD_PLAY },
                        { L"Add to Queue", CMD_ADD_QUEUE },
                        make_add_to_playlist_spec(playlists) });
    if (!sample_path.empty())
        append_menu_group(specs,
                          { make_submenu_spec(L"Share",
                                              { { L"Reveal in Explorer", CMD_REVEAL } }) });
    const int cmd = show_themed_menu(hwnd_, app_->theme(), fonts_, dpi_, screen_pt, specs);

    switch (cmd) {
    case CMD_PLAY:
        app_->play_smart_group(kind, name, artist);
        break;
    case CMD_ADD_QUEUE:
        app_->add_smart_group_to_queue(kind, name, artist);
        break;
    case CMD_REVEAL:
        if (!sample_path.empty())
            app_->reveal_in_explorer(sample_path);
        break;
    case kMenuNewPlaylist: {
        const int index = prompt_create_saved_playlist();
        if (index >= 0)
            app_->add_tracks_to_saved_playlist(index, tracks);
        break;
    }
    default:
        if (is_add_to_playlist_command(cmd, playlists))
            app_->add_tracks_to_saved_playlist(cmd - kMenuPlaylistBase, tracks);
        break;
    }
}
