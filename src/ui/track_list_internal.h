#pragma once

#include <string>

// Internal column-label lookup shared by the track list translation units.
const std::wstring& track_list_internal_column_label(int column, bool explorer, bool radio,
                                                      int youtube_mode);
