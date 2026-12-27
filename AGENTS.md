# LightMusic - Agent Guide

LightMusic is a tiny, native C++17/Win32 local music player for the Light
suite. Songbird / classic iTunes / Windows Media Player layout: source sidebar
left, virtual library track table in the main pane, transport/now-playing bar
at the bottom, compact top toolbar with instant search. Portable single exe,
no service, driver or admin rights required by the app; optional all-users
custom Win32 setup/uninstaller (`build\LightMusicSetup.exe`, per-machine
install with UAC elevation); optional read-only integration with LightAPO when
installed.

## Portable agent rules (self-contained)

This repo is self-contained: these rules apply in any clone, on any machine, with any agent tool or none. Optional user-level or workspace-level rules may add to — never replace — this block; where layers conflict, the session's precedence chain applies and the lower copy must be fixed in the same task. A rule needed everywhere is repeated verbatim so the repo stays workable without those files.

- Precedence: explicit user request > safety/Safe testing > this file > active repo skill > memory/history (never normative).
- Safe by default (phase 1): investigation, tests, subagents, audits and docs-only work do not launch/close/kill/elevate/install/schedule apps, send synthetic input, trigger UAC, or touch the user's live session. Pure tests, static review, sandbox runs and attach-only measurement only; report what was not verified live.
- Delivery (phase 2): only the parent session, only for code changes, only with the user present or on explicit request in this session. An explicit in-session request from the user to do work in the running app (close it, rebuild, reinstall, relaunch) IS that phase-2 authorization: execute it directly, do not re-ask and do not stall on phase-1 rules — phase 1 remains the default only absent such a request. Subagents never deliver; they hand back build + checks + what was not verified live. A phase-2 code edit ends with the local rebuild installed/running (the copy this machine actually runs) left open for the user to test, with checks reported. Docs/rules-only and audit tasks end at phase 1 with a plain report.
- Context zoom in debugging, fixes and edits (micro/macro): zoom in (micro) = smallest repro and exact call site before changing code; zoom out (macro) = who contains/controls it, who consumes the result, and shared state (caches, registries, handles, config) before editing shared infrastructure. A symptom in several surfaces ⇒ shared layer, zoom out; in exactly one place ⇒ zoom in. Enumerate every consumer/writer and re-check aliasing, cache-key completeness and cross-context reuse. Declare the level when diagnosing (not for trivial edits). This condensed form is the portable method; a fuller method in optional user-level rules may expand it when present, never contradict it.
- Git/language: never commit/push/tag/publish unless explicitly asked; Conventional Commits in English. Chat in Spanish; code, docs and artifacts in English.
- Verification/tests by phase: while iterating, compile only (use the repo's fast/skip-tests build path when one exists) and run only the pure test exe when pure logic changed. The full gate — complete build, full test set, installer/sandbox and visual checks — runs at phase-2 delivery, pre-release or release only; never run slow or invasive suites per iteration. Report actual output; if a check was not run or failed, say so plainly.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build `build\LightMusic.exe`, `build\LightMusic-tests.exe` and `build\LightMusicSetup.exe`, then run the tests (`TEST_OK`, `BUILD_OK`). `scripts\build.bat skip-tests` = compile only, does not run tests (iteration fast path) |
| `build\LightMusic.exe` | Launch the app |
| `build\LightMusic.exe --minimized` | Start hidden in the tray |
| `build\LightMusic-tests.exe` | Run pure logic + decoder smoke tests directly |
| `build\LightMusicSetup.exe` | Custom installer UI (elevates on Install); `--uninstall` opens the uninstaller UI |
| `build\LightMusicSetup.exe --unattended [--dir <path>] [--no-system] [--no-shortcuts] [--no-launch]` | Silent install for QA/sandbox |
| `scripts\release-local.ps1 -BackupDir <dir>` | Build, test, package portable zip + custom setup + `.sha256` |

## Versioning

- Single source of truth: `src\app_version.h` (`LIGHTMUSIC_VERSION_MAJOR/MINOR/PATCH`,
  `LIGHTMUSIC_VERSION_ANSI`, `LIGHTMUSIC_VERSION_WIDE`).
- Window title shows `LightMusic v<version>`; resource VERSIONINFO uses the
  same header. Bump only `app_version.h`; `scripts\release-local.ps1` syncs the
  `src\app.manifest` and `src\setup\setup.manifest` identity versions to
  `<version>.0` automatically at release time, and CI validates only
  `app_version.h` against the tag.

## Architecture

- `src\main.cpp` - `wWinMain`: DPI awareness, `--minimized`, single-instance
  mutex (`Local\LightMusic.SingleInstance`), GDI+/DirectWrite init, loop.
- `src\app.*` - application controller: settings, library roots, background
  scan, cache, playback queue, LightAPO status polling, tray, imported YouTube
  playlists and their background import/download workers.
- `src\core\` - pure logic, unit-tested:
  - `track.*` - `Track` metadata struct and display fallbacks.
  - `tags.*` - fast header tag readers (ID3v1/v2, VorbisComment, MP4 ilst,
    RIFF INFO, AIFF, WMA basics); `inspect_audio_file` fills a `Track`.
  - `scan.*` - supported extension list and recursive folder walk.
  - `library.*` - in-memory index, filter + sort query, totals.
  - `cache.*` - versioned library cache text/binary serialization.
  - `playlist.*` - queue, shuffle/repeat, advance/previous, insert-next.
  - `explorer.*` - optional Explorer (folder) view helpers: folder entries,
    breadcrumb segments, path containment/parent.
  - `smart_views.*` - Artists / Albums / Genres grouping and filters.
  - `m3u.*` - M3U8 parse/format.
  - `cue.*` - cue sheet parse (FILE/TRACK/INDEX 01) and scan-time expansion
    into virtual segment tracks (`#cueNN` fragment paths + `cue_start_sec`/
    `cue_end_sec` on Track). Mode is `cue_import_mode` in config.ini
    (Options > System > Cue sheets segmented control; changing it rescans):
    1 = replace covered files (default), 2 = add alongside, 0 = ignore.
    The library cache always stores physical tracks; segments re-derive
    per scan. Playback resolves the real file, seeks to the segment start
    after open, and advances at the segment end (App timer).
  - `artwork.*` - embedded cover-art extraction (ID3/FLAC/MP4/Ogg/WAV/AIFF).
  - `format.*` - duration, sizes, bitrate, sample rate formatting.
  - `settings.*` - `AppSettings` INI parse/format (`playlist_sidebar`,
    `sidebar_width`, `playlist_sidebar_width`, `explorer_view`, `player_mode`,
    `visible_columns`, `tray_quick_panel`, `imported_file`).
  - `youtube.*` - pure YouTube URL parsing, `youtube:<videoId>` track paths,
    yt-dlp listing parsing (JSON-escaped fields) and `youtube_playlists.txt`
    serialization.
  - `radio_search.*` - Radio Browser API path/percent-encoding and a small
    JSON parser for `/json/stations/search` (keeps checked, non-HLS MP3/AAC
    streams; ignores OGG/Opus/FLAC/WMA and broken stations).
