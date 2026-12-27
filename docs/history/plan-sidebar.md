# LightMusic — Sidebar: one scheme for all three tabs

Source spec: Claude's closed decisions (own stuff on top, catalog at
the bottom; no mother headers; two visual styles only). This plan
changes no behavior until the user says "dale". Show this plan first
and wait for the "dale".

Commit order: the user first tests and commits the functional
menu/pending-queue work on `feat/menu-standardization`; only then
comes the "dale" for this sidebar restructure, which lands as its
own commit after it. Plan files stay uncommitted.

## Target structure

LOCAL

- LIBRARY: All Tracks, Liked Songs, Artists, Albums, Genres
- PLAYLISTS (+)
- MUSIC FOLDERS (+)

RADIO

- MY RADIOS (+): Liked Radios and own stations
- RECENT (×): recent radio searches, max 5
- COUNTRIES: Argentina, USA, …
- CATEGORIES: 00s, iHeart, Jazz, …

YOUTUBE

- MY YOUTUBE (+): Liked Songs and saved playlists
- RECENT (×): song and playlist searches together, distinct icons,
  max 5
- LIGHTMUSIC FAVS: MTV, TATW, …

## Visual rules

- [x] No mother headers: LIBRARY becomes a plain section; RADIOS,
      YOUTUBE and SMART VIEWS disappear (flags, hit kinds and paint
      cases removed).
- [x] Only two styles: section (uppercase, gray, small) and row.
      The mother/sub/sub-sub ladder (12px semibold mothers, +44/+60
      indents, `Row::indent`) is gone.
- [x] Folders, countries and categories are chevron rows without
      forced uppercase (names as-is: `Argentina`, `00s`, `iHeart`).
- [x] Indent: rows at 16px, children at 32px. A child is never
      further out than its parent (today's smart finals sit left of
      their sub-header label — that class of bug must be impossible
      by construction: child indent = parent indent + 16).
- [x] One row height for every sidebar row: 40 logical px (section
      headers included); 16px gaps only between sections; no lines
      (the radio country/genre separator row goes away).
- [x] Final rows carry a 32×32 cover or icon: playlist/group artwork
      where available, otherwise the row glyph centered in a 32×32
      tile — square-cropped from the decoded edge (1:1 blit, rounded
      clip), never stretched, like the main-list thumbnails today.

## `src/ui/source_sidebar.cpp` — rebuild by tab

- [x] LOCAL: LIBRARY is a plain section (no chevron, no collapse)
      holding All Tracks, Liked Songs, then Artists / Albums /
      Genres as plain rows. SMART VIEWS container and the
      ARTISTS/ALBUMS/GENRES sub-headers with inline group rows are
      deleted. PLAYLISTS and MUSIC FOLDERS stay as today (chevron
      collapse, `+` actions, folder tree with children at +16).
- [x] RADIO: RADIOS mother deleted. MY RADIOS (new section header,
      `+` = add-station prompt, moved from the FAVS header) holds the
      Liked Radios row (see Decisions). RECENT (`×` clears after
      confirmation) shows the recent radio searches, max 5.
      LIGHTMUSIC RADIO FAVS is
      split in two at the existing country split
      (`separator_after` from the sync): COUNTRIES and CATEGORIES
      section headers, each group a chevron row (mixed-case name),
      each station a child row at +16. Catalog order unchanged
      (countries first: ar/us/de/nl/ru/uk).
- [x] YOUTUBE: YOUTUBE mother and MY YOUTUBE sub-header deleted.
      MY YOUTUBE (`+` add menu as today) holds Liked Songs first,
      then the saved (non-FAVS) playlists directly — the
      LIKED PLAYLISTS sub-header goes away. RECENT (new merged
      section, `×` clears both histories after confirmation) shows
      recent song + playlist searches together, max 5 shown, song
      rows with the music-note icon and playlist rows with the
      queue glyph, ordered by stored timestamp (see Decisions).
      LIGHTMUSIC FAVS moves to the bottom: section
      header plus MTV/TATW/… chevron rows, playlists as children.
- [x] Paint/hit for the removed kinds updated everywhere the ladder
      touched (`SidebarSection`, `SidebarHit`, chevron thresholds,
      `activate`/`ensure_visible` paths in `main_window.cpp`).

## Behavior

- [x] Artists / Albums / Genres open the group list in main, not in
      the sidebar: a new main group-list view (one row per
      `smart_groups()` entry: 32×32 tile/art, bold name — album
      artist as subtitle for Albums — and track count at right;
      Genres display mapped names, see below). Single click opens
      the group (`open_smart_group` as today), double-click plays
      the group, right-click gets today’s smart-group menu (Play,
      Add to Queue, Add to Playlist ▸, Share ▸ Reveal). No such main
      view exists today (`open_smart_group` requires a concrete
      group) — this is new TrackList/App surface, modeled on the
      Explorer folder rows. Breadcrumb: `Library > Artists > Korn`
      (Albums/Genres likewise; up from a group lands on its list).
