#include "app.h"
#include "app_internal.h"
#include "app_icon.h"
#include "platform/action_log.h"
#include "platform/util.h"
#include "themed_menu.h"
#include "tray_panel.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "utf8.h"
#include "youtube_ytdlp.h"

using lm_app::youtube_dead_error;

void App::update_tray_icon()
{
    if (HICON icon = main_window_.tray_icon())
        tray_.update_icon(icon);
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

void App::on_timer()
{
    if (!initialized_ || quitting_)
        return;
    const uint64_t now_ms = GetTickCount64();

    drain_replaygain_results();
    drain_playlist_load();
    drain_pending_imports();
    drain_youtube_imports();
    maybe_start_autoplay_prefetch();
    drain_youtube_streams();
    drain_youtube_downloads();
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
                        const Track* cur = queue_.current();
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
                        const Track* current = queue_.current();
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
        const Track* current = queue_.current();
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
                const Track* cur = queue_.current();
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
    if (info.state == PlayerState::Stopped && was_active_ && !session_.active) {
        was_active_ = false;
        player_.set_next_file(std::wstring());
        if (radio_active_)
            mark_radio_failed(radio_track_.path);
        main_window_.on_playback_changed();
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
    // At rest there is nothing time-sensitive to drain; poll half as often.
    const uint64_t interval_ms =
        player_.info_fast().state == PlayerState::Playing ? 250u : 500u;
    if (last_lightlink_poll_ms_ != 0 && now_ms - last_lightlink_poll_ms_ < interval_ms)
        return;
    last_lightlink_poll_ms_ = now_ms;
    lightlink_poll_commands("music", &App::lightlink_command_callback, this);
}

void App::publish_lightlink_state(uint64_t now_ms)
{
    if (!lightlink_ready_)
        return;
    if (last_lightlink_publish_ms_ != 0 && now_ms - last_lightlink_publish_ms_ < 500u)
        return;
    last_lightlink_publish_ms_ = now_ms;

    const TransportState ts = transport_state();
    const bool stopped = ts.player_state == PlayerState::Stopped;
    LightLinkState st;
    lightlink_state_clear(&st);
    lightlink_state_set(&st, "playing", ts.player_state == PlayerState::Playing ? "1" : "0");
    lightlink_state_set(&st, "paused", ts.player_state == PlayerState::Paused ? "1" : "0");

    std::string title;
    std::string artist;
    int position = 0;
    int duration = 0;
    if (!stopped) {
        const Track* current = radio_active_ ? &radio_track_ : queue_.current();
        if (current) {
            title = wide_to_utf8(track_display_title(*current));
            if (!current->artist.empty() && current->artist != kUnknownArtist)
                artist = wide_to_utf8(current->artist);
        }
        if (ts.position_sec > 0.0)
            position = static_cast<int>(std::llround(ts.position_sec));
        if (ts.duration_sec > 0.0)
            duration = static_cast<int>(std::llround(ts.duration_sec));
    }
    lightlink_state_set(&st, "track", title.c_str());
    lightlink_state_set(&st, "artist", artist.c_str());
    lightlink_state_set_int(&st, "position", position);
    lightlink_state_set_int(&st, "duration", duration);
    lightlink_state_set_int(&st, "volume", std::clamp(settings_.volume, 0, 100));
    lightlink_state_set_int(&st, "queue_count", static_cast<long long>(queue_.size()));
    lightlink_state_set(&st, "shuffle", settings_.shuffle ? "1" : "0");
    lightlink_state_set_int(&st, "repeat", std::clamp(settings_.repeat_mode, 0, 2));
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
    constexpr int kIdShowQuickPanel = 1;
    constexpr int kIdQuit = 2;
    const std::vector<ThemedMenuSpec> specs = {
        { L"Show quick panel", kIdShowQuickPanel, false, settings_.tray_quick_panel },
        { L"", 0, true },
        { L"Quit", kIdQuit },
    };

    POINT pt{};
    GetCursorPos(&pt);
    const int cmd = show_themed_menu(hwnd, theme_, main_window_.fonts(), main_window_.dpi(), pt, specs);

    if (cmd == kIdShowQuickPanel) {
        settings_.tray_quick_panel = !settings_.tray_quick_panel;
        save_settings_now();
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
        if (const Track* current = radio_active_ ? &radio_track_ : queue_.current()) {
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
        // "From: <origin>" when the queue origin is known (Player-mode
        // queue-origin line); otherwise the track album, as in Player.
        out.origin_text =
            resolve_tray_origin_text(ts.live, out.has_origin, queue_origin_title(), ts.now_album);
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
            out.origin_text =
                resolve_tray_origin_text(false, out.has_origin, queue_origin_title(),
                                         track_queue_album(*fallback));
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
    const TrayChip chip = resolve_tray_chip(static_cast<int>(ts.player_state));
    if (chip == TrayChip::Playing) {
        out.status_label = L"Playing";
        out.status_kind = 1;
    } else if (chip == TrayChip::Paused) {
        out.status_label = L"Paused";
        out.status_kind = 0;
    }
    const bool has_queue = !queue_.empty() || radio_active_;
    out.can_play = ts.has_track || has_queue;
    out.can_prev = out.has_track;
    out.can_next = ts.has_track || has_queue;
    return out;
}
