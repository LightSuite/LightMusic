#include "artwork.h"

#include <algorithm>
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

#include "scan.h"

namespace {

constexpr uint64_t kFullReadCap = 4ull * 1024ull * 1024ull;
constexpr uint64_t kMaxScanBytes = 64ull * 1024ull * 1024ull;
constexpr size_t kMaxImageBytes = 12u * 1024u * 1024u;
// Picture block = MIME + description + image; small slack on top of the image.
constexpr size_t kMaxPictureBlock = kMaxImageBytes + 1024u * 1024u;
// Ogg comment packet holds the base64 text (4/3 of the decoded block) plus
// vendor string and text comments.
constexpr size_t kMaxOggPacket = 24u * 1024u * 1024u;

// ---------------------------------------------------------------------------
// Little/big endian readers
// ---------------------------------------------------------------------------

uint32_t rd32le(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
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
// Bounded file source: small files are cached, big files use offset reads.
// Every byte handed out is charged against kMaxScanBytes so a hostile or
// corrupt file cannot make one extraction read the whole disk.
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
        if (size_ > 0 && size_ <= kFullReadCap) {
            full_.resize(static_cast<size_t>(size_));
            if (read_raw(0, full_.data(), full_.size())) {
                cached_ = true;
                budget_used_ += size_;
            } else {
                full_.clear();
            }
        }
        return true;
    }

    uint64_t size() const { return size_; }

    size_t read(uint64_t offset, void* buffer, size_t n) const
    {
        if (n == 0 || offset >= size_) {
            return 0;
        }
        if (n > size_ - offset) {
            n = static_cast<size_t>(size_ - offset);
        }
        if (budget_used_ + n > kMaxScanBytes) {
            return 0;
        }
        if (cached_) {
            std::memcpy(buffer, full_.data() + static_cast<size_t>(offset), n);
            budget_used_ += n;
            return n;
        }
        if (!read_raw(offset, buffer, n)) {
            return 0;
        }
        budget_used_ += n;
        return n;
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
    bool cached_ = false;
    std::vector<uint8_t> full_;
    mutable uint64_t budget_used_ = 0;
};

// ---------------------------------------------------------------------------
// Picture selection helpers
// ---------------------------------------------------------------------------

std::wstring ascii_lower(const std::string& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (char ch : s) {
        unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<unsigned char>(c - 'A' + 'a');
        }
        out.push_back(static_cast<wchar_t>(c));
    }
    return out;
}

std::wstring sniff_mime(const uint8_t* d, size_t n)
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

std::wstring normalize_mime(const uint8_t* data, size_t n, const std::string& raw)
{
    std::string trimmed;
    for (char ch : raw) {
        if (ch != ' ' && ch != '\t' && ch != '\0') {
            trimmed.push_back(ch);
        }
    }
    std::wstring mime = ascii_lower(trimmed);
    if (mime == L"jpg" || mime == L"jpeg" || mime == L"image/jpg") {
        mime = L"image/jpeg";
    } else if (mime == L"png") {
        mime = L"image/png";
    } else if (mime == L"gif") {
        mime = L"image/gif";
    } else if (mime == L"bmp") {
        mime = L"image/bmp";
    }
    if (mime.rfind(L"image/", 0) == 0 && mime.size() > 6) {
        return mime;
    }
    std::wstring sniffed = sniff_mime(data, n);
    if (!sniffed.empty()) {
        return sniffed;
    }
    if (!mime.empty() && mime != L"-->") {
        return mime;
    }
    return std::wstring();
}

// Keeps the first valid picture; a front cover (type 3) replaces it and wins.
void offer_picture(ArtworkBlob& best, bool& have, bool& front, bool is_front,
                   const std::string& raw_mime, const uint8_t* data, size_t len)
{
    if (data == nullptr || len == 0 || len > kMaxImageBytes) {
        return;
    }
    if (have && front) {
        return;
    }
    if (have && !is_front) {
        return;
    }
    best.data.assign(data, data + len);
    best.mime = normalize_mime(data, len, raw_mime);
    have = true;
    if (is_front) {
        front = true;
    }
}

