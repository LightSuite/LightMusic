#include "tags.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "format.h"
#include "scan.h"

namespace {

constexpr uint64_t kFullReadCap = 4ull * 1024ull * 1024ull;
constexpr uint64_t kMaxTagRead = 16ull * 1024ull * 1024ull;

// ---------------------------------------------------------------------------
// Little/big endian readers
// ---------------------------------------------------------------------------

uint16_t rd16le(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

uint32_t rd32le(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t rd64le(const uint8_t* p)
{
    return static_cast<uint64_t>(rd32le(p)) | (static_cast<uint64_t>(rd32le(p + 4)) << 32);
}

uint16_t rd16be(const uint8_t* p)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
}

uint32_t rd32be(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint64_t rd64be(const uint8_t* p)
{
    return (static_cast<uint64_t>(rd32be(p)) << 32) | static_cast<uint64_t>(rd32be(p + 4));
}

uint32_t syncsafe32(const uint8_t* p)
{
    return (static_cast<uint32_t>(p[0] & 0x7F) << 21) | (static_cast<uint32_t>(p[1] & 0x7F) << 14) |
           (static_cast<uint32_t>(p[2] & 0x7F) << 7) | static_cast<uint32_t>(p[3] & 0x7F);
}

bool syncsafe_ok(const uint8_t* p, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if ((p[i] & 0x80) != 0) {
            return false;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// Bounded file source: small files are cached, big files use offset reads
// ---------------------------------------------------------------------------

class Source {
public:
    Source() = default;
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;
    ~Source()
    {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }

    bool open(const std::wstring& path)
    {
        handle_ = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) {
            return false;
        }
        LARGE_INTEGER size;
        if (!GetFileSizeEx(handle_, &size) || size.QuadPart < 0) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
            return false;
        }
        size_ = static_cast<uint64_t>(size.QuadPart);
        FILETIME created, accessed, written;
        if (GetFileTime(handle_, &created, &accessed, &written)) {
            ULARGE_INTEGER ticks;
            ticks.LowPart = written.dwLowDateTime;
            ticks.HighPart = written.dwHighDateTime;
            const uint64_t epoch = 116444736000000000ull;
            if (ticks.QuadPart >= epoch) {
                mtime_ = static_cast<int64_t>((ticks.QuadPart - epoch) / 10000000ull);
            } else {
                mtime_ = -static_cast<int64_t>((epoch - ticks.QuadPart) / 10000000ull);
            }
        }
        if (size_ > 0 && size_ <= kFullReadCap) {
            full_.resize(static_cast<size_t>(size_));
            if (read_raw(0, full_.data(), full_.size())) {
                cached_ = true;
            } else {
                full_.clear();
            }
        }
        return true;
    }

    uint64_t size() const { return size_; }
    int64_t mtime_unix() const { return mtime_; }

    size_t read(uint64_t offset, void* buffer, size_t n) const
    {
        if (n == 0 || offset >= size_) {
            return 0;
        }
        if (n > size_ - offset) {
            n = static_cast<size_t>(size_ - offset);
        }
        if (cached_) {
            std::memcpy(buffer, full_.data() + static_cast<size_t>(offset), n);
            return n;
        }
        return read_raw(offset, buffer, n) ? n : 0;
    }

    bool read_exact(uint64_t offset, void* buffer, size_t n) const
    {
        return read(offset, buffer, n) == n;
    }

    std::vector<uint8_t> read_vec(uint64_t offset, size_t n) const
    {
        std::vector<uint8_t> result;
        if (n == 0 || offset >= size_) {
            return result;
        }
        const size_t want = static_cast<size_t>(std::min<uint64_t>(n, size_ - offset));
        result.resize(want);
        const size_t got = read(offset, result.data(), want);
        result.resize(got);
        return result;
    }

private:
    bool read_raw(uint64_t offset, void* buffer, size_t n) const
    {
        if (n == 0) {
            return true;
        }
        LARGE_INTEGER pos;
        pos.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(handle_, pos, nullptr, FILE_BEGIN)) {
            return false;
        }
        uint8_t* out = static_cast<uint8_t*>(buffer);
        size_t total = 0;
        while (total < n) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(n - total, 1u << 24));
            DWORD got = 0;
            if (!ReadFile(handle_, out + total, chunk, &got, nullptr) || got == 0) {
                return false;
            }
            total += got;
        }
        return true;
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
    uint64_t size_ = 0;
    int64_t mtime_ = 0;
    bool cached_ = false;
    std::vector<uint8_t> full_;
};

// ---------------------------------------------------------------------------
// Text decoding helpers
// ---------------------------------------------------------------------------

void append_codepoint(std::wstring& out, uint32_t cp)
{
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = 0xFFFD;
    }
    if (cp < 0x10000) {
        out.push_back(static_cast<wchar_t>(cp));
    } else {
        cp -= 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
    }
}

bool utf8_is_valid(const uint8_t* p, size_t n)
{
    size_t i = 0;
    while (i < n) {
        const uint8_t c = p[i];
        if (c < 0x80) {
            ++i;
            continue;
        }
        size_t need = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            cp = c & 0x07;
        } else {
            return false;
        }
        if (i + need >= n) {
            return false;
        }
        for (size_t k = 1; k <= need; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (p[i + k] & 0x3F);
        }
        if ((need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
            (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) {
            return false;
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) {
            return false;
        }
        i += need + 1;
    }
    return true;
}

std::wstring decode_utf8(const uint8_t* p, size_t n)
{
    std::wstring out;
    out.reserve(n);
    size_t i = 0;
    while (i < n) {
        const uint8_t c = p[i];
        if (c == 0) {
            break;
        }
        if (c < 0x80) {
            out.push_back(static_cast<wchar_t>(c));
            ++i;
            continue;
        }
        size_t need = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            cp = c & 0x07;
        }
        bool ok = need != 0 && i + need < n;
        if (ok) {
            for (size_t k = 1; k <= need; ++k) {
                if ((p[i + k] & 0xC0) != 0x80) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (p[i + k] & 0x3F);
            }
        }
        if (ok) {
            if ((need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
                (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) {
                ok = false;
            }
            if (cp >= 0xD800 && cp <= 0xDFFF) {
                ok = false;
            }
        }
        if (!ok) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
            ++i;
            continue;
        }
        append_codepoint(out, cp);
        i += need + 1;
    }
    return out;
}

std::wstring decode_latin1(const uint8_t* p, size_t n)
{
    std::wstring out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        if (p[i] == 0) {
            break;
        }
        out.push_back(static_cast<wchar_t>(p[i]));
    }
    return out;
}

std::wstring decode_utf16(const uint8_t* p, size_t n, bool big_endian, bool stop_at_nul = true)
{
    std::wstring out;
    const size_t units = n / 2;
    out.reserve(units);
    size_t i = 0;
    while (i < units) {
        const uint16_t u = big_endian ? rd16be(p + i * 2) : rd16le(p + i * 2);
        ++i;
        if (u == 0 && stop_at_nul) {
            break;
        }
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i < units) {
                const uint16_t lo = big_endian ? rd16be(p + i * 2) : rd16le(p + i * 2);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    out.push_back(static_cast<wchar_t>(u));
                    out.push_back(static_cast<wchar_t>(lo));
                    ++i;
                    continue;
                }
            }
            out.push_back(static_cast<wchar_t>(0xFFFD));
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
        } else {
            out.push_back(static_cast<wchar_t>(u));
        }
    }
    return out;
}

// Cuts at the first control character, strips a leading BOM and trims whitespace.
std::wstring sanitize_text(std::wstring value)
{
    for (size_t i = 0; i < value.size(); ++i) {
        const wchar_t c = value[i];
        if (c < 0x20 || c == 0x7F) {
            value.resize(i);
            break;
        }
    }
    if (!value.empty() && value[0] == 0xFEFF) {
        value.erase(0, 1);
    }
    return trim_ws(value);
}

std::wstring decode_generic_text(const uint8_t* p, size_t n)
{
    if (n == 0) {
        return std::wstring();
    }
    bool ascii = true;
    for (size_t i = 0; i < n && p[i] != 0; ++i) {
        if (p[i] >= 0x80) {
            ascii = false;
            break;
        }
    }
    if (!ascii && !utf8_is_valid(p, n)) {
        return sanitize_text(decode_latin1(p, n));
    }
    return sanitize_text(decode_utf8(p, n));
}

uint32_t parse_leading_uint(const std::wstring& text)
{
    size_t i = 0;
    while (i < text.size() && (text[i] == L' ' || text[i] == L'\t')) {
        ++i;
    }
    bool any = false;
    uint64_t value = 0;
    while (i < text.size() && text[i] >= L'0' && text[i] <= L'9') {
        any = true;
        if (value < 1000000000ull) {
            value = value * 10 + static_cast<uint64_t>(text[i] - L'0');
        }
        ++i;
    }
    if (!any) {
        return 0;
    }
    return static_cast<uint32_t>(std::min<uint64_t>(value, 0xFFFFFFFFull));
}

