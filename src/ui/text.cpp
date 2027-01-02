#include "text.h"
#include "gfx.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

#include <initguid.h>
#include <dwrite.h>
#include <dwrite_1.h>

namespace {

IDWriteFactory* g_factory = nullptr;
IDWriteGdiInterop* g_gdi_interop = nullptr;
IDWriteFontCollection* g_font_collection = nullptr;
IDWriteRenderingParams* g_rendering_params = nullptr;

// Render-harness diagnostics (disabled unless text_stats_reset was called).
std::atomic<bool> g_stats_on{ false };
std::atomic<unsigned long long> g_stat_draws{ 0 };
std::atomic<unsigned long long> g_stat_glyph_pixels{ 0 };
std::atomic<unsigned long long> g_stat_zero_ink{ 0 };
std::atomic<unsigned long long> g_stat_missing_glyph{ 0 };
std::atomic<unsigned long long> g_stat_rejected{ 0 };

void stat_rejected()
{
    if (g_stats_on.load(std::memory_order_relaxed))
        g_stat_rejected.fetch_add(1, std::memory_order_relaxed);
}

bool text_has_visible_chars(const std::wstring& text)
{
    for (wchar_t c : text) {
        if (c > L' ' && c != 0x00A0)
            return true;
    }
    return false;
}

void stat_record(bool visible, unsigned long long covered, unsigned int missing)
{
    if (!g_stats_on.load(std::memory_order_relaxed))
        return;
    g_stat_draws.fetch_add(1, std::memory_order_relaxed);
    g_stat_glyph_pixels.fetch_add(covered, std::memory_order_relaxed);
    if (missing > 0)
        g_stat_missing_glyph.fetch_add(1, std::memory_order_relaxed);
    if (covered == 0 && visible)
        g_stat_zero_ink.fetch_add(1, std::memory_order_relaxed);
}

struct FormatEntry {
    std::wstring face;
    float pixel_size = 0.0f;
    int weight = 400;
    DWRITE_TEXT_ALIGNMENT horizontal = DWRITE_TEXT_ALIGNMENT_LEADING;
    DWRITE_PARAGRAPH_ALIGNMENT vertical = DWRITE_PARAGRAPH_ALIGNMENT_NEAR;
    IDWriteTextFormat* format = nullptr;
    IDWriteInlineObject* ellipsis = nullptr;
};

/* DirectWrite text formats are immutable and relatively costly to build; the
   UI draws a few hundred cells per frame, so keep one entry per distinct
   font/alignment combination instead of recreating them for every cell. */
std::vector<FormatEntry> g_formats;
size_t g_last_format_index = static_cast<size_t>(-1);

constexpr size_t kMaxMeasureCache = 2048;
constexpr size_t kMaxLayoutCache = 512;

struct MeasureKey {
    std::wstring face;
    float pixel_size = 0.0f;
    int weight = 400;
    std::wstring text;
    bool operator==(const MeasureKey& other) const
    {
        return weight == other.weight && pixel_size == other.pixel_size &&
               face == other.face && text == other.text;
    }
};

struct MeasureKeyHash {
    size_t operator()(const MeasureKey& key) const
    {
        size_t h = std::hash<std::wstring>()(key.text);
        h ^= std::hash<std::wstring>()(key.face) + 0x9e3779b9u + (h << 6) + (h >> 2);
        h ^= std::hash<float>()(key.pixel_size) + 0x9e3779b9u + (h << 6) + (h >> 2);
        h ^= std::hash<int>()(key.weight) + 0x9e3779b9u + (h << 6) + (h >> 2);
        return h;
    }
};

std::unordered_map<MeasureKey, SIZE, MeasureKeyHash> g_measure_cache;

struct LayoutKey {
    std::wstring face;
    float pixel_size = 0.0f;
    int weight = 400;
    int horizontal = 0;
    int vertical = 0;
    int width = 0;
    int height = 0;
    bool ellipsis = false;
    std::wstring text;
    bool operator==(const LayoutKey& other) const
    {
        return weight == other.weight && pixel_size == other.pixel_size &&
               horizontal == other.horizontal && vertical == other.vertical &&
               width == other.width && height == other.height &&
               ellipsis == other.ellipsis && face == other.face && text == other.text;
    }
};

struct LayoutKeyHash {
    size_t operator()(const LayoutKey& key) const
    {
        size_t h = std::hash<std::wstring>()(key.text);
        auto mix = [&h](size_t v) {
            h ^= v + 0x9e3779b9u + (h << 6) + (h >> 2);
        };
        mix(std::hash<std::wstring>()(key.face));
        mix(std::hash<float>()(key.pixel_size));
        mix(std::hash<int>()(key.weight));
        mix(std::hash<int>()(key.horizontal));
        mix(std::hash<int>()(key.vertical));
        mix(std::hash<int>()(key.width));
        mix(std::hash<int>()(key.height));
        mix(std::hash<bool>()(key.ellipsis));
        return h;
    }
};

struct LayoutEntry {
    IDWriteTextLayout* layout = nullptr;
    int rel_left = 0;
    int rel_top = 0;
    int rel_right = 0;
    int rel_bottom = 0;
    // Box the layout was created with. Cache hits at a different box size
    // shift the draw origin by the delta (see text_draw) so alignment stays
    // pixel-identical without rebuilding the layout per size step.
    int created_width = 0;
    int created_height = 0;
};

std::unordered_map<LayoutKey, LayoutEntry, LayoutKeyHash> g_layout_cache;

// Rasterized glyph coverage cache: per-channel coverage (white-on-black
// render) keyed by the layout key, composited arithmetically at any
// position/color. During splitter drags and resizes the same strings are
// redrawn dozens of times per second at shifted positions; re-rasterizing
// every glyph with DirectWrite per frame was the dominant repaint cost.
// Coverage per channel is a property of glyph+subpixel phase, and the
// integer width compensation preserves phase, so boxes stay valid.
struct GlyphRun {
    int y = 0;
    int x0 = 0;
    int x1 = 0;
};
struct GlyphBox {
    int w = 0;
    int h = 0;
    int rel_left = 0;
    int rel_top = 0;
    int created_width = 0;
    unsigned long long covered = 0;   // pixels with any glyph coverage
    unsigned int missing_glyphs = 0;  // .notdef glyph runs counted at capture
    std::vector<uint8_t> cov; // w*h*3, RGB coverage bytes
    std::vector<GlyphRun> runs;
};
constexpr size_t kMaxGlyphCache = 512;
// Byte budget for the coverage payloads (w*h*3 each): the entry cap alone
// allowed large boxes, so eviction tracks the retained bytes too. Kept tight
// because browsing/searching refreshes the working set of strings constantly.
constexpr size_t kMaxGlyphCacheBytes = 1u * 1024u * 1024u;
std::unordered_map<LayoutKey, GlyphBox, LayoutKeyHash> g_glyph_cache;
size_t g_glyph_cache_bytes = 0;

// Ellipsis trim results per (font, text, width): during splitter drags the
// width changes every step, and re-running the bisection (~8 measures with
// candidate allocations) per overflowing cell per step was pure waste when
// the same (text, width) repeats across drags/repaints.
struct TrimKey {
    std::wstring face;
    float pixel_size = 0.0f;
    int weight = 400;
    int width = 0;
    std::wstring text;
    bool operator==(const TrimKey& o) const
    {
        return weight == o.weight && pixel_size == o.pixel_size && width == o.width &&
               face == o.face && text == o.text;
    }
};
struct TrimKeyHash {
    size_t operator()(const TrimKey& k) const
    {
        size_t h = std::hash<std::wstring>()(k.text);
        auto mix = [&h](size_t v) {
            h ^= v + 0x9e3779b9u + (h << 6) + (h >> 2);
        };
        mix(std::hash<std::wstring>()(k.face));
        mix(std::hash<float>()(k.pixel_size));
        mix(static_cast<size_t>(k.weight));
        mix(static_cast<size_t>(k.width));
        return h;
    }
};
constexpr size_t kMaxTrimCache = 512;
std::unordered_map<TrimKey, std::wstring, TrimKeyHash> g_trim_cache;

void clear_layout_cache()
{
    for (auto& item : g_layout_cache) {
        if (item.second.layout)
            item.second.layout->Release();
    }
    g_layout_cache.clear();
}

// Partial eviction keeps the hot layouts cached while bounding memory; a full
// clear forces every visible cell to re-layout after the cap is reached.
void evict_some_layouts()
{
    size_t index = 0;
    for (auto it = g_layout_cache.begin(); it != g_layout_cache.end();) {
        if ((index++ & 3u) == 0) {
            if (it->second.layout)
                it->second.layout->Release();
            it = g_layout_cache.erase(it);
        } else {
            ++it;
        }
    }
}

template <typename Map>
void evict_some_entries(Map& cache)
{
    size_t index = 0;
    for (auto it = cache.begin(); it != cache.end();) {
        if ((index++ & 3u) == 0)
            it = cache.erase(it);
        else
            ++it;
    }
}

size_t glyph_box_bytes(const GlyphBox& box)
{
    return box.cov.size() + box.runs.size() * sizeof(GlyphRun);
}

// Evicts glyph boxes until `needed` more bytes fit the budget (and the entry
// cap holds). Entries are dropped from the unordered_map front, matching the
// arbitrary-order partial eviction the other caches use.
void evict_glyphs_for(size_t needed)
{
    while (!g_glyph_cache.empty() &&
           (g_glyph_cache_bytes + needed > kMaxGlyphCacheBytes ||
            g_glyph_cache.size() >= kMaxGlyphCache)) {
        auto it = g_glyph_cache.begin();
        g_glyph_cache_bytes -= glyph_box_bytes(it->second);
        g_glyph_cache.erase(it);
    }
}

void clear_text_caches()
{
    g_measure_cache.clear();
    g_trim_cache.clear();
    g_glyph_cache.clear();
    g_glyph_cache_bytes = 0;
    clear_layout_cache();
}

// Swaps with an empty map so the bucket arrays are returned too, not just the
// entries (keeps heap/working-set footprint at its idle floor after trimming).
template <typename Map>
void release_map_storage(Map& cache)
{
    Map empty;
    cache.swap(empty);
}

bool format_matches(const FormatEntry& entry, const UiFont& font, DWRITE_TEXT_ALIGNMENT horizontal,
                    DWRITE_PARAGRAPH_ALIGNMENT vertical)
{
    return entry.weight == font.weight && entry.pixel_size == font.pixel_size &&
           entry.horizontal == horizontal && entry.vertical == vertical && entry.face == font.face;
}

bool family_available(const wchar_t* face)
{
    if (!g_font_collection || !face)
        return false;
    UINT32 index = 0;
    BOOL exists = FALSE;
    return SUCCEEDED(g_font_collection->FindFamilyName(face, &index, &exists)) && exists;
}

FormatEntry* get_format(const UiFont& font, DWRITE_TEXT_ALIGNMENT horizontal,
                        DWRITE_PARAGRAPH_ALIGNMENT vertical)
{
    if (!g_factory || font.face.empty() || font.pixel_size <= 0.0f)
        return nullptr;

    if (g_last_format_index < g_formats.size() &&
        format_matches(g_formats[g_last_format_index], font, horizontal, vertical)) {
        return &g_formats[g_last_format_index];
    }

    for (size_t i = 0; i < g_formats.size(); ++i) {
        if (format_matches(g_formats[i], font, horizontal, vertical)) {
            // NOTE: no move-to-front reordering here. Callers hold the
            // returned FormatEntry* across nested get_format calls (e.g.
            // text_measure during ellipsis trimming); swapping entries would
            // silently change which format the caller's pointer refers to.
            g_last_format_index = i;
            return &g_formats[i];
        }
    }

    IDWriteTextFormat* format = nullptr;
    const HRESULT hr = g_factory->CreateTextFormat(
        font.face.c_str(), nullptr, static_cast<DWRITE_FONT_WEIGHT>(font.weight),
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, font.pixel_size,
        L"en-us", &format);
    if (FAILED(hr) || !format)
        return nullptr;
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetTextAlignment(horizontal);
    format->SetParagraphAlignment(vertical);

    FormatEntry entry;
    entry.face = font.face;
    entry.pixel_size = font.pixel_size;
    entry.weight = font.weight;
    entry.horizontal = horizontal;
    entry.vertical = vertical;
    entry.format = format;
    g_factory->CreateEllipsisTrimmingSign(format, &entry.ellipsis);
    g_formats.push_back(std::move(entry));
    g_last_format_index = g_formats.size() - 1;
    return &g_formats.back();
}

class BitmapTextRenderer : public IDWriteTextRenderer {
public:
    BitmapTextRenderer(IDWriteBitmapRenderTarget* target, IDWriteRenderingParams* params,
                       COLORREF color, unsigned int* missing_out = nullptr)
        : target_(target), params_(params), color_(color), missing_out_(missing_out)
    {
    }

