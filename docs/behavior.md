# LightMusic — Behavior Contract (current code)

What the current code does (2026-12-28), for behavior-preserving refactors. Evidence: `MainWindow::classify_sidebar_row` / `activate_sidebar_row` / `open_sidebar_row` / `play_sidebar_row_all` (`src/ui/main_window.cpp`), `App::decide_next_playback` / `advance_and_play` / `next_track` / `prev_track` / `play_radio_context` / `transport_state` / `tray_panel_state` (`src/app.cpp`), `PlayQueue` (`src/core/playlist.cpp`), `SourceSidebar::paint` (`src/ui/source_sidebar.cpp`), `Transport::paint` (`src/ui/transport.cpp`).

## 1. Sidebar rows × tab

Sidebar click activates on mouse down; Enter (when sidebar key focus is active) = single click; double-click = click + play for Playable rows only, never plays on Group/Station/ContentOnly. `chevron` clicks only toggle inline expansion (a double-click on a chevron toggles once, no play). Right-click never navigates/plays.

| Tab | Row kind | Single click | Double-click | Enter | Right-click / misc |
|---|---|---|---|---|---|
| Any | Tabs Local/Radio/YouTube | Switch tab; save outgoing scroll/selection; restore target memory, else queue origin, else tab default; never touches playback/queue; Radio/YouTube focus search | Same as click (no extra action) | — | No menu |
| Local | Section headers LIBRARY, PLAYLISTS, FOLDERS | Toggle section expand/collapse | Toggles once (Group, no play) | Toggle | LIBRARY/PLAYLISTS no menu; FOLDERS menu Collapse All/Expand All; `+` opens playlists add menu |
| Local | All Tracks | Open All Tracks view (turn Explorer off); queue untouched | Open + play whole library (shuffle → random start) origin `All Tracks` | Click only | Play / Add to Queue (menu Play starts row 0, ignores shuffle) |
| Local | Saved playlist rows (incl. Liked Songs) | Open SavedPlaylist view; queue untouched | Open + play whole playlist from row 0 (shuffle → random start), origin = playlist name; applies anywhere on row incl. name | Click only | Play / Add to Queue / Share / Rename… / Duplicate / Delete (Liked Songs: Play + Add to Queue only); F2 renames selected saved playlist (not Liked Songs) |
| Local | Smart lists (Artists/Albums/Genres) | Open SmartList view | Open only (ContentOnly; no play) | Click only | No sidebar menu |
| Local | Folder root / child rows | Open Folder view (or explorer open/enter if Explorer mode); queue untouched | Play recursive folder from start (shuffle → random start), origin = folder leaf/title; opens folder view too | Click only; Left/Right collapse/expand | Folder menu Play / Add to Queue / Add to playlist / Reveal / Rescan+Remove (root); multi-select → Play N Folders / Add to Queue |
| Radio | MY RADIOS header, Liked Radios row | Header toggles; Liked Radios opens Radio user view | Header toggles once; Liked Radios plays whole liked list, group queue, current 0 (shuffle → random start), origin `Liked Radios` | Click only | Header/Add no menu; Liked Radios menu Play only |
| Radio | RECENT header / recent-search row (`last_source=2`) | Header toggles (default collapsed); row opens cached RadioSearch results and focuses search | Row plays cached search results (group queue, origin = recent row, shuffle → random start); if still loading defers play until results land; empty/failed never touches queue | Click only | Header no menu; clear button confirms clear; row menu Play / Refresh / Rename… / Remove (no Add to Queue) |
| Radio | COUNTRIES / CATEGORIES headers | Toggle section (default collapsed) | Toggles once | Toggle | Collapse All / Expand All |
| Radio | Radio group header (country/category) | Open that group's stations view | Currently opens view only (ContentOnly, no play); see RESTORE row | Click only | Chevron toggles inline station list; no menu |
| Radio | Station row under group (RadioDefault) | Select station row only (sidebar selection RadioDefault; main view/scroll/selection/queue untouched) | Play that station's category group queue with current = clicked station, group origin = category name; main view untouched | Click only | Play (opens group view, group queue current clicked) / Add or Remove Liked Radios / Share Copy Stream URL |
| YouTube | MY YOUTUBE header / add | Header toggles; `+` opens add menu | Header toggles once | Toggle | Header no menu |
| YouTube | YouTube playlist rows (Liked Songs, saved, preview) | Open YouTubePlaylist view (loading/error overlay possible); queue untouched | Open + play whole playlist from row 0 (shuffle → random start), origin = playlist title; skipped while loading/error/empty | Click only | Playlist menu Play / Add to Queue / Share Copy Link / Refresh / Rename… / Remove (Liked: Play+Add only; local: no Share/Refresh); multi-select Remove N Playlists |
| YouTube | LIGHTMUSIC FAVS header + groups (MTV, TATW, NU METAL, POP, DNB, LIQUID) | Header toggles (default collapsed); group header toggles (default collapsed) | Toggles once | Toggle | Header Collapse All / Expand All; groups/tabs no menu |
| YouTube | Recent YouTube songs (`last_source=0`) | Same as radio recent row (open cached song search + focus) | Play cached search songs (shuffle → random start); loading defers play; empty/failed no queue touch | Click only | Play / Add to Queue / Refresh / Rename… / Remove |
| YouTube | Recent YouTube playlists (`last_source=1`) | Open cached playlist search + focus | Open only (ContentOnly; no play, no queue change) | Click only | Play / Add to Queue / Refresh / Rename… / Remove |

