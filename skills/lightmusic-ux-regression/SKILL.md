---
name: lightmusic-ux-regression
description: LightMusic regression cases only. Each case cites the UX contract in lightmusic-ui; no rules live here. Load before verifying playback context, liked actions, search/save, playlists, drag, header actions, artwork or row states.
---

# LightMusic UX Regression - Cases

Rules: `skills\lightmusic-ui\SKILL.md` (UI §n); invariants:
`lightmusic-engineering`. Execution method: canonical elevated QA in
`windows_tools\AGENTS.md` + UI §12 gate; phase 1 stops at build/tests
and reports the matrix as not verified live.

Preconditions per run: back up mutated user files
(`youtube_playlists.txt`, playlists dir, `config.ini`, liked state,
drag order, session) and restore them afterwards.

## Playback context (UI §3)

1. Library: single play -> queue count 1; Ctrl-select several ->
   queue = selection only; Enter, double-click and context Play agree.
2. Double-click a row inside a multi-selection -> selection preserved,
   queue = selection (not collapsed, not whole list).
3. YouTube song search: play one result -> queue count 1.
4. Saved local playlist + YouTube playlist (saved and preview): play
   one row -> queue = whole playlist, current = clicked; multi ->
   selected only.
5. YouTube playlist search: double-click -> preview opens, nothing
   saved (no sidebar entry) until Save Playlist in the queue header.
6. Radio search: play -> queue = that single station. Radio catalog/
   group: play -> queue = visible group; Next/Prev walk it; a
   queue-row jump keeps radio state; Stop keeps the list displayed.
7. Explorer: file row plays the file; folder row enters the folder;
   with `explorer_view=0` Library is untouched.

## Row actions and menus (UI §4, §5)

8. Hover `+` adds to Liked Songs (radio: Liked Radios); the check
   appears at the same fixed anchor (§4/§9) in Library, playlists,
   Player queue and right sidebar.
9. Clicking the check opens the picker; toggle several playlists and
   Done -> membership applied at once (track in several lists, or
   removed from several).
10. Right-click liked track (text and album art, queue, transport
    menus) -> `Remove from Liked Songs`; unliked -> `Add to...`.
    Player chip label swaps `Add to Liked Songs`/`Liked` and its
    picker opens above-right of the chip.
11. YouTube playlist search: `+` on several results saves each without
    leaving results; each flips to check; check opens the saved
    playlist; unsaved rows show `Save Playlist` in the menu; no
    playlist URL ever lands in Liked Songs/user_radios.
12. Preview save from the right queue header (left of Clear); saved
    YouTube Rename/Remove only in the sidebar menu; no pane-header
    Rename/Delete for YouTube playlists.

## Sidebar, drag, batches (UI §2)

13. Local + YouTube tabs, short list and scrolling list: grip visible,
    insertion line paints at every drop position (incl. no-scrollbar
    tab), cursor `IDC_SIZEALL`, reorder persists; restore test order.
14. Playlist batch: Ctrl-toggle + Shift-range over visible rows
    (hidden FAVS rows not swept), Liked Songs skipped, tinted count
    == menu/Delete count, one confirmation removes all selected.
15. Folder batch: hold-drag range, Ctrl (seeded from open folder),
    Shift range; `Play N Folders` queues the deduplicated union;
    short click still opens the single folder.
16. Expand/Collapse All only on MUSIC FOLDERS / COUNTRIES /
    CATEGORIES / LIGHTMUSIC FAVS header menus; right-click elsewhere
    never folds, navigates or plays.

## Markers, rows, artwork (UI §2, §9)

17. Playing row: accent title + rail + EQ beside `#`; paused: EQ
    frozen; stopped: number only. Section headers: band + top border,
    no rail. Rail/EQ alignment matches between list and queue.
18. Selected fill clearly stronger than hover; marquee border-only
    while held, single tint per row, gone on release.
19. Artwork edge-to-edge, no halo/ring on alternate/hover/selected
    rows; covers sharp at varied embedded sizes; Player cover
    center-cropped square, no bands.
20. Sidebar marker (UI §2, F1''): NO icon glyph/EQ bars on the playing
    source or queue origin; the marked row uses accent label + subtle
    accent-tinted background + 3px left accent rail with its leading
    cover/icon untouched (collapsed section header: accent label + tinted
    background, no label shift); a selected row uses the main-list neutral
    gray background (selected wins the background; label stays accent when
    also marked); NO right-edge glyph and no label overlap at minimum
    sidebar width (160 logical); present after restart, absent when not
    marked; header reads `Queue · <origin>`.
20b. Options gear (UI §1/§9, F4): never in the caption bar; Library =
    far right of the toolbar strip, Player = far right of the queue
    header with Clear shifted left; no overlap with search field,
    window controls or queue Clear, at default and minimum sizes; opens
    Options in both modes.
20c. `Go to song` (UI §5, F5): one literal label (no playlist / station /
    collection variants) in now-playing (transport + Player art),
    playlist-view track row and queue row menus for local/radio/YouTube;
    restores the origin view, selects + scrolls the playing row, and
    marks the origin row in the sidebar selecting it and centering it in
    the sidebar viewport (fully visible; skipped gracefully when the
    origin has no sidebar row); hidden when no resolvable origin (empty
    queue, deleted origin playlist, stale radio/YouTube search query,
    origin playlist deleted).

## Queue, radio pending, navigation (UI §6, §7)

21. Enqueue/Play-Next themes during radio -> pending list shown under
    "Up Next (starts with Next)", station keeps playing; Next starts
    themes, Prev walks stations; playing a theme/station or Stop/
    Clear discards pending.
22. Back/forward (buttons, Alt+arrows, side buttons) restores views
    with scroll/selection, skips dead views, playback/queue untouched.
    Breadcrumb segments list children in main.
23. Tab switch away and back restores each tab's last view with
    results; first visit shows the tab default, never blank main.

## Columns, search, theme, dialogs (UI §8, §10, §11)

24. Every table: drag-resize a border, toggle columns via header menu,
    reflow correct, values persist in `config.ini` after restart;
    last visible column cannot be hidden.
25. Search lifecycle per source: running indicator, preview/play
    without saving, explicit save, rename/delete with confirm,
    empty/error states; YouTube default kind is Songs and the
    segmented switch re-runs the same query.
26. Theme: Options > Appearance > Theme — System follows Windows
    (change OS theme, app follows), Light/Dark force and persist
    across restart; accent stays the Windows accent.
27. Shared dialogs: long prefilled prompt name shows full text (not
    scrolled to tail); New Playlist uses placeholder label; empty name
    disables action and shows error under field; destructive confirm
    starts on Cancel; Enter/Esc/Tab/close X work; no app flash on open/
    close; clicks outside do not close.
28. Player workspace wide and stacked (narrow per UI §9 "Player
    switch" row): no decorative
    circles/glows, queue toggle hidden, caption switch gap respected,
    Liked chip picker placement correct in both layouts.