    virtual ~BitmapTextRenderer() = default;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override
    {
        if (!object)
            return E_POINTER;
        if (IsEqualGUID(riid, IID_IUnknown) ||
            IsEqualGUID(riid, IID_IDWritePixelSnapping) ||
            IsEqualGUID(riid, IID_IDWriteTextRenderer)) {
            *object = static_cast<IDWriteTextRenderer*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return ++references_;
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG remaining = --references_;
        if (remaining == 0)
            delete this;
        return remaining;
    }

    HRESULT STDMETHODCALLTYPE IsPixelSnappingDisabled(void*, BOOL* disabled) override
    {
        if (!disabled)
            return E_POINTER;
        /* Snap glyph origins and baselines to the pixel grid like native
           Win32/DirectWrite text: fractional positions (zoom scales, centered
           paragraphs) otherwise get subpixel antialiasing and read as blurry. */
        *disabled = FALSE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetCurrentTransform(void*, DWRITE_MATRIX* transform) override
    {
        return target_->GetCurrentTransform(transform);
    }

    HRESULT STDMETHODCALLTYPE GetPixelsPerDip(void*, FLOAT* pixels_per_dip) override
    {
        if (!pixels_per_dip)
            return E_POINTER;
        *pixels_per_dip = target_->GetPixelsPerDip();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawGlyphRun(void*, FLOAT baseline_x, FLOAT baseline_y,
                                           DWRITE_MEASURING_MODE measuring_mode,
                                           const DWRITE_GLYPH_RUN* glyph_run,
                                           const DWRITE_GLYPH_RUN_DESCRIPTION*,
                                           IUnknown*) override
    {
        if (missing_out_ && glyph_run) {
            for (UINT32 i = 0; i < glyph_run->glyphCount; ++i) {
                if (glyph_run->glyphIndices[i] == 0)
                    ++*missing_out_;
            }
        }
        return target_->DrawGlyphRun(baseline_x, baseline_y, measuring_mode, glyph_run,
                                     params_, color_, nullptr);
    }

    HRESULT STDMETHODCALLTYPE DrawUnderline(void*, FLOAT, FLOAT, const DWRITE_UNDERLINE*,
                                            IUnknown*) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawStrikethrough(void*, FLOAT, FLOAT,
                                                const DWRITE_STRIKETHROUGH*,
                                                IUnknown*) override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE DrawInlineObject(void*, FLOAT, FLOAT, IDWriteInlineObject*,
                                               BOOL, BOOL, IUnknown*) override
    {
        return S_OK;
    }

private:
    ULONG references_ = 1;
    IDWriteBitmapRenderTarget* target_;
    IDWriteRenderingParams* params_;
    COLORREF color_;
    unsigned int* missing_out_ = nullptr;
};

} // namespace

bool text_init()
{
    if (g_factory)
        return true;

    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, IID_IDWriteFactory,
                                   reinterpret_cast<IUnknown**>(&g_factory))) ||
        !g_factory) {
        g_factory = nullptr;
        return false;
    }
    if (FAILED(g_factory->GetGdiInterop(&g_gdi_interop)) || !g_gdi_interop) {
        g_factory->Release();
        g_factory = nullptr;
        g_gdi_interop = nullptr;
        return false;
    }
    g_factory->GetSystemFontCollection(&g_font_collection, FALSE);
    g_factory->CreateRenderingParams(&g_rendering_params);
    return true;
}