// ---------------------------------------------------------------------------
// ID3v2 APIC / PIC
// ---------------------------------------------------------------------------

void parse_apic_frame(const uint8_t* d, size_t n, bool v22, ArtworkBlob& best, bool& have,
                      bool& front)
{
    if (n < 3) {
        return;
    }
    const uint8_t encoding = d[0];
    size_t pos = 1;
    std::string mime;
    if (v22) {
        if (n - pos < 3) {
            return;
        }
        const std::string fmt(reinterpret_cast<const char*>(d + pos), 3);
        pos += 3;
        mime = fmt;
    } else {
        const size_t start = pos;
        while (pos < n && d[pos] != 0) {
            ++pos;
        }
        if (pos >= n) {
            return;
        }
        mime.assign(reinterpret_cast<const char*>(d + start), pos - start);
        ++pos;
    }
    if (pos >= n) {
        return;
    }
    const uint8_t pic_type = d[pos++];

    // Description: terminated by one NUL for Latin-1/UTF-8, two NULs aligned
    // to 16-bit units for UTF-16 (encoding 1 with BOM, encoding 2 without).
    if (encoding == 1 || encoding == 2) {
        bool found = false;
        while (pos + 1 < n) {
            if (d[pos] == 0 && d[pos + 1] == 0) {
                pos += 2;
                found = true;
                break;
            }
            pos += 2;
        }
        if (!found) {
            return;
        }
    } else {
        while (pos < n && d[pos] != 0) {
            ++pos;
        }
        if (pos >= n) {
            return;
        }
        ++pos;
    }
    if (pos >= n) {
        return;
    }
    offer_picture(best, have, front, pic_type == 3, mime, d + pos, n - pos);
}

// Parses one full ID3v2.2/2.3/2.4 tag (or the tag buffer of an ID3 chunk).
void parse_id3v2_artwork(const uint8_t* d, size_t len, ArtworkBlob& best, bool& have,
                         bool& front)
{
    if (len < 10 || std::memcmp(d, "ID3", 3) != 0) {
        return;
    }
    const uint8_t version = d[3];
    const uint8_t flags = d[5];
    if (version < 2 || version > 4) {
        return;
    }
    if (!syncsafe_ok(d + 6, 4)) {
        return;
    }
    const uint32_t tag_size = syncsafe32(d + 6);
    const size_t body = static_cast<size_t>(std::min<uint64_t>(tag_size, len - 10));
    const uint8_t* p = d + 10;
    size_t pos = 0;

    if ((flags & 0x40) != 0) {
        if (version == 2) {
            return; // v2.2 compression is not supported
        }
        if (version == 3) {
            if (pos + 4 > body) {
                return;
            }
            const uint32_t ext_size = rd32be(p + pos);
            pos += 4;
            if (ext_size > body - pos) {
                return;
            }
            pos += ext_size;
        } else {
            if (pos + 4 > body) {
                return;
            }
            const uint32_t ext_size = syncsafe32(p + pos);
            if (ext_size < 4 || ext_size > body - pos) {
                return;
            }
            pos += ext_size;
        }
    }

    const bool v22 = version == 2;
    const size_t frame_header = v22 ? 6 : 10;
    for (int guard = 0; guard < 100000 && pos + frame_header <= body; ++guard) {
        const uint8_t* frame = p + pos;
        if (frame[0] == 0) {
            return; // padding
        }
        const size_t id_len = v22 ? 3 : 4;
        bool id_ok = true;
        for (size_t i = 0; i < id_len; ++i) {
            const uint8_t c = frame[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
                id_ok = false;
                break;
            }
        }
        if (!id_ok) {
            return;
        }
        const size_t avail = body - pos - frame_header;
        uint32_t frame_size = 0;
        if (v22) {
            frame_size = (static_cast<uint32_t>(frame[3]) << 16) |
                         (static_cast<uint32_t>(frame[4]) << 8) | frame[5];
        } else {
            const uint32_t raw_size = rd32be(frame + 4);
            frame_size = raw_size;
            if (version == 4) {
                if (syncsafe_ok(frame + 4, 4)) {
                    frame_size = syncsafe32(frame + 4);
                }
                if (frame_size == 0 || frame_size > avail) {
                    // Some writers store plain 32-bit sizes in v2.4 frames.
                    if (raw_size > 0 && raw_size <= avail) {
                        frame_size = raw_size;
                    } else {
                        return;
                    }
                }
            }
        }
        if (frame_size == 0 || frame_size > avail) {
            return;
        }
        const uint8_t* data = frame + frame_header;
        if (v22 ? (frame[0] == 'P' && frame[1] == 'I' && frame[2] == 'C')
                : (frame[0] == 'A' && frame[1] == 'P' && frame[2] == 'I' && frame[3] == 'C')) {
            parse_apic_frame(data, frame_size, v22, best, have, front);
            if (have && front) {
                return;
            }
        }
        pos += frame_header + frame_size;
    }
}

