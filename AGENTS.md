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
- `src/app.*`: controller; tests/harness in `src\tests\`.

## Build, tests, and harness

- Build/tests: `scripts\build.bat` (builds third-party + incremental + `build\LightMusic-tests.exe`;
  `skip-tests` skips tests; prints `BUILD_OK`, tests print `TEST_OK <n> checks`).
- Build guard: fails if `build\LightMusic.exe` is running (installed/DEV copies do not block).
  Outputs `build\LightMusic.exe`, `LightMusic-DEV.exe`, `LightMusicSetup.exe`.
- `build\LightMusic-tests.exe` modes (all require `out_dir` as second arg):
  - `--render-main <dir> [all]`, `--render-dialogs <dir> [all]`, `--render-tray <dir> [all]`
    (default 1 variant light-96; `all` = light/dark × 96/144).
  - `--qa-clicks <dir>`, `--qa-ux <dir>`, `--qa-volume <dir>` (these are the only QA-named
    modes in the workspace; unique to LightMusic).
  - Outputs `RENDER_DONE`, `QA_DONE`/`QA_SUMMARY`; render guard fails loud on missing glyphs,
    zero ink, rejected text, or poor image; never weaken `render_guard`.
- Harness runs windowless with in-memory fake state and writes to gitignored `build\qa\`;
  `--qa-clicks`/`--qa-ux`/`--qa-volume` set DEV mode before I/O. Never touch real
  `%APPDATA%\LightMusic` in QA.

## DEV sandbox and safety

- DEV detected by exe `-DEV.`/`--dev` before mutex/AUMID; data under
  `%APPDATA%\LightMusic-DEV` and `%LOCALAPPDATA%\LightMusic-DEV`; fail-closed if those
  folders cannot resolve. DEV identity: AUMID/classes/mutex/titles `(DEV)`.
- DEV walls: volume forced to 1 (settings capped ≤1), no LightLink, no global hotkeys, no
  association/progID/shortcut seeding. New paths must derive from
  `app_data_dir()`/`local_app_data_dir()`; never hardcode paths.
- Never write LightAPO files (read-only bridge). LightLink/yt-dlp degrade silently and must
  never block the UI thread. Egress proxy is loopback-only.
- Do not kill/replace the installed copy except explicit release; use only
  `build\LightMusic-DEV.exe` for live tests when authorized. Never use real setup
  (`--unattended`) in QA without permission.

## Invariants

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
  processes (explicit request only); tag must match `v<version>`.
- UI changes: update a render/qa case and report visual verification honestly ("not visually
  verified" if not reviewed); four variants `all` only at pre-release/visual gate.
- `docs\qa-coverage.md` is the coverage inventory; `docs\agents\memory.md` is floating
  memory; legacy `docs\memory.md`/`plan-groups-and-liked.md` are context, not normative.
