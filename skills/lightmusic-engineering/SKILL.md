---
name: lightmusic-engineering
description: Hard implementation invariants for LightMusic's Win32 UI, layout, painting, input, selection, playback and build. Load and follow before any edit in this repo.
---

# LightMusic Engineering - Hard Rules

These are non-negotiable. If a change breaks one of them, fix the design before
delivering. "It settles after a moment" or "it only happens on resize" is a bug,
not acceptable behavior.

## Start Here

1. Read `AGENTS.md`, `plan.md`, and (for any UI change) `skills/lightmusic-ui/SKILL.md`.
2. Identify every module the change touches; keep edits inside the relevant module.
3. Check the invariants below before writing code, not after.
4. After editing: build and run tests (phase 1). Running the app and visual
   verification happen in phase 2 (parent session) or by the user live; see
   the UI skill gate for the phase-2 steps.

## Context Zoom

Method: condensed Context zoom in this repo's `AGENTS.md` (Portable agent rules) governs; an optional user-level fuller method may expand it when present. Do not fork the method here.
LightMusic delta only — shared state to enumerate before editing shared infrastructure (text/layout caches, format registry, paint pipeline, `layout()`):
- *Aliasing*: never hold a pointer/reference into a container (`g_formats` entries, cache buckets) across a nested call that can mutate it (`get_format` swap/push_back+realloc during ellipsis trim in `text_draw` silently retargeted the caller's `FormatEntry*` to a NEAR format — every trimmed cell top-aligned). Copy the needed value before nested calls, or re-fetch after. Reordering a registry is a semantics change for every holder.
- *Cache-key completeness*: keys include every dimension that changes the artifact unless provably compensated at use. Verified: layout-cache width may be dropped only with integer origin compensation (phase-preserving); layout height must stay in the key (subtitle vs full-row reuse misplaced glyphs).
- *Color-space identity*: cached rasterized text composites in the renderer's blending space. DirectWrite ClearType blends in linear light; gamma-space extraction produced rainbow fringes. Verified model (sRGB piecewise): capture black-on-white, `cov_lin = 1 - decode_srgb(px)`, composite `encode(fg_lin*cov + dst_lin*(1-cov))` (max error 2/255; gamma-space measured 58/255).
Local levels: N0 pixel/line · N1 function/component · N2 module/pipeline · N3 global state/config/caches/registries · N4 OS/drivers/hardware/network.

## Layout and Resize Invariants (hard)

1. **One source of truth for geometry.** Every rect used by paint, hit-test,
   hover, drag, menu anchor and cursor must come from the same `layout()` /
   `relayout()` pass. Never compute a rect inline during paint or input.
2. **No stale layout on paint.** `MainWindow::paint` must verify `width/height`
   against `client_w_/client_h_` and relayout before drawing if they differ.
3. **Synchronous repaint on size changes.** `WM_SIZE` and `WM_DPICHANGED`
   must relayout, invalidate the whole client and paint synchronously
   (`UpdateWindow` when visible). The window class keeps
   `CS_HREDRAW | CS_VREDRAW`. Keep DWM's native window transitions enabled;
   do not disable OS animations to work around transient compositing artifacts
   (Windows 11's own maximize/restore cross-fade does that for all apps).
4. **Full-client invalidation after layout changes.** Any change that moves or
   resizes regions (sidebar/playlist toggles, splitters, DPI, mode switches,
   column visibility, window resize) invalidates the whole client, never only
   the old rect.
5. **Responsive minimums.** `kMainMinLogical` (600) guarantees the table stays
   readable; sidebars yield (playlist first, then sidebar) before the main pane
   shrinks below its minimum. Window minimum is 960x520 logical. Never squeeze
   column headers into `...`/1-2 characters; verify at 960 px width with both
   sidebars visible.
6. **Spacing and hierarchy.** 4/8/12/16 logical px scale, >= 8 px gutters, text
   hierarchy (title/section/body/hint/status) must stay distinct, theme via
   `Theme` only (no hardcoded button/state colors).

## Selection and Marquee Invariants (hard)

1. **One tint pass per row.** A row paints exactly one background state:
   selected (focused vs non-focused shade) OR current OR hover OR alternate.
   Never layer two selection fills on the same row.
2. **Marquee is border-only over live selection.** While dragging, rows
   intersecting the marquee show their normal single selection tint; the
   rubber-band rectangle draws an accent border only. Never add a translucent
   fill over rows that already draw selection (causes double coloring).
3. **Marquee lifetime.** Clear `marquee_active_`, the stored marquee rect and
   list press state on mouse up, `WM_CAPTURECHANGED`, focus loss/leave, view
   change, layout change and destroy. Marquee must never survive into idle paint.
4. **Hit-test and selection agree.** Ctrl+click toggles, Shift+click ranges,
   marquee replaces (or adds with Ctrl), double-click plays; marquee must start
   even when the press begins on a row, and must not trigger on header,
   scrollbar, splitters, sidebar or transport.
5. **Multi-select actions.** Context menus and commands act on the selection;
   right-click outside the selection selects only that row first. Preserve
   selection by path across sort/rescan where possible.

## Interaction State Invariants (hard)

1. Reset hover, pressed, drag and capture state on `WM_CAPTURECHANGED`,
   `WM_MOUSELEAVE`, `WM_KILLFOCUS`, `WM_NCDESTROY` and app deactivation.
2. Hover/pressed visuals must only reflect the current pointer hit-test; no
   stuck glow or pressed button after leaving/re-entering or resize.
3. Volume snaps to 5-point steps (wheel and drag), persists `settings.volume`
   on wheel/release, and shows the indicator while dragging and ~1.2s after a
   change; the indicator hides via the timer without continuous full repaints.
4. Wheel over sliders adjusts the hovered control (volume/seek) and lists scroll
   with the standard direction; dragging up/right increases values.

## Shell and Release Invocation (hard)
- Never invoke `scripts\build.bat` or `scripts\release-local.ps1` through
  `cmd /c ""quoted path""` (double-quoted paths make `cmd` wait on inherited
  stdin and hang forever; this blocked two release runs). Call the scripts
  directly.
- Never pipe these scripts through a buffering cmdlet (`Select-Object -Last`,
  `Out-String`, `ConvertTo-Json`); the shell shows `No output yet` while the
  script is actually alive and progress is lost.
- Long packaging runs run detached with `Start-Process` and
  `-RedirectStandardOutput`/`-RedirectStandardError` to log files; never leave
  inherited stdin attached.
- Packaging scripts must log every step with a timestamp (`Log-Step`) and keep
  the full build output in a log file, so a stuck phase is identifiable without
  attaching a debugger.
- A hung process tree is killed wholesale: enumerate descendants via
  `Get-CimInstance Win32_Process` + `ParentProcessId` and `Stop-Process -Force`
  the whole tree (never leave orphaned helper processes), then report what was
  killed and what artifacts survived.

## Data, Settings and Persistence (hard)

- `AppSettings` in `src/core/settings.*` is the only persisted state:
  `playlist_sidebar`, `sidebar_width`, `playlist_sidebar_width` (both sidebar
  splitter widths, logical px, clamped), `explorer_view` (default OFF),
  `window_maximized`, `zoom_percent` (90-110, default 100 = classic 110%
  scale), `visible_columns` (never zero), `youtube_visible_columns` (default
  `0x1F`), `youtube_search_visible_columns` (default `0x107`),
  `youtube_song_search_visible_columns` (default `0x17`),
  `radio_visible_columns` (default `0x23`, allowed `0x2F`),
  `library_column_widths`, `explorer_column_widths`, `playlist_column_widths`,
  `youtube_column_widths`, `youtube_search_column_widths`,
  `youtube_song_search_column_widths`, `radio_column_widths`, `tray_quick_panel`
  (default ON), `library_roots`, sort, volume, shuffle/repeat, window rect.
  Each new column-bearing view adds
  its own mask + widths pair with the same clamp/fallback tests.
- `%APPDATA%\LightMusic\config.ini` and `library.cache` writes are atomic
  (temp + replace in `src/platform/storage.*`). Never hardcode paths.
- Explorer mode is optional: standard Library view must stay fully functional
  with `explorer_view=0`; never make path-based browsing mandatory.
- Column visibility: toggling from the header menu persists immediately and
  keeps at least one column visible; layout, paint, hit-test, marquee and
  column menu must all agree on the visible column set. **Every table must
  support column resize + visibility menu + auto-fit/default widths + per-view
  persistence** (see `skills/lightmusic-ui/SKILL.md` Column system); never
  disable resizing/selection for a source view.
- Search/save UX is one shared lifecycle across sources (see UI skill): the
  search box transforms per source, searching/playing never auto-saves,
  YouTube search defaults to songs (`YouTubeSearchKind::Songs`) with a
  toolbar `Songs | Playlists` switch, song results/tracks can be added to
  saved or newly-created local YouTube playlists (`local_<n>`, url `local`),
  previews are unsaved (`youtube_preview_`) and saved via `Save Playlist` in
  the right queue sidebar header, saved YouTube playlists rename/remove from
  the sidebar context menu, and `Library | Explorer` appears only in local
  views. Any new online source implements the whole lifecycle in one pass with
  tests; do not ship per-source one-off variants.
- **Playback context & row actions:** use `App::play_visible_rows` for every
  play trigger (Enter, double-click, context Play): Library/song-search single
  -> one track; multi-select -> selected; local saved/YouTube playlist single
  -> whole playlist at clicked track; radio -> one station. In YouTube playlist
  search, row `+` calls `add_youtube_playlist(..., open_after=false)` so the
  import saves in background without navigating and check state comes from
  `youtube_playlist_index_for_url`, never from Liked/radio checks; playlist URLs
  must never enter Liked Songs/user_radios. Menu labels/actions derive from
  live liked state. Full matrix in `skills/lightmusic-ux-regression/SKILL.md`.
- **Drag/artwork rendering invariants:** sidebar insertion line painting is
  independent of `need_scrollbar_` (short YouTube lists have no scrollbar);
  grip dots and `IDC_SIZEALL` are mandatory on both Local and YouTube playlist
  rows. Row/cover art paints edge-to-edge with rounded clip, no card/border
  ring, 1:1 blit from the decoded edge; visible-first row artwork workers.
- **Safe live testing:** target only the specific LightMusic/picker HWND with
  `PostMessageW`; never send keys/clicks to `GetForegroundWindow()` from test
  scripts (it can hit the agent's own stop control). Back up and restore user data
  files mutated during tests; in phase 2, copy the fresh build to the installed exe path
  (`%ProgramFiles%\LightMusic\LightMusic.exe`, or run the full setup install),
  relaunch it and leave it running before reporting done. Release steps live in
  `skills/lightmusic-release/SKILL.md`.
- Playlist is the right sidebar; `Queue` is not a left source or a main view.
- LightAPO integration is read-only (never write LightAPO files); opening
  LightAPO sends `WM_APP + 12` (`WM_SHOW_EXISTING`) so its own thread shows and
  repaints it (no black frame). Keep it optional and silent when absent.

## App Icon Invariants (taskbar/tray)

1. **Win11 taskbar reads the button icon once, at button creation**, from the
   window/class icon, and caches it per AppUserModelID/exe path in Explorer.
   `WM_SETICON` changes afterwards do NOT update an existing taskbar button
   (verified experimentally). Never debug this by probing `WM_GETICON` alone:
   a correct `WM_GETICON`/`WM_SETICON` icon alongside a stale taskbar button
   is the expected cache behavior, not a painting bug.
2. **Set the identity explicitly.** Call
   `SetCurrentProcessExplicitAppUserModelID(L"LightSuite.LightMusic")` at
   startup so the taskbar takes the icon from the window instead of the exe
   file icon.
3. **Register the class with the themed icons.** In `MainWindow::create`,
   generate the themed small/big icons before `RegisterClassExW` and use them
   as `wc.hIcon`/`wc.hIconSm`; Explorer snapshots the class icon when it
   creates the button. Keep owning those handles in
   `themed_icon_small_`/`themed_icon_big_` until after window destruction.
4. **On theme/accent or DPI change, update every surface together**:
   `WM_SETICON` (small+big), `SetClassLongPtrW(GCLP_HICON/GCLP_HICONSM)`,
   the toolbar icon, and the tray via `App::update_tray_icon()`.
   `Shell_NotifyIcon(NIM_MODIFY)` updates the tray live; the taskbar button
   only picks the new icon on a fresh launch (cache), which is acceptable.
5. **Stale-color diagnosis:** if a fresh launch shows an old icon color in
   the taskbar while titlebar/toolbar/tray are correct, suspect the Explorer
   per-path icon cache first. Decisive test: launch a copy of the exe under a
   different path/name - if the button is correct there, it is cache, not
   code. Full cure for the user: rebuild the icon cache and restart Explorer
   with the app closed, then relaunch.
6. The exe file icon in Explorer stays the fixed shipped artwork (resource
   101); only the runtime surfaces (toolbar, taskbar, tray, titlebar) are
   recoloured from the artwork by `app_icon.*`.

## Audio and Decoder Invariants

- 11 formats: MP3, WAV, FLAC, AAC, M4A, ALAC, WMA, MP2, OGG (stb_vorbis), Opus
  (bundled libogg/libopus/opusfile), AIFF (own reader). Keep `open_audio_decoder`
  fallback order and Unicode paths.
- Playback runs off the UI thread; UI never blocks on decode/scan/I/O.
- Audio start stability: call `apply_audio_settings()` before every
  `play_file_async()` (cached/local path and the YouTube download drain), zero
  the WASAPI shared buffer before `Start()`, and ramp mid-playback gain changes
  over ~250 ms. Never let a new track start with the previous track's
  ReplayGain/volume/fade values for even one timer interval.
- Playback error rule: a failed track (YouTube download/decode or local
  decoder error) calls `skip_after_error()`: advance to the next queue row and
  stop if none remain, with a queue-length guard so all-failing queues cannot
  loop. Radio failures keep the existing failed-station marking instead.
- Radio playback replaces the right queue with that single station row
  (`play_radio_station`); stopping radio or Next/Prev clears the live queue row.
  Radio gain uses `rg_default_db`; YouTube ReplayGain analysis resolves the
  cached `.m4a` and is pre-analysed in the download worker.
- Dialog EDIT fix: size the prompt via `layout_prompt()` before `EM_SETSEL` /
  `SetFocus` (otherwise long prefilled names show only their tail).
- Tests: `scripts\build.bat` must end with `TEST_OK <n> checks` and `BUILD_OK`.
  Add or update tests for any core logic change (explorer, settings, library,
  queue, formatting, cache, tags, YouTube/radio URL/JSON parsing, column masks).

## Definition of Done (all required)

- [ ] `scripts\build.bat` passes (`TEST_OK`, `BUILD_OK`) with zero warnings in
      touched files.
- [ ] App rebuilt; relaunched/left running only in phase 2 (parent session).
- [ ] `skills/lightmusic-ui/SKILL.md` verification checklist completed for any
      UI change.
- [ ] No double-tinted selection, no stale hit rect, no leftover temp/test
      data or helper processes; DWM window animations remain enabled.
- [ ] Docs (`AGENTS.md`, `plan.md`, skills) updated when behavior changes.
- [ ] For UX/feature work: the full analogous matrix was implemented and
      verified proactively in one pass (all tables: resize + visibility menu +
      persistence; all sources: search → preview/play unsaved → Save → Rename →
      Delete; sidebar/marker/queue/player/empty/running/error states), not
      only the specific surface named in the request.

## Agent-driven Windows UI QA (elevated end-to-end, always)

Follow the global canonical method (`Agent-driven Windows UI QA` in the
user-level AGENTS.md). LightMusic profile: setup
window class `LightMusic.Setup`; elevated
Done capture/click are same-integrity direct (from medium integrity clicks
are silently dropped by UIPI — verified 2026-12-26, `click-finish` helper
exit 0; that helper pattern is only the medium-integrity fallback). Assert surfaces:
installed exe SHA256 vs `build\LightMusic.exe`, `seed-associations.flag`,
`HKCU\Software\LightMusic AssocSeeded`, `FileExts\<ext>\UserChoiceLatest`
ProgIds, HKLM uninstall entry, `%APPDATA%`/`%LOCALAPPDATA%\LightMusic`,
action-log seeded line. Known leftover: taskbar pin `.lnk` is NOT removed by
the uninstaller — report as `KNOWN-DEFECT`, never as PASS.
Capture preflight (verified): a minimized/cloaked target yields a failed
`PrintWindow` that does not raise — restore/show the window first, then
capture and validate the PNG. Elevated helpers must live in a durable
directory (repo/workspace scratch), never `%TEMP%`: a sibling cleaner's own
run deleted `%TEMP%` helpers mid-test. User clicks inside the app mid-run are
tolerated: keep steps idempotent and re-verify state by condition before
asserting, instead of assuming exclusive control of the window.
