<div align="center">
  <img src="docs/screenshots/icon.png" alt="LightMusic icon" width="96">
  <h1>LightMusic</h1>
  <p><strong>All your music in one fast window.</strong></p>
  <p>LightMusic plays your local library, YouTube songs and playlists, and internet radio from a single portable window. It is a native Windows player with WASAPI output and statically linked decoders — no Electron or WebView shell between you and the music, and no admin rights to run.</p>
  <p>
    <a href="https://github.com/LightSuite/LightMusic/releases/latest"><img src="https://img.shields.io/github/v/release/LightSuite/LightMusic?style=flat&label=release&color=08C" alt="Latest release"></a>
    <a href="#notes"><img src="https://img.shields.io/badge/Windows%2010%2022H2%20%7C%2011%20x64-4493F8?style=flat-square&logo=windows&logoColor=white" alt="Windows 10 22H2 and Windows 11 x64"></a>
    <a href="LICENSE"><img src="https://img.shields.io/github/license/LightSuite/LightMusic?style=flat&color=08C" alt="MIT License"></a>
  </p>
  <p>
    <a href="https://github.com/LightSuite/LightMusic/releases/latest">Download</a> ·
    <a href="#features">Features</a> ·
    <a href="#screenshots">Screenshots</a> ·
    <a href="#installation">Installation</a> ·
    <a href="#usage">Usage</a> ·
    <a href="#building-from-source">Build from source</a> ·
    <a href="#notes">Notes</a>
  </p>
</div>

<p align="center">
  <img src="docs/screenshots/demo.gif" alt="LightMusic library, radio, YouTube and player workspace" width="100%">
</p>

## Why LightMusic

Most desktop players today are either a web app wrapped in a browser window or a loose pile of tools for local files, online sources, playlists and loudness. LightMusic puts local folders, Radio Browser and YouTube in one native window, with a real playlist sidebar, ReplayGain and a focused Player view — without an account, a browser engine or admin rights.

| | LightMusic | Typical web-based player |
|---|---|---|
| Runs a web browser inside | No — native Win32/C++17 app | Usually yes |
| Account needed | No | Often yes |
| Local playback offline | Yes | Depends on the app |
| Admin rights to run | No | Usually no |
| Update checks | Only when you ask | Often automatic |
| Formats | 11, with statically linked decoders | Varies |

## Table of contents

