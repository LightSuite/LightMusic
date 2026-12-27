# LightMusic - Floating Memory

Short internal handoff between models, chats and sessions. Newest entry first. Add date, commit/tag, files touched, summary, verification and open follow-ups. No secrets or machine-specific data.

Governance: this file is a non-normative log. Only the newest/current handoff entries are operative reading; older entries are history and may describe superseded behavior. Current truth lives in `AGENTS.md`, skills and code — promote any lasting invariant learned here into those files instead of leaving it only in an entry. Superseded entries and executed plans are archived under `docs\history\` rather than left in place.

## Current state

- Truth lives in `AGENTS.md`, skills and code. This file records recent verified work and open follow-ups only; it does not restate the spec.
- 2026-12-27 rules purges (docs only, no code): one home per rule —
  `AGENTS.md` <=8 KB; UX contract/measures in `lightmusic-ui`;
  invariants in `lightmusic-engineering`; cases only in
  `lightmusic-ux-regression`; delivery recipe in release Steps.6;
  pending items in `docs\pending.md`. Executed plans in
  `docs\history\`; older entries in
  `docs\history\memory-archive-pre-2026-12-27.md`.

## Open follow-ups

See `docs\pending.md` (single "playing from" indicator;
`plan-groups-and-liked.md` Part A; live/visual matrix unverified).


## Recent handoff

- 2026-12-27 (Part B: fixed Liked indicator before Duration, local
  uncommitted on feat/menu-standardization) —
  `plan-groups-and-liked.md` Part B executed, Part A untouched.
  Main table, Player full queue and compact queue sidebar: fixed
  Liked anchor per UI §9 row "Liked `+`/✓ anchor"
  (`skills\lightmusic-ui\SKILL.md` — single home for the measures);
  trailing reserve removed, anchor spacer in both relayout branches
  and both `resize_column_to_px` avail computations. Compact sidebar:
  same widget, always reserved, hover `+`, clickable
  (`compact_like_rect`/`like_rect`; `main_window` picker anchor goes
  through `like_rect`). Semantics unchanged: `+` adds, `✓` still
  opens the playlist picker selector. No tooltips. Files:
  `src/ui/track_list.cpp`, `src/ui/playlist_sidebar.cpp/.h`,
  `src/ui/main_window.cpp`, `docs/pending.md`, this entry.
  Gate: `scripts\build.bat` -> `TEST_OK 3209 checks`, `BUILD_OK`.
  Live on own instance: captures `build\qa\partb-*.png` (default +
  min 1200x650 physical, compact click, Player full click, picker
  opened from `✓` — user clicked Done); click/pixel checks confirm
  hit rect == painted box at the new anchor in all three surfaces.
  Test likes added during QA were rolled back by restoring the
  pre-run `%APPDATA%\LightMusic` backup. Dark theme and remaining
  `lightmusic-ux-regression` matrix not captured (see pending.md).
  Follow-up: Part A only. Stopped per instruction after Part B.

Executed-plan summaries (2026-12-27: `docs\history\plan.md`,
`docs\history\plan-adjustments.md`, `docs\history\plan-navigation.md`,
`docs\history\plan-sidebar.md`) were pruned in the rules purge:
canonical records are those plans, the code, and git.
New entries: date, files touched, summary, verification, open follow-ups.
No secrets or machine-specific data.
