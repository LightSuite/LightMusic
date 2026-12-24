#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "track.h"

constexpr uint32_t kLibraryCacheVersion = 2; // v2: ReplayGain fields appended

// Versioned, escaped text cache for the whole library index.
std::string serialize_library_cache(const std::vector<Track>& tracks);
bool deserialize_library_cache(const std::string& data, std::vector<Track>& out_tracks);