- [Why LightMusic](#why-lightmusic)
- [Features](#features)
- [Screenshots](#screenshots)
- [Installation](#installation)
- [Usage](#usage)
- [Building from source](#building-from-source)
- [Notes](#notes)
- [Contributing](#contributing)
- [License](#license)
- [Acknowledgements](#acknowledgements)

## Features

**Library**

- **Local folders:** point LightMusic at your music folders with **Add Folder** (`Ctrl+O`) and it builds a searchable library. `Local`, `Radio` and `YouTube` live side by side, and track rows, cover art and columns stay responsive at any library size.
- **Views and search:** explorer folder mode, plus artist, album and genre views with instant search (`Ctrl+F`) in the current source.
- **11 formats:** MP3, WAV, FLAC, AAC, M4A/MP4, ALAC, WMA, MP2, Ogg Vorbis, Opus, and AIFF/AIFF-C.
- **Playlists that stay yours:** Liked Songs and your own playlists are one click away from any row. Saved `.m3u8` playlists and drag-and-drop keep your existing collection in play, and a searchable picker makes sorting tracks quick.
- **Player workspace:** press `Ctrl+M` or flip the caption switch to leave the list behind — big cover on the left, full queue on the right, transport and seek bar below.

**Online sources**

- **YouTube in the player:** search songs or playlists right in the app and preview tracks before saving them. The `+` and `✓` row actions add tracks to Liked Songs and your own playlists. Playback is cached locally with next-track prefetch, and `yt-dlp` is downloaded once automatically.
- **Radio:** search the Radio Browser directory (no API key needed), with built-in stations and Liked Radios.

**Playback**

- **ReplayGain:** match loudness between tracks using tags or on-the-fly analysis, with separate preamps and album gain when available.
- **Comfort controls:** log volume, fades between tracks, shuffle, repeat, and a five-step volume curve for long sessions.
- **Global media keys:** play, pause, skip and volume work while another app has focus.

**Desktop**

- **Tray quick panel:** closing the window hides LightMusic to the tray; a single click on the tray icon opens a compact panel with now playing, transport, volume, Log volume and ReplayGain toggles, and Open LightMusic.
- **Keyboard-first:** `Space` plays, `←`/`→` seeks 5 seconds, `Ctrl+F` searches, `Ctrl+O` adds a folder, `Ctrl+M` toggles Player, `Ctrl+Shift+L` likes the current track, and `Ctrl+Q` quits.
- **Portable profile:** export or import settings, playlists, radio, YouTube, history and stats as one file; caches, artwork and logs stay out.
- **Quiet by design:** no account needed, local playback works offline, and updates are checked only when you ask.

## Screenshots

<p align="center">
  <img src="docs/screenshots/main-window.png" alt="LightMusic library with queue sidebar and transport controls" width="49%">
  <img src="docs/screenshots/minimal.png" alt="LightMusic Player workspace with cover and queue" width="49%">
</p>

## Installation

Download the latest release from [GitHub Releases](https://github.com/LightSuite/LightMusic/releases/latest):

<details>
<summary><strong>Setup (recommended)</strong> — <code>LightMusic-v&lt;version&gt;-win64-setup.exe</code></summary>

All-users install; Windows asks for elevation once. Uninstall removes files, shortcuts and Open-with entries, with an option to also remove settings and cache.

</details>

<details>
<summary><strong>Portable</strong> — <code>LightMusic-v&lt;version&gt;-win64.zip</code></summary>

Unzip anywhere and run `LightMusic.exe`. No install needed.

</details>

Your data lives in `%APPDATA%\LightMusic`. Local playback works offline, no account is required, and the app checks for updates only when you ask.

## Usage

| To… | Do this |
|---|---|
| Build your library | Click **Add Folder** or press `Ctrl+O`. |
| Play a track | Double-click it or press `Enter`; use `Ctrl`/`Shift`-click or drag to select several. |
| Play / pause | Press `Space` or use the transport bar; media keys work globally. |
| Seek 5 seconds | Press `←` or `→`. |
| Search the current source | Press `Ctrl+F`. |
| Switch to the Player workspace | Press `Ctrl+M` or flip the caption switch. |
| Like the current track | Press `Ctrl+Shift+L`. |
| Add a track to a playlist | Use the `+` and `✓` row actions and pick a playlist. |
| Open the tray quick panel | Single-click the tray icon; closing the window hides LightMusic to the tray. |
| Quit | Press `Ctrl+Q`. |

## Building from source

Requires MinGW-w64 `g++`, `gcc` and `windres` on `PATH`.

```powershell
.\scripts\build.bat             # full: app + setup + tests (TEST_OK, BUILD_OK)
.\scripts\build.bat skip-tests  # iteration: compile only, fast
.\scripts\release-local.ps1 -BackupDir <dir>
```

To build, install, verify and launch the current production version locally:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\release-local-run.ps1
```

This closes the running app, runs the local release build and tests, packages the artifacts, installs the production build (showing UAC when needed), verifies the installed executable's SHA-256, and leaves the installed app running.


## Notes

- **Compatibility:** Windows 10 22H2 and Windows 11, x64. Windows N/KN editions need the Media Feature Pack for MP3, AAC, WMA, FLAC, ALAC, MP2 and radio playback; WAV, Ogg, Opus and AIFF work without it, and the app launches either way.
- **YouTube:** `yt-dlp` handles streams and is fetched once, then cached.
- **Under the hood:** WASAPI output, statically linked decoders, ReplayGain resolved from tags or live analysis. Pure logic lives in `src/core/`, storage/decoders/player/LightLink/network workers in `src/platform/`, and token-based layout in `src/ui/`.
- **DEV sandbox:** `LightMusic-DEV.exe` or `--dev` uses isolated `%APPDATA%\LightMusic-DEV` data, identity and walls: no LightLink, hotkeys, associations or shortcuts; volume is forced to 1.

## Contributing

Found a bug or have a suggestion? Open an issue on [GitHub Issues](https://github.com/LightSuite/LightMusic/issues).

## License

MIT License — see [LICENSE](LICENSE). Made by Daniel Khadour.

## Acknowledgements

Built by Daniel Khadour. Part of the [LightSuite](https://github.com/LightSuite) family.