Sidebar default expanded: LIBRARY, PLAYLISTS, FOLDERS, MY RADIOS, MY YOUTUBE = true; RECENT (Radio/YT), COUNTRIES, CATEGORIES, LIGHTMUSIC FAVS + all fav groups = false. Multi-selection via Ctrl/Shift click on saved playlists/folders; outside click clears; tab switch clears multi-selection and cancels pending sidebar play.

## 2. What main shows per action

| Action | Main view | Selection / focus / side effects |
|---|---|---|
| Tab Local | Remembered local view; else queue origin; else All Tracks (Explorer view kept if allowed) | Restores per-tab scroll/selection/focus; search unfocused |
| Tab Radio | Remembered view; else queue origin; else active cached search if query exists; else Liked Radios | Restores scroll/selection; search focused |
| Tab YouTube | Remembered view; else queue origin; else Liked Songs playlist; else YouTube search | Restores scroll/selection; search focused |
| Open row (single click / Enter) | `open_sidebar_row`: AllTracks→All Tracks; Playlist→SavedPlaylist (no reload if already open); Root/Child→Folder or Explorer path; RadioUser→Liked Radios; YouTubePlaylist→YouTubePlaylist; SmartList→SmartList; RadioGroupHeader→group view; LastSearch→cached search view | LastSearch focuses search; station single-click changes only `active_radio_station_` + sidebar selection; sidebar view sync follows main view mode; opening an already-open playlist keeps scroll |
| Double-click Playable row | Same open as click, then `play_sidebar_row_all` | Opens first, then plays; queue/playing markers update; Radio station double-click leaves main view untouched |
| Section/group header click/chevron | No main change (only sidebar expand/collapse); main scroll/selection untouched | Cancels pending sidebar play |
| Radio station double-click | No main view change | Queue becomes station's category group, current = clicked station |
| Sidebar right-click | No main view change | Ensures row selected/visible where relevant; opens menu only |

## 3. Marker semantics

