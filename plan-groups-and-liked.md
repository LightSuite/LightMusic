# Plan — Fixed Liked indicator (Part B, first) + album groups in main and queue (Part A, second)

Status: PART B EXECUTED IN CODE AND LIVE-VERIFIED 2026-12-27
(build gate `TEST_OK 3209 checks` + `BUILD_OK`; captures and click
checks in main, compact queue and Player full queue, default and
minimum sizes — see `docs\memory.md`), PART A PENDING. Part B's
fixed anchor is present in `track_list.cpp`/`playlist_sidebar.cpp`;
Part A is absent from `src\core\sections.*`. This plan stays at the
repo root until Part A lands and is verified, then moves to
`docs\history\`. Tracking: `docs\pending.md`. The B.1 "today" notes
below predate Part B landing; the live contract is UI §4/§9.

Decisions already made (do not re-open):

- **B:** move only — the Liked indicator gets a fixed position right
  before Duration, in main, Player full queue **and the compact queue
  sidebar**. `+` still adds; `✓` still opens the playlist picker
  selector. No new tooltip system.
- **A:** one grouping criterion for main and queue. Compilation
  without `album_artist`: `Various Artists` at >=3 distinct artists
  with none above 50%. Queue: the single-group title is hidden only
  when it matches the queue origin.
- **Out of scope:** A.4 sticky group title on scroll; A.5 "go to
  playing" button.

---

## Part B — Fixed Liked indicator before Duration (FIRST)

Scope is position only. Click semantics do not change: `+` adds to
Liked Songs / Liked Radios, `✓` opens the playlist picker selector
(UI contract §4, decided 2026-12-27). No toggle-on-check, no picker
change, no tooltip system of any kind.

### B.1 How it works today (evidence, re-verified)

- Main: `like_button_rect` (`track_list.cpp:984`) is anchored at the
  right edge minus a 34 logical px reserve taken in `relayout`
  (`track_list.cpp:544-546`). Liked = accent circle + check; hover
  non-liked = ring + `+`; otherwise nothing
  (`paint_like_button`, `track_list.cpp:1223-1246`). The Explorer
  folder chevron shares this rect (`track_list.cpp:1320`) and follows
  whatever anchor is chosen.
- Player full queue: same right-edge formula
  (`full_like_rect`, `playlist_sidebar.cpp:532-553`); paint
  (`playlist_sidebar.cpp:1143-1168`) mirrors main. Hit-testing
  (`like_button_row_at`, `playlist_sidebar.cpp:555-584`) returns -1
  unless `full_mode_`.
- Compact queue sidebar: NOT the same widget today. It paints only a
  16px liked check immediately before the duration text
  (`playlist_sidebar.cpp:1197-1205`, right edge 6px left of the
  duration rect), and only when liked — no `+`, no click, and the
  title rect extends up to the duration text for non-liked rows.
- Clicks today (unchanged by this part): `+` adds to Liked;
  `✓` opens `open_playlist_picker` (`main_window.cpp:4605,4677`;
  queue/transport paths at `main_window.cpp:4154` and picker impl at
  `7101`). `toggle_track_liked_songs` is reached only from menus
  (`main_window.cpp:6240,6652`).
- Tooltips in the main window: none (no `TOOLTIPS_CLASS`/`TTM_*` in
  `src\ui`). This part adds none.
- The `youtube_mode==2` exception is preserved: there the icon is
  Save/Open playlist, never Liked. Its preset has no Duration column,
  so it naturally falls under the right-edge fallback below.

### B.2 Anchor definition (decided)

- Box 20x20 (`sy`), its right edge 8px (`sy`) left of the Duration
  column's left edge: main table and Player full queue.
- Duration hidden -> anchor before Format. Neither visible -> current
  right-edge fallback (covers `youtube_mode==2` and folders-only
  Explorer listings).
- Reserve via a `sy(28)` spacer inserted before the anchor column in
  both tables' `relayout` (all width branches, plus the
  `resize_column_to_px` available-width math), removing the trailing
  34px reserve. The spacer is layout-only: not a persisted column,
  header clicks in the gap return -1 as today. Title/artist ellipsis
  against the reserved space needs no painter change (with the
  default column set the preceding column is Album; verify visually).
- **Compact queue sidebar (decided: included).** Keep its existing
  16px glyph size and 6px gap before the duration text, but make it
  the same widget: always reserve the box (title rect ends before it
  even when not liked), hover `+` when not liked, check when liked,
  fully clickable. `like_button_row_at` must therefore answer in
  compact mode too (hit rect from the same geometry as paint).
  Accepted cost: ~22px permanently narrower titles in the narrow
  panel.
- Player now-playing chip and transport check: unchanged (picker via
  chip/menu paths, as today).

### B.3 Changes per file (when Part B is implemented)

1. `track_list.cpp` — `relayout`: drop trailing reserve, insert
   spacer before anchor (Duration -> Format -> none);
   `resize_column_to_px` avail aligned; `like_button_rect` new
   formula (fallback = today's right edge). `paint_like_button`
   unchanged; folder chevron follows the rect.
2. `playlist_sidebar.cpp` — mirror in `relayout` and
   `resize_column_to_px` (anchor `FCOL_DURATION` -> `FCOL_FORMAT`),
   `full_like_rect` new formula. Compact mode: reserve
   `check_sz + 6px` before the duration rect unconditionally, paint
   `+` on hover / check when liked at that anchor, and extend
   `like_button_row_at` to compact mode using the same rect.
3. `main_window.cpp` — click sites unchanged (`+` adds, `✓` opens
   picker); they inherit the new rect through
   `TrackList::like_button_row_at` / `PlaylistSidebar` hit-testing.
   Queue-row icon clicks route through the same handlers as today
   (extend to compact rows). Double-click guard and hand cursor
   already key off these hit tests — verify, do not change.
4. `app.cpp/.h` — no changes. No tooltip code anywhere.
5. Docs in the same task: UI contract §4 (fixed anchor before
   Duration replaces "far right strip"; compact sidebar included)
   and §9 measures; `lightmusic-ux-regression` cases 8-9 updated to
   assert the anchor in main, Player full and compact; `docs/memory.md`
   entry at close.

### B.4 Edge cases (Liked)

- Narrow window (min 960x520): spacer comes out of flexible columns;
  no column may collapse to 1-2 chars (existing minimums rule).
- Duration hidden by preset/user: Format anchor or right-edge
  fallback; folder chevron must not jump between listings.
- Hover row->icon must not flicker (same `hover_row_`).
- Double-click ON the icon: existing guard blocks play; a slow
  double-click is two clicks (`+` adds once, second click lands on
  `✓` and opens the picker) — that is today's semantics too; verify
  it still behaves that way at the new anchor, do not redesign.
- Zoom 90-110% / DPI: box, gap and spacer all via `sy()`; check the
  glyph size at 110% (icon font does not scale with zoom today).
- Unliking (via picker/menu) the hovered row removes the row that
  frame in the Liked view: hover must reset cleanly.
- Pending-theme queue rows and radio rows keep today's behavior
  (pending rows never liked-paint clickable; radio toggles Liked
  Radios through the same `+`/picker paths).

---

## Part A — Groups in main and queue (SECOND)

One grouping criterion, consumed by both surfaces. Neither surface
reorders: main keeps its sort, the queue keeps playback order.

### A.1 How it works today (evidence, re-verified)

- Shared core exists: `track_section_for_track()` /
  `build_track_sections()` (`src\core\sections.h/.cpp`). Key today:
  parent folder wins (`f:<path>`, disc segment folded away by
  `smart_effective_fields` options); folderless/stream tracks key by
  effective artist + album. Label = that track's own
  `<artist> - <album>`, else album, else folder leaf, else
  `Unknown album` (`sections.cpp:40-56`). Adjacent runs group by key
  change (`build_track_sections`, `sections.cpp:60-77`).
- Main: sections only in Folder view (non-Explorer) plus one
  radio-group header (`MainWindow::current_track_sections()`,
  `main_window.cpp:1055-1124`). The Folder loop overwrites the label
  with the folder leaf (`main_window.cpp:1107-1112`) even when tags
  exist. All Tracks, saved playlists, SmartArtist/Genre, YouTube,
  RadioSearch and interactive Explorer have no headers.
- Queue: `sync_rows()` (`playlist_sidebar.cpp:586-664`) groups
  adjacent rows with `track_section_for_track(*track)` called with
  default options (no roots, so no folder fallback), then applies a
  visibility heuristic: headers for 1 group, or >=2 groups when
  `groups*2 <= n` or `groups <= 8` (`playlist_sidebar.cpp:630-632`).
- Queue numbering is already continuous queue position, pending rows
  continue it (`playlist_sidebar.cpp:1054-1056`) — requirement met;
  needs only a regression test.
- Queue title `Queue · <origin>` comes from the persisted origin
  (`App::queue_header_title()`, `app.cpp:2118-2123`), pushed to the
  sidebar right before `sync_rows` (`main_window.cpp:816-817`), so
  `sync_rows` can read it. Today a single-group queue still shows
  its group header even when it repeats the origin name.
- Compilations today: same folder = one group keyed by folder, but
  the label is the first track's artist (a guest can win). Streams /
  folderless V.A. tracks split per-track by artist+album key, and
  `VA` is not unified with `Various Artists` in `sections.*` (only
  the smart-views key does that). Radio queue tracks preset
  `album = group name` (`app.cpp:4152-4161`) — preserve.

### A.2 Proposed criterion (decided items marked)

Extend the shared builder in `sections.*` (run-based, over the
already-ordered tracks) and consume it from both surfaces. Two passes
over adjacent runs:

1. **Album identity:** canonical album key (existing folder key for
   foldered tracks; effective artist+album for folderless/streams).
   Adjacent runs of the same album + same album-artist merge even
   across folders. Adjacent same-album runs with DIFFERENT explicit
   album-artists stay split (homonyms); missing album-artist never
   splits — it inherits the run winner. Disc-segment folders already
   fold via options; keep.
2. **Album artist by vote:** canonical `eff.album_artist` values in
   the run (Unknown ignored unless all are Unknown); `VA`/`V.A.`/
   `Various Artists`/`Compilation` collapse to one value via
   `smart_view_artist_key`. Display variant = majority (reuse
   smart-views voting). Fallbacks: vote per-track artist; then
   grandparent folder (needs roots); then Unknown (album-only label).
3. **DECIDED — compilations without explicit album-artist:** when no
   track in the run carries a real (non-blank, non-VA) album-artist,
   count distinct canonical per-track artists (blank artists
   ignored). **>=3 distinct AND none above 50% of the counted tracks
   -> album-artist label is `Various Artists`.** Otherwise the
   majority/dominant artist labels the run (never first-track guest
   by default — vote decides). 2 distinct artists never trigger VA.
4. **Label:** `<album-artist> - <album>`; folder leaf when the album
   is unknown; `Unknown album` last resort (current behavior).
5. **Scope (proposal, unchanged):** headers only where they exist
   today (main Folder view; queue compact + Player full). Out of
   scope: interactive Explorer, SmartAlbum (single album, `#` = tag
   track number, no header), the radio-group header. Extending to
   All Tracks/playlists only if requested later.

