# LightMusic — Repo Agent Rules

Extends global (`~/.config/opencode/AGENTS.md`) and workspace (`windows_tools/AGENTS.md`).
Read `docs/agents/memory.md` first and update it at task close.

## Purpose and architecture

- Native portable Win32 C++17 music player: WASAPI output, static decoders, no admin;
  MinGW-w64 build. Current scope for liked/groups is Part B only (fixed anchor before Duration);
  Part A (groups/VA) is out of scope unless explicitly requested.
- `src/core/`: pure logic (`track`, `tags`, `scan`, `library`, `cache`, `playlist`,
  `explorer`, `smart_views`, `m3u`, `cue`, `artwork`, `format`, `settings`, `youtube`,
  `radio_search`, `radio_catalog`, `sections`, `tab_memory`, `text_fold`, `utf8`, `json`).
- `src/platform/`: atomic `storage`, `playlist_store`, `session_store`, `artwork_cache`,
  decoders (`decoder.cpp` factory: MF/stb_vorbis/Opus/AIFF/FFmpeg only for googlevideo),
  `player`, `lightapo_bridge` (read-only), `lightlink`, `youtube_*` (yt-dlp), `radio_browser`,
  `assoc_hash`, `shell_integration`, `action_log`.
- `src/ui/`: `main_window.cpp`, `track_list`, `source_sidebar`, `playlist_sidebar`,
  `tray_panel`, `transport`, `options_dialog`, `dialog_component`, `playlist_picker/prompt`,
  `text`, `gfx`, `ui_style.h`, `theme`, `row_paint.h`; layout/relayout is single geometry source;
  Canvas DIB + single `BitBlt`; centralized tokens/fonts; cache keys include all dimensions;
  reset hover/press on capture loss/leave/focus loss.
