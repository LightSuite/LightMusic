#pragma once

#include <string>
#include <vector>

#include "core/track.h"

// Persisted playback queue/session restored on startup so rebuilds/restarts
// keep the active playlist and position.
struct QueueSession {
    std::vector<std::wstring> paths; // current compact format (metadata resolved from library)
    std::vector<Track> tracks;       // legacy full-track format (migrated on load)
    int current_index = -1;
    double position_sec = 0.0;
    bool valid = false;
};

// %APPDATA%\LightMusic\session.dat (atomic temp + replace). Invalid/empty
// sessions return false without crashing.
bool load_queue_session(QueueSession& out);
bool save_queue_session(const std::vector<std::wstring>& paths, int current_index,
                        double position_sec);
