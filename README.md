# LightMusic

Lightweight native Windows music player for local libraries. Songbird / classic
iTunes / Windows Media Player layout with a source sidebar, virtual track table,
right-hand playlist queue and centered transport bar. Portable single
executable, no installer, no service, no admin rights.

## Features

- **Library-first layout**: toolbar with instant search, left source sidebar
  (`All Tracks`, `Playlists`, `Music Folders`), main virtualized track table,
  right `PLAYLIST` queue sidebar and bottom transport bar.
- **Fast scanning**: background recursive scanner, compact metadata cache in
  `%APPDATA%\LightMusic\library.cache`, cached startup and incremental rescans.
- **11 audio formats**: MP3, WAV, FLAC, AAC (ADTS), M4A/MP4 (AAC), ALAC (M4A),
  WMA, MP2, Ogg Vorbis (bundled stb_vorbis), Opus (bundled libogg/libopus/
  opusfile) and AIFF/AIFF-C.
- **Playback**: WASAPI shared-mode event-driven output, seek, pause/resume,
  volume (5-point steps with percentage indicator), shuffle, repeat
  Off/All/One, queue jump and preloading of the next track.
- **Selection and columns**: Explorer-style multi-selection (Ctrl/Shift click
  and rubber-band drag), sortable columns and header right-click show/hide
  columns persisted in `config.ini`.
- **Saved playlists**: persistent `.m3u8` playlists stored under
  `%APPDATA%\LightMusic\playlists`, create/rename/delete, add selected tracks,
  import/export M3U/M3U8.
- **Smart views**: collapsible `ARTISTS`, `ALBUMS` and `GENRES` sections in the
  sidebar showing grouped library tracks with counts; click a group to see its
  tracks in the main table with sort/filter/selection/playback.
- **Cover art**: embedded artwork (ID3v2 APIC/PIC, FLAC PICTURE, MP4/M4A covr,
  Ogg/Opus METADATA_BLOCK_PICTURE, WAV/AIFF ID3) with folder sidecar fallback
  (`cover.*`, `folder.*`, `front.*`, `album.*`, `albumart.*`, `thumb.jpg`),
  decoded through WIC with an LRU thumbnail cache and shown in the transport
  now-playing block.
- **App icon**: the shipped artwork (`resources\lightmusic.ico`) recoloured at
  runtime from the Windows accent/light-dark palette; the same themed icon is
  used for the in-app toolbar, the taskbar/titlebar and the tray, and it
  regenerates on theme or DPI changes.
- **Full / Minimal switch**: `Full | Minimal` toolbar toggle (also `Ctrl+M`
  and tray menu, persisted as `minimal_mode`). Minimal mode is a playlist-only
  window (no library/sidebar/search) that can shrink to 440x340, with full-width
  queue columns and the same transport bar.
- **Drag-and-drop targets**: dropping files/folders onto the queue/Playlist
  sidebar (or anywhere in Minimal mode) appends them to the queue; dropping
  onto the library pane/sidebar adds folders as library roots and loose audio
  files as persisted imported tracks (without copying); dropping onto a saved
  playlist row adds tracks to that playlist.
- **Optional Explorer view**: toggle `Library | Explorer` in the pane header
  (`explorer_view`, default off) for path-first browsing like Windows Explorer
  with breadcrumbs, folder-first rows, folder playback and recursive search.
- **Optional LightAPO integration**: read-only status chip
  (`LightAPO · EQ On · <preset>`) when installed; clicking opens LightAPO.
  Audio automatically passes through LightAPO's APO, appears in its mixer and
  can be recorded by its recorder.
- **Windows integration**: follows Windows light/dark theme and accent color,
  per-monitor DPI aware, single instance, tray icon/menu, drag-and-drop files
  and folders, media keys, `--minimized` startup, per-user config.

## Usage

Run `build\LightMusic.exe`:

- **Add Folder** adds a library root; **Rescan** refreshes metadata and cache.
- Double-click or press Enter on a track to play it; use Ctrl/Shift click or
  drag a selection box for multiple tracks; right-click for Play, Play Next,
  Add to Queue, Add to Playlist, Copy Path and Reveal in Explorer.
- Right-click the column header to show or hide columns.
- The right `PLAYLIST` sidebar is the active play queue; double-click a row to
  jump, Delete removes, Clear empties it.
- Use the `Library | Explorer` segmented toggle to switch between the standard
  tag-based library and the optional folder/path-based Explorer view.
- Tray: close hides to tray (`close_to_tray=1`); tray menu has Play/Pause,
  Next, Previous, Open and Quit.
- Hotkeys: Space play/pause, Enter play selection, Left/Right seek ±5 s,
  Ctrl+F search, Ctrl+O add folder, Ctrl+Shift+Q toggle queue sidebar,
  Ctrl+Q quit, Esc clear search.

## Data and configuration

All per-user state lives under `%APPDATA%\LightMusic`:

- `config.ini`: volume, shuffle/repeat, sort, window rect, library roots,
  `playlist_sidebar`, `explorer_view`, `visible_columns`, `close_to_tray`.
- `library.cache`: versioned metadata cache.
- `playlists\*.m3u8`: saved playlists.

## Building

Requires MinGW-w64 (g++ C++17, gcc, windres) on PATH and `ffmpeg` only if you
want to generate test audio fixtures.

```powershell
.\scripts\build.bat
.\scripts\build\LightMusic-tests.exe
.\scripts\release-local.ps1 -BackupDir <dir>
```

`build.bat` builds `build\LightMusic.exe` and `build\LightMusic-tests.exe` and
runs the tests (`TEST_OK <n> checks`, `BUILD_OK`).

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
