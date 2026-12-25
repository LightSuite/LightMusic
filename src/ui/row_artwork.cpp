#include "row_artwork.h"

#include <algorithm>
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
{
    const unsigned hw = std::thread::hardware_concurrency();
    const unsigned count = std::clamp(hw == 0 ? 2u : hw, 2u, 4u);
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
    for (Result& result : leftovers) {
        if (result.bitmap)
            DeleteObject(result.bitmap);
    }
}

void RowArtwork::set_on_ready(std::function<void()> callback)
{
    std::lock_guard<std::mutex> lock(callback_mutex_);
    on_ready_ = std::move(callback);
}

void RowArtwork::worker_main()
{
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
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
        HBITMAP preview = worker_cache.get_thumbnail_for_path(request.path, request.edge);
        HBITMAP transferred =
            preview ? worker_cache.take_thumbnail_for_path(request.path, request.edge) : nullptr;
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
    drain_results();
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
    if (path.empty() || !canvas.dc())
        return false;
    const int w = static_cast<int>(rect.right - rect.left);
    const int h = static_cast<int>(rect.bottom - rect.top);
    if (w <= 0 || h <= 0)
        return false;
    HBITMAP bitmap = lookup_or_schedule(path, std::min(w, h));
    if (bitmap == nullptr)
        return false;

    const int radius = std::max(0, canvas.s(corner_radius_logical));
    const int edge = std::max(1, canvas.s(1));
    canvas.ring(rect.left, rect.top, rect.right, rect.bottom, radius, edge, theme.border,
                theme.card);
    RECT inner{ rect.left + edge, rect.top + edge, rect.right - edge, rect.bottom - edge };
    const int avail_w = static_cast<int>(inner.right - inner.left);
    const int avail_h = static_cast<int>(inner.bottom - inner.top);
    if (avail_w <= 0 || avail_h <= 0)
        return true;
    BITMAP bm{};
    if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0)
        return true;
    const int bw = bm.bmWidth;
    const int bh = bm.bmHeight;
    const double scale =
        std::min(static_cast<double>(avail_w) / bw, static_cast<double>(avail_h) / bh);
    int dw = std::clamp(static_cast<int>(std::lround(bw * scale)), 1, avail_w);
    int dh = std::clamp(static_cast<int>(std::lround(bh * scale)), 1, avail_h);
    const int ox = canvas.origin_x();
    const int oy = canvas.origin_y();
    const int dx = inner.left + (avail_w - dw) / 2 - ox;
    const int dy = inner.top + (avail_h - dh) / 2 - oy;

    const int inner_radius = std::max(0, radius - edge);
    HRGN rgn = CreateRoundRectRgn(inner.left - ox, inner.top - oy, inner.right - ox,
                                  inner.bottom - oy, inner_radius * 2, inner_radius * 2);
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
