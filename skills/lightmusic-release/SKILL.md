---
name: lightmusic-release
description: LightMusic local + GitHub release workflow (version bump, tests, push, tag, CI/release verification, delivery copy). Use only when the user explicitly asks to commit, push or release.
---

# LightMusic Release

Only run on an explicit user request to commit, push, merge or
release. In-session delivery/safety rules live in `AGENTS.md`
(pointers only below); UI cases in `lightmusic-ux-regression`.

## Preconditions

- [ ] `scripts\build.bat` ends with `TEST_OK <n> checks` and
      `BUILD_OK`, no warnings in touched files.
- [ ] UI gate (`lightmusic-ui` §12) and regression cases relevant to
      the change passed with reviewed captures; user-data backups
      restored; temp captures/logs removed.
- [ ] `git status --short` inspected; only intended files staged
      (explicit paths; never `git add -A`).

## Versioning

- Bump only `src\app_version.h` (patch for incremental releases);
  `scripts\release-local.ps1` syncs both manifests to `<version>.0`.
- Commit fixes separately from `chore(release): prepare v<version>`
  (Conventional Commits, English, imperative, lowercase, no period).

## Steps

1. Commit feature/fixes, then the version bump commit.
2. Push `main` (a release request authorizes direct-to-main;
   verify `git status --porcelain` first). Never force-push or
   retag an existing release unless explicitly asked.
3. Tag `vX.Y.Z` and push it. The Release workflow runs
   `release-local.ps1` and publishes setup/zip/sha256;
   CI runs on `main`.
4. Watch both to completion (`gh run watch <id> --exit-status`);
   require CI + Release success.
5. Verify assets: `gh release view vX.Y.Z --json url,assets`.
6. Phase 2 (parent session) — this repo's delivery recipe: update
   `%ProgramFiles%\LightMusic\LightMusic.exe` from
   `build\LightMusic.exe` (copy or full setup), relaunch that copy,
   verify process/window title `LightMusic v<version>` + SHA256 vs
   `build\LightMusic.exe`, leave it running (`AGENTS.md` Delivery).
   The old `%LOCALAPPDATA%\Programs\LightMusic` path is not a
   delivery target.
7. `git status -sb` clean and synced with `origin/main`.
