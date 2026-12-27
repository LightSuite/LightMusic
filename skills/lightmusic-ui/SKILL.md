---
name: lightmusic-ui
description: LightMusic UX contract (zones, clicks, menus, queue, navigation, measures) and the mandatory visual verification gate. Load before any layout, paint, input, theme, sidebar, list, transport or dialog change.
---

# LightMusic UI - UX Contract and Visual Gate

Single home of the UX contract. Invariants: `lightmusic-engineering`;
cases: `lightmusic-ux-regression`. All pixel measures live only in §9.
Incomplete until the §12 gate passes or is reported not visually verified.

## 1. Zones

| Zone | Contents | Notes |
|---|---|---|
| Caption bar | Title, LightAPO chip (installed only), `Player`/`Library` switch, min/max/close | Switch left of minimize with a 32px gap (§9); chip left of the switch, click opens LightAPO; no options gear in the caption. Rest of the bar drags/maximizes on double-click |
| Toolbar | Search box; YouTube `Songs \| Playlists` switch right of box, YouTube views only; options gear at the far right of the strip (Library mode) | Local filters live; YouTube/Radio search on Enter. Absent in Player mode (empty strip removed, body shifts up); the options gear then sits at the far right of the right queue panel's header row (§9) |
| Source sidebar | `Local \| Radio \| YouTube` tabs (fixed top), then that source's sections; only rows below tabs scroll | See §2 |
| Pane header | Breadcrumb, back/forward, `Library \| Explorer` (local views only), view actions | Actions right-aligned, hidden when not applicable |
| Main pane | Virtual track table or Player workspace | Sidebars yield first (§9) |
| Right queue sidebar | `Queue` / `Queue · <origin>` header, queue table, pending-theme list | Hidden transport queue toggle in Player mode |
| Transport bar | Now-playing block, prev/play-pause/next, seek, volume | Now-playing right-click = current-track menu (§5) |
| Player workspace | Large cover + title/artist/meta + Liked chip (left), full-height queue (right) | Narrow: compact cover strip above queue (§9) |

`player_mode` is the only alternative layout. The old Full/Minimal
toggle and `minimal_mode` are gone; do not reintroduce.

## 2. Sidebar scheme (one scheme, all tabs)

Sections are plain headers (no mother headers, no divider lines) over
uniform rows. Order per tab:

| Tab | Sections in order |
|---|---|
| Local | `LIBRARY` (All Tracks, Liked Songs, Artists, Albums, Genres), `PLAYLISTS` (saved, Liked excluded), `MUSIC FOLDERS` (roots + expanded children) |
| Radio | `MY RADIOS` (Liked Radios row, `+` add-station on header), `RECENT` (max 5 shown), `COUNTRIES`, `CATEGORIES` (both collapsed by default; one chevron row per catalog group, stations as children) |
| YouTube | `MY YOUTUBE` (Liked Songs first, then saved non-FAVS playlists), `RECENT` (merged song+playlist searches, max 5 shown, newest first), `LIGHTMUSIC FAVS` (collapsed by default; six collapsed subgroups: MTV, TATW, NU METAL, POP, DRUM AND BASS, LIQUID DRUM AND BASS) |

- Click opens the view; double-click plays the row (playlist/folder/
  smart group/All Tracks from its first row; YouTube playlist from its
  first track; radio station with its group context).
- Tab switches also switch the main view (YouTube: search, Radio:
  catalog, Local: All Tracks on first visit) and restore that tab's
  last main view afterwards (content, breadcrumb, selection, scroll);
  playback and queue are never touched.
- Playlist rows (local + YouTube) drag-reorder: dot grip at far right
  (accent while dragging, §9), accent insertion line for every drop
  position regardless of scrollbar, `IDC_SIZEALL` while dragging;
  order persists.
- Playlist rows support batch removal: Ctrl+click toggles, Shift+click
  ranges over VISIBLE rows from the last clicked row, protected Liked
  Songs skipped; `Delete` or the multi menu confirms once. Clicking
  elsewhere, tab switch or list change clears the batch.
