# LightMusic - Implementation Plan

> Status: iteration 3 implemented (first quick feedback + optional Explorer/folder view + column visibility).

## 1. Vision

A tiny, native Win32 music player for local libraries. Ultra-light, ultra-fast,
library-first: a classic desktop jukebox layout in the spirit of Mozilla
Songbird, classic iTunes and Windows Media Player (source sidebar on the left,
library track list as the main pane, transport bar with now-playing at the
bottom, compact top toolbar with search), with native Windows 11 theming, no
web runtime, no installer required and no cloud or telemetry.

- Optional, zero-cost integration with LightAPO when installed.
- Single portable `LightMusic.exe`, per-user data in `%APPDATA%\LightMusic`.
- Target: interactive in under 150 ms, flat memory use, instant filtering and
  scrolling even with tens of thousands of tracks.

## 2. Goals and non-goals

### Goals

- Local library playback with a folder-first browser (FileZilla-style panes).
- At least 11 audio formats supported and verified on Windows 10 22H2 / 11.
- Fast metadata scan with a persistent cache; fully virtualized track view.
- Gapless-friendly, event-driven WASAPI playback with no UI blocking.
- Same visual language as the Light suite: custom-drawn Win32, follows Windows
  light/dark mode and accent color, per-monitor DPI aware, 4/8/12/16 spacing,
  defined text hierarchy, native Fluent icon glyphs.
- Optional LightAPO bridge that degrades silently when LightAPO is absent.

### Non-goals (initial)

- Streaming services (exception: optional YouTube song/playlist search and
  playlist import via external `yt-dlp`, cached locally), online metadata,
  scrobbling, lyrics, visualizers, skins.
