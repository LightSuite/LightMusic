#pragma once
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include <objbase.h>
#include "gfx.h"
#include "platform/artwork_cache.h"

// Shared helpers for background artwork workers (CoverArt, RowArtwork).
namespace artwork_blit {
// AlphaBlend lives in msimg32.dll (not linked directly); resolve once and fall
// back to an opaque StretchBlt if the export is unavailable.
using AlphaBlendFn = BOOL(WINAPI*)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);
inline AlphaBlendFn alpha_blend_fn() {
    static AlphaBlendFn fn = []() -> AlphaBlendFn {
        HMODULE module = GetModuleHandleW(L"msimg32.dll");
        if (module == nullptr) module = LoadLibraryW(L"msimg32.dll");
        if (module == nullptr) return nullptr;
        return reinterpret_cast<AlphaBlendFn>(reinterpret_cast<void*>(GetProcAddress(module, "AlphaBlend")));
    }();
    return fn;
}
// Draws `bitmap` from a caller-created compatible DC into the canvas clipped to the
// rounded rect, preferring premultiplied AlphaBlend.
inline void blit_rounded_gdi(Canvas& canvas, HBITMAP bitmap, const RECT& rect, int radius, int dx,
                             int dy, int dw, int dh, int sx, int sy, int sw, int sh) {
    const int ox = canvas.origin_x(), oy = canvas.origin_y();
    HRGN rgn = CreateRoundRectRgn(rect.left - ox, rect.top - oy, rect.right - ox, rect.bottom - oy, radius * 2, radius * 2);
    HDC target = canvas.dc(), mem = CreateCompatibleDC(target);
    if (mem != nullptr) {
        HGDIOBJ old_bitmap = SelectObject(mem, bitmap);
        canvas.sync_gdi(); // flush direct pixel writes (card fill) before GDI draws
        int saved_dc = 0;
        if (rgn != nullptr) { saved_dc = SaveDC(target); SelectClipRgn(target, rgn); }
        IntersectClipRect(target, 0, 0, canvas.width(), canvas.height());
        if (const AlphaBlendFn blend = alpha_blend_fn()) {
            BLENDFUNCTION bf{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA }; // premultiplied BGRA source
            blend(target, dx, dy, dw, dh, mem, sx, sy, sw, sh, bf);
        } else {
            StretchBlt(target, dx, dy, dw, dh, mem, sx, sy, sw, sh, SRCCOPY);
        }
        if (saved_dc != 0) RestoreDC(target, saved_dc);
        canvas.sync_gdi();
        SelectObject(mem, old_bitmap);
        DeleteDC(mem);
    }
    if (rgn != nullptr) DeleteObject(rgn);
}
// Initializes COM (MTA) for a background artwork worker thread.
struct ComInitGuard {
    HRESULT hr = E_FAIL;
    ComInitGuard() { hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); }
    ~ComInitGuard() { if (SUCCEEDED(hr)) CoUninitialize(); }
    ComInitGuard(const ComInitGuard&) = delete;
    ComInitGuard& operator=(const ComInitGuard&) = delete;
};
struct ThumbnailTransfer { bool previewed = false; HBITMAP bitmap = nullptr; };
// Takes ownership of the worker cache's decoded thumbnail for one request.
inline ThumbnailTransfer take_worker_thumbnail(ArtworkCache& worker_cache, const std::wstring& path, int edge) {
    HBITMAP preview = worker_cache.get_thumbnail_for_path(path, edge);
    HBITMAP bitmap = preview ? worker_cache.take_thumbnail_for_path(path, edge) : nullptr;
    return ThumbnailTransfer{ preview != nullptr, bitmap };
}
template <typename Result>
void push_result(std::mutex& result_mutex, std::vector<Result>& results, std::wstring path, int edge, HBITMAP bitmap) {
    std::lock_guard<std::mutex> lock(result_mutex);
    results.push_back(Result{ std::move(path), edge, bitmap });
}
inline void notify_ready(std::mutex& callback_mutex, const std::function<void()>& on_ready) {
    std::function<void()> callback;
    { std::lock_guard<std::mutex> lock(callback_mutex); callback = on_ready; }
    if (callback) callback();
}
template <typename Result>
void delete_leftover_bitmaps(std::vector<Result>& results) {
    for (Result& result : results) if (result.bitmap) DeleteObject(result.bitmap);
}
} // namespace artwork_blit
