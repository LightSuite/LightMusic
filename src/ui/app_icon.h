#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct Theme;

namespace app_icon {
// Starts GDI+ once for the process (thread-safe static initialization).
void ensure_gdiplus();
}

// Creates the application icon (shipped artwork, resource 101) recoloured
// from the active Windows theme: the artwork gradient maps onto the system
// accent and its white glyph onto the contrast colour for that accent. The
// toolbar follows the live theme; shell icons use fixed_blue_icon_theme().
// Returns a caller-owned HICON (destroy it with DestroyIcon) or nullptr on
// failure. Regenerates cleanly at any requested pixel size (16..256); falls
// back to a drawn note icon if the artwork cannot be read.
HICON create_themed_app_icon(const Theme& theme, int size_px);

// Fixed blue theme for the out-of-app icon surfaces (taskbar button, tray,
// Start Menu/Desktop/pinned shortcut icons): always the same blue artwork,
// independent of the system accent. In-app surfaces keep using the live theme.
Theme fixed_blue_icon_theme();