// Parses a leading ID3v2 tag and returns its total byte length (0 when none or
// unreadable) so a following FLAC/Ogg stream can still be located.
uint64_t parse_leading_id3(const Source& src, ArtworkBlob& best, bool& have, bool& front)
{
    uint8_t h[10];
    if (!src.read_exact(0, h, 10) || std::memcmp(h, "ID3", 3) != 0) {
        return 0;
    }
    const uint8_t version = h[3];
    if (version < 2 || version > 4 || !syncsafe_ok(h + 6, 4)) {
        return 0;
    }
    const uint32_t tag_size = syncsafe32(h + 6);
    const uint64_t total = 10ull + tag_size + ((version == 4 && (h[5] & 0x10)) ? 10ull : 0ull);
    const uint64_t read_len =
        std::min<uint64_t>(std::min<uint64_t>(total, src.size()), kMaxPictureBlock);
    if (read_len > 10) {
        std::vector<uint8_t> tag = src.read_vec(0, static_cast<size_t>(read_len));
        parse_id3v2_artwork(tag.data(), tag.size(), best, have, front);
    }
    return total;
}

// ---------------------------------------------------------------------------
// FLAC PICTURE block (also used for Ogg METADATA_BLOCK_PICTURE)
// ---------------------------------------------------------------------------

void parse_flac_picture(const uint8_t* d, size_t n, ArtworkBlob& best, bool& have, bool& front)
{
    if (n < 32) {
        return;
    }
    size_t pos = 0;
    const uint32_t pic_type = rd32be(d + pos);
    pos += 4;
    if (n - pos < 4) {
        return;
    }
    const uint32_t mime_len = rd32be(d + pos);
    pos += 4;
    if (mime_len > n - pos) {
        return;
    }
    const std::string mime(reinterpret_cast<const char*>(d + pos), mime_len);
    pos += mime_len;
    if (n - pos < 4) {
        return;
    }
    const uint32_t desc_len = rd32be(d + pos);
    pos += 4;
    if (desc_len > n - pos) {
        return;
    }
    pos += desc_len;
    if (n - pos < 20) {
        return;
    }
    pos += 16; // width, height, color depth, indexed colors
    const uint32_t data_len = rd32be(d + pos);
    pos += 4;
    if (data_len == 0 || data_len > n - pos) {
        return;
    }
    if (mime == "-->" || mime == "--> ") {
        return; // linked picture URL, not embedded bytes
    }
    offer_picture(best, have, front, pic_type == 3, mime, d + pos, data_len);
}

