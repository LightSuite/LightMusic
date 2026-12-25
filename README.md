<p align="center">
  <img src="docs/screenshots/icon.png" width="96" height="96" alt="LightMusic icon">
</p>
<h1 align="center">LightMusic</h1>
<p align="center">
  <strong>Lightweight native Windows music player for local libraries.</strong><br>
  Source sidebar, virtual track table, sectioned playlist queue and centered transport bar. Portable single exe, no admin rights to run; optional all-users custom setup.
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

Native C++17 / Win32 portable player with WASAPI shared-mode playback, statically linked decoders and a custom light/dark UI following the Windows accent. Runs straight from the portable exe with no admin rights; the optional all-users custom setup installs it under `Program Files` via UAC.

## Features

- **Library**: instant search, source sidebar with `Local | Radio | YouTube` tabs (`All Tracks`, smart views, `Playlists`, `Music Folders`; radio groups; YouTube search/playlists), virtualized sortable table in Spotify-style two-line rows (rounded album art + bold title with artist/channel underneath, `Album`, `Duration` and the remaining project fields), multi-select and rubber-band selection, resizable/selectable columns. Album art loads asynchronously from embedded tags/sidecar covers; YouTube/radio rows show a themed note placeholder.
- **Formats (11)**: MP3, WAV, FLAC, AAC, M4A/MP4, ALAC, WMA, MP2, Ogg Vorbis, Opus and AIFF/AIFF-C.
- **Playback**: WASAPI shared-mode output, seek, pause/resume, smooth fades on start/play/pause/seek/next/prev plus configurable track fade, 5-point volume steps, optional logarithmic volume, shuffle and repeat Off/All/One.
- **Global media keys**: play/pause, next and previous work system-wide, even unfocused or in the tray.
- **Playlist**: Spotify-style two-line rows (bold title + artist underneath, no album art, green check indicator when the track is in Liked Songs / any saved playlist), album/folder section headers (`Artist - Album`) appear automatically when folders or albums are added; right-click menus are consistent across folders, tracks, playlist rows, saved playlists and smart groups. Folder `Play` replaces the queue with that folder and plays.
- **ReplayGain**: tag gain (track/album), on-the-fly analysis, preamps, default fallback.
- **Options**: custom caption and live-applied settings: theme (`System | Light | Dark`), zoom bar 90-110% in 5% steps (default 100), tray icon, Start/Desktop shortcuts, `Open with` associations, audio and ReplayGain settings.
- **YouTube search, songs and playlists**: while viewing YouTube, the toolbar search box searches **songs** by default; the `Songs | Playlists` switch right of the search box flips the same query to playlist search. Song results (`# Title Channel Duration`) double-click straight into playback, or right-click to `Play Next`, `Add to Queue`, `Add to Liked Songs`, `Add to YouTube Playlist` (existing playlist or `New Playlist...`) or `Copy Link`. Playlist results (`# Playlist Channel Link`) double-click to **preview** without saving (`Save Playlist` appears in the right queue sidebar header); the row `+` on playlist search results saves the playlist in background without leaving the search results, and the check opens the saved playlist. Saved playlists show `Rename...` / `Remove` in the sidebar right-click menu, and tracks offer `Add to Liked Songs`, `Add to YouTube Playlist` / `Remove from Playlist`. The `+` button next to `YOUTUBE` offers `New Playlist...` and `Add Playlist by URL...`; playlist links can still be pasted directly. Hover a track row to reveal a neutral `+` at the right: clicking it adds the track to the source's default **Liked Songs** and turns it into a green `✓`. Clicking the green `✓` opens an `Add to playlist` popover with search, `New playlist`, Liked Songs and all saved playlists; toggle several playlists at once and press `Done` to add/remove the track from any combination (local tracks, YouTube tracks and radio stations each keep their own saved list; liked radio stations live in `Liked Radios`). Row states mirror Spotify: playing rows use the accent color and animated equalizer bars, selected rows a stronger gray fill, and hover a subtle gray fill. Playlists keep their order, columns are resizable/selectable and persisted per view, and tracks play in the queue with seek/fade/media keys, cached locally after the first play (next track prefetches). If a track fails to load, playback skips to the next queue track and stops at the end. Uses `yt-dlp`, auto-downloaded once if not already next to the exe or on PATH; cached audio lives in `%LOCALAPPDATA%\LightMusic\youtube\cache`.
- **Internet radio directory search**: while a Radio view is active, the toolbar search box becomes a **station search** backed by the open-source Radio Browser directory (`all.api.radio-browser.info`, fallback `de1.api.radio-browser.info`; no API key). `Search stations...` in the `Radio` sidebar tab opens it even with no custom radios; columns adapt to `# / Station / Tags / Country / Format` (default `# / Station / Format`, resizable and selectable). Double-click plays a station right there without saving (the station becomes the right playlist's current row); the row `+` button and right-click menu add a station to `Liked Radios` (there is no pane-header add button), and `Liked Radios` rows show `Rename...` / `Delete` pane-header actions when selected, while `LightMusic Radios` lists the built-in stations.
- **Player workspace**: the standard Full layout is always available; click the `Player`/`Library` switch in the caption bar, left of minimize (or Ctrl+M), to switch to a focused listening view. It shows a large rounded cover, current title/artist/album/metadata and a clickable Liked chip on the left, plus the full-height Spotify-style queue on the right; narrow windows stack a compact now-playing strip above the queue. The queue uses the same trailing liked UX as the library rows: hover shows a neutral `+`, liked rows show the accent check, clicking `+` adds to Liked Songs, clicking the check opens the playlist picker, and the context menu toggles Add/Remove from Liked Songs. Clicking the Player Liked chip opens its playlist picker above-right of the chip. In Player mode the queue toggle is hidden and the caption switch reads `Library` to return to Full; the layout is remembered (`player_mode`). Explorer view (`Library | Explorer`) is optional and appears only in local library views (hidden in Radio/YouTube sources); inside folders, tracks use the same Spotify-style two-line rows and columns as the Library, and folders use a matching rounded accent tile with name, subtitle and chevron.
- **Now-playing markers**: the currently playing row shows animated 3-bar equalizer bars in the library table and in the playlist queue (solid play icon while paused), and the sidebar tints the playing source's icon (YouTube playlist, radio group or local folder) in the live system accent color.
- **Extras**: embedded + sidecar cover art, themed app/taskbar/tray icon, saved `.m3u8` playlists, drag-and-drop, single instance with file forwarding, LightAPO status chip when installed.
- **Fast**: shared immutable library snapshot, queue references instead of Track copies, dirty-rect painting, reused DirectWrite/GDI surface. Measured while playing 2,775 tracks: ~1% of one core, ~18 MB private RAM, no steady disk writes.

## Download

Get `LightMusic-v*-win64-setup.exe` (recommended) or the portable `LightMusic-v*-win64.zip` from [Releases](https://github.com/LightSuite/LightMusic/releases/latest). The custom Win32 setup installs LightMusic for all users to `C:\Program Files\LightMusic` (Windows asks for administrator rights via UAC; the elevated relaunch installs immediately and shows the result), creates optional Desktop and Start Menu shortcuts, launches the app normally when you click Finish on the Done screen (only if Launch LightMusic after installing is checked; closing Done with X skips it; silent `--unattended` installs never launch the app), and registers an uninstaller in Apps & Features. `Uninstall.exe` (or `LightMusicSetup.exe --uninstall`) removes the installed files, shortcuts, Open-with registration and the uninstall entry, with an option to also remove `%APPDATA%\LightMusic` settings/playlists and the `%LOCALAPPDATA%\LightMusic` cache. The zip is fully portable: unzip and run `LightMusic.exe`. Data lives in `%APPDATA%\LightMusic`.

Windows 10/11 N and KN editions need the Media Feature Pack for MP3, AAC, WMA, FLAC, ALAC, MP2 and radio playback. WAV, Ogg, Opus and AIFF work without it, and LightMusic launches either way.

## Usage

- **Add Folder** adds a library root; **Rescan** refreshes metadata.
- Double-click or Enter plays; Ctrl/Shift click or drag selects multiple tracks; right-click (anywhere on the row or its album art) for Play, Play Next, Add to Queue, Add to Liked Songs (or Remove from Liked Songs when already liked), Add to Playlist (or Add to YouTube Playlist submenu), Remove from Playlist, Go to Artist, Go to Album, Open Folder, Copy Link/Path and Reveal in Explorer. `Play` replaces the right playlist (queue), `Play Next` / `Add to Queue` add to it, `Clear` empties it.
- Right-click folders in Explorer or `Music Folders` for Play, Add to Queue, Add to Playlist, Rescan/Remove Folder (roots). Explorer track rows match the Library list (cover art, two-line title/artist, row states, like button, equalizer).
- Drag splitters to resize sidebars (same maximum width on both sides). Every table has resizable columns (drag header borders) and a column visibility menu (right-click header); visibility and widths are saved per view (`visible_columns`, `youtube_*_columns`, `radio_visible_columns`, column widths).
- Sidebar tabs: `Local | Radio | YouTube`. Local shows library, smart views, saved playlists (including default `Liked Songs`) and `Music Folders`; Radio shows `Search stations...`, `LightMusic Radios` and `Liked Radios`; YouTube shows `Search YouTube...`, default `Liked Songs` and saved playlists. Local and YouTube playlist rows use a neutral playlist glyph and can be reordered by dragging them (order is remembered). Ctrl+click or Shift+click selects multiple local/YouTube playlist rows (`Liked Songs` stays protected), and `Delete` or the sidebar context menu (`Delete N Playlists` / `Remove N Playlists`) removes the selected playlists after one confirmation. Clicking a tab also switches the main view to that source; `Library | Explorer` appears only in local views.
- Search box follows the active source: local views filter instantly; YouTube views search songs (default) or playlists via the `Songs | Playlists` switch right of the search box (Enter); Radio views search stations (Enter). A `Searching...` indicator appears in the pane header and transport while a directory search runs.
- YouTube: use `+` next to `YOUTUBE` for `New Playlist...` or `Add Playlist by URL...`; click `Search YouTube...`, type a query and press Enter. Click the row `+` button or right-click a song to add it to `Liked Songs`, an existing saved playlist or create a new one; saved playlists show `Rename...` / `Remove` in the sidebar right-click menu, and their tracks can be added to another playlist or removed. Double-click a playlist search result to preview it without saving (`Save Playlist` appears in the right queue sidebar header); right-click offers Play / Refresh / Rename / Remove. First playback of a track downloads its audio to the local cache (next track prefetches); ReplayGain on-the-fly analysis also applies to cached YouTube tracks.
- Radio: click `Search stations...`, type a query and press Enter. Double-click a station to play it right away without saving (the station replaces the right playlist with its own live row); every radio row has the `+` button to add it to `Liked Radios` (also available from the right-click menu). Saved `Liked Radios` entries show `Rename...` / `Delete` when selected; radio streams use the ReplayGain default value. Stopping radio or pressing Next/Prev clears the live queue row.
- Media player bar: the bottom-left now-playing block (cover/title/artist) shows a green check when the current track is in Liked Songs; right-click it for Add to Playlist (submenu), Add to Liked Songs (or Remove from Liked Songs), Add to Queue, Go to Artist / Go to Album / Open Folder (local), Copy Link/Path/Stream URL and Reveal in Explorer.
- Tray: close hides to tray. Single left-click opens the compact quick panel (now playing, prev / play-pause / next, volume slider, `Clear queue` with inline `Are you sure? [Yes] [No]` confirmation, `Open LightMusic` and `Rescan library`), double-click opens the main window, and right-click opens the tray menu with checkable `Show quick panel` (`tray_quick_panel`, default on) and `Quit`. With `Show quick panel` off, left-click does nothing; advanced options stay in the main window.
- Hotkeys: Space play/pause, Enter play selection, Left/Right seek 5 s, Ctrl+F search, Ctrl+O add folder, Ctrl+M Player workspace, Ctrl+Shift+Q queue sidebar, Ctrl+Q quit, Esc clear search. Media keys work globally.

## Screenshots

<p align="center">
  <img src="docs/screenshots/main-window.png" alt="LightMusic main window with album sections in the playlist" width="900">
</p>
<p align="center">
  <img src="docs/screenshots/minimal.png" alt="LightMusic Player workspace with album sections in the queue" width="900">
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

`build.bat` uses the incremental builder, produces `build\LightMusic.exe`, `build\LightMusicSetup.exe` (the custom installer/uninstaller, embedding the app as RCDATA 501) and runs tests (`TEST_OK <n> checks`, `BUILD_OK`). Stop any running `LightMusic.exe` first. `release-local.ps1` builds, tests and packages `dist\LightMusic-v<version>-win64.zip`, `dist\LightMusic-v<version>-win64-setup.exe` and their `.sha256` files (no Inno Setup required). Pushing a `v*` tag runs the `Release` workflow (build, tests, package, GitHub release).

## License

MIT. See [LICENSE](LICENSE).

## Author

Daniel Khadour