- MUSIC FOLDERS rows support batch playback selection (hold-drag range,
  Ctrl toggle seeded from the single open folder, Shift range); menu
  offers `Play N Folders` / `Add to Queue` over the deduplicated union.
  A short plain click still opens the folder on mouse-up.
- While a batch exists, rows tint ONLY the batch (never single ∪ multi).
- Right-click never navigates, plays or folds by itself. Section
  headers have no menu, except MUSIC FOLDERS / COUNTRIES / CATEGORIES /
  LIGHTMUSIC FAVS headers, whose menu holds only Collapse All /
  Expand All for that subtree.

### Playing / origin markers (current behavior, user decision F1'')

ONE sidebar marker with NO icon glyph: the **playing source** (the row
matching the current track: folder root/child, playlist / YouTube
playlist / Liked Songs / Liked Radios / radio station, LastSearch row,
All Tracks) and the **queue origin** (`set_queue_origin`, captured at
queue creation, surviving pause/tab/mode switches and restarts via the
persisted origin) use the main-list current-row treatment: accent label
(`theme.accent`), subtle accent-tinted row background
(`style_current_side`, light 7% / dark 11% accent) and a 3px left accent
rail. Leading covers/icons stay untouched (no EQ bars, no speaker glyph
at the right edge). A **selected** row is neutral gray
(`style_selected_side`, `blend(bg, text, light 14% / dark 22%)`) like
the main list selected rows; selected wins the background while the
label stays accent when the row is also playing/origin. A collection
inside a collapsed section marks that section header with the same
accent label + tinted background (no icon, no label shift), expanding
nothing. The old right-edge speaker (`kVolume`) stays gone at every
width. This supersedes the two-marker / speaker-only notes in
`docs\pending.md`.

## 3. Clicks and playback context

One helper (`App::play_visible_rows`) backs Enter, double-click,
Play Selected and context `Play`. Right-click outside the selection
selects only that row first; double-click on a row inside a
multi-selection preserves and plays the selection.

| Surface | Single click row (play trigger) | Multi-selection |
|---|---|---|
| Library (All Tracks / Folder / Smart) | Queue **only that track** | Queue **only selected** |
| YouTube song search | Queue **only that song** | Queue selected songs |
| Explorer file row | Queue that file (folder row enters folder) | Queue selected files |
| Saved local playlist | Queue **whole playlist**, current = clicked | Queue selected |
| YouTube playlist (saved or preview) | Queue **whole playlist**, current = clicked | Queue selected |
| YouTube playlist search | Open preview (never plays as a track) | n/a |
| Radio search / Liked Radios | Replace queue with **that one station** | n/a |
| Radio catalog/group | Replace queue with the **visible group list**; Next/Prev walk it, queue-row jumps keep radio state | n/a |

- Double-click in the library queues the clicked track (or the
  preserved selection) — never the whole visible list.
- Playing/opening a search result never auto-saves it to the sidebar.
  YouTube playlist preview is temporary (`youtube_preview_`), saved
  via `Save Playlist` in the **right queue header** (left of Clear).
- Sidebar radio station single-click opens its group view.

## 4. Row actions: `+`, checkmark, playlist picker

Every song/station row carries the same trailing action (Liked widget)
in Library, playlists, Player queue and right queue sidebar, at the
fixed anchor in §9. State- and view-aware; never reuse generic song
logic for playlist URLs. Click semantics today, unchanged:

| State | Glyph | Click result |
|---|---|---|
| Not liked, row hovered | Neutral `+` | Add to source default list (Liked Songs; Liked Radios for stations) |
| Liked | Accent-filled circle with check (`glyph::kCheck`, `theme.on_accent`) | Open the playlist picker popover (selector — see below) |

