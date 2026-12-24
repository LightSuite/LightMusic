<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightMusic icon">
</p>
<h1 align="center">LightMusic</h1>
<p align="center">
  <strong>Lightweight native Windows music player for local libraries.</strong><br>
  Source sidebar, virtual track table, sectioned playlist queue and centered transport bar. Portable single exe, no admin rights.
</p>
<p align="center">
  <a href="https://github.com/LightSuite/LightMusic/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightMusic?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#building"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Framework-Win32-24292F?style=for-the-badge&logo=windows&logoColor=white" alt="Win32"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Audio-WASAPI%20%2F%20Media%20Foundation-7C3AED?style=for-the-badge" alt="WASAPI and Media Foundation audio"></a>
  <a href="#features"><img src="https://img.shields.io/badge/Formats-11%20%28MP3%20to%20AIFF%29-0891B2?style=for-the-badge" alt="11 audio formats"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightMusic?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <a href="#features">Features</a> -
  <a href="#download">Download</a> -
  <a href="#usage">Usage</a> -
  <a href="#screenshots">Screenshots</a> -
  <a href="#building">Building</a>
</p>

Native C++17 / Win32 portable player with WASAPI shared-mode playback, statically linked decoders and a custom light/dark UI following the Windows accent.

## Features

- **Library**: instant search, source sidebar (`All Tracks`, smart views, `Playlists`, `Music Folders`), virtualized sortable table, multi-select and rubber-band selection, show/hide columns.
- **Formats (11)**: MP3, WAV, FLAC, AAC, M4A/MP4, ALAC, WMA, MP2, Ogg Vorbis, Opus and AIFF/AIFF-C.
- **Playback**: WASAPI shared-mode output, seek, pause/resume, smooth fades on start/play/pause/seek/next/prev plus configurable track fade, 5-point volume steps, optional logarithmic volume, shuffle and repeat Off/All/One.
- **Global media keys**: play/pause, next and previous work system-wide, even unfocused or in the tray.
- **Playlist**: album/folder section headers (`Artist - Album`) appear automatically when folders or albums are added; right-click menus are consistent across folders, tracks, playlist rows, saved playlists and smart groups. Folder `Play` replaces the queue with that folder and plays.
- **ReplayGain**: tag gain (track/album), on-the-fly analysis, preamps, default fallback.
- **Options**: custom caption and live-applied settings: theme (`System | Light | Dark`), zoom bar 70-130% in 5% steps (default 120), tray icon, Start/Desktop shortcuts, `Open with` associations, audio and ReplayGain settings.
- **Full / Minimal**: Minimal is playlist-only with a `Music Folders` button that unfolds the folder sidebar; explorer view (`Library | Explorer`) is optional.
- **Extras**: embedded + sidecar cover art, themed app/taskbar/tray icon, saved `.m3u8` playlists, drag-and-drop, single instance with file forwarding, LightAPO status chip when installed.
- **Fast**: shared immutable library snapshot, queue references instead of Track copies, dirty-rect painting, reused DirectWrite/GDI surface. Measured while playing 2,775 tracks: ~1% of one core, ~18 MB private RAM, no steady disk writes.

## Download

Get `LightMusic-v*-win64-setup.exe` (recommended) or the portable `LightMusic-v*-win64.zip` from [Releases](https://github.com/LightSuite/LightMusic/releases/latest). The setup is per-user (no admin rights): it installs to `%LOCALAPPDATA%\Programs\LightMusic`, creates Start menu and Desktop shortcuts, and can be removed from Apps. The zip is fully portable: unzip and run `LightMusic.exe`. Data lives in `%APPDATA%\LightMusic`.

Windows 10/11 N and KN editions need the Media Feature Pack for MP3, AAC, WMA, FLAC, ALAC, MP2 and radio playback. WAV, Ogg, Opus and AIFF work without it, and LightMusic launches either way.

## Usage

- **Add Folder** adds a library root; **Rescan** refreshes metadata.
- Double-click or Enter plays; Ctrl/Shift click or drag selects multiple tracks; right-click for Play, Play Next, Add to Queue, Add to Playlist, Copy Path, Reveal in Explorer.
- Right-click folders in Explorer or `Music Folders` for Play, Add to Queue, Add to Playlist, Rescan/Remove Folder (roots).
- Drag splitters to resize sidebars (same maximum width on both sides).
- Tray: close hides to tray; tray menu has Play/Pause, Next, Previous, Open, Minimal mode, Quit.
- Hotkeys: Space play/pause, Enter play selection, Left/Right seek 5 s, Ctrl+F search, Ctrl+O add folder, Ctrl+M Minimal, Ctrl+Shift+Q queue sidebar, Ctrl+Q quit, Esc clear search. Media keys work globally.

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

Requires MinGW-w64 (g++ C++17, gcc, windres) on PATH; version lives in `src\app_version.h`.

```powershell
.\scripts\build.bat
.\build\LightMusic-tests.exe
.\scripts\release-local.ps1 -BackupDir <dir>
```

`build.bat` uses the incremental builder and runs tests (`TEST_OK <n> checks`, `BUILD_OK`). Stop any running `LightMusic.exe` first. `release-local.ps1` builds, tests and packages `dist\LightMusic-v<version>-win64.zip` + `.sha256`. Pushing a `v*` tag runs the `Release` workflow (build, tests, package, GitHub release).

## License

MIT. See [LICENSE](LICENSE).

## Author

Daniel Khadour