- `src\platform\` - Win32 integration:
  - `util.*` - QPC time, paths, file helpers.
  - `storage.*` - `%APPDATA%\LightMusic\config.ini` and `library.cache`
    (atomic temp + replace writes).
  - `playlist_store.*` - saved `.m3u8` playlists under
    `%APPDATA%\LightMusic\playlists`, M3U8 import/export, name sanitizing.
  - `artwork_cache.*` - WIC decode + LRU HBITMAP thumbnail cache for cover art.
  - `decoder.*` / `decoder_mf.*` / `decoder_vorbis.*` / `decoder_opus.*` /
    `decoder_aiff.*` - decoder interface + factory, Media Foundation (MP3, WAV,
    FLAC, AAC, M4A, ALAC, WMA, MP2), stb_vorbis (OGG), bundled
    libogg/libopus/opusfile (Opus), AIFF PCM reader.
  - `player.*` - worker thread, WASAPI shared-mode output, seek, volume,
    pause/resume, track-end notification, optional next-file preload.
  - `lightapo_bridge.*` - optional LightAPO detection/status/open; read-only.
  - `lightlink.*` - vendored LightLink bus (`%LOCALAPPDATA%\LightSuite\link`):
    publishes the `music` state (`playing`, `paused`, `track`, `artist`,
    `position`, `duration`, `volume`, `queue_count`, `shuffle`, `repeat`,
    `log_volume`, `replaygain_enabled`, `visible`) and drains `music` commands
    (`play_pause`, `next`, `prev`, `stop`, `volume_set`, `seek`,
    `toggle_shuffle`, `toggle_repeat`, `toggle_log_volume`,
    `toggle_replaygain`, `show_window`) on the UI timer; the toggle commands
    reuse the same App actions as the tray quick panel switches.
  - `youtube_store.*` - load/save imported YouTube playlists under
    `%APPDATA%\LightMusic\youtube_playlists.txt`; also loads the curated
    default playlists embedded as RCDATA 201 (`resources\default_playlists.txt`,
    the MTV 2000-2005 year lists) that App seeds once per profile (fresh
    store file, or the installer first-launch flag with the
    `MTVPlaylistsSeeded` HKCU marker) via
    `merge_missing_youtube_playlists` — a deleted default stays deleted.
  - `radio_browser.*` - HTTPS GET via WinHTTP against
    `all.api.radio-browser.info` (fallback `de1.api.radio-browser.info`),
    blocking worker call; no API key or extra dependency.
  - `youtube_ytdlp.*` - locates/auto-downloads `yt-dlp.exe` (Unlicense) into
    `%LOCALAPPDATA%\LightMusic\youtube\tools`, fetches flat playlist metadata
    and downloads `bestaudio[ext=m4a]` into
    `%LOCALAPPDATA%\LightMusic\youtube\cache`. Blocking calls only from
    background workers; never blocks the UI thread.
- `src\ui\` - custom-drawn Win32 UI:
  - `theme.*` - Windows light/dark + accent palette, reload on setting change.
  - `text.*` / `gfx.*` - DirectWrite text and DIB canvas helpers.
  - `main_window.*` - Songbird/iTunes-style window shell, commands, dialogs.
  - `track_list.*` - virtual owner-data list view with custom draw,
    multi-select + marquee, column visibility, optional Explorer mode.
  - `source_sidebar.*` - All Tracks + Liked Songs, one collapsible
    SMART VIEWS container (Artists/Albums/Genres inside), saved playlists,
    MUSIC FOLDERS tree; Radio/YouTube tabs lead with their Liked row, then
    LAST SEARCHES, then the source lists.
  - `playlist_sidebar.*` - right-hand PLAYLIST queue sidebar and full-width
    primary queue table in the Player workspace (`player_mode`).
  - `transport.*` - centered transport bar, hover glow, seek/volume
    (5-step snapping + percentage indicator), cover art, playlist toggle.
  - `cover_art.*` - rounded cover-art thumbnail widget over `artwork_cache`.
  - `playlist_prompt.*` - themed modal text prompt / confirm dialogs.
  - `playlist_picker.*` - themed modal playlist picker popover (search,
    New playlist, multi-select playlist toggles, Cancel/Done).
  - `row_artwork.*` - batch async row thumbnail cache (background WIC decode,
    rounded AlphaBlend paint, ready callback).
  - `app_icon.*` - recolours the shipped artwork (resource 101) from the
    Windows accent/light-dark palette; the same themed HICON serves the
    in-app toolbar, taskbar/titlebar (`WM_SETICON`) and tray, regenerated on
    ImmersiveColorSet and DPI changes. The exe file icon stays the fixed
    resource artwork.
  - `tray.*` - tray icon wrapper (NIM_ADD/MODIFY/DELETE).
  - `tray_panel.*` - custom-drawn compact tray quick panel (class
    `LightMusic.TrayPanel`, 324 logical px): header with icon, name, version
    and compact status chip; `Log volume` / `ReplayGain` toggles in one shared
    row ABOVE the player card (short titles; same settings as Options, only
    the switches toggle); now playing (album art, title, artist, time), prev /
    play-pause / next transport, 5-step volume slider and the `Open LightMusic`
    row LAST (bottom row of every Light quick panel). Clamped bottom-right of the
    cursor monitor work area with 8 px DPI-scaled margin, scrolls on short
    screens. Single tray left-click opens it after the system double-click
    delay; double-click opens the main window; right-click opens the themed
    tray menu with checkable `Show quick panel` (`tray_quick_panel`, default
    ON) and `Quit`. With the setting off left-click does nothing. Always closes
    on outside click (any mouse button), `WM_ACTIVATE` inactive,
    `WM_CAPTURECHANGED`, Escape and `WM_CLOSE`, plus a 200 ms foreground/capture
    watchdog; re-entry guarded and close handlers armed after show/focus.
  - `themed_menu.*` - owner-drawn Win11-style popup menus (track, playlist,
    column, sidebar, tray) painted from `Theme` with the system handling
    keyboard/submenu behaviour; no classic square Win32 menus. The
    prompt/confirm dialogs (`playlist_prompt.*`) are borderless
    custom-caption windows with the same styling (never `MessageBoxW`).
- Player workspace (`player_mode` in config.ini): the single Full layout is
  always the default; the caption-bar `Player`/`Library` text switch (left of
  the minimize button with a wide 32 logical px gap; or `Ctrl+M`) switches to
  a dedicated two-pane listening view: large rounded cover,
  title/artist/album/metadata and clickable `Add to Liked Songs`/`Liked` chip on
  the left, full-height Spotify-style queue table on the right; narrow windows
  stack a compact cover strip above the queue. Player mode replaces the library
  sidebar/search; the caption switch shows `Library` in Player (the transport
  queue toggle is hidden there), has no library keyboard
  shortcuts, and returns to Full when opening a folder/artist/album from a
  queue menu. The old Full | Minimal toggle and `minimal_mode` setting are gone.
- Drag-and-drop targets: queue, saved playlist row, library/imported files.
- Right playlist context menu: `Open Folder` (folder view in main, or Explorer
  folder when Explorer mode is on) and `Open Album` (smart album view) for the
  clicked track.
- Global natural ordering: `text_fold_compare` sorts numeric runs by value and
  ignores separators, so folders/files/tracks order as Vol 1, Vol 2, ... Vol 10;
  `text_name_compare` (folders/files/paths/playlists) additionally puts numbered
  names before unnumbered specials, controlled by `sort_numbered_first`
  (default ON, toggle `Numbered items first` in Options); Library Folder view
  groups sections by natural folder path, sorts tracks inside each folder by
  natural file name, and labels sections with the folder leaf name.
- Explorer (folder/path-first) mode is optional: toggled by
  `Library | Explorer` in the pane header, persisted as `explorer_view`
  (default off); standard Library view stays the default. Explorer shares the
  Library Spotify-style list and column set: track rows use the same two-line
  Title cell (album art, bold title, artist underneath), row states, like
  button and animated equalizer; folder rows use the same rounded tile in the
  Title column with an accent folder glyph, bold name and `Folder`/root-path
  subtitle plus a right chevron, so mixed folders stay visually consistent.
  Explorer default sort is Title; folders stay before files. Right-clicking the
  column header toggles column visibility (`visible_columns`). Album/section
  headers use only a subtle band + top border (no vertical rail); the accent
  left rail belongs exclusively to the playing row (with equalizer bars and
  accent title) so headers and now-playing rows stay visually distinct.
- `src\setup\setup.cpp` + `src\setup\setup.manifest` + `resources\LightMusicSetup.rc` -
  self-contained custom Win32 installer/uninstaller in the LightCleaner visual
  style (560x396 logical themed window, app icon tile, `LightMusic Setup`
  title, version/author subtitle, all-users install hint, install location box,
  Desktop / Start Menu / Launch checkboxes, Cancel / Install buttons; icon and
  version resource 101, embedded app payload RCDATA 501). The UI starts
  `asInvoker`; clicking Install/Update with UAC relaunches elevated with
  internal `--auto-install`, and the elevated process starts installing
  immediately and shows the result/Done screen without a second click.
  The app is NOT launched when installation finishes: on the Done screen it is
  launched unelevated (shell-token `CreateProcessWithTokenW`, explorer fallback)
  only when the user clicks `Finish`, and only if the install succeeded and
  `Launch LightMusic after installing` was checked (`--no-launch` disables it).
  Closing Done with X skips the launch; failed installs never launch.
  `--unattended` (silent QA/sandbox) never launches the app; `--no-launch` is
  accepted there for symmetry. `--uninstall` similarly elevates with
  `--auto-uninstall` and runs the cleanup from a temp copy so `Uninstall.exe`
  can be removed. Installs `LightMusic.exe` + `Uninstall.exe` to
  `%ProgramFiles%\LightMusic`, registers the HKLM `...\Uninstall\LightMusic`
  entry, creates the selected shortcuts, and removes shortcuts, Open-with
  registration, HKLM entry and optional `%APPDATA%\LightMusic` +
  `%LOCALAPPDATA%\LightMusic` data on uninstall. The old Inno Setup `.iss` was
  removed; `scripts\build.bat` builds `build\LightMusicSetup.exe` and
  `release-local.ps1` packages it as `LightMusic-v<version>-win64-setup.exe`.
- `third_party\stb_vorbis.c` - vendored Ogg Vorbis decoder (public domain/MIT).
- `src\tests\` - `test_main.cpp`, `test_core.cpp`, `test_audio.cpp`, `test_artwork.cpp`, `test_assoc_hash.cpp`, `test_cue.cpp`, `test_explorer.cpp`, `test_playlists.cpp`, `test_radio_search.cpp`, `test_smart_views.cpp`, `test_youtube.cpp` (+ `test_util.h`).

## Supported formats (11)

MP3, WAV, FLAC, AAC (ADTS), M4A/MP4 (AAC), ALAC (M4A), WMA, MP2,
Ogg Vorbis, Opus, AIFF/AIFF-C. Stretch/optional: WavPack, APE, AC-3.

## Mandatory Skills (read before editing)

- `skills\lightmusic-engineering\SKILL.md` - hard implementation invariants:
  single-source layout, synchronous resize repaint, selection/marquee rules,
  settings/persistence, decoder/playback rules, Definition of Done.
- `skills\lightmusic-ui\SKILL.md` - hard UI rules and the mandatory visual
  verification gate (resize/maximize/restore captures, held drag states, light/
  dark, cleanup). Any UI change is incomplete until that gate passes.
- `skills\lightmusic-ux-regression\SKILL.md` - mandatory playback-context
  matrix, liked/action semantics, save/playlist flows, drag affordances,
  artwork/section-rail rules, live verification matrix and safe agent testing
  rules (no global keys/clicks, backup/restore user data).
- `skills\lightmusic-release\SKILL.md` - mandatory local + GitHub release
  workflow (version/manifest bump, commits, push main, tag, CI/Release watch,
  assets, installed exe verification). Run only when release is requested.
- `docs\memory.md` - short non-normative handoff log (newest/current entries
  operative; promote lasting invariants into this file or a skill).

External skills (optional, NOT vendored in this repo): Microsoft's
`winapp-ui-automation` (`microsoft/winappcli`, installed workspace-wide under
`windows_tools\.agents\skills\`) and Vercel's `find-skills` for discovery.
Use the Microsoft skill when the `winapp` CLI is present and real UIA
controls exist; LightMusic surfaces are owner-drawn, so the fallback in
`lightmusic-engineering` (PrintWindow/PostMessage, same-integrity elevated
helpers) stays canonical here. This repo must remain fully workable without
the external skills — treat them as accelerators, never as dependencies.

## Session Guardrails (hard, from repeated UI iterations)

- Every action row button must be **state- and view-aware**; never reuse
  generic song logic for playlist URLs (YouTube playlist search `+` saves the
  playlist in background without navigating; check opens it; it never enters
  Liked Songs/radio). Same trailing action strip at far right across Library,
  playlists, Player queue and right sidebar; menu labels/actions always derive
  from live liked/saved state.
- Playback context: Library/song-search single -> only that track; multi-select
  -> only selected; local saved playlist and YouTube playlist (saved/preview)
  single -> whole playlist at clicked track; radio search -> one station;
  radio catalog/group/liked -> the visible station list as station queue
  context (Next/Prev walk it, queue-row jumps keep radio state). Enter,
  double-click, Play Selected and context `Play` all share one helper.
  Sidebar double-click plays whatever the row is (local saved playlist,
  folder, smart group or All Tracks from its first row; YouTube playlist
  from first track; radio station with its group context); sidebar radio
  station single-click opens its group view. The queue header shows the
  playing context's name (`queue_title_`: playlist/group/view title)
  instead of the generic `Queue` label. Breadcrumbs carry the real
  tree and end at the collection (`Radio > LIGHTMUSIC RADIO FAVS >
  <group>`, `YouTube > LIGHTMUSIC YOUTUBE FAVS > <group> > <playlist>`)
  and every segment/up-arrow navigates or reveals that path in the
  sidebar. Radio never mixes with themes: enqueueing or Play-Nexting
  theme tracks while a station sounds parks them in a pending theme
  queue (the radio keeps playing; stations never enter a theme queue)
  and Next starts that pending queue from its first track (Prev
  keeps walking stations); the pending themes list in the queue
  panel under an "Up Next (starts with Next)" header so the enqueue
  is visibly accepted. Playing a theme or a station replaces the
  context and discards the pending queue, explicit Stop/Clear
  discard it too.
- Drag affordances are complete only with **both** the 2x3 grip dots (Local and
  YouTube sidebar rows) **and** the accent insertion line, independent of
  whether the tab needs a scrollbar, plus `IDC_SIZEALL` during drag. Test short
  and scrolling lists and persistence; restore test order afterwards.
- Header actions live with the surface they affect: Save Playlist for a preview
  is in the right queue/sidebar header; saved YouTube playlists rename/remove
  from the sidebar context menu (no Rename/Delete pane-header buttons).
- Left-sidebar local and YouTube playlist rows support multi-selection for
  batch removal: Ctrl+click toggles a row, Shift+click selects a range from
  the last clicked row over VISIBLE rows in display order (never raw store
  indices, which would sweep hidden FAVS rows into the batch), skipping
  protected `Liked Songs`; selected rows use
  the shared sidebar selection tint, and `Delete` or the multi-item context
  menu (`Delete N Playlists` / `Remove N Playlists`) confirms once and removes
  all selected non-protected playlists. Clicking elsewhere, switching tabs or
  changing the playlist list clears the multi-selection.
- MUSIC FOLDERS rows (roots and expanded child folders) support batch
  selection for playback: hold left button and drag selects a contiguous
  range, Ctrl+click toggles, Shift+click ranges from the last clicked folder
  (the first Ctrl action seeds the batch from the single open folder, so it
  adds to the current selection instead of replacing it);
  the folder context menu then offers `Play N Folders` / `Add to Queue` over
  the de-duplicated union of tracks under the selected paths. A short plain
  click still opens the single folder view on mouse-up (the press is
  snapshotted before `ReleaseCapture`, whose synchronous
  `WM_CAPTURECHANGED` clears press state). Clicking elsewhere or switching
  tabs clears the folder multi-selection. `ensure_visible()` must resolve a
  `Child` selection to the exact child row, never the expanded root row
  above it (that jumped the viewport to the root on every child click).
  Stabilization invariants from the selection audit: sidebar playlist and
  folder rows tint ONLY the batch selection while one exists (single ∪
  multi tinting made tinted count disagree with menu/Delete counts) and
  the first Ctrl action seeds from the single open row; the track-list
  marquee resolves section-header hits (`row_at_y == -1`) to the nearest
  data row instead of clamping to row 0, finalizes at the RELEASE point
  (move coalescing drops the last row), snapshots by-path selection live
  and on cancel, and is cancelled on kill-focus/deactivate/resize;
  header actions derive from the SELECTION (not focus alone) and refresh
  after every selection mutation; index-based anchors die when their list
  is replaced, and folder batch paths are pruned when roots are removed
  or their row collapses.
- Artwork paints edge-to-edge with rounded clip, no card/border ring and 1:1
  blit from the thumbnail decoded at the target edge; visible-first worker pool
  for row thumbs. Section headers have no vertical rail; the accent rail is
  exclusive to the playing row and aligned across list and queue.
- Do not invent decorative circles/glows; keep Player workspace (not Minimal)
  as the only alternative layout. Any change in these areas runs the full
  matrix in `skills\lightmusic-ux-regression\SKILL.md` in one pass; the live
  matrix runs in phase 2 (parent session) or by the user — absent an
  explicit in-session request for live work, agents stop at build/tests
  and report what was not verified live.


## Rules

- All app UI, code, comments, docs and commit messages in English.
- Hard layout/paint invariants: never paint with rects from a stale client
  size; `WM_SIZE`/`WM_DPICHANGED` relayout, invalidate the full client and
  repaint synchronously (`UpdateWindow`); keep `CS_HREDRAW | CS_VREDRAW`.
  Main pane min 600 logical px (sidebars yield first), window min 960x520.
  Keep DWM's native window transitions enabled.
- Every UI change must pass the visual gate in
  `skills\lightmusic-ui\SKILL.md`.
- Selection paints exactly one tint per row; the rubber-band marquee is
  border-only over live selection (no translucent fill -> no double coloring)
  and is always cleared on mouse up, capture loss, focus/leave, view/layout
  change and destroy.
- Hit rects, layout, paint, column visibility and selection must stay in sync
  after resize/DPI/mode/sidebar changes.
- No hardcoded user paths or drive letters. Use shell known folders,
  `%APPDATA%`, `%ProgramData%` and repo-relative paths.
- The app itself never requires admin: portable single exe with only Windows
  system DLLs and statically compiled decoders; no web runtime. Only the
  optional all-users installer/uninstaller elevates via UAC to write
  `%ProgramFiles%\LightMusic` and the HKLM Uninstall key.
- Never write LightAPO files (`config.txt`, `active_profile.txt`) from
  LightMusic; integration is read-only (Tier 1).
- LightAPO is always optional: when absent, no chip, no errors, no slowdown.
- LightLink is optional: init/publish/poll failures stay silent and never
  block the UI thread. Transport/volume/seek commands reuse the same App
  actions as the transport controls, and `toggle_log_volume` /
  `toggle_replaygain` reuse the tray panel switch actions; `seek` is ignored
  while stopped/radio or when duration is unknown.
- YouTube playback uses the optional external `yt-dlp.exe` (never bundled):
  prefer `yt-dlp.exe` next to LightMusic.exe, then
  `%LOCALAPPDATA%\LightMusic\youtube\tools\yt-dlp.exe`, then PATH; download it
  on demand on a worker. Remote tracks are `Track::path = youtube:<videoId>`,
  play from the local cache file, and restore from the playlist store; never
  pass `youtube:` paths to the player directly. Keep playlist order as the
  default view sort (`youtube_sort_column_ = -1`). While in a YouTube view
  (`App::youtube_view_active()`), the toolbar search box edits
  `youtube_query_` and Enter runs `start_youtube_search()` (worker + drain).
  Search defaults to **songs** (`YouTubeSearchKind::Songs`) and the
  toolbar carries a `Songs | Playlists` segmented switch immediately right of
  the search box while a YouTube view is active (`ID_YOUTUBE_SONGS` /
  `ID_YOUTUBE_PLAYLISTS`, `set_youtube_search_kind()`) that re-runs the current
  query in the other mode. Song rows use `Track::path = youtube:<videoId>` and
  play on double-click; playlist rows use the canonical playlist URL and
  double-click opens the playlist as a **preview** (`youtube_preview_`, not
  saved), with `Save Playlist` in the right queue/sidebar header
  (`save_youtube_preview()`).
  Song results/playlist tracks expose `Add to Liked Songs` and
  `Add to YouTube Playlist` (saved playlists + `New Playlist...`) in the
  context menu; new playlists are local (`local_<n>` id, url `local`, empty
  entries allowed) and persist in `youtube_playlists.txt`; saved playlists show
  `Rename...` / `Delete` and `Remove from Playlist` removes selected tracks.
  In YouTube playlist search results the row action is Save Playlist: `+`
  imports and saves the playlist without leaving the search results (so
  several can be saved in a row), the check marks already-saved playlists and
  clicking it opens that playlist; the context menu also offers `Save Playlist`.
  Left-sidebar local/YouTube playlist rows show a 2x3 dot drag grip at the far
  right as an affordance for drag reordering (it highlights in accent while
  dragging).
  A built-in `Liked Songs` playlist (`local_liked`) is auto-created first in the
  YouTube list and protected from rename/delete. Each track row shows a
  neutral `+` only on hover at the right (before the scrollbar): clicking it
  adds the track to Liked Songs and changes it to a green `✓`. Clicking the
  green `✓` opens the themed Spotify-style playlist picker popover
  (`src/ui/playlist_picker.*`): search field (`Find a playlist`), `New playlist`,
  `Saved in` Liked Songs, `Your playlists`, checkable multi-select rows and
  Cancel/Done. Done applies all membership changes at once so a track can be
  in several saved playlists or removed from several (`playlist_choice_data` /
  `apply_playlist_choice`), for local, YouTube and radio (Liked Songs only).
  The track context menu (including right-click on the row/art area)
  follows one shared order everywhere (hide what does not apply,
  nothing greyed): Play, Play Next (hidden with no queue target),
  Add to Queue; Add/Remove from Liked Songs and Add to Playlist /
  Add to YouTube Playlist submenu; Go to ▸ (Artist, Album, Folder —
  local only); Share ▸ (Copy Link / Copy Path / Copy Stream URL,
  Reveal in Explorer for local files); Remove from Playlist last,
  only inside an editable saved playlist. The bottom-left transport
  now-playing block shows a green accent check when the current track
  is in Liked Songs and right-clicking it opens the same builder for
  the current track (`show_now_playing_menu`; a radio current item
  gets the radio menu: Play, Add/Remove Liked Radios, Share ▸).
  Sidebar menus follow the same order: saved playlists (Play,
  Add to Queue, Share ▸ Reveal/Export, Rename, Delete; system Liked
  Songs only Play/Add to Queue), YouTube playlists (Play, Add to
  Queue, Share ▸ Copy Link, Refresh, Rename, Remove), folders (Play,
  Add to Queue, Add to Playlist ▸, Share ▸ Reveal, Rescan,
  Remove from Library), stations/Liked Radios, All Tracks and smart
  groups, plus recent searches (Play, Add to Queue — YouTube only,
  Refresh, Rename, Remove; entries store an optional display label as
  `label<TAB>query`, legacy plain queries stay valid). Play/Add to
  Queue on a recent search without cached results defer until the
  search lands, cancelled when the user plays something else
  meanwhile (`play_last_search`/`queue_last_search`). Right-click
  never navigates, plays, or collapses/expands by itself — section
  headers have no menu (mother headers excepted, above), Smart
  included.
  The `YOUTUBE` sidebar order is a collapsible `LIGHTMUSIC YOUTUBE FAVS` section (collapsed by default)
  at the very top holding the curated default playlists in six
  collapsible subgroups (also collapsed by default): `MTV` (the seeded
  MTV year lists; membership by `is_default_youtube_playlist_id`),
  `TATW` (`is_tatw_playlist_id`, four episode-range playlists),
  `NU METAL` (`is_numetal_playlist_id`, ten recommended YouTube
  playlists shipped with entry snapshots), `POP`
  (`is_pop_playlist_id`, ten 1990s-2010s hits playlists),
  `DRUM AND BASS` (`is_dnb_playlist_id`, twenty classic/funk/jump-up/
  neurofunk/current-hits playlists), and `LIQUID DRUM AND BASS`
  (`is_liquid_playlist_id`, twenty liquid/funk/atmospheric playlists).
  Rows are excluded from the list below, and
  the legacy flat `local_favs` playlist's row hidden while its stored data
  stays untouched), then Liked Songs, `LAST SEARCHES (SONGS)` list,
  `LAST SEARCHES (PLAYLISTS)` list (each capped at 10 stored and shown, most recent first, each header carries an x button that clears that list after confirmation,
  persisted in config.ini), then a `LIKED PLAYLISTS`
  subheader + the remaining saved playlists. Clicking a history entry
  reopens its cached results instantly (per-query result cache in App);
  typing the same query in the search box always runs a fresh search, and
  the in-field refresh button (`ID_SEARCH_REFRESH`, online views only)
  re-runs the current query on demand;
  `+` opens `New Playlist...` / `Add Playlist by URL...` (no `Add
  playlist...` row). Switching source tabs (Local/Radio/YouTube) restores
  the last YouTube/Radio search view with its results instead of clearing
  it (`restore_youtube_search` / `restore_radio_search`); local search has
  no history.
  All sidebar playlist rows (local saved playlists and YouTube playlists) use
  the neutral playlist/list glyph (`glyph::kQueue`), never a play triangle;
  only the playing-source accent/bold marker changes color. Local and YouTube
  playlist rows can be reordered by dragging them in the sidebar (accent
  insertion line, `DRAG_SIDEBAR_PLAYLIST`, `move_saved_playlist` /
  `move_youtube_playlist`); local order persists in
  `AppSettings::saved_playlist_order`, YouTube order in the playlist store.
  The sidebar has a fixed top `Local | Radio | YouTube` tab switch
  (`SourceSidebar::set_tab`, auto-selected when the view mode changes) that
  shows only that source's sections; only the rows below the tabs scroll.
  Right-clicking a mother header (LIBRARY / RADIOS / YOUTUBE) opens a
  menu holding only Collapse All and Expand All
  (`set_all_sections`): it
  collapses every collapsible section of the current tab (Local also
  folds folder roots and prunes the folder batch selection; expand-all
  leaves roots untouched to avoid mass child loading) or expands them
  all when none is expanded. There is intentionally no visible
  collapse-all icon (a second arrow on the mother row read as a
  duplicate of the header's own chevron and never centered cleanly);
  this menu is the documented exception to "section headers have no
  menu" in `show_sidebar_menu`. A mother keeps only 4 logical px before
  its first content row (LIBRARY -> All Tracks, RADIOS -> Liked
  Radios); the 16px gaps separate sections/sub-mothers, never a
  mother from its own first child.
  Sidebar hierarchy (paint indent = hit-test chevron threshold, one
  source): mother headers (LIBRARY/RADIOS/YOUTUBE, 12px semibold in
  `theme.text`, label at +28) > sub-mothers (SMART VIEWS / PLAYLISTS /
  MUSIC FOLDERS, LIGHTMUSIC RADIO FAVS, LIGHTMUSIC YOUTUBE FAVS /
  MY YOUTUBE, 11px semibold `text2`, label at +44) > sub-sub-mothers
  (ARTISTS/ALBUMS/GENRES, radio groups, FAVS groups, 11px regular,
  label at +60) > final rows (13px mixed case with icon/art; finals
  under a sub-sub-mother shift +16 via `Row::indent`). Inter-section
  gaps are 16 logical px (mother to first sub-mother included); the
  `LAST SEARCHES` / `LIKED PLAYLISTS` subheaders paint in the lighter
  regular style. Mothers stay neutral (no accent paint).
  ReplayGain on-the-fly analysis resolves `youtube:` tracks to their cached
  file and keys results by the track path; the download worker pre-analyses so
  gain applies from the first sample. Radio streams never inherit a queue
  track's gain; they use the ReplayGain default value (`rg_default_db`).
  Row styling lives in `src/ui/row_paint.h` + `TrackList`/`PlaylistSidebar`;
  playlist membership UI is in `src/ui/playlist_picker.*`; list-row album art
  uses the async `src/ui/row_artwork.*` cache (background decode, no blocking
  paint; local files use embedded/sidecar art, YouTube tracks paint their
  downloaded CDN thumbnails (`src/platform/youtube_thumbnails.*` fetches
  `i.ytimg.com/vi/<id>/...` on the artwork workers into
  `%LOCALAPPDATA%\LightMusic\youtube\thumbs\`, validated against the 120x90
  grey placeholder; keys are the synthetic file-less `youtube:<videoId>` /
  `youtubepl:<playlistId>` paths) and radio shows the themed note
  placeholder). Main-list rows are two-line Spotify style (~46 logical px):
  the `Title` cell renders a rounded 34px thumbnail + bold title on top and
  artist/channel (radio fallback format) underneath. Duplicate standalone
  `Artist`/`Channel` columns are hidden in default masks and migrated out of
  existing configs on load (`layout_version=2`); they remain available in the
  column menu (`kVisibleColumnsAllowed`, `kYouTube*ColumnsAllowed`). The right
  `Playlist` sidebar uses the same two-line title/artist treatment and row
  states (both compact and Player full-width queue table) but without album art.
  `TrackList::set_youtube_mode(1|2|3)` adapts column presets (playlist:
  `# Title Playlist Duration`; playlist search:
  `# Playlist Link`; song search: `# Title Duration`) with
  resizable/selectable columns persisted in `youtube_visible_columns` /
  `youtube_column_widths`, `youtube_search_visible_columns` /
  `youtube_search_column_widths` and `youtube_song_search_visible_columns` /
  `youtube_song_search_column_widths`. Playback errors (YouTube
  download/decode failures, local decoder failures) call `skip_after_error()`:
  advance to the next queue row, with a queue-length guard so all-failing
  queues stop cleanly instead of looping.
