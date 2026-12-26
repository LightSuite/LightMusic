#pragma once

#include <string>
#include <vector>

#include "radio_search.h"

// Blocking Radio Browser directory search (HTTPS via WinHTTP); call from a
// background worker only.
bool search_radio_stations(const std::wstring& query,
                           std::vector<RadioStationResult>& results_out,
                           std::wstring& error_out, int limit = 25, int offset = 0);