- Video playback, CD ripping, tag editing, podcast management, casting.
- APO/DSP, EQ or limiter of its own (that is LightAPO's job).
- Installer, Windows service, driver or admin requirement.

## 3. Constraints and conventions

- Native C++17 / Win32, MinGW-w64 `g++` + `windres` (same as LightAPM and
  LightMonitor), statically linked libgcc/libstdc++, only Windows system DLLs
  plus statically compiled decoder libraries. Fallback to MSVC only if Media
  Foundation headers/libs under MinGW prove painful in the Phase 0 spike.
- Single source of truth for version: `src\app_version.h`.
- Window title: `LightMusic v<version>`.
- Data: `%APPDATA%\LightMusic\config.ini`, `library.cache`, `playlists\`.
  No hardcoded user paths or drive letters. Settings stored via shell paths
  and HKCU only.
- English only for code, identifiers, comments, docs and README.
- Portable: running from any folder works; no registry writes except optional
  per-user file associations / "open with" (out of MVP).
- Never commit, push, tag or publish unless explicitly asked.

## 4. UX - Songbird / classic iTunes / WMP layout

```
+--------------------------------------------------------------------------+
| [Add Folder] [Rescan]   [ Search library..............]   [LightAPO: ..] |
+----------------------+---------------------------------------------------+
| LIBRARY / SOURCES    |  Music / All Tracks              12,430 tracks    |
|  All Tracks  12,430  |  #  Title          Artist      Album    Time  Fmt |
|  Queue         3     |  1  Track A        Artist A    Album    3:42  FLAC|
|  MUSIC FOLDERS       |  2  Track B        Artist B    Album    4:05  MP3 |
|  [-] Music           |  ... (dense virtual list, alternating rows)        |
|    Albums            |                                                   |
|    Singles           |                                                   |
|  [-] Downloads       |                                                   |
|                      |                                                   |
+----------------------+---------------------------------------------------+
| [<<] [Play] [>>] [Stop]  0:42 / 3:42 [========------]   [vol ==----]     |
| Now playing: Artist - Title   FLAC 44.1 kHz / Stereo / 16-bit  [shuf][rep]|
+--------------------------------------------------------------------------+
```

- **Top toolbar**: app icon/title `LightMusic`, Add Folder, Rescan, library
  search/filter box (instant), LightAPO status chip (only when installed).
- **Left source sidebar** (classic iTunes/Songbird source list):
  - `LIBRARY` section: `All Tracks` (count). The play queue is NOT here; it
    lives in the right playlist sidebar.
  - `MUSIC FOLDERS` section: watched library roots with lazy folder
    expansion (folder names), right-click to add/remove root, rescan folder,
    reveal in Explorer. Dense source-list rows with native Fluent glyphs.
    Folders and files follow global natural ordering (numeric runs by value,
    separators ignored), and Library Folder view groups sections by natural
    folder path with natural file-name order inside each folder.
  - Optional smart views (`Artists`, `Albums`, `Genres`) as a stretch goal,
    not required for the first working build.
- **Right playlist sidebar** (`PLAYLIST`, toggleable from the transport and
  persisted as `playlist_sidebar=1`): compact list of the play queue with
  current-track highlight, position/title/artist/duration, double-click to
  jump/play, right-click remove/copy/reveal, Delete removes selection, Clear
  in the header. Counts shown in the header. Width ~280 logical px with a
  draggable splitter (width persisted as `playlist_sidebar_width`); collapsing
  it gives the library the full width. The left source sidebar splitter width
  persists as `sidebar_width`. Row context menu offers `Open Folder` (library
  folder view or Explorer folder) and `Open Album` (smart album view) for that
  track.
- **Main library pane** (Songbird/iTunes song table, FileZilla-like density):
  - Header with current view name and track count.
  - Native virtual `SysListView32` with `LVS_OWNERDATA` and custom draw; dense
    24-26 px rows, subtle alternating row shading, accent selection, now-playing
    row marked with an accent bar/icon.
  - Columns: `#`, `Title`, `Artist`, `Album`, `Duration`, `Format`, `Bitrate`,
    `Size`, `Path`. Clickable headers sort; filter box narrows instantly;
    double-click or Enter plays; multi-select; context menu: Play, Play next,
    Add to queue, Copy path, Reveal in Explorer.
  - Drag-and-drop files/folders onto the window plays or enqueues them.
  - Only visible rows are painted; zero per-row allocations during `WM_PAINT`.
- **Column visibility**: right-clicking the column header opens a checkable
  menu to enable/disable each column (`#`, `Title`, `Artist`, `Album`,
  `Duration`, `Format`, `Bitrate`, `Size`, `Path`); persisted as
  `visible_columns` bitmask in `config.ini`, at least one column always stays
  visible, and visible columns reflow to fill the table width.
- **Multi-selection**: Windows Explorer style. Click selects one row,
  Ctrl+click toggles, Shift+click selects a range, and holding the left button
  and dragging draws a marquee box that selects every row it intersects
  (Ctrl+drag adds to the selection). Selection is preserved by path across
  sort/rescan where possible; context menu and Enter act on the selection.
- **Optional Explorer (folder) view** - default OFF (`explorer_view=0`), for
  users who navigate by file/folder path instead of tags (e.g.
  `Korn > Issues > songs`):
  - Toolbar segmented toggle `Library | Explorer` (persisted in config.ini).
    Standard `Library` remains the default virtual track table.
  - `Explorer` turns the main pane into a Windows Explorer-like folder browser:
    breadcrumb path bar (`root > Korn > Issues`) with clickable segments and
    an Up button; folder rows first, then audio files in the current folder;
    name-first columns (`Name`, `Title`, `Artist`, `Album`, `Duration`,
    `Format`, `Size`), sortable.
  - Double-click folder enters it; double-click audio plays every audio file
    in that folder in displayed order from the clicked row. Right-click folder:
    Open, Play all, Reveal in Explorer, Copy path. Sidebar folder clicks
    navigate in Explorer mode and filter in Library mode.
  - Typing in search while in Explorer mode searches recursively under the
    current folder and shows a flat result list; clearing returns to the
    folder listing. Paths come from the library index (no extra filesystem
    scan) with case-insensitive Windows path matching.
- **Bottom transport bar** (classic player bar):
  - Transport buttons (prev / play-pause / next / stop) centered horizontally;
    hover shows a soft accent glow/halo on the buttons like old Windows Media
    Player (play/pause is the largest accent button).
  - Seek slider with elapsed/total time; now-playing `Artist - Title` and
    output info (format / sample rate / channels / bit depth) on the left;
    shuffle, repeat, playlist toggle and volume on the right.
  - Volume snaps to 5-point steps, mouse wheel over it changes in 5% steps,
    and a floating percentage indicator appears while dragging/wheeling
    (hides shortly after the change).
- **Tray**: close hides to tray (setting, default on). Single left-click opens
  the compact custom quick panel (now playing, prev / play-pause / next, volume,
  Clear queue with inline Yes/No confirmation, Open LightMusic, Rescan library),
  double-click opens the main window, right-click menu has checkable Show quick
  panel (`tray_quick_panel`, default on) and Quit. `--minimized` starts hidden.
- **Hotkeys**: Space play/pause, arrows seek/prev/next, Enter play selection,
  `Ctrl+F` focus filter, `Ctrl+O` add folder, `Ctrl+Shift+Q` toggle queue.
  Optional global media-key handling via `WM_APPCOMMAND` / `RegisterHotKey`.
- **Theme**: follows Windows light/dark + accent automatically via the same
  `AppsUseLightTheme` / accent approach used in the suite; reload on
  `WM_SETTINGCHANGE`; no theme switch toggle.

## 5. Supported formats (11)

Phase 0 spike on this Windows 11 machine confirmed native Media Foundation
decoders for MP3/MPEG audio, FLAC, AAC, ALAC, WMA, ALAC, and WAV PCM/ADPCM;
Ogg Vorbis will use vendored `stb_vorbis.c`, and AIFF an own PCM reader. The
format matrix is 11 formats/containers:

| # | Format | Extensions | Decoder |
|---|--------|------------|---------|
| 1 | MP3 (MPEG Layer III) | `.mp3` | Media Foundation (MPEG Audio Decoder MFT) |
| 2 | WAV (PCM / float / ADPCM) | `.wav` | Media Foundation / own PCM fallback |
| 3 | FLAC | `.flac` | Media Foundation (FLAC Decoder MFT) |
| 4 | AAC (ADTS) | `.aac` | Media Foundation (AAC Decoder MFT) |
| 5 | M4A / MP4 audio (AAC) | `.m4a`, `.mp4`, `.m4b` | Media Foundation |
| 6 | ALAC (Apple Lossless in M4A) | `.m4a` | Media Foundation (ALAC Decoder MFT) |
| 7 | WMA (Standard / Pro / Lossless) | `.wma` | Media Foundation (WMAudio Decoder MFT) |
| 8 | MP2 (MPEG Layer II) | `.mp2` | Media Foundation (MPEG Audio Decoder MFT) |
| 9 | Ogg Vorbis | `.ogg`, `.oga` | Vendored `stb_vorbis.c` (static) |
| 10 | AIFF / AIFF-C (PCM / float / sowt) | `.aif`, `.aiff` | Own PCM/float reader |
| 11 | Opus | `.opus` | Bundled libogg/libopus/opusfile |

- Stretch/optional (not required for the 11): AMR-NB `.amr` (native MF),
  WavPack `.wv`, Monkey's Audio `.ape`, AC-3.
- Decoder selection is runtime fallback based, not OS-version hardcoded: try
  MF first, then the own/stb decoder for `.ogg`/`.aiff`/`.wav` if MF fails.
- Unsupported/corrupt files: row stays listed by extension, playback shows a
  clear inline status message, never crashes or blocks the queue.

## 6. Architecture

```
LightMusic/
  AGENTS.md               project guide and invariants
  plan.md                 this plan
  third_party/
    stb_vorbis.c          vendored Ogg Vorbis decoder (public domain/MIT)
    README.md             provenance and license notes
  src/
    app_version.h
    main.cpp              wWinMain, DPI, single instance, CLI flags
    app.*                 controller: windows, settings, library, player
    core/                 pure logic, unit-tested (no UI)
      track.*             Track struct, display helpers
      tags.*              lightweight tag readers (ID3v1/v2, VorbisComment,
                          MP4 ilst, RIFF INFO, AIFF, ASF/WMA basics)
      scan.*              folder walk rules, extension filter
      library.*           in-memory index, sorting, filtering, summaries
      cache.*             library cache serialization/versioning
      playlist.*          queue, shuffle/repeat, play-next, insert-next
      explorer.*          folder entries, breadcrumbs, path containment
      format.*            time, bitrate, size, number formatting
      settings.*          AppSettings INI parse/format (sidebar/explorer/columns)
    platform/
      util.*              QPC time, paths, file helpers
      storage.*           %APPDATA% paths, atomic config/cache writes
      decoder.*           decoder interface + factory
      decoder_mf.*        IMFSourceReader -> float PCM pipeline
      decoder_vorbis.*    stb_vorbis wrapper
      decoder_aiff.*      AIFF/AIFF-C PCM reader
      player.*            audio worker, WASAPI shared output, seek/volume
      lightapo_bridge.*   optional LightAPO detection/status/open
    ui/
      main_window.*       Songbird/iTunes-style shell, commands, dialogs
      track_list.*        virtual owner-data list view + custom draw
      source_sidebar.*    All Tracks + MUSIC FOLDERS tree pane
      playlist_sidebar.*  right PLAYLIST (queue) sidebar
      transport.*         centered transport, glow, seek/volume indicator
      theme.* text.* gfx.* tray.*   shared suite patterns
    setup/
      setup.cpp           custom Win32 setup/uninstaller (LightCleaner style,
                          embeds the app as RCDATA 501, elevated auto-continue,
                          launches the app unelevated only on Done > Finish;
                          --unattended never launches)
  resources/              icon + VERSIONINFO + LightMusicSetup.rc
  scripts/                build.bat, release-local.ps1
  src/tests/              pure logic + decoder smoke tests
  docs/                   screenshots, README assets
```

### Library scan and cache

- Background scanner on a low-priority worker thread; UI thread only swaps
  finished batches. Recursive walk skips hidden/system files, avoids reparse
  loops, uses extension filter from section 5.
- Metadata reader is a fast header parser (no full-file decode): ID3v1/v2 for
  MP3/AAC, VorbisComment for FLAC/Ogg/Opus, MP4 `ilst` atoms for M4A/MP4,
  RIFF INFO for WAV, chunk parsing for AIFF, ASF header basics for WMA, with
  filename fallback for Title. Duration parsed from headers; VBR MP3 resolved
  by a fast frame scan on first scan (or lazily on play) and cached.
- Binary cache `library.cache` keyed by `path + size + mtime` with a format
  version; unchanged files skip tag parsing. Cache is written atomically
  (temp + replace) and loaded synchronously at startup for instant UI.
- Library roots and per-root display state stored in `config.ini`; a rescan
  picks up added/removed files incrementally and updates counts.

### Playback engine

- One decode worker thread + one WASAPI output thread (or a single owner
  thread with an event-driven loop): decode a few buffers ahead into a small
  ring buffer, output in shared mode with event-driven waits, no busy polling.
- Use `AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY`
  to let Windows resample to the device mix format; output is 32-bit float
  where possible. No exclusive mode in MVP.
- Preload and decode the next queue track while the current one is near its
  end for gapless-style transitions; handle track change, seek, pause (keep
  position, silence output) and stop cleanly.
- Volume applied in the app to the float stream (smooth ramp to avoid clicks);
  device is exposed to LightAPO's per-app mixer automatically because output
  is a normal shared-mode WASAPI session on the default endpoint.
- Device/default-endpoint change: rebuild output, keep position, resume.
- Decoder abstraction: `open(path) -> PCM frames (float or S16) + sample
  rate/channels`, seek, duration, close. MF path is primary; fallbacks are
  used only for formats MF cannot open on that OS build.
- Corrupt file or unsupported codec: skip to next with status message.

### Performance budgets

| Metric | Budget |
|--------|--------|
| Cold start to usable window (cache present) | < 150 ms |
| Idle memory with 20k tracks, nothing playing | < 40 MB |
| Scan 10k files (cold) | < 10 s typical SSD, incremental rescan < 1 s |
| Filter/sort 20k tracks | < 30 ms keystroke-to-paint |
| UI thread block during scan/playback | never > 16 ms |
| Background CPU while playing | < 1% of one core |
| Binary size | one small exe, static decoders, no runtime |

## 7. LightAPO integration (optional)

Two tiers, decided by capability rather than coupling:

### Tier 1 - zero-change integration (MVP)

- **Detection**: LightAPO is present if `%ProgramData%\LightAPO\config.txt`
  exists or the LightAPO window (`LightAPOWindow`) / uninstall entry is
  detected. Checked when the main window initializes and refreshed on a slow
  timer or file-change watch; zero work when absent.
- **Status chip**: read-only `config.txt` (`enabled`) and
  `active_profile.txt` to show `LightAPO: EQ On - <preset>` or
  `LightAPO: Off` in the toolbar/transport bar. Click opens LightAPO (activate
  `LightAPOWindow` or launch `%ProgramFiles%\LightAPO\LightAPO.exe`).
  Context menu: Open LightAPO, Show status.
- **Automatic synergy (no code)**: playback goes to the default endpoint, so
  LightAPO's APO (EQ, limiter) processes it exactly like any other audio;
  LightAPO Mixer lists `LightMusic.exe` as a session; LightAPO Recorder can
  capture it from stereo mix or app audio.
- LightMusic never writes LightAPO files (`config.txt` is written by the APO's
  auto-clip and GUI; writing it from outside would race).

### Tier 2 - interactive bridge (optional follow-up, requires a small LightAPO change)

- Add a small local IPC endpoint to LightAPO (named pipe or registered
  window message on `LightAPOWindow`) to query state and request commands:
  toggle EQ bypass, select preset, open window, read live meter.
- LightMusic chip becomes clickable to toggle bypass and offers a preset menu
  when Tier 2 is available; silently falls back to Tier 1 otherwise.
- Must not affect the APO/audio path, must keep LightAPO working standalone,
  and must not be required for LightMusic to build or run.
- Decision point after MVP: implement only if the read-only chip feels
  insufficient.

## 8. Milestones

### Phase 0 - Skeleton and risk spikes

- Create repo layout, `scripts\build.bat` (MinGW C++17 + windres, outputs
  `build\LightMusic.exe` and `build\LightMusic-tests.exe`, runs tests with
  `TEST_OK` / `BUILD_OK`), `src\app_version.h`, version resource and icon.
- Spike A: compile + link Media Foundation under MinGW, decode one file per
  format family; verify ALAC on Windows 11 and record which formats need
  fallback decoders.
- Spike B: WASAPI event-driven shared-mode playback with AUTOCONVERTPCM.
- Spike C: shell window with FileZilla layout skeleton, theme, DPI, virtual
  list with 20k dummy rows to validate scroll/filter cost.
- Exit: all target formats decode and play on a clean machine; budgets in
  section 6 look realistic.

### Phase 1 - Library browser

- Watched roots (add/remove, drag-drop), background scanner, tag readers,
  binary cache load/save, incremental rescan.
- Tree pane (roots + lazy folders + All tracks) and virtual track list with
  columns, sort, filter, context menu, reveal in Explorer.
- Unit tests for tag parsers, scan rules, cache round-trip, sort/filter and
  formatting. Visual capture check of main window (light/dark/accent).

### Phase 2 - Playback and transport

- Decoder abstraction with all target formats, WASAPI output, seek, pause,
  stop, volume, prev/next, shuffle/repeat, queue panel, play-next, drag-drop
  enqueue, gapless preload, device-change handling.
- Tray icon/menu, minimize behavior, settings persistence, media keys,
  now-playing and output info in transport bar, clear error handling.
- Tests: queue/shuffle logic, decode smoke tests with synthetic fixtures per
  format, manual playback of real files for every format.

### Phase 3 - LightAPO bridge and polish

- Tier 1 detection, status chip, open LightAPO, verify absent/present flows.
- Optional Tier 2 IPC only if agreed after reviewing MVP.
- Performance pass against section 6 budgets; fix any scan/UI stalls.
- README (English, Light suite style with badges/screenshots), release
  packaging script, final verification checklist.

### Phase 4 - Delivery

- Build passes with `TEST_OK <n> checks` and `BUILD_OK`.
- Run the app with the latest build, inspect screenshots and real playback,
  leave it open for inspection. Report any skipped/failed check plainly.

## 9. Verification

- `scripts\build.bat` builds GUI + tests and prints `TEST_OK <n> checks` and
  `BUILD_OK`.
- `build\LightMusic-tests.exe` covers pure logic and decoder smoke tests.
- Manual matrix: each of the 10+ formats plays, seeks and reports duration;
  corrupt file is skipped cleanly; 20k-track library scroll/filter/startup
  meets budgets; light/dark/accent and DPI scaling screenshots inspected;
  tray/minimize/hotkeys; LightAPO installed (chip shows preset/EQ state, click
  opens it, app appears in LightAPO Mixer, audio is processed) and not
  installed (no chip, no errors, no slowdown).

## 10. Risks and mitigations

- **Media Foundation under MinGW**: verify in Phase 0; fallback to MSVC build
  (same as LightAPO) or miniaudio/dr_* decoders for mp3/wav/flac if needed.
- **Codec licensing/size**: prefer OS codecs; the only bundled decoder is
  `stb_vorbis.c` (public domain / MIT); no GPL-only components. Opus/WavPack
  remain optional and are added only if a permissive, small static build fits.
- **Tag edge cases**: keep parsers defensive (bounds checks, fuzz-ish tests),
  fall back to filename metadata, never fail the scan on one bad file.
- **Huge libraries**: virtual list + cached index + incremental batches;
  never allocate per-row strings during paint.
- **Device changes / audio glitches**: event-driven WASAPI with explicit
  recovery, silence-safe pause and smooth volume ramp.
- **LightAPO coupling**: read-only Tier 1 means LightMusic has no runtime
  dependency on LightAPO; IPC Tier 2 is additive and optional.

## 11. Decisions and open questions

Resolved for iterations 2-3:

- Visual style: Songbird / classic iTunes / Windows Media Player, not a
  two-pane file manager: source sidebar, main library table, right playlist
  sidebar, bottom transport with centered controls.
- Toolchain: MinGW-w64 C++17 single portable exe (same as LightAPM).
- Required formats: the 10 in section 5 (MF native + stb_vorbis + AIFF reader).
- Tray closing: default on, configurable in `config.ini`; `--minimized`
  starts hidden. All app UI and text in English.
- LightAPO: Tier 1 read-only status chip + click-to-open; opening uses
  LightAPO's own `WM_SHOW_EXISTING` message to avoid black frames. Tier 2
  interactive IPC remains an optional follow-up.
- Iteration 3 feedback: playlist right sidebar, multi-select + rubber-band
  marquee, column show/hide menu, centered transport with WMP-style hover
  glow, volume 5-step wheel/drag with floating percentage indicator, and
  optional Explorer/folder view (default off).
- Native Windows 11 maximize/restore animation is kept via DWM transitions.
  Its transient cross-fade was confirmed to happen identically in Spotify,
  Discord and minimal Win32 windows; it is OS behavior, not an app glitch, and
  the app must not disable DWM animations.

Next iterations (continuing the plan):

1. Persistent saved playlists + `.m3u8` import/export — implemented.
2. Full / Minimal switch + drag-and-drop targets (section 12) — implemented.
3. Smart views (Artists / Albums / Genres) in the sidebar — implemented.
4. Cover art display in the now-playing area — implemented (embedded art +
   folder sidecar fallback) plus theme-tinted runtime app icon.
5. README + release packaging + performance stress pass — implemented
   (packaged zip + sha256, 20k-track query/cache benchmark).
6. Interactive LightAPO control (bypass/preset) from LightMusic: optional.
7. Stretch formats: Opus implemented; WavPack, APE, AC-3 remain optional.

## 12. Full / Minimal Mode and Drag-and-Drop

### Full vs Minimal switch

- Persisted `minimal_mode` setting in `config.ini` (default false = current Full
  player: left sidebar + library table + right PLAYLIST queue).
- Visible `Full | Minimal` segmented toggle in the toolbar (same pill pattern
  as `Library | Explorer`), hotkey `Ctrl+M`, and tray menu item.
- Minimal ("Playlist only") mode: hides the left library sidebar, saved
  playlists tree, main library/explorer pane and its header/search/Add Folder/
  Rescan controls; the PLAYLIST queue becomes the full-width primary table
  (`#`, `Title`, `Artist`, `Album`, `Duration`, `Format`) with the same
  selection, double-click jump, Delete/Clear, context menu and scrollbar
  behavior; toolbar keeps wordmark, Full|Minimal toggle and optional LightAPO
  chip; transport bar stays full-width. Window minimum shrinks to ~440x340
  logical in Minimal mode and restores the 960x520 minimum in Full mode.
- Minimal mode never scans or shows the library; startup honors
  `minimal_mode`; empty queue shows "Playlist is empty. Drop audio files here."

### Drag-and-drop targets

- **Minimal mode / PLAYLIST sidebar**: dropped audio files append to the play
  queue; dropped folders append all supported audio files found recursively
  (sorted). If the queue was empty and stopped, playback starts at the first
  dropped track; otherwise the current track keeps playing.
- **Library pane / left sidebar (Full mode)**: dropped folders add watched
  library roots and rescan; dropped audio files are added to the library as
  persisted imported tracks (`imported_file=<path>` entries, shown in All
  Tracks; a source for them if practical) without copying the files.
- **Saved playlist row** (when saved playlists land): dropped files/folders
  resolve to tracks and append to that saved playlist.
- **Transport / rest of window (Full mode)**: dropped audio files append to
  the playlist/queue (folders recurse) instead of replacing the queue.
- Drop point chooses the target (`DragQueryPoint`); unsupported files are
  ignored safely. Optional visual drop-zone highlight later.

## Pending checklist (2026-12-24)

### Sidebar / playlist
- [x] Add a whole music folder to the playlist/queue in one action from the
      left sidebar (MUSIC FOLDERS context menu).
- [x] Scrollbars (left sidebar and right playlist): wider invisible grab
      area, thumb expands on hover/drag, hand cursor over the whole scroll
      strip. Hold-drag must work everywhere (track list already does).

### Minimal mode
- [x] Column visibility menu (right-click header) also available in Minimal
      mode; Minimal and the right playlist share the same column set from
      `visible_columns`.

### Options dialog (new, persisted in config.ini)
- [x] Logarithmic volume curve on/off.
- [x] Track-change fade on/off + duration in seconds.
- [x] Tray icon on/off.
- [x] Theme: system / light / dark override.
- [x] File associations: per-extension list (register/unregister under HKCU).
- [x] ReplayGain normalization (AIMP-style): enable, default gain, analyse
      on-the-fly, track preamp, use-tag-values preamp, source (file/track).
- [x] Global font size: small / medium / large.

### Library organization (generic, any user's tags)
- [x] Canonicalize Artists/Albums/Genres grouping: case/diacritic-insensitive
      keys, most-common display name, split multiple artists, strip
      "feat." credits from the artist key, merge Unknown/empty variants.
- [x] Derive missing artist/album from folder structure (parent = album,
      grandparent = artist) as a fallback when tags are absent.

### Explorer view parity
- [x] Explorer file right-click menu = Library track menu (Play, Play Next,
      Add to Queue, Add to Playlist submenu, Copy Path, Reveal), plus
      Open/Play All for folders.

### Transport / now playing
- [x] No embedded cover: show the themed app icon in the now-playing art
      slot instead of blank.
- [x] Remove the Stop button.
- [x] Shuffle left of Previous and Repeat right of Next (center cluster).

### Feedback pass (2026-12-24)
- [x] Minimal mode Music Folders toggle defaults ON; sidebar source clicks
      (All Tracks, smart groups, folders, saved playlists) show the selected
      library view in the center; transport queue button toggles back to the
      playlist.
- [x] Playlist (Minimal table and Full sidebar) supports column sorting,
      drag-and-drop row reordering, Auto-fit/Default column widths and
      Default order; Library/Explorer header menus include Default sort order.
- [x] Library folder view groups tracks by subfolder/album with section
      headers while preserving the chosen sort inside each folder.
- [x] Switching Minimal/Full reuses the loaded/cached library instead of
      rescanning; only an empty library triggers a scan on first switch.
