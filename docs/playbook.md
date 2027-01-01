# Playbook — LightMusic

Dated learnings and findings from iterations to avoid repeating mistakes.
Newest first; one entry per line, 1-2 lines max: `- YYYY-MM-DD — finding/lesson`

- 2027-01-01 — Era/genre accuracy of YouTube Music radio depends on seeding `RDAMVM` with the exact YTM song track id (album/ATV), not a music-video id; resolve local/YouTube video seeds via music search (keep video RD as fallback), drop OMV/UGC radio items when songs exist, and keep a ~4-per-artist cap so top-ranked songs aren't pushed deep into unrelated tail entries.
- 2027-01-01 — YouTube Music WEB_REMIX requires its own 1.x `clientVersion` + `visitorData` scraped from music.youtube.com (not the 2.x www context); `musicResponsiveListItemRenderer` search rows put metadata in `flexColumns` ("artist • album • duration") and playlist ids in `navigationEndpoint.browseEndpoint.browseId` prefixed `VL`; radio mixes use `next` `RDAMVM<id>` with `AUTOMIX_SETTING_NORMAL`, not the www `RD<id>` yt-dlp URL.
- 2026-01-01 — Extended YouTube listen-history rows (`id\tts\tartist\ttitle`) must be parsed with the dedicated `youtube_listen_*_of` helpers; `last_search_ts_of` assumes the timestamp is the trailing field and misreads metadata rows.
- 2026-12-29 — Adding a `<dependency>` (Common-Controls 6.0) to `app.manifest`/`setup.manifest` breaks `release-local.ps1`'s version sync: `[regex]::Replace` rewrote every `assemblyIdentity` version (Common-Controls 6.0.0.0 → app version) causing SxS launch failure; sync must replace only the first/top-level identity.
- 2026-12-29 — `TaskDialogIndirect` must be resolved via `GetProcAddress` from ComCtl32 v6, not statically imported: the tests exe has no manifest so it loads ComCtl32 v5 and dies with 0xC0000139 at startup (cmd's `if errorlevel 1` misses negative exit codes, so build.bat still prints BUILD_OK — always confirm TEST_OK in the log).
- 2026-12-28 — `SourceSidebar::ensure_visible()` mixes rows built from `rows_top + H(8)` with painted rows starting at `rows_top + H(2)`; compare using the painted content top or the last visible row click scrolls one row (YouTube/Radio). Windows accent hue changes make anti-aliased label pixels fall within loose accent tolerances; keep pixel probes strict.
- 2026-12-28 — Radio like state is membership in `settings_.user_radios`; unliking/removing a station must not stop an active stream (`remove_user_radio` is library-only and must notify saved-playlists + playback).
- 2026-12-28 — `--qa-ux` was blind because `MainWindow::on_view_changed/on_queue_changed` early-returned on `!hwnd_`; guard only Win32 paint calls, never fake HWND (`GetClientRect` breaks player layout). Baseline went 60→0 failures.
- 2026-12-28 — The recommended main view must stay in YouTube context (`tab_index_for_kind(Recommended)=2`, `youtube_view_active`), and UI navigation checks must assert tab/breadcrumb/search context, not only row data.
- 2026-12-28 — Queue header counts live on a second-line subtitle; tests reading paint-owned rects must paint before asserting them.
- 2026-12-28 — Workflow cap: clarify ambiguous UI wording first, cap investigation (~6 calls/15k), one build/harness run per loop, max 2 checks/~40 lines per behavior, no docs/memory.md/history or plans for rebuild/docs-only work.
.
