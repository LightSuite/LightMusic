# LightMusic - Floating Memory

Short internal handoff between models, chats and sessions. Newest entry first. Add date, commit/tag, files touched, summary, verification and open follow-ups. No secrets or machine-specific data.

Governance: this file is a non-normative log. Only the newest/current handoff entries are operative reading; older entries are history and may describe superseded behavior. Current truth lives in `AGENTS.md`, skills and code — promote any lasting invariant learned here into those files instead of leaving it only in an entry. When entries accumulate, archive superseded ones rather than leaving contradictions in place.

## Current state

- Truth lives in `AGENTS.md`, skills and code. This file records recent verified work and open follow-ups only; it does not restate the spec.

## Open follow-ups

- None recorded yet.

## Recent handoff

<!-- Newest entry first: date, commit/tag, files touched, summary, verification, open follow-ups. -->

- 2026-12-27 (sidebar single scheme, local uncommitted on
  feat/menu-standardization, after 3faf64e) —
  All three tabs now share one flat scheme: plain section headers
  over uniform 40px rows with 32x32 cover/icon tiles (16px indent,
  children +16, 16px gaps only between sections, no lines). Mothers
  and SMART VIEWS are gone; LIBRARY gains Artists/Albums/Genres rows
  opening a new main group-list view (name + count, mapped genre
  names via a new ID3v1 table; breadcrumb Library > Artists >
  group); Radio splits into MY RADIOS / RECENT / COUNTRIES /
  CATEGORIES; YouTube becomes MY YOUTUBE / merged RECENT (optional
  unix timestamp per stored entry, legacy entries last) /
  LIGHTMUSIC FAVS. Expand/Collapse All lives on the MUSIC FOLDERS,
  COUNTRIES, CATEGORIES and LIGHTMUSIC FAVS header menus;
  Go to/Share labels dropped their duplicate submenu arrow. Files:
  `plan-sidebar.md` (checklist), `src/app.cpp/.h`,
  `src/core/settings.cpp/.h`, `src/core/smart_views.cpp/.h`,
  `src/tests/test_core.cpp`, `src/tests/test_smart_views.cpp`,
  `src/ui/main_window.cpp/.h`, `src/ui/source_sidebar.cpp/.h`,
  `src/ui/track_list.cpp/.h`, `AGENTS.md`. Build gate passed;
  visual/live matrix left to the user.

- 2026-12-27 (menu standardization + radio pending queue, local
  uncommitted on top of 34a27fc) —
  Executed `plan.md` end to end: shared menu order/groups (hide not
  grey, single-level Go to ▸ / Share ▸ submenus) across track,
  now-playing, queue, radio and sidebar menus; radio queue rows get
  the radio menu; search-result playlists lose Open Playlist and gain
  Add to Queue; sidebar gains All Tracks / Liked Radios / station /
  recent-search menus (recent searches store optional
  `label<TAB>query` entries with Rename/Remove/Refresh).
  Enqueue/Play Next during radio now parks themes in a pending queue
  (radio never cut, stations never queued as themes; Next starts it —
  Prev keeps walking stations — and the queue panel lists the pending
  themes under "Up Next (starts with Next)"). Recent-search
  Play/Add to Queue without cached results defer until the search
  lands, cancelled by any other explicit play meanwhile. Breadcrumbs
  end at the collection (song segment removed);
  untitled queue header falls back to "Queue" in both modes. Files:
  `src/app.cpp/.h`, `src/core/settings.cpp/.h`, `src/tests/test_core.cpp`,
  `src/ui/main_window.cpp`, `src/ui/playlist_sidebar.cpp`, `AGENTS.md`.
  Build gate passed; visual/live matrix left to the user.

- 2026-12-27 (collapse/expand-all reimplemented as right-click,
  uncommitted) —
  Restores collapse/expand-all for the mother headers (LIBRARY /
  RADIOS / YOUTUBE) that the 2026-12-27 revert dropped standalone
  ("to be reimplemented separately"); the neutral mother styling from
  that revert stays. Same semantics as the reverted version
  (`toggle_all_sections` / `any_section_expanded`; Local expand-all
  leaves folder roots untouched). Refinement (pixel-measured): the
  right-edge icon proved
  uncenterable (~2px low despite the optical nudge) and read as a
  duplicate of the header's left chevron, so it was removed entirely;
  collapse/expand-all now lives in the mother-header right-click menu
  (only Collapse All / Expand All items; right-click never folds by
  itself, Smart included) — the documented exception to "section
  headers have no menu". Mothers
  keep 4px before their first content row. Same
  iteration: sidebar hierarchy ladder (mother 12px semibold `text` at
  +28 > sub-mother 11px semibold at +44 > sub-sub-mother 11px regular
  at +60 > finals 13px mixed case, +16 more under a sub-sub-mother via
  `Row::indent`) and 16px inter-section gaps (mother to first
  sub-mother included). Files: `source_sidebar.h/.cpp`,
  `main_window.cpp`, `AGENTS.md`.

