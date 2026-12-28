#include "cover_art.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include "artwork_blit.h"

namespace {
int rect_width(const RECT& r) { return static_cast<int>(r.right - r.left); }
int rect_height(const RECT& r) { return static_cast<int>(r.bottom - r.top); }
} // namespace

CoverArt::CoverArt()
    // Single-track surface (transport, Player cover, tray tile): a handful of
    // recent tracks is plenty, unlike the 256-entry row cache.
    : cache_(16) { worker_ = std::thread([this]() { worker_main(); }); }

CoverArt::~CoverArt() {
    { std::lock_guard<std::mutex> lock(request_mutex_); quit_ = true; }
    request_cv_.notify_all(); if (worker_.joinable()) worker_.join(); std::vector<Result> leftovers;
    { std::lock_guard<std::mutex> lock(result_mutex_); leftovers.swap(results_); }
    artwork_blit::delete_leftover_bitmaps(leftovers);
}

void CoverArt::set_on_ready(std::function<void()> callback) { std::lock_guard<std::mutex> lock(callback_mutex_); on_ready_ = std::move(callback);
}

void CoverArt::worker_main() { artwork_blit::ComInitGuard com; ArtworkCache worker_cache;
    for (;;) { Request request;
        { std::unique_lock<std::mutex> lock(request_mutex_);
            request_cv_.wait(lock, [this]() { return quit_ || has_request_; }); if (quit_) break; request = std::move(pending_);
            pending_ = Request{}; has_request_ = false;
        }
        artwork_blit::ThumbnailTransfer transfer =
            artwork_blit::take_worker_thumbnail(worker_cache, request.path, request.edge); if (transfer.previewed && !transfer.bitmap) {
            worker_cache.clear();
            continue; // transient race; leave the path to be requested again
        }
        worker_cache.clear(); artwork_blit::push_result(result_mutex_, results_, request.path, request.edge, transfer.bitmap);
        artwork_blit::notify_ready(callback_mutex_, on_ready_);
    }
}

void CoverArt::drain_results() { std::vector<Result> batch;
    { std::lock_guard<std::mutex> lock(result_mutex_); batch.swap(results_); }
    for (Result& result : batch) { cache_.adopt_thumbnail_for_path(result.path, result.edge, result.bitmap);
        if (result.path == last_scheduled_path_ && result.edge == last_scheduled_edge_) { last_scheduled_path_.clear(); last_scheduled_edge_ = 0;
        }
    }
}

HBITMAP CoverArt::lookup_or_schedule(const std::wstring& path, int edge_px) { edge_px = artwork_bucket_edge(edge_px); drain_results();
    if (path.empty()) { return nullptr; } bool known_negative = false;
    HBITMAP bitmap = cache_.lookup_cached_for_path(path, edge_px, known_negative); if (bitmap != nullptr || known_negative) return bitmap;
    if (path == last_scheduled_path_ && edge_px == last_scheduled_edge_) return nullptr; // queued/in flight
    last_scheduled_path_ = path; last_scheduled_edge_ = edge_px;
    { std::lock_guard<std::mutex> lock(request_mutex_); pending_.path = path;
        pending_.edge = edge_px; has_request_ = true;
    }
    request_cv_.notify_one(); return nullptr;
}

bool CoverArt::has_art(const std::wstring& path, int edge_px) { return lookup_or_schedule(path, edge_px) != nullptr; }

void CoverArt::clear() { cache_.clear(); last_scheduled_path_.clear();
    last_scheduled_edge_ = 0;
}

bool CoverArt::paint(Canvas& canvas, const Theme& theme, const std::wstring& path, const RECT& rect,
                     int corner_radius_logical) {
    if (path.empty() || !canvas.dc()) { return false; } const int w = rect_width(rect), h = rect_height(rect); if (w <= 0 || h <= 0) return false; (void)theme;
    HBITMAP bitmap = lookup_or_schedule(path, std::min(w, h)); if (bitmap == nullptr) return false;
    // Edge-to-edge over the current surface clipped to the rounded rect; the decoded
    // thumbnail already fits this box, so a match blits 1:1 without a second resample.
    const int radius = std::max(0, canvas.s(corner_radius_logical)), avail_w = w, avail_h = h; BITMAP bm{};
    if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0) { return true; } const int bw = bm.bmWidth, bh = bm.bmHeight;
    // Cover-fit: fill the box edge-to-edge from the centered square crop.
    const int side = std::min(bw, bh), sx = (bw - side) / 2, sy = (bh - side) / 2; const int ox = canvas.origin_x(), oy = canvas.origin_y();
    const int dx = static_cast<int>(rect.left) - ox, dy = static_cast<int>(rect.top) - oy;
    artwork_blit::blit_rounded_gdi(canvas, bitmap, rect, radius, dx, dy, avail_w, avail_h, sx, sy, side, side); return true;
}