- UI theme follows Windows light/dark + accent automatically; no theme switch.
  Album/artist/folder section header labels (center list and queue)
  paint in the native `theme.accent`; sidebar section headers (mothers
  included) and pane/column/playlist header bars stay neutral.
- Radio search mirrors YouTube search:
  `ViewMode::RadioSearch` rows have the station URL as Track::path, double-click
  plays via `play_radio_station` without saving, and the Radio tab shows
  the user's `Liked Radios` row outside/above our sections, then a
  collapsible `LIGHTMUSIC RADIO FAVS` section (collapsed by default; the
  `+` add-station action stays on its header) holding one collapsible
  subgroup per `radio_catalog()` category (collapsed by default;
  countries first — Argentina (top 30: 25 FM + 5 AM), USA, Germany,
  Netherlands, Russia, England — then a visual separator row, then the
  pre-existing genre categories), each
  deployed as one sidebar row per station (name + format; a click opens
  the catalog with that station marked, and the playing station keeps
  the accent marker), then a `LAST SEARCHES` section (cap 10, persisted).
  Radio columns
  (`radio_visible_columns`, `radio_column_widths`) support `# / Station /
  Tags / Country / Format` (default `# / Station / Format`) and are resizable
  via `show_radio_column_menu`. Radio search result rows offer
  `Add to Liked Radios` through the row `+` and right-click menu only (no
  pane-header button); `Liked Radios` rows show `Rename...` / `Delete`
  pane-header actions (`ID_HEADER_ACTION1/2`) when selected. The
  leading row `+` button and context menus add local tracks, YouTube tracks
  and radio stations to their source's default list (`Liked Songs` for local
  and YouTube, `Liked Radios` for radio); local saved `Liked Songs` is
  auto-created and protected from rename/delete, and radio `user_radios` are
  presented as `Liked Radios`. Sidebar source tabs switch the
  main view too (YouTube opens search, Radio opens the catalog, Local returns
  to All Tracks), and `Library | Explorer` is only ever painted for local
  views. Playing a radio station from search replaces the right queue
  with that single station row (so the queue never shows a stale
  local/YouTube track as current); playing from the catalog/group/liked
  list replaces it with that visible station list as a group queue
  (Next/Prev walk the stations, queue-row jumps keep radio state, stop
  keeps the list displayed). The sidebar playing marker also covers searched stations
  (`SidebarSelection::RadioSearch`) and previewed YouTube playlists
  (`SidebarSelection::YouTubeSearch`).
  The sidebar marks the playing source (YouTube playlist,
  radio group, local folder root/child) by tinting its row icon with
  `theme.accent` and bolding the label (never hardcode colors; solid accent
  icon only, no filled row background; YouTube playlist rows use the solid
  play glyph `glyph::kPlaySolid`). The currently playing row paints animated
  3-bar equalizer bars beside the track number (`TrackList` and
  `PlaylistSidebar`, number stays visible) driven by `MainWindow::playing_phase_`
  on the 100 ms timer, invalidating only the current row rects; paused/stopped
  rows show only their track number (never a play glyph).
