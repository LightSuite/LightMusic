#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "gfx.h"
#include "platform/artwork_cache.h"
#include "theme.h"

// Batch version of CoverArt for virtual list rows: non-blocking lookups,
// background decode worker, ready callback and rounded thumbnail painting.
class RowArtwork {
public:
    RowArtwork();
    ~RowArtwork();
    RowArtwork(const RowArtwork&) = delete;
    RowArtwork& operator=(const RowArtwork&) = delete;

    void set_on_ready(std::function<void()> callback);
    bool paint(Canvas& canvas, const Theme& theme, const std::wstring& path, const RECT& rect,
               int corner_radius_logical);
    void clear();

private:
    struct Request {
        std::wstring path;
        int edge = 0;
    };
    struct Result {
        std::wstring path;
        int edge = 0;
        HBITMAP bitmap = nullptr;
    };

    HBITMAP lookup_or_schedule(const std::wstring& path, int edge_px);
    void drain_results();
    void worker_main();

    ArtworkCache cache_;
    std::unordered_set<std::wstring> queued_;
    std::mutex request_mutex_;
    std::condition_variable request_cv_;
    std::deque<Request> pending_;
    bool quit_ = false;
    std::thread worker_;

    std::mutex result_mutex_;
    std::vector<Result> results_;

    std::mutex callback_mutex_;
    std::function<void()> on_ready_;
};
