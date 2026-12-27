---
name: lightmusic-release
description: Mandatory local and GitHub release workflow for LightMusic (version bump, tests, main push, tag, CI/release verification, installed exe). Use only when the user explicitly asks to commit, push or release.
---

# LightMusic Release - Hard Rules

Only run when the user explicitly asks for commit, push, merge or release.

## Preconditions

- [ ] All code/doc changes built and tested locally: `scripts\build.bat` ends
      with `TEST_OK <n> checks` and `BUILD_OK` (no warning in touched files).
- [ ] Live verification matrix from `skills/lightmusic-ux-regression/SKILL.md`
      and visual gate from `skills/lightmusic-ui/SKILL.md` passed for touched
      surfaces; user-data backups restored; temp captures/logs removed.
- [ ] `git status --short` inspected; only intended files staged.

## Versioning

- Single source of truth: `src\app_version.h` (`MAJOR/MINOR/PATCH`, `ANSI`,
  `WIDE`). Bump patch for incremental fixes/releases.
- Keep `src\app.manifest` and `src\setup\setup.manifest` `assemblyIdentity
  version` in sync (`<version>.0`); `scripts\release-local.ps1` also syncs
  both at release time.
- Commit code fix(es) separately from `chore(release): prepare v<version>`.
  Conventional Commits, English, imperative, lowercase, no trailing period.

## Release steps

1. Commit feature/fix on `main` (or merge feature branch into `main` first),
   then commit version bump + manifest sync:
   `chore(release): prepare vX.Y.Z`.
2. Push `main`: `git push origin main`. (An explicit release request authorizes this direct-to-main push; stage explicit paths only — never `git add -A` — and verify `git status --porcelain` lists only intended files first.)
3. Create and push annotated/lightweight tag: `git tag vX.Y.Z` then
   `git push origin vX.Y.Z`. The `Release` workflow on tag runs
   `scripts\release-local.ps1` and publishes the custom setup/zip/sha256 to
   GitHub Releases (`build\LightMusicSetup.exe` is produced by `scripts\build.bat`,
   no Inno Setup); `CI` runs on `main`.
4. Watch both workflows to completion (`gh run list`, `gh run watch <id>
   --exit-status --interval 10`). Require success for CI and Release.
5. Verify published assets with `gh release view vX.Y.Z --json url,assets`.
6. Phase 2 (parent session): update the installed copy the user launches
   (`%ProgramFiles%\LightMusic\LightMusic.exe`) with the fresh build (copy or
   full all-users setup run), leave it running and verify its `MainWindowTitle`
   shows the new version and its hash matches `build\LightMusic.exe`. The old
   `%LOCALAPPDATA%\Programs\LightMusic` location is not a delivery target.
7. Verify `git status -sb` shows clean `main` synced with `origin/main`.

## Tooling safety (learned the hard way)

- Never pipe `scripts\build.bat`, `scripts\release-local.ps1`, or long `gh`
  commands through buffering cmdlets that hide output; call directly and let
  output stream. Use explicit timeouts; long builds/releases may background.
- Never send keys/clicks to `GetForegroundWindow()` or the desktop from test
  scripts (may hit the agent UI/terminal and interrupt the agent); target the
  exact LightMusic/picker HWND only.
- Never force-push/retag an existing release unless the user explicitly asks.
- Do not publish a release unless explicitly requested; local builds/copies for
  testing are fine and leave the installed app running latest only in phase 2.
