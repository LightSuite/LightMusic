---
name: lightmusic-engineering
description: Hard implementation invariants for LightMusic's Win32 UI, layout, painting, input, selection, playback and build. Load and follow before any edit in this repo.
---

# LightMusic Engineering - Invariants

One line per invariant. UX contract: `lightmusic-ui`; cases:
`lightmusic-ux-regression`; process (safe testing, delivery, shell):
`AGENTS.md` + canonical `windows_tools\AGENTS.md` (pointers, not copies).

## Context zoom delta

Method/levels: global rules (pointer). Shared state to enumerate
before editing shared infrastructure: `AGENTS.md` list.

- Aliasing: never hold a pointer/reference into a container across a
  nested call that can mutate it (`g_formats` realloc retargeted a
  caller's `FormatEntry*`); copy the value or re-fetch after.
- Cache keys include every dimension that changes the artifact unless
  provably compensated at use (layout-cache width may drop only with
  integer origin compensation; height stays in the key).
- Cached DirectWrite text composites in linear light (ClearType
  blending space); gamma-space extraction fringes — use the verified
  sRGB piecewise model in `src\ui\text.*`.

## Layout and paint

- One geometry source: paint, hit-test, hover, drag, menu anchors and
  cursors all read the same `layout()`/`relayout()` pass; never
  compute a rect inline during paint or input.
- No stale paint: `MainWindow::paint` verifies real client size vs
  `client_w_/client_h_` and relayouts before drawing on mismatch.
- `WM_SIZE`/`WM_DPICHANGED`: relayout, full-client invalidate,
  synchronous `UpdateWindow` when visible; class keeps
  `CS_HREDRAW | CS_VREDRAW`; DWM native transitions stay enabled.
- Any `layout()` change invalidates the whole client, never old rects.
- Off-screen `Canvas` DIB only, one `BitBlt` publish; no direct
  window-DC drawing, no ad-hoc GDI fonts.
- Minimums: UI §9 (single home).

## Selection and marquee

- Exactly one background tint per row (focused-selected / selected /
  current / hover / alternate); never layer two fills.
- Marquee is border-only over live selection, clipped to the rows
  area; it starts on rows and never on header/scrollbar/splitters/
  sidebar/transport.
- Clear marquee + press state on mouse-up, capture loss, mouse leave,
  focus loss/deactivate, view/layout change, resize and destroy.
- Marquee selection resolves section-header hits (`row_at_y == -1`)
  to the nearest data row (never clamps to row 0), finalizes at the
  RELEASE point (move coalescing drops the last row), and snapshots
  selection by path live and on cancel.
- Ctrl+click toggles, Shift+click ranges; right-click outside the
  selection selects only that row first; header actions derive from
  the SELECTION and refresh after every selection mutation.
- Index-based anchors die when their list is replaced; folder batch
  paths are pruned when roots are removed or collapse; sidebar
  batch-seeded first Ctrl adds to the single open row;
  `ensure_visible()` resolves a Child selection to the exact child.

## Interaction state

- Hover/pressed/drag visuals reflect only the current hit-test;
  reset on `WM_CAPTURECHANGED`/`WM_MOUSELEAVE`/`WM_KILLFOCUS`/
  `WM_NCDESTROY`/deactivation; no stuck glow or pressed state.
- Volume: 5-step snapping, wheel on the hovered slider adjusts it,
  persists on wheel/release, direction up/right increases.
- Sidebar hit changes compare every discriminator (kind, root, child,
  playlist, youtube, smart_kind, smart_index).

## Data, settings, persistence

- `AppSettings` (`src\core\settings.*`) is the only persisted state;
  `config.ini`/`library.cache` writes are atomic (temp + replace in
  `storage.*`); never hardcode paths. `theme_mode` 0/1/2 =
  System/Light/Dark (default System), reloads immediately on change
  (selector semantics: UI §10).
- Column masks never reach zero; every column-bearing view owns a
  mask + widths pair with clamp/fallback behavior (see UI §8).
- Explorer is optional: standard Library stays fully functional with
  `explorer_view=0`.
- Every play trigger routes through `App::play_visible_rows`; liked/
  saved labels derive from live state.

## Audio and decoders

- Formats/extensions from `src\core\scan.cpp`; decoder factory order
  in `decoder.cpp` (MF local files, stb_vorbis Ogg, bundled
  Opus, AIFF reader, FFmpeg only for googlevideo streams).
- Playback/scan/decode never block the UI thread.
- Audio start: `apply_audio_settings()` before every
  `play_file_async()` (local/cached and the YouTube drain); zero the
  WASAPI shared buffer before `Start()`; ramp mid-playback gain
  changes over ~250 ms.
- ReplayGain: YouTube analysis resolves `youtube:` tracks to the
  cached file, keyed by track path, pre-analysed in the download
  worker; radio uses `rg_default_db`, never a stale queue gain.
- Failures: `skip_after_error()` advances with a queue-length guard;
  radio failures keep failed-station marking.
- Tests: add/update tests for any core logic change (build gate:
  `AGENTS.md` Commands).

## Artwork

- Paint edge-to-edge with rounded clip, no ring/halo, 1:1 blit from
  the thumbnail decoded at the target edge.
- Row artwork is async and visible-first (`row_artwork.*` worker pool,
  `begin_paint()` drops off-screen pending); paint never blocks on
  decode or network.

## App icon (taskbar/tray)

- Win11 caches the taskbar button icon per exe path at button
  creation; `WM_SETICON` will not update an existing button — a stale
  button beside correct surfaces is cache behavior, not a paint bug.
- Set `SetCurrentProcessExplicitAppUserModelID(L"LightSuite.LightMusic")`
  at startup; register the window class with themed icons (generated
  before `RegisterClassExW`, handles owned until after destruction).
- On theme/accent/DPI change update all surfaces together
  (`WM_SETICON`, class icons, toolbar, tray); the taskbar button picks
  the new icon on fresh launch. Diagnose stale color via a renamed
  exe copy before touching code.
- The exe file icon stays the fixed shipped artwork (resource 101).

## UI QA profile

Method: canonical elevated QA in `windows_tools\AGENTS.md` (pointer).
LightMusic profile: setup class `LightMusic.Setup`; assert delivery-
copy exe SHA256 vs `build\LightMusic.exe`, `seed-associations.flag`,
HKCU AssocSeeded + FileExts ProgIds, HKLM uninstall entry, appdata
paths. Known defect: the taskbar pin `.lnk` is NOT removed by the
uninstaller — report as KNOWN-DEFECT, never PASS.

## Definition of done

- [ ] Build/tests per `AGENTS.md` Commands, zero warnings in touched files.
- [ ] UI changes: `lightmusic-ui` §12 gate completed or reported as
      not visually verified.
- [ ] Phase 2 delivery per `AGENTS.md` (parent session only); no
      double tint, stale rects, leftover temp/test data or helper
      processes; DWM animations enabled.
- [ ] New behavior lands in exactly one home (UI contract,
      engineering invariant, or ux-regression case).