void parse_flac_file(const Source& src, uint64_t start, ArtworkBlob& best, bool& have,
                     bool& front)
{
    uint8_t magic[4];
    if (!src.read_exact(start, magic, 4) || std::memcmp(magic, "fLaC", 4) != 0) {
        return;
    }
    const uint64_t file_size = src.size();
    uint64_t off = start + 4;
    for (int guard = 0; guard < 4096 && off + 4 <= file_size; ++guard) {
        uint8_t h[4];
        if (!src.read_exact(off, h, 4)) {
            return;
        }
        const bool last = (h[0] & 0x80) != 0;
        const uint8_t type = h[0] & 0x7F;
        const uint32_t block_len =
            (static_cast<uint32_t>(h[1]) << 16) | (static_cast<uint32_t>(h[2]) << 8) | h[3];
        const uint64_t data_off = off + 4;
        if (data_off + block_len > file_size) {
            return;
        }
        if (type == 6 && block_len <= kMaxPictureBlock) {
            std::vector<uint8_t> block = src.read_vec(data_off, block_len);
            if (block.size() == block_len) {
                parse_flac_picture(block.data(), block.size(), best, have, front);
                if (have && front) {
                    return;
                }
            }
        }
        off = data_off + block_len;
        if (last) {
            return;
        }
    }
}

// ---------------------------------------------------------------------------
// Ogg Vorbis / Opus
// ---------------------------------------------------------------------------

int b64_value(uint8_t c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

bool base64_decode(const uint8_t* in, size_t n, std::vector<uint8_t>& out, size_t max_out)
{
    out.clear();
    out.reserve(std::min(n, max_out));
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; ++i) {
        const uint8_t c = in[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        }
        if (c == '=') {
            break;
        }
        const int v = b64_value(c);
        if (v < 0) {
            return false;
        }
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (out.size() >= max_out) {
                return false;
            }
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return !out.empty();
}

void parse_vorbis_comment_picture(const uint8_t* d, size_t n, size_t pos, ArtworkBlob& best,
                                  bool& have, bool& front)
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
    if (count > (n - pos) / 4 + 1) {
        return;
    }
    static const char kKey[] = "metadata_block_picture";
    std::vector<uint8_t> decoded;
    for (uint32_t i = 0; i < count; ++i) {
        if (have && front) {
            return;
        }
        if (n - pos < 4) {
            return;
        }
        const uint32_t len = rd32le(d + pos);
        pos += 4;
        if (len > n - pos) {
            return;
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
        if (eq != sizeof(kKey) - 1) {
            continue;
        }
        bool key_ok = true;
        for (size_t k = 0; k < eq; ++k) {
            unsigned char c = entry[k];
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<unsigned char>(c - 'A' + 'a');
            }
            if (c != static_cast<unsigned char>(kKey[k])) {
                key_ok = false;
                break;
            }
        }
        if (!key_ok) {
            continue;
        }
        if (base64_decode(entry + eq + 1, len - eq - 1, decoded, kMaxPictureBlock)) {
            parse_flac_picture(decoded.data(), decoded.size(), best, have, front);
        }
    }
}

void parse_ogg_file(const Source& src, uint64_t start, ArtworkBlob& best, bool& have,
                    bool& front)
{
    const uint64_t file_size = src.size();
    uint64_t off = start;
    std::vector<uint8_t> packet;
    int packet_index = 0;
    int codec = 0; // 1 = Vorbis, 2 = Opus
    for (int guard = 0; guard < 4096 && off + 27 <= file_size; ++guard) {
        uint8_t hdr[27];
        if (!src.read_exact(off, hdr, 27)) {
            return;
        }
        if (std::memcmp(hdr, "OggS", 4) != 0) {
            return;
        }
        const uint8_t segments = hdr[26];
        if (off + 27 + segments > file_size) {
            return;
        }
        std::vector<uint8_t> lacing = src.read_vec(off + 27, segments);
        if (lacing.size() != segments) {
            return;
        }
        uint32_t body = 0;
        for (uint8_t s : lacing) {
            body += s;
        }
        const uint64_t data_off = off + 27 + segments;
        if (data_off + body > file_size) {
            return;
        }
        std::vector<uint8_t> page = src.read_vec(data_off, body);
        if (page.size() != body) {
            return;
        }
        size_t p = 0;
        for (uint8_t s : lacing) {
            if (p + s > page.size()) {
                return;
            }
            if (packet.size() + s > kMaxOggPacket) {
                return;
            }
            packet.insert(packet.end(), page.begin() + static_cast<std::ptrdiff_t>(p),
                          page.begin() + static_cast<std::ptrdiff_t>(p + s));
            p += s;
            if (s < 255) {
                if (packet_index == 0) {
                    if (packet.size() >= 30 && packet[0] == 1 &&
                        std::memcmp(packet.data() + 1, "vorbis", 6) == 0) {
                        codec = 1;
                    } else if (packet.size() >= 19 &&
                               std::memcmp(packet.data(), "OpusHead", 8) == 0) {
                        codec = 2;
                    } else {
                        return;
                    }
                } else if (packet_index == 1) {
                    if (codec == 1 && packet.size() >= 7 && packet[0] == 3 &&
                        std::memcmp(packet.data() + 1, "vorbis", 6) == 0) {
                        parse_vorbis_comment_picture(packet.data(), packet.size(), 7, best, have,
                                                     front);
                    } else if (codec == 2 && packet.size() >= 8 &&
                               std::memcmp(packet.data(), "OpusTags", 8) == 0) {
                        parse_vorbis_comment_picture(packet.data(), packet.size(), 8, best, have,
                                                     front);
                    }
                    return;
                }
                ++packet_index;
                packet.clear();
            }
        }
        off = data_off + body;
    }
}

