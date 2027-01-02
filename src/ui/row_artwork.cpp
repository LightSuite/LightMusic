#include "row_artwork.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include <objbase.h>

namespace {

using AlphaBlendFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

AlphaBlendFn alpha_blend_fn()
{
    static AlphaBlendFn fn = []() -> AlphaBlendFn {
        HMODULE module = GetModuleHandleW(L"msimg32.dll");
        if (module == nullptr)
            module = LoadLibraryW(L"msimg32.dll");
        if (module == nullptr)
            return nullptr;
        return reinterpret_cast<AlphaBlendFn>(
            reinterpret_cast<void*>(GetProcAddress(module, "AlphaBlend")));
    }();
    return fn;
}

} // namespace

RowArtwork::RowArtwork()
    : cache_(64, 2ull * 1024ull * 1024ull)
{
    workers_.reserve(kMaxWorkers);
}

RowArtwork::~RowArtwork()
{
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        quit_ = true;
    }
    request_cv_.notify_all();
    for (Worker& worker : workers_) {
        if (worker.thread.joinable())
            worker.thread.join();
    }
    workers_.clear();
    std::vector<Result> leftovers;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        leftovers.swap(results_);
    }
    for (Result& result : leftovers) {
        if (result.bitmap)
            DeleteObject(result.bitmap);
    }
}

void RowArtwork::reap_finished_locked()
{
    for (auto it = workers_.begin(); it != workers_.end();) {
        if (it->done && it->done->load(std::memory_order_acquire)) {
            if (it->thread.joinable())
                it->thread.join();
            it = workers_.erase(it);
        } else {
            ++it;
        }
    }
}

void RowArtwork::ensure_workers_locked()
{
    reap_finished_locked();
    // Workers decode thumbnails in parallel but exit after a short idle wait,
    // so idle windows keep no dedicated artwork threads (and no per-thread
    // COM/WIC caches or handles) alive.
    const size_t target = std::min<size_t>(kMaxWorkers, pending_.size());
    while (workers_.size() < target) {
        auto done = std::make_shared<std::atomic<bool>>(false);
        std::thread thread([this, done]() { worker_main(done); });
        workers_.push_back(Worker{ std::move(thread), std::move(done) });
    }
}

void RowArtwork::set_on_ready(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    on_ready_ = std::move(callback);
}

void RowArtwork::worker_main(std::shared_ptr<std::atomic<bool>> done)
{
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ArtworkCache worker_cache(4, 512ull * 1024ull);
    for (;;) {
        Request request;
        {
            std::unique_lock<std::mutex> lock(request_mutex_);
            const bool has_work = request_cv_.wait_for(
                lock, std::chrono::seconds(2),
                [this]() { return quit_ || !pending_.empty(); });
            if (!has_work || quit_) {
                // Publish exit while still holding the queue lock so a request
                // arriving right after cannot miss the worker count.
                if (done)
                    done->store(true, std::memory_order_release);
                break;
            }
            request = std::move(pending_.front());
            pending_.pop_front();
        }
        HBITMAP preview = worker_cache.get_thumbnail_for_path(request.path, request.edge);
        HBITMAP transferred =
            preview ? worker_cache.take_thumbnail_for_path(request.path, request.edge) : nullptr;
        worker_cache.clear();
        {
            std::lock_guard<std::mutex> lock(result_mutex_);
            results_.push_back(Result{ request.path, request.edge, transferred });
        }
        std::function<void()> callback;
        {
            std::lock_guard<std::mutex> lock(callback_mutex_);
            callback = on_ready_;
        }
        if (callback)
            callback();
    }
    if (SUCCEEDED(co_hr))
        CoUninitialize();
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
    std::lock_guard<std::mutex> lock(request_mutex_);
    reap_finished_locked();
}

void RowArtwork::begin_paint()
{
    std::lock_guard<std::mutex> lock(request_mutex_);
    for (const Request& request : pending_)
        queued_.erase(request.path);
    pending_.clear();
    reap_finished_locked();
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
        ensure_workers_locked();
    }
    request_cv_.notify_all();
    return nullptr;
}

void RowArtwork::clear()
{
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        pending_.clear();
        reap_finished_locked();
    }
    queued_.clear();
    cache_.clear();
    // Worker results that already landed but were not painted yet are owned
    // here; free them too instead of letting hidden/minimized windows keep
    // stale bitmaps around.
    std::vector<Result> leftovers;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        leftovers.swap(results_);
    }
    for (Result& result : leftovers) {
        if (result.bitmap)
            DeleteObject(result.bitmap);
    }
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

    HRGN rgn = CreateRoundRectRgn(rect.left - ox, rect.top - oy, rect.right - ox,
                                  rect.bottom - oy, radius * 2, radius * 2);
    HDC target = canvas.dc();
    HDC mem = CreateCompatibleDC(target);
    if (mem != nullptr) {
        HGDIOBJ old_bitmap = SelectObject(mem, bitmap);
        canvas.sync_gdi();
        int saved_dc = 0;
        if (rgn != nullptr) {
            saved_dc = SaveDC(target);
            SelectClipRgn(target, rgn);
        }
        IntersectClipRect(target, 0, 0, canvas.width(), canvas.height());
        const AlphaBlendFn blend = alpha_blend_fn();
        if (blend != nullptr) {
            BLENDFUNCTION bf{};
            bf.BlendOp = AC_SRC_OVER;
            bf.SourceConstantAlpha = 255;
            bf.AlphaFormat = AC_SRC_ALPHA;
            blend(target, dx, dy, dw, dh, mem, 0, 0, bw, bh, bf);
        } else {
            StretchBlt(target, dx, dy, dw, dh, mem, 0, 0, bw, bh, SRCCOPY);
        }
        if (saved_dc != 0)
            RestoreDC(target, saved_dc);
        canvas.sync_gdi();
        SelectObject(mem, old_bitmap);
        DeleteDC(mem);
    }
    if (rgn != nullptr)
        DeleteObject(rgn);
    return true;
}
