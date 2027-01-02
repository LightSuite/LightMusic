#include "platform/artwork_cache.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

#include <objbase.h>
#include <wincodec.h>

#include "core/artwork.h"
#include "core/radio_search.h"
#include "core/track.h"
#include "core/youtube.h"
#include "platform/platform_internal.h"
#include "platform/radio_logos.h"
#include "platform/youtube_thumbnails.h"

namespace {

constexpr uint64_t kMaxSidecarBytes = 24ull * 1024ull * 1024ull;

size_t bitmap_bytes(HBITMAP bitmap)
{
    if (!bitmap)
        return 0;
    BITMAP bm{};
    if (GetObjectW(bitmap, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0)
        return 0;
    const size_t bpp = bm.bmBitsPixel > 0 ? bm.bmBitsPixel : 32;
    return static_cast<size_t>(bm.bmWidth) * static_cast<size_t>(bm.bmHeight) *
           ((bpp + 7u) / 8u);
}

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T* get() const { return p_; }
    T* operator->() const { return p_; }
    T** put()
    {
        reset();
        return &p_;
    }
    void attach(T* p)
    {
        reset();
        p_ = p;
    }
    void reset()
    {
        if (p_ != nullptr) {
            p_->Release();
            p_ = nullptr;
        }
    }

private:
    T* p_ = nullptr;
};

bool stat_file(const std::wstring& path, uint64_t& size, int64_t& mtime_unix)
{
    if (path.empty()) {
        return false;
    }
    const wchar_t* file_path = path.c_str();
    std::wstring extended;
    if (path.size() >= 240) {
        extended = lm_extend_path(path);
        file_path = extended.c_str();
    }
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file_path, GetFileExInfoStandard, &data)) {
        return false;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    ULARGE_INTEGER ticks;
    ticks.LowPart = data.ftLastWriteTime.dwLowDateTime;
    ticks.HighPart = data.ftLastWriteTime.dwHighDateTime;
    const uint64_t epoch = 116444736000000000ull;
    if (ticks.QuadPart >= epoch) {
        mtime_unix = static_cast<int64_t>((ticks.QuadPart - epoch) / 10000000ull);
    } else {
        mtime_unix = -static_cast<int64_t>((epoch - ticks.QuadPart) / 10000000ull);
    }
    return true;
}

// Cache-key identity for a path: real files key by size/mtime; synthetic
// YouTube artwork keys ("youtube:<videoId>", "youtubepl:<playlistId>") have
// no file to stat and key by path alone (size/mtime 0).
bool artwork_key_identity(const std::wstring& path, uint64_t& size, int64_t& mtime_unix)
{
    if (is_youtube_artwork_path(path) || is_radio_artwork_path(path)) {
        size = 0;
        mtime_unix = 0;
        return true;
    }
    return stat_file(path, size, mtime_unix);
}

// Reads a sidecar cover image whole, bounded to kMaxSidecarBytes. Directories,
// empty files and oversized files are rejected.
bool read_sidecar_image(const std::wstring& path, ArtworkBlob& out)
{
    out = ArtworkBlob();
    if (path.empty()) {
        return false;
    }
    const std::wstring ext = lm_extend_path(path);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(ext.c_str(), GetFileExInfoStandard, &data)) {
        return false;
    }
    if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }
    const uint64_t size = (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
    if (size == 0 || size > kMaxSidecarBytes) {
        return false;
    }
    HANDLE h = CreateFileW(ext.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    out.data.resize(static_cast<size_t>(size));
    size_t total = 0;
    while (total < out.data.size()) {
        const DWORD want = static_cast<DWORD>(std::min<size_t>(out.data.size() - total, 1u << 20));
        DWORD got = 0;
        if (!ReadFile(h, out.data.data() + total, want, &got, nullptr) || got == 0) {
            CloseHandle(h);
            out = ArtworkBlob();
            return false;
        }
        total += got;
    }
    CloseHandle(h);
    if (total != out.data.size()) {
        out = ArtworkBlob();
        return false;
    }
    artwork_mime_from_extension(path, out.mime);
    return true;
}

} // namespace