// ---------------------------------------------------------------------------
// MP4 / M4A (ISO BMFF): moov/udta/meta/ilst/covr and moov/meta/ilst/covr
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
    for (int guard = 0; guard < 100000 && off + 8 <= end; ++guard) {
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

void parse_mp4_meta(const Source& src, const Atom& meta, ArtworkBlob& best, bool& have,
                    bool& front);

void parse_mp4_ilst(const Source& src, const Atom& ilst, ArtworkBlob& best, bool& have,
                    bool& front)
{
    for_each_child(src, ilst.payload(), ilst.end(), [&](const Atom& item) -> bool {
        if (!atom_type_is(item, "covr")) {
            return true;
        }
        // Pick the largest valid "data" atom inside covr.
        bool picked = false;
        uint64_t pick_off = 0;
        size_t pick_len = 0;
        uint32_t pick_type = 0;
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
            const uint64_t image_len = dlen - 8;
            if (image_len == 0 || image_len > kMaxImageBytes) {
                return true;
            }
            if (!picked || image_len > pick_len) {
                picked = true;
                pick_off = data.payload() + 8;
                pick_len = static_cast<size_t>(image_len);
                pick_type = rd32be(dh);
            }
            return true;
        });
        if (!picked) {
            return true;
        }
        std::vector<uint8_t> image = src.read_vec(pick_off, pick_len);
        if (image.size() != pick_len) {
            return true;
        }
        std::string mime;
        if (pick_type == 13) {
            mime = "image/jpeg";
        } else if (pick_type == 14) {
            mime = "image/png";
        } else if (pick_type == 27) {
            mime = "image/bmp";
        } else if (pick_type == 12) {
            mime = "image/gif";
        }
        // covr has no front-cover type; treat the chosen image as the cover.
        offer_picture(best, have, front, true, mime, image.data(), image.size());
        return false;
    });
}

void parse_mp4_meta(const Source& src, const Atom& meta, ArtworkBlob& best, bool& have,
                    bool& front)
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
            parse_mp4_ilst(src, a, best, have, front);
        }
        return !(have && front);
    });
}

void parse_mp4_file(const Source& src, ArtworkBlob& best, bool& have, bool& front)
{
    const uint64_t file_size = src.size();
    uint64_t off = 0;
    for (int guard = 0; guard < 4096 && off + 8 <= file_size; ++guard) {
        Atom a;
        if (!read_atom(src, off, file_size, a) || a.size == 0) {
            return;
        }
        if (atom_type_is(a, "moov")) {
            for_each_child(src, a.payload(), a.end(), [&](const Atom& child) -> bool {
                if (atom_type_is(child, "meta")) {
                    parse_mp4_meta(src, child, best, have, front);
                } else if (atom_type_is(child, "udta")) {
                    for_each_child(src, child.payload(), child.end(), [&](const Atom& u) -> bool {
                        if (atom_type_is(u, "meta")) {
                            parse_mp4_meta(src, u, best, have, front);
                        }
                        return !(have && front);
                    });
                }
                return !(have && front);
            });
            return;
        }
        off += a.size;
    }
}

