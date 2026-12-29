#pragma once

#include <functional>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "core/profile.h"
#include "settings.h"
#include "theme.h"
#include "ui_style.h"

// Owned subwindow (modeless: the main window stays clickable while it is open)
// with a custom-drawn caption (themed app icon at the left, minimize/close,
// maximize disabled) and a fixed client size, shown centered on the work area.
// Every change is applied live through on_change (theme, zoom, audio, tray,
// shortcuts, file associations) so there is no Apply/OK step; the caller
// persists and applies the supplied settings on each callback.
void show_options_dialog(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                         const AppSettings& current,
                         const std::function<void(const AppSettings&)>& on_change,
                         ProfileImportRequest* import_out);