void text_release_caches()
{
    text_release_thread_target();
    release_map_storage(g_measure_cache);
    release_map_storage(g_trim_cache);
    release_map_storage(g_glyph_cache);
    g_glyph_cache_bytes = 0;
    clear_layout_cache();
    release_map_storage(g_layout_cache);
}

void text_shutdown()
{
    Canvas::release_thread_cache();
    clear_text_caches();
    for (FormatEntry& entry : g_formats) {
        if (entry.ellipsis)
            entry.ellipsis->Release();
        if (entry.format)
            entry.format->Release();
    }
    g_formats.clear();
    g_last_format_index = static_cast<size_t>(-1);
    if (g_rendering_params) {
        g_rendering_params->Release();
        g_rendering_params = nullptr;
    }
    if (g_gdi_interop) {
        g_gdi_interop->Release();
        g_gdi_interop = nullptr;
    }
    if (g_factory) {
        g_factory->Release();
        g_factory = nullptr;
    }
    g_font_collection = nullptr;
}

UiFont make_ui_font(int logical_px, int weight, const wchar_t* preferred_face, int dpi)
{
    UiFont font;
    font.weight = weight;
    font.pixel_size = static_cast<float>(logical_px) * static_cast<float>(dpi > 0 ? dpi : 96) / 96.0f;

    const wchar_t* face = preferred_face ? preferred_face : L"Segoe UI";
    if (!family_available(face))
        face = L"Segoe UI";
    font.face = face;
    return font;
}

