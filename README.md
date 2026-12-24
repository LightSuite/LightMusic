<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightMusic icon">
</p>
<h1 align="center">LightMusic</h1>
<p align="center">
  <strong>Lightweight native Windows music player for local libraries.</strong><br>
  Songbird / classic iTunes / Windows Media Player layout with a source sidebar, virtual track table, sectioned playlist queue and centered transport bar.
</p>
<p align="center">
  <a href="https://github.com/LightSuite/LightMusic/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightMusic?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility-and-limitations"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Framework-Win32-24292F?style=for-the-badge&logo=windows&logoColor=white" alt="Win32"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Audio-WASAPI%20%2F%20Media%20Foundation-7C3AED?style=for-the-badge" alt="WASAPI and Media Foundation audio"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Formats-11%20%28MP3%20to%20AIFF%29-0891B2?style=for-the-badge" alt="11 audio formats"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightMusic?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <a href="#demo">Demo</a> -
  <a href="#features">Features</a> -
  <a href="#download">Download</a> -
  <a href="#usage">Usage</a> -
  <a href="#compatibility-and-limitations">Compatibility</a> -
  <a href="#screenshots">Screenshots</a> -
  <a href="#building">Building</a>
</p>

Portable single executable, no installer, no service, no admin rights. Native C++17 / Win32 with DirectWrite/GDI+ custom drawing, WASAPI shared-mode playback and statically linked decoders.

## Demo

<p align="center">
  <img src="docs/screenshots/demo.gif" alt="LightMusic demo: adding folders to the playlist and switching Full to Minimal" width="640">
</p>

## Features

### Library, scanning and formats
- **Library-first layout**: toolbar with instant search, left source sidebar (`All Tracks`, smart views, `Playlists`, `Music Folders`), main virtualized track table, right `PLAYLIST` queue sidebar and bottom transport bar.
- **Fast scanning**: background recursive scanner, compact metadata cache in `%APPDATA%\LightMusic\library.cache`, cached startup and incremental rescans.
- **11 audio formats**: MP3, WAV, FLAC, AAC (ADTS), M4A/MP4 (AAC), ALAC (M4A), WMA, MP2, Ogg Vorbis (bundled stb_vorbis), Opus (bundled libogg/libopus/opusfile) and AIFF/AIFF-C.
- **Selection and columns**: Explorer-style multi-selection (Ctrl/Shift click and rubber-band drag), sortable columns and header right-click show/hide columns persisted in `config.ini`.
- **Smart views**: collapsible `ARTISTS`, `ALBUMS` and `GENRES` sections in the sidebar with canonical grouping (case/diacritics/multi-artist credits, folder fallback when tags are missing).
- **Saved playlists**: persistent `.m3u8` playlists under `%APPDATA%\LightMusic\playlists`, create/rename/delete, add selected tracks, import/export M3U/M3U8.

### Playback and playlist
- **WASAPI shared-mode output**: event-driven, seek, pause/resume, 5-point volume steps with floating percentage indicator, optional logarithmic volume curve, shuffle and repeat Off/All/One.
- **Smooth fades**: short smoothstep fades on start, play/pause, seek and next/previous, plus configurable track-change fade duration.
- **ReplayGain**: track/album gain from tags, on-the-fly loudness analysis, preamp offsets, default gain fallback and album-gain preference.
- **Global media keys**: play/pause, next and previous work system-wide, even when LightMusic is unfocused or hidden in the tray.
- **Playlist sections**: queues from folders/albums automatically show `Artist - Album` (or folder) section headers before each album; dropping folders onto the queue shows one section per album.
- **Consistent right-click menus**: tracks/files, folders (Explorer and `Music Folders` sidebar with Play, Add to Queue, Add to Playlist), playlist rows, saved playlists and smart groups share the same ordering and wording. Folder `Play` replaces the queue with that folder's files and plays, like `Play All` in the center pane.
- **Cover art**: embedded artwork (ID3v2, FLAC, MP4/M4A, Ogg/Opus, WAV/AIFF) with folder sidecar fallback, WIC decode with LRU thumbnail cache; tracks without art show the themed app icon.

### Options and Windows integration
- **Options window**: native Windows title bar, live-applied settings without an Apply button: theme override (`System | Light | Dark`), UI zoom bar 70-130% (default 110), logarithmic volume, track fade, tray icon, Start Menu/Desktop shortcuts, per-extension `Open with` associations, ReplayGain.
- **Full / Minimal switch**: `Full | Minimal` toolbar toggle (also `Ctrl+M` and tray menu). Minimal is a playlist-only window with full-width queue columns, a `Music Folders` button that unfolds the folder sidebar, and the same transport bar.
- **Explorer view**: optional `Library | Explorer` toggle for path-first browsing with breadcrumbs, folder-first rows, folder playback and recursive search.
- **Optional LightAPO integration**: read-only status chip when LightAPO is installed; clicking opens LightAPO. Audio passes through LightAPO's APO automatically.
- **Portable and per-user**: follows Windows light/dark theme and accent, per-monitor DPI aware, single instance with file forwarding, tray icon/menu, drag-and-drop, `--minimized` startup, `%APPDATA%\LightMusic` config/cache.