- The picker is a **selector**: search field, `New playlist`,
  `Saved in` (Liked Songs), `Your playlists`, checkable multi-select
  rows, Cancel/Done. Done applies all membership changes at once
  (a track may live in several playlists, or leave several). Shown
  also from the Player Liked chip (above-right of the chip, extending
  right; below only when there is no room above).
- Transport now-playing block: compact accent check inline after the
  title/artist line when liked; its right-click opens the
  current-track menu (§5), not the picker.
- **YouTube playlist search rows are playlists, not songs:** `+` =
  Save Playlist (background import, stays in results, `open_after=
  false`); the check marks already-saved playlists and clicking it
  opens that playlist; context menu offers `Save Playlist` when
  unsaved. A playlist URL never enters Liked Songs or Liked Radios.
- Menu labels derive from live state: `Remove from Liked Songs` when
  liked, otherwise `Add to Liked Songs` (radio: Liked Radios).
- Saved YouTube playlist Rename/Remove lives in the sidebar context
  menu — no pane-header Rename/Delete buttons. `Liked Radios` rows
  keep pane-header Rename/Delete when selected. Liked Songs/Liked
  Radios are auto-created and protected from rename/delete.

## 5. Menus (owner-drawn themed popups; hide, never grey)

Shared order everywhere; inapplicable items are hidden.

| Menu | Order |
|---|---|
| Track row (local) | Play, Play Next (hidden with no queue target), Add to Queue · Add/Remove from Liked Songs, Add to Playlist ▸ · Go to ▸ (Artist, Album, Folder; local only) + `Go to song` (only inside a playlist view, hidden when no resolvable origin) · Share ▸ (Copy Link youtube / Copy Path local, Reveal in Explorer local) · Remove from Playlist (last, only inside an editable saved playlist) |
| Track row (YouTube song) | Play, Play Next, Add to Queue · Add/Remove from Liked Songs, Add to YouTube Playlist ▸ · `Go to song` (only inside a playlist view; its own group) · Share ▸ (Copy Link) |
| Playlist-search row | Play (opens preview), Add to Queue, Save Playlist (only when unsaved) · Share ▸ (Copy Link) |
| Now-playing (transport / Player art) | Same as track row for the current track, plus `Go to song` from every source. Radio current: Play, Add/Remove Liked Radios, `Go to song` (hidden when no resolvable origin), Share ▸ (Copy Stream URL) |
| Radio row / station | Play, Add/Remove Liked Radios, Share ▸ |
| Sidebar saved playlist | Play, Add to Queue, Share ▸ (Reveal/Export) , Rename, Delete (Liked Songs system row: Play/Add to Queue only) |
| Sidebar YouTube playlist | Play, Add to Queue, Share ▸ (Copy Link), Refresh, Rename, Remove |
| Sidebar folder | Play, Add to Queue, Add to Playlist ▸, Share ▸ (Reveal), Rescan, Remove from Library |
| Recent search | Play, Add to Queue (YouTube only), Refresh, Rename, Remove |
| Queue row | Same track/radio menu as its row type, including `Go to song` |

`Go to song` (F5; ONE literal label for every origin source — no
playlist/station/collection variants) takes the user TO THE CURRENTLY
PLAYING SONG: it resolves the loaded queue's origin view, exits Player
mode, switches to that source tab, restores the origin view (never
triggering a network search: a radio/YouTube search origin resolves
only while its cached query+kind still match), marks the origin row in
the sidebar when the origin has one (saved playlist, Liked Songs, MUSIC
FOLDERS root/child, Smart collection row, Liked Radios, radio group /
station row, saved YouTube playlist, recent search row) selecting it
and scrolling the sidebar so that row is centered in the viewport (at
least fully visible), and selects + scrolls the playing track's row in
the main pane. Origins without a sidebar entry (transient search query,
preview without saving, collection lists) skip the sidebar part
gracefully. If the origin view is already current it only
reveals/selects in place (no view rebuild); if the playing track was
removed from the origin playlist the view still opens with no row
selected. Hidden (not greyed) when the queue has no origin, the origin
playlist was deleted (delete remaps surviving origin indexes and drops
the origin when the origin playlist itself is removed), the origin view
is no longer resolvable, or the queue is empty. Contexts: now-playing
menu (transport and Player art), track row menu inside a playlist view,
queue row menu.