// ReplayGain values look like "-7.32 dB". Returns false when no number leads.
bool parse_gain_db(const std::wstring& text, double& out)
{
    size_t i = 0;
    while (i < text.size() && (text[i] == L' ' || text[i] == L'\t'))
        ++i;
    if (i >= text.size())
        return false;
    wchar_t* end = nullptr;
    const double value = std::wcstod(text.c_str() + i, &end);
    if (end == text.c_str() + i)
        return false;
    out = value;
    return true;
}

void apply_replaygain_value(const std::wstring& lowered_name, const std::wstring& value, Track& out)
{
    double db = 0.0;
    if (!parse_gain_db(value, db))
        return;
    if (lowered_name == L"replaygain_track_gain" && !out.has_replaygain_track) {
        out.has_replaygain_track = true;
        out.replaygain_track_gain_db = db;
    } else if (lowered_name == L"replaygain_album_gain" && !out.has_replaygain_album) {
        out.has_replaygain_album = true;
        out.replaygain_album_gain_db = db;
    }
}

uint32_t parse_year(const std::wstring& text)
{
    size_t i = 0;
    while (i < text.size() && (text[i] < L'0' || text[i] > L'9')) {
        ++i;
    }
    uint32_t value = 0;
    size_t digits = 0;
    while (i < text.size() && text[i] >= L'0' && text[i] <= L'9' && digits < 4) {
        value = value * 10 + static_cast<uint32_t>(text[i] - L'0');
        ++digits;
        ++i;
    }
    if (digits < 4) {
        return 0;
    }
    return value;
}

std::wstring file_stem(const std::wstring& path)
{
    size_t end = path.size();
    while (end > 0 && (path[end - 1] == L'\\' || path[end - 1] == L'/')) {
        --end;
    }
    size_t start = end;
    while (start > 0 && path[start - 1] != L'\\' && path[start - 1] != L'/') {
        --start;
    }
    std::wstring name = path.substr(start, end - start);
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) {
        name.resize(dot);
    }
    return name;
}

// ---------------------------------------------------------------------------
// ID3v2
// ---------------------------------------------------------------------------

std::wstring decode_id3_text(const uint8_t* p, size_t n)
{
    if (n == 0) {
        return std::wstring();
    }
    const uint8_t encoding = p[0];
    const uint8_t* data = p + 1;
    const size_t len = n - 1;
    switch (encoding) {
    case 0:
        return sanitize_text(decode_latin1(data, len));
    case 1: {
        if (len >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
            return sanitize_text(decode_utf16(data + 2, len - 2, false));
        }
        if (len >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
            return sanitize_text(decode_utf16(data + 2, len - 2, true));
        }
        return sanitize_text(decode_utf16(data, len, false));
    }
    case 2:
        return sanitize_text(decode_utf16(data, len, true));
    case 3:
        return sanitize_text(decode_utf8(data, len));
    default:
        return sanitize_text(decode_latin1(data, len));
    }
}

std::wstring parse_id3v1_field(const uint8_t* p, size_t n)
{
    size_t len = n;
    while (len > 0 && (p[len - 1] == 0 || p[len - 1] == ' ')) {
        --len;
    }
    return decode_generic_text(p, len);
}

// Parses an ID3v2.3/v2.4 tag at d[0..len). Returns total tag bytes including the
// 10-byte header (and footer when present), or 0 when d is not a valid tag.
uint64_t parse_id3v2_buffer(const uint8_t* d, size_t len, Track& out)
{
    if (len < 10 || std::memcmp(d, "ID3", 3) != 0) {
        return 0;
    }
    const uint8_t version = d[3];
    const uint8_t flags = d[5];
    if (version != 3 && version != 4) {
        return 0;
    }
    if (!syncsafe_ok(d + 6, 4)) {
        return 0;
    }
    const uint32_t tag_size = syncsafe32(d + 6);
    const uint64_t total = 10ull + tag_size + ((version == 4 && (flags & 0x10)) ? 10ull : 0ull);
    if (len <= 10) {
        return total;
    }

    const uint8_t* p = d + 10;
    const size_t body = static_cast<size_t>(std::min<uint64_t>(tag_size, len - 10));
    size_t pos = 0;

    if ((flags & 0x40) != 0) {
        if (version == 3) {
            if (pos + 4 > body) {
                return total;
            }
            const uint32_t ext_size = rd32be(p + pos);
            pos += 4;
            if (ext_size > body - pos) {
                return total;
            }
            pos += ext_size;
        } else {
            if (pos + 4 > body) {
                return total;
            }
            uint32_t ext_size = syncsafe32(p + pos);
            if (ext_size < 4 || ext_size > body - pos) {
                return total;
            }
            pos += ext_size;
        }
    }

    while (pos + 10 <= body) {
        const uint8_t* frame = p + pos;
        if (frame[0] == 0) {
            break; // padding
        }
        bool id_ok = true;
        for (int i = 0; i < 4; ++i) {
            const uint8_t c = frame[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                id_ok = false;
                break;
            }
        }
        if (!id_ok) {
            break;
        }
        const uint32_t raw_size = rd32be(frame + 4);
        uint32_t frame_size = raw_size;
        if (version == 4) {
            if (syncsafe_ok(frame + 4, 4)) {
                frame_size = syncsafe32(frame + 4);
            }
            if (frame_size == 0 || frame_size > body - pos - 10) {
                // Some writers store plain 32-bit sizes in v2.4 frames.
                if (raw_size > 0 && raw_size <= body - pos - 10) {
                    frame_size = raw_size;
                } else {
                    break;
                }
            }
        } else if (frame_size == 0 || frame_size > body - pos - 10) {
            break;
        }
        pos += 10;
        const uint8_t* data = p + pos;
        const size_t data_size = frame_size;

        if (std::memcmp(frame, "TIT2", 4) == 0) {
            if (out.title.empty()) out.title = decode_id3_text(data, data_size);
        } else if (std::memcmp(frame, "TPE1", 4) == 0) {
            if (out.artist.empty()) out.artist = decode_id3_text(data, data_size);
        } else if (std::memcmp(frame, "TPE2", 4) == 0) {
            if (out.album_artist.empty()) out.album_artist = decode_id3_text(data, data_size);
        } else if (std::memcmp(frame, "TALB", 4) == 0) {
            if (out.album.empty()) out.album = decode_id3_text(data, data_size);
        } else if (std::memcmp(frame, "TCON", 4) == 0) {
            if (out.genre.empty()) out.genre = decode_id3_text(data, data_size);
        } else if (std::memcmp(frame, "TRCK", 4) == 0) {
            if (out.track_no == 0) out.track_no = parse_leading_uint(decode_id3_text(data, data_size));
        } else if (std::memcmp(frame, "TYER", 4) == 0 || std::memcmp(frame, "TDRC", 4) == 0) {
            if (out.year == 0) out.year = parse_year(decode_id3_text(data, data_size));
        } else if (std::memcmp(frame, "TXXX", 4) == 0 && data_size >= 2) {
            // TXXX: encoding byte, description, separator, value. Only the
            // ReplayGain descriptions are read; everything else is skipped.
            const uint8_t enc = data[0];
            size_t desc_end = std::wstring::npos;
            size_t value_start = std::wstring::npos;
            if (enc == 1 || enc == 2) {
                size_t start = 1;
                if (enc == 1 && data_size >= 3 &&
                    ((data[1] == 0xFF && data[2] == 0xFE) || (data[1] == 0xFE && data[2] == 0xFF)))
                    start = 3;
                for (size_t i = start; i + 1 < data_size; i += 2) {
                    if (data[i] == 0 && data[i + 1] == 0) {
                        desc_end = i;
                        value_start = i + 2;
                        break;
                    }
                }
            } else {
                for (size_t i = 1; i < data_size; ++i) {
                    if (data[i] == 0) {
                        desc_end = i;
                        value_start = i + 1;
                        break;
                    }
                }
            }
            if (desc_end != std::wstring::npos && value_start < data_size) {
                const std::wstring desc =
                    to_lower_ascii(decode_id3_text(data, desc_end + 1));
                if (desc == L"replaygain_track_gain" || desc == L"replaygain_album_gain") {
                    std::vector<uint8_t> buf;
                    buf.reserve(data_size - value_start + 1);
                    buf.push_back(enc);
                    buf.insert(buf.end(), data + value_start, data + data_size);
                    apply_replaygain_value(desc, decode_id3_text(buf.data(), buf.size()), out);
                }
            }
        }
        pos += frame_size;
    }
    return total;
}

// ---------------------------------------------------------------------------
// Vorbis comments (FLAC, Ogg Vorbis, Opus)
// ---------------------------------------------------------------------------

void apply_comment_field(const std::string& key, const std::wstring& value, Track& out)
{
    if (value.empty()) {
        return;
    }
    if (key == "title") {
        if (out.title.empty()) out.title = value;
    } else if (key == "artist") {
        if (out.artist.empty()) out.artist = value;
    } else if (key == "album") {
        if (out.album.empty()) out.album = value;
    } else if (key == "albumartist" || key == "album artist") {
        if (out.album_artist.empty()) out.album_artist = value;
    } else if (key == "genre") {
        if (out.genre.empty()) out.genre = value;
    } else if (key == "tracknumber") {
        if (out.track_no == 0) out.track_no = parse_leading_uint(value);
    } else if (key == "date" || key == "year") {
        if (out.year == 0) out.year = parse_year(value);
    } else if (key == "replaygain_track_gain" || key == "replaygain_album_gain") {
        apply_replaygain_value(key == "replaygain_track_gain" ? L"replaygain_track_gain"
                                                              : L"replaygain_album_gain",
                                value, out);
    }
}