ArtworkCache::BitmapHandle::~BitmapHandle()
{
    if (bitmap != nullptr) {
        DeleteObject(bitmap);
    }
}

size_t ArtworkCache::KeyHash::operator()(const Key& key) const
{
    size_t h = std::hash<std::wstring>()(key.path);
    const auto mix = [&h](uint64_t v) {
        h ^= static_cast<size_t>(v) + static_cast<size_t>(0x9E3779B97F4A7C15ull) + (h << 6) + (h >> 2);
    };
    mix(key.file_size);
    mix(static_cast<uint64_t>(key.mtime_unix));
    mix(static_cast<uint64_t>(static_cast<uint32_t>(key.max_edge_px)));
    return h;
}

ArtworkCache::ArtworkCache(size_t max_entries, size_t max_bytes)
    : max_entries_(max_entries == 0 ? 1 : max_entries),
      max_bytes_(max_bytes == 0 ? 1 : max_bytes)
{
}

ArtworkCache::~ArtworkCache()
{
    clear();
    if (factory_ != nullptr) {
        // The app owns COM. If COM was already uninitialized on this thread,
        // touching the in-proc factory could call into an unloaded server, so
        // skip the release instead (process teardown reclaims it).
        APTTYPE apt = APTTYPE_CURRENT;
        APTTYPEQUALIFIER qual = APTTYPEQUALIFIER_NONE;
        if (SUCCEEDED(CoGetApartmentType(&apt, &qual))) {
            factory_->Release();
        }
        factory_ = nullptr;
    }
}

bool ArtworkCache::ensure_factory()
{
    if (factory_ != nullptr) {
        return true;
    }
    IWICImagingFactory* factory = nullptr;
    const HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_IWICImagingFactory, reinterpret_cast<void**>(&factory));
    if (FAILED(hr) || factory == nullptr) {
        if (factory != nullptr) {
            factory->Release();
        }
        return false;
    }
    factory_ = factory;
    return true;
}

void ArtworkCache::clear()
{
    entries_.clear();
    map_.clear();
    total_bytes_ = 0;
    last_path_.clear();
    last_edge_ = 0;
    last_valid_ = false;
    last_bitmap_ = nullptr;
    last_owner_.reset();
}

size_t ArtworkCache::size() const
{
    return entries_.size();
}

HBITMAP ArtworkCache::get_thumbnail(const Track& track, int max_edge_px)
{
    return get_thumbnail_for_path(track.path, max_edge_px);
}

bool ArtworkCache::lookup_touch(const Key& key, HBITMAP& out_bitmap, BitmapPtr* out_owner)
{
    auto it = map_.find(key);
    if (it == map_.end()) {
        return false;
    }
    entries_.splice(entries_.begin(), entries_, it->second);
    out_bitmap = it->second->bitmap ? it->second->bitmap->bitmap : nullptr;
    if (out_owner != nullptr) {
        *out_owner = it->second->bitmap;
    }
    return true;
}

bool ArtworkCache::owner_in_entries(const BitmapHandle* owner) const
{
    if (!owner)
        return false;
    for (const Entry& entry : entries_) {
        if (entry.bitmap.get() == owner)
            return true;
    }
    return false;
}