UiFont make_icon_font(int logical_px, int dpi)
{
    UiFont font;
    font.weight = 400;
    font.pixel_size = static_cast<float>(logical_px) * static_cast<float>(dpi > 0 ? dpi : 96) / 96.0f;

    const wchar_t* face = L"Segoe Fluent Icons";
    if (!family_available(face))
        face = L"Segoe MDL2 Assets";
    if (!family_available(face))
        face = L"Segoe UI Symbol";
    if (!family_available(face))
        face = L"Segoe UI";
    font.face = face;
    return font;
}

IDWriteBitmapRenderTarget* text_create_render_target(HDC reference_dc, int width, int height)
{
    if (!g_gdi_interop || !reference_dc || width <= 0 || height <= 0)
        return nullptr;

    IDWriteBitmapRenderTarget* target = nullptr;
    if (FAILED(g_gdi_interop->CreateBitmapRenderTarget(reference_dc, static_cast<UINT32>(width),
                                                       static_cast<UINT32>(height), &target)) ||
        !target)
        return nullptr;

    target->SetPixelsPerDip(1.0f);

    IDWriteBitmapRenderTarget1* target1 = nullptr;
    if (SUCCEEDED(target->QueryInterface(IID_IDWriteBitmapRenderTarget1,
                                         reinterpret_cast<void**>(&target1))) &&
        target1) {
        /* Match native Windows text rendering: use ClearType subpixel
           antialiasing when the system has it enabled (default), grayscale
           only when the user disabled it. The seeded canvas background makes
           the fringe blending accurate on light and dark fills. */
        const float clear_type_level = g_rendering_params
                                           ? g_rendering_params->GetClearTypeLevel()
                                           : 0.0f;
        target1->SetTextAntialiasMode(clear_type_level > 0.0f
                                          ? DWRITE_TEXT_ANTIALIAS_MODE_CLEARTYPE
                                          : DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        target1->Release();
    }
    return target;
}

namespace {

/* DirectWrite's bitmap render target wraps a GDI DIB. When its internal
   bitmap is a 32-bpp DIB section, text seeding and copy-back can be done with
   direct per-row memory copies instead of two GDI BitBlt calls per text cell
   (the UI draws a few hundred cells per frame, so the GDI call overhead
   dominates interactive resize repaints). */
struct TargetDib {
    uint32_t* bits = nullptr;
    int stride = 0; // in uint32 elements from DC row 0 (may be negative)
    int width = 0;
    int height = 0;
};

/* The render target (and its DIB) is cached by the Canvas thread cache and
   lives across paints; resolving it per text cell costs a GetObject call
   each time. Cache the resolution by target pointer and invalidate on
   release so a recycled pointer can never serve stale dimensions. */
struct DibCache {
    IDWriteBitmapRenderTarget* target = nullptr;
    TargetDib dib;
};
thread_local DibCache g_dib_cache;

} // namespace

void text_release_render_target(IDWriteBitmapRenderTarget* target)
{
    if (target == g_dib_cache.target)
        g_dib_cache.target = nullptr;
    if (target)
        target->Release();
}

namespace {

// Small lazy per-thread DirectWrite capture surface. Glyphs are rendered at
// (0,0) into a box-sized target and copied to the canvas; this replaces the
// old full-window DirectWrite bitmap target (a second window-sized DIB).
struct ScratchTargetState {
    IDWriteBitmapRenderTarget* target = nullptr;
    int width = 0;
    int height = 0;
};
thread_local ScratchTargetState g_scratch_target;

int scratch_bucket(int value, int first, int limit)
{
    int bucket = first;
    while (bucket < value && bucket < limit)
        bucket <<= 1;
    return bucket >= value && bucket <= limit ? bucket : 0;
}

IDWriteBitmapRenderTarget* ensure_scratch_target(HDC reference_dc, int need_w, int need_h)
{
    if (!g_gdi_interop || !reference_dc || need_w <= 0 || need_h <= 0)
        return nullptr;
    if (g_scratch_target.target && g_scratch_target.width >= need_w &&
        g_scratch_target.height >= need_h)
        return g_scratch_target.target;
    const int bucket_w = scratch_bucket(need_w, 256, 8192);
    const int bucket_h = scratch_bucket(need_h, 64, 1024);
    if (bucket_w <= 0 || bucket_h <= 0)
        return nullptr;
    const int new_w = std::max(g_scratch_target.width, bucket_w);
    const int new_h = std::max(g_scratch_target.height, bucket_h);
    if (g_scratch_target.target) {
        text_release_render_target(g_scratch_target.target);
        g_scratch_target.target = nullptr;
    }
    g_scratch_target.width = 0;
    g_scratch_target.height = 0;
    IDWriteBitmapRenderTarget* target = text_create_render_target(reference_dc, new_w, new_h);
    if (!target)
        return nullptr;
    g_scratch_target.target = target;
    g_scratch_target.width = new_w;
    g_scratch_target.height = new_h;
    return target;
}

bool resolve_target_dib(IDWriteBitmapRenderTarget* target, HDC memory_dc, TargetDib& out)
{
    if (g_dib_cache.target == target) {
        out = g_dib_cache.dib;
        return out.bits != nullptr;
    }
    out = TargetDib{};
    const HBITMAP bitmap = static_cast<HBITMAP>(GetCurrentObject(memory_dc, OBJ_BITMAP));
    if (bitmap) {
        DIBSECTION ds{};
        if (GetObjectW(bitmap, sizeof(ds), &ds) == sizeof(ds) && ds.dsBm.bmBits &&
            ds.dsBm.bmBitsPixel == 32 && ds.dsBmih.biBitCount == 32 &&
            (ds.dsBm.bmWidthBytes & 3) == 0 && ds.dsBm.bmWidth > 0 && ds.dsBm.bmHeight > 0) {
            /* Empirically DirectWrite's bitmap render target addresses
               scanlines in DC order: DC row y is memory row y regardless of
               the DIB's declared orientation, so no bottom-up row flip is
               applied here. */
            out.bits = static_cast<uint32_t*>(ds.dsBm.bmBits);
            out.stride = ds.dsBm.bmWidthBytes / 4;
            out.width = ds.dsBm.bmWidth;
            out.height = ds.dsBm.bmHeight;
        }
    }
    g_dib_cache.target = target;
    g_dib_cache.dib = out;
    return out.bits != nullptr;
}

} // namespace

void text_release_thread_target()
{
    if (g_scratch_target.target) {
        text_release_render_target(g_scratch_target.target);
        g_scratch_target.target = nullptr;
    }
    g_scratch_target.width = 0;
    g_scratch_target.height = 0;
}

void text_draw(HDC canvas_dc, int canvas_width, int canvas_height, uint32_t* canvas_pixels,
               int canvas_stride, const UiFont& font, const std::wstring& value, const RECT& rect,
               UINT format, COLORREF color, const RECT* clip)
{
    RECT clip_rect{ 0, 0, canvas_width, canvas_height };
    if (clip) {
        clip_rect.left = std::max<int>(clip_rect.left, clip->left);
        clip_rect.top = std::max<int>(clip_rect.top, clip->top);
        clip_rect.right = std::min<int>(clip_rect.right, clip->right);
        clip_rect.bottom = std::min<int>(clip_rect.bottom, clip->bottom);
    }
    if (clip_rect.right <= clip_rect.left || clip_rect.bottom <= clip_rect.top)
        return;
    if (!g_factory || !g_rendering_params || !canvas_dc || value.empty()) {
        if (!value.empty())
            stat_rejected();
        return;
    }

    const int layout_width = rect.right - rect.left;
    const int layout_height = rect.bottom - rect.top;
    if (layout_width <= 0 || layout_height <= 0)
        return;

    DWRITE_TEXT_ALIGNMENT horizontal = DWRITE_TEXT_ALIGNMENT_LEADING;
    if (format & DT_CENTER)
        horizontal = DWRITE_TEXT_ALIGNMENT_CENTER;
    else if (format & DT_RIGHT)
        horizontal = DWRITE_TEXT_ALIGNMENT_TRAILING;
    const DWRITE_PARAGRAPH_ALIGNMENT vertical = (format & DT_VCENTER)
                                                    ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER
                                                    : DWRITE_PARAGRAPH_ALIGNMENT_NEAR;

    FormatEntry* entry = get_format(font, horizontal, vertical);
    if (!entry || !entry->format) {
        stat_rejected();
        return;
    }
    // Copy the format pointer by value: the ellipsis trim below calls
    // text_measure -> get_format, which may push_back and reallocate
    // g_formats, invalidating `entry`. The COM pointer value stays valid
    // (the entry is moved, not destroyed, by reallocation).
    IDWriteTextFormat* text_format = entry->format;

    /* Ellipsis trimming is done here instead of through IDWriteTextLayout so
       it behaves consistently for single-line layouts: only overflowing
       strings pay for the extra measurements. */
    std::wstring trimmed;
    const std::wstring* text = &value;
    if ((format & DT_END_ELLIPSIS) && text_measure(font, value).cx > layout_width) {
        TrimKey trim_key;
        trim_key.face = font.face;
        trim_key.pixel_size = font.pixel_size;
        trim_key.weight = font.weight;
        trim_key.width = layout_width;
        trim_key.text = value;
        auto trim_cached = g_trim_cache.find(trim_key);
        if (trim_cached != g_trim_cache.end()) {
            trimmed = trim_cached->second;
            text = &trimmed;
        } else {
        static const std::wstring kEllipsis = L"\u2026";
        size_t lo = 0;
        size_t hi = value.size();
        while (lo < hi) {
            const size_t mid = (lo + hi + 1) / 2;
            size_t cut = mid;
            if (cut > 0 && value[cut - 1] >= 0xD800 && value[cut - 1] <= 0xDBFF)
                --cut;
            const std::wstring candidate = value.substr(0, cut) + kEllipsis;
            if (text_measure(font, candidate).cx <= layout_width)
                lo = mid;
            else
                hi = mid - 1;
        }
        size_t cut = lo;
        if (cut > 0 && value[cut - 1] >= 0xD800 && value[cut - 1] <= 0xDBFF)
            --cut;
        while (cut > 0 && value[cut - 1] == L' ')
            --cut;
        trimmed = value.substr(0, cut) + kEllipsis;
        if (text_measure(font, trimmed).cx > layout_width) {
            // Extremely narrow cell: only keep the ellipsis if it fits.
            trimmed = text_measure(font, kEllipsis).cx <= layout_width ? kEllipsis
                                                                       : std::wstring();
        }
        if (g_trim_cache.size() >= kMaxTrimCache)
            evict_some_entries(g_trim_cache);
        g_trim_cache.emplace(std::move(trim_key), trimmed);
        text = &trimmed;
        }
    }
    if (text->empty() && (format & DT_END_ELLIPSIS)) {
        /* Nothing fits; skip drawing rather than overflowing the cell. */
        return;
    }

    /* Width is dropped from the cache key for every alignment: single-line
       no-wrap text only depends on box width through its alignment offset,
       which text_draw compensates at draw time, so resizing a sidebar or
       window reuses every label layout instead of rebuilding hundreds of
       them per size step. Height stays in the key: row/header heights do
       not change during horizontal drags, and reusing a layout across
       different box heights (subtitle vs full-row cell) misplaced glyphs
       vertically in practice. The ellipsis-trimmed text above still depends
       on the current width. */
    LayoutKey key;
    key.face = font.face;
    key.pixel_size = font.pixel_size;
    key.weight = font.weight;
    key.horizontal = static_cast<int>(horizontal);
    key.vertical = static_cast<int>(vertical);
    key.width = 0;
    key.height = layout_height;
    key.ellipsis = (format & DT_END_ELLIPSIS) != 0;
    key.text = *text;

    // Composite cached glyph coverage. DirectWrite blends ClearType in
    // linear light: coverage is extracted from a black-on-white capture as
    // cov_lin = 1 - decode_srgb(px), and composited as
    // encode(fg_lin*cov_lin + dst_lin*(1-cov_lin)) with sRGB transfer curves
    // (LUTs). Blending the extracted bytes directly in gamma space produced
    // rainbow fringes (verified: max error 58/255 gamma-space vs 2/255 here).
    auto composite_glyphs = [&](const GlyphBox& box, int draw_l, int draw_t) {
        static const float* s2l = []() {
            static float table[256];
            for (int i = 0; i < 256; ++i) {
                const double c = i / 255.0;
                table[i] = static_cast<float>(c <= 0.04045 ? c / 12.92
                                                           : std::pow((c + 0.055) / 1.055, 2.4));
            }
            return table;
        }();
        static const uint8_t* l2s = []() {
            static uint8_t table[4096];
            for (int i = 0; i < 4096; ++i) {
                const double c = i / 4095.0;
                const double s = c <= 0.0031308 ? 12.92 * c : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
                table[i] = static_cast<uint8_t>(std::clamp(s * 255.0 + 0.5, 0.0, 255.0));
            }
            return table;
        }();
        const float frl = s2l[GetRValue(color)];
        const float fgl = s2l[GetGValue(color)];
        const float fbl = s2l[GetBValue(color)];
        const int bx0 = draw_l + box.rel_left;
        const int by0 = draw_t + box.rel_top;
        for (const GlyphRun& run : box.runs) {
            const int dy = by0 + run.y;
            if (dy < clip_rect.top || dy >= clip_rect.bottom)
                continue;
            uint32_t* drow = canvas_pixels + static_cast<size_t>(dy) * static_cast<size_t>(canvas_stride);
            const uint8_t* crow = &box.cov[static_cast<size_t>(run.y) * static_cast<size_t>(box.w) * 3];
            const int x_first = std::max<int>(run.x0, clip_rect.left - bx0);
            const int x_last = std::min<int>(run.x1, clip_rect.right - bx0);
            for (int x = x_first; x < x_last; ++x) {
                const int dx = bx0 + x;
                const uint8_t* c = crow + static_cast<size_t>(x) * 3;
                uint32_t& d = drow[dx];
                const float cov_r = 1.0f - s2l[c[0]];
                const float cov_g = 1.0f - s2l[c[1]];
                const float cov_b = 1.0f - s2l[c[2]];
                const float out_r = frl * cov_r + s2l[(d >> 16) & 255] * (1.0f - cov_r);
                const float out_g = fgl * cov_g + s2l[(d >> 8) & 255] * (1.0f - cov_g);
                const float out_b = fbl * cov_b + s2l[d & 255] * (1.0f - cov_b);
                const int ir = std::min(4095, std::max(0, static_cast<int>(out_r * 4095.0f + 0.5f)));
                const int ig = std::min(4095, std::max(0, static_cast<int>(out_g * 4095.0f + 0.5f)));
                const int ib = std::min(4095, std::max(0, static_cast<int>(out_b * 4095.0f + 0.5f)));
                d = (d & 0xFF000000u) | (static_cast<uint32_t>(l2s[ir]) << 16) |
                    (static_cast<uint32_t>(l2s[ig]) << 8) | static_cast<uint32_t>(l2s[ib]);
            }
        }
    };
    const bool visible_text = text_has_visible_chars(*text);
    if (canvas_pixels && canvas_stride != 0) {
        auto glyph_it = g_glyph_cache.find(key);
        if (glyph_it != g_glyph_cache.end()) {
            const GlyphBox& box = glyph_it->second;
            int dl = static_cast<int>(rect.left);
            if (horizontal == DWRITE_TEXT_ALIGNMENT_CENTER)
                dl += (layout_width - box.created_width) / 2;
            else if (horizontal == DWRITE_TEXT_ALIGNMENT_TRAILING)
                dl += layout_width - box.created_width;
            composite_glyphs(box, dl, static_cast<int>(rect.top));
            stat_record(visible_text, box.covered, box.missing_glyphs);
            return;
        }
    }

    auto cached = g_layout_cache.find(key);
    if (cached == g_layout_cache.end()) {
        IDWriteTextLayout* layout = nullptr;
        const HRESULT hr = g_factory->CreateTextLayout(
            text->c_str(), static_cast<UINT32>(text->size()), text_format,
            static_cast<FLOAT>(layout_width),
            static_cast<FLOAT>(layout_height > 0 ? layout_height : 1), &layout);
        if (FAILED(hr) || !layout) {
            stat_rejected();
            return;
        }

        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        LayoutEntry new_entry;
        new_entry.layout = layout;
        new_entry.created_width = layout_width;
        new_entry.created_height = layout_height;
        if (metrics.width <= 0.0f || metrics.height <= 0.0f) {
            new_entry.rel_left = 0;
            new_entry.rel_top = 0;
            new_entry.rel_right = layout_width;
            new_entry.rel_bottom = layout_height;
        } else {
            new_entry.rel_left = static_cast<int>(std::floor(metrics.left)) - 3;
            new_entry.rel_top = static_cast<int>(std::floor(metrics.top)) - 3;
            new_entry.rel_right =
                static_cast<int>(std::ceil(metrics.left + metrics.width)) + 3;
            new_entry.rel_bottom =
                static_cast<int>(std::ceil(metrics.top + metrics.height)) + 4;
        }
        if (g_layout_cache.size() >= kMaxLayoutCache)
            evict_some_layouts();
        cached = g_layout_cache.emplace(std::move(key), new_entry).first;
    }

    const LayoutEntry& layout_entry = cached->second;
    /* Compensate for the box-width delta between creation and this draw so
       center/trailing alignment lands at the same pixels. Height is part of
       the cache key, so no vertical compensation is needed (or wanted). */
    int draw_left = static_cast<int>(rect.left);
    int draw_top = static_cast<int>(rect.top);
    if (horizontal == DWRITE_TEXT_ALIGNMENT_CENTER)
        draw_left += (layout_width - layout_entry.created_width) / 2;
    else if (horizontal == DWRITE_TEXT_ALIGNMENT_TRAILING)
        draw_left += layout_width - layout_entry.created_width;
    (void)layout_entry.created_height;
    int box_left = std::clamp<int>(draw_left + layout_entry.rel_left, clip_rect.left, clip_rect.right);
    int box_top = std::clamp<int>(draw_top + layout_entry.rel_top, clip_rect.top, clip_rect.bottom);
    int box_right = std::clamp<int>(draw_left + layout_entry.rel_right, clip_rect.left, clip_rect.right);
    int box_bottom = std::clamp<int>(draw_top + layout_entry.rel_bottom, clip_rect.top, clip_rect.bottom);
    if (box_right <= box_left || box_bottom <= box_top)
        return;

    const int box_width = box_right - box_left;
    const int box_height = box_bottom - box_top;
    IDWriteBitmapRenderTarget* target = nullptr;
    HDC target_dc = nullptr;
    TargetDib dib;
    bool dib_ok = false;

    /* Glyph capture: render white-on-black once, store per-channel coverage,
       then composite onto the canvas. Subsequent paints (every drag step,
       scroll, timer tick) hit the cache above and skip DirectWrite
       rasterization entirely. */
    {
        const int gbw = layout_entry.rel_right - layout_entry.rel_left;
        const int gbh = layout_entry.rel_bottom - layout_entry.rel_top;
        const int gbx = draw_left + layout_entry.rel_left;
        const int gby = draw_top + layout_entry.rel_top;
        const bool can_capture = canvas_pixels && canvas_stride != 0 && gbw > 0 && gbh > 0 &&
                                 gbw <= 8192 && gbh <= 1024 && gbx >= 0 && gby >= 0 &&
                                 gbx + gbw <= canvas_width && gby + gbh <= canvas_height;
        if (can_capture) {
            target = ensure_scratch_target(canvas_dc, gbw, gbh);
            if (target) {
                target_dc = target->GetMemoryDC();
                dib_ok = resolve_target_dib(target, target_dc, dib);
            }
        }
        const bool glyph_ok = dib_ok && gbw > 0 && gbh > 0 && dib.width >= gbw &&
                              dib.height >= gbh;
        if (glyph_ok) {
            // Capture black-on-white: coverage is recovered in the composite
            // as 1 - decode_srgb(px), which reproduces DirectWrite's own
            // linear-light ClearType blending (white-on-black extraction
            // does not: it produced rainbow fringes).
            for (int y = 0; y < gbh; ++y)
                memset(dib.bits + static_cast<size_t>(y * dib.stride), 0xFF,
                       static_cast<size_t>(gbw) * sizeof(uint32_t));
            unsigned int missing_glyphs = 0;
            BitmapTextRenderer white(target, g_rendering_params, RGB(0, 0, 0),
                                     &missing_glyphs);
            // Draw the ink box at the scratch target's origin; integer shift
            // preserves the subpixel phase ClearType needs.
            layout_entry.layout->Draw(nullptr, &white,
                                      static_cast<FLOAT>(-layout_entry.rel_left),
                                      static_cast<FLOAT>(-layout_entry.rel_top));
            GdiFlush();
            GlyphBox box;
            box.w = gbw;
            box.h = gbh;
            box.rel_left = layout_entry.rel_left;
            box.rel_top = layout_entry.rel_top;
            box.created_width = layout_entry.created_width;
            box.missing_glyphs = missing_glyphs;
            box.cov.resize(static_cast<size_t>(gbw) * static_cast<size_t>(gbh) * 3);
            for (int yy = 0; yy < gbh; ++yy) {
                const uint32_t* srow = dib.bits + static_cast<size_t>(yy) * static_cast<size_t>(dib.stride);
                uint8_t* crow = &box.cov[static_cast<size_t>(yy) * static_cast<size_t>(gbw) * 3];
                int run_start = -1;
                for (int xx = 0; xx < gbw; ++xx) {
                    const uint32_t px = srow[xx];
                    uint8_t* c = crow + static_cast<size_t>(xx) * 3;
                    c[0] = static_cast<uint8_t>((px >> 16) & 255);
                    c[1] = static_cast<uint8_t>((px >> 8) & 255);
                    c[2] = static_cast<uint8_t>(px & 255);
                    const bool nz = c[0] != 255 || c[1] != 255 || c[2] != 255;
                    if (nz)
                        ++box.covered;
                    if (nz && run_start < 0)
                        run_start = xx;
                    if (!nz && run_start >= 0) {
                        box.runs.push_back(GlyphRun{ yy, run_start, xx });
                        run_start = -1;
                    }
                }
                if (run_start >= 0)
                    box.runs.push_back(GlyphRun{ yy, run_start, gbw });
            }
            LayoutKey glyph_key;
            glyph_key.face = font.face;
            glyph_key.pixel_size = font.pixel_size;
            glyph_key.weight = font.weight;
            glyph_key.horizontal = static_cast<int>(horizontal);
            glyph_key.vertical = static_cast<int>(vertical);
            glyph_key.width = 0;
            glyph_key.height = layout_height;
            glyph_key.ellipsis = (format & DT_END_ELLIPSIS) != 0;
            glyph_key.text = *text;
            const size_t box_bytes = glyph_box_bytes(box);
            if (box_bytes > kMaxGlyphCacheBytes) {
                // A single box larger than the whole budget is never cached.
                composite_glyphs(box, draw_left, draw_top);
                stat_record(visible_text, box.covered, box.missing_glyphs);
                return;
            }
            evict_glyphs_for(box_bytes);
            auto inserted = g_glyph_cache.emplace(std::move(glyph_key), std::move(box));
            if (inserted.second)
                g_glyph_cache_bytes += box_bytes;
            composite_glyphs(inserted.first->second, draw_left, draw_top);
            stat_record(visible_text, inserted.first->second.covered,
                        inserted.first->second.missing_glyphs);
            return;
        }
    }

    /* Fallback: seed a box-sized scratch target with the canvas pixels so
       anti-aliased glyphs blend over existing text and shapes, then copy the
       box back. Prefer direct memory copies between DIBs; fall back to
       BitBlt when the render target has no accessible DIB section. */
    target = ensure_scratch_target(canvas_dc, box_width, box_height);
    if (!target)
        return;
    target_dc = target->GetMemoryDC();
    dib = TargetDib{};
    dib_ok = canvas_pixels && canvas_stride != 0 &&
             resolve_target_dib(target, target_dc, dib);
    const bool direct = dib_ok && box_left >= 0 && box_top >= 0 &&
                        box_right <= canvas_width && box_bottom <= canvas_height &&
                        box_width <= dib.width && box_height <= dib.height;
    if (direct) {
        /* No flush needed before seeding: every GDI write to the canvas DC
           (cover/row artwork AlphaBlend/StretchBlt) already calls
           Canvas::sync_gdi() right after itself, and all other canvas
           drawing is direct pixel writes. */
        for (int y = 0; y < box_height; ++y) {
            memcpy(dib.bits + static_cast<size_t>(y * dib.stride),
                   canvas_pixels +
                       static_cast<size_t>((box_top + y) * canvas_stride + box_left),
                   static_cast<size_t>(box_width) * sizeof(uint32_t));
        }
    } else {
        BitBlt(target_dc, 0, 0, box_width, box_height, canvas_dc, box_left, box_top, SRCCOPY);
    }

    unsigned int missing_glyphs = 0;
    BitmapTextRenderer renderer(target, g_rendering_params, color, &missing_glyphs);
    layout_entry.layout->Draw(nullptr, &renderer, static_cast<FLOAT>(draw_left - box_left),
                              static_cast<FLOAT>(draw_top - box_top));
    /* Copy back with BitBlt instead of a flushed memcpy: GDI orders the
       BitBlt after the glyph draws submitted to the same memory DC, so no
       per-cell GdiFlush is needed on the hot path. */
    BitBlt(canvas_dc, box_left, box_top, box_width, box_height, target_dc, 0, 0, SRCCOPY);
    stat_record(visible_text, visible_text ? 1u : 0u, missing_glyphs);
}

void text_stats_reset()
{
    g_stat_draws.store(0, std::memory_order_relaxed);
    g_stat_glyph_pixels.store(0, std::memory_order_relaxed);
    g_stat_zero_ink.store(0, std::memory_order_relaxed);
    g_stat_missing_glyph.store(0, std::memory_order_relaxed);
    g_stat_rejected.store(0, std::memory_order_relaxed);
    g_stats_on.store(true, std::memory_order_relaxed);
}

TextDrawStats text_stats()
{
    TextDrawStats s;
    s.draws = g_stat_draws.load(std::memory_order_relaxed);
    s.glyph_pixels = g_stat_glyph_pixels.load(std::memory_order_relaxed);
    s.zero_ink_draws = g_stat_zero_ink.load(std::memory_order_relaxed);
    s.missing_glyph_draws = g_stat_missing_glyph.load(std::memory_order_relaxed);
    s.rejected_draws = g_stat_rejected.load(std::memory_order_relaxed);
    return s;
}

SIZE text_measure(const UiFont& font, const std::wstring& value)
{
    SIZE size{ 0, 0 };
    if (!g_factory || value.empty())
        return size;

    MeasureKey key;
    key.face = font.face;
    key.pixel_size = font.pixel_size;
    key.weight = font.weight;
    key.text = value;
    auto cached = g_measure_cache.find(key);
    if (cached != g_measure_cache.end())
        return cached->second;

    FormatEntry* entry = get_format(font, DWRITE_TEXT_ALIGNMENT_LEADING,
                                    DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    if (!entry || !entry->format)
        return size;

    IDWriteTextLayout* layout = nullptr;
    if (SUCCEEDED(g_factory->CreateTextLayout(value.c_str(), static_cast<UINT32>(value.size()),
                                              entry->format, 4096.0f, 4096.0f, &layout)) &&
        layout) {
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics))) {
            size.cx = static_cast<LONG>(std::ceil(metrics.widthIncludingTrailingWhitespace));
            size.cy = static_cast<LONG>(std::ceil(metrics.height));
        }
        layout->Release();
    }
    if (g_measure_cache.size() >= kMaxMeasureCache)
        evict_some_entries(g_measure_cache);
    g_measure_cache.emplace(std::move(key), size);
    return size;
}
