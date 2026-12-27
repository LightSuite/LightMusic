---
name: lightmusic-ux-regression
description: Mandatory matrix of UX invariants and regression tests distilled from the long YouTube/liked/Player/Explorer iteration. Load before touching playback context, liked actions, search/save flows, playlists, drag affordances, header actions, artwork or list row states.
---

# LightMusic UX Regression - Hard Rules & Test Matrix

These rules exist because small per-surface fixes caused repeated two-hour
iteration cycles. Any change in these areas must implement and verify the whole
matrix in one pass, not only the surface named in the request.

## 1. Playback context matrix (hard)

| Surface | Single track/result | Multi-selection (Ctrl/Shift) |
|---|---|---|
| Library: All Tracks / Folder / Smart views | Queue **only that track** | Queue **only selected tracks** |
| YouTube **song** search results | Queue **only that song** | Queue selected songs |
| Saved local playlist (custom) | Queue the **whole playlist**, current = clicked | Queue selected tracks |
| YouTube playlist (saved or preview) | Queue the **whole playlist**, current = clicked | Queue selected tracks |
| YouTube playlist search results | Open/preview playlist (never play as a track) | n/a |
| Radio / Radio search | Replace queue with that one station | n/a |
| Explorer file row | Queue that file (folder row enters folder) | selected files |

- Double-click on a row that is part of a multi-selection must preserve the
  selection and play the selection (do not collapse it on the first click of
  the double-click).
- `Enter` / Play Selected / context-menu `Play` use the same selection-aware
  helper (`App::play_visible_rows`), never a stale "play whole visible view"
  path.
- Right-click outside the selection selects only that row first.

## 2. Row action semantics (`+` / check at far right)

- Every song-like row uses the **same trailing action strip at the far right**
  (before the scrollbar): hover shows neutral `+`, liked shows accent check.
  Keep this position in Library, custom/YouTube playlists, Player queue and
  right playlist sidebar; never move the check inline after title/artist.
- `+` adds to the source's saved list (`Liked Songs`, or `Liked Radios` for
  radio stations); check opens the multi-playlist picker.
- **YouTube playlist search rows are playlists, not songs/stations**:
  - `+` = Save Playlist: import/save in background **without navigating away
    from search results** (`open_after=false`), so several playlists can be
    saved in consecutive clicks;
  - check = playlist is already in the YouTube sidebar; clicking it opens that
    playlist;
  - never add a playlist URL to radio `user_radios` or local Liked Songs;
  - context menu offers `Save Playlist` when not saved.
- Playlist preview `Save Playlist` action lives in the **right queue/sidebar
  header** (left of Clear), not in the library pane header.
- Saved YouTube playlist management (`Rename...`, `Remove`) lives in the
  sidebar right-click menu, not as pane-header buttons. Keep `Rename...` on
  the YouTube sidebar context menu; `Liked Songs` stays protected.
- Local and YouTube sidebar playlist rows support Ctrl+click toggle and
  Shift+click range multi-selection (skipping protected `Liked Songs`); the
  multi-item context menu (`Delete N Playlists` / `Remove N Playlists`) and
  `Delete` key confirm once and remove only the selected playlists. Right-click
  outside the selection clears it and targets only that row.
- All context menus derive their label from live state: `Remove from Liked
  Songs` when the clicked track/selection is liked, otherwise `Add to Liked
  Songs`; the action must toggle/remove/add accordingly. Check row text, album
  art right-click, queue menu, transport now-playing menu and Player menu.

## 3. Liked UI consistency

- Liked indicator is a compact circular accent check with `glyph::kCheck`.
- List/queue rows: trailing action strip (section 2), click opens picker.
- Transport now-playing block: compact check inline after title/artist line,
  never wrapping to a second floating badge.
- Player workspace big chip: `Liked` / `Add to Liked Songs` (`Add to Liked
  Radios` for radio); its playlist picker opens **above-right** of the chip (left aligned, extending right)
  with below fallback only when there is no room above; never drop over the
  album art/bottom edge.
- Row `+`/check hit rects, cursor, hover repaint, click and double-click guards
  must all use the same geometry as paint.

## 4. Drag affordances (sidebar playlists, queue rows)

- Local and YouTube sidebar playlist rows show a **2x3 dot drag grip** at the
  far right, always visible (stronger on hover/selection, accent while
  dragging). Reserve space from the count/label so nothing overlaps.
