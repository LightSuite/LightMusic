# LightMusic — Main navigation: history (←/→) + breadcrumb

Source spec: user dictation (2026-12-27). First review how ↑ and each
breadcrumb segment navigate today in Local, Radio and YouTube, show
this plan, and change no code until the user's "dale".

## Audit: how it navigates today

The ↑ button (`rc_up_`, pane header) always jumps to segment
`size-2` of the current breadcrumb — but what that segment *does*
differs per view, and only in Local does every ancestor actually
list children in main:

| View | Breadcrumb today | Segment click today | ↑ (size-2) today |
|---|---|---|---|
| Folder (Library) | `[root, …subfolders]` | Opens that folder level (listing) | Parent folder |
| Explorer | `[root, …subfolders]` | Sets explorer folder | Parent folder (Backspace too) |
| Saved playlist | `[Playlists, <name>]` | `Playlists` → All Tracks (no playlist list exists) | All Tracks |
| Smart list | `[Library, Artists]` | `Library` → All Tracks | All Tracks |
| Smart group | `[Library, Artists, <name>]` | `Library` → All Tracks, `Artists` → group list | Group list |
| Radio catalog | `[Radio, LightMusic Radios]` | `Radio` → catalog (already there) | Catalog (stays) |
| Radio group | `[Radio, LIGHTMUSIC RADIO FAVS, <group>]` | `Radio` → catalog; `FAVS` → catalog + reveal in sidebar; group reveals only | Catalog + reveal (main jumps to full catalog!) |
| Radio user | `[Radio, Liked Radios]` | `Radio` → catalog | Catalog |
| Radio search | `[Radio, Search results]` | `Radio` → catalog | Catalog |
| YT playlist (saved) | `[YouTube[: q], <playlist>]` | Segment 0 → preserved search / blank search; playlist = current | The search (or blank search) |
| YT playlist (FAVS) | `[YouTube, LIGHTMUSIC YOUTUBE FAVS, <group>, <playlist>]` | `YouTube` → blank search; FAVS/group/playlist only reveal in sidebar — **main does not move** | Group segment → reveal only, main stays |
| YT preview | `[YouTube: q, <playlist>]` | Segment 0 → search restore | Search |
| YT search | `[YouTube: q]` (single) | Current only | Disabled |
| All Tracks | `[All Tracks]` (single) | Current only | Disabled |

Inconsistencies to fix: the `Radio`/`YouTube` prefix repeats the tab;
YT FAVS and Radio FAVS segments only reveal in the sidebar instead
of listing children in main; ↑ lands in different places depending
on the view (parent folder, group list, full catalog, blank search);
there is no way back/forward across `search → playlist → song →
playlist → search`.

Keyboard/mouse today: plain ←/→ seek ±5s (caret when the search box
is focused); Alt+←/→ unbound; no XBUTTON handling; Backspace in
Explorer goes up one folder.

## Target: one history + section breadcrumbs

### History (replaces the ↑ button with ← →)

- [x] One back/forward stack for the whole app, owned by
      `MainWindow`: ← returns to the last viewed view, switching
      tabs if needed; → goes forward. Buttons replace `rc_up_` in
      the pane header (same ghost-button paint, disabled-gray at
      the stack ends).
- [x] Entries are views only: playlist, folder, artist/album/genre
      group and group list, radio catalog/group/user, each
      *confirmed* search (Enter), YouTube playlist/preview/search,
      Explorer folder visits, collection lists (below). Selections,
      scroll and playback never create entries.
- [x] Entry = `TabViewMemory` snapshot (already captured by App on
      every `switch_view`) + main-list UI state (first row, selected
      rows, focus, anchor). The outgoing entry's UI state is saved
      when leaving it; restoring applies it after the view opens.
      Restore never touches playback or the queue.
- [x] Push hook: `MainWindow::on_view_changed` compares the new
      captured view against the current entry via a new core
      equality helper (`tab_view_equal` in `tab_memory.h`, comparing
      kind + key fields incl. explorer folder and preview identity);
      different → truncate forward stack and push. Back/forward
      navigation sets a suppression flag so the restore itself does
      not push. Searches pushed at Enter (the view switch), not when
      results land; live local filtering never pushes (same memory).
- [x] Gone views are skipped: restoring an entry whose target no
      longer exists (deleted playlist/folder/group, empty search)
      drops it and continues in the same direction.
- [x] Shortcuts: Alt+← / Alt+→ (intercepted before the seek cases;
      plain ←/→ keep seek/caret behavior) and mouse side buttons
      (`WM_XBUTTONDOWN`: XBUTTON1 back, XBUTTON2 forward). Explorer
      Backspace keeps its folder-up shortcut (not in spec scope).