// d[pos..) starts with the vendor length.
void parse_vorbis_comment_block(const uint8_t* d, size_t n, size_t pos, Track& out)
{
    if (pos > n || n - pos < 8) {
        return;
    }
    const uint32_t vendor_len = rd32le(d + pos);
    pos += 4;
    if (vendor_len > n - pos) {
        return;
    }
    pos += vendor_len;
    if (n - pos < 4) {
        return;
    }
    const uint32_t count = rd32le(d + pos);
    pos += 4;
    for (uint32_t i = 0; i < count; ++i) {
        if (n - pos < 4) {
            break;
        }
        const uint32_t len = rd32le(d + pos);
        pos += 4;
        if (len > n - pos) {
            break;
        }
        const uint8_t* entry = d + pos;
        pos += len;
        size_t eq = 0;
        while (eq < len && entry[eq] != '=') {
            ++eq;
        }
        if (eq == 0 || eq >= len) {
            continue;
        }
        std::string key;
        key.reserve(24);
        for (size_t k = 0; k < eq && k < 64; ++k) {
            unsigned char c = entry[k];
            if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
            key.push_back(static_cast<char>(c));
        }
        const std::wstring value = sanitize_text(decode_utf8(entry + eq + 1, len - eq - 1));
        apply_comment_field(key, value, out);
    }
}

// ---------------------------------------------------------------------------
// MPEG audio (MP3/MP2)
// ---------------------------------------------------------------------------

struct MpegFrame {
    int version = 0; // 1 = MPEG1, 2 = MPEG2, 25 = MPEG2.5
    int layer = 0;   // 1, 2, 3
    uint32_t sample_rate = 0;
    uint32_t bitrate_kbps = 0;
    uint32_t channels = 0;
    uint32_t samples_per_frame = 0;
    uint32_t frame_size = 0;
};

bool parse_mpeg_header(const uint8_t* p, MpegFrame& f)
{
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0) {
        return false;
    }
    const int version_bits = (p[1] >> 3) & 3;
    if (version_bits == 1) {
        return false;
    }
    const int layer_bits = (p[1] >> 1) & 3;
    if (layer_bits == 0) {
        return false;
    }
    f.layer = 4 - layer_bits;
    f.version = version_bits == 3 ? 1 : (version_bits == 2 ? 2 : 25);

    const int bitrate_index = (p[2] >> 4) & 0x0F;
    if (bitrate_index == 0 || bitrate_index == 15) {
        return false;
    }
    const int rate_index = (p[2] >> 2) & 3;
    if (rate_index == 3) {
        return false;
    }

    static const uint32_t kRates1[3] = {44100, 48000, 32000};
    static const uint32_t kRates2[3] = {22050, 24000, 16000};
    static const uint32_t kRates25[3] = {11025, 12000, 8000};
    f.sample_rate = f.version == 1 ? kRates1[rate_index] : (f.version == 2 ? kRates2[rate_index] : kRates25[rate_index]);

    static const uint16_t kBrates1L1[15] = {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448};
    static const uint16_t kBrates1L2[15] = {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384};
    static const uint16_t kBrates1L3[15] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    static const uint16_t kBrates2L1[15] = {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256};
    static const uint16_t kBrates2L23[15] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    if (f.version == 1) {
        f.bitrate_kbps = f.layer == 1 ? kBrates1L1[bitrate_index]
                                      : (f.layer == 2 ? kBrates1L2[bitrate_index] : kBrates1L3[bitrate_index]);
    } else {
        f.bitrate_kbps = f.layer == 1 ? kBrates2L1[bitrate_index] : kBrates2L23[bitrate_index];
    }

    const uint32_t padding = (p[2] >> 1) & 1;
    f.channels = ((p[3] >> 6) & 3) == 3 ? 1 : 2;
    const uint32_t bitrate_bps = f.bitrate_kbps * 1000u;
    if (f.layer == 1) {
        f.samples_per_frame = 384;
        f.frame_size = (12 * bitrate_bps / f.sample_rate + padding) * 4;
    } else if (f.layer == 2) {
        f.samples_per_frame = 1152;
        f.frame_size = 144 * bitrate_bps / f.sample_rate + padding;
    } else {
        f.samples_per_frame = f.version == 1 ? 1152 : 576;
        f.frame_size = (f.version == 1 ? 144u : 72u) * bitrate_bps / f.sample_rate + padding;
    }
    if (f.frame_size < 4 || f.frame_size > 8192) {
        return false;
    }
    return true;
}

bool mpeg_is_consistent(const MpegFrame& a, const MpegFrame& b)
{
    return a.version == b.version && a.layer == b.layer && a.sample_rate == b.sample_rate;
}

void parse_mpeg_file(const Source& src, Track& out)
{
    const uint64_t file_size = src.size();
    uint64_t audio_start = 0;

    uint8_t id3[10];
    if (src.read_exact(0, id3, 10) && std::memcmp(id3, "ID3", 3) == 0 &&
        id3[3] >= 3 && id3[3] <= 4 && syncsafe_ok(id3 + 6, 4)) {
        const uint32_t tag_size = syncsafe32(id3 + 6);
        const uint64_t total = 10ull + tag_size + ((id3[3] == 4 && (id3[5] & 0x10)) ? 10ull : 0ull);
        const uint64_t avail = std::min<uint64_t>(total, file_size);
        if (avail > 10 && avail - 10 <= kMaxTagRead) {
            std::vector<uint8_t> tag = src.read_vec(0, static_cast<size_t>(avail));
            parse_id3v2_buffer(tag.data(), tag.size(), out);
        }
        audio_start = std::min(total, file_size);
    }
    if (audio_start >= file_size) {
        return;
    }

    const size_t probe_len = static_cast<size_t>(std::min<uint64_t>(65536, file_size - audio_start));
    std::vector<uint8_t> probe = src.read_vec(audio_start, probe_len);
    MpegFrame frame;
    bool found = false;
    size_t frame_off = 0;
    for (size_t off = 0; off + 4 <= probe.size(); ++off) {
        if (probe[off] != 0xFF || (probe[off + 1] & 0xE0) != 0xE0) {
            continue;
        }
        MpegFrame candidate;
        if (!parse_mpeg_header(probe.data() + off, candidate)) {
            continue;
        }
        const uint64_t abs = audio_start + off;
        const uint64_t next = abs + candidate.frame_size;
        if (next + 4 <= file_size) {
            uint8_t nh[4];
            if (!src.read_exact(next, nh, 4)) {
                continue;
            }
            MpegFrame next_frame;
            if (!parse_mpeg_header(nh, next_frame) || !mpeg_is_consistent(candidate, next_frame)) {
                continue;
            }
        }
        frame = candidate;
        frame_off = off;
        found = true;
        break;
    }
    if (!found) {
        return;
    }

    const uint64_t frame_abs = audio_start + frame_off;
    out.sample_rate = frame.sample_rate;
    out.channels = frame.channels;

    // Xing/Info VBR header sits right after the side information.
    uint32_t side_info = 0;
    if (frame.version == 1) {
        side_info = frame.channels == 1 ? 17 : 32;
    } else {
        side_info = frame.channels == 1 ? 9 : 17;
    }
    const uint64_t xing_off = frame_abs + 4 + side_info;
    uint64_t xing_bytes = 0;
    bool have_xing_frames = false;
    uint8_t xing[16];
    if (src.read_exact(xing_off, xing, 4) &&
        (std::memcmp(xing, "Xing", 4) == 0 || std::memcmp(xing, "Info", 4) == 0) &&
        src.read_exact(xing_off + 4, xing + 4, 8)) {
        const uint32_t flags = rd32be(xing + 4);
        uint64_t cursor = xing_off + 8;
        if ((flags & 1u) != 0) {
            uint8_t b[4];
            if (src.read_exact(cursor, b, 4)) {
                const uint32_t frames = rd32be(b);
                if (frames > 0 && frame.samples_per_frame > 0) {
                    out.duration_sec = static_cast<double>(frames) * frame.samples_per_frame / frame.sample_rate;
                    have_xing_frames = out.duration_sec > 0.0;
                }
            }
            cursor += 4;
        }
        if ((flags & 2u) != 0) {
            uint8_t b[4];
            if (src.read_exact(cursor, b, 4)) {
                xing_bytes = rd32be(b);
            }
        }
    }

    uint64_t audio_bytes = file_size - frame_abs;
    if (have_xing_frames) {
        const uint64_t bytes = xing_bytes > 0 ? xing_bytes : audio_bytes;
        const double kbps = static_cast<double>(bytes) * 8.0 / out.duration_sec / 1000.0;
        if (kbps > 0.5) {
            out.bitrate_kbps = static_cast<uint32_t>(std::min<double>(kbps + 0.5, 4294967295.0));
        } else {
            out.bitrate_kbps = frame.bitrate_kbps;
        }
    } else {
        out.bitrate_kbps = frame.bitrate_kbps;
        if (frame.bitrate_kbps > 0) {
            out.duration_sec = static_cast<double>(audio_bytes) * 8.0 / (static_cast<double>(frame.bitrate_kbps) * 1000.0);
        }
    }

    // ID3v1 fallback at the very end of the file.
    if (file_size >= 128) {
        uint8_t v1[128];
        if (src.read_exact(file_size - 128, v1, 128) && std::memcmp(v1, "TAG", 3) == 0) {
            const std::wstring title = parse_id3v1_field(v1 + 3, 30);
            const std::wstring artist = parse_id3v1_field(v1 + 33, 30);
            const std::wstring album = parse_id3v1_field(v1 + 63, 30);
            const std::wstring year = parse_id3v1_field(v1 + 93, 4);
            if (out.title.empty()) out.title = title;
            if (out.artist.empty()) out.artist = artist;
            if (out.album.empty()) out.album = album;
            if (out.year == 0) out.year = parse_year(year);
            if (out.track_no == 0 && v1[125] == 0 && v1[126] != 0) {
                out.track_no = v1[126];
            }
        }
    }
}