HBITMAP ArtworkCache::insert_entry(Key key, BitmapPtr bitmap)
{
    if (bitmap && bitmap->bitmap && bitmap->bytes == 0)
        bitmap->bytes = bitmap_bytes(bitmap->bitmap);
    // Replace an existing key in place: emplace() silently fails on duplicates
    // and would otherwise leave an orphan entry in entries_ / a stale map_
    // iterator when an adopt races the same path.
    auto existing = map_.find(key);
    if (existing != map_.end()) {
        EntryList::iterator old_it = existing->second;
        BitmapHandle* old_owner = old_it->bitmap.get();
        const size_t old_bytes = old_owner ? old_owner->bytes : 0;
        entries_.erase(old_it);
        map_.erase(existing);
        if (old_owner && !owner_in_entries(old_owner))
            total_bytes_ = total_bytes_ > old_bytes ? total_bytes_ - old_bytes : 0;
    }
    const bool new_owner = bitmap && !owner_in_entries(bitmap.get());
    const size_t added_bytes = new_owner ? bitmap->bytes : 0;
    HBITMAP result = bitmap ? bitmap->bitmap : nullptr;
    Entry entry;
    entry.path = key.path;
    entry.file_size = key.file_size;
    entry.mtime_unix = key.mtime_unix;
    entry.max_edge_px = key.max_edge_px;
    entry.bitmap = std::move(bitmap);
    entries_.push_front(std::move(entry));
    try {
        map_.emplace(std::move(key), entries_.begin());
    } catch (...) {
        entries_.pop_front();
        return nullptr;
    }
    total_bytes_ += added_bytes;
    evict_over_limit();
    return result;
}

void ArtworkCache::evict_over_limit()
{
    while ((entries_.size() > max_entries_ || total_bytes_ > max_bytes_) &&
           entries_.size() > 1) {
        Entry& last = entries_.back();
        BitmapHandle* owner = last.bitmap.get();
        size_t bytes = owner ? owner->bytes : 0;
        map_.erase(Key{last.path, last.file_size, last.mtime_unix, last.max_edge_px});
        entries_.pop_back();
        if (owner && !owner_in_entries(owner))
            total_bytes_ = total_bytes_ > bytes ? total_bytes_ - bytes : 0;
    }
}

HBITMAP ArtworkCache::lookup_cached_for_path(const std::wstring& raw_path, int max_edge_px,
                                             bool& known_negative)
{
    const std::wstring path = cue_real_path(raw_path);
    known_negative = false;
    if (path.empty()) {
        known_negative = true;
        return nullptr;
    }
    const int edge = std::clamp(max_edge_px, 16, 1024);
    if (last_valid_ && edge == last_edge_ && path == last_path_) {
        known_negative = (last_owner_ == nullptr);
        return last_owner_ ? last_owner_->bitmap : nullptr;
    }
    auto remember = [&](HBITMAP bmp, BitmapPtr owner, bool negative) {
        last_path_ = path;
        last_edge_ = edge;
        last_valid_ = true;
        last_bitmap_ = bmp;
        last_owner_ = std::move(owner);
        known_negative = negative;
        return bmp;
    };
    uint64_t file_size = 0;
    int64_t mtime_unix = 0;
    if (!artwork_key_identity(path, file_size, mtime_unix)) {
        return remember(nullptr, BitmapPtr(), true);
    }
    const Key track_key{path, file_size, mtime_unix, edge};
    HBITMAP cached = nullptr;
    BitmapPtr cached_owner;
    if (lookup_touch(track_key, cached, &cached_owner)) {
        return remember(cached, cached_owner, cached_owner == nullptr);
    }
    return nullptr; // cache miss: caller schedules a worker decode
}

HBITMAP ArtworkCache::take_thumbnail_for_path(const std::wstring& raw_path, int max_edge_px)
{
    const std::wstring path = cue_real_path(raw_path);
    const int edge = std::clamp(max_edge_px, 16, 1024);
    uint64_t file_size = 0;
    int64_t mtime_unix = 0;
    if (!artwork_key_identity(path, file_size, mtime_unix))
        return nullptr;
    const Key key{path, file_size, mtime_unix, edge};
    auto it = map_.find(key);
    if (it == map_.end())
        return nullptr;
    EntryList::iterator list_it = it->second;
    HBITMAP bitmap = nullptr;
    BitmapHandle* owner = nullptr;
    size_t bytes = 0;
    if (list_it->bitmap) {
        owner = list_it->bitmap.get();
        bytes = owner->bytes;
        bitmap = owner->bitmap;
        owner->bitmap = nullptr; // ownership transferred to caller
    }
    map_.erase(it);
    entries_.erase(list_it);
    if (owner && !owner_in_entries(owner))
        total_bytes_ = total_bytes_ > bytes ? total_bytes_ - bytes : 0;
    last_path_.clear();
    last_edge_ = 0;
    last_valid_ = false;
    last_bitmap_ = nullptr;
    last_owner_.reset();
    return bitmap;
}

