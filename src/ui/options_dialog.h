#pragma once

#include <functional>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "settings.h"
#include "theme.h"
#include "ui_style.h"

void show_options_dialog(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi, const AppSettings& current,
                         const std::function<void(const AppSettings&)>& on_change);
