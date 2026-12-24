---
name: lightmusic-ui
description: Mandatory UI rules and visual verification workflow for LightMusic. Load before any layout, paint, input, theme, sidebar, list, transport or dialog change.
---

# LightMusic UI - Hard Rules and Verification Gate

Any UI change is incomplete until this document's gate passes. Never report a
UI change as done based only on compilation or "it looked fine after a second".

## Hard Rules

### Paint compositing
- Draw into the off-screen `Canvas` DIB; publish with one `BitBlt` in
  `Canvas::end`. Never draw direct to the window DC.
- Each row paints **one** background tint (selected focused / selected /
  current / hover / alternate) and the current-row accent bar; never two fills.
- Rubber-band marquee: border only (`theme.accent`, 1 logical px) clipped to
  the rows area. No translucent fill over selected rows.
- Hover glow (transport play/pause and buttons) uses `Theme` accent blends only,
  static (no continuous animation), crisp on light and dark themes.
- Round shapes/text use the shared `Canvas`/DirectWrite helpers and `UiFonts`;
  no ad-hoc GDI fonts, no pixelated hand-drawn glyphs.

### Resize / maximize / restore
- `WM_SIZE` and `WM_DPICHANGED`: relayout, full-client invalidate, synchronous
  `UpdateWindow` when visible. Window class keeps `CS_HREDRAW | CS_VREDRAW`.
- `paint` syncs `client_w_/client_h_` and relayouts if the real client size
  differs from the cached one.
- Keep DWM's native transitions enabled; do not disable OS window animations.
  Transient maximize/restore cross-fade is handled by Windows itself and is not
  a reason to alter the app's repaint pipeline.
- Layout minimums: main pane >= 600 logical px; window >= 960x520 logical;
  sidebars yield first. Verify at default 1120x720, minimum 960x520 and
  maximized.

### Input and hit testing
- All clickable rects come from the same layout as paint. After a layout change
  re-test every affected hit target (toolbar, search, chip, toggle, sidebar,
  playlist, transport, list header/rows/scrollbar, splitters).
- Press/drag state clears on capture loss, mouse leave, focus loss and destroy.
- Volume: 5-step snapping, wheel ±5, floating percentage pill while dragging
  and ~1.2 s after a change, clamped inside the bar.
- Right-click header opens the checkable column menu; Explorer mode keeps
  folders before files; folders open, files play.

### Text, spacing, colors
- 4/8/12/16 logical px spacing; >= 8 px between controls/blocks; 12 px list
  gutter around scrollbars.
- Text hierarchy distinct: titles (semibold large), section headers (small
  uppercase semibold secondary), body/values, hints/metadata (small secondary),
  status/feedback (small semibold accent), error (red semantic). Never render
  everything in one style/color.
- Colors only via `Theme`/`style_*` in `ui_style.h`; follows Windows light/dark
  and accent, reloads on `ImmersiveColorSet`. No theme switch.
- All UI strings in English; no literal tutorial text, short contextual hints.

## Mandatory Visual Verification Gate

Run this for **every** UI change. Do not skip steps because a diff looks small.

1. **Build and test**
   ```powershell
   cmd /c scripts\build.bat
   ```
   Require `TEST_OK <n> checks` and `BUILD_OK`.
2. **Stop old instance, relaunch latest build**
   ```powershell
   Get-Process LightMusic -ErrorAction SilentlyContinue | Stop-Process -Force
   Start-Process .\build\LightMusic.exe
   ```
   Verify title `LightMusic v<version>`, then leave it running at the end.
3. **Inspect the changed surfaces** (PrintWindow or equivalent) at the default
   size and at minimum 960x520: alignment, gutters, text hierarchy, no
   overlapping/clipped controls or unreadable columns.
4. **Exercise the changed interaction** using real messages/input (or the
   window's own event path) and capture the *held* state when relevant:
   - Marquee: press on a row, drag over rows, capture while button is held
     (rows single-tinted, border-only rectangle, no double-colored block),
     release, capture again (marquee gone, only selection tints remain).
   - Volume: drag/wheel and capture within the indicator window; verify 5%
     steps and pill clamped in view.
   - Transport hover: hover play/pause and capture (halo visible, no stuck glow
     after moving away).
   - Right playlist: double-click row jumps, Delete removes, Clear empties.
   - Column menu: right-click header, toggle columns off/on, verify reflow and
     persistence in config.ini.
   - Explorer (if touched): toggle mode, navigate folder via double-click and
     breadcrumb/Up, filter, verify Library mode untouched with `explorer_view=0`.
   - LightAPO chip (if touched): click with LightAPO hidden in tray; it must
     open visible and fully painted (no black frame).
   - App icon (when `app_icon.*`, class icons, `WM_SETICON` or tray code is
     touched): after a **fresh relaunch**, capture the taskbar button, the
     tray icon, the titlebar icon and the toolbar icon in one screenshot and
     confirm all four show the current system accent. Win11 caches the
     taskbar button icon per exe path at creation, so a pre-existing launch
     or an old cache can look stale; if only the taskbar button lags while
     the other three match, verify with a renamed copy of the exe before
     changing code (see `lightmusic-engineering` SKILL, App Icon rules).
5. **Check both themes** when changing colors/styles. Light is the system
   default here; inspect dark via the theme code/palette or a temporary theme
   switch if needed, never commit a theme toggle.
6. **Verify hit-test alignment** visually and by clicking (no off-by-one or
   stale rect after resize/mode switch).
7. **Cleanup**: remove temp captures/test data, restore the user's config
   (roots, volume, library state) and leave the app running on the latest build.

## Never Ship If Any Of These Is True

- A control, bar or glow is left misplaced at an old position after a resize,
  DPI or mode change (the OS's own maximize/restore cross-fade is not an app
  bug and must not be "fixed" by disabling animations).
- A selected row or marquee area is tinted twice.
- A hover/pressed/marquee/drag state survives after the pointer leaves, mouse
  up, capture loss or mode change.
- A column header is unreadable/empty at supported window sizes with default
  columns; or a control overlaps/clips at 960x520 or maximized.
- A click target does not match its painted rect.
- Tests fail, warnings were ignored, temp files/processes remain, or the
  running exe is not the fresh build.
