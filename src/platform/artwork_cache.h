#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

struct ArtworkBlob;
struct IWICImagingFactory;
struct Track;

// Shared thumbnail edge buckets: UI surfaces snap their requested edge up to
// one of these sizes before lookup, so nearby sizes (DPI steps, resize
// intermediates) share one decoded bitmap instead of one entry per exact
// pixel size. Edges up to 128 are returned exact: resampling a 64/128 bucket
// down to a small thumbnail aliases against the exact-edge decode. The cache
// itself keys by the exact edge it is given.
inline int artwork_bucket_edge(int edge_px)
{
    const int edge = edge_px < 16 ? 16 : (edge_px > 1024 ? 1024 : edge_px);
    if (edge <= 128)
        return edge;
    if (edge <= 256)
        return 256;
    if (edge <= 512)
        return 512;
    return 1024;
}

// Decodes cover art into small HBITMAP thumbnails for the custom-drawn UI,
// with a bounded LRU cache. Embedded artwork (via core/artwork) wins; when a
// track has none (or its embedded image fails to decode), a conventional
// sidecar image in the track's folder (cover.*, folder.*, front.*, album*,
// albumart.*, thumb.jpg) is used instead.
//
// Cache keys:
//   - embedded art and negative results: track path + size/mtime + max_edge
//   - sidecar art: sidecar path + size/mtime + max_edge, so tracks sharing a
//     folder cover share one decoded HBITMAP; each resolved track also gets an
//     alias entry pointing at that shared bitmap for fast repeat lookups.
//
// Ownership: every HBITMAP returned here is owned by the cache. It stays valid
// until clear(), cache destruction or LRU eviction (bounded by the entry cap
// passed to the constructor, 256 by default); callers must not DeleteObject
// it and must not hold it across other lookups that may evict it.
//
// Pixel format: top-down 32bpp BI_RGB DIB section (CreateDIBSection) with
// premultiplied BGRA pixels, ready for AlphaBlend with AC_SRC_ALPHA or
// StretchDIBits. Images with no alpha information (or fully zero alpha) are
// returned opaque with alpha 0xFF.
//
// Threading: call from a COM-initialized thread (the UI thread, STA). The cache
// never calls CoInitialize/CoUninitialize; if COM is not initialized the calls
// return nullptr gracefully.
class ArtworkCache {
public:
    // max_entries and max_bytes bound the LRU (0 is clamped to 1). The newest
    // entry is always retained so returned bitmaps stay valid; older entries
    // are evicted by count or decoded-bitmap bytes, whichever comes first.
    // Single-track surfaces construct with a small cap/budget; the row cache
    // keeps the 256-entry default with a 16 MiB bitmap budget.
    explicit ArtworkCache(size_t max_entries = 256,
                          size_t max_bytes = 16ull * 1024ull * 1024ull);
    ~ArtworkCache();
    ArtworkCache(const ArtworkCache&) = delete;
    ArtworkCache& operator=(const ArtworkCache&) = delete;

    // Returns a cached thumbnail for track.path, or decodes one when missing.
    // max_edge_px is clamped to [16, 1024]; the thumbnail fits within that box
    // while preserving the source aspect ratio (small covers are upscaled).
    // nullptr when the file is missing, has neither embedded nor sidecar
    // artwork, or decoding fails; failures are cached too so repeated paints do
    // not re-read the file.
    HBITMAP get_thumbnail(const Track& track, int max_edge_px);
    HBITMAP get_thumbnail_for_path(const std::wstring& path, int max_edge_px);

    // Non-blocking lookup for UI paint paths: returns a cached bitmap, or
    // nullptr with known_negative=true when the path is already known to have
    // no decodable artwork. A cache miss returns nullptr with
    // known_negative=false and performs no decode.
    HBITMAP lookup_cached_for_path(const std::wstring& path, int max_edge_px,
                                   bool& known_negative);

    // Transfer helpers for background decoding: take removes an entry and
    // hands bitmap ownership to the caller; adopt inserts an externally
    // decoded bitmap (or a negative entry when bitmap is null) into this cache.
    HBITMAP take_thumbnail_for_path(const std::wstring& path, int max_edge_px);
    void adopt_thumbnail_for_path(const std::wstring& path, int max_edge_px, HBITMAP bitmap);

    // Destroys every cached HBITMAP (including negative entries).
    void clear();

    // Number of cached entries, including tracks known to have no artwork.
    size_t size() const;

private:
    struct BitmapHandle {
        HBITMAP bitmap = nullptr;
        size_t bytes = 0;
        ~BitmapHandle();
    };
    using BitmapPtr = std::shared_ptr<BitmapHandle>;

    struct Entry {
        std::wstring path;
        uint64_t file_size = 0;
        int64_t mtime_unix = 0;
        int max_edge_px = 0;
        BitmapPtr bitmap; // null = negative entry (no decodable artwork)
    };
    struct Key {
        std::wstring path;
        uint64_t file_size = 0;
        int64_t mtime_unix = 0;
        int max_edge_px = 0;
        bool operator==(const Key& other) const
        {
            return file_size == other.file_size && mtime_unix == other.mtime_unix &&
                   max_edge_px == other.max_edge_px && path == other.path;
        }
    };
    struct KeyHash {
        size_t operator()(const Key& key) const;
    };
    using EntryList = std::list<Entry>;
    using EntryMap = std::unordered_map<Key, EntryList::iterator, KeyHash>;

    bool ensure_factory();
    HBITMAP decode_thumbnail(const ArtworkBlob& blob, int max_edge_px) const;
    bool lookup_touch(const Key& key, HBITMAP& out_bitmap, BitmapPtr* out_owner);
    HBITMAP insert_entry(Key key, BitmapPtr bitmap);
    void evict_over_limit();
    bool owner_in_entries(const BitmapHandle* owner) const;

    // One-entry memo for the currently displayed track: skips the per-repaint
    // file stat and LRU lookup (transport repaints 10x/s while playing).
    std::wstring last_path_;
    int last_edge_ = 0;
    bool last_valid_ = false;
    HBITMAP last_bitmap_ = nullptr;
    BitmapPtr last_owner_;

    EntryList entries_; // most recently used first
    EntryMap map_;
    size_t max_entries_ = 256;
    size_t max_bytes_ = 16ull * 1024ull * 1024ull;
    size_t total_bytes_ = 0; // unique decoded bitmap bytes held by entries_
    IWICImagingFactory* factory_ = nullptr;
};
