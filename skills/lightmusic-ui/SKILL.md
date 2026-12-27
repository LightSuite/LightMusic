---
name: lightmusic-ui
description: Mandatory UI rules and visual verification workflow for LightMusic. Load before any layout, paint, input, theme, sidebar, list, transport or dialog change.
---

# LightMusic UI - Hard Rules and Verification Gate

Any UI change is incomplete until this document's gate passes. Never report a
UI change as done based only on compilation or "it looked fine after a second".

## Hard Rules

### Paint compositing
- Draw into the off-screen `Canvas` DIB; publish with one `BitBlt` in
  `Canvas::end`. Never draw direct to the window DC.
- Each row paints **one** background tint (selected focused / selected /
  current / hover / alternate) and the current-row accent bar; never two fills.
- Rubber-band marquee: border only (`theme.accent`, 1 logical px) clipped to
  the rows area. No translucent fill over selected rows.
- Hover glow (transport play/pause and buttons) uses `Theme` accent blends only,
  static (no continuous animation), crisp on light and dark themes.
- Round shapes/text use the shared `Canvas`/DirectWrite helpers and `UiFonts`;
  no ad-hoc GDI fonts, no pixelated hand-drawn glyphs.

### Resize / maximize / restore
- `WM_SIZE` and `WM_DPICHANGED`: relayout, full-client invalidate, synchronous
  `UpdateWindow` when visible. Window class keeps `CS_HREDRAW | CS_VREDRAW`.
- `paint` syncs `client_w_/client_h_` and relayouts if the real client size
  differs from the cached one.
- Keep DWM's native transitions enabled; do not disable OS window animations.
  Transient maximize/restore cross-fade is handled by Windows itself and is not
  a reason to alter the app's repaint pipeline.
- Layout minimums: main pane >= 600 logical px; window >= 960x520 logical;
  sidebars yield first. Verify at default 1120x720, minimum 960x520 and
  maximized.

### Input and hit testing
- All clickable rects come from the same layout as paint. After a layout change
  re-test every affected hit target (toolbar, search, chip, toggle, pane-header
  actions, sidebar tabs, playlist, transport, list header/rows/scrollbar,
  splitters).
- Press/drag state clears on capture loss, mouse leave, focus loss and destroy.
- Volume: 5-step snapping, wheel ±5, floating percentage pill while dragging
  and ~1.2 s after a change, clamped inside the bar.
- Sidebar hover hit changes must compare every hit discriminator (`kind`, root,
  child, playlist, **youtube**, smart_kind, smart_index); missing one leaves
  the previous row highlighted or hides hover.
- Right-click header opens the checkable column menu; Explorer mode keeps
  folders before files; folders open, files play.

### Column system (every table, every source)
- **No table may ship with columns locked by default.** Every table gets drag
  resize on header borders, a visibility menu (right-click header), auto-fit/default widths, and per-view persistence in
  `AppSettings`. At least one column always stays visible.
- Adapted presets and persistence keys:
  - Local library: `visible_columns` + `library_column_widths` (`# Title Album
    Duration Format Bitrate Size Path`; `Artist` is available in the menu but
    hidden by default because artist renders under the title). Explorer uses
    the same Library columns/style plus `explorer_column_widths`; its folder
    rows render through the Title cell with the shared rounded accent tile,
    bold name, subtitle and right chevron, and default sort is Title with
    folders kept before files.
  - YouTube playlist: `youtube_visible_columns` + `youtube_column_widths`
    (`# Title Playlist Duration`; `Channel` hidden under the title).
  - YouTube playlist search: `youtube_search_visible_columns` +
    `youtube_search_column_widths` (`# Playlist Link`).
  - YouTube song search: `youtube_song_search_visible_columns` +
    `youtube_song_search_column_widths` (`# Title Duration`).
  - Allowed masks (`kVisibleColumnsAllowed`, `kYouTube*ColumnsAllowed`) keep
    hidden-by-default columns togglable from the column menu.
  - Radio / RadioSearch: `radio_visible_columns` + `radio_column_widths`
    (`# Station Tags Country Format`; default `# Station Format`).
  - Queue / playlist sidebar: `playlist_column_widths` + shared mask
    (`# Title Artist Album Duration Format`).
