#include "row_artwork.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "artwork_blit.h"

RowArtwork::RowArtwork()
{
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned count = std::clamp(hw == 0 ? 4u : hw, 4u, 8u);
    workers_.reserve(count);
    for (unsigned i = 0; i < count; ++i)
        workers_.emplace_back([this]() { worker_main(); });
}

RowArtwork::~RowArtwork()
{
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        quit_ = true;
    }
    request_cv_.notify_all();
    for (std::thread& worker : workers_) {
        if (worker.joinable())
            worker.join();
    }
    std::vector<Result> leftovers;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        leftovers.swap(results_);
    }
    artwork_blit::delete_leftover_bitmaps(leftovers);
}

void RowArtwork::set_on_ready(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    on_ready_ = std::move(callback);
}

void RowArtwork::worker_main()
{
    artwork_blit::ComInitGuard com;
    ArtworkCache worker_cache;
    for (;;) {
        Request request;
        {
            std::unique_lock<std::mutex> lock(request_mutex_);
            request_cv_.wait(lock, [this]() { return quit_ || !pending_.empty(); });
            if (quit_)
                break;
            request = std::move(pending_.front());
            pending_.pop_front();
        }
        HBITMAP transferred =
            artwork_blit::take_worker_thumbnail(worker_cache, request.path, request.edge).bitmap;
        artwork_blit::push_result(result_mutex_, results_, request.path, request.edge, transferred);
        artwork_blit::notify_ready(callback_mutex_, on_ready_);
    }
}

void RowArtwork::drain_results()
{
    std::vector<Result> batch;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        batch.swap(results_);
    }
    for (Result& result : batch) {
        cache_.adopt_thumbnail_for_path(result.path, result.edge, result.bitmap);
        queued_.erase(result.path);
    }
}

void RowArtwork::begin_paint()
{
    std::lock_guard<std::mutex> lock(request_mutex_);
    for (const Request& request : pending_)
        queued_.erase(request.path);
    pending_.clear();
}

HBITMAP RowArtwork::lookup_or_schedule(const std::wstring& path, int edge_px)
{
    edge_px = artwork_bucket_edge(edge_px);
    if (path.empty())
        return nullptr;
    bool known_negative = false;
    HBITMAP bitmap = cache_.lookup_cached_for_path(path, edge_px, known_negative);
    if (bitmap != nullptr || known_negative)
        return bitmap;
    if (queued_.find(path) != queued_.end())
        return nullptr;
    queued_.insert(path);
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        if (quit_)
            return nullptr;
        pending_.push_back(Request{ path, edge_px });
    }
    request_cv_.notify_one();
    return nullptr;
}

void RowArtwork::clear()
{
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        pending_.clear();
    }
    queued_.clear();
    cache_.clear();
}

bool RowArtwork::paint(Canvas& canvas, const Theme& theme, const std::wstring& path,
                       const RECT& rect, int corner_radius_logical)
{
    (void)theme;
    if (path.empty() || !canvas.dc())
        return false;
    const int w = static_cast<int>(rect.right - rect.left);
    const int h = static_cast<int>(rect.bottom - rect.top);
    if (w <= 0 || h <= 0)
        return false;
    HBITMAP bitmap = lookup_or_schedule(path, std::min(w, h));
    if (bitmap == nullptr)
        return false;

    // Paint the artwork edge-to-edge: the row background shows through the
    // rounded corners, so alternating/hover/selected rows never get a card or
    // border halo. The decoded thumbnail already fits the target box, so when
    // it matches the row size it blits 1:1 with no resampling blur.
    const int radius = std::max(0, canvas.s(corner_radius_logical));
    const int avail_w = w;
    const int avail_h = h;
    BITMAP bm{};
    if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0)
        return true;
    const int bw = bm.bmWidth;
    const int bh = bm.bmHeight;
    int dw = bw;
    int dh = bh;
    if (bw > avail_w || bh > avail_h) {
        const double scale =
            std::min(static_cast<double>(avail_w) / bw, static_cast<double>(avail_h) / bh);
        dw = std::clamp(static_cast<int>(std::lround(bw * scale)), 1, avail_w);
        dh = std::clamp(static_cast<int>(std::lround(bh * scale)), 1, avail_h);
    }
    const int ox = canvas.origin_x();
    const int oy = canvas.origin_y();
    const int dx = static_cast<int>(rect.left) + (avail_w - dw) / 2 - ox;
    const int dy = static_cast<int>(rect.top) + (avail_h - dh) / 2 - oy;

    // Software premultiplied blend straight into the canvas DIB: avoids a
    // compatible DC, clip region, SaveDC and two GdiFlush calls per row per
    // repaint. Falls back to the GDI path when the thumbnail is not an
    // accessible 32bpp DIB section.
    {
        DIBSECTION ds{};
        if (GetObjectW(bitmap, sizeof(ds), &ds) == sizeof(ds) && ds.dsBm.bmBits &&
            ds.dsBm.bmBitsPixel == 32 && ds.dsBmih.biBitCount == 32 &&
            (ds.dsBm.bmWidthBytes & 3) == 0) {
            const uint32_t* bits = static_cast<const uint32_t*>(ds.dsBm.bmBits);
            int stride = ds.dsBm.bmWidthBytes / 4;
            if (ds.dsBmih.biHeight > 0) { // bottom-up: point at the first shown row
                bits += static_cast<size_t>(stride) * static_cast<size_t>(bh - 1);
                stride = -stride;
            }
            canvas.blend_premultiplied(bits, stride, bw, bh, dx + ox, dy + oy, dx + ox + dw,
                                       dy + oy + dh, radius);
            return true;
        }
    }

    artwork_blit::blit_rounded_gdi(canvas, bitmap, rect, radius, dx, dy, dw, dh, 0, 0, bw, bh);
    return true;
}