void ArtworkCache::adopt_thumbnail_for_path(const std::wstring& raw_path, int max_edge_px,
                                            HBITMAP bitmap)
{
    const std::wstring path = cue_real_path(raw_path);
    const int edge = std::clamp(max_edge_px, 16, 1024);
    uint64_t file_size = 0;
    int64_t mtime_unix = 0;
    if (!artwork_key_identity(path, file_size, mtime_unix)) {
        if (bitmap)
            DeleteObject(bitmap);
        return;
    }
    Key key{path, file_size, mtime_unix, edge};
    auto existing = map_.find(key);
    if (existing != map_.end()) {
        BitmapHandle* owner = existing->second->bitmap.get();
        size_t bytes = owner ? owner->bytes : 0;
        entries_.erase(existing->second);
        map_.erase(existing);
        if (owner && !owner_in_entries(owner))
            total_bytes_ = total_bytes_ > bytes ? total_bytes_ - bytes : 0;
    }
    if (last_valid_ && last_edge_ == edge && last_path_ == path) {
        last_valid_ = false;
        last_bitmap_ = nullptr;
        last_owner_.reset();
    }
    if (!bitmap) {
        insert_entry(std::move(key), BitmapPtr());
        return;
    }
    BitmapPtr owner;
    try {
        owner = std::make_shared<BitmapHandle>();
    } catch (...) {
        DeleteObject(bitmap);
        return;
    }
    owner->bitmap = bitmap;
    insert_entry(std::move(key), std::move(owner));
}