- 2026-12-26 (sidebar mothers + accent hierarchy, uncommitted on top of
  d64e59f) —
  Each tab now leads with a mother header (LIBRARY exists; new RADIOS
  and YOUTUBE mothers wrap Liked/FAVS/recents, the inner YouTube section
  renamed MY YOUTUBE). Mothers and the main pane header bar / column
  headers / playlist headers use the native system accent tint
  (`style_header_bg` + accent text); sub-mothers stay neutral. The
  collapse/expand-all button moved from the tab row into the mother
  header's right edge with a state-flipping chevron (up when anything
  is expanded, down when all collapsed).

- 2026-12-26 (last-searches clear + range-selection fix, uncommitted) —
  Each `LAST SEARCHES` sidebar header (songs/playlists/radio; stored and
  shown capped at 10 per list in config.ini) now carries an x button
  (`LastSearchClear` hit) that clears only that list after a themed
  confirmation (`App::clear_last_searches`). Shift-range playlist
  selection now ranges over visible rows in display order
  (`visible_playlist_indices`): the raw store-index range swept hidden
  FAVS rows into batch deletes (the "Remove 60 playlists" report). The
  five popular-DnB refill playlists were also missing from
  `is_dnb_playlist_id`, so they showed under LIKED PLAYLISTS instead of
  the DRUM AND BASS group — added.

- 2026-12-26 (second local playlists batch, uncommitted) —
  15 more personal playlists from the same local inventory (371 tracks,
  disjoint from batch 1): TATW by era (001-100/101-200/201-300/301-450,
  spread picks), Trance 2013-2020, Anjunabeats Volume deep cuts, Emil
  Sorous, E.S. hidden gems, Trance Nation 2003 complete remainder,
  Trance In Motion high volumes, Pendulum complete remainder, rock/
  nu-metal remainder, Vocal/Uplifting Vol 2, Viajes Largos Vol 2.
  ~2000 tracks still free for future batches; Soulseek downloads only
  needed for genres the library lacks (pop/hip-hop/jazz/classic rock).
  Tooling: `build\qa\mtv_import\inventory_local.py` (ffprobe tags) and
  `build_local_playlists{,2}.py`. Files dropped into the playlists
  folder only appear after an app restart (loaded once at startup).
  A pure visual separator row (line, no label) sits between the country
  subgroups and the pre-existing genre categories in RADIO FAVS
  (`SectionRadioSeparator`, `separator_after` from MainWindow sync).
  Later correction: mother accent paint and the collapse/expand-all
  icon were removed at user request (mothers keep neutral section
  styling; the icon is theirs to reimplement separately).

- 2026-12-26 (radio group UX + local playlists, uncommitted) —
  Sidebar double-click now plays (YouTube playlist from start; radio
  station with its group as queue context; liked radios from first).
  Radio catalog plays load the visible station list as the queue
  (group/liked/all context, Next/Prev walk it, queue-row jumps keep
  radio state; search stays single-station). Clicking a sidebar station
  opens its catalog group view. Breadcrumbs carry the real tree
  (`Radio > LIGHTMUSIC RADIO FAVS > <group>`,
  `YouTube > LIGHTMUSIC YOUTUBE FAVS > <group> > <playlist> [> song]`)
  and every segment/up-arrow navigates or reveals that path in the
  sidebar (previously playlist-segment clicks and up-arrow did
  nothing). Radio group view shows a folder-like section header over
  its stations in the center list, and group queues carry
  album = group name so the right playlist sections by group
  (stream/youtube tracks section by album in `sections.cpp` instead of
  the URL folder key). Liquid DnB split out of DRUM AND BASS into its
  own LIQUID DRUM AND BASS subgroup (20 playlists; DnB refilled to 20
  with popular current hits). Personal local playlists (15, from the
  user's own library tags) live only in `%APPDATA%\LightMusic\playlists`
  (the app's per-user saved-playlist store; same dir manual creations
  write to) — never shipped in the release. Verified: `TEST_OK 3131
  checks`, elevated install hash match, live group view + group queue
  playback, breadcrumb/up navigation, local playlists visible after
  restart (the running instance needs a restart to load files dropped
  into the playlists folder).

- 2026-12-26 (queue header title + sidebar local dblclick, uncommitted) —
  The queue header shows the playing context's name (`queue_title_`:
  saved/YouTube playlist, smart/folder/all-tracks view title, radio
  group/liked/catalog label) instead of the generic QUEUE/PLAYLIST;
  cleared on generic/context-less queue replacements. Sidebar
  double-click plays local rows too (saved playlist, folder recursive,
  smart group, All Tracks from first row). User correction applied:
  pane/column/playlist header bars stay neutral; only album/artist/
  folder section header labels paint in the system accent
  (`paint_section_header`), mothers keep their accent tint.