- Column labels, visibility masks, resize hit-testing, header menu, paint and
  persistence must come from the same per-view source of truth. New views adopt
  the whole matrix in one pass (resize + menu + persistence + tests), not only
  the one table mentioned in feedback.

### Search, preview, save, edit and delete UX (standard for every source)
- The toolbar search box transforms with the active source: local views filter
  live as you type; YouTube views search **songs by default** and expose a
  `Songs | Playlists` segmented switch immediately right of the search box in
  the toolbar (same query re-runs on switch); Radio views search stations on
  Enter. Each search state has its own query string, placeholder (`Search
  library` / `Search YouTube songs` / `Search YouTube playlists` / `Search
  radio stations`), clear/Esc handling, running indicator in the pane header,
  transport status and source-specific empty-state copy.
- Every main track row has a hover-only neutral `+` at the far right (before
  the scrollbar) that adds the row to the source's default `Liked Songs`
  (radio stations go to `Liked Radios`) and becomes a green `✓`. Clicking the
  green `✓` opens the themed playlist picker
  popover (`Add to playlist`): search, `New playlist`, `Saved in` Liked Songs,
  `Your playlists`, multi-select toggles and Cancel/Done; Done applies all
  add/remove changes at once so a track can live in multiple playlists. The
  right-click `Add to Liked Songs` item mirrors adding and flips to `Remove
  from Liked Songs` for tracks already liked (library, custom playlists, queue
  and transport menus). Track context menus
  include Play, Play Next, Add to Queue, Add/Remove from Liked Songs, Add to Playlist /
  Add to YouTube Playlist submenu, Remove from Playlist, Go to Artist / Go to
  Album / Open Folder (local), Copy Link/Path and Reveal in Explorer. The
  transport now-playing block shows the same green liked check and has a
  right-click menu for the current track with the same actions.
- Row state hierarchy (Spotify reference): playing row = accent title + animated
  3-bar equalizer; clicked/selected row = stronger neutral gray fill; hover row =
  subtle gray fill. Keep selected clearly stronger than hover and never reuse
  the accent tint for selection. Non-playing rows keep their track number in
  `#` (no play glyph for hover/selection).
- Main-list row layout (Spotify reference): taller two-line rows (~46 logical
  px) with a rounded album-art thumbnail in `Title`, bold title above and
  small secondary artist/channel underneath; local artwork decodes on a
  background worker (`row_artwork.*`) and never blocks paint; YouTube rows
  paint their downloaded CDN thumbnails (worker-side WinHTTP, disk-cached),
  radio uses the themed note placeholder. Row thumbnails paint edge-to-edge with a
  rounded clip (no card/border halo) and blit 1:1 from the decoded edge, so
  hover/selected/alternating rows stay sharp and halo-free. The right `Playlist`
  sidebar (compact and Player full-width queue table) uses the same two-line
  title/artist rows and state colors, without album art; the full-width Player
  queue reserves the same trailing action strip as the library table so the
  liked check / hover `+` sits at the far right before the scrollbar (clicking
  `+` adds to Liked Songs, clicking the check opens the multi-playlist picker,
  and the queue context menu toggles Add/Remove from Liked Songs). The Player
  Liked chip opens its playlist picker above-right of the chip (left aligned,
  extending right) instead of dropping over the art/bottom edge. Section
  headers are a subtle band + top border with no vertical rail; the accent
  left rail is exclusive to the playing row (plus equalizer and accent title),
  so album/section headers and the playing row are clearly differentiated.
  Player workspace: caption bar carries a text-only `Player`/`Library` switch
  left of minimize with a wide 32 logical px gap (transport queue toggle
  hidden in Player); large cover + now-playing info + Liked chip left, queue
  right; narrow windows stack the compact cover strip above the queue.