// ---------------------------------------------------------------------------
// WAV (RIFF) / AIFF ID3 chunks
// ---------------------------------------------------------------------------

void parse_id3_chunks(const Source& src, bool big_endian, ArtworkBlob& best, bool& have,
                      bool& front)
{
    const uint64_t file_size = src.size();
    uint64_t off = 12;
    for (int guard = 0; guard < 65536 && off + 8 <= file_size; ++guard) {
        uint8_t chunk[8];
        if (!src.read_exact(off, chunk, 8)) {
            return;
        }
        const uint32_t chunk_size = big_endian ? rd32be(chunk + 4) : rd32le(chunk + 4);
        const uint64_t data_off = off + 8;
        const uint64_t avail = file_size - data_off;
        if (std::memcmp(chunk, "ID3 ", 4) == 0 || std::memcmp(chunk, "id3 ", 4) == 0) {
            const uint64_t len = std::min<uint64_t>(std::min<uint64_t>(chunk_size, avail),
                                                    kMaxPictureBlock);
            if (len >= 10) {
                std::vector<uint8_t> tag = src.read_vec(data_off, static_cast<size_t>(len));
                parse_id3v2_artwork(tag.data(), tag.size(), best, have, front);
                if (have && front) {
                    return;
                }
            }
        }
        const uint64_t next = data_off + static_cast<uint64_t>(chunk_size) + (chunk_size & 1u);
        if (next <= off) {
            return;
        }
        off = next;
    }
}

// ---------------------------------------------------------------------------
// Dispatch
// ---------------------------------------------------------------------------

void parse_container(const Source& src, const std::wstring& ext, uint64_t start,
                     ArtworkBlob& best, bool& have, bool& front)
{
    uint8_t h[12] = {};
    const size_t hlen = src.read(start, h, sizeof(h));
    if (hlen < 4) {
        return;
    }
    if (hlen >= 4 && std::memcmp(h, "fLaC", 4) == 0) {
        parse_flac_file(src, start, best, have, front);
    } else if (hlen >= 4 && std::memcmp(h, "OggS", 4) == 0) {
        parse_ogg_file(src, start, best, have, front);
    } else if (hlen >= 12 && std::memcmp(h, "RIFF", 4) == 0 &&
               std::memcmp(h + 8, "WAVE", 4) == 0) {
        parse_id3_chunks(src, false, best, have, front);
    } else if (hlen >= 12 && std::memcmp(h, "FORM", 4) == 0 &&
               (std::memcmp(h + 8, "AIFF", 4) == 0 || std::memcmp(h + 8, "AIFC", 4) == 0)) {
        parse_id3_chunks(src, true, best, have, front);
    } else if ((hlen >= 8 && std::memcmp(h + 4, "ftyp", 4) == 0) || ext == L"m4a" ||
               ext == L"mp4" || ext == L"m4b") {
        parse_mp4_file(src, best, have, front);
    }
}

} // namespace

bool extract_embedded_artwork(const std::wstring& path, ArtworkBlob& out)
{
    out = ArtworkBlob();
    try {
        if (path.empty()) {
            return false;
        }
        const std::wstring ext = extension_of(path);
        Source src;
        if (!src.open(path) || src.size() < 4) {
            return false;
        }

        ArtworkBlob best;
        bool have = false;
        bool front = false;

        uint64_t start = 0;
        uint8_t head[10];
        const size_t head_len = src.read(0, head, sizeof(head));
        if (head_len >= 10 && std::memcmp(head, "ID3", 3) == 0) {
            const uint64_t total = parse_leading_id3(src, best, have, front);
            if (have && front) {
                out = std::move(best);
                return true;
            }
            if (total > 0 && total < src.size()) {
                start = total;
            } else {
                start = src.size();
            }
        }
        if (start < src.size()) {
            parse_container(src, ext, start, best, have, front);
        }
        if (!have) {
            return false;
        }
        out = std::move(best);
        return true;
    } catch (...) {
        out = ArtworkBlob();
        return false;
    }
}

