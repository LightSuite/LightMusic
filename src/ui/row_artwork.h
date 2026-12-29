#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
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
    // Starts a paint pass: pending requests from previous scroll positions are
    // dropped so only the rows currently on screen are decoded next.
    void begin_paint();
    bool paint(Canvas& canvas, const Theme& theme, const std::wstring& path, const RECT& rect,
               int corner_radius_logical);
    void clear();
    // Adopts worker results into the cache. Call once per paint pass instead
    // of per row (it locks result_mutex_).
    void drain_results();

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
    void worker_main(std::shared_ptr<std::atomic<bool>> done);
    void reap_finished_locked();
    void ensure_workers_locked();

    struct Worker {
        std::thread thread;
        std::shared_ptr<std::atomic<bool>> done;
    };

    ArtworkCache cache_;
    std::unordered_set<std::wstring> queued_;
    std::mutex request_mutex_;
    std::condition_variable request_cv_;
    std::deque<Request> pending_;
    bool quit_ = false;
    std::vector<Worker> workers_;
    static constexpr size_t kMaxWorkers = 2;

    std::mutex result_mutex_;
    std::vector<Result> results_;

    std::mutex callback_mutex_;
    std::function<void()> on_ready_;
};
