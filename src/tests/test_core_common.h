#pragma once

// Common includes for the split core test translation units.

#include "test_util.h"
#include "media_fixture.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "core/cache.h"
#include "core/explorer.h"
#include "core/format.h"
#include "core/library.h"
#include "core/playlist.h"
#include "core/scan.h"
#include "core/tab_memory.h"
#include "core/sections.h"
#include "core/settings.h"
#include "core/smart_views.h"
#include "core/tags.h"
#include "core/text_fold.h"
#include "core/track.h"
#include "core/utf8.h"
#include "platform/util.h"

namespace fs = std::filesystem;
