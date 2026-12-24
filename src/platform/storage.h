#pragma once

#include <vector>

#include "core/settings.h"
#include "core/track.h"

bool load_settings(AppSettings& out);
bool save_settings(const AppSettings& settings);

bool load_library_cache(std::vector<Track>& out);
bool save_library_cache(const std::vector<Track>& tracks);