Destructive actions confirm once via shared `confirm_dialog`; renames
and new playlist use shared `prompt_text` (`dialog_prompt`); import/
export errors use `dialog_alert` (all `src\ui\dialog_component.*`).
Dialogs are normal owner popups (never `MessageBoxW`; no layered/veil
overlay and no app repaint on open/close): radius 8, border 1 px, DWM
corners/shadow, padding 20, 16 px semibold title, 32x32 close, buttons
32/min 88/gap 8, initial focus + Enter/Esc/Tab trap; destructive red
with Cancel focused; New YouTube Playlist label-as-placeholder; error
under field; action disabled when empty; picker shares surface/buttons/
focus/Esc. Close: `EnableWindow(owner, TRUE)` before `DestroyWindow`.
Clicks outside the card do not close.

## 6. Queue semantics

- Header reads `Queue · <origin name>` while a queue with known origin
  is loaded (persisted origin; lasts exactly as long as the queue
  across tab/mode switches and restarts), else plain `Queue`.
  Clicking the header title restores the origin view and reveals it
  in the sidebar. Origins without a sidebar row still navigate.
- Radio never mixes with themes: enqueueing/Play-Nexting theme tracks
  while a station sounds parks them in a pending theme queue (listed
  under "Up Next (starts with Next)"); Next starts it, Prev keeps
  walking stations. Playing a theme or a station, Stop, or Clear
  discards the pending queue.
- Player queue hides Format and Album columns while every loaded
  track is a YouTube track.
- Playback errors call `skip_after_error()` (next row, queue-length
  guard against all-failing loops).
- YouTube recommendations ("Recommended for you") are a separate
  section below the user's queue (queue panel and Player), never rows
  inside the user's queue: PlayQueue holds only user tracks,
  shuffle/repeat act on them alone, and starting a fresh user queue
  clears the section. The section is also available while the queue
  still has upcoming tracks so the user can play a recommendation on
  demand (click promotes + plays; hover `+` / drag / context menu adds
  it to the queue). Header count reads `N tracks` plus `· M
  recommended` while recommendations exist. The section header is
  `∞ Recommended for you` and carries the ON/OFF switch (same
  persisted `autoplay_youtube` setting as Options; OFF drops pending
  recommendations without interrupting playback). Generation: YouTube
  only (never radio or local files), no Repeat mode, batches of 20
  fetched when ≤5 remain, excluding queued, already-listed, discarded
  (this session, max 200) and recently played (last 50) tracks; a
  failed/empty fetch shows no section and is not retried for the same
  seed track. Rows are secondary text; the Liked `+`/✓ keeps its usual
  anchor and behavior, and a hover-only Add-to-Queue icon sits
  immediately left of it: `+` (or dragging the row onto my queue, or
  the row context menu) promotes it to my queue, double-click promotes
  and plays it, and Delete discards it for the session. At the
  natural/manual end of my queue the first recommendation is promoted
  and plays. In the transport bar a YouTube track shows
  `∞ Recommended for you: <tema> ›` only when no queued track follows
  the current one (never while playlist/queue tracks remain); clicking
  it opens the queue panel and scrolls to the Recommended for you
  section. Format and sample-rate detail show only for local files.

## 7. Navigation

- Single app-wide history: ←/→ buttons in the pane header (no ↑),
  Alt+←/→, mouse side buttons. Views only (playlists, folders,
  groups, confirmed searches, collection lists); restores scroll and
  selection; skips dead views; never touches playback or queue.
- Breadcrumbs carry no tab prefix: start at the sidebar section, end
  at the current view. Every earlier segment lists its children in
  main (collection-list view) instead of only revealing the sidebar.