- `src/setup/`: installer/uninstaller with embedded app (`RCDATA 501`).
- `src/app*`: controller split by domain (`app_transport`, `app_playlists`, `app_radio`,
  `app_youtube`, `app_view`, etc.); tests/harness in `src\tests\`.
- Behavior contract: `docs\behavior.md` (current behavior + contradictions). Pure rules:
  `src\core\sidebar_actions.*`, `playback_rules.*`, `media_bytes.*`, `text_util.h`;
  shared HTTP: `src\platform\http_client.*`; fast check: `scripts\check.ps1 -Fast`.

## Hot paths

| Flow | Entry / symbols | Key files | Harness / tests |
|---|---|---|---|
| Next line + click | `App::transport_state`, `Transport::hit_test`, `MainWindow::activate_transport(UpNext)`, `PlaylistSidebar::reveal_autoplay`, `autoplay_flash_index_` | `src/app.cpp`, `src/app.h`, `src/ui/transport.*`, `src/ui/main_window.cpp`, `src/ui/playlist_sidebar.*` | `src/tests/qa_ux.cpp` (`E.autoplay_*`), `--render-main` |
| Recommendation playback | `App::advance_and_play`, `next_track`, `maybe_start_autoplay_prefetch`, `drain_youtube_imports`, `promote_autoplay_row` | `src/app.cpp`, `src/app.h` | `src/tests/test_core.cpp`, `src/tests/qa_ux.cpp` |
| Queue model / order | `PlayQueue` (`append`, `append_autoplay`, `advance`, `next_index`, `set_current_in_order`, `reorder`, `previous`, `set_shuffle`, `set_repeat`) | `src/core/playlist.h`, `src/core/playlist.cpp` | `src/tests/test_core.cpp`, `src/tests/test_playlists.cpp` |
| Queue sidebar paint/flash | `PlaylistSidebar::paint`, `MainWindow` timer/paint | `src/ui/playlist_sidebar.cpp`, `src/ui/main_window.cpp` | `--render-main`, `--qa-ux` |

## Build, tests, and harness

- Build/tests: `scripts\build.bat` (builds third-party + incremental + `build\LightMusic-tests.exe`;
  `skip-tests` skips tests; prints `BUILD_OK`, tests print `TEST_OK <n> checks`).
  `scripts\check.ps1 -Fast [-Werror] [-ShowWarnings]` is `g++ -fsyntax-only` over all TUs
  (no outputs, short summary).
- Build guard: fails if `build\LightMusic.exe` is running (installed/DEV copies do not block).
  Outputs `build\LightMusic.exe`, `LightMusic-DEV.exe`, `LightMusicSetup.exe`.
- `build\LightMusic-tests.exe` modes (all require `out_dir` as second arg):
  - `--render-main <dir> [all]`, `--render-dialogs <dir> [all]`, `--render-tray <dir> [all]`
    (default 1 variant light-96; `all` = light/dark × 96/144).
  - `--qa-clicks <dir>`, `--qa-ux <dir> [A|B|C|D|E|all]`, `--qa-volume <dir>` (these are
    the only QA-named modes in the workspace; unique to LightMusic). Area filter runs only
    that QA area (`qa_ux_local/radio/youtube/navigation/menu_flows.cpp`); no arg = full.
  - Outputs `RENDER_DONE`, `QA_DONE`/`QA_SUMMARY`; render guard fails loud on missing glyphs,
    zero ink, rejected text, or poor image; never weaken `render_guard`.
- Harness runs windowless with in-memory fake state and writes to gitignored `build\qa\`;
  `--qa-clicks`/`--qa-ux`/`--qa-volume` set DEV mode before I/O. Never touch real
  `%APPDATA%\LightMusic` in QA. Keep `--qa-ux` baseline green (`QA_DONE failures=0`) before
  adding cases; headless handlers must guard only Win32 calls, never fake `HWND`. Read only
  `QA_SUMMARY`/`QA_FAIL` from the log. `ViewMode::Recommended` is YouTube context (tab 2 +
  `youtube_view_active`), not a local view.

## DEV sandbox and safety

- DEV detected by exe `-DEV.`/`--dev` before mutex/AUMID; data under
  `%APPDATA%\LightMusic-DEV` and `%LOCALAPPDATA%\LightMusic-DEV`; fail-closed if those
  folders cannot resolve. DEV identity: AUMID/classes/mutex/titles `(DEV)`.
- DEV walls: volume forced to 1 (settings capped ≤1), no LightLink, no global hotkeys, no
  association/progID/shortcut seeding. New paths must derive from
  `app_data_dir()`/`local_app_data_dir()`; never hardcode paths.
- Never write LightAPO files (read-only bridge). LightLink/yt-dlp degrade silently and must
  never block the UI thread. Egress proxy is loopback-only.
- Never kill/replace the installed copy while iterating; when QA passes, delivery follows
  the global rule (stop app, install/rebuild local release, relaunch installed copy). Use
  only `build\LightMusic-DEV.exe` for live tests when authorized. Never use real setup
  (`--unattended`) in QA without permission.

## Invariants

- Recent-search sidebar rows paint the playing/origin marker only for the exact
  `(last_source, last_index)` active row (never all rows of a source) and clear when
  playback/queue origin changes.
- Audio: never block UI on scan/decode/playback; call `apply_audio_settings()` before
  `play_file_async()`; zero WASAPI buffer before `Start()`; ReplayGain resolves `youtube:` to
  cached file; radio uses `rg_default_db`; every playback trigger passes through
  `App::play_visible_rows`.
- Persistence: `AppSettings` (`core\settings.*`) is the only persisted state; atomic temp +
  `MoveFileExW(REPLACE_EXISTING|WRITE_THROUGH)`; no user paths hardcoded (known folders/
  `%APPDATA%`/`%ProgramData%` only); column masks never zero; `theme_mode` 0/1/2 = System/Light/
  Dark; `cue_import_mode` 0/1/2.
- Liked/groups: Part B behavior only; `+` adds, `✓` opens picker, no tooltips; do not
  reintroduce old source indicator; pending items are in `docs\pending.md`.
- Version: single source `src\app_version.h`; `scripts\release-local.ps1` syncs
  `src\app.manifest` and `src\setup\setup.manifest` to `<version>.0` and kills `LightMusic`
  processes; local release/install/relaunch is part of the global delivery rule, full
  release/tag/push requires explicit approval; tag must match `v<version>`.
- UI changes: update a render/qa case and report visual verification honestly ("not visually
  verified" if not reviewed); four variants `all` only at pre-release/visual gate.
- `docs\qa-coverage.md` is the coverage inventory; `docs\agents\memory.md` is floating
  memory; `docs\playbook.md` holds dated lessons; `docs\pending.md` holds open gaps.