- Row states follow the Spotify reference: the playing row uses the accent
  color for its title plus the animated 3-bar equalizer; a clicked/selected
  row has a clearly stronger neutral gray fill than hover (selected > hover);
  hover uses the subtle gray fill and the neutral `+` button. Non-playing rows
  keep their track number in `#` (no play glyph on hover/selection).
- Audio start stability: `App::play_current()` and the YouTube download drain
  call `apply_audio_settings()` before `play_file_async()` so the new track's
  ReplayGain/volume/fade never starts with the previous track's gain; WASAPI's
  shared buffer is zero-filled before `IAudioClient::Start()`; mid-playback
  gain changes ramp over ~250 ms instead of snapping across one buffer.
- Spacing scale 4/8/12/16 logical px; >= 8 px between controls/cards; never
  crowd edges. Text hierarchy: titles, section headers, body/values, hints,
  status must be visually distinct.
- Interaction direction: wheel up increases sliders / scrolls lists up;
  dragging up/right increases; scrollbar thumbs move with scroll offset.
- Performance: virtual track list (only visible rows painted), background
  scan, cached metadata, UI thread never blocks on I/O or playback.
- Keep binary small and dependency-free; use native Win32/DirectWrite/GDI+.
- Shell invocation hard rules (a hung `cmd /c ""...""` blocked a release twice):
  never pipe a batch/packaging script through a buffering cmdlet
  (`Select-Object -Last`, `Out-String`, ...). Invoke `scripts\build.bat` and
  `scripts\release-local.ps1` directly (no `cmd /c` quoting of quoted paths);
  long/packaging runs go detached with `Start-Process -RedirectStandardOutput`
  to a log file, never with inherited stdin. Scripts must log each step with a
  timestamp (`Log-Step`) so a stuck phase is identifiable without gdb. If a
  process hangs, enumerate and kill the full descendant tree
  (`Get-CimInstance Win32_Process` + `ParentProcessId`), then report what was
  killed and left behind.
