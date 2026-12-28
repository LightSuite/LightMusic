#pragma once

#include <string>

#include "core/radio_search.h"

// Blocking station logo resolver + disk cache. Call only from background
// artwork workers. Resolution order: source favicon, TuneIn station image
// (name lookup), station homepage icon/favicon. Successful images are cached
// as <id>.img; failures are cached as <id>.miss for 7 days.
std::wstring ensure_radio_logo(const RadioArtworkRequest& request);
std::wstring ensure_radio_logo(const std::wstring& favicon_url);