// ---------------------------------------------------------------------------
// WAV (RIFF)
// ---------------------------------------------------------------------------

void parse_riff_info(const uint8_t* d, size_t n, Track& out)
{
    size_t pos = 0;
    int guard = 0;
    while (pos + 8 <= n && guard++ < 4096) {
        const uint8_t* id = d + pos;
        uint32_t size = rd32le(d + pos + 4);
        pos += 8;
        if (size > n - pos) {
            size = static_cast<uint32_t>(n - pos);
        }
        const std::wstring value = decode_generic_text(d + pos, size);
        if (std::memcmp(id, "INAM", 4) == 0) {
            if (out.title.empty()) out.title = value;
        } else if (std::memcmp(id, "IART", 4) == 0) {
            if (out.artist.empty()) out.artist = value;
        } else if (std::memcmp(id, "IPRD", 4) == 0) {
            if (out.album.empty()) out.album = value;
        } else if (std::memcmp(id, "IGNR", 4) == 0) {
            if (out.genre.empty()) out.genre = value;
        } else if (std::memcmp(id, "ITRK", 4) == 0) {
            if (out.track_no == 0) out.track_no = parse_leading_uint(value);
        } else if (std::memcmp(id, "ICRD", 4) == 0) {
            if (out.year == 0) out.year = parse_year(value);
        }
        pos += size;
        if (size & 1u) {
            ++pos;
        }
    }
}

void parse_wav_file(const Source& src, Track& out)
{
    uint8_t riff[12];
    if (!src.read_exact(0, riff, 12) || std::memcmp(riff, "RIFF", 4) != 0 ||
        std::memcmp(riff + 8, "WAVE", 4) != 0) {
        return;
    }
    const uint64_t file_size = src.size();
    uint64_t off = 12;
    bool have_fmt = false;
    bool have_data = false;
    uint32_t channels = 0;
    uint32_t rate = 0;
    uint32_t byte_rate = 0;
    uint32_t bits = 0;
    uint64_t data_size = 0;
    int guard = 0;

    while (off + 8 <= file_size && guard++ < 65536) {
        uint8_t chunk[8];
        if (!src.read_exact(off, chunk, 8)) {
            break;
        }
        const uint32_t chunk_size = rd32le(chunk + 4);
        const uint64_t data_off = off + 8;
        const uint64_t avail = file_size > data_off ? file_size - data_off : 0;

        if (std::memcmp(chunk, "fmt ", 4) == 0 && !have_fmt) {
            uint8_t fmt[40];
            const size_t want = static_cast<size_t>(std::min<uint64_t>(chunk_size, sizeof(fmt)));
            if (want >= 16 && avail >= want && src.read_exact(data_off, fmt, want)) {
                channels = rd16le(fmt + 2);
                rate = rd32le(fmt + 4);
                byte_rate = rd32le(fmt + 8);
                bits = rd16le(fmt + 14);
                have_fmt = true;
            }
        } else if (std::memcmp(chunk, "data", 4) == 0 && !have_data) {
            data_size = std::min<uint64_t>(chunk_size, avail);
            have_data = true;
        } else if (std::memcmp(chunk, "LIST", 4) == 0 && chunk_size >= 4) {
            const size_t rlen = static_cast<size_t>(std::min<uint64_t>(std::min<uint64_t>(chunk_size, avail), 4ull * 1024ull * 1024ull));
            std::vector<uint8_t> list = src.read_vec(data_off, rlen);
            if (list.size() >= 4 && std::memcmp(list.data(), "INFO", 4) == 0) {
                parse_riff_info(list.data() + 4, list.size() - 4, out);
            }
        }

        const uint64_t next = data_off + static_cast<uint64_t>(chunk_size) + (chunk_size & 1u);
        if (next <= off) {
            break;
        }
        off = next;
    }

    if (!have_fmt) {
        return;
    }
    if (channels > 0 && channels <= 64) out.channels = channels;
    if (rate > 0 && rate <= 1000000) out.sample_rate = rate;
    if (bits > 0 && bits <= 64) out.bits_per_sample = bits;
    if (have_data) {
        if (byte_rate > 0) {
            out.duration_sec = static_cast<double>(data_size) / static_cast<double>(byte_rate);
        } else if (rate > 0 && channels > 0 && bits > 0) {
            out.duration_sec = static_cast<double>(data_size) / (static_cast<double>(rate) * channels * (bits / 8.0));
        }
    }
    uint64_t bytes_per_sec = byte_rate;
    if (bytes_per_sec == 0 && out.duration_sec > 0.0) {
        bytes_per_sec = static_cast<uint64_t>(static_cast<double>(data_size) / out.duration_sec);
    }
    if (bytes_per_sec > 0) {
        const uint64_t kbps = (bytes_per_sec * 8 + 500) / 1000;
        out.bitrate_kbps = static_cast<uint32_t>(std::min<uint64_t>(kbps, 4294967295ull));
    }
}

// ---------------------------------------------------------------------------
// FLAC
// ---------------------------------------------------------------------------

void parse_flac_file(const Source& src, Track& out)
{
    uint8_t magic[4];
    if (!src.read_exact(0, magic, 4) || std::memcmp(magic, "fLaC", 4) != 0) {
        return;
    }
    const uint64_t file_size = src.size();
    uint64_t off = 4;
    int guard = 0;

    while (off + 4 <= file_size && guard++ < 4096) {
        uint8_t h[4];
        if (!src.read_exact(off, h, 4)) {
            break;
        }
        const bool last = (h[0] & 0x80) != 0;
        const uint8_t type = h[0] & 0x7F;
        const uint32_t block_len = (static_cast<uint32_t>(h[1]) << 16) | (static_cast<uint32_t>(h[2]) << 8) | h[3];
        const uint64_t data_off = off + 4;
        const uint64_t avail = file_size > data_off ? file_size - data_off : 0;
        const bool truncated = block_len > avail;

        if (type == 0 && avail >= 34) {
            uint8_t b[34];
            if (src.read_exact(data_off, b, 34)) {
                const uint32_t rate = (static_cast<uint32_t>(b[10]) << 12) | (static_cast<uint32_t>(b[11]) << 4) | (b[12] >> 4);
                const uint32_t channels = ((b[12] >> 1) & 7) + 1;
                const uint32_t bits = ((static_cast<uint32_t>(b[12] & 1)) << 4) | (b[13] >> 4);
                const uint64_t total_samples = (static_cast<uint64_t>(b[13] & 0x0F) << 32) |
                                               (static_cast<uint64_t>(b[14]) << 24) | (static_cast<uint64_t>(b[15]) << 16) |
                                               (static_cast<uint64_t>(b[16]) << 8) | b[17];
                if (rate > 0 && rate <= 1000000) {
                    out.sample_rate = rate;
                    out.channels = channels;
                    if (bits > 0 && bits <= 32) {
                        out.bits_per_sample = bits + 1;
                    }
                    if (total_samples > 0) {
                        out.duration_sec = static_cast<double>(total_samples) / static_cast<double>(rate);
                    }
                }
            }
        } else if (type == 4 && avail > 0) {
            const size_t rlen = static_cast<size_t>(std::min<uint64_t>(std::min<uint64_t>(block_len, avail), kMaxTagRead));
            std::vector<uint8_t> vc = src.read_vec(data_off, rlen);
            parse_vorbis_comment_block(vc.data(), vc.size(), 0, out);
        }

        if (truncated) {
            break;
        }
        off = data_off + block_len;
        if (last) {
            break;
        }
    }

    if (out.duration_sec > 0.0 && file_size > 0) {
        const double kbps = static_cast<double>(file_size) * 8.0 / out.duration_sec / 1000.0;
        if (kbps > 0.5) {
            out.bitrate_kbps = static_cast<uint32_t>(std::min<double>(kbps + 0.5, 4294967295.0));
        }
    }
}

// ---------------------------------------------------------------------------
// Ogg (Vorbis, Opus)
// ---------------------------------------------------------------------------