- [x] History cap: 100 entries (forward truncated on new entries).

### Breadcrumb (same in all three tabs)

- [x] No leading `Radio` / `YouTube` segment — the tab already says
      it. Chains start at the sidebar section and end at the
      current view:
      - Local: `[All Tracks]`; Folder/Explorer `[<root>, …path]`
        (unchanged); Saved playlist `[Playlists, <name>]`;
        Smart list `[Library, Artists]`; Smart group
        `[Library, Artists, <name>]` (already the case).
      - Radio: catalog `[LightMusic Radios]`; group
        `[Countries, Argentina]` / `[Categories, Jazz]` (by the
        existing country split); liked `[My Radios, Liked Radios]`;
        search `[Recent, <query>]`.
      - YouTube: saved playlist `[My YouTube, <title>]`; FAVS
        playlist `[LIGHTMUSIC FAVS, POP, 2000s Pop Hits]`;
        preview `[Recent, <query>, <title>]`; search
        `[Recent, <query>]`.
- [x] Every earlier segment is clickable and lists its children in
      main, like a Local folder: `Pop` shows its playlists,
      `Argentina` its stations (the existing radio group view),
      `LIGHTMUSIC FAVS` the group list, `Playlists` the saved
      playlists, `My YouTube` the saved YouTube playlists,
      `Recent` the recent searches, `Countries` the country list,
      `Categories` the category list.
- [x] Segment clicks for `Library`, folder roots/subfolders and
      `Artists` keep today’s behavior (All Tracks / folder listing
      / group list).

### Collection lists in main (the child listings above)

- [x] Generalize the smart group-list surface into one collection
      list mode: App builds `CollectionEntry{title, subtitle,
      glyph/art, count, action}` rows per list kind; TrackList
      paints them with the existing two-line row (32×32 tile).
      Kinds: smart groups (existing SmartList, folds into this),
      favorites groups, one favorite group's playlists, saved
      YouTube playlists, saved local playlists, radio countries,
      radio categories, recent searches (YouTube merged / radio).
- [x] Row actions: 1-click opens the child (group, playlist,
      station group, search), double-click plays it where playing
      makes sense (playlists/groups), right-click reuses today’s
      menus (saved/YouTube playlist, smart group, recent search;
      radio groups have no menu). Breadcrumbs for list views end at
      the section segment itself.
- [x] `open_breadcrumb_segment` is rewritten around the new chains:
      section segments route to collection lists, intermediate
      segments (query, group) route to their views, the last
      segment stays current. The old reveal-only FAVS/Radio segment
      behavior goes away (sidebar reveal still happens via
      `ensure_visible` on the restored selection).

## Implementation steps (when executed)

- [x] Core: `tab_view_equal` + tests (equality per kind, explorer
      folder sensitivity, preview identity).
- [x] App: expose capture/restore of `TabViewMemory` publicly;
      `CollectionList` view kind + entry building in
      `recompute_view`; `open_collection_list(kind, param)`;
      breadcrumb chains rewritten per the table above.
- [x] TrackList: generalize smart-list mode to collection entries
      (title/subtitle/count/art-or-glyph) without changing row
      height or column behavior elsewhere.
- [x] MainWindow: history stacks + push/restore/skip logic in
      `on_view_changed`; ←/→ buttons replacing `rc_up_` (layout,
      paint disabled states, hit ids); Alt+←/→ and XBUTTON
      handling; segment-click routing for the new chains;
      collection-row click/double-click/right-click dispatch.
- [x] Docs (`AGENTS.md` navigation/breadcrumb lines, `memory.md`
      entry) in the same change.

## Verification (phase-2 delivery gate)

- [x] `scripts\build.bat` → `TEST_OK` + `BUILD_OK`, install and
      relaunch hash-verified. Core tests for equality/dedupe and
      restore decisions.
- [ ] User live matrix (no screenshots/tests by the agent):
      search → playlist → song → back ×2 → forward; tab switches
      interleaved with history; Pop/Argentina/Playlists/My YouTube/
      Recent segments listing children in main; Alt+←/→ and side
      buttons; disabled ends; playback/queue untouched by history;
      deleted-view entries skipped.

## Open points for the "dale" (defaults chosen above)

1. Preview chain `[Recent, <query>, <title>]`: the query segment
   restores that search's results; `Recent` lists recent searches.
   If the search is no longer in the stored history, the segment
   still restores by re-running/cached query when possible.
2. Radio catalog chain stays the single `[LightMusic Radios]`
   segment (the catalog mixes countries and categories, so no
   single section owns it).
3. Explorer Backspace keeps folder-up; the ↑ *button* is replaced
   by ←/→ everywhere, Explorer included (folder visits are history
   entries via the explorer snapshot fields).