| Marker | Where | Rule |
|---|---|---|
| Selected | Sidebar rows, main list, queue rows | Neutral gray fill (`style_selected_side` / selected style); selected wins the background even when the row is also playing |
| Playing source | Sidebar row for current playback source (`MainWindow::current_playing_source` → `SourceSidebar::set_playing_source`) | Accent label + subtle accent tint + left accent rail (3px at row left); static (no animation); header/row fallback (collapsed section/group header) gets the same marker; no right-edge accent |
| Queue origin | Sidebar row owning loaded queue (`App::queue_origin_selection` → `SourceSidebar::set_queue_origin`; also `queue_header_title` = `Queue · <title>`) | Same accent label + tint + rail; shown while queue exists/radio active; falls back to parent section/group header when origin row is collapsed; header-only when child hidden |
| Playing vs origin | Sidebar paint | `marked = playing || origin_here`; `playing_source_` is `None` when player Stopped (marker can still come from queue origin); paused markers survive while player state ≠ Stopped |
| Recent-search active row | Sidebar RECENT rows (`LastSearchRow`) | Paint/queue-origin match only exact `(last_source, last_index)`; never all rows of one source; clears as soon as playback/queue origin moves to another playlist/song/radio (playing source and origin selection recomputed); radio search origin matches cached recent row |
| Main track list current/playing | Main list / queue list | Current row accent title/rail + animated/frozen bars in `#` column; paused state distinct; queue rows highlight current row |

## 4. What plays / what follows

