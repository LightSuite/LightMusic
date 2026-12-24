#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct Theme;

// Creates the application icon (shipped artwork, resource 101) recoloured
// from the active Windows theme: the artwork gradient maps onto the system
// accent and its white glyph onto the contrast colour for that accent. The
// toolbar follows the live theme; shell icons use fixed_violet_icon_theme().
// Returns a caller-owned HICON (destroy it with DestroyIcon) or nullptr on
// failure. Regenerates cleanly at any requested pixel size (16..256); falls
// back to a drawn note icon if the artwork cannot be read.
HICON create_themed_app_icon(const Theme& theme, int size_px);

// Fixed violet theme for the out-of-app icon surfaces (taskbar button, tray,
// Start Menu/Desktop/pinned shortcut icons): always the same violet artwork,
// independent of the system accent. In-app surfaces keep using the live theme.
Theme fixed_violet_icon_theme();

// Writes the icon recoloured for `theme` as a multi-size .ico file
// (PNG-compressed entries) at `path`, replacing any previous file. Shell
// shortcuts (Start Menu, Desktop, pinned taskbar) point their icon location
// at this file; the app passes fixed_violet_icon_theme() so those surfaces
// always show the same violet artwork. The exe file icon itself stays the
// fixed shipped artwork. Returns false on failure.
bool write_themed_icon_file(const wchar_t* path, const Theme& theme);