HBITMAP ArtworkCache::get_thumbnail_for_path(const std::wstring& raw_path, int max_edge_px)
{
    const std::wstring path = cue_real_path(raw_path);
    HBITMAP result = nullptr;
    try {
        const int edge = std::clamp(max_edge_px, 16, 1024);
        if (last_valid_ && edge == last_edge_ && path == last_path_)
            return last_owner_ ? last_owner_->bitmap : nullptr;
        auto remember = [&](HBITMAP bmp, BitmapPtr owner) {
            last_path_ = path;
            last_edge_ = edge;
            last_valid_ = true;
            last_bitmap_ = bmp;
            last_owner_ = std::move(owner);
            return bmp;
        };
        bool known_negative = false;
        HBITMAP cached = lookup_cached_for_path(path, edge, known_negative);
        if (cached != nullptr)
            return cached;
        uint64_t file_size = 0;
        int64_t mtime_unix = 0;
        if (!artwork_key_identity(path, file_size, mtime_unix)) {
            return remember(nullptr, BitmapPtr());
        }
        if (known_negative)
            return remember(nullptr, BitmapPtr());
        const Key track_key{path, file_size, mtime_unix, edge};
        if (!ensure_factory()) {
            return nullptr; // COM not initialized; do not cache the failure
        }

        // 0. Synthetic YouTube / radio artwork: download (blocking, worker
        // threads only) to the artwork disk cache and decode that file.
        // Failures become negative entries like any other missing art, so
        // paints never re-download in a loop.
        if (is_youtube_artwork_path(path) || is_radio_artwork_path(path)) {
            std::wstring thumb_file;
            if (is_radio_artwork_path(path)) {
                RadioArtworkRequest request;
                if (parse_radio_station_artwork_path(path, request))
                    thumb_file = ensure_radio_logo(request);
                else
                    thumb_file = ensure_radio_logo(radio_logo_url_from_artwork_path(path));
            } else {
                thumb_file =
                    is_youtube_playlist_thumb_path(path)
                        ? ensure_youtube_playlist_thumbnail(
                              youtube_playlist_id_from_thumb_path(path))
                        : ensure_youtube_video_thumbnail(youtube_video_id_from_path(path), edge);
            }
            ArtworkBlob thumb_blob;
            HBITMAP thumb_bitmap = nullptr;
            if (!thumb_file.empty() && read_sidecar_image(thumb_file, thumb_blob))
                thumb_bitmap = decode_thumbnail(thumb_blob, edge);
            if (thumb_bitmap != nullptr) {
                BitmapPtr owned;
                try {
                    owned = std::make_shared<BitmapHandle>();
                } catch (...) {
                    DeleteObject(thumb_bitmap);
                    return nullptr;
                }
                owned->bitmap = thumb_bitmap;
                BitmapPtr keep = owned;
                return remember(insert_entry(track_key, std::move(owned)), std::move(keep));
            }
            insert_entry(track_key, BitmapPtr());
            return remember(nullptr, BitmapPtr());
        }

        // 1. Embedded artwork always takes precedence.
        ArtworkBlob blob;
        HBITMAP bitmap = nullptr;
        if (extract_embedded_artwork(path, blob)) {
            bitmap = decode_thumbnail(blob, edge);
        }
        if (bitmap != nullptr) {
            BitmapPtr owned;
            try {
                owned = std::make_shared<BitmapHandle>();
            } catch (...) {
                DeleteObject(bitmap);
                return nullptr;
            }
            owned->bitmap = bitmap;
            BitmapPtr keep = owned;
            return remember(insert_entry(track_key, std::move(owned)), std::move(keep));
        }

        // 2. Sidecar fallback in the track's own folder. The sidecar source is
        // keyed by its own path/size/mtime so tracks sharing a folder cover
        // share one decoded HBITMAP; the track key is aliased to it for fast
        // repeat lookups.
        std::wstring sidecar_path;
        if (find_sidecar_artwork(path, sidecar_path)) {
            uint64_t side_size = 0;
            int64_t side_mtime = 0;
            if (stat_file(sidecar_path, side_size, side_mtime)) {
                const Key side_key{sidecar_path, side_size, side_mtime, edge};
                HBITMAP side_bmp = nullptr;
                BitmapPtr side_owner;
                bool have_side = lookup_touch(side_key, side_bmp, &side_owner);
                if (!have_side) {
                    ArtworkBlob side_blob;
                    if (read_sidecar_image(sidecar_path, side_blob)) {
                        const HBITMAP decoded = decode_thumbnail(side_blob, edge);
                        if (decoded != nullptr) {
                            BitmapPtr owned;
                            try {
                                owned = std::make_shared<BitmapHandle>();
                            } catch (...) {
                                DeleteObject(decoded);
                                return nullptr;
                            }
                            owned->bitmap = decoded;
                            side_bmp = insert_entry(side_key, owned);
                            if (side_bmp != nullptr) {
                                side_owner = owned;
                                have_side = true;
                            }
                        }
                    }
                }
                if (have_side && side_bmp != nullptr) {
                    insert_entry(track_key, side_owner);
                    return remember(side_bmp, side_owner);
                }
            }
        }

        // 3. Neither source produced a decodable image: negative entry.
        insert_entry(track_key, BitmapPtr());
        result = remember(nullptr, BitmapPtr());
    } catch (...) {
        result = nullptr;
    }
    return result;
}