- During drag show an **accent insertion line** at the drop position for every
  list type, **regardless of whether the current tab needs a scrollbar**.
  Never put insertion-line painting inside `if (need_scrollbar_)`.
- Dragging shows `IDC_SIZEALL`; release commits the reorder and persists it
  (local `saved_playlist_order`, YouTube store). Test both tabs with a short
  list (no scrollbar) and a long scrolling list; restore original test order.

## 5. Artwork rendering (rows, transport, Player cover)

- Paint artwork **edge-to-edge** with a rounded clip; no `card`/`border` ring
  around thumbnails or covers (it creates a pale halo on alternate/hover/
  selected/colored surfaces).
- Decode once at the target edge with WIC Fant; paint **1:1** when the decoded
  bitmap fits (do not inset by a border and resample again). Preserve aspect
  ratio for non-square art; varied embedded sizes must stay sharp/no halo.
- Row artwork stays visible-first: `begin_paint()` drops pending off-screen
  requests; worker pool (2-4 threads); persistent sidecar worker cache; LRU
  cache large enough for visible rows (256); never block paint.
- Placeholder tile/music note only when no artwork is available.

## 6. List visual hierarchy

- Section/album headers: subtle band + top border only, **no vertical rail**.
- Accent vertical rail is exclusive to the currently playing row, together
  with animated equalizer bars beside the track number and accent title.
- Align the rail inset between TrackList and PlaylistSidebar full-width rows
  (4 logical px row inset); equalizer bars/number must not collide with it.
- No decorative discs/glows behind covers unless explicitly requested; hard
  circles read as plates and eat surrounding space.
- Player workspace (`player_mode`, replaces old Minimal): standard Full layout
  is the single shell; the caption bar carries a text-only `Player`/`Library`
  switch left of minimize with a wide gap to avoid misclicks (queue toggle
  hidden in Player transport), large cover + now-playing info + liked chip
  left, queue right; responsive stacked strip below ~860 logical px. Do not
  reintroduce `minimal_mode` or Full|Minimal switch.

## 7. Mandatory live verification before reporting done

Phase 2 only (parent session with the user present, or the user live): for any change in the areas above, build (`TEST_OK`, `BUILD_OK`), update the installed
exe the user launches (`%ProgramFiles%\LightMusic\LightMusic.exe`, or run the full setup install), relaunch and test the
actual running app (not just code reading). Agents in phase 1 stop at build/tests and report the matrix as not verified live (an explicit in-session user request for live work is phase-2 authorization — see AGENTS.md Portable rules). Use screenshots for both themes
and resize states when relevant. Cover the full matrix:

1. Library single play -> queue count 1; Ctrl-click several -> queue count =
   selection; Enter, double-click, context `Play` all agree.
2. YouTube song search: play one result -> queue count 1 (not all hits).
3. YouTube playlist (saved + preview via playlist search): play one -> queue =
   playlist length, current = clicked.
4. Custom saved playlist: play one -> queue = playlist length; Liked row
   actions/menus behave like Library.
5. YouTube playlist search: click `+` on several results -> stay in results,
   each becomes saved/check; click check -> opens saved playlist; right-click
   shows `Save Playlist`; playlist URL never lands in radio/liked.
6. Right-click row text and album art of a liked track -> menu says `Remove
   from Liked Songs`; clicking it removes; unliked says `Add...`. Check queue
   and transport menus too.
7. Sidebar Local and YouTube tabs: grip visible, drag shows accent insertion
   line with and without scrollbar, cursor changes, reorder persists.
8. Player workspace wide and stacked: no white circles, big cover no halo,
   chip opens picker above-right, liked check in queue at far right.
9. Section header vs playing row: no rail on header, single accent rail on
   playing row aligned across list and queue.
10. Save/Rename/Remove playlist preview flows from their new locations.

## 8. Safe live-testing rules for agents

- Never send `Esc`/keys or clicks to `GetForegroundWindow()` / the desktop in
  general: the foreground window may be the agent's own UI and stops the agent or
  corrupts state. Target only the specific LightMusic/picker HWND with
  `PostMessageW`, or kill/relaunch only an instance you launched yourself in
  phase 2 or a sandbox (never the user's live instance) to dismiss popups.
- Before mutating user data during tests (liked songs, playlist files,
  `youtube_playlists.txt`, drag order, config), back up the exact files and
  restore them afterwards. Do not delete pre-existing playlists/tracks/config.
- Clean up only temp captures/scripts/logs you created; leave the app running
  on the latest build only in phase 2.
