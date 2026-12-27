#pragma once

#include <string>
#include <vector>

#include "core/track.h"

// Persisted queue origin (the collection the queue came from), stored
// as optional header keys before PATHS so older builds ignore them and
// older session files simply have no origin.
struct QueueSessionOrigin {
    int kind = 0; // TabViewKind value
    long long root_id = -1;
    int index = -1;
    int smart_kind = 0;
    int search_kind = 0;
    int coll_kind = 0;
    int coll_param = -1;
    std::wstring name; // folder prefix / smart name / radio group id (by kind)
    std::wstring artist;
    std::wstring query;
    std::wstring title; // queue header title at save time
};

// Persisted playback queue/session restored on startup so rebuilds/restarts
// keep the active playlist and position.
struct QueueSession {
    std::vector<std::wstring> paths; // current compact format (metadata resolved from library)
    std::vector<Track> tracks;       // legacy full-track format (migrated on load)
    int current_index = -1;
    double position_sec = 0.0;
    bool valid = false;
    QueueSessionOrigin origin;
    bool has_origin = false;
};

// %APPDATA%\LightMusic\session.dat (atomic temp + replace). Invalid/empty
// sessions return false without crashing.
bool load_queue_session(QueueSession& out);
bool save_queue_session(const std::vector<std::wstring>& paths, int current_index,
                        double position_sec, const QueueSessionOrigin* origin = nullptr);
