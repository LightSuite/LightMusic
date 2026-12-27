# LightMusic - Agent Guide

Tiny native C++17/Win32 local music player (Light suite): source sidebar,
virtual library table, transport bar, compact search toolbar. Portable
single exe, no admin required by the app; optional all-users setup
(`build\LightMusicSetup.exe`, UAC on install); optional read-only
integration with LightAPO and LightLink when present.

Self-contained repo. Precedence: explicit user request > safety > this
file > active repo skill > workspace/global > memory (never normative);
on conflict fix the lower copy in the same task.

- **Safe by default (phase 1):** investigation, tests, subagents, audits
  and docs-only work never launch/close/kill/elevate/install/schedule
  apps, send synthetic input, trigger UAC, or touch the user's live
  session. Pure tests, static review, sandbox runs and attach-only
  measurement only; report what was not verified live. Canonical text:
  `windows_tools\AGENTS.md` Safe testing + elevated QA.
- **Delivery (phase 2):** parent session only, code changes only, user
  present or explicit in-session request (which IS the authorization:
  execute directly, do not re-ask). Subagents never deliver. A phase-2
  edit ends with the copy the user actually launches updated per this
  repo's delivery recipe (`skills\lightmusic-release\SKILL.md` Steps.6),
  relaunched and left open, verified by process/window title
  `LightMusic v<version>` and hash vs `build\LightMusic.exe`; never a
  stale copy behind a fresh build. Docs-only/audit tasks end at phase 1.
- **Context zoom:** method/levels in the global rules (pointer).
  Shared state to enumerate first: text/layout caches, format registry,
  paint pipeline, `layout()` (details: engineering skill).
- **Git/language:** never commit/push/tag/publish unless explicitly
  asked. Conventional Commits, English. Chat Spanish; artifacts English.
- **Verification by phase:** iterating = compile only
  (`scripts\build.bat skip-tests`) + pure test exe when pure logic
  changed. Full gate (complete build, full tests, installer/sandbox,
  visual) at phase-2 delivery/pre-release/release only. Report actual
  output; say plainly what was not run.
- **Shell:** invoke `scripts\build.bat` / `scripts\release-local.ps1`
  directly (no buffering cmdlets/quoted `cmd /c`); long runs detached
  with redirected logs; kill hung trees wholesale
  (`Win32_Process` + `ParentProcessId`) and report.

## Commands

| Command | Purpose |
|---|---|
| `scripts\build.bat` | Build app + tests + setup, run tests (`TEST_OK`, `BUILD_OK`); `skip-tests` = compile only |
| `build\LightMusic.exe` / `--minimized` | Launch / start hidden in tray |
| `build\LightMusic-tests.exe` | Pure logic + decoder smoke tests |
| `build\LightMusicSetup.exe` | Installer UI (elevates on Install); `--uninstall` opens uninstaller |
| `build\LightMusicSetup.exe --unattended [--dir <path>] [--no-system] [--no-shortcuts] [--no-launch]` | Silent install for QA/sandbox |
| `scripts\release-local.ps1 -BackupDir <dir>` | Build, test, package zip + setup + `.sha256` |

Versioning single source: `src\app_version.h` (bump only it; release
script syncs both manifests). Details: release skill.

## Architecture map

- `src\main.cpp` - `wWinMain`, DPI, `--minimized`, single-instance mutex.
- `src\app.*` - controller: settings, scan, cache, queue, tray, LightAPO
  polling, YouTube import/download workers, playback context + origin.
- `src\core\` (pure, tested) - `track`, `tags`, `scan`, `library`,
  `cache`, `playlist`, `explorer`, `smart_views`, `m3u`, `cue` (cache
  always stores physical tracks), `artwork`, `format`, `settings`
  (missing key = default, never zero columns), `youtube`, `radio_search`,
  `radio_catalog`, `tab_memory`.
- `src\platform\` - `storage` (`%APPDATA%\LightMusic`, atomic writes),
  `playlist_store`, `session_store`, `artwork_cache`, decoders
  (`decoder_mf`, `decoder_ffmpeg`, `decoder_vorbis`, `decoder_opus`,
  `decoder_aiff`), `player`, read-only `lightapo_bridge`, optional
  silent `lightlink`, `youtube_*`, `radio_browser`, `assoc_hash`.
- `src\ui\` - `theme`/`ui_style`, `text`/`gfx`, `main_window`,
  `track_list`, `source_sidebar`, `playlist_sidebar`, `transport`,
  `cover_art`, `row_artwork`, `row_paint`, playlist/prompt/picker,
  `themed_menu`, `tray`, `tray_panel`, `app_icon`, `options_dialog`.
- `src\setup\` + `resources\LightMusicSetup.rc` - custom installer/
  uninstaller (asInvoker UI, elevated auto-install/uninstall; app
  launches unelevated only from Done/Finish).
- `src\tests\` - `test_core`, `test_audio`, `test_artwork`, `test_cue`,
  `test_explorer`, `test_playlists`, `test_radio_search`,
  `test_smart_views`, `test_youtube`, `test_assoc_hash`.
- Formats (from `src\core\scan.cpp`): mp3, wav, flac, aac, m4a/mp4/m4b,
  wma, mp2, ogg/oga, opus, aif/aiff. No WavPack/APE/AC-3.

## Skills and docs (one home per rule)

- `skills\lightmusic-ui\SKILL.md` - UX contract + visual gate (§12);
  no reviewed capture = report "not visually verified".
- `skills\lightmusic-engineering\SKILL.md` - code invariants.
- `skills\lightmusic-ux-regression\SKILL.md` - cases only, citing UI.
- `skills\lightmusic-release\SKILL.md` - release workflow + delivery
  recipe (Steps.6); only on explicit release request.
- `docs\pending.md` - pending items (single "playing from" indicator,
  `plan-groups-and-liked.md` Part A). `docs\memory.md` - non-normative
  handoff log; executed plans/pruned entries in `docs\history\`.

## Hard safety rules

- No hardcoded user paths/drive letters; shell known folders and
  `%APPDATA%`/`%ProgramData%` only.
- App never requires admin; only the optional setup elevates (installs
  to `%ProgramFiles%\LightMusic`, HKLM uninstall key).
- Never write LightAPO files from LightMusic; integration is read-only
  and optional (absent = no chip, no errors, no slowdown).
- LightLink optional: init/publish/poll failures stay silent and never
  block the UI thread.