### Performance
- Off-screen DIB surface and DirectWrite render target reused per thread.
- Partial dirty-rect painting: the 10 Hz transport update only repaints the transport strip.
- Shared immutable library snapshot; the queue references snapshot indices instead of copying Track objects.
- Throttled session/settings writes and below-normal-priority scan thread.
- Measured with a 2,775-track library while playing: ~1% of one core average, ~18 MB private RAM, no periodic disk writes during steady playback.

## Download

Get the latest `LightMusic-v*-win64.zip` from [Releases](https://github.com/LightSuite/LightMusic/releases/latest), unzip and run `LightMusic.exe`. No installer or admin rights are required.

- The zip contains the portable executable plus `README.md`, `LICENSE`, `docs\screenshots`, `scripts`, `resources`, `src` and `third_party` (sources to rebuild).
- Data is stored per user in `%APPDATA%\LightMusic`.

## Usage

Run `LightMusic.exe` (`--minimized` starts hidden in the tray):

- **Add Folder** adds a library root; **Rescan** refreshes metadata and cache.
- Double-click or press Enter on a track to play it; use Ctrl/Shift click or drag a selection box for multiple tracks.
- Right-click menus are consistent across the app:
  - Tracks/files: `Play`, `Play Next`, `Add to Queue`, `Add to Playlist`, `Copy Path`, `Reveal in Explorer` (plus `Remove from Playlist` in saved playlists).
  - Folders (Explorer or `Music Folders` sidebar): `Play`, `Add to Queue`, `Add to Playlist`, `Reveal in Explorer`, plus `Rescan` / `Remove Folder` for roots.
  - Playlist rows: `Play`, `Remove from Playlist`, `Add to Playlist`, `Copy Path`, `Reveal in Explorer`.
  - Saved playlists: `Play`, `Add to Queue`, `Rename...`, `Export M3U8...`, `Reveal in Explorer`, `Delete`.
- Drag the splitters to resize the sidebars (both sides cap at the same maximum width). Drag folders onto the queue to append them; each album gets its own section header.
- Use `Library | Explorer` to switch between tag-based library and folder browsing.
- In Minimal mode use the `Music Folders` button to unfold the folder tree.
- Tray: closing hides to tray (`close_to_tray=1`); tray menu has Play/Pause, Next, Previous, Open, Minimal mode and Quit.
- Hotkeys: Space play/pause, Enter play selection, Left/Right seek 5 s, Ctrl+F search, Ctrl+O add folder, Ctrl+M toggle Minimal, Ctrl+Shift+Q toggle queue sidebar, Ctrl+Q quit, Esc clear search. Global media keys play/pause/next/previous work in the background.

## Compatibility and limitations

| Area | Support | Notes |
| --- | --- | --- |
| Operating system | Windows 10 22H2 and Windows 11, x64 | MinGW-w64 UCRT build |
| Formats | 11 formats | MP3, WAV, FLAC, AAC, M4A/MP4, ALAC, WMA, MP2, Ogg Vorbis, Opus, AIFF/AIFF-C |
| Audio path | WASAPI shared-mode only | Exclusive-mode/ASIO streams bypass LightAPO |
| Permissions | None | Portable exe; shortcuts and `Open with` registration are per-user (`HKCU`) |
| LightAPO | Optional | Read-only status chip; never writes LightAPO files |
| Cover art | Embedded + sidecar in track folder | `cover.*`, `folder.*`, `front.*`, `album.*`, `albumart.*`, `thumb.jpg`; no parent-folder multi-disc search |
| Not supported yet | WavPack, APE | Remaining stretch formats |

Native Windows 11 maximize/restore animation is kept enabled; its transient cross-fade is DWM behavior shared by other desktop apps.

## Screenshots

<p align="center">
  <img src="docs/screenshots/main-window.png" alt="LightMusic main window with album sections in the playlist" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/minimal.png" alt="LightMusic Minimal mode with the Music Folders sidebar" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/options.png" alt="LightMusic Options window over the main window" width="900">
</p>

## Building

Requires MinGW-w64 (g++ C++17, gcc, windres) on PATH and `ffmpeg` only if you want to generate test audio fixtures. The version lives in `src\app_version.h`.

```powershell
.\scripts\build.bat
.\build\LightMusic-tests.exe
.\scripts\release-local.ps1 -BackupDir <dir>
```

- `build.bat` uses the incremental builder (`scripts\build-incremental.ps1`), builds `build\LightMusic.exe` and `build\LightMusic-tests.exe` and runs the tests (`TEST_OK <n> checks`, `BUILD_OK`). Stop any running `LightMusic.exe` first; the script reports a clear error if the app is open.
- `release-local.ps1` builds, runs tests and packages `dist\LightMusic-v<version>-win64.zip` + `.sha256` (optional full backup copy with `-BackupDir`).
- CI tests every push; pushing a `v*` tag runs the `Release` workflow: build, tests, packaging, build provenance attestation and GitHub release.

## License

MIT. See [LICENSE](LICENSE).

## Author

Daniel Khadour