- `Library | Explorer` is only ever painted for local views.
- `Go to song` (§5) is a view jump: it restores the queue origin view,
  marks + centers the origin row in the sidebar when one exists, selects
  + scrolls the playing row and pushes one history entry when the view
  actually changed; playback and the queue are untouched.
- Clicking a RECENT entry reopens cached results instantly; typing
  the query (or the in-field refresh button, online views) always
  runs a fresh search.

## 8. Columns (every table, every source)

No locked columns: every table gets drag-resize on header borders, a
right-click visibility menu, auto-fit/default widths and per-view
persistence in `AppSettings`; at least one column stays visible.
Paint, hit-test, menu and persistence share one per-view source.

| View | Persistence keys | Default visible |
|---|---|---|
| Local library | `visible_columns` + `library_column_widths` | `# Title Album Duration Format Bitrate Size Path` (Artist available hidden; Explorer shares these + `explorer_column_widths`). Narrow panes drop Size/Bitrate/Format from the layout only, per §9 "Library table columns"; the persisted mask is unchanged |
| YouTube playlist | `youtube_visible_columns` + `youtube_column_widths` | `# Title Playlist Duration` |
| YouTube playlist search | `youtube_search_visible_columns` + `youtube_search_column_widths` | `# Playlist Link` |
| YouTube song search | `youtube_song_search_visible_columns` + `youtube_song_search_column_widths` | `# Title Duration` |
| Radio | `radio_visible_columns` + `radio_column_widths` | `# Station Format` (allowed: Station, Tags, Country, Format) |
| Queue | `playlist_column_widths` + shared mask | `# Title Artist Album Duration Format` |

The Playlist column is force-hidden inside a single playlist and in
song search; it survives only in mixed lists (e.g. Liked Songs) when
a row carries playlist data, and in playlist search results. `#` is
list position everywhere except inside a single smart album, where
it is the tag track number. Explorer folder-only listings hide
Album/Duration/Format/Bitrate/Size; entering a folder with tracks
brings them back. Explorer default sort is Title, folders first.

## 9. Measures (single table — values from code; only home for measures)

