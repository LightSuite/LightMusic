#include "text.h"
#include "gfx.h"

#include <algorithm>
#include <cmath>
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

constexpr size_t kMaxMeasureCache = 8192;
constexpr size_t kMaxLayoutCache = 2048;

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
};

std::unordered_map<LayoutKey, LayoutEntry, LayoutKeyHash> g_layout_cache;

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

void clear_text_caches()
{
    g_measure_cache.clear();
    clear_layout_cache();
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
                       COLORREF color)
        : target_(target), params_(params), color_(color)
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

void text_release_render_target(IDWriteBitmapRenderTarget* target)
{
    if (target)
        target->Release();
}

void text_draw(IDWriteBitmapRenderTarget* target, HDC canvas_dc, int canvas_width,
               int canvas_height, const UiFont& font, const std::wstring& value,
               const RECT& rect, UINT format, COLORREF color)
{
    if (!target || !g_factory || !g_rendering_params || !canvas_dc || value.empty())
        return;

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
    if (!entry || !entry->format)
        return;

    LayoutKey key;
    key.face = font.face;
    key.pixel_size = font.pixel_size;
    key.weight = font.weight;
    key.horizontal = static_cast<int>(horizontal);
    key.vertical = static_cast<int>(vertical);
    key.width = layout_width;
    key.height = layout_height;
    key.ellipsis = (format & DT_END_ELLIPSIS) != 0;
    key.text = value;

    auto cached = g_layout_cache.find(key);
    if (cached == g_layout_cache.end()) {
        /* Ellipsis trimming is done here instead of through IDWriteTextLayout so
           it behaves consistently for single-line layouts: only overflowing
           strings pay for the extra measurements. */
        std::wstring trimmed;
        const std::wstring* text = &value;
        if ((format & DT_END_ELLIPSIS) && text_measure(font, value).cx > layout_width) {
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
            text = &trimmed;
        }
        if (text->empty() && (format & DT_END_ELLIPSIS)) {
            /* Nothing fits; skip drawing rather than overflowing the cell. */
            return;
        }

        IDWriteTextLayout* layout = nullptr;
        const HRESULT hr = g_factory->CreateTextLayout(
            text->c_str(), static_cast<UINT32>(text->size()), entry->format,
            static_cast<FLOAT>(layout_width),
            static_cast<FLOAT>(layout_height > 0 ? layout_height : 1), &layout);
        if (FAILED(hr) || !layout)
            return;

        DWRITE_TEXT_METRICS metrics{};
        layout->GetMetrics(&metrics);
        LayoutEntry new_entry;
        new_entry.layout = layout;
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
    const int rect_left = static_cast<int>(rect.left);
    const int rect_top = static_cast<int>(rect.top);
    int box_left = std::clamp(rect_left + layout_entry.rel_left, 0, canvas_width);
    int box_top = std::clamp(rect_top + layout_entry.rel_top, 0, canvas_height);
    int box_right = std::clamp(rect_left + layout_entry.rel_right, 0, canvas_width);
    int box_bottom = std::clamp(rect_top + layout_entry.rel_bottom, 0, canvas_height);
    if (box_right <= box_left || box_bottom <= box_top)
        return;

    HDC target_dc = target->GetMemoryDC();

    /* Seed the render target with the pixels already on the canvas so
       anti-aliased glyphs blend over existing text and shapes instead of
       erasing them, then copy the glyph box back. */
    const int box_width = box_right - box_left;
    const int box_height = box_bottom - box_top;
    BitBlt(target_dc, box_left, box_top, box_width, box_height,
           canvas_dc, box_left, box_top, SRCCOPY);

    BitmapTextRenderer renderer(target, g_rendering_params, color);
    layout_entry.layout->Draw(nullptr, &renderer, static_cast<FLOAT>(rect.left),
                              static_cast<FLOAT>(rect.top));
    BitBlt(canvas_dc, box_left, box_top, box_width, box_height,
           target_dc, box_left, box_top, SRCCOPY);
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
