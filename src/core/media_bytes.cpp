#include "media_bytes.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "format.h"
#include "utf8.h"

namespace media {

namespace {

constexpr uint64_t kFullReadCap = 4ull * 1024ull * 1024ull;

} // namespace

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

// ---------------------------------------------------------------------------
// ID3 syncsafe integers and header helpers
// ---------------------------------------------------------------------------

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

bool id3v2_total_bytes(const uint8_t* header, uint8_t min_version, uint8_t max_version,
                       uint64_t& total)
{
    if (std::memcmp(header, "ID3", 3) != 0) {
        return false;
    }
    const uint8_t version = header[3];
    const uint8_t flags = header[5];
    if (version < min_version || version > max_version) {
        return false;
    }
    if (!syncsafe_ok(header + 6, 4)) {
        return false;
    }
    const uint32_t tag_size = syncsafe32(header + 6);
    total = 10ull + tag_size + ((version == 4 && (flags & 0x10)) ? 10ull : 0ull);
    return true;
}

bool id3v2_skip_extended_header(const uint8_t* body_data, size_t body_size, uint8_t version,
                                uint8_t flags, size_t& pos)
{
    if ((flags & 0x40) == 0) {
        return true;
    }
    if (version == 2) {
        return false; // v2.2 compression is not supported
    }
    if (version == 3) {
        if (pos + 4 > body_size) {
            return false;
        }
        const uint32_t ext_size = rd32be(body_data + pos);
        pos += 4;
        if (ext_size > body_size - pos) {
            return false;
        }
        pos += ext_size;
    } else {
        if (pos + 4 > body_size) {
            return false;
        }
        const uint32_t ext_size = syncsafe32(body_data + pos);
        if (ext_size < 4 || ext_size > body_size - pos) {
            return false;
        }
        pos += ext_size;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Generic tag text decoding helpers
// ---------------------------------------------------------------------------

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
    return sanitize_text(utf8_to_wide(p, n, true));
}

// ---------------------------------------------------------------------------
// Image MIME sniffing from magic bytes
// ---------------------------------------------------------------------------

std::wstring sniff_image_mime(const uint8_t* d, size_t n)
{
    if (n >= 8 && d[0] == 0x89 && d[1] == 0x50 && d[2] == 0x4E && d[3] == 0x47 &&
        d[4] == 0x0D && d[5] == 0x0A && d[6] == 0x1A && d[7] == 0x0A) {
        return L"image/png";
    }
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        return L"image/jpeg";
    }
    if (n >= 6 && (std::memcmp(d, "GIF87a", 6) == 0 || std::memcmp(d, "GIF89a", 6) == 0)) {
        return L"image/gif";
    }
    if (n >= 2 && d[0] == 'B' && d[1] == 'M') {
        return L"image/bmp";
    }
    if (n >= 12 && std::memcmp(d, "RIFF", 4) == 0 && std::memcmp(d + 8, "WEBP", 4) == 0) {
        return L"image/webp";
    }
    return std::wstring();
}

// ---------------------------------------------------------------------------
// Bounded file source: small files are cached, big files use offset reads
// ---------------------------------------------------------------------------

FileSource::FileSource(FileSourceOptions options) : options_(options) {}

FileSource::~FileSource()
{
    if (handle_ != nullptr) {
        CloseHandle(reinterpret_cast<HANDLE>(handle_));
    }
}

bool FileSource::open(const std::wstring& path)
{
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    handle_ = handle;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(handle, &size) || size.QuadPart < 0) {
        CloseHandle(handle);
        handle_ = nullptr;
        return false;
    }
    size_ = static_cast<uint64_t>(size.QuadPart);
    if (options_.track_mtime) {
        FILETIME created, accessed, written;
        if (GetFileTime(handle, &created, &accessed, &written)) {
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
    }
    if (size_ > 0 && size_ <= kFullReadCap) {
        full_.resize(static_cast<size_t>(size_));
        if (read_raw(0, full_.data(), full_.size())) {
            cached_ = true;
            if (options_.limit_reads) {
                budget_used_ += size_;
            }
        } else {
            full_.clear();
        }
    }
    return true;
}

size_t FileSource::read(uint64_t offset, void* buffer, size_t n) const
{
    if (n == 0 || offset >= size_) {
        return 0;
    }
    if (n > size_ - offset) {
        n = static_cast<size_t>(size_ - offset);
    }
    if (options_.limit_reads && budget_used_ + n > options_.max_scan_bytes) {
        return 0;
    }
    if (cached_) {
        std::memcpy(buffer, full_.data() + static_cast<size_t>(offset), n);
        if (options_.limit_reads) {
            budget_used_ += n;
        }
        return n;
    }
    if (!read_raw(offset, buffer, n)) {
        return 0;
    }
    if (options_.limit_reads) {
        budget_used_ += n;
    }
    return n;
}

bool FileSource::read_exact(uint64_t offset, void* buffer, size_t n) const
{
    return read(offset, buffer, n) == n;
}

std::vector<uint8_t> FileSource::read_vec(uint64_t offset, size_t n) const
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

bool FileSource::read_raw(uint64_t offset, void* buffer, size_t n) const
{
    if (n == 0) {
        return true;
    }
    LARGE_INTEGER pos;
    pos.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(reinterpret_cast<HANDLE>(handle_), pos, nullptr, FILE_BEGIN)) {
        return false;
    }
    uint8_t* out = static_cast<uint8_t*>(buffer);
    size_t total = 0;
    while (total < n) {
        const DWORD chunk = static_cast<DWORD>(std::min<size_t>(n - total, 1u << 24));
        DWORD got = 0;
        if (!ReadFile(reinterpret_cast<HANDLE>(handle_), out + total, chunk, &got, nullptr) ||
            got == 0) {
            return false;
        }
        total += got;
    }
    return true;
}

// ---------------------------------------------------------------------------
// ISO BMFF atom walker
// ---------------------------------------------------------------------------

bool atom_type_is(const Atom& a, const char* type)
{
    return std::memcmp(a.type, type, 4) == 0;
}

bool read_atom(const FileSource& src, uint64_t off, uint64_t limit, Atom& a)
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

} // namespace media
