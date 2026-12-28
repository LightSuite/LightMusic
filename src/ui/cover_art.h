#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "gfx.h"
#include "platform/artwork_cache.h"
#include "theme.h"

// Square rounded cover thumbnail widget backed by an ArtworkCache. paint() blends
// the cached premultiplied 32bpp BGRA thumbnail edge-to-edge, clipped to the
// rounded rect (no card/border ring, so no pale halo). Returns false when the path
// is empty, has no artwork or decoding failed. Decoding runs on a background worker
// (never WM_PAINT); the cache owns every HBITMAP; use from a COM-initialized thread.
class CoverArt {
public:
    CoverArt();
    ~CoverArt();
    CoverArt(const CoverArt&) = delete;
    CoverArt& operator=(const CoverArt&) = delete;
    bool paint(Canvas& canvas, const Theme& theme, const std::wstring& path, const RECT& rect, int corner_radius_logical);
    bool has_art(const std::wstring& path, int edge_px); // schedules a background decode if missing
    void set_on_ready(std::function<void()> callback);   // called on the worker thread
    void clear();                                        // drops thumbnails and negative entries

private:
    struct Request { std::wstring path; int edge = 0; };
    struct Result { std::wstring path; int edge = 0; HBITMAP bitmap = nullptr; };
    HBITMAP lookup_or_schedule(const std::wstring& path, int edge_px);
    void drain_results();
    void worker_main();
    ArtworkCache cache_;
    std::wstring last_scheduled_path_;
    int last_scheduled_edge_ = 0;
    std::mutex request_mutex_;
    std::condition_variable request_cv_;
    Request pending_;
    bool has_request_ = false, quit_ = false;
    std::thread worker_;
    std::mutex result_mutex_;
    std::vector<Result> results_;
    std::mutex callback_mutex_;
    std::function<void()> on_ready_;
};