- **Playing or opening a search result never auto-saves it to the sidebar.**
  YouTube song results play on double-click (single result queues only that
  song) and right-click offers Add to YouTube Playlist / New Playlist...;
  playlist results double-click to open a temporary preview (`youtube_preview_`)
  that is not persisted and does not appear in the sidebar, with `Save Playlist`
  in the **right queue/sidebar header** (left of Clear). Radio search
  double-click plays immediately; the row `+` button and right-click menu offer
  `Add to Liked Radios` (no pane-header add button; radio search rows never
  show a pane-header save action).
- **Saved-item management / playlist actions:**
  - YouTube playlist search rows: `+` saves the playlist in background and
    stays in the search results (no navigation, so several can be saved in a
    row); check marks saved playlists and opens the saved playlist; context
    menu has `Save Playlist` when unsaved; never treat a playlist URL as a
    song/radio like.
  - Saved YouTube playlists: `Rename...` and `Remove` live in the sidebar
    right-click menu (no Rename/Delete buttons in the library pane header);
    `Liked Radios` rows keep `Rename...` / `Delete` pane-header actions when
    selected. Destructive actions confirm through `confirm_dialog`; renames
    use `prompt_text`.
  - YouTube playlists are editable: `Add to YouTube Playlist` (existing or
    `New Playlist...`) from search results/tracks, `Remove from Playlist` inside
    a saved playlist, `+` offers `New Playlist...` and `Add Playlist by URL...`.
  - Default `Liked Songs` (Local saved playlist, YouTube `local_liked` playlist)
    and `Liked Radios` (radio user list) are auto-created, protected from
    rename/delete and are the default target of the row `+` button and
    `Add to Liked Songs` menu action (radio uses `Add to Liked Radios` /
    `Remove from Liked Radios`); row action for songs is `+` -> Liked, check ->
    playlist picker, with the button at the far right on every list/queue
    surface. Context menu label switches to `Remove from Liked Songs` when
    liked and toggles/removes accordingly.
  - `Save Playlist` / `Rename...` / `Delete` actions belong to the surface they
    affect: queue header for preview save, sidebar context menu for saved
    playlist management.
- **Playback context:** Library/Song search single row -> only that track;
  multi-selection -> only selected tracks (double-click preserves selection
  when clicking a selected row); local saved playlist and YouTube playlist
  (saved or preview) single row -> whole playlist starting at that track;
  multi-selection there -> selected; radio -> single station. Enter, double
  click, Play Selected and context `Play` must use the same selection-aware
  path (`App::play_visible_rows`), never "play whole visible list" fallback.