| Event | Queue effect | Current / ordering | Origin & notes |
|---|---|---|---|
| Playback trigger (track/row double-click, sidebar double-click play, menu Play, radio play) | Replaces queue (`play_tracks` / `play_snapshot_tracks` / `play_radio_context`); clears pending theme queue and autoplay recommendations; captures queue origin (override allowed) | Current = chosen row (clamped); shuffle order = current first then seeded shuffle (`kShuffleSeed`) | Origin = playing context (playlist/group/folder/recent); old queue replaced, not appended |
| Saved/YouTube playlist main-list double-click | Single selected row loads whole playlist snapshot, current = clicked row; Ctrl/Shift multi-selection queues only selected rows | Current = clicked row | Origin current playlist view |
| Local track double-click outside playlist / multi-select | Loads visible list snapshot, current = clicked row (multi → selected rows only; single → whole visible list) | Current = clicked row | Origin current view |
| YouTube song search result double-click | Replaces queue with that one song only | Current 0 | Playlist-search result opens/previews playlist instead |
| Radio catalog/group view row double-click; Liked Radios view row double-click | Catalog/group view: whole visible list as group queue, current = clicked row; RadioSearch/Liked Radios single row: single-station queue (`group_queue=false`) | Current = clicked row or 0 | Catalog/group origin = group name (`Queue · 80s`); search origin = recent row; Liked Radios single-station header `Queue · Liked Radios` |
| Next / Play Next / Add to Queue (non-radio) | Play Next inserts after current; Add to Queue appends at end; Playback itself replaces only on explicit play | Queue order rebuilt with current preserved; `after_queue_changed` | Origin unchanged |
| Radio active + Play Next / Add to Queue | Radio keeps sounding; items go to `pending_theme_queue_` (Play Next = head, Add = tail); `pending_origin_view_` captured on first enqueue | Not in live queue; shown as pending rows (`Up Next (starts with Next)`) | Next (not Prev) starts pending theme queue: becomes queue items, current 0, origin = pending origin, radio off; Stop/Clear/starting radio discards pending themes |
| Natural end (non-radio) | `decide_next_playback(true)`: Repeat One replays current; next in playback order; Repeat All wraps to order[0]; else autoplay recommendation front; else LoadingRecommendations (if YouTube current, autoplay on, repeat Off, prefetch not failed); else stop clean | `queue_.advance(true)` for queue tracks | Stop clears status/error/note, `was_active_=false`, saves session; autoplay waiting stops current track and waits for fetch, then promotes rec 0 or stops clean |
| Natural end / stream ended (radio) | No advance: marks radio station failed, sets error `Radio stream ended.`, clears status note | Current stays station; queue stays | Radio stream never auto-advances on natural end |
| Next button | `next_track`: pending theme queue first (if radio), else radio group queue advances station or stops at end keeping queue displayed, else single-station radio stops and clears queue/origin, else `advance_and_play(false)` | Manual Next ignores Repeat One; Repeat All wraps; at end autoplay rec 0 if available, else stop | Single-station radio Next clears queue + origin; group-queue Next at end stops radio but keeps queue rows/origin |
| Prev button | `prev_track`: radio group previous station (wraps only Repeat All; at first replays current), single-station radio stops+clears queue/origin; non-radio position >3s seeks to 0, else queue previous (wraps only Repeat All) and plays | Prev never starts pending theme queue; never stops a normal playing track >3s (restarts it) | — |
| Queue row double-click | Jump within existing queue (`play_queue_row`): keeps all queue items, rebuilds order around chosen row and plays; radio group queue keeps radio state; current playing row does nothing; paused resumes | Current = chosen row | Clears pending theme queue and radio state for local jump; origin stays |
| Autoplay recommendations (`recommended_`, YouTube only) | Separate list, never in user queue; queue double-click or header add promotes (removes from recs, appends to queue, optionally plays); double-click autoplay row promotes+plays; queue sidebar section hidden during radio, header stays for non-empty queue; OFF drops pending recs, keeps playback | Prefetch when autoplay ON, not radio, repeat Off, current is YouTube track, ≤5 recs, max 20 new excluding queued/pending/played/discarded; one fetch per seed | Natural end promotes first rec; queue-end loading shows `∞ Finding recommendations…`; no retry for same failed seed |
| Shuffle / Repeat | Settings persist; applied to `PlayQueue` on queue loads, jumps, promotes, toggles; Shuffle rebuilds order current-first then deterministic shuffle; Repeat Off/All/One | Repeat One affects natural end only; Repeat All wraps Next/Prev/natural; manual Next advances; Repeat ≠ Off disables autoplay prefetch/wrap takes priority | Toggling calls `queue_.set_shuffle`/`set_repeat` |
| Errors / loading (non-radio) | YouTube load status notes (`Setting up YouTube support...`, `Loading YouTube audio...`, `Retrying YouTube stream...`); decode/play error skips to next queue track (`error_skip_streak_ < count`; error text is cleared when next play starts); at last/only stop and keep error in `status_error_` | Open failure retries stream/cache for YouTube; known-dead YouTube IDs skipped; success clears error/note | Errors shown as `status_error_` |
| Errors / loading (radio) | `play_radio_context` sets `status_note_ = "Loading radio station..."`, clears error; open success clears error/note and failed mark; open failure sets error (default `Radio station unavailable.`) + marks station failed; never skips to next station | Loading/error persists until successful open, another play, or Stop/Next/Prev clearing | Successful radio open clears loading/error in status slot |
| Pending search play/queue (recent rows) | Recent play defers (`PendingSearchAction::Play/Queue`) until results land (generation-checked); any explicit play/sidebar activation cancels deferred action; stale responses discarded | Empty/failed content never touches queue | — |

## 5. Surface agreement

All surfaces read `App::transport_state()` / `tray_panel_state()`; sidebar/queue read app queue/origin/playing state.

| Surface | Now playing | Status / loading / error | Origin | Next |
|---|---|---|---|---|
| Source sidebar | Playing-source marker on current source row/header; queue-origin marker; selected neutral | None | Origin marker + exact recent-search row marker | None |
| Transport bar | Title/artist from queue current or `radio_track_`; liked check; live badge replaces seek row | Info slot priority: error (bad) > up_next (+ info line) > status note (accent) > LIVE badge > info line; UpNext clickable only when `up_next` set and error empty | Not shown (origin only in Player/tray/menus) | `∞ Next: <title> ›` only for YouTube current with queue-next, or pending recommendation; `∞ Finding recommendations…` while loading; empty for local queue-next; double-click UpNext plays rec 0 without flash, single click reveals/pings |
| Player pane | Title/artist/album/`From: <origin>` for YouTube synthetic album, info line; empty state `Nothing playing` | Not shown (no error/status/up-next line) | `From: <origin>` only for YouTube when synthetic album equals origin title; local shows album | Not shown |
| Queue sidebar | Holds queue rows + pending-theme rows (`Up Next (starts with Next)`) + Recommended section; header title = `queue_header_title` (`Queue · <origin>` or `Queue`), subtitle counts/duration/recommended; current row accent | None (autoplay header/rows/switch) | Header title context name; origin marker is in source sidebar | Autoplay rows; header `Recommended for you` |
| Tray/mini panel | Title/artist/art from current or queue fallback when stopped with queue; status chip `Playing`/`Paused` only; likes/live/seek (no seek/shuffle on radio) | No loading/error text; stopped/error shows no chip | `From: <origin>` when has origin and not live; album fallback; radio hides origin | None (no up-next line) |