- 2026-12-26 (section-header hover fix, uncommitted) —
  All collapsible sidebar headers (LIBRARY, RADIO, RADIO FAVS groups,
  FAVS group/parent, SMART VIEWS, PLAYLISTS, FOLDERS, smart sections,
  YOUTUBE) now paint the full-row hover fill instead of only the chevron
  box; `update_hover` change detection now compares `fav_group` so hover
  moves between fav/radio groups repaint. Verified live: MTV group
  header shows the full-row fill after click-hover, pixel-diff vs the
  old build confirms the new fill on the FAVS parent header.

- 2026-12-26 (Favs groups expansion + radio countries + bounce fix,
  uncommitted) —
  `LIGHTMUSIC YOUTUBE FAVS` now holds five collapsible subgroups (all
  collapsed by default): MTV (6 year playlists), TATW (4 episode-range
  playlists from `tatw_200_400.csv`: 195/201 episodes with full YouTube
  URLs, Filmic-led; 236/241/242/273/310/335 have no findable full upload
  — complete Filmic channel enumeration plus guest-name searches empty),
  NU METAL (10 recommended YouTube playlists, entry snapshots),
  POP (10 playlists, 90s-2010s hits) and DRUM AND BASS (20 playlists:
  UKF official, classics, golden era, liquid/funk/jazz, jump-up/ragga,
  dark; snapshots capped at 250 entries each). Resource renamed to
  `resources/default_playlists.txt` (RCDATA 201). Classification helpers
  `is_tatw_playlist_id` / `is_numetal_playlist_id` /
  `is_pop_playlist_id` / `is_dnb_playlist_id` in core youtube.
  Radio: `Liked Radios` sits outside/above our sections; the collapsible
  `LIGHTMUSIC RADIO FAVS` section holds one collapsible subgroup per
  catalog category (countries first: Argentina top-30 = 25 FM + 5 AM,
  USA, Germany, Netherlands, Russia, England — all top-30 by votes from
  Radio Browser with liveness checks, appended to `radio_catalog()`,
  252 stations total; then the 16 genre categories). Bounce fix:
  `selected_row_index` RadioDefault now matches the exact station index
  (was first-station match -> viewport jumped to top on every station
  click), header fallback when collapsed; `restore_anchor` matches
  RadioDefault by station and fav/radio groups by fav_group. Catalog
  opened with no station picked highlights no row. Phase-2 rule
  decontamination: explicit in-session request = authorization, aligned
  in repo AGENTS.md, workspace AGENTS.md and the UX-regression skill.
  Verified: `TEST_OK 3127 checks` + `BUILD_OK`, elevated setup install
  (hash == build), live screenshots of every group expanded/collapsed,
  Argentina deployed, and the scroll-then-click bounce test (viewport
  stays put, clicked station marked). User store updated via
  `build\qa\mtv_import\apply_to_store.py` (numbered backups kept).

- 2026-12-26 (LightMusic Favs sidebar section, uncommitted; builds on the
  seed entry below) —
  The YouTube tab now leads with a pinned, always-expanded `LIGHTMUSIC FAVS`
  section holding the curated default playlists (membership by
  `is_default_youtube_playlist_id`, `local_mtv2000..2005`); the legacy flat
  `local_favs` playlist row is hidden (stored data untouched, its content
  duplicated the MTV 2001 list). Row flow changed in
  `source_sidebar.*` (`set_youtube_playlists` gains fav/hidden indices) and
  `main_window.cpp` computes them. Phase-2 rule stabilized in
  `AGENTS.md` (+ workspace copy): an explicit in-session request to work in
  the running app authorizes close/rebuild/reinstall/relaunch directly.
  Verified: `TEST_OK 3114 checks` + `BUILD_OK`, elevated setup install
  (hash == build), live screenshot shows the section pinned above YOUTUBE
  with MTV 2000-2005 at 100 tracks each, and clicking a row opens the
  playlist (breadcrumb + ordered tracks). Note: user said "5 playlists
  2000 al 2005" twice but chose the 6-year option when asked; shipped one
  per year 2000-2005 — drop a year id from `resources/mtv_playlists.txt`
  if they confirm a specific year to remove.

