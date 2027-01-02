#include "cover_art.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include <objbase.h>

namespace {

// AlphaBlend lives in msimg32.dll, which the build does not link directly;
// resolve it once so cover drawing never adds a link dependency. Falls back to
// an opaque StretchBlt if the export is somehow unavailable.
using AlphaBlendFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

AlphaBlendFn alpha_blend_fn()
{
    static AlphaBlendFn fn = []() -> AlphaBlendFn {
        HMODULE module = GetModuleHandleW(L"msimg32.dll");
        if (module == nullptr) {
            module = LoadLibraryW(L"msimg32.dll");
        }
        if (module == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<AlphaBlendFn>(
            reinterpret_cast<void*>(GetProcAddress(module, "AlphaBlend")));
    }();
    return fn;
}

int rect_width(const RECT& r)
{
    return static_cast<int>(r.right - r.left);
}

int rect_height(const RECT& r)
{
    return static_cast<int>(r.bottom - r.top);
}

} // namespace

CoverArt::CoverArt()
    // Single-track surface (transport, Player cover, tray tile): a handful of
    // recent tracks is plenty; large covers stay bounded to a couple of MB.
    : cache_(4, 2ull * 1024ull * 1024ull)
{
}

void CoverArt::ensure_worker_locked()
{
    if (worker_.joinable() && worker_done_) {
        worker_.join();
        worker_ = std::thread();
        worker_done_ = false;
    }
    if (!worker_.joinable()) {
        worker_done_ = false;
        worker_ = std::thread([this]() { worker_main(); });
    }
}

CoverArt::~CoverArt()
{
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        quit_ = true;
    }
    request_cv_.notify_all();
    if (worker_.joinable())
        worker_.join();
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

void CoverArt::set_on_ready(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    on_ready_ = std::move(callback);
}

void CoverArt::worker_main()
{
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
        ArtworkCache worker_cache(4, 512ull * 1024ull);
        for (;;) {
            Request request;
            {
                std::unique_lock<std::mutex> lock(request_mutex_);
                const bool has_work = request_cv_.wait_for(
                    lock, std::chrono::seconds(3),
                    [this]() { return quit_ || has_request_; });
                if (!has_work || quit_) {
                    if (!quit_)
                        worker_done_ = true;
                    break;
                }
                request = std::move(pending_);
                pending_ = Request{};
                has_request_ = false;
            }
            HBITMAP preview = worker_cache.get_thumbnail_for_path(request.path, request.edge);
            HBITMAP transferred =
                preview ? worker_cache.take_thumbnail_for_path(request.path, request.edge)
                        : nullptr;
            if (preview && !transferred) {
                worker_cache.clear();
                continue; // transient race; leave the path to be requested again
            }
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
    }
    if (SUCCEEDED(co_hr))
        CoUninitialize();
}

void CoverArt::drain_results()
{
    std::vector<Result> batch;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        batch.swap(results_);
    }
    for (Result& result : batch) {
        cache_.adopt_thumbnail_for_path(result.path, result.edge, result.bitmap);
        if (result.path == last_scheduled_path_ && result.edge == last_scheduled_edge_) {
            last_scheduled_path_.clear();
            last_scheduled_edge_ = 0;
        }
    }
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (worker_.joinable() && worker_done_) {
        worker_.join();
        worker_ = std::thread();
        worker_done_ = false;
    }
}

HBITMAP CoverArt::lookup_or_schedule(const std::wstring& path, int edge_px)
{
    edge_px = artwork_bucket_edge(edge_px);
    drain_results();
    if (path.empty())
        return nullptr;
    bool known_negative = false;
    HBITMAP bitmap = cache_.lookup_cached_for_path(path, edge_px, known_negative);
    if (bitmap != nullptr || known_negative)
        return bitmap;
    if (path == last_scheduled_path_ && edge_px == last_scheduled_edge_)
        return nullptr; // decode already queued or in flight
    last_scheduled_path_ = path;
    last_scheduled_edge_ = edge_px;
    {
        std::lock_guard<std::mutex> lock(request_mutex_);
        pending_.path = path;
        pending_.edge = edge_px;
        has_request_ = true;
        ensure_worker_locked();
    }
    request_cv_.notify_one();
    return nullptr;
}

bool CoverArt::has_art(const std::wstring& path, int edge_px)
{
    return lookup_or_schedule(path, edge_px) != nullptr;
}

void CoverArt::clear()
{
    cache_.clear();
    last_scheduled_path_.clear();
    last_scheduled_edge_ = 0;
    std::lock_guard<std::mutex> lock(request_mutex_);
    if (worker_.joinable() && worker_done_) {
        worker_.join();
        worker_ = std::thread();
        worker_done_ = false;
    }
}

bool CoverArt::paint(Canvas& canvas, const Theme& theme, const std::wstring& path, const RECT& rect,
                     int corner_radius_logical)
{
    if (path.empty() || !canvas.dc()) {
        return false;
    }
    const int w = rect_width(rect);
    const int h = rect_height(rect);
    if (w <= 0 || h <= 0) {
        return false;
    }

    (void)theme;
    HBITMAP bitmap = lookup_or_schedule(path, std::min(w, h));
    if (bitmap == nullptr) {
        return false;
    }

    // Paint edge-to-edge over the current surface and clip to the rounded
    // rect; no card/border ring so covers never get a pale halo on any row or
    // pane background. The decoded thumbnail already fits this box, so a match
    // blits 1:1 without a second resample.
    const int radius = std::max(0, canvas.s(corner_radius_logical));
    const int avail_w = w;
    const int avail_h = h;

    BITMAP bm{};
    if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        return true;
    }

    const int bw = bm.bmWidth;
    const int bh = bm.bmHeight;
    // Cover-fit: fill the box edge-to-edge from the centered square
    // crop of the source (never letterboxed, never deformed).
    const int side = std::min(bw, bh);
    const int sx = (bw - side) / 2;
    const int sy = (bh - side) / 2;
    const int dw = avail_w;
    const int dh = avail_h;
    const int ox = canvas.origin_x();
    const int oy = canvas.origin_y();
    const int dx = static_cast<int>(rect.left) - ox;
    const int dy = static_cast<int>(rect.top) - oy;

    HRGN rgn = CreateRoundRectRgn(rect.left - ox, rect.top - oy, rect.right - ox,
                                  rect.bottom - oy, radius * 2, radius * 2);
    HDC target = canvas.dc();
    HDC mem = CreateCompatibleDC(target);
    if (mem != nullptr) {
        HGDIOBJ old_bitmap = SelectObject(mem, bitmap);
        // Flush the Canvas's direct pixel writes (card fill) before GDI draws.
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
            bf.AlphaFormat = AC_SRC_ALPHA; // premultiplied BGRA source
            blend(target, dx, dy, dw, dh, mem, sx, sy, side, side, bf);
        } else {
            StretchBlt(target, dx, dy, dw, dh, mem, sx, sy, side, side, SRCCOPY);
        }
        if (saved_dc != 0) {
            RestoreDC(target, saved_dc);
        }
        canvas.sync_gdi();
        SelectObject(mem, old_bitmap);
        DeleteDC(mem);
    }
    if (rgn != nullptr) {
        DeleteObject(rgn);
    }
    return true;
}
