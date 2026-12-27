# LightMusic — Main / queue / Player / Explorer adjustments

Source spec: user dictation (2026-12-27), on top of the sidebar
rework (`plan-sidebar.md`). This file is the checklist; execution
waits for the user's "dale" except where noted as already done.
Plan files stay uncommitted; fixes land uncommitted for the user to
feel first, then commit separately.

## Queue panel + Player mode

- [x] Header reads `Queue · <origin name>` (playlist, folder, album,
      radio group, …). No origin (or empty queue): just `Queue`.
- [x] Bug hunt — name seen as "2000s Pop Hits", later only "Queue"
      with the same queue loaded. Causes found in code:
      1. `play_tracks()` clears `queue_title_` and never sets it, so
         every Play path through it (folder/smart menu Play,
         drag-drop onto an empty queue, Play Next into an empty
         queue) drops the name while keeping the same tracks.
      2. Session restore never restored `queue_title_` either.
      3. `start_pending_theme_queue()` clears it when pending
         themes take over.
      Fix direction: stop deriving the header from the transient
      `queue_title_`. Store the origin display title at queue-origin
      capture time (derived from the origin view: playlist name,
      folder leaf, smart group title, radio group name, …) and
      compose the header from the origin while the queue is loaded.
      The name then lasts exactly as long as the queue — across tab
      switches, mode switches and restarts (origin title is already
      persisted in the session header keys).
- [x] Player mode: hide the Album line when it is the (synthetic)
      playlist title of a YouTube track; below the artist show
      `From: <origin>` instead of that synthetic album.
- [x] Player cover: square crop, centered, no side bands.
      `CoverArt::paint` currently fit-scales centered (letterbox);
      switch the Player cover surface to cover-fit (max scale,
      center-cropped source) inside the rounded clip.

## Main Local

- [x] `#` numbering: in All Tracks and mixed lists it is the
      position in the list, not the album track number; inside an
      album it is the track number. Today `App::row_number` returns
      the tag `track_no` whenever present, everywhere. Scope the
      tag number to album contexts (smart album view, folder view
      of a single album folder) and use position elsewhere.

## Explorer

- [x] While listing folders (no file entries in the current listing,
      top level included), hide Album, Duration, Format, Bitrate
      and Size — leave name and Path. Entering a folder that has
      tracks brings the columns back. No saved-format changes.

## Main Radio

- [x] The format shows twice (under the station name and in the
      Format column). Drop the subtitle in radio mode; keep only
      the Format column.

## Already done (this turn, before the "dale")

- [x] Question 1 confirmed and fixed: a tab never visited in this
      session whose queue originated there (the session-restore
      case) had no captured origin, so it showed the tab default.
      The queue origin is now persisted in `session.dat` as
      optional header keys (`origin_*`, ignored by older builds,
      absent in older files); restore re-applies origin + title.
      First visit with an origin shows that collection; without
      either, the tab default — never a blank main.

## Status: sidebar rework (plan-sidebar.md)

Done and installed (commits `77dec9c` + `34a27fc` + `36a19a1` on
`feat/menu-standardization`):

- [x] One scheme for all tabs: plain section headers, 40px rows,
      32x32 cover/icon tiles, 16px section gaps, no lines, no
      mothers, no SMART VIEWS container.
- [x] LOCAL library rows, Artists/Albums/Genres opening the main
      group list (name + count, mapped genre names), breadcrumb
      `Library > Artists > Korn`.
- [x] RADIO split into MY RADIOS / RECENT / COUNTRIES / CATEGORIES.
- [x] YOUTUBE reshaped to MY YOUTUBE / merged RECENT (timestamped,
      legacy tail, max 5) / LIGHTMUSIC FAVS last.
- [x] Right-click Expand/Collapse All on MUSIC FOLDERS, COUNTRIES,
      CATEGORIES, LIGHTMUSIC FAVS only.
- [x] "Go to"/"Share" without the duplicated submenu arrow.

Still missing (verification only, by user's own testing):

- [ ] Screenshots light + dark (all tabs, expanded/collapsed,
      narrow widths, group list, RECENT order with legacy entries).
- [ ] Live matrix: six tab transitions with/without playback and
      paused, origin marker (incl. collapsed parents), queue-title
      click navigation, group-list clicks/Enter/right-click.

## Verification (when executed)

- [x] `scripts\build.bat` → `TEST_OK` + `BUILD_OK`, install and
      relaunch hash-verified. New pure-logic tests where logic is
      extracted (numbering scope, explorer column condition, header
      label composition).
- [ ] User live matrix (no screenshots/tests by the agent):
      queue header name survives tab/mode switches and restarts;
      Player From line + square cover; `#` position vs track
      number; Explorer columns toggle with folder contents; radio
      format only in its column.
