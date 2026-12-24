# LightMusic - Agent Guide

LightMusic is a tiny, native C++17/Win32 local music player for the Light
suite. Songbird / classic iTunes / Windows Media Player layout: source sidebar
left, virtual library track table in the main pane, transport/now-playing bar
at the bottom, compact top toolbar with instant search. Portable single exe,
no installer, service, driver or admin rights; optional read-only integration
with LightAPO when installed.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build `build\LightMusic.exe` and `build\LightMusic-tests.exe`, then run the tests (`TEST_OK`, `BUILD_OK`) |
| `build\LightMusic.exe` | Launch the app |
| `build\LightMusic.exe --minimized` | Start hidden in the tray |
| `build\LightMusic-tests.exe` | Run pure logic + decoder smoke tests directly |
| `scripts\release-local.ps1 -BackupDir <dir>` | Build, test, package portable zip + `.sha256` |

## Versioning

- Single source of truth: `src\app_version.h` (`LIGHTMUSIC_VERSION_MAJOR/MINOR/PATCH`,
  `LIGHTMUSIC_VERSION_ANSI`, `LIGHTMUSIC_VERSION_WIDE`).
- Window title shows `LightMusic v<version>`; resource VERSIONINFO uses the
  same header. Bump only `app_version.h`.

## Architecture

- `src\main.cpp` - `wWinMain`: DPI awareness, `--minimized`, single-instance
  mutex (`Local\LightMusic.SingleInstance`), GDI+/DirectWrite init, loop.
- `src\app.*` - application controller: settings, library roots, background
  scan, cache, playback queue, LightAPO status polling, tray.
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
  - `artwork.*` - embedded cover-art extraction (ID3/FLAC/MP4/Ogg/WAV/AIFF).
  - `format.*` - duration, sizes, bitrate, sample rate formatting.
  - `settings.*` - `AppSettings` INI parse/format (`playlist_sidebar`,
    `sidebar_width`, `playlist_sidebar_width`, `explorer_view`, `minimal_mode`,
    `visible_columns`, `imported_file`).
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
- `src\ui\` - custom-drawn Win32 UI:
  - `theme.*` - Windows light/dark + accent palette, reload on setting change.
  - `text.*` / `gfx.*` - DirectWrite text and DIB canvas helpers.
  - `main_window.*` - Songbird/iTunes-style window shell, commands, dialogs.
  - `track_list.*` - virtual owner-data list view with custom draw,
    multi-select + marquee, column visibility, optional Explorer mode.
  - `source_sidebar.*` - All Tracks, smart views (Artists/Albums/Genres),
    saved playlists, MUSIC FOLDERS tree.
  - `playlist_sidebar.*` - right-hand PLAYLIST queue sidebar and full-width
    Playlist-only view in Minimal mode.
  - `transport.*` - centered transport bar, hover glow, seek/volume
    (5-step snapping + percentage indicator), cover art, playlist toggle.
  - `cover_art.*` - rounded cover-art thumbnail widget over `artwork_cache`.
  - `playlist_prompt.*` - themed modal text prompt / confirm dialogs.
  - `app_icon.*` - recolours the shipped artwork (resource 101) from the
    Windows accent/light-dark palette; the same themed HICON serves the
    in-app toolbar, taskbar/titlebar (`WM_SETICON`) and tray, regenerated on
    ImmersiveColorSet and DPI changes. The exe file icon stays the fixed
    resource artwork.
  - `tray.*` - tray icon/menu wrapper.
  - `themed_menu.*` - owner-drawn Win11-style popup menus (track, playlist,
    column, sidebar, tray) painted from `Theme` with the system handling
    keyboard/submenu behaviour; no classic square Win32 menus. The
    prompt/confirm dialogs (`playlist_prompt.*`) are borderless
    custom-caption windows with the same styling (never `MessageBoxW`).
- Full | Minimal switch (`minimal_mode` in config.ini): Minimal shows the
  play queue full-width only (no library/sidebar/search).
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
  (default off); standard Library view stays the default. Right-clicking the
  column header toggles column visibility (`visible_columns`).
- `third_party\stb_vorbis.c` - vendored Ogg Vorbis decoder (public domain/MIT).
- `src\tests\` - `test_main.cpp`, `test_core.cpp`, `test_audio.cpp`.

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
- Never require admin. Portable single exe with only Windows system DLLs and
  statically compiled decoders; no web runtime.
- Never write LightAPO files (`config.txt`, `active_profile.txt`) from
  LightMusic; integration is read-only (Tier 1).
- LightAPO is always optional: when absent, no chip, no errors, no slowdown.
- UI theme follows Windows light/dark + accent automatically; no theme switch.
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

- Every change ends with the freshly built app running (`build\LightMusic.exe`)
  left open for inspection if possible; if a check was not run or failed,
  report it plainly.

## Verification

- `scripts\build.bat` ends with `TEST_OK <n> checks` and `BUILD_OK`.
- Tests cover core logic (tags, scan, cache, queue, settings, formatting,
  explorer helpers) and decoder smoke tests; manual matrix: each of the 10
  formats plays/seeks and reports duration, corrupt file is skipped cleanly,
  huge library scrolls and filters instantly, light/dark/accent screenshots
  inspected, tray/hotkeys, LightAPO installed and absent flows.
- For every UI change follow `skills\lightmusic-ui\SKILL.md` (alignment, text
  hierarchy, held marquee/volume states when those areas change).
