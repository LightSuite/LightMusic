# LightMusic — Menu standardization plan (closed decisions)

Source spec: Claude's closed decisions (radio never mixes with tracks,
Liked stays flat next to Add to Playlist, breadcrumb ends at the
collection). This plan changes no behavior until the user says "dale".
One shared menu builder per item kind replaces the per-surface spec
lists, so the order below exists in exactly one place per kind.

## Global menu order (hide what does not apply, nothing greyed)

1. Play, Play Next, Add to Queue
2. Liked (Add/Remove by state), Add to Playlist ▸
3. Go to ▸ (Artist, Album, Folder)
4. Share ▸ (Copy Path/Link/Stream URL, Reveal in Explorer, Export M3U8)
5. Rename, Refresh, Rescan
6. Remove / Delete (always last)

Rules: single-level submenus only; a group disappears when empty;
separators only between non-empty groups (never doubled); right-click
never navigates or plays; right-click never collapses or expands a
section by itself, Smart headers included; multi-selection respected
where it exists today (track rows, folder batch, sidebar playlist
batch).

## Step 0 — Radio/track queue separation (design first, `src/app.cpp`)

- [x] `add_to_queue_tracks`: when `radio_active_`, the added tracks
      become a pending theme queue; the radio keeps sounding until
      Play/Next. Requires separating "radio currently sounding" from
      "queue holds stations" (`radio_group_queue_` + the non-group
      `radio_active_` branches in `next_track`/`prev_track` at
      `app.cpp:5992` currently stop and clear the queue — they must
      start the pending theme queue instead).
- [x] Same guard in `play_next_tracks` and `play_next_track` (theme
      goes first in the pending queue; nothing plays over the radio).
- [x] Cover every other enqueue path: folder/smart/sidebar
      Add to Queue, drag-drop onto the queue, now-playing menu,
      `add_to_queue` (singular). Stations themselves never enter a
      theme queue (no Play Next / Add to Queue on stations anywhere).
- [x] Legacy behavior kept: playing a theme (double-click/Play)
      replaces the queue and clears radio state (`play_tracks`);
      playing a station replaces the queue with its group, starting
      at the clicked station (`play_radio_station_group`, already
      correct).

## `src/ui/main_window.cpp` — main pane

- [x] `show_track_menu` (local track): apply order 1–6; submenus for
      Go to ▸ and Share ▸; "Open Folder" becomes Go to ▸ Folder;
      Reveal hidden for YouTube tracks (today greyed); Play Next
      hidden when it has no target instead of disabled; Remove from
      Playlist stays last, only inside an editable saved playlist.
- [x] `show_track_menu` (YouTube search songs): same order; no Go to
      group (no metadata), Copy Link under Share ▸.
- [x] `show_track_menu` (YouTube search playlist results): Play,
      Add to Queue, Save Playlist, Share ▸ Copy Link; drop
      "Open Playlist" (single click already opens it).
- [x] `show_radio_row_menu`: Play · Add/Remove Liked Radios ·
      Share ▸ Copy Stream URL. No other changes.
- [x] `show_now_playing_menu`: same builder/order as the track menu
      for the current item; radio current shows the radio menu.

## `src/ui/main_window.cpp` — queue (right pane)

- [x] `show_playlist_menu`: relabel "Remove from Playlist" to
      "Remove from Queue" (action already only removes from the
      queue); no Add to Queue; no double separators.
- [x] Radio rows in the queue get the radio menu (Play · Liked
      Radios · Share ▸ Stream URL · Remove from Queue); today they
      get greyed Go to/Reveal items and a wrong Liked Songs label.
- [x] Theme rows: order 1–6 minus Add to Queue, Remove from Queue
      last.

## `src/ui/main_window.cpp` — sidebar (`show_sidebar_menu` and helpers)

- [x] Local playlist (`show_saved_playlist_row_menu`): Play,
      Add to Queue · Share ▸ (Reveal, Export M3U8) · Rename ·
      Delete (confirm, as today). Liked Songs (system): only Play,
      Add to Queue.
- [x] Folder (root/child + multi): Play, Add to Queue ·
      Add to Playlist ▸ · Share ▸ Reveal · Rescan (roots) ·
      "Remove from Library" (rename from "Remove Folder", same
      action). Multi-folder menu keeps Play N / Add to Queue.
- [x] YouTube playlist (`show_youtube_playlist_menu`): add
      Add to Queue · Share ▸ Copy Link · Refresh, Rename · Remove.
      Needs an App helper to queue a saved YouTube playlist's
      tracks without opening it (today only open+play exists).