| Item | Value |
|---|---|
| Window | min 960x520 logical, default 1120x720; main pane min 600 |
| Spacing scale | 4/8/12/16 logical px; >= 8px between controls/blocks |
| Sidebar row | 40 logical px; tile 32x32 at left+22 (children +16), label at +62 (child rows past their parent label); section label at +28, chevron at +4, action button 24px at right edge (right-28..right-4); 16px gaps between sections |
| Sidebar playing/origin rail | 3px accent bar at row left+3, inset 6px top/bottom; only marked (playing source/queue origin) rows draw it, selected non-playing rows do not |
| Source tabs | 32px segmented button, 13px label, accent fill when active; corner radius 8 outer track / 6 selected segment (`ui_metrics::kSegmentRadius` = `kRadiusControl`, `kSegmentInnerRadius` = `kRadiusSmall`, standard button corners — never a capsule/pill; sizes and hit rects unchanged) |
| `Library \| Explorer` | 26px segmented button, 12px label, soft gray selected fill, no accent; corner radius 8 outer track / 6 inner segment (same `kSegmentRadius`/`kSegmentInnerRadius` tokens as the source tabs — never a capsule/pill; hit rects unchanged) |
| Track row | 46 logical px, two-line Title: 34px rounded thumbnail (edge-to-edge, 1:1 blit, rounded clip, no ring), bold title over artist/channel subtitle |
| Queue rows | Same two-line treatment and row states, without album art (compact sidebar row 42 logical px) |
| Liked `+`/✓ anchor | Main + Player full queue: 20x20 box, right edge 8px (scaled) left of Duration (else Format; else right-edge fallback), layout spacer = box + gap from the same rounding before the anchor column (box left edge lands on the previous column's right edge, never inside it). Compact queue sidebar: 16px box, right edge 6px left of the duration text, reserved on every row. Explorer folder chevron shares the main-table rect |
| Library table columns | Fixed/compact logical widths: # 48/44, Duration 58/60, Format 56/48, Bitrate 72/62, Size 72/60. Flex weights: Title 40, Artist 18, Album 24, Path 20. When the flex width left for Title/Album/Path would drop below 430 logical px, Size, Bitrate, then Format drop out of the layout in that order (persisted visibility mask untouched) until it fits or no candidate remains; the anchor column never drops |
| Player artwork placeholder | Music-note glyph at 28% of the cover tile edge (min 18 logical px), centered in the tile; `text2` when a track is loaded, disabled glyph when nothing is playing |
| Drag grip | 2x3 dots at far right of playlist rows |
| Fonts (`ui_style.h`) | Title/wordmark 15px 600; hero 24px 600; section 11px 600 uppercase via label; body 13px 400, body_strong 13px 600; small 11px; button 12px 600; icons 14/10/18/20. Zoom 90–110 (100 = classic 110% scale). All Segoe UI Variable |
| Row states | Playing: accent title + rail + 3-bar EQ beside `#` (animated playing, frozen paused, absent stopped; `#` never replaced). Selected: stronger neutral fill (`selected > hover`); hover: subtle fill + `+`. Playing-row rail is exclusive — section headers get band + top border only, no rail |
| Volume | 5-step snapping (drag/wheel), percentage pill while dragging and ~1.2s after |
| Player switch | Caption bar, left of minimize, 32px gap; stacked layout below 860px window width |
| LightAPO chip | Caption bar, 12px left of the Player switch, same height and font (button 12px 600) as the switch; absent LightAPO = no chip and no gap. Shortens to `EQ On`/`EQ Off` at <=960px window width or when the full label does not fit beside the title, before overlapping title/caption buttons |
| Options gear | NOT in the caption bar (F4). Library: far right of the toolbar strip, 24px square, right margin 16, vertically centered on the 56px strip; the search field's right anchor clears it by 20px+. Player: far right of the right queue panel header row, 24px square, right margin 16, vertically centered in the 40px header; the queue `Clear` button and header action shift left to leave a 32px reserve. Opens Options in both modes; hit/hover/press use the same stored rect |
| Sidebar row states | Playing source / queue origin: accent label + subtle accent-tinted background (`style_current_side`) + 3px left accent rail; NO icon marker (leading icon/cover unchanged; no EQ bars, no right-edge glyph). Selected: neutral gray background (`style_selected_side`) like the main list; selected wins the background, label stays accent when the row is also playing/origin. Hover: subtle neutral fill. Counts/grips unchanged (text2, dragging accent) |
| Toolbar strip | Library: 56px under the caption. Player: removed (0px; body starts at the caption, scanning bar rides the caption bottom edge) |
| Setup window | 560x396 logical |
| Tray panel | 324 logical px wide; card content inset 12px on both sides; one progress bar edge-to-edge with times below (current left, duration right); controls row: Shuffle at the left content edge, transport centered, speaker at the right edge opening an in-panel vertical volume popover (percent + slider on one center axis with the speaker; clicking the speaker again toggles mute, shown with the E74F mute glyph); Liked is an icon-only button at the title's right edge; Open row icon aligns with the card content's left border; radio shows LIVE instead of progress and no Shuffle |
| Marquee | Border-only (accent, 1px), clipped to rows area; no fill over rows |

## 10. Theme

Options > Appearance > Theme: `System | Light | Dark`, persisted as
`theme_mode` (0/1/2 in `src\core\settings.h`, applied in
`src\ui\theme.cpp:load_theme`). System follows the Windows light/dark
setting and reloads on `ImmersiveColorSet`; Light/Dark force the
palette. Accent follows the Windows accent color. Colors only via
`Theme`/`style_*` in `ui_style.h`; no hardcoded state colors. Text
hierarchy stays distinct: titles, section headers, body/values,
hints, status.

## 11. Search / preview / save lifecycle (every source, one pass)

Toolbar search transforms per source (placeholders: `Search library`
/ `Search YouTube songs` / `Search YouTube playlists` /
`Search radio stations`), with per-source query, clear/Esc handling,
running indicator and empty-state copy. YouTube search defaults to
songs; the `Songs | Playlists` switch re-runs the current query.
Any new online source implements search -> play/preview unsaved ->
explicit save -> rename -> delete (confirm) -> persistence ->
empty/running/error states -> tests, in one pass.

## 12. Visual verification gate (every UI change)

Lean QA default per edit: one build/test pass and, for a UI change, inspect only the changed surface (at most 1-2 captures); rely on existing regression assertions; full matrices, pixel sweeps and coverage audits are pre-release only. Never weaken or delete a test to pass.

A UI change is incomplete until a reviewed capture passes. Capture
source: your own test/sandbox instance when the phase allows it, or
ask the user for a photo. Without a capture, report
"not visually verified" — never claim done from compilation alone.
Method: canonical elevated QA in `windows_tools\AGENTS.md`.

1. Build + tests (`scripts\build.bat` -> `TEST_OK`, `BUILD_OK`).
2. Phase 2 only (parent session): delivery per `AGENTS.md` / release
   skill Steps.6 (fresh build to the launched copy, relaunch, verify
   process/title + hash vs `build\`).
3. Capture changed surfaces at default, minimum (§9) and maximized
   sizes: alignment, gutters, hierarchy, no overlap/clipping.
4. Capture held states where relevant: marquee held/released, volume
   indicator, transport hover, column resize/menu/persistence,
   search/save lifecycle, long-name prompt, Explorer toggle, app-icon
   surfaces after fresh relaunch when `app_icon.*` is touched.
5. Check light and dark when colors/styles change (via the Appearance
   selector above; never commit a forced theme).
6. Verify hit rects match painted rects by clicking after
   resize/DPI/mode switches.
7. Run the cases in `lightmusic-ux-regression` for the touched areas
   — full analogous matrix, not one surface.
8. Safe testing per `windows_tools\AGENTS.md`; back up and restore
   any user files mutated; remove only temp files created.
9. Tray mini panel (windowless renders — required for every mini-panel
   change before calling it done): the tests executable carries a
   render mode that paints the real panel code with fake snapshots
   and writes PNGs, creating no window, touching no user data, and
   coexisting with the running app. Generate with
   `build\LightMusic-tests.exe --render-tray build\qa\renders` (default
   light-96 pass; append `all` for the light/dark x 96/144 matrix)
   (gitignored), then open and review every PNG (states: playing,
   paused, volume popover open, radio, no queue, long texts, long
   duration, liked, muted). The render
   TU unity-includes `tray_panel.cpp`, so it always reflects the
   shipped painting code; it does not cover window placement,
   interactions, or real corner clipping (PNG corners are square). The
   Options dialog uses the same windowless pattern via
   `build\LightMusic-tests.exe --render-dialogs build\qa\renders`
   (Options variants + shared dialog/picker previews; default light-96,
   `all` for full matrix). The main window (Library and Player modes)
   renders the same way via
   `build\LightMusic-tests.exe --render-main build\qa\renders`
   (populated, empty, scanning, long texts, volume 0/100; default
   light-96, `all` for full matrix). Windowless flows:
   `build\LightMusic-tests.exe --qa-ux build\qa\qa-ux` and
   `--qa-clicks build\qa\clicks`; every main-window visual change is
   reviewed through those PNGs before calling it done, in addition to
   the phase-2 capture.

Never ship with: misplaced controls after resize/DPI/mode change,
double-tinted rows, stuck hover/drag/marquee states, unreadable
columns at supported sizes, click targets off their painted rects,
or a running exe that is not the fresh build (phase 2).
