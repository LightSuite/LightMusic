#include "artwork.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "media_bytes.h"
#include "scan.h"

namespace {

constexpr uint64_t kMaxScanBytes = 64ull * 1024ull * 1024ull;
constexpr size_t kMaxImageBytes = 12u * 1024u * 1024u;
// Picture block = MIME + description + image; small slack on top of the image.
constexpr size_t kMaxPictureBlock = kMaxImageBytes + 1024u * 1024u;
// Ogg comment packet holds the base64 text (4/3 of the decoded block) plus
// vendor string and text comments.
constexpr size_t kMaxOggPacket = 24u * 1024u * 1024u;

using Source = media::FileSource;
using media::Atom;
using media::atom_type_is;
using media::for_each_child;
using media::id3v2_skip_extended_header;
using media::id3v2_total_bytes;
using media::rd32be;
using media::rd32le;
using media::read_atom;
using media::sniff_image_mime;
using media::syncsafe32;
using media::syncsafe_ok;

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
    std::wstring sniffed = sniff_image_mime(data, n);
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

    if (!id3v2_skip_extended_header(p, body, version, flags, pos)) {
        return;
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
    if (!src.read_exact(0, h, 10)) {
        return 0;
    }
    uint64_t total = 0;
    if (!id3v2_total_bytes(h, 2, 4, total)) {
        return 0;
    }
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
        media::FileSourceOptions source_options;
        source_options.limit_reads = true;
        source_options.max_scan_bytes = kMaxScanBytes;
        Source src(source_options);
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