HBITMAP ArtworkCache::decode_thumbnail(const ArtworkBlob& blob, int max_edge_px) const
{
    if (factory_ == nullptr || blob.data.empty() || blob.data.size() > 0xFFFFFFFFull) {
        return nullptr;
    }

    // Wrap the encoded bytes in an IStream. CreateStreamOnHGlobal takes
    // ownership of the HGLOBAL when fDeleteOnRelease is TRUE.
    ComPtr<IStream> stream;
    {
        HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, blob.data.size());
        if (mem == nullptr) {
            return nullptr;
        }
        void* dst = GlobalLock(mem);
        if (dst == nullptr) {
            GlobalFree(mem);
            return nullptr;
        }
        std::memcpy(dst, blob.data.data(), blob.data.size());
        GlobalUnlock(mem);
        IStream* raw = nullptr;
        if (FAILED(CreateStreamOnHGlobal(mem, TRUE, &raw)) || raw == nullptr) {
            GlobalFree(mem);
            return nullptr;
        }
        stream.attach(raw);
    }

    ComPtr<IWICBitmapDecoder> decoder;
    HRESULT hr = factory_->CreateDecoderFromStream(stream.get(), nullptr,
                                                    WICDecodeMetadataCacheOnLoad, decoder.put());
    if (FAILED(hr) || decoder.get() == nullptr) {
        return nullptr;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0, frame.put());
    if (FAILED(hr) || frame.get() == nullptr) {
        return nullptr;
    }
    UINT src_w = 0;
    UINT src_h = 0;
    if (FAILED(frame->GetSize(&src_w, &src_h)) || src_w == 0 || src_h == 0) {
        return nullptr;
    }
    if (src_w > 16384 || src_h > 16384) {
        return nullptr; // refuse absurd dimensions (decompression bomb guard)
    }

    // Fit inside the max_edge x max_edge box, preserving aspect ratio.
    const double scale =
        static_cast<double>(max_edge_px) / static_cast<double>(std::max(src_w, src_h));
    int tw = static_cast<int>(std::lround(static_cast<double>(src_w) * scale));
    int th = static_cast<int>(std::lround(static_cast<double>(src_h) * scale));
    tw = std::clamp(tw, 1, max_edge_px);
    th = std::clamp(th, 1, max_edge_px);

    ComPtr<IWICBitmapScaler> scaler;
    hr = factory_->CreateBitmapScaler(scaler.put());
    if (FAILED(hr) || scaler.get() == nullptr) {
        return nullptr;
    }
    hr = scaler->Initialize(frame.get(), static_cast<UINT>(tw), static_cast<UINT>(th),
                            WICBitmapInterpolationModeFant);
    if (FAILED(hr)) {
        return nullptr;
    }

    ComPtr<IWICFormatConverter> converter;
    hr = factory_->CreateFormatConverter(converter.put());
    if (FAILED(hr) || converter.get() == nullptr) {
        return nullptr;
    }
    hr = converter->Initialize(scaler.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                               nullptr, 0.0, WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        return nullptr;
    }

    const UINT stride = static_cast<UINT>(tw) * 4u;
    std::vector<uint8_t> pixels(static_cast<size_t>(stride) * static_cast<size_t>(th));
    hr = converter->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data());
    if (FAILED(hr)) {
        return nullptr;
    }

    // WIC 32bppBGRA is straight alpha. Some encoders omit alpha entirely (all
    // zero bytes): treat that as opaque. Otherwise premultiply for AlphaBlend.
    bool all_zero_alpha = true;
    for (size_t i = 3; i < pixels.size(); i += 4) {
        if (pixels[i] != 0) {
            all_zero_alpha = false;
            break;
        }
    }
    if (all_zero_alpha) {
        for (size_t i = 3; i < pixels.size(); i += 4) {
            pixels[i] = 0xFF;
        }
    } else {
        for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
            const uint32_t a = pixels[i + 3];
            if (a != 255) {
                pixels[i] = static_cast<uint8_t>((static_cast<uint32_t>(pixels[i]) * a + 127) / 255);
                pixels[i + 1] =
                    static_cast<uint8_t>((static_cast<uint32_t>(pixels[i + 1]) * a + 127) / 255);
                pixels[i + 2] =
                    static_cast<uint8_t>((static_cast<uint32_t>(pixels[i + 2]) * a + 127) / 255);
            }
        }
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = tw;
    bmi.bmiHeader.biHeight = -th; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    bmi.bmiHeader.biSizeImage = static_cast<DWORD>(pixels.size());
    HDC dc = GetDC(nullptr);
    if (dc == nullptr) {
        return nullptr;
    }
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (bitmap == nullptr || bits == nullptr) {
        if (bitmap != nullptr) {
            DeleteObject(bitmap);
        }
        return nullptr;
    }
    std::memcpy(bits, pixels.data(), pixels.size());
    GdiFlush();
    return bitmap;
}