Main: replace the manual loop + folder-leaf override with the core
builder over visible rows (pointers, no Track copies; keep the
`view_revision` cache). No `TrackList` API change.
Queue: same builder via `QueueRowModel`; pass roots/`SmartViewOptions`
from App so folder fallback matches main; keep the visibility
heuristic and the headerless radio pending section.

### A.3 Queue: hide the single-group title only when it matches the origin (DECIDED)

- Numbering: already continuous queue position. No functional
  change; add a regression test ("never restarts per group, never
  uses `track_no`").
- **Suppression (decided: match-only):** with exactly 1 group, emit
  no group header only when the group's label matches the known
  origin title (the part after `Queue · ` in `queue_header_title()`),
  compared folded (case/diacritic-insensitive, same folding as
  section keys). Bare `Queue` (no origin), a mismatched origin, or
  2+ groups -> headers behave as today (subject to the existing
  heuristic). Rationale: a stale origin after manual adds must not
  hide the only context clue.
- Docs in the same task: UI contract §6 (queue header + single-group
  suppression rule) and §9 if a measure changes (none expected);
  regression cases for the three suppression outcomes.

### A.4 / A.5 — OUT OF SCOPE (explicitly dropped)

- A.4 sticky group title on scroll: NOT in this plan iteration.
- A.5 "go to playing" button: NOT in this plan iteration.
No sticky band, no header button, no new hit-test surface. (Previous
drafts of these sections are removed by this update; revisit only on
a new explicit request.)

### A.6 Edge cases (groups)

No album + no folder -> current fallback / no header in queue (avoid
`Unknown album` noise per track). Empty album + folder -> folder-leaf
label (today). Multi-disc folders -> one group. Non-adjacent same
album -> repeated headers per run (accepted; do not re-sort).
Compilation with exactly 3 artists but one at 60% -> dominant artist,
not VA. Compilation where blanks would inflate the denominator ->
blanks excluded from the 50% share. VA-spelled album-artist mixed
with a real one -> real one wins the vote (VA counts as its own
canonical value, not as "missing"). SmartAlbum untouched. Radio
pending zone stays headerless; numbering continues. First row =
header at scroll top unchanged.

---

## Order of implementation

1. **Part B** (move only): `track_list.*`, `playlist_sidebar.*`,
   (click routing only if compact needs it) + UI contract §4/§9 and
   regression cases 8-9. Own build + visual gate; own commit/doc entry.
2. **Part A**: `sections.*`, `smart_views.cpp` (shared voting),
   `main_window.cpp/.h`, `playlist_sidebar.*`, maybe `app.h/.cpp`
   (expose roots to the queue; `row_number`/origin untouched), tests
   in `test_core.cpp` (+ `test_smart_views.cpp` if voting moves).
   Own build + visual gate; own commit/doc entry.
No changes to Track model, tag cache, tags, settings or session in
either part.

## Verification (phase 2, parent session only, per part)

Pure tests (Part A, `test_sections()`): V.A. compilation in one
folder with VA/Various album-artist -> 1 span labelled
`Various Artists - <Album>`; no album-artist, 3+ artists none >50%
-> `Various Artists`; 3 artists with one at 60% -> dominant label;
2 artists -> dominant label (never VA); album-artist missing on some
tracks -> stable voted label, never the first guest; adjacent
homonyms with different explicit album-artists -> 2 spans; no
album + folder -> leaf label; no folder/album -> fallback;
Disc1/Disc2 adjacent -> 1 span; same album non-adjacent -> 2 spans.

Manual/visual matrix (Part B): main + Player full + compact queue —
icon anchored before Duration at default, minimum and maximized
widths; empty reserve visible without icon; titles ellipsis before
the space; `+` adds, `✓` opens picker, at the new anchor in all
three surfaces; click on icon selects/plays nothing; double-click on
icon does not skip tracks; `youtube_mode==2` exception intact;
toggle persistence across restart unchanged; Explorer folder chevron
sits at the anchor without jumping between listings. Capture per
surface; light + dark.

Manual/visual matrix (Part A): main Folder (V.A. folder shows one
correct header; long list keeps `#` continuous; Explorer/SmartAlbum
unchanged); queue (multi-album continuous `#`; 1 group + matching
origin -> no header; 1 group + bare Queue -> header; 1 group +
mismatched origin -> header; 2+ groups unaffected; radio pending
section unchanged).

Gate per part: `scripts\build.bat` -> `TEST_OK` + `BUILD_OK`,
install to `%ProgramFiles%\LightMusic` hash-verified, no capture ->
reported as not visually verified.
