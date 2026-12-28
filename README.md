<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightMusic icon">
</p>
<h1 align="center">LightMusic</h1>
<p align="center"><strong>Lightweight native Windows music player for local libraries, YouTube and radio.</strong></p>
<p align="center">
  <a href="https://github.com/LightSuite/LightMusic/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightMusic?style=for-the-badge&logo=github&label=release&color=2ea44f" alt="Latest release"></a>
  <a href="#compatibility"><img src="https://img.shields.io/badge/Windows-10%2022H2%20%7C%2011%20x64-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
  <a href="#building"><img src="https://img.shields.io/badge/C%2B%2B-17-00599C?style=for-the-badge&logo=c%2B%2B&logoColor=white" alt="C++17"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightMusic?style=for-the-badge&color=blue" alt="MIT License"></a>
</p>
<p align="center">
  <img src="docs/screenshots/demo.gif" alt="LightMusic library, radio, YouTube and player workspace" width="640">
</p>

## What it is

A portable native C++17/Win32 player: your local library, YouTube songs/playlists and internet radio in one fast window. WASAPI playback, statically linked decoders, no admin rights to run.

## Why

A daily driver should play your files and your playlists without an Electron/WebView shell between you and the music — and stay near idle while doing it.

## Inspiration

Spotify and AIMP, rebuilt native: the library/queue ergonomics of the former, the local-file lightness of the latter.

## Screenshots

<p align="center">
  <img src="docs/screenshots/main-window.png" alt="LightMusic main window" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/minimal.png" alt="LightMusic Player workspace" width="900">
  <img src="docs/screenshots/quick-panel.png" alt="LightMusic tray quick panel" width="300">
</p>
<p align="center">
  <img src="docs/screenshots/collage.png" alt="LightMusic library, player workspace and tray quick panel" width="950">
</p>

## Features

- **Formats (11):** MP3, WAV, FLAC, AAC, M4A/MP4, ALAC, WMA, MP2, Ogg Vorbis, Opus, AIFF/AIFF-C.
- **Library:** instant search, `Local | Radio | YouTube` sources, virtualized two-line track rows, async cover art, resizable/selectable columns, Explorer folder mode.
- **Player workspace:** focused listening view — big cover left, full-height queue right (`Ctrl+M` or the caption switch).
- **YouTube:** songs (default) and playlist search, preview without saving, `+`/`✓` row actions into Liked Songs and your own playlists, local caching with next-track prefetch (`yt-dlp` auto-downloaded once).
- **Radio:** open Radio Browser directory search (no API key), built-in stations, Liked Radios.
- **Playback:** shuffle/repeat, fades, 5-step volume, global media keys, ReplayGain (tag, on-the-fly analysis, preamps), saved `.m3u8` playlists, drag-and-drop.
- **Tray quick panel:** now playing, transport, volume, Log volume/ReplayGain toggles, Open LightMusic.

## Download

Get `LightMusic-v*-win64-setup.exe` (recommended, all-users install) or the portable `LightMusic-v*-win64.zip` from [Releases](https://github.com/LightSuite/LightMusic/releases/latest). Data lives in `%APPDATA%\LightMusic`; uninstall removes files/shortcuts/Open-with, with an option to also remove settings and cache.

## Usage

**Add Folder** builds the library; double-click/Enter plays, Ctrl/Shift-click or drag selects. Media keys and (in the main window) `Space`, `←/→` seek 5 s, `Ctrl+F` search, `Ctrl+O` add folder, `Ctrl+M` Player, `Ctrl+Shift+L` like/unlike the current track, `Ctrl+Q` quit. Close hides to the tray; single-click opens the quick panel.

## Compatibility

Windows 10 22H2 / Windows 11 x64. Windows N/KN editions need the Media Feature Pack for MP3/AAC/WMA/FLAC/ALAC/MP2 and radio playback; WAV, Ogg, Opus and AIFF work without it, and the app launches either way.

## Building

Requires MinGW-w64 `g++`/`gcc`/`windres` in `PATH`.

```powershell
.\scripts\build.bat            # full: app + setup + tests (TEST_OK, BUILD_OK)
.\scripts\build.bat skip-tests # iteration: compile only, fast
.\scripts\release-local.ps1 -BackupDir <dir>
```

## Author

Daniel Khadour — MIT, see [LICENSE](LICENSE).