uint64_t ogg_last_granule(const Source& src, uint64_t file_size)
{
    const uint64_t tail_size = std::min<uint64_t>(file_size, 65536);
    const uint64_t tail_start = file_size - tail_size;
    const std::vector<uint8_t> tail = src.read_vec(tail_start, static_cast<size_t>(tail_size));
    for (size_t i = tail.size(); i >= 27; --i) {
        const size_t pos = i - 4;
        if (tail[pos] != 'O' || tail[pos + 1] != 'g' || tail[pos + 2] != 'g' || tail[pos + 3] != 'S') {
            continue;
        }
        if (tail[pos + 4] != 0) {
            continue;
        }
        const uint8_t segments = tail[pos + 26];
        if (pos + 27 + segments > tail.size()) {
            continue;
        }
        uint32_t body = 0;
        for (size_t k = 0; k < segments; ++k) {
            body += tail[pos + 27 + k];
        }
        if (pos + 27 + segments + body > tail.size()) {
            continue;
        }
        const int64_t granule = static_cast<int64_t>(rd64le(&tail[pos + 6]));
        if (granule >= 0) {
            return static_cast<uint64_t>(granule);
        }
    }
    return 0;
}

void parse_ogg_file(const Source& src, Track& out)
{
    const uint64_t file_size = src.size();
    uint64_t off = 0;
    std::vector<uint8_t> packet;
    int packet_index = 0;
    bool have_id = false;
    bool have_comment = false;
    bool is_opus = false;
    uint32_t pre_skip = 0;
    uint32_t rate = 0;
    int guard = 0;

    while (off + 27 <= file_size && guard++ < 4096) {
        uint8_t hdr[27];
        if (!src.read_exact(off, hdr, 27)) {
            break;
        }
        if (std::memcmp(hdr, "OggS", 4) != 0) {
            break;
        }
        const uint8_t segments = hdr[26];
        if (off + 27 + segments > file_size) {
            break;
        }
        std::vector<uint8_t> lacing = src.read_vec(off + 27, segments);
        if (lacing.size() != segments) {
            break;
        }
        uint32_t body = 0;
        for (uint8_t s : lacing) {
            body += s;
        }
        const uint64_t data_off = off + 27 + segments;
        if (data_off + body > file_size) {
            break;
        }
        if (body > 8u * 1024u * 1024u) {
            break; // header pages this large are not something we parse
        }
        std::vector<uint8_t> page = src.read_vec(data_off, body);
        if (page.size() != body) {
            break;
        }

        size_t p = 0;
        for (uint8_t s : lacing) {
            if (p + s > page.size()) {
                break;
            }
            if (packet.size() + s > 4u * 1024u * 1024u) {
                packet.clear();
                break;
            }
            packet.insert(packet.end(), page.begin() + static_cast<std::ptrdiff_t>(p),
                          page.begin() + static_cast<std::ptrdiff_t>(p + s));
            p += s;
            if (s < 255) {
                if (packet_index == 0) {
                    if (packet.size() >= 30 && packet[0] == 1 && std::memcmp(packet.data() + 1, "vorbis", 6) == 0) {
                        const uint32_t ch = packet[11];
                        const uint32_t r = rd32le(packet.data() + 12);
                        if (ch > 0 && ch <= 64) out.channels = ch;
                        if (r > 0 && r <= 1000000) {
                            rate = r;
                            out.sample_rate = r;
                        }
                        have_id = true;
                    } else if (packet.size() >= 19 && std::memcmp(packet.data(), "OpusHead", 8) == 0) {
                        is_opus = true;
                        const uint32_t ch = packet[9];
                        if (ch > 0 && ch <= 64) out.channels = ch;
                        pre_skip = rd16le(packet.data() + 10);
                        rate = 48000;
                        out.sample_rate = 48000;
                        have_id = true;
                    }
                } else if (packet_index == 1) {
                    if (packet.size() >= 7 && packet[0] == 3 && std::memcmp(packet.data() + 1, "vorbis", 6) == 0) {
                        parse_vorbis_comment_block(packet.data(), packet.size(), 7, out);
                        have_comment = true;
                    } else if (packet.size() >= 8 && std::memcmp(packet.data(), "OpusTags", 8) == 0) {
                        parse_vorbis_comment_block(packet.data(), packet.size(), 8, out);
                        have_comment = true;
                    }
                }
                ++packet_index;
                packet.clear();
            }
        }
        off = data_off + body;
        if (have_id && have_comment) {
            break;
        }
    }

    if (rate > 0) {
        uint64_t granule = ogg_last_granule(src, file_size);
        if (is_opus) {
            if (granule > pre_skip) {
                granule -= pre_skip;
            } else {
                granule = 0;
            }
        }
        if (granule > 0) {
            out.duration_sec = static_cast<double>(granule) / static_cast<double>(rate);
        }
    }
    if (out.duration_sec > 0.0 && file_size > 0) {
        const double kbps = static_cast<double>(file_size) * 8.0 / out.duration_sec / 1000.0;
        if (kbps > 0.5) {
            out.bitrate_kbps = static_cast<uint32_t>(std::min<double>(kbps + 0.5, 4294967295.0));
        }
    }
}

// ---------------------------------------------------------------------------
// MP4 / M4A / M4B (ISO BMFF)
// ---------------------------------------------------------------------------

struct Atom {
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t header = 8;
    uint8_t type[4] = {0, 0, 0, 0};
    uint64_t payload() const { return offset + header; }
    uint64_t end() const { return offset + size; }
};

bool atom_type_is(const Atom& a, const char* type)
{
    return std::memcmp(a.type, type, 4) == 0;
}

bool read_atom(const Source& src, uint64_t off, uint64_t limit, Atom& a)
{
    if (limit > src.size()) {
        limit = src.size();
    }
    if (off > limit || limit - off < 8) {
        return false;
    }
    uint8_t h[16];
    if (!src.read_exact(off, h, 8)) {
        return false;
    }
    uint64_t size = rd32be(h);
    a.offset = off;
    a.header = 8;
    std::memcpy(a.type, h + 4, 4);
    if (size == 1) {
        if (limit - off < 16 || !src.read_exact(off + 8, h + 8, 8)) {
            return false;
        }
        size = rd64be(h + 8);
        a.header = 16;
        if (size < 16) {
            return false;
        }
    } else if (size == 0) {
        size = limit - off;
    } else if (size < 8) {
        return false;
    }
    if (size > limit - off) {
        return false;
    }
    a.size = size;
    return true;
}

template <typename Fn>
void for_each_child(const Source& src, uint64_t begin, uint64_t end, Fn&& fn)
{
    uint64_t off = begin;
    int guard = 0;
    while (off + 8 <= end && guard++ < 100000) {
        Atom a;
        if (!read_atom(src, off, end, a)) {
            return;
        }
        if (!fn(a)) {
            return;
        }
        if (a.size == 0) {
            return;
        }
        off += a.size;
    }
}

struct Mp4TrackInfo {
    bool present = false;
    bool has_handler = false;
    std::string handler;
    bool has_mdhd = false;
    uint32_t timescale = 0;
    uint64_t duration = 0;
    bool has_sample = false;
    uint32_t channels = 0;
    uint32_t rate = 0;
    uint32_t bits = 0;
    uint32_t bitrate = 0; // bits per second from ALAC config
};

void mp4_parse_time_header(const Source& src, const Atom& a, uint32_t& timescale, uint64_t& duration)
{
    const uint64_t plen = a.size - a.header;
    if (plen < 4) {
        return;
    }
    uint8_t b[32];
    if (!src.read_exact(a.payload(), b, 4)) {
        return;
    }
    if (b[0] == 1) {
        if (plen < 32 || !src.read_exact(a.payload(), b, 32)) {
            return;
        }
        timescale = rd32be(b + 20);
        duration = rd64be(b + 24);
    } else {
        if (plen < 20 || !src.read_exact(a.payload(), b, 20)) {
            return;
        }
        timescale = rd32be(b + 12);
        duration = rd32be(b + 16);
    }
}

void mp4_parse_sample_entry(const Source& src, const Atom& stsd, Mp4TrackInfo& info)
{
    const uint64_t payload = stsd.payload();
    if (stsd.size - stsd.header < 16) {
        return;
    }
    uint8_t b[8];
    if (!src.read_exact(payload, b, 8)) {
        return;
    }
    const uint32_t count = rd32be(b + 4);
    if (count == 0) {
        return;
    }
    uint64_t off = payload + 8;
    const uint64_t end = stsd.end();
    for (uint32_t i = 0; i < count && off + 8 <= end; ++i) {
        Atom e;
        if (!read_atom(src, off, end, e)) {
            return;
        }
        if (e.header != 8) {
            return;
        }
        if (e.size - 8 >= 28) {
            uint8_t sb[28];
            if (src.read_exact(off + 8, sb, 28)) {
                const uint16_t version = rd16be(sb);
                const uint32_t ch = rd16be(sb + 16);
                const uint32_t sz = rd16be(sb + 18);
                const uint32_t sr = rd32be(sb + 24) >> 16;
                uint32_t alac_bits = 0, alac_ch = 0, alac_rate = 0, alac_br = 0;
                if (std::memcmp(e.type, "alac", 4) == 0) {
                    const uint64_t child_base = off + 8 + 28 + (version == 1 ? 16u : 0u);
                    if (child_base + 8 <= e.end()) {
                        Atom c;
                        if (read_atom(src, child_base, e.end(), c) && atom_type_is(c, "alac") && c.size - c.header >= 28) {
                            uint8_t cfg[28];
                            if (src.read_exact(c.payload(), cfg, 28)) {
                                alac_bits = cfg[9];
                                alac_ch = cfg[13];
                                alac_br = rd32be(cfg + 20);
                                alac_rate = rd32be(cfg + 24);
                            }
                        }
                    }
                }
                if (alac_ch > 0 && alac_ch <= 64) {
                    info.channels = alac_ch;
                } else if (ch > 0 && ch <= 64) {
                    info.channels = ch;
                }
                if (alac_rate > 0 && alac_rate <= 1000000) {
                    info.rate = alac_rate;
                } else if (sr > 0 && sr <= 1000000) {
                    info.rate = sr;
                }
                if (alac_bits > 0 && alac_bits <= 64) {
                    info.bits = alac_bits;
                } else if (sz > 0 && sz <= 64) {
                    info.bits = sz;
                }
                if (alac_br > 0) {
                    info.bitrate = alac_br;
                }
                info.has_sample = true;
                return;
            }
        }
        off += e.size;
    }
}