- Before finishing any UI change, capture and inspect a screenshot (light and
  dark if practical): alignment, gutters and text hierarchy.
- Never commit, push, tag or publish releases unless the user explicitly asks.

## Delivery

- Delivery (phase 2 only, parent session; see Portable agent rules above):
  for code changes, update the copy the user actually launches
  (`%ProgramFiles%\LightMusic\LightMusic.exe`) with the fresh `build\LightMusic.exe`
  (copy it there, or run the full `build\LightMusicSetup.exe` install), relaunch
  that installed copy and leave it open for inspection, verified by window title
  and hash against `build\LightMusic.exe`. Never leave a stale installed copy
  behind a fresh repo build. If a check was not run or failed, report it plainly.
  Subagents and docs-only tasks stop at phase 1.

## Verification

- `scripts\build.bat` ends with `TEST_OK <n> checks` and `BUILD_OK`.
- Tests cover core logic (tags, scan, cache, queue, settings, formatting,
  explorer helpers) and decoder smoke tests; manual matrix: each of the 11
  formats plays/seeks and reports duration, corrupt file is skipped cleanly,
  huge library scrolls and filters instantly, light/dark/accent screenshots
  inspected, tray/hotkeys, LightAPO installed and absent flows.
- For every UI change follow `skills\lightmusic-ui\SKILL.md` (alignment, text
  hierarchy, held marquee/volume states when those areas change).
