# LightMusic

Lightweight native Windows music player for local libraries. Songbird / classic
iTunes / Windows Media Player layout with a source sidebar, virtual track table,
playlist queue and centered transport bar. Portable single executable, no
installer, no service, no admin rights.

## Features

- **Library-first layout**: toolbar with instant search, left source sidebar
  (`All Tracks`, `Playlists`, `Music Folders`), main virtualized track table,
  playlist queue sidebar and bottom transport bar.
- **Fast scanning**: background recursive scanner, compact metadata cache in
  `%APPDATA%\LightMusic\library.cache`, shared immutable library snapshot
  (no per-queue Track copies) and incremental rescans.
- **11 audio formats**: MP3, WAV, FLAC, AAC (ADTS), M4A/MP4 (AAC), ALAC (M4A),
  WMA, MP2, Ogg Vorbis (bundled stb_vorbis), Opus (bundled libogg/libopus/
  opusfile) and AIFF/AIFF-C.
- **Playback**: WASAPI shared-mode event-driven output, seek, pause/resume,
  short smooth fades (start, play/pause, seek, next/prev) plus configurable
  track-change fade, volume (5-point steps with percentage indicator), optional
  logarithmic volume curve, shuffle, repeat Off/All/One, queue jump and
  preloading of the next track.
- **ReplayGain**: track/album gain from tags, optional on-the-fly loudness
  analysis, preamp offsets, default gain fallback and album-gain preference.
- **Global media keys**: play/pause, next and previous work system-wide (even
  when LightMusic is unfocused or hidden in the tray) via registered hotkeys.
- **Playlist sections**: queues from folders/albums automatically show
  `Artist - Album` (or folder) section headers, and dragging folder trees onto
  the queue shows one section per album.
- **Selection and columns**: Explorer-style multi-selection (Ctrl/Shift click
  and rubber-band drag), sortable columns and header right-click show/hide
  columns persisted in `config.ini`.
- **Saved playlists**: persistent `.m3u8` playlists stored under
  `%APPDATA%\LightMusic\playlists`, create/rename/delete, add selected tracks,
  import/export M3U/M3U8.
- **Smart views**: collapsible `ARTISTS`, `ALBUMS` and `GENRES` sections in the
  sidebar showing grouped library tracks with counts; click a group to see its
  tracks in the main table with sort/filter/selection/playback. Grouping
  canonicalizes case/diacritics/multi-artist credits and derives missing
  artist/album from the folder structure.
- **Cover art**: embedded artwork (ID3v2 APIC/PIC, FLAC PICTURE, MP4/M4A covr,
  Ogg/Opus METADATA_BLOCK_PICTURE, WAV/AIFF ID3) with folder sidecar fallback
  (`cover.*`, `folder.*`, `front.*`, `album.*`, `albumart.*`, `thumb.jpg`),
  decoded through WIC with an LRU thumbnail cache and shown in the transport
  now-playing block (the themed app icon is used when a track has no art).
- **App icon**: the shipped artwork (`resources\lightmusic.ico`) recoloured at
  runtime from the Windows accent/light-dark palette; the same themed icon is
  used for the in-app toolbar, the taskbar/titlebar and the tray, and it
  regenerates on theme or DPI changes.
- **Options window**: native Windows title bar, live-applied settings without
  an Apply button: theme override (System/Light/Dark), UI zoom slider 70–130%
  (default 110), logarithmic volume, track-change fade, tray icon, Start
  Menu/Desktop shortcuts, per-extension `Open with` file associations,
  ReplayGain and audio settings.
- **Full / Minimal switch**: `Full | Minimal` toolbar toggle (also `Ctrl+M`
  and tray menu, persisted as `minimal_mode`). Minimal mode is a playlist-only
  window (no library/search) that can shrink to 440x340, with full-width queue
  columns, a `Music Folders` button that unfolds the left folder sidebar, and
  the same transport bar.
- **Drag-and-drop targets**: dropping files/folders onto the queue/Playlist
  sidebar (or anywhere in Minimal mode) appends them to the queue; dropping
  onto the library pane/sidebar adds folders as library roots and loose audio
  files as persisted imported tracks (without copying); dropping onto a saved
  playlist row adds tracks to that playlist.
- **Optional Explorer view**: toggle `Library | Explorer` in the pane header
  (`explorer_view`, default off) for path-first browsing like Windows Explorer
  with breadcrumbs, folder-first rows, folder playback and recursive search.
- **Optional LightAPO integration**: read-only status chip
  (`LightAPO - EQ On - <preset>`) when installed; clicking opens LightAPO.
  Audio automatically passes through LightAPO's APO, appears in its mixer and
  can be recorded by its recorder.