void mp4_parse_trak(const Source& src, const Atom& trak, Mp4TrackInfo& info)
{
    info.present = true;
    for_each_child(src, trak.payload(), trak.end(), [&](const Atom& a) -> bool {
        if (!atom_type_is(a, "mdia")) {
            return true;
        }
        for_each_child(src, a.payload(), a.end(), [&](const Atom& m) -> bool {
            if (atom_type_is(m, "mdhd")) {
                uint32_t ts = 0;
                uint64_t dur = 0;
                mp4_parse_time_header(src, m, ts, dur);
                if (ts > 0) {
                    info.timescale = ts;
                    info.duration = dur;
                    info.has_mdhd = true;
                }
            } else if (atom_type_is(m, "hdlr")) {
                uint8_t hb[12];
                if (m.size - m.header >= 12 && src.read_exact(m.payload(), hb, 12)) {
                    info.handler.assign(reinterpret_cast<const char*>(hb + 8), 4);
                    info.has_handler = true;
                }
            } else if (atom_type_is(m, "minf")) {
                for_each_child(src, m.payload(), m.end(), [&](const Atom& minf) -> bool {
                    if (!atom_type_is(minf, "stbl")) {
                        return true;
                    }
                    for_each_child(src, minf.payload(), minf.end(), [&](const Atom& stbl) -> bool {
                        if (atom_type_is(stbl, "stsd")) {
                            mp4_parse_sample_entry(src, stbl, info);
                        }
                        return true;
                    });
                    return true;
                });
            }
            return true;
        });
        return true;
    });
}

std::wstring decode_mp4_text(const uint8_t* p, size_t n, uint32_t data_type)
{
    if (n == 0) {
        return std::wstring();
    }
    if (data_type == 2) {
        return sanitize_text(decode_utf16(p, n, true));
    }
    if (data_type == 1) {
        return sanitize_text(decode_utf8(p, n));
    }
    return decode_generic_text(p, n);
}

void mp4_apply_ilst_item(const uint8_t* type, const uint8_t* value, size_t value_len, uint32_t data_type, Track& out)
{
    if (value_len == 0) {
        return;
    }
    if (std::memcmp(type, "\xA9" "nam", 4) == 0) {
        const std::wstring text = decode_mp4_text(value, value_len, data_type);
        if (out.title.empty()) out.title = text;
    } else if (std::memcmp(type, "\xA9" "ART", 4) == 0) {
        const std::wstring text = decode_mp4_text(value, value_len, data_type);
        if (out.artist.empty()) out.artist = text;
    } else if (std::memcmp(type, "\xA9" "alb", 4) == 0) {
        const std::wstring text = decode_mp4_text(value, value_len, data_type);
        if (out.album.empty()) out.album = text;
    } else if (std::memcmp(type, "aART", 4) == 0) {
        const std::wstring text = decode_mp4_text(value, value_len, data_type);
        if (out.album_artist.empty()) out.album_artist = text;
    } else if (std::memcmp(type, "\xA9" "gen", 4) == 0) {
        const std::wstring text = decode_mp4_text(value, value_len, data_type);
        if (out.genre.empty()) out.genre = text;
    } else if (std::memcmp(type, "\xA9" "day", 4) == 0) {
        const std::wstring text = decode_mp4_text(value, value_len, data_type);
        if (out.year == 0) out.year = parse_year(text);
    } else if (std::memcmp(type, "trkn", 4) == 0) {
        if (out.track_no == 0 && value_len >= 4) {
            out.track_no = rd16be(value + 2);
        }
    }
}

void mp4_parse_ilst(const Source& src, const Atom& ilst, Track& out)
{
    for_each_child(src, ilst.payload(), ilst.end(), [&](const Atom& item) -> bool {
        if (item.header != 8) {
            return true;
        }
        if (std::memcmp(item.type, "----", 4) == 0) {
            // Freeform item (mean/name/data): ReplayGain lives here.
            std::wstring name;
            std::vector<uint8_t> value;
            uint32_t dtype = 0;
            bool have_value = false;
            for_each_child(src, item.payload(), item.end(), [&](const Atom& child) -> bool {
                if (atom_type_is(child, "name")) {
                    const size_t len = static_cast<size_t>(std::min<uint64_t>(child.size - child.header, 4096));
                    const std::vector<uint8_t> raw = src.read_vec(child.payload(), len);
                    name = to_lower_ascii(sanitize_text(decode_utf8(raw.data(), raw.size())));
                } else if (atom_type_is(child, "data")) {
                    const uint64_t dlen = child.size - child.header;
                    if (dlen >= 8) {
                        uint8_t dh[8];
                        if (src.read_exact(child.payload(), dh, 8)) {
                            dtype = rd32be(dh);
                            const size_t vlen =
                                static_cast<size_t>(std::min<uint64_t>(dlen - 8, 65536));
                            value = src.read_vec(child.payload() + 8, vlen);
                            have_value = true;
                        }
                    }
                }
                return true;
            });
            if (have_value)
                apply_replaygain_value(name, decode_mp4_text(value.data(), value.size(), dtype), out);
            return true;
        }
        for_each_child(src, item.payload(), item.end(), [&](const Atom& data) -> bool {
            if (!atom_type_is(data, "data")) {
                return true;
            }
            const uint64_t dlen = data.size - data.header;
            if (dlen < 8) {
                return true;
            }
            uint8_t dh[8];
            if (!src.read_exact(data.payload(), dh, 8)) {
                return true;
            }
            const uint32_t data_type = rd32be(dh);
            const size_t value_len = static_cast<size_t>(std::min<uint64_t>(dlen - 8, 65536));
            std::vector<uint8_t> value = src.read_vec(data.payload() + 8, value_len);
            mp4_apply_ilst_item(item.type, value.data(), value.size(), data_type, out);
            return false;
        });
        return true;
    });
}

void mp4_parse_meta(const Source& src, const Atom& meta, Track& out)
{
    const uint64_t p = meta.payload();
    const uint64_t end = meta.end();
    if (end - p < 8) {
        return;
    }
    uint8_t h[8];
    if (!src.read_exact(p, h, 8)) {
        return;
    }
    bool type_like = true;
    for (int i = 4; i < 8; ++i) {
        const uint8_t c = h[i];
        if (!((c >= 0x20 && c <= 0x7E) || c == 0xA9)) {
            type_like = false;
            break;
        }
    }
    // ISO meta is a full box (4 bytes version/flags); QuickTime files omit it.
    const uint64_t child_start = type_like ? p : p + 4;
    for_each_child(src, child_start, end, [&](const Atom& a) -> bool {
        if (atom_type_is(a, "ilst")) {
            mp4_parse_ilst(src, a, out);
        }
        return true;
    });
}

