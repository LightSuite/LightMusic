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

// Square rounded cover thumbnail widget backed by an ArtworkCache.
//
// paint() AlphaBlends the cached, premultiplied 32bpp BGRA thumbnail centered
// in the rect, preserving aspect ratio, painted edge-to-edge and clipped to the
// rounded rect (no card/border ring, so there is no pale halo on any surface).
// It returns false without drawing anything when the path is empty, the file
// has no artwork or decoding failed, so callers can keep their layout compact.
//
// Decoding happens on a dedicated background worker so WM_PAINT never reads
// audio files or runs WIC: the first paint of a track returns false (callers
// draw their fallback) and the worker notifies the owner via on_ready once the
// bitmap or a negative result is cached.
//
// The cache owns every HBITMAP; callers never delete it. Use from a
// COM-initialized thread (the UI thread, STA): no CoInitialize is done here.
class CoverArt {
public:
    CoverArt();
    ~CoverArt();
    CoverArt(const CoverArt&) = delete;
    CoverArt& operator=(const CoverArt&) = delete;

    // Paints a rounded cover into rect (physical pixels). corner_radius_logical
    // is in logical px and scaled by the canvas DPI. Returns true if real
    // artwork was drawn; false when none is available (nothing is drawn).
    bool paint(Canvas& canvas, const Theme& theme, const std::wstring& path,
               const RECT& rect, int corner_radius_logical);

    // True when the path has usable artwork at the given thumbnail edge (px).
    // Missing entries schedule a background decode and return false for now.
    bool has_art(const std::wstring& path, int edge_px);

    // Called on the worker thread when a decode result becomes available.
    void set_on_ready(std::function<void()> callback);

    // Drops every cached thumbnail and negative entry.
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
    void ensure_worker_locked();

    ArtworkCache cache_;
    std::wstring last_scheduled_path_;
    int last_scheduled_edge_ = 0;

    std::mutex request_mutex_;
    std::condition_variable request_cv_;
    Request pending_;
    bool has_request_ = false;
    bool quit_ = false;
    bool worker_done_ = false;
    std::thread worker_;

    std::mutex result_mutex_;
    std::vector<Result> results_;

    std::mutex callback_mutex_;
    std::function<void()> on_ready_;
};
