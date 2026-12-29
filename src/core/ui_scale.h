#pragma once

// Resolution-adaptive UI scale. Layouts are authored in logical pixels at 96
// DPI (1120x720 main window content); resolve_ui_dpi converts the real
// monitor DPI plus work area into the effective DPI used for UI geometry and
// fonts, keeping the UI proportionate on high-resolution panels without
// overflowing small laptop work areas.
int resolve_ui_dpi(int monitor_dpi, int work_width, int work_height,
                   int logical_width, int logical_height);