void parse_mp4_file(const Source& src, Track& out)
{
    const uint64_t file_size = src.size();
    uint64_t off = 0;
    Atom moov;
    bool have_moov = false;
    for (int guard = 0; guard < 4096 && off + 8 <= file_size; ++guard) {
        Atom a;
        if (!read_atom(src, off, file_size, a) || a.size == 0) {
            break;
        }
        if (atom_type_is(a, "moov")) {
            moov = a;
            have_moov = true;
            break;
        }
        off += a.size;
    }
    if (!have_moov) {
        return;
    }

    uint32_t mv_timescale = 0;
    uint64_t mv_duration = 0;
    std::vector<Mp4TrackInfo> tracks;
    for_each_child(src, moov.payload(), moov.end(), [&](const Atom& a) -> bool {
        if (atom_type_is(a, "mvhd")) {
            mp4_parse_time_header(src, a, mv_timescale, mv_duration);
        } else if (atom_type_is(a, "trak")) {
            Mp4TrackInfo info;
            mp4_parse_trak(src, a, info);
            tracks.push_back(std::move(info));
        } else if (atom_type_is(a, "udta")) {
            for_each_child(src, a.payload(), a.end(), [&](const Atom& u) -> bool {
                if (atom_type_is(u, "meta")) {
                    mp4_parse_meta(src, u, out);
                }
                return true;
            });
        } else if (atom_type_is(a, "meta")) {
            mp4_parse_meta(src, a, out);
        }
        return true;
    });

    const Mp4TrackInfo* audio = nullptr;
    for (const Mp4TrackInfo& t : tracks) {
        if (t.has_handler && t.handler == "soun") {
            audio = &t;
            break;
        }
    }
    if (audio == nullptr) {
        for (const Mp4TrackInfo& t : tracks) {
            if (t.has_sample) {
                audio = &t;
                break;
            }
        }
    }

    double duration = 0.0;
    if (audio != nullptr) {
        if (audio->timescale > 0 && audio->duration > 0) {
            duration = static_cast<double>(audio->duration) / static_cast<double>(audio->timescale);
        }
        if (audio->channels > 0 && audio->channels <= 64) out.channels = audio->channels;
        uint32_t rate = audio->rate;
        if (rate == 0 && audio->timescale > 0 && audio->timescale <= 1000000) {
            rate = audio->timescale;
        }
        if (rate > 0 && rate <= 1000000) out.sample_rate = rate;
        if (audio->bits > 0 && audio->bits <= 64) out.bits_per_sample = audio->bits;
        if (audio->bitrate > 0) out.bitrate_kbps = audio->bitrate / 1000;
    }
    if (duration <= 0.0 && mv_timescale > 0 && mv_duration > 0) {
        duration = static_cast<double>(mv_duration) / static_cast<double>(mv_timescale);
    }
    if (duration > 0.0 && duration < 1e9) {
        out.duration_sec = duration;
    }
    if (out.duration_sec > 0.0 && out.bitrate_kbps == 0) {
        const double kbps = static_cast<double>(file_size) * 8.0 / out.duration_sec / 1000.0;
        if (kbps > 0.5) {
            out.bitrate_kbps = static_cast<uint32_t>(std::min<double>(kbps + 0.5, 4294967295.0));
        }
    }
}

// ---------------------------------------------------------------------------
// AIFF / AIFF-C
// ---------------------------------------------------------------------------

double read_extended80(const uint8_t* p)
{
    const uint16_t se = rd16be(p);
    const uint64_t mantissa = rd64be(p + 2);
    const int exponent = se & 0x7FFF;
    const bool negative = (se & 0x8000) != 0;
    if (exponent == 0 || exponent == 0x7FFF || mantissa == 0) {
        return 0.0;
    }
    const double value = std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63);
    return negative ? -value : value;
}

std::wstring read_text_chunk(const Source& src, uint64_t offset, uint64_t size, uint64_t cap)
{
    const uint64_t len = std::min(size, cap);
    if (len == 0) {
        return std::wstring();
    }
    std::vector<uint8_t> data = src.read_vec(offset, static_cast<size_t>(len));
    return decode_generic_text(data.data(), data.size());
}