- Pane-header actions (`ID_HEADER_ACTION1/2`) are right-aligned before the
  toggle/title, hidden when not applicable, recomputed on selection/view/state
  changes, and the title's `right_limit` reserves their width. `Library |
  Explorer` is only shown in local views (hidden in Radio/YouTube headers).
  YouTube saved playlists have no Rename/Delete pane-header buttons; the
  preview Save Playlist button lives in the right queue header and must expose
  the same hit rect via `control_at`/paint/invalidate updates.
- Any new online source must implement this full lifecycle in one pass:
  search → play/preview unsaved → explicit save → rename → delete (confirm) →
  persistence → empty/running/error states → tests.

### Sidebar, playback markers and queue semantics
- Sidebar has a fixed top `Local | Radio | YouTube` segmented switch
  (`SourceSidebar::set_tab`), auto-selected from the view mode; clicking a tab
  also switches the main view to that source. Only the active source's rows
  scroll below it. Sidebar order per tab: Local = LIBRARY (All Tracks, Liked
  Songs), one collapsible `SMART VIEWS` container holding Artists/Albums/Genres,
  PLAYLISTS (saved, Liked excluded), MUSIC FOLDERS. Radio = Liked Radios,
  LightMusic Radios, then `LAST SEARCHES`. YouTube = Liked Songs, `LAST SEARCHES`
  explicit `LAST SEARCHES (SONGS)` / `LAST SEARCHES (PLAYLISTS)` headers,
  10 each), then `LIKED PLAYLISTS`
  subheader + remaining saved playlists. History is persisted, most recent
  first; clicking an entry reopens cached results instantly, while typing the
  query in the search box (or the in-field refresh button, online views only)
  always runs a fresh search. Switching source tabs restores
  the last YouTube/Radio search with its results — never clear it on tab
  switch. Playlist rows use a neutral playlist glyph (never a play
  triangle) and local/YouTube playlists can be drag-reordered, persisted in
  settings/store. Every reorderable playlist row shows a 2x3 dot grip at the
  far right (stronger on hover/selection, accent while dragging); the accent
  insertion line must be painted for every drop position **regardless of
  whether the tab needs a scrollbar** (never hide it inside a
  `need_scrollbar_` branch); cursor becomes `IDC_SIZEALL` once dragging.
  Local and YouTube playlist rows support multi-selection (Ctrl+click toggle,
  Shift+click range from the last clicked row, skipping protected `Liked
  Songs`); selected rows share the single sidebar selection tint and one
  context-menu/Delete confirmation removes all selected non-protected
  playlists. Clicking elsewhere, tab switches and list changes clear it.
  MUSIC FOLDERS rows support the same batch pattern for playback: hold-drag
  selects a contiguous range (with edge auto-scroll), Ctrl+click toggles,
  Shift+click ranges from the last clicked folder; selected rows share the
  single sidebar selection tint and the context menu offers `Play N Folders`
  / `Add to Queue` over the de-duplicated track union. A short plain click
  still opens the single folder on mouse-up.
  `Library | Explorer` must never be painted for Radio or YouTube views.
- Playing source marker: solid `theme.accent` icon + semibold label, no filled
  row background, no hardcoded colors. YouTube playlist rows use the solid play
  glyph (`glyph::kPlaySolid`); radio/local rows tint their existing icon.
- The currently playing row paints animated 3-bar equalizer bars beside the
  track number (never covering/replacing it) in both the main table
  (`TrackList`) and the queue table (`PlaylistSidebar`, narrow and Player
  full-width); paused/stopped rows show only their track number (never a play
  glyph). Animation ticks on the 100 ms timer and invalidates only the current
  row rects.
- Playing a radio station replaces the right queue with that single station row
  (no stale local/YouTube track marked current); stopping radio or Next/Prev
  clears the live queue row. ReplayGain on-the-fly analysis resolves YouTube
  `youtube:` paths to the cached file; radio streams use `rg_default_db` (never
  a stale queue track's gain).

### Dialogs and edit fields
- Size child controls (`layout_prompt`) before `EM_SETSEL`/`SetFocus`; an EDIT
  selected while still at its 10 px creation size scrolls to the end and clips
  long prefilled names to their tail.
- EDIT controls are unthemed (`SetWindowTheme(edit, L"", L"")`) so
  `WM_CTLCOLOREDIT` paints background+text in one pass; parent dialogs keep
  `WS_CLIPCHILDREN`.

### Text, spacing, colors
- 4/8/12/16 logical px spacing; >= 8 px between controls/blocks; 12 px list
  gutter around scrollbars.
- Text hierarchy distinct: titles (semibold large), section headers (small
  uppercase semibold secondary), body/values, hints/metadata (small secondary),
  status/feedback (small semibold accent), error (red semantic). Never render
  everything in one style/color.
- Colors only via `Theme`/`style_*` in `ui_style.h`; follows Windows light/dark
  and accent, reloads on `ImmersiveColorSet`. No theme switch.
- All UI strings in English; no literal tutorial text, short contextual hints.

## Mandatory Visual Verification Gate

Run this for **every** UI change. Do not skip steps because a diff looks small.

1. **Build and test**
   ```powershell
   cmd /c scripts\build.bat
   ```
   Require `TEST_OK <n> checks` and `BUILD_OK`.
2. **Phase 2 only (parent session): stop old instance, relaunch latest build** (phase 1 stops at step 1 + static review and reports what was not verified live)
   ```powershell
   Get-Process LightMusic -ErrorAction SilentlyContinue | Stop-Process -Force
   Start-Process .\build\LightMusic.exe
   ```
   Verify title `LightMusic v<version>`, then leave it running at the end.
3. **Inspect the changed surfaces** (PrintWindow or equivalent) at the default
   size and at minimum 960x520: alignment, gutters, text hierarchy, no
   overlapping/clipped controls or unreadable columns.
4. **Exercise the changed interaction** using real messages/input (or the
   window's own event path) and capture the *held* state when relevant:
   - Marquee: press on a row, drag over rows, capture while button is held
     (rows single-tinted, border-only rectangle, no double-colored block),
     release, capture again (marquee gone, only selection tints remain).
   - Volume: drag/wheel and capture within the indicator window; verify 5%
     steps and pill clamped in view.
   - Transport hover: hover play/pause and capture (halo visible, no stuck glow
     after moving away).
   - Right playlist: double-click row jumps, Delete removes, Clear empties.
   - Column system (any new view): drag-resize a column border, right-click the
     header, toggle columns off/on, verify
     reflow and persistence in config.ini; verify radio, YouTube playlist,
     YouTube search, local and queue tables all expose it.
   - Source search/save lifecycle (if touched): run a directory search, verify
     the running indicator, preview/play without saving, save from the pane
     header, rename/delete a saved item, and confirm the sidebar/preview state
     matches.
   - Prompt dialogs: open Rename on an item with a long name and verify the
     whole initial text is visible (not scrolled to its tail).
   - Explorer (if touched): toggle mode, navigate folder via double-click and
     breadcrumb/Up, filter, verify Library mode untouched with `explorer_view=0`.
   - LightAPO chip (if touched): click with LightAPO hidden in tray; it must
     open visible and fully painted (no black frame).
   - App icon (when `app_icon.*`, class icons, `WM_SETICON` or tray code is
     touched): after a **fresh relaunch**, capture the taskbar button, the
     tray icon, the titlebar icon and the toolbar icon in one screenshot and
     confirm all four show the current system accent. Win11 caches the
     taskbar button icon per exe path at creation, so a pre-existing launch
     or an old cache can look stale; if only the taskbar button lags while
     the other three match, verify with a renamed copy of the exe before
     changing code (see `lightmusic-engineering` SKILL, App Icon rules).
5. **Check both themes** when changing colors/styles. Light is the system
   default here; inspect dark via the theme code/palette or a temporary theme
   switch if needed, never commit a theme toggle.
6. **Verify hit-test alignment** visually and by clicking (no off-by-one or
   stale rect after resize/mode switch).
7. **Run the UX regression matrix from
   `skills/lightmusic-ux-regression/SKILL.md`** for every change touching
   playback context, liked actions, search/save, playlists, drag affordances,
   header actions, artwork or list states. Do not stop at the one surface named
   in the request: verify Library, custom playlist, YouTube song search, YouTube
   playlist/playlist search, queue/Player and sidebar Local/YouTube tabs (with
   and without scrollbar), plus right-click row and album art menus and popup
   placement in one pass.
8. **Safe live testing**: target only specific LightMusic/picker HWNDs with
   `PostMessageW`; never send `Esc`/keys/clicks to `GetForegroundWindow()` or
   the desktop (it may hit the agent UI and cancel the agent). Back up and restore
   any user files you mutate (`youtube_playlists.txt`, playlists, config,
   liked state, drag order); remove only temp files you created.
9. **Cleanup (phase 2)**: remove temp captures/test data, restore the user's config
   (roots, volume, library state), copy the fresh `build\LightMusic.exe` to the
   installed copy the user launches (`%ProgramFiles%\LightMusic\LightMusic.exe`,
   or run the full `build\LightMusicSetup.exe` install), relaunch and leave the
   installed latest build running. Verify title/version, PID and exe hash match.

## Never Ship If Any Of These Is True

- A control, bar or glow is left misplaced at an old position after a resize,
  DPI or mode change (the OS's own maximize/restore cross-fade is not an app
  bug and must not be "fixed" by disabling animations).
- A selected row or marquee area is tinted twice.
- A hover/pressed/marquee/drag state survives after the pointer leaves, mouse
  up, capture loss or mode change.
- A column header is unreadable/empty at supported window sizes with default
  columns; or a control overlaps/clips at 960x520 or maximized.
- A click target does not match its painted rect.
- Tests fail, warnings were ignored, temp files/processes remain, or the
  running exe is not the fresh build.
