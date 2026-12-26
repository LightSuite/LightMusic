# LightMusic - Floating Memory

Short internal handoff between models, chats and sessions. Newest entry first. Add date, commit/tag, files touched, summary, verification and open follow-ups. No secrets or machine-specific data.

Governance: this file is a non-normative log. Only the newest/current handoff entries are operative reading; older entries are history and may describe superseded behavior. Current truth lives in `AGENTS.md`, skills and code — promote any lasting invariant learned here into those files instead of leaving it only in an entry. When entries accumulate, archive superseded ones rather than leaving contradictions in place.

## Current state

- Truth lives in `AGENTS.md`, skills and code. This file records recent verified work and open follow-ups only; it does not restate the spec.

## Open follow-ups

- None recorded yet.

## Recent handoff

<!-- Newest entry first: date, commit/tag, files touched, summary, verification, open follow-ups. -->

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