- [x] Saved search (LastSearch rows): Play, Add to Queue · Refresh,
      Rename · Remove. **Open point:** last searches are stored as
      plain query strings in `config.ini`; per-entry Rename/Remove
      needs a small schema addition (label + per-entry removal).
      Refresh = fresh search (`start_youtube_search` /
      `start_radio_search`), not the cached reopen. (Schema added as
      optional `label<TAB>query` entries; radio entries get no
      Add to Queue — stations never enter a theme queue.)
- [x] Station (`SidebarHit::RadioDefault`): Play · Add/Remove
      Liked Radios · Share ▸ Copy Stream URL. Liked must accept
      catalog-default stations: route through
      `add_radio_to_liked_songs` (`app.cpp:3342`, no default check)
      and its remove counterpart, not `add_user_radio` (rejects
      defaults at `app.cpp:2285`). Liked state = URL present in
      `user_radios`.
- [x] Liked Radios row: Play only.
- [x] All Tracks: own menu (Play, Add to Queue over the full
      library snapshot) instead of the generic "Add Folder"
      fallthrough (`main_window.cpp:6923`).
- [x] Smart group: Play, Add to Queue, Add to Playlist ▸ (works
      today, keep), Share ▸ Reveal (opens a real file, keep).
- [x] Headers: exception to "headers have no menu" — mother headers
      (LIBRARY / RADIOS / YOUTUBE) have only Collapse All and Expand
      All in their right-click menu; every other header (section,
      group, Smart included) stays without a menu. Right-click never
      collapses/expands by itself, including Smart: the SmartHeader
      right-click toggle is deleted (`main_window.cpp`).

## `src/app.cpp` — breadcrumb ends at the collection

- [x] `breadcrumb_segments`: drop the trailing song segment in
      YouTubePlaylist (`app.cpp:4331`) and YouTubeSearch
      (`app.cpp:4344`); `youtube_context_song` then has no breadcrumb
      caller (check other callers before removing).
- [x] Verify up-arrow (`breadcrumb_can_go_up` / segment at
      `size - 2`) still lands on the parent collection after the
      song segment disappears. (By construction: playlist up ->
      search segment; single-segment search cannot go up. Live check
      pending with the user.)

## Queue header title

- [x] `playlist_sidebar.cpp:927`: fallback is `PLAYLIST` in compact
      mode and `QUEUE` in player mode when `queue_title_` is empty
      (untitled contexts: `play_tracks` clears it). Fallback becomes
      "Queue" in both modes; named contexts keep their title.

## Docs (same change, per repo rules)

- [x] `AGENTS.md`: breadcrumb line (drop `[> song]`), track-menu
      description (order, submenus, hide-not-grey, Open Folder →
      Go to ▸ Folder), queue header fallback, radio mixing rule
      (radio never in a theme queue; enqueue during radio starts a
      pending theme queue without cutting the stream).
- [x] `docs/memory.md`: newest entry summarizing the standardization.

## Verification (phase-2 delivery gate)

- [x] `scripts\build.bat` → `TEST_OK` + `BUILD_OK`, then install and
      relaunch the installed copy, hash-verified.
- [ ] Screenshots (light + dark if practical): every sidebar menu
      (local playlist, folder, YouTube playlist, station, All
      Tracks, Liked), main track menu (local/YouTube/radio/search
      playlist), queue menu (theme + radio), no grey items, no
      double separators.
- [ ] Live matrix (user present): 1-click never changes playback;
      double-click semantics per surface; radio playing → Add to
      Queue / Play Next a theme (radio continues, Next starts the
      theme queue); double-click theme during radio replaces;
      station double-click starts at that station; breadcrumb ends
      at the collection with working up-navigation; queue header
      shows context name or "Queue".
- [ ] Not verified live, stated plainly at delivery.

## Out of scope

Restore queue. "Open Group" (already removed). Playlist column
repetition in main. (Collapse-all has no icon by decision: mother
header right-click menu only — see the sidebar Headers item.)

## Open points for the "dale" (defaults chosen above)

1. Saved-search Rename/Remove needs a `config.ini` schema addition
   for last searches — included above; drop it if not wanted.
2. Liked Songs sidebar menu trimmed to Play/Add to Queue (Export and
   Reveal move out, per spec's system-collection row).
3. Pending theme queue during radio: Next starts it; Prev does too.