## 6. Restored / known contract rows to preserve explicitly

- **RESTORE (Radio):** double-click on any country or category group row in Radio sidebar plays **all stations of that group** from the first station, with a group queue and group origin (`Queue · <group>`, e.g. `Queue · Argentina`); applies to every country/category (Argentina, 00s, 80s, all categories). Single click opens group in main; chevron expands inline list.
- **Local:** single click opens a folder/playlist view; double-click a folder plays that folder from start with folder origin; double-click a saved playlist anywhere (including the name) opens and plays it from start; rename stays on F2/context menu.
- **YouTube:** single click opens a playlist; double-click plays it from start.
- **Radio loading/error:** loading/error status is shown in the media player status slot (transport bar status slot today) and clears on successful open.

## 7. Contradictions / pending decisions

- Radio group double-click: current code classifies `RadioGroupHeader` as ContentOnly and double-click only opens the group view (`src/ui/main_window.cpp:4429-4430`, `4701-4703`); QA asserts this no-play behavior (`src/tests/qa_ux.cpp:1454-1480` `A.radio_sidebar_group_dblclick_no_play`). Plan RESTORE says double-click plays all group stations from first — non-negotiable restore; current QA expectation must be updated/confirmed. Unused `App::play_radio_group_by_index` (`src/app.cpp:4691-4704`) already plays from flat group start with group origin.
- Radio station row double-click: plays group queue with current = clicked station (`src/app.cpp:4673-4689`, QA `src/tests/qa_ux.cpp:1423-1449`), not from first. Decide whether station double-click keeps current=station while group-header double-click starts at station 0.
- Saved playlist/folder/YouTube playlist double-click "from start" vs shuffle ON: sidebar play uses `random_start_index` when shuffle is ON (`main_window.cpp:4522-4530`, `4542-4551`; `app.cpp:7587-7590`; QA `A.sidebar_playlist_shuffle_random_start` qa_ux.cpp:2097-2123). Literal RESTORE says from start; confirm shuffle-random start is intended exception.
- Context-menu `Play` for All Tracks starts row 0 ignoring shuffle (`main_window.cpp:8218-8222`) while double-click random-starts when shuffle ON; saved playlist menu `play_saved_playlist` also always starts 0 (`app.cpp:6618-6630`).
- `docs/qa-coverage.md:99` says saved playlist "dblclick name rename"; code/QA (`qa_ux.cpp:4926-4955`; `main_window.cpp:6282-6289`, `8014-8067`) double-click name plays, rename is F2/context only. Stale doc line.
- `docs/qa-coverage.md:133` lists Player pane "error line"; `paint_player_pane` (`main_window.cpp:2990-3100`) never paints `st.error`/`st.status`; only transport bar does (`transport.cpp:461-471`). Player pane/tray do not show radio loading/error; confirm "media player status slot" means transport info slot only.
- `docs/qa-coverage.md:122` says pending-theme rows painted pending; `playlist_sidebar.cpp:890` has pending header, but no QA check verifies the pending section.
- `App::play_radio_group_by_index` (`app.cpp:4691-4704`) is currently unreferenced dead code; do not delete before RESTORE decision.