- 2026-12-26 (curated MTV playlists seed, uncommitted) —
  `resources/mtv_playlists.txt` embedded as RCDATA 201 ships six local
  YouTube playlists (MTV 2000-2005, 100 chart positions each from the MTV
  Sur/Sureste year-end "Los 100 + Pedidos", video ids resolved with yt-dlp
  searches, 2 manual overrides). App seeds them once per profile via
  `merge_missing_youtube_playlists` (`src/core/youtube.*`): fresh store
  file, or installer first-launch flag with HKCU `MTVPlaylistsSeeded`;
  deletes stick afterwards. `load_default_youtube_playlists` in
  `youtube_store.*`. Generation tooling lives in gitignored
  `build\qa\mtv_import\` (scrape + scored yt-dlp search + apply script).
  Verified: `TEST_OK 3106 checks` + `BUILD_OK`; installed elevated via
  setup, installed exe hash == build hash, launched installed copy shows
  all six playlists at 100 tracks in the live store; backup of the prior
  store kept as `youtube_playlists.txt.bak-mtv`. Not live-verified: fresh
  profile seeding path (no-store-file branch) and per-track playback of
  the new lists.

- 2026-12-26 (cue sheet support, uncommitted on top of search-history) —
  New `src/core/cue.*` (UTF-8/1252 decode, FILE/TRACK/INDEX 01 parse,
  `expand_cue_tracks`), `list_cue_files` in scan, expansion inside the
  scan worker (smart groups from expanded list, cache saves physical
  tracks only). Virtual tracks carry `#cueNN` fragment paths plus
  `cue_start_sec`/`cue_end_sec` (Track fields, runtime-only). Playback:
  `resolved_play_path` strips the fragment, session-restore mechanism
  seeks to segment start after open, App timer advances at segment end,
  transport/seek are segment-relative, artwork cache normalizes cue
  paths, M3U export writes the real file. Setting `cue_import_mode`
  (0 ignore / 1 replace default / 2 add) in config.ini + Options segmented
  control (System card; changing it rescans).
  Tasking note: F:\SoulseekQt scan slowness was NOT investigated (user
  deferred it to another agent; cue-covered files re-inspect per scan
  because snapshot virtuals are skipped in the worker cache index).
  Verified: `TEST_OK 3099 checks` + `BUILD_OK`; live with a temp root
  holding one real Soulseek cue+MP3 (hardlinks): scan expanded 1 physical
  file to exactly 10 segments, playback logged `open ok` + `seek to
  2703s` (segment INDEX), a 96% seek landed at 3071s, and playback stopped
  at the segment end (3088s) — replay re-seeked to the segment start.
  Full-library scan expanded 241 sheets.

- 2026-12-26 (sidebar order, search cache, refresh button, caret blink) —
  Sidebar order per user spec: Local = LIBRARY (All Tracks + Liked Songs),
  one collapsible SMART VIEWS container (`SectionSmartViews`, named after
  the existing smart_views domain) holding Artists/Albums/Genres,
  PLAYLISTS (Liked excluded), MUSIC FOLDERS. Radio = Liked Radios,
  LightMusic Radios, LAST SEARCHES. YouTube = Liked Songs, LAST SEARCHES
  (songs + PLAYLISTS subheader), SAVED PLAYLISTS subheader + rest. Liked
  row indices are passed into the sidebar setters (local by name, YouTube
  by `local_liked` id) so drag-reorder cannot strand them. Per-query
  result caches in App (`youtube_*_result_cache_`, `radio_result_cache_`,
  cap 10): history clicks reopen instantly, typed searches and the new
  in-field refresh button (`ID_SEARCH_REFRESH`, online views only) always
  run fresh. Caret blink now derives from `GetCaretBlinkTime()/2`
  (floored 200 ms) instead of a hardcoded 530 ms half-phase. Verified:
  `TEST_OK 3062 checks` + `BUILD_OK` warning-free; live via logs
  (history recorded, tab restore without re-search); sidebar visuals and
  refresh glyph not screenshot-verified (user tests live).

