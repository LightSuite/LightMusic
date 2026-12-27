# LightMusic - Pending

Non-normative list of items deliberately NOT done. Current behavior
lives in `AGENTS.md`, skills and code; this file only tracks the gaps.

- **Single "playing from" indicator (speaker only): PENDING code
  change.** Target: one indicator — the queue-origin speaker glyph.
  Today both markers exist (accent playing-source sidebar icon +
  queue-origin speaker; UI §2 describes current behavior). Do not
  treat the target as implemented until code lands and UI §2 is updated.
- **`plan-groups-and-liked.md` (repo root): Part A PENDING, Part B
  executed and live-verified.** Part B (fixed Liked anchor before
  Duration, else Format, else right-edge fallback; compact queue
  sidebar included as the same clickable widget) landed 2026-12-27
  in `src\ui\track_list.cpp`, `src\ui\playlist_sidebar.cpp` and
  `src\ui\main_window.cpp` (picker anchor via `like_rect`); gate:
  `TEST_OK 3209 checks` + `BUILD_OK`, captures in `build\qa\`
  (main default/min, compact click, Player full click; `✓` opens
  the picker — user clicked Done). Part A (shared group criterion,
  Various Artists vote >=3 artists/none >50%, single-group
  queue-title suppression on origin match) is absent from
  `src\core\sections.*` today. The plan stays at the repo root until
  Part A is implemented and verified; then it moves to
  `docs\history\`.
- **Live/visual matrix for 2026-12-27 work: partially verified.**
  Part B (above) was captured and click-verified live 2026-12-27
  (default/min sizes, Player full, compact). The remaining matrix
  (earlier 2026-12-27 entries; dark theme; slow-double-click and
  unlike-while-hovered edge cases) remains with the user/phase 2.