- **Windows integration**: follows Windows light/dark theme and accent color,
  per-monitor DPI aware, single instance with file forwarding, tray icon/menu,
  per-user `Open with` registration, Start/Desktop shortcuts, drag-and-drop
  files and folders, `--minimized` startup, per-user config.

## Usage

Run `build\LightMusic.exe`:

- **Add Folder** adds a library root; **Rescan** refreshes metadata and cache.
- Double-click or press Enter on a track to play it; use Ctrl/Shift click or
  drag a selection box for multiple tracks.
- Right-click menus are consistent across the app:
  - Tracks/files: Play, Play Next, Add to Queue, Add to Playlist, Copy Path,
    Reveal in Explorer (plus Remove from Playlist in saved playlists).
  - Folders (Explorer or `Music Folders` sidebar): Play (replaces the queue
    with the folder's files and plays), Add to Queue, Add to Playlist,
    Reveal, Rescan / Remove Folder for roots.
  - Playlist rows: Play, Remove from Playlist, Add to Playlist, Copy Path,
    Reveal in Explorer.
  - Smart groups and saved playlists follow the same ordering.
- Right-click the column header to show or hide columns.
- The playlist sidebar/full-width playlist can be grouped by album/folder
  sections automatically; drag splitters to resize the sidebars (both sides cap
  at the same maximum width).
- Use the `Library | Explorer` segmented toggle to switch between the standard
  tag-based library and the optional folder/path-based Explorer view.
- In Minimal mode use the `Music Folders` button to unfold the folder tree.
- Tray: close hides to tray (`close_to_tray=1`); tray menu has Play/Pause,
  Next, Previous, Open, Minimal mode and Quit.
- Hotkeys: Space play/pause, Enter play selection, Left/Right seek 5 s,
  Ctrl+F search, Ctrl+O add folder, Ctrl+M toggle Minimal, Ctrl+Shift+Q toggle
  queue sidebar, Ctrl+Q quit, Esc clear search. Global media keys
  play/pause/next/previous work in the background.

## Data and configuration

All per-user state lives under `%APPDATA%\LightMusic`:

- `config.ini`: volume, shuffle/repeat, sort, window rect, library roots,
  `playlist_sidebar`, `explorer_view`, `minimal_mode`, `visible_columns`,
  `close_to_tray`, `theme_mode`, `zoom_percent`, `log_volume`, `fade_enabled`,
  `fade_seconds`, `tray_enabled`, `shortcut_start_menu`, `shortcut_desktop`,
  `replaygain_*` and `rg_*`.
- `library.cache`: versioned metadata cache (ReplayGain fields included).
- `session.dat`: last queue/current track/position (saved on changes and every
  60 s while playing).
- `playlists\*.m3u8`: saved playlists.

## Performance

- Off-screen DIB surface and DirectWrite render target reused per thread.
- Partial painting: only invalidated rectangles are rendered (the 10 Hz
  transport update paints only the transport strip).
- Shared immutable library snapshot; queues reference snapshot indices instead
  of copying Track objects.
- Session file and settings writes are throttled; scanning runs on a
  below-normal-priority worker thread.
- Measured with a 2,775-track library while playing: ~1% of one core average,
  ~18 MB private RAM, no periodic disk writes during steady playback.

## Building

Requires MinGW-w64 (g++ C++17, gcc, windres) on PATH and `ffmpeg` only if you
want to generate test audio fixtures.

```powershell
.\scripts\build.bat
.\build\LightMusic-tests.exe
.\scripts\release-local.ps1 -BackupDir <dir>
```

`build.bat` uses the incremental builder (`scripts\build-incremental.ps1`),
builds `build\LightMusic.exe` and `build\LightMusic-tests.exe` and runs the
tests (`TEST_OK <n> checks`, `BUILD_OK`). Stop any running `LightMusic.exe`
first; the script reports a clear error if the app is open.

## Compatibility and limitations

- Windows 10 22H2 and Windows 11 x64 (MinGW-w64 UCRT build).
- Shared-mode WASAPI only; exclusive-mode/ASIO streams bypass LightAPO.
- Cover art reads embedded art plus jpg/jpeg/png sidecars in the track's own
  folder (no parent-folder multi-disc search); WMA WM/Picture is not supported.
- WavPack and APE are not supported yet (remaining stretch formats).
- Native Windows 11 maximize/restore animation is kept enabled; its transient
  cross-fade is DWM behavior shared by other desktop apps.

## License

MIT. See `LICENSE`.