- 2026-12-26 (search history + tab restore, uncommitted) —
  Sidebar `Search YouTube...`/`Search stations...` rows removed. YouTube
  and Radio tabs now show a persisted `LAST SEARCHES` section (YouTube:
  songs list + `PLAYLISTS` subheader/list, 10+10; Radio: 10; most recent
  first, case-insensitive dedupe in `push_last_search`,
  `src/core/settings.*`). Completed searches record on drain
  (`drain_one_youtube_search` per kind, `drain_radio_search`);
  switching source tabs restores the last search view+results
  (`restore_youtube_search`/`restore_radio_search` in the tab handlers)
  instead of clearing via `open_*_search`. Clicking a history entry
  restores instantly when its results are in memory, else re-runs
  (`App::open_last_search`). Local search unchanged (no history).
  Files: `src/core/settings.*`, `src/app.*`, `src/ui/source_sidebar.*`,
  `src/ui/main_window.cpp`, tests in `test_core.cpp`, `AGENTS.md` + UI
  skill. Verified: `TEST_OK 3062 checks` + `BUILD_OK`; live check via
  logs (recording in config.ini, no re-search on tab restore) — sidebar
  visuals not screenshot-verified (user asked to stop screen captures;
  user tests live).

- 2026-12-26 (first-play HTTP 403 self-heals, uncommitted) —
  Root cause from logs + CLI repro: IPv4 egress is deterministically
  botgated on this machine ("Sign in to confirm"), IPv6 works but returns
  intermittent media-stage 403 (yt-dlp #18323 pattern); the rotating
  runner broke on "unable to download video data" and capped attempts at
  the endpoint count (2), then the SABR fallback failed silently because
  `winhttp_download` rejected every payload under 1 MB (the SHA256SUMS
  and plugin .py files) and never retried connect failures on a
  default-proxy session. Fix in `src/platform/youtube_ytdlp.cpp`:
  attempts = up to 4 (each endpoint twice, fresh resolves), no break on
  media 403, break on `cancelled` (superseded plays were burning the
  shared egress index), `winhttp_download` gained `min_bytes`, per-stage
  `lm_log` lines and AUTOMATIC→DEFAULT proxy session retry; small-payload
  SABR calls pass lower bounds; SABR stack-unavailable now logged.
  Verified: `TEST_OK 3048 checks` + `BUILD_OK`; live in-session proof at
  18:08:38 — one play press: attempt 0 media 403 → attempt 1 fresh
  resolve exit 0 → `open ok`, no second press. SABR bootstrap live check
  pending the next deterministic 403 (stage logs will show it).

- 2026-12-26 (YouTube thumbnails in rows/covers/sidebar, uncommitted) —
  Files: `src/core/youtube.*` (`youtube_thumbnail_url/candidates`,
  `jpeg_dimensions`, `youtube_thumbnail_acceptable`, synthetic
  `youtubepl:` keys, OLAK cover URL), new `src/platform/youtube_thumbnails.*`
  (WinHTTP GET + validated disk cache under
  `%LOCALAPPDATA%\LightMusic\youtube\thumbs\`, `_sm`/`_lg` tiers, atomic
  temp+replace), `src/platform/artwork_cache.*` (file-less synthetic keys;
  worker-only download branch), `src/app.cpp` (YouTube rows keep their
  `youtube:<id>` art path; tray panel uses it too),
  `src/ui/source_sidebar.*` (playlist rows paint first-track/album thumb in
  the icon slot via own `RowArtwork`; accent glyph remains the playing
  marker), `src/ui/main_window.cpp` (art path plumbing + ready callback),
  tests in `test_youtube.cpp`/`test_artwork.cpp`, docs in `AGENTS.md` + UI
  skill. Right queue sidebar stays art-free per existing invariant;
  playlist-search result rows have no cover (first video unknown without an
  extra yt-dlp call). Verified: `TEST_OK 3048 checks` + `BUILD_OK`; live
  phase-2 check: song-search rows and the transport cover paint downloaded
  thumbnails (disk cache populated under `youtube\thumbs\`). First-play
  HTTP 403 during the check is the known intermittent upstream yt-dlp
  failure (see entry below), not thumbnail-related; second play worked.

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