void parse_aiff_file(const Source& src, Track& out)
{
    uint8_t form[12];
    if (!src.read_exact(0, form, 12) || std::memcmp(form, "FORM", 4) != 0) {
        return;
    }
    const bool aifc = std::memcmp(form + 8, "AIFC", 4) == 0;
    if (!aifc && std::memcmp(form + 8, "AIFF", 4) != 0) {
        return;
    }
    const uint64_t file_size = src.size();
    uint64_t off = 12;
    bool have_comm = false;
    uint32_t channels = 0;
    uint32_t frames = 0;
    uint32_t sample_size = 0;
    uint32_t rate = 0;
    uint32_t bit_override = 0;
    int guard = 0;

    while (off + 8 <= file_size && guard++ < 65536) {
        uint8_t chunk[8];
        if (!src.read_exact(off, chunk, 8)) {
            break;
        }
        const uint32_t chunk_size = rd32be(chunk + 4);
        const uint64_t data_off = off + 8;
        const uint64_t avail = file_size > data_off ? file_size - data_off : 0;

        if (std::memcmp(chunk, "COMM", 4) == 0 && !have_comm) {
            uint8_t cb[64];
            const size_t want = static_cast<size_t>(std::min<uint64_t>(chunk_size, sizeof(cb)));
            if (want >= 18 && avail >= want && src.read_exact(data_off, cb, want)) {
                channels = rd16be(cb);
                frames = rd32be(cb + 2);
                sample_size = rd16be(cb + 6);
                const double sr = read_extended80(cb + 8);
                if (std::isfinite(sr) && sr >= 1.0 && sr <= 1000000.0) {
                    rate = static_cast<uint32_t>(sr + 0.5);
                }
                if (aifc && want >= 22) {
                    if (std::memcmp(cb + 18, "fl32", 4) == 0) bit_override = 32;
                    else if (std::memcmp(cb + 18, "fl64", 4) == 0) bit_override = 64;
                }
                have_comm = true;
            }
        } else if (std::memcmp(chunk, "NAME", 4) == 0) {
            const std::wstring text = read_text_chunk(src, data_off, std::min<uint64_t>(chunk_size, avail), 65536);
            if (out.title.empty()) out.title = text;
        } else if (std::memcmp(chunk, "AUTH", 4) == 0) {
            const std::wstring text = read_text_chunk(src, data_off, std::min<uint64_t>(chunk_size, avail), 65536);
            if (out.artist.empty()) out.artist = text;
        } else if (std::memcmp(chunk, "ID3 ", 4) == 0) {
            const uint64_t len = std::min<uint64_t>(std::min<uint64_t>(chunk_size, avail), kMaxTagRead);
            if (len > 0) {
                std::vector<uint8_t> tag = src.read_vec(data_off, static_cast<size_t>(len));
                parse_id3v2_buffer(tag.data(), tag.size(), out);
            }
        }

        const uint64_t next = data_off + static_cast<uint64_t>(chunk_size) + (chunk_size & 1u);
        if (next <= off) {
            break;
        }
        off = next;
    }

    if (!have_comm) {
        return;
    }
    const uint32_t bits = bit_override != 0 ? bit_override : (sample_size > 0 && sample_size <= 64 ? sample_size : 0);
    if (channels > 0 && channels <= 64) out.channels = channels;
    if (rate > 0) {
        out.sample_rate = rate;
        if (frames > 0) {
            out.duration_sec = static_cast<double>(frames) / static_cast<double>(rate);
        }
        if (bits > 0) {
            out.bits_per_sample = bits;
            if (channels > 0) {
                const double kbps = static_cast<double>(rate) * channels * bits / 1000.0;
                if (kbps > 0.5) {
                    out.bitrate_kbps = static_cast<uint32_t>(std::min<double>(kbps + 0.5, 4294967295.0));
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// WMA (ASF header objects)
// ---------------------------------------------------------------------------

const uint8_t kAsfHeaderGuid[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
const uint8_t kAsfFilePropsGuid[16] = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
const uint8_t kAsfContentDescGuid[16] = {0x75, 0xB2, 0x26, 0x33, 0x66, 0x8E, 0x11, 0xCF, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
const uint8_t kAsfExtContentDescGuid[16] = {0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11, 0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50};

void parse_asf_file(const Source& src, Track& out)
{
    uint8_t hdr[30];
    if (!src.read_exact(0, hdr, 30) || std::memcmp(hdr, kAsfHeaderGuid, 16) != 0) {
        return;
    }
    const uint64_t header_size = rd64le(hdr + 16);
    const uint32_t header_count = rd32le(hdr + 24);
    if (header_size < 30) {
        return;
    }
    const uint64_t file_size = src.size();
    const uint64_t header_end = std::min<uint64_t>(header_size, file_size);
    uint64_t off = 30;
    int guard = 0;
    const int max_objects = static_cast<int>(std::min<uint32_t>(header_count, 100000u));

    while (off + 24 <= header_end && guard++ < max_objects) {
        uint8_t oh[24];
        if (!src.read_exact(off, oh, 24)) {
            break;
        }
        const uint64_t obj_size = rd64le(oh + 16);
        if (obj_size < 24) {
            break;
        }
        const uint64_t data_off = off + 24;
        const uint64_t avail = header_end - data_off;
        const uint64_t payload_len = std::min<uint64_t>(obj_size - 24, avail);

        if (std::memcmp(oh, kAsfFilePropsGuid, 16) == 0) {
            uint8_t b[80];
            if (payload_len >= 80 && src.read_exact(data_off, b, 80)) {
                const uint64_t play = rd64le(b + 40);
                const uint64_t preroll = rd64le(b + 56);
                const uint32_t max_bitrate = rd32le(b + 76);
                const double duration = static_cast<double>(play) / 1e7 - static_cast<double>(preroll) / 1000.0;
                if (duration > 0.0 && duration < 1e8) {
                    out.duration_sec = duration;
                }
                if (max_bitrate > 0) {
                    out.bitrate_kbps = max_bitrate / 1000;
                }
            }
        } else if (std::memcmp(oh, kAsfContentDescGuid, 16) == 0 && payload_len >= 10) {
            const size_t rlen = static_cast<size_t>(std::min<uint64_t>(payload_len, 1024ull * 1024ull));
            std::vector<uint8_t> b = src.read_vec(data_off, rlen);
            if (b.size() >= 10) {
                size_t p = 10;
                auto take = [&b, &p](uint32_t len) -> std::wstring {
                    if (p > b.size()) {
                        return std::wstring();
                    }
                    const size_t n = std::min<size_t>(len, b.size() - p);
                    std::wstring text = sanitize_text(decode_utf16(b.data() + p, n, false, false));
                    p += n;
                    return text;
                };
                const uint32_t title_len = rd16le(&b[0]);
                const uint32_t author_len = rd16le(&b[2]);
                const uint32_t copyright_len = rd16le(&b[4]);
                const uint32_t desc_len = rd16le(&b[6]);
                const uint32_t rating_len = rd16le(&b[8]);
                const std::wstring title = take(title_len);
                const std::wstring author = take(author_len);
                (void)take(copyright_len);
                (void)take(desc_len);
                (void)take(rating_len);
                if (out.title.empty()) out.title = title;
                if (out.artist.empty()) out.artist = author;
            }
        } else if (std::memcmp(oh, kAsfExtContentDescGuid, 16) == 0 && payload_len >= 2) {
            const size_t rlen = static_cast<size_t>(std::min<uint64_t>(payload_len, 4ull * 1024ull * 1024ull));
            std::vector<uint8_t> b = src.read_vec(data_off, rlen);
            if (b.size() >= 2) {
                const uint32_t desc_count = rd16le(&b[0]);
                size_t p = 2;
                for (uint32_t i = 0; i < desc_count && p + 2 <= b.size(); ++i) {
                    const uint32_t name_len = rd16le(&b[p]);
                    p += 2;
                    if (name_len > b.size() - p) {
                        break;
                    }
                    const std::wstring name = to_lower_ascii(sanitize_text(decode_utf16(&b[p], name_len, false, false)));
                    p += name_len;
                    if (p + 4 > b.size()) {
                        break;
                    }
                    const uint32_t value_type = rd16le(&b[p]);
                    const uint32_t value_len = rd16le(&b[p + 2]);
                    p += 4;
                    if (value_len > b.size() - p) {
                        break;
                    }
                    const uint8_t* value = &b[p];
                    if (name == L"wm/albumtitle") {
                        if (out.album.empty()) out.album = sanitize_text(decode_utf16(value, value_len, false, false));
                    } else if (name == L"wm/albumartist") {
                        if (out.album_artist.empty()) out.album_artist = sanitize_text(decode_utf16(value, value_len, false, false));
                    } else if (name == L"wm/genre") {
                        if (out.genre.empty()) out.genre = sanitize_text(decode_utf16(value, value_len, false, false));
                    } else if (name == L"wm/year") {
                        if (out.year == 0) out.year = parse_year(sanitize_text(decode_utf16(value, value_len, false, false)));
                    } else if (name == L"replaygain_track_gain" || name == L"replaygain_album_gain") {
                        apply_replaygain_value(
                            name, sanitize_text(decode_utf16(value, value_len, false, false)), out);
                    } else if (name == L"wm/tracknumber") {
                        if (out.track_no == 0) {
                            if (value_type == 3 && value_len >= 4) {
                                out.track_no = rd32le(value);
                            } else {
                                out.track_no = parse_leading_uint(sanitize_text(decode_utf16(value, value_len, false, false)));
                            }
                        }
                    }
                    p += value_len;
                }
            }
        }

        if (obj_size > header_end - off) {
            break;
        }
        off += obj_size;
    }
}

// ---------------------------------------------------------------------------
// ADTS AAC
// ---------------------------------------------------------------------------

void parse_adts_file(const Source& src, Track& out)
{
    const uint64_t file_size = src.size();
    uint64_t audio_start = 0;
    uint8_t id3[10];
    if (src.read_exact(0, id3, 10) && std::memcmp(id3, "ID3", 3) == 0 &&
        id3[3] >= 3 && id3[3] <= 4 && syncsafe_ok(id3 + 6, 4)) {
        const uint32_t tag_size = syncsafe32(id3 + 6);
        const uint64_t total = 10ull + tag_size + ((id3[3] == 4 && (id3[5] & 0x10)) ? 10ull : 0ull);
        const uint64_t avail = std::min<uint64_t>(total, file_size);
        if (avail > 10 && avail - 10 <= kMaxTagRead) {
            std::vector<uint8_t> tag = src.read_vec(0, static_cast<size_t>(avail));
            parse_id3v2_buffer(tag.data(), tag.size(), out);
        }
        audio_start = avail;
    }
    if (audio_start >= file_size) {
        return;
    }
    static const uint32_t kAdtsRates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                            22050, 16000, 12000, 11025, 8000, 7350};
    const size_t probe_len = static_cast<size_t>(std::min<uint64_t>(65536, file_size - audio_start));
    const std::vector<uint8_t> probe = src.read_vec(audio_start, probe_len);
    for (size_t off = 0; off + 7 <= probe.size(); ++off) {
        const uint8_t* p = probe.data() + off;
        if (p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) {
            continue;
        }
        const uint32_t sr_index = (p[2] >> 2) & 0x0F;
        if (sr_index >= 13) {
            continue;
        }
        const uint32_t channels = ((p[2] & 1u) << 2) | (p[3] >> 6);
        const uint32_t frame_len = ((static_cast<uint32_t>(p[3]) & 3u) << 11) |
                                   (static_cast<uint32_t>(p[4]) << 3) | (p[5] >> 5);
        const uint32_t header_len = (p[1] & 1) ? 7u : 9u;
        const uint32_t blocks = (p[6] & 3u) + 1u;
        if (frame_len <= header_len || channels == 0 || channels > 8) {
            continue;
        }
        const uint32_t rate = kAdtsRates[sr_index];
        const uint64_t audio_bytes = file_size - (audio_start + off);
        const double duration = (static_cast<double>(audio_bytes) / frame_len) * (1024.0 * blocks) / rate;
        if (duration > 0.0) {
            out.sample_rate = rate;
            out.channels = channels;
            out.duration_sec = duration;
            const double kbps = static_cast<double>(audio_bytes) * 8.0 / duration / 1000.0;
            if (kbps > 0.5) {
                out.bitrate_kbps = static_cast<uint32_t>(std::min<double>(kbps + 0.5, 4294967295.0));
            }
        }
        break;
    }
}

// ---------------------------------------------------------------------------
// Dispatch
// ---------------------------------------------------------------------------

void sniff_and_parse(const Source& src, Track& out)
{
    uint8_t head[16];
    if (!src.read_exact(0, head, 16)) {
        return;
    }
    if (std::memcmp(head, "RIFF", 4) == 0 && std::memcmp(head + 8, "WAVE", 4) == 0) {
        parse_wav_file(src, out);
    } else if (std::memcmp(head, "fLaC", 4) == 0) {
        parse_flac_file(src, out);
    } else if (std::memcmp(head, "OggS", 4) == 0) {
        parse_ogg_file(src, out);
    } else if (std::memcmp(head, "FORM", 4) == 0 &&
               (std::memcmp(head + 8, "AIFF", 4) == 0 || std::memcmp(head + 8, "AIFC", 4) == 0)) {
        parse_aiff_file(src, out);
    } else if (std::memcmp(head, "ID3", 3) == 0 || (head[0] == 0xFF && (head[1] & 0xE0) == 0xE0)) {
        parse_mpeg_file(src, out);
    } else if (std::memcmp(head + 4, "ftyp", 4) == 0) {
        parse_mp4_file(src, out);
    } else if (std::memcmp(head, kAsfHeaderGuid, 16) == 0) {
        parse_asf_file(src, out);
    }
}

} // namespace

bool inspect_audio_file(const std::wstring& path, int64_t root_id, Track& out)
{
    Track track;
    bool opened = false;
    try {
        track.path = path;
        track.root_id = root_id;
        track.format_ext = extension_of(path);

        Source src;
        if (!src.open(path)) {
            return false;
        }
        opened = true;
        track.file_size = src.size();
        track.mtime_unix = src.mtime_unix();

        if (src.size() > 0) {
            const std::wstring& ext = track.format_ext;
            if (ext == L"mp3" || ext == L"mp2") {
                parse_mpeg_file(src, track);
            } else if (ext == L"wav") {
                parse_wav_file(src, track);
            } else if (ext == L"flac") {
                parse_flac_file(src, track);
            } else if (ext == L"ogg" || ext == L"oga" || ext == L"opus") {
                parse_ogg_file(src, track);
            } else if (ext == L"m4a" || ext == L"mp4" || ext == L"m4b") {
                parse_mp4_file(src, track);
            } else if (ext == L"aif" || ext == L"aiff") {
                parse_aiff_file(src, track);
            } else if (ext == L"wma") {
                parse_asf_file(src, track);
            } else if (ext == L"aac") {
                parse_adts_file(src, track);
            } else {
                sniff_and_parse(src, track);
            }
        }
        if (track.title.empty()) {
            track.title = file_stem(path);
        }
        out = std::move(track);
        return true;
    } catch (...) {
        if (!opened) {
            return false;
        }
        Track minimal;
        minimal.path = path;
        minimal.root_id = root_id;
        minimal.format_ext = extension_of(path);
        minimal.title = file_stem(path);
        out = std::move(minimal);
        return true;
    }
}
