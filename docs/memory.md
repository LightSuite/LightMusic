# LightMusic - Floating Memory

Short internal handoff between models, chats and sessions. Newest entry first. Add date, commit/tag, files touched, summary, verification and open follow-ups. No secrets or machine-specific data.

Governance: this file is a non-normative log. Only the newest/current handoff entries are operative reading; older entries are history and may describe superseded behavior. Current truth lives in `AGENTS.md`, skills and code — promote any lasting invariant learned here into those files instead of leaving it only in an entry. When entries accumulate, archive superseded ones rather than leaving contradictions in place.

## Current state

- Truth lives in `AGENTS.md`, skills and code. This file records recent verified work and open follow-ups only; it does not restate the spec.

## Open follow-ups

- None recorded yet.

## Recent handoff

<!-- Newest entry first: date, commit/tag, files touched, summary, verification, open follow-ups. -->

- 2026-12-26 (YouTube long-track progressive playback, UNRESOLVED hang) —
  uncommitted. Files: `src/core/youtube.*` (+`parse_youtube_stream_url` +1
  test), `src/platform/youtube_ytdlp.*` (resolve_youtube_stream_url `-g`,
  download timeout INT_MAX, search lane mutex + 25 s timeouts, play lane
  mutex for resolve+download — two independent yt-dlp lanes),
  `src/platform/decoder_mf.cpp` (HttpRangeByteStream IMFByteStream over
  WinHTTP Range used only for googlevideo URLs via
  MFCreateSourceReaderFromByteStream; `abort_pending_audio_opens()` global
  flag checked in open/Read/GetLength; MfDecoder::seek Flush+retry for
  MF_E_INVALIDREQUEST), `src/platform/player.cpp` (play_file_async aborts
  in-flight opens; stop() waits 250 ms; play_file_sync supersede-aware
  wait 60 s http / 15 s local; sticky pending_pause_ so a stream reopen
  while paused stays paused), `src/platform/decoder_internal.h` (+abort
  decl), `src/app.h/.cpp` (stream-first playback: resolve stream URL, play
  it, START download only after stream opened; serial download retries <4;
  seek_to on YouTube stream REOPENS the stream instead of decoder seek —
  jumps to cache file when cache complete; mid-play stream failure falls
  back to cache at current position; stall detector 10 s frozen position
  → cache fallback or ≤2 stream restarts; pending_play_youtube_stream_
  flag), `src/ui/main_window.cpp/.h` + `src/ui/transport.*` (drag seek
  preview fraction seek_drag_fraction_ shown while dragging instead of the
  stale stream position). Search-bar caret work same session: click places
  caret (search_text_rect/search_caret_at), caret-aware insert/backspace/
  delete, arrows/Home/End move caret, click clears select-all.
  Verified: `TEST_OK 3002 checks` + `BUILD_OK` clean; live test with a
  9:15:37 track (youtube Dsp0o3N1lKM): streams and plays within ~1 s
  without cache, cache downloaded fully in background (539 MB m4a),
  music keeps playing while searching (lanes), Open/Quit no longer leave
  zombie when stream open in flight. RESOLVED (same day, Claude review +
  redesign): far seek on uncached stream now works via FfmpegDecoder
  (ffmpeg pipe decoder; seek = kill + relaunch -ss; verified live: seek
  click landed at 1:06:06 of 9:15:37 and kept playing). Root cause of the
  old freeze: MF http source + reopen-seek blocking the player worker,
  plus yt-dlp lanes blocking resolve behind downloads. Also fixed:
  JobRunner-style per-kind yt-dlp jobs (per-process job objects, cancel
  previous of same kind), player request tickets (req/done ids), search
  launches only the active kind, Quit never joins threads (detach + leak,
  window destroyed first, ExitProcess). NOTE: ffmpeg -reconnect flags
  cause googlevideo 403 — do not re-add. FfmpegDecoder added in
  `src/platform/decoder_ffmpeg.cpp`. Follow-up: A/B audio quality vs
  cached file at range boundaries not yet done. PAUSED 2026-12-26 night:
  intermittent stream-start failures remain (ffmpeg open exits 403-ish
  ~1 of 3 attempts → silent stop at 0:00, fallback to download also
  throttled sometimes). Desktop handoff refreshed at
  `Desktop\LightMusic-YT-handoff\` (HANDOFF.md v2 + changes.patch) for a
  second external review. Test playlist entry + cache for Dsp0o3N1lKM
  were restored/cleaned; re-add the test playlist from memory.md history
  or the zip when resuming live tests. ROUND 2 (Claude fix_stream.patch,
  applied + `TEST_OK 3002 checks`/`BUILD_OK`): root bug was
  `FfmpegDecoder::open` calling `close()` (re-locks `ring_mutex_`) while
  holding it → player worker wedged forever on any open failure; fixed
  (unlock first, ffmpeg stderr appended to the error). Also: yt-dlp
  User-Agent forwarded to ffmpeg (`-user_agent` in probe + playback),
  up to 2 fresh-resolve retries before download fallback,
  `preload_next` no longer cancels the current download, partial-frame
  and late-exit-code handling in the reader. Live aggressive test PASSED
  end-to-end: 9:15:37 stream → seek ~1 h (1:05:50) → seek ~4 h (3:51:17)
  → search "trance around the world" (47 songs, playback continued) →
  2 h podcast played + instant seek (58:02). 403s are upstream:
  yt-dlp issue #18323 (intermittent 403 with `visionos` client formats;
  workaround `--extractor-args youtube:player_client=...,-visionos`,
  best with a JS runtime). User took over manual testing 2026-12-26
  night: app left running; test playlist entry + downloaded cache left
  in place on purpose; original cache copy also at
  `%TEMP%\opencode\Dsp0o3N1lKM.m4a.bak`. Follow-up fix (same night):
  seek-bar thumb visually jumped back to the pre-seek position after
  mouse-up while the decoder relaunched; `MainWindow` now holds the
  committed seek fraction as a preview until the reported position
  catches up (10 s failsafe, cleared on track change/stop). State
  committed on `main` for the round-2 external review; zip with
  player.h/main.cpp/playlist/session_store/util/track_list/gfx at
  `Desktop\LightMusic-round2.zip`. ROUND 3 (round-2 feedback applied,
  external reviewer out of quota): seek commits ONCE on mouse-up (press
  and 100 ms drag commits removed — they relaunched ffmpeg repeatedly
  and favoured upstream 403s); `Player::seek` publishes the target
  position immediately and the render loop does not overwrite it while
  a seek is requested/pending (thumb fixed at the source); mid-stream
  403/error now re-resolves and resumes at the same position (max 2,
  `pending_stream_resume_sec_`) instead of skipping the track; Quit
  uses `TerminateProcess` (ExitProcess DLL teardown could hang on
  cut-mid-flight threads and leave a windowless zombie blocking the
  single-instance check). Search box normalized to a single
  anchor+caret selection state with mouse drag-select (type replaces,
  Backspace/Delete delete, arrows collapse, Shift+arrows extend,
  Ctrl+A all, double-click word); `search_all_selected_` deleted.
  Next step if pursued: single playback session (B5) — one request
  object carrying URL + User-Agent + duration + start position;
  kills the extra ffmpeg duration probe, the global UA variable, and
  the A→B→A stale-cancelled-work case. Follow-ups merged for v1.4.3:
  egress endpoints also rotate for listing/search calls (not just
  resolve/download) and stop rotating on media-stage 403/unavailable;
  the local egress proxy no longer sets socket timeouts (a 15 s idle
  timeout under ring-buffer backpressure killed streams mid-song,
  surfacing as premature natural end); search drains always clear the
  "Searching..." status, and searching from a playlist view now jumps
  to the results view; results page in batches of 25 (shown rows grow
  on scroll-to-bottom, next batch prefetched in background) for YouTube
  and radio, and YouTube search uses a direct Innertube POST with
  continuation tokens (~0.7 s/page) falling back to yt-dlp; paging
  appends must keep scroll position (`on_view_changed(..., false)`).
  Also: search drains always clear the stale “Searching…” status even
  when completing outside the search view, searching from a playlist
  view jumps to results, tab switches to YouTube/Radio land focused in
  the search box, and the search caret blinks (530 ms, reset on edit). B5 DONE (same night, fallback
  point was `7bf7a3a`): one `App::PlaySession` owns the in-flight play
  request plus the opened stream's transport (URL/UA/duration/retries/
  resume position); resolver returns `YoutubeStreamInfo` (URL + UA +
  duration in one resolve) threaded through `Player::play_file_async`
  into `DecoderOpenInfo` — global UA deleted, ffmpeg duration probe is
  fallback-only. `start_youtube_stream` drops finished entries so
  A→B→A re-resolves instead of falling to download. Verified live:
  9:15:38 stream (duration from resolver), seek 1:05:53, seek 3:51:17,
  search in parallel (47 songs, playback continued), 2 h podcast play
  + seek. `TEST_OK 3002 checks` + `BUILD_OK`.
- 2026-12-26 — uncommitted. Files: `src/ui/source_sidebar.h/.cpp`,
  `src/ui/main_window.h/.cpp`, `AGENTS.md`, `skills/lightmusic-ui/SKILL.md`.
  MUSIC FOLDERS multi-select for playback (hold-drag range, Ctrl toggle,
  Shift range, edge auto-scroll) with context menu `Play N Folders` /
  `Add to Queue` over the de-duplicated track union; short plain click still
  opens the folder on mouse-up. Fixed viewport jump on child-folder click:
  `selected_row_index()` returned the expanded root row for a `Child`
  selection, so `ensure_visible()` scrolled to the root. Verification:
  `scripts\build.bat` full gate passed before the final capture-ordering fix
  (`TEST_OK 2996 checks`, `BUILD_OK`); live click test caught that
  `ReleaseCapture`'s synchronous `WM_CAPTURECHANGED` cleared the folder
  press before mouse-up read it — press state is now snapshotted first.
  Follow-up fixes after user testing: drag range is finalized with the
  release point (mouse-move coalescing dropped the last row), and folder
  paint shows only the multi-selection while one exists so tinted count
  matches the menu count. Live-verified on the rebuilt instance: hold-drag
  tinted exactly 2 folders (held and after release) and the context menu
  read `Play 2 Folders`; the Play action itself was not clicked (audio/
  queue side effects left to the user). Follow-up: Ctrl+click on a second
  folder dropped the single open folder from the tint (multi started
  empty); the batch now seeds from the single selection
  (`sidebar_folder_seed()`), range/toggle logic was deduplicated into
  `select_sidebar_folder_range(...)/toggle_sidebar_folder()`, and live
  re-verification covered click-open, Ctrl add (2 tinted, menu
  `Play 2 Folders`), Ctrl add third, Ctrl toggle-off back to 2, and plain
  drag replacement.
- 2026-12-26 — stabilization plan P0+P1 after a 4-way read-only audit
  (sidebar / tracklist / view derivations / menus). Files: `src/app.cpp`,
  `src/ui/main_window.h/.cpp`, `src/ui/source_sidebar.h/.cpp`, `AGENTS.md`.
  Fixes: playlists paint multi-only + Ctrl seed from the open playlist;
  marquee header-sentinel resolution and release-point finalize, live
  by-path capture, cancel on kill-focus/deactivate/resize;
  `on_view_changed(false,false)` re-snapshots paths; header actions derive
  from selection and refresh on finish/select_to/Ctrl+A/marquee; playlist
  anchor invalidated when its list is replaced (sidebar change bitmask);
  folder batch pruned on root removal (containment) and collapse (exact),
  batch/anchors cleared on outside clicks and tab switches; Folder-view
  Child derivation by folded containment (nested folders resolve to their
  immediate child) and folder seed from the real view path; YouTube
  sidebar playlist `Play` now opens AND plays; SmartGroup section-header
  fallback in `selected_row_index`, `restore_anchor` smart-kind cases,
  and smart-view reconciliation in `recompute_view`. Verification:
  full build `TEST_OK 2996 checks`/`BUILD_OK`; live on own instance:
  folder seed (2 tinted), marquee held (border-only) and after release
  (tint persists), YouTube playlist menu present — its Play item was not
  clicked (audio side effect), and playlist multi tint/count could not be
  exercised live (only one non-protected playlist exists locally/YouTube:
  Liked Songs is protected). Open follow-ups (P2/P3 from the audit):
  playing-source provenance recorded at play time (YouTube/radio
  membership derivation, stale queue `root_id`), by-path duplicate
  occurrence matching + persisted anchor path, Reveal/Liked-toggle/Delete
  key/Play Next enabled-state sweeps, `switch_view` reset asymmetry.