namespace {

std::wstring ascii_lower_wide(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
        out.push_back(ch);
    }
    return out;
}

// Adds the \\?\ prefix for long absolute paths so directory enumeration keeps
// working past MAX_PATH. Relative paths are returned unchanged.
std::wstring extend_search_path(const std::wstring& path)
{
    if (path.size() < 240 || path.compare(0, 4, L"\\\\?\\") == 0) {
        return path;
    }
    if (path.compare(0, 2, L"\\\\") == 0) {
        return L"\\\\?\\UNC\\" + path.substr(2);
    }
    if (path.size() >= 2 && path[1] == L':') {
        return L"\\\\?\\" + path;
    }
    return path;
}

} // namespace

bool find_sidecar_artwork(const std::wstring& track_path, std::wstring& out_image_path)
{
    out_image_path.clear();
    try {
        if (track_path.empty()) {
            return false;
        }
        static const wchar_t* const kCandidates[] = {
            L"cover.jpg",   L"cover.jpeg",  L"cover.png",     L"folder.jpg",   L"folder.jpeg",
            L"folder.png",  L"front.jpg",   L"front.jpeg",    L"front.png",    L"album.jpg",
            L"album.png",   L"albumart.jpg", L"albumart.png", L"thumb.jpg",
        };
        constexpr size_t kCandidateCount = sizeof(kCandidates) / sizeof(kCandidates[0]);

        // Parent folder of the track (handles both separators and drive roots).
        const size_t sep = track_path.find_last_of(L"\\/");
        std::wstring dir;
        if (sep == std::wstring::npos) {
            dir.clear();
        } else if (sep == 0) {
            dir = track_path.substr(0, 1);
        } else {
            dir = track_path.substr(0, sep);
        }

        std::wstring search = dir.empty() ? std::wstring(L".") : dir;
        if (search.back() != L'\\' && search.back() != L'/') {
            search.push_back(L'\\');
        }
        search.push_back(L'*');
        search = extend_search_path(search);

        WIN32_FIND_DATAW data{};
        HANDLE find = FindFirstFileW(search.c_str(), &data);
        if (find == INVALID_HANDLE_VALUE) {
            return false;
        }
        size_t best = kCandidateCount;
        std::wstring best_name;
        do {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
                (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0 ||
                (data.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) != 0) {
                continue;
            }
            if (data.nFileSizeHigh == 0 && data.nFileSizeLow == 0) {
                continue;
            }
            const std::wstring name(data.cFileName);
            if (name == L"." || name == L"..") {
                continue;
            }
            const std::wstring lower = ascii_lower_wide(name);
            for (size_t i = 0; i < best && i < kCandidateCount; ++i) {
                if (lower == kCandidates[i]) {
                    best = i;
                    best_name = name;
                    break;
                }
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);

        if (best >= kCandidateCount || best_name.empty()) {
            return false;
        }
        if (dir.empty()) {
            out_image_path = best_name;
        } else if (dir.back() == L'\\' || dir.back() == L'/') {
            out_image_path = dir + best_name;
        } else {
            out_image_path = dir + L"\\" + best_name;
        }
        return true;
    } catch (...) {
        out_image_path.clear();
        return false;
    }
}

bool artwork_mime_from_extension(const std::wstring& path, std::wstring& mime)
{
    mime.clear();
    try {
        const size_t sep = path.find_last_of(L"\\/");
        const size_t start = sep == std::wstring::npos ? 0 : sep + 1;
        const size_t dot = path.find_last_of(L'.');
        if (dot == std::wstring::npos || dot < start) {
            return false;
        }
        const std::wstring ext = ascii_lower_wide(path.substr(dot + 1));
        if (ext == L"jpg" || ext == L"jpeg") {
            mime = L"image/jpeg";
            return true;
        }
        if (ext == L"png") {
            mime = L"image/png";
            return true;
        }
        return false;
    } catch (...) {
        mime.clear();
        return false;
    }
}
