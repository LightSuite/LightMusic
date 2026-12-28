#pragma once

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

struct Theme;
namespace app_icon { void ensure_gdiplus(); }
HICON create_themed_app_icon(const Theme& theme, int size_px); // caller owns HICON, size 16..256
Theme fixed_blue_icon_theme();