- [x] Genre display names: numeric genre codes map to names —
      `(17)` = Rock, `(31)` = Trance. No code table exists today;
      add the ID3v1 genre table (display only, fallback shows the
      raw code) in core with tests for mapped and unmapped codes.
      Grouping/sorting keys stay unchanged.
- [x] Remember what is open/closed in each tab: expansion flags are
      per-section in-memory members and already survive tab switches;
      give COUNTRIES / CATEGORIES their own header flags in the same
      pattern (no config persistence in this change).
- [x] Right-click MUSIC FOLDERS, COUNTRIES, CATEGORIES and
      LIGHTMUSIC FAVS: menu with only Expand All / Collapse All,
      scoped to that subtree (folders: roots fold + batch prune, as
      collapse-all does today; countries/categories: their groups;
      FAVS: its six groups). This replaces the mother-header menu;
      these four headers are the only headers with a menu, and
      right-click still never folds by itself. The `+` hit rects keep
      winning over the header hit, as today.
- [x] RECENT ordering schema (see Decisions item 3): optional
      timestamp field on stored entries, backward-compatible parse,
      stamped pushes, merged display capped at 5 with the legacy
      tail last; core tests for parse/round-trip/order.
- [x] Everything else unchanged: selection/marquee/multi-select,
      drag reorder + grips, playing markers, breadcrumbs/reveals
      (`expand_youtube_favs_group`, `expand_radio_group`,
      `ensure_visible`), last-search open/clear semantics aside from
      the merged RECENT display.

## Fix aparte (same commit or its own, your call)

- [x] "Go to" / "Share": drop the "▸" from the submenu label text
      (the themed menu already paints its own submenu arrow, so it
      shows twice). All `Go to ▸` / `Share ▸` spec labels in
      `main_window.cpp` become `Go to` / `Share`.

## Docs (same change, per repo rules)

- [x] `AGENTS.md`: sidebar architecture bullet and hierarchy
      paragraph rewritten to the two-style scheme (remove the
      mother ladder and mother right-click text; state the four
      menu headers exception).
- [x] `docs/memory.md`: newest entry summarizing the restructure.

## Verification (phase-2 delivery gate)

- [x] `scripts\build.bat` → `TEST_OK` + `BUILD_OK`, then install and
      relaunch the installed copy, hash-verified.
- [ ] Screenshots (light + dark if practical): all three tabs,
      expanded and collapsed states, min width 960 sidebar narrow.
- [ ] Live matrix (user present): Artists/Albums/Genres open the
      group list in main (name + count, mapped genre names);
      1-click opens the group, double-click plays it, right-click
      shows the smart-group menu; breadcrumb
      `Library > Artists > Korn` with working up-navigation;
      per-tab expansion remembered across switches; the four header
      menus Expand/Collapse their subtree only; RECENT shows ≤5
      entries newest-first with legacy (untimestamped) entries after
      the stamped ones in their stored order, distinct icons, and ×
      clears both lists; 40px rows with undeformed 32×32 cover/icon;
      menus/clicks otherwise unchanged; Go to/Share without double
      arrow.
- [ ] Not verified live, stated plainly at delivery.

## Decisions (user, 2026-12-27 — supersede the open points)

1. Artists/Albums/Genres: main shows the group list as rows (name +
   count), not all tracks sectioned. 1-click opens the group
   (`open_smart_group`), double-click plays it, right-click = the
   smart-group menu. Breadcrumb `Library > Artists > Korn`.
   Genres display mapped names (`(17)` = Rock, `(31)` = Trance).
2. RECENT in Radio: yes — between MY RADIOS and COUNTRIES, max 5.
3. RECENT order: no interleaving (that would not be "recent").
   Store an optional timestamp per entry, backward compatible with
   what is already saved: entries gain a trailing tab-separated
   unix field (`[label\t]query[\t<unix>]`; plain and
   `label\tquery` legacy forms parse unchanged). New searches are
   stamped at push time (App passes the clock; core stays pure via
   an explicit timestamp parameter). Display merges songs +
   playlists by timestamp descending; legacy untimestamped searches
   go after all stamped ones, keeping their stored order within
   each list (songs block, then playlists block). Radio RECENT is a
   single list (already newest-first) capped at 5 for display.
   Tests: legacy parse (plain + renamed), stamped round-trip,
   merged order with legacy tail, label preservation on re-push.
4. Rows: confirmed 40px rows with a 32×32 cover/icon, cropped
   square, never deformed.

Still open (default stands unless changed at the dale):

- MY RADIOS rows: single Liked Radios row (as today) under the
  renamed header with `+`; one row per own station would duplicate
  that list view, so it is not planned unless asked.
