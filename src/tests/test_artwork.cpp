#include "test_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include "core/artwork.h"
#include "core/track.h"
#include "platform/artwork_cache.h"

namespace {

namespace fs = std::filesystem;

// 8x8 opaque PNG (red-ish fill with a blue square).
const char* const kPng8Base64 =
    "iVBORw0KGgoAAAANSUhEUgAAAAgAAAAICAYAAADED76LAAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAAhSURBVChTYzihofEfH2ZAF0DHcAUMDP9R8EAowIUJKgAA/l2EMX2YwoUAAAAASUVORK5CYII=";
// 6x4 PNG with semi-transparent green fill (alpha 128).
const char* const kPngAlphaBase64 =
    "iVBORw0KGgoAAAANSUhEUgAAAAYAAAAECAYAAACtBE5DAAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAAUSURBVBhXY+A8LtuADTOgC5AvAQCm6iI5mxOkOAAAAABJRU5ErkJggg==";
// 4x8 opaque PNG: top half red, bottom half blue (orientation check).
const char* const kPngTopBottomBase64 =
    "iVBORw0KGgoAAAANSUhEUgAAAAQAAAAICAYAAADeM14FAAAAAXNSR0IArs4c6QAAAARnQU1BAACxjwv8YQUAAAAJcEhZcwAADsMAAA7DAcdvqGQAAAAWSURBVBhXY/jPwPAfGTOQIYDGJ0cAANCYP8FmnJupAAAAAElFTkSuQmCC";
// 4x6 opaque JPEG (green fill).
const char* const kJpgBase64 =
    "/9j/4AAQSkZJRgABAQEAYABgAAD/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQEBQoHBwYIDAoMDAsKCwsNDhIQDQ4RDgsLEBYQERMUFRUVDA8XGBYUGBIUFRT/2wBDAQMEBAUEBQkFBQkUDQsNFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBT/wAARCAAEAAYDASIAAhEBAxEB/8QAHwAAAQUBAQEBAQEAAAAAAAAAAAECAwQFBgcICQoL/8QAtRAAAgEDAwIEAwUFBAQAAAF9AQIDAAQRBRIhMUEGE1FhByJxFDKBkaEII0KxwRVS0fAkM2JyggkKFhcYGRolJicoKSo0NTY3ODk6Q0RFRkdISUpTVFVWV1hZWmNkZWZnaGlqc3R1dnd4eXqDhIWGh4iJipKTlJWWl5iZmqKjpKWmp6ipqrKztLW2t7i5usLDxMXGx8jJytLT1NXW19jZ2uHi4+Tl5ufo6erx8vP09fb3+Pn6/8QAHwEAAwEBAQEBAQEBAQAAAAAAAAECAwQFBgcICQoL/8QAtREAAgECBAQDBAcFBAQAAQJ3AAECAxEEBSExBhJBUQdhcRMiMoEIFEKRobHBCSMzUvAVYnLRChYkNOEl8RcYGRomJygpKjU2Nzg5OkNERUZHSElKU1RVVldYWVpjZGVmZ2hpanN0dXZ3eHl6goOEhYaHiImKkpOUlZaXmJmaoqOkpaanqKmqsrO0tba3uLm6wsPExcbHyMnK0tPU1dbX2Nna4uPk5ebn6Onq8vP09fb3+Pn6/9oADAMBAAIRAxEAPwCpRRRX85H8Tn//2Q==";

using Frame = std::pair<std::string, std::vector<uint8_t>>;

void put_str(std::vector<uint8_t>& v, const char* s)
{
    while (*s != '\0') {
        v.push_back(static_cast<uint8_t>(*s++));
    }
}

void append(std::vector<uint8_t>& dst, const std::vector<uint8_t>& src)
{
    dst.insert(dst.end(), src.begin(), src.end());
}

void put_le16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(static_cast<uint8_t>(x & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
}

void put_le32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int i = 0; i < 4; ++i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

void put_be32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int i = 3; i >= 0; --i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

void put_be64(std::vector<uint8_t>& v, uint64_t x)
{
    for (int i = 7; i >= 0; --i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

std::vector<uint8_t> syncsafe_bytes(uint32_t v)
{
    return { static_cast<uint8_t>((v >> 21) & 0x7F), static_cast<uint8_t>((v >> 14) & 0x7F),
             static_cast<uint8_t>((v >> 7) & 0x7F), static_cast<uint8_t>(v & 0x7F) };
}

std::vector<uint8_t> b64_decode(const std::string& s)
{
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for (char ch : s) {
        const uint8_t c = static_cast<uint8_t>(ch);
        int v = -1;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
        }
    }
    return out;
}

std::string b64_encode(const std::vector<uint8_t>& d)
{
    static const char kTbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((d.size() + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < d.size()) {
        const uint32_t v = (static_cast<uint32_t>(d[i]) << 16) |
                           (static_cast<uint32_t>(d[i + 1]) << 8) | d[i + 2];
        out.push_back(kTbl[(v >> 18) & 63]);
        out.push_back(kTbl[(v >> 12) & 63]);
        out.push_back(kTbl[(v >> 6) & 63]);
        out.push_back(kTbl[v & 63]);
        i += 3;
    }
    if (i + 1 == d.size()) {
        const uint32_t v = static_cast<uint32_t>(d[i]) << 16;
        out.push_back(kTbl[(v >> 18) & 63]);
        out.push_back(kTbl[(v >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == d.size()) {
        const uint32_t v = (static_cast<uint32_t>(d[i]) << 16) |
                           (static_cast<uint32_t>(d[i + 1]) << 8);
        out.push_back(kTbl[(v >> 18) & 63]);
        out.push_back(kTbl[(v >> 12) & 63]);
        out.push_back(kTbl[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

// ---------------------------------------------------------------------------
// Synthetic container builders
// ---------------------------------------------------------------------------

std::vector<uint8_t> latin1_desc(const char* text)
{
    std::vector<uint8_t> v;
    put_str(v, text);
    v.push_back(0);
    return v;
}

std::vector<uint8_t> utf16le_desc(const wchar_t* text)
{
    std::vector<uint8_t> v = { 0xFF, 0xFE };
    for (const wchar_t* p = text; *p != L'\0'; ++p) {
        put_le16(v, static_cast<uint16_t>(*p));
    }
    put_le16(v, 0);
    return v;
}

std::vector<uint8_t> utf16be_desc(const wchar_t* text)
{
    std::vector<uint8_t> v = { 0xFE, 0xFF };
    for (const wchar_t* p = text; *p != L'\0'; ++p) {
        v.push_back(static_cast<uint8_t>((static_cast<uint16_t>(*p) >> 8) & 0xFF));
        v.push_back(static_cast<uint8_t>(*p & 0xFF));
    }
    v.push_back(0);
    v.push_back(0);
    return v;
}

std::vector<uint8_t> apic_payload(const std::string& mime, uint8_t pic_type, uint8_t encoding,
                                  const std::vector<uint8_t>& desc, const std::vector<uint8_t>& image)
{
    std::vector<uint8_t> v;
    v.push_back(encoding);
    append(v, std::vector<uint8_t>(mime.begin(), mime.end()));
    v.push_back(0);
    v.push_back(pic_type);
    append(v, desc);
    append(v, image);
    return v;
}

std::vector<uint8_t> pic22_payload(const std::string& format, uint8_t pic_type, uint8_t encoding,
                                   const std::vector<uint8_t>& desc, const std::vector<uint8_t>& image)
{
    std::vector<uint8_t> v;
    v.push_back(encoding);
    append(v, std::vector<uint8_t>(format.begin(), format.end()));
    v.push_back(pic_type);
    append(v, desc);
    append(v, image);
    return v;
}

std::vector<uint8_t> make_id3v2(uint8_t version, const std::vector<Frame>& frames, bool ext_header,
                                size_t padding)
{
    std::vector<uint8_t> body;
    if (ext_header) {
        if (version == 3) {
            put_be32(body, 6);
            for (int i = 0; i < 6; ++i) body.push_back(0);
        } else if (version == 4) {
            append(body, syncsafe_bytes(6));
            body.push_back(1);
            body.push_back(0);
        }
    }
    for (const Frame& f : frames) {
        append(body, std::vector<uint8_t>(f.first.begin(), f.first.end()));
        if (version == 2) {
            const uint32_t sz = static_cast<uint32_t>(f.second.size());
            body.push_back(static_cast<uint8_t>((sz >> 16) & 0xFF));
            body.push_back(static_cast<uint8_t>((sz >> 8) & 0xFF));
            body.push_back(static_cast<uint8_t>(sz & 0xFF));
        } else {
            if (version == 4) {
                append(body, syncsafe_bytes(static_cast<uint32_t>(f.second.size())));
            } else {
                put_be32(body, static_cast<uint32_t>(f.second.size()));
            }
            body.push_back(0);
            body.push_back(0);
        }
        append(body, f.second);
    }
    for (size_t i = 0; i < padding; ++i) body.push_back(0);

    std::vector<uint8_t> tag;
    put_str(tag, "ID3");
    tag.push_back(version);
    tag.push_back(0);
    tag.push_back(ext_header ? 0x40 : 0);
    append(tag, syncsafe_bytes(static_cast<uint32_t>(body.size())));
    append(tag, body);
    return tag;
}

std::vector<uint8_t> flac_picture_block(uint32_t pic_type, const std::string& mime,
                                        const std::string& desc, const std::vector<uint8_t>& image,
                                        uint32_t data_len_override = 0)
{
    std::vector<uint8_t> v;
    put_be32(v, pic_type);
    put_be32(v, static_cast<uint32_t>(mime.size()));
    append(v, std::vector<uint8_t>(mime.begin(), mime.end()));
    put_be32(v, static_cast<uint32_t>(desc.size()));
    append(v, std::vector<uint8_t>(desc.begin(), desc.end()));
    put_be32(v, 0); // width
    put_be32(v, 0); // height
    put_be32(v, 0); // depth
    put_be32(v, 0); // indexed colors
    put_be32(v, data_len_override != 0 ? data_len_override : static_cast<uint32_t>(image.size()));
    append(v, image);
    return v;
}

std::vector<uint8_t> flac_meta_block(uint8_t type, bool last, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    v.push_back(static_cast<uint8_t>((last ? 0x80 : 0x00) | (type & 0x7F)));
    v.push_back(static_cast<uint8_t>((payload.size() >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((payload.size() >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(payload.size() & 0xFF));
    append(v, payload);
    return v;
}

std::vector<uint8_t> ogg_page(const std::vector<uint8_t>& packet, uint8_t header_type)
{
    std::vector<uint8_t> lacing;
    size_t rem = packet.size();
    while (rem >= 255) {
        lacing.push_back(255);
        rem -= 255;
    }
    lacing.push_back(static_cast<uint8_t>(rem)); // also the terminating 0 for exact multiples
    std::vector<uint8_t> page;
    put_str(page, "OggS");
    page.push_back(0); // version
    page.push_back(header_type);
    for (int i = 0; i < 20; ++i) page.push_back(0); // granule, serial, seq, crc
    page.push_back(static_cast<uint8_t>(lacing.size()));
    append(page, lacing);
    append(page, packet);
    return page;
}

std::vector<uint8_t> vorbis_comment(const std::vector<std::string>& entries)
{
    std::vector<uint8_t> v;
    put_le32(v, 4);
    put_str(v, "test");
    put_le32(v, static_cast<uint32_t>(entries.size()));
    for (const std::string& e : entries) {
        put_le32(v, static_cast<uint32_t>(e.size()));
        append(v, std::vector<uint8_t>(e.begin(), e.end()));
    }
    return v;
}

std::vector<uint8_t> mp4_atom(const char* type, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    put_be32(v, static_cast<uint32_t>(8 + payload.size()));
    v.insert(v.end(), type, type + 4);
    append(v, payload);
    return v;
}

std::vector<uint8_t> mp4_atom64(const char* type, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    put_be32(v, 1);
    v.insert(v.end(), type, type + 4);
    put_be64(v, 16 + payload.size());
    append(v, payload);
    return v;
}

std::vector<uint8_t> mp4_data_atom(uint32_t type_indicator, const std::vector<uint8_t>& image)
{
    std::vector<uint8_t> p;
    put_be32(p, type_indicator);
    put_be32(p, 0); // locale
    append(p, image);
    return mp4_atom("data", p);
}

std::vector<uint8_t> make_m4a(const std::vector<uint8_t>& covr_children, bool direct_meta,
                              bool use_64bit_moov)
{
    std::vector<uint8_t> meta_payload = { 0, 0, 0, 0 };
    append(meta_payload, mp4_atom("ilst", mp4_atom("covr", covr_children)));
    std::vector<uint8_t> moov_payload;
    if (direct_meta) {
        append(moov_payload, mp4_atom("meta", meta_payload));
    } else {
        append(moov_payload, mp4_atom("udta", mp4_atom("meta", meta_payload)));
    }
    std::vector<uint8_t> file = mp4_atom("ftyp", { 'M', '4', 'A', ' ', 0, 0, 0, 0 });
    append(file, use_64bit_moov ? mp4_atom64("moov", moov_payload) : mp4_atom("moov", moov_payload));
    return file;
}

// ---------------------------------------------------------------------------
// Temp file helpers
// ---------------------------------------------------------------------------

fs::path make_test_dir()
{
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec) {
        base = fs::path(L".");
    }
    wchar_t buf[48];
    std::swprintf(buf, 48, L"lm_art_%lu_%llu", static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(GetTickCount64()));
    fs::path dir = base / buf;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

bool write_bytes(const fs::path& path, const std::vector<uint8_t>& data)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }
    return out.good();
}

// ---------------------------------------------------------------------------
// Core extraction tests
// ---------------------------------------------------------------------------

void test_core_extraction(const fs::path& dir)
{
    const std::vector<uint8_t> png = b64_decode(kPng8Base64);
    const std::vector<uint8_t> png_alpha = b64_decode(kPngAlphaBase64);
    const std::vector<uint8_t> jpg = b64_decode(kJpgBase64);
    CHECK(png.size() > 16);
    CHECK(png_alpha.size() > 16);
    CHECK(jpg.size() > 16);

    const std::vector<uint8_t> fake_jpeg = { 0xFF, 0xD8, 0xFF, 0xE0, 1, 2, 3, 4 };

    // ID3v2.3: non-front APIC first, front cover (type 3) second, UTF-16
    // description, extended header and padding.
    {
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/jpeg", 4, 1, utf16le_desc(L"Back"), fake_jpeg) },
            { "TIT2", { 0, 'T', 'i', 't', 'l', 'e' } },
            { "APIC", apic_payload("image/png", 3, 1, utf16le_desc(L"Front"), png) },
        };
        std::vector<uint8_t> file = make_id3v2(3, frames, true, 32);
        append(file, { 0xFF, 0xFB, 0x90, 0x00 });
        const fs::path path = dir / L"id3v23_front.mp3";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // ID3v2.4: only a non-front APIC with a UTF-8 description -> first wins.
    {
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/jpeg", 0, 3, latin1_desc("cover"), jpg) },
        };
        std::vector<uint8_t> file = make_id3v2(4, frames, false, 16);
        const fs::path path = dir / L"id3v24_other.mp3";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/jpeg");
        CHECK(blob.data == jpg);
    }

    // ID3v2.4: UTF-16BE description (encoding 2).
    {
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 2, utf16be_desc(L"Front"), png) },
        };
        std::vector<uint8_t> file = make_id3v2(4, frames, false, 0);
        const fs::path path = dir / L"id3v24_utf16be.mp3";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // ID3v2.2 PIC frame ("PNG" format instead of MIME).
    {
        std::vector<Frame> frames = {
            { "TT2", { 0, 'x' } },
            { "PIC", pic22_payload("PNG", 3, 0, latin1_desc("front"), png) },
        };
        std::vector<uint8_t> file = make_id3v2(2, frames, false, 0);
        const fs::path path = dir / L"id3v22_pic.mp3";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // FLAC: two PICTURE blocks, the front cover (type 3) must win.
    {
        std::vector<uint8_t> file;
        put_str(file, "fLaC");
        append(file, flac_meta_block(0, false, std::vector<uint8_t>(34, 0)));
        append(file, flac_meta_block(6, false, flac_picture_block(4, "image/jpeg", "back", fake_jpeg)));
        append(file, flac_meta_block(6, true, flac_picture_block(3, "image/png", "front", png)));
        append(file, { 0xFF, 0xF8, 0x69, 0x18 }); // audio frame bytes
        const fs::path path = dir / L"cover.flac";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // Ogg Vorbis: METADATA_BLOCK_PICTURE in a base64 Vorbis comment.
    {
        const std::vector<uint8_t> picture = flac_picture_block(3, "image/png", "front", png);
        std::vector<std::string> comments = { "TITLE=Ogg Test",
                                             "METADATA_BLOCK_PICTURE=" + b64_encode(picture) };
        std::vector<uint8_t> comment_header = { 3, 'v', 'o', 'r', 'b', 'i', 's' };
        append(comment_header, vorbis_comment(comments));
        std::vector<uint8_t> id_packet(30, 0);
        id_packet[0] = 1;
        std::memcpy(&id_packet[1], "vorbis", 6);
        std::vector<uint8_t> file = ogg_page(id_packet, 0x02);
        append(file, ogg_page(comment_header, 0x00));
        const fs::path path = dir / L"cover.ogg";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // Opus: OpusTags METADATA_BLOCK_PICTURE, non-front type only.
    {
        const std::vector<uint8_t> picture = flac_picture_block(4, "image/jpeg", "back", jpg);
        std::vector<uint8_t> tags = { 'O', 'p', 'u', 's', 'T', 'a', 'g', 's' };
        append(tags, vorbis_comment({ "METADATA_BLOCK_PICTURE=" + b64_encode(picture) }));
        std::vector<uint8_t> head(19, 0);
        std::memcpy(&head[0], "OpusHead", 8);
        head[8] = 1;
        head[9] = 2;
        std::vector<uint8_t> file = ogg_page(head, 0x02);
        append(file, ogg_page(tags, 0x00));
        const fs::path path = dir / L"cover.opus";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/jpeg");
        CHECK(blob.data == jpg);
    }

    // MP4 / M4A: 64-bit moov > udta > meta > ilst > covr. Two data atoms,
    // the larger JPEG must be chosen.
    {
        std::vector<uint8_t> covr_children = mp4_data_atom(14, png);
        append(covr_children, mp4_data_atom(13, jpg));
        const fs::path path = dir / L"cover_udta.m4a";
        CHECK(write_bytes(path, make_m4a(covr_children, false, true)));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/jpeg");
        CHECK(blob.data == jpg);
    }

    // MP4 / M4A: moov > meta > ilst > covr (no udta).
    {
        const fs::path path = dir / L"cover_meta.m4a";
        CHECK(write_bytes(path, make_m4a(mp4_data_atom(14, png), true, false)));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // WAV with an ID3 chunk.
    {
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 0, latin1_desc("cover"), png) },
        };
        const std::vector<uint8_t> tag = make_id3v2(3, frames, false, 0);
        std::vector<uint8_t> wav;
        put_str(wav, "RIFF");
        put_le32(wav, 0);
        put_str(wav, "WAVE");
        put_str(wav, "fmt ");
        put_le32(wav, 16);
        append(wav, std::vector<uint8_t>(16, 0));
        put_str(wav, "ID3 ");
        put_le32(wav, static_cast<uint32_t>(tag.size()));
        append(wav, tag);
        if (tag.size() & 1u) wav.push_back(0);
        put_str(wav, "data");
        put_le32(wav, 0);
        const fs::path path = dir / L"cover.wav";
        CHECK(write_bytes(path, wav));
        ArtworkBlob blob;
        CHECK(extract_embedded_artwork(path.wstring(), blob));
        CHECK(blob.mime == L"image/png");
        CHECK(blob.data == png);
    }

    // Corrupt / missing inputs.
    {
        ArtworkBlob blob;
        blob.data = { 1, 2, 3 };
        blob.mime = L"junk";
        CHECK(!extract_embedded_artwork((dir / L"missing.mp3").wstring(), blob));
        CHECK(blob.data.empty());
        CHECK(blob.mime.empty());
    }
    {
        const fs::path path = dir / L"random.mp3";
        CHECK(write_bytes(path, { 'n', 'o', 'p', 'e', 1, 2, 3, 4, 5, 6, 7, 8 }));
        ArtworkBlob blob;
        CHECK(!extract_embedded_artwork(path.wstring(), blob));
    }
    {
        // ID3 frame claims far more bytes than the tag body holds.
        std::vector<uint8_t> bad;
        put_str(bad, "ID3");
        bad.push_back(3);
        bad.push_back(0);
        bad.push_back(0);
        append(bad, syncsafe_bytes(20));
        put_str(bad, "APIC");
        put_be32(bad, 500);
        bad.push_back(0);
        bad.push_back(0);
        append(bad, std::vector<uint8_t>(10, 0x41));
        const fs::path path = dir / L"trunc_id3.mp3";
        CHECK(write_bytes(path, bad));
        ArtworkBlob blob;
        CHECK(!extract_embedded_artwork(path.wstring(), blob));
    }
    {
        // FLAC PICTURE data length points past the end of the block.
        std::vector<uint8_t> file;
        put_str(file, "fLaC");
        append(file, flac_meta_block(6, true,
                                     flac_picture_block(3, "image/png", "", png, 0x7FFFFFFF)));
        const fs::path path = dir / L"bad_len.flac";
        CHECK(write_bytes(path, file));
        ArtworkBlob blob;
        CHECK(!extract_embedded_artwork(path.wstring(), blob));
    }
    {
        // MP4 moov atom size points past the end of the file.
        std::vector<uint8_t> bad;
        put_be32(bad, 4096);
        put_str(bad, "moov");
        append(bad, std::vector<uint8_t>(16, 0));
        const fs::path path = dir / L"bad_atom.m4a";
        CHECK(write_bytes(path, bad));
        ArtworkBlob blob;
        CHECK(!extract_embedded_artwork(path.wstring(), blob));
    }
    {
        // Truncated Ogg header page: no crash, no art.
        std::vector<uint8_t> bad;
        put_str(bad, "OggS");
        append(bad, std::vector<uint8_t>(10, 0));
        const fs::path path = dir / L"trunc.ogg";
        CHECK(write_bytes(path, bad));
        ArtworkBlob blob;
        CHECK(!extract_embedded_artwork(path.wstring(), blob));
    }
}

// ---------------------------------------------------------------------------
// Sidecar discovery tests (pure core, no COM/WIC)
// ---------------------------------------------------------------------------

void test_sidecar_discovery(const fs::path& dir)
{
    const fs::path root = dir / L"sidecar_pure";
    std::error_code ec;
    fs::create_directories(root, ec);

    const std::wstring track = (root / L"track.mp3").wstring();
    std::wstring found = L"sentinel";
    CHECK(!find_sidecar_artwork(track, found));
    CHECK(found.empty());

    found = L"sentinel";
    CHECK(!find_sidecar_artwork((root / L"missing_dir" / L"track.mp3").wstring(), found));
    CHECK(found.empty());

    // A directory named like a cover and unrelated files are ignored.
    CHECK(fs::create_directories(root / L"front.jpeg", ec));
    CHECK(write_bytes(root / L"other.jpg", { 1, 2, 3 }));
    found = L"sentinel";
    CHECK(!find_sidecar_artwork(track, found));
    CHECK(found.empty());

    // Only thumb.jpg present.
    CHECK(write_bytes(root / L"thumb.jpg", { 1, 2, 3 }));
    CHECK(find_sidecar_artwork(track, found));
    CHECK(found == (root / L"thumb.jpg").wstring());

    // album* and front.* lose to folder.* (case-insensitive match, actual
    // on-disk casing returned).
    CHECK(write_bytes(root / L"album.png", { 1 }));
    CHECK(write_bytes(root / L"albumart.jpg", { 1 }));
    CHECK(write_bytes(root / L"front.jpg", { 1 }));
    CHECK(write_bytes(root / L"FoLdEr.JpG", { 1 }));
    CHECK(find_sidecar_artwork(track, found));
    CHECK(found == (root / L"FoLdEr.JpG").wstring());

    // cover.png beats folder.*, cover.jpeg beats cover.png, cover.jpg beats all.
    CHECK(write_bytes(root / L"Cover.PNG", { 1 }));
    CHECK(find_sidecar_artwork(track, found));
    CHECK(found == (root / L"Cover.PNG").wstring());
    CHECK(write_bytes(root / L"cover.jpeg", { 1 }));
    CHECK(find_sidecar_artwork(track, found));
    CHECK(found == (root / L"cover.jpeg").wstring());
    CHECK(write_bytes(root / L"COVER.JPG", { 1 }));
    CHECK(find_sidecar_artwork(track, found));
    CHECK(found == (root / L"COVER.JPG").wstring());

    // Empty cover.jpg is skipped in favor of a non-empty folder.png.
    const fs::path empty_dir = dir / L"sidecar_empty";
    fs::create_directories(empty_dir, ec);
    CHECK(write_bytes(empty_dir / L"cover.jpg", {}));
    CHECK(write_bytes(empty_dir / L"folder.png", { 1 }));
    CHECK(find_sidecar_artwork((empty_dir / L"song.flac").wstring(), found));
    CHECK(found == (empty_dir / L"folder.png").wstring());

    // Empty inputs never throw and clear the output.
    found = L"sentinel";
    CHECK(!find_sidecar_artwork(L"", found));
    CHECK(found.empty());

    // MIME helper.
    std::wstring mime = L"sentinel";
    CHECK(artwork_mime_from_extension(L"C:\\music\\COVER.JPG", mime));
    CHECK(mime == L"image/jpeg");
    CHECK(artwork_mime_from_extension(L"a.b.jpeg", mime));
    CHECK(mime == L"image/jpeg");
    CHECK(artwork_mime_from_extension(L"dir.jpg/cover.PnG", mime));
    CHECK(mime == L"image/png");
    mime = L"sentinel";
    CHECK(!artwork_mime_from_extension(L"cover.gif", mime));
    CHECK(mime.empty());
    mime = L"sentinel";
    CHECK(!artwork_mime_from_extension(L"no_extension", mime));
    CHECK(mime.empty());
}

// ---------------------------------------------------------------------------
// Platform cache tests (WIC + GDI)
// ---------------------------------------------------------------------------

std::vector<uint8_t> make_plain_wav()
{
    std::vector<uint8_t> wav;
    put_str(wav, "RIFF");
    put_le32(wav, 36);
    put_str(wav, "WAVE");
    put_str(wav, "fmt ");
    put_le32(wav, 16);
    append(wav, std::vector<uint8_t>(16, 0));
    put_str(wav, "data");
    put_le32(wav, 0);
    return wav;
}

bool get_dib(HBITMAP bitmap, DIBSECTION& ds)
{
    std::memset(&ds, 0, sizeof(ds));
    return GetObjectW(bitmap, sizeof(ds), &ds) == static_cast<int>(sizeof(DIBSECTION));
}

const uint8_t* dib_pixel(const DIBSECTION& ds, int x, int y)
{
    const uint8_t* base = static_cast<const uint8_t*>(ds.dsBm.bmBits);
    return base + static_cast<size_t>(y) * ds.dsBm.bmWidthBytes + static_cast<size_t>(x) * 4u;
}

int abs_diff(int a, int b)
{
    return a > b ? a - b : b - a;
}

Track track_of(const fs::path& path)
{
    Track t;
    t.path = path.wstring();
    return t;
}

void test_sidecar_cache(const fs::path& dir)
{
    const std::vector<uint8_t> png8 = b64_decode(kPng8Base64);
    const std::vector<uint8_t> png_tb = b64_decode(kPngTopBottomBase64);
    const std::vector<uint8_t> plain_wav = make_plain_wav();

    // Shared folder sidecar: two tracks without embedded art share one bitmap.
    {
        const fs::path shared = dir / L"sidecar_shared";
        std::error_code ec;
        fs::create_directories(shared, ec);
        CHECK(write_bytes(shared / L"folder.png", png8));
        const fs::path t1 = shared / L"one.wav";
        const fs::path t2 = shared / L"two.wav";
        CHECK(write_bytes(t1, plain_wav));
        CHECK(write_bytes(t2, plain_wav));

        ArtworkCache cache;
        HBITMAP b1 = cache.get_thumbnail(track_of(t1), 64);
        CHECK(b1 != nullptr);
        DIBSECTION ds{};
        if (b1 != nullptr && get_dib(b1, ds)) {
            CHECK_EQ(ds.dsBm.bmBitsPixel, 32);
            CHECK_EQ(ds.dsBm.bmWidth, 64);
            CHECK_EQ(ds.dsBm.bmHeight, 64);
            CHECK_EQ(ds.dsBmih.biCompression, BI_RGB);
            if (ds.dsBm.bmBits != nullptr) {
                const uint8_t* px = dib_pixel(ds, 0, 0);
                CHECK(abs_diff(px[0], 40) <= 2);  // B
                CHECK(abs_diff(px[1], 40) <= 2);  // G
                CHECK(abs_diff(px[2], 200) <= 2); // R
                CHECK_EQ(px[3], 255);             // A
            }
        } else {
            CHECK(false);
        }
        const size_t after_first = cache.size();
        CHECK(after_first >= 1 && after_first <= 2);

        // Cache hit returns the same HBITMAP and does not grow the cache.
        CHECK(cache.get_thumbnail(track_of(t1), 64) == b1);
        CHECK_EQ(cache.size(), after_first);

        // Second track in the same folder reuses the shared sidecar bitmap.
        HBITMAP b2 = cache.get_thumbnail(track_of(t2), 64);
        CHECK(b2 == b1);
        CHECK(cache.size() <= after_first + 1);
        CHECK(cache.get_thumbnail(track_of(t2), 64) == b1);

        // cover.png now beats folder.png: 4x8 -> 16x32, red top / blue bottom.
        CHECK(write_bytes(shared / L"cover.png", png_tb));
        HBITMAP small = cache.get_thumbnail(track_of(t1), 32);
        CHECK(small != nullptr);
        CHECK(small != b1);
        DIBSECTION ds_small{};
        if (small != nullptr && get_dib(small, ds_small)) {
            CHECK_EQ(ds_small.dsBm.bmWidth, 16);
            CHECK_EQ(ds_small.dsBm.bmHeight, 32);
            if (ds_small.dsBm.bmBits != nullptr) {
                const uint8_t* top = dib_pixel(ds_small, 8, 0);
                const uint8_t* bottom = dib_pixel(ds_small, 8, 31);
                CHECK(top[0] <= 2 && top[1] <= 2 && top[2] >= 250 && top[3] == 255);
                CHECK(bottom[0] >= 250 && bottom[1] <= 2 && bottom[2] <= 2 && bottom[3] == 255);
            }
        } else {
            CHECK(false);
        }
    }

    // Embedded artwork takes precedence over a sidecar image.
    {
        const fs::path emb_dir = dir / L"sidecar_embedded";
        std::error_code ec;
        fs::create_directories(emb_dir, ec);
        CHECK(write_bytes(emb_dir / L"cover.png", png8));
        const fs::path emb = emb_dir / L"embedded.mp3";
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 0, latin1_desc("cover"), png_tb) },
        };
        CHECK(write_bytes(emb, make_id3v2(3, frames, false, 0)));

        ArtworkCache cache;
        HBITMAP b = cache.get_thumbnail(track_of(emb), 64);
        CHECK(b != nullptr);
        DIBSECTION ds{};
        if (b != nullptr && get_dib(b, ds)) {
            CHECK_EQ(ds.dsBm.bmWidth, 32); // 4x8 embedded, not the 8x8 sidecar
            CHECK_EQ(ds.dsBm.bmHeight, 64);
            if (ds.dsBm.bmBits != nullptr) {
                const uint8_t* top = dib_pixel(ds, 16, 0);
                const uint8_t* bottom = dib_pixel(ds, 16, 63);
                CHECK(top[0] <= 2 && top[1] <= 2 && top[2] >= 250 && top[3] == 255);
                CHECK(bottom[0] >= 250 && bottom[1] <= 2 && bottom[2] <= 2 && bottom[3] == 255);
            }
        } else {
            CHECK(false);
        }
    }

    // Corrupt embedded image falls back to the sidecar image.
    {
        const fs::path bad_dir = dir / L"sidecar_corrupt_fallback";
        std::error_code ec;
        fs::create_directories(bad_dir, ec);
        CHECK(write_bytes(bad_dir / L"cover.png", png8));
        const fs::path bad = bad_dir / L"bad_art.mp3";
        std::vector<uint8_t> garbage = { 'n', 'o', 't', 'a', 'n', 'i', 'm', 'a', 'g', 'e' };
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 0, latin1_desc("cover"), garbage) },
        };
        CHECK(write_bytes(bad, make_id3v2(3, frames, false, 0)));

        ArtworkCache cache;
        HBITMAP b = cache.get_thumbnail(track_of(bad), 64);
        CHECK(b != nullptr);
        DIBSECTION ds{};
        if (b != nullptr && get_dib(b, ds)) {
            CHECK_EQ(ds.dsBm.bmWidth, 64);
            CHECK_EQ(ds.dsBm.bmHeight, 64);
        } else {
            CHECK(false);
        }
    }

    // No embedded art and no sidecar: negative entry cached on the track key.
    {
        const fs::path none_dir = dir / L"sidecar_none";
        std::error_code ec;
        fs::create_directories(none_dir, ec);
        const fs::path track = none_dir / L"plain.wav";
        CHECK(write_bytes(track, plain_wav));

        ArtworkCache cache;
        CHECK(cache.get_thumbnail(track_of(track), 64) == nullptr);
        CHECK_EQ(cache.size(), static_cast<size_t>(1));
        CHECK(cache.get_thumbnail(track_of(track), 64) == nullptr);
        CHECK_EQ(cache.size(), static_cast<size_t>(1));
    }
}

void test_cache(const fs::path& dir, bool com_owned)
{
    const std::vector<uint8_t> png = b64_decode(kPng8Base64);
    const std::vector<uint8_t> png_alpha = b64_decode(kPngAlphaBase64);
    const std::vector<uint8_t> jpg = b64_decode(kJpgBase64);

    const fs::path mp3_front = dir / L"id3v23_front.mp3";
    const fs::path m4a_jpg = dir / L"cover_udta.m4a";

    // Semi-transparent PNG in an ID3v2.3 APIC.
    const fs::path mp3_alpha = dir / L"alpha.mp3";
    {
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 0, latin1_desc("cover"), png_alpha) },
        };
        CHECK(write_bytes(mp3_alpha, make_id3v2(3, frames, false, 0)));
    }

    // APIC that carries bytes WIC cannot decode.
    const fs::path mp3_corrupt = dir / L"corrupt_art.mp3";
    {
        std::vector<uint8_t> garbage = { 'n', 'o', 't', 'a', 'n', 'i', 'm', 'a', 'g', 'e' };
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 0, latin1_desc("cover"), garbage) },
        };
        CHECK(write_bytes(mp3_corrupt, make_id3v2(3, frames, false, 0)));
    }

    // Vertically asymmetric PNG (red top, blue bottom) in an APIC.
    const fs::path mp3_vertical = dir / L"vertical.mp3";
    {
        std::vector<Frame> frames = {
            { "APIC", apic_payload("image/png", 3, 0, latin1_desc("cover"),
                                   b64_decode(kPngTopBottomBase64)) },
        };
        CHECK(write_bytes(mp3_vertical, make_id3v2(3, frames, false, 0)));
    }

    // Plain text file with no artwork.
    const fs::path plain = dir / L"plain.txt";
    CHECK(write_bytes(plain, { 'h', 'e', 'l', 'l', 'o' }));

    const fs::path missing = dir / L"does_not_exist.mp3";

    // Explicit large byte budget here so the count-only LRU bound is isolated;
    // the byte-budget eviction is checked separately below.
    ArtworkCache cache(256, 256ull * 1024ull * 1024ull);
    CHECK_EQ(cache.size(), static_cast<size_t>(0));

    // Opaque 8x8 PNG -> 64x64 top-down 32bpp DIB.
    HBITMAP first = cache.get_thumbnail_for_path(mp3_front.wstring(), 64);
    CHECK(first != nullptr);
    CHECK_EQ(cache.size(), static_cast<size_t>(1));
    DIBSECTION ds{};
    if (first != nullptr && get_dib(first, ds)) {
        CHECK_EQ(ds.dsBm.bmBitsPixel, 32);
        CHECK_EQ(ds.dsBm.bmWidth, 64);
        CHECK_EQ(ds.dsBm.bmHeight, 64);
        CHECK_EQ(ds.dsBmih.biCompression, BI_RGB);
        CHECK(ds.dsBm.bmBits != nullptr);
        if (ds.dsBm.bmBits != nullptr) {
            const uint8_t* px = dib_pixel(ds, 0, 0);
            CHECK(abs_diff(px[0], 40) <= 2);  // B
            CHECK(abs_diff(px[1], 40) <= 2);  // G
            CHECK(abs_diff(px[2], 200) <= 2); // R
            CHECK_EQ(px[3], 255);             // A
        }
    } else {
        CHECK(false);
    }

    // Second lookup is a cache hit and returns the same HBITMAP.
    CHECK(cache.get_thumbnail_for_path(mp3_front.wstring(), 64) == first);
    CHECK_EQ(cache.size(), static_cast<size_t>(1));
    CHECK(cache.get_thumbnail(track_of(mp3_front), 64) == first);
    CHECK_EQ(cache.size(), static_cast<size_t>(1));

    // Different max_edge -> separate entry with matching dimensions.
    HBITMAP small = cache.get_thumbnail_for_path(mp3_front.wstring(), 16);
    CHECK(small != nullptr);
    CHECK(small != first);
    CHECK_EQ(cache.size(), static_cast<size_t>(2));
    DIBSECTION ds_small{};
    if (small != nullptr && get_dib(small, ds_small)) {
        CHECK_EQ(ds_small.dsBm.bmWidth, 16);
        CHECK_EQ(ds_small.dsBm.bmHeight, 16);
    } else {
        CHECK(false);
    }

    // Semi-transparent PNG (ARGB 128,10,200,30): 6x4 -> 60x40, alpha preserved
    // and RGB premultiplied (B=15, G=100, R=5).
    HBITMAP alpha_bmp = cache.get_thumbnail(track_of(mp3_alpha), 60);
    CHECK(alpha_bmp != nullptr);
    DIBSECTION ds_alpha{};
    if (alpha_bmp != nullptr && get_dib(alpha_bmp, ds_alpha)) {
        CHECK_EQ(ds_alpha.dsBm.bmWidth, 60);
        CHECK_EQ(ds_alpha.dsBm.bmHeight, 40);
        if (ds_alpha.dsBm.bmBits != nullptr) {
            const uint8_t* px = dib_pixel(ds_alpha, 0, 0);
            CHECK(abs_diff(px[0], 15) <= 2);  // premultiplied B: 30*128/255
            CHECK(abs_diff(px[1], 100) <= 2); // premultiplied G: 200*128/255
            CHECK(abs_diff(px[2], 5) <= 2);   // premultiplied R: 10*128/255
            CHECK_EQ(px[3], 128);
        }
    } else {
        CHECK(false);
    }

    // M4A with a 6x4 JPEG -> 60x40, aspect preserved, opaque.
    HBITMAP jpg_bmp = cache.get_thumbnail(track_of(m4a_jpg), 60);
    CHECK(jpg_bmp != nullptr);
    DIBSECTION ds_jpg{};
    if (jpg_bmp != nullptr && get_dib(jpg_bmp, ds_jpg)) {
        CHECK_EQ(ds_jpg.dsBm.bmWidth, 60);
        CHECK_EQ(ds_jpg.dsBm.bmHeight, 40);
        if (ds_jpg.dsBm.bmBits != nullptr) {
            const uint8_t* px = dib_pixel(ds_jpg, 30, 20);
            CHECK_EQ(px[3], 255);
        }
    } else {
        CHECK(false);
    }

    // Top-down orientation: 4x8 red-over-blue -> 40x80, row 0 is red, last row blue.
    HBITMAP vert_bmp = cache.get_thumbnail(track_of(mp3_vertical), 80);
    CHECK(vert_bmp != nullptr);
    DIBSECTION ds_vert{};
    if (vert_bmp != nullptr && get_dib(vert_bmp, ds_vert)) {
        CHECK_EQ(ds_vert.dsBm.bmWidth, 40);
        CHECK_EQ(ds_vert.dsBm.bmHeight, 80);
        if (ds_vert.dsBm.bmBits != nullptr) {
            const uint8_t* top = dib_pixel(ds_vert, 20, 0);
            const uint8_t* bottom = dib_pixel(ds_vert, 20, 79);
            CHECK(top[0] <= 2 && top[1] <= 2 && top[2] >= 250 && top[3] == 255);     // red
            CHECK(bottom[0] >= 250 && bottom[1] <= 2 && bottom[2] <= 2 && bottom[3] == 255); // blue
        }
    } else {
        CHECK(false);
    }

    // Missing file and no-art file return nullptr.
    CHECK(cache.get_thumbnail_for_path(missing.wstring(), 64) == nullptr);
    const size_t before_missing = cache.size();
    CHECK(cache.get_thumbnail_for_path(plain.wstring(), 64) == nullptr);
    const size_t after_plain = cache.size();
    CHECK_EQ(after_plain, before_missing + 1); // negative entries are cached
    CHECK(cache.get_thumbnail_for_path(plain.wstring(), 64) == nullptr);
    CHECK_EQ(cache.size(), after_plain);

    // Corrupt embedded image fails gracefully.
    CHECK(cache.get_thumbnail_for_path(mp3_corrupt.wstring(), 64) == nullptr);

    // Synthetic YouTube artwork keys need no file to stat: a lookup miss is
    // schedulable (not a known negative), and adopt/lookup/take round-trip
    // by path alone. No network is touched by these cache-only operations.
    {
        ArtworkCache yt_cache(4);
        bool negative = true;
        CHECK(yt_cache.lookup_cached_for_path(L"youtube:dQw4w9WgXcQ", 64, negative) == nullptr);
        CHECK(!negative);
        CHECK(yt_cache.lookup_cached_for_path(L"youtubepl:OLAK5uy_abc", 64, negative) == nullptr);
        CHECK(!negative);
        CHECK(yt_cache.lookup_cached_for_path(L"radioart:https://img.example/logo.png", 64,
                                              negative) == nullptr);
        CHECK(!negative);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = 4;
        bmi.bmiHeader.biHeight = -4;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        HDC dc = GetDC(nullptr);
        void* bits = nullptr;
        HBITMAP owned = dc ? CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0)
                           : nullptr;
        if (dc)
            ReleaseDC(nullptr, dc);
        CHECK(owned != nullptr);
        if (owned != nullptr) {
            yt_cache.adopt_thumbnail_for_path(L"youtube:dQw4w9WgXcQ", 64, owned);
            CHECK(yt_cache.lookup_cached_for_path(L"youtube:dQw4w9WgXcQ", 64, negative) == owned);
            CHECK(!negative);
            // Re-adopting the same key replaces the entry instead of orphaning
            // the previous list node/map iterator.
            HDC dc2 = GetDC(nullptr);
            void* bits2 = nullptr;
            HBITMAP replacement =
                dc2 ? CreateDIBSection(dc2, &bmi, DIB_RGB_COLORS, &bits2, nullptr, 0) : nullptr;
            if (dc2)
                ReleaseDC(nullptr, dc2);
            CHECK(replacement != nullptr);
            if (replacement != nullptr) {
                yt_cache.adopt_thumbnail_for_path(L"youtube:dQw4w9WgXcQ", 64, replacement);
                CHECK_EQ(yt_cache.size(), static_cast<size_t>(1));
                CHECK(yt_cache.lookup_cached_for_path(L"youtube:dQw4w9WgXcQ", 64, negative) ==
                      replacement);
                CHECK(!negative);
                HBITMAP taken = yt_cache.take_thumbnail_for_path(L"youtube:dQw4w9WgXcQ", 64);
                CHECK_EQ(taken, replacement);
                if (taken)
                    DeleteObject(taken);
            } else {
                HBITMAP taken = yt_cache.take_thumbnail_for_path(L"youtube:dQw4w9WgXcQ", 64);
                CHECK_EQ(taken, owned);
                if (taken)
                    DeleteObject(taken);
            }
            CHECK(yt_cache.lookup_cached_for_path(L"youtube:dQw4w9WgXcQ", 64, negative) == nullptr);
            CHECK(!negative);
        }
    }

    // LRU stays bounded at 256 entries.
    for (int edge = 16; edge <= 300; ++edge) {
        CHECK(cache.get_thumbnail_for_path(mp3_front.wstring(), edge) != nullptr);
    }
    CHECK_EQ(cache.size(), static_cast<size_t>(256));

    // Byte budget evicts older bitmaps even under the entry cap, while always
    // keeping the newest entry valid for the caller.
    {
        ArtworkCache limited(16, 128ull * 1024ull);
        CHECK(limited.get_thumbnail_for_path(mp3_front.wstring(), 128) != nullptr);
        CHECK(limited.get_thumbnail_for_path(mp3_front.wstring(), 192) != nullptr);
        HBITMAP newest = limited.get_thumbnail_for_path(mp3_front.wstring(), 256);
        CHECK(newest != nullptr);
        CHECK_EQ(limited.size(), static_cast<size_t>(1));
        bool negative = false;
        CHECK(limited.lookup_cached_for_path(mp3_front.wstring(), 256, negative) == newest);
        CHECK(!negative);
        CHECK(limited.lookup_cached_for_path(mp3_front.wstring(), 128, negative) == nullptr);
    }

    cache.clear();
    CHECK_EQ(cache.size(), static_cast<size_t>(0));

    if (com_owned) {
        // Destructor after COM was uninitialized on this thread must not crash.
        ArtworkCache* late = new ArtworkCache();
        CHECK(late->get_thumbnail_for_path(mp3_front.wstring(), 32) != nullptr);
        late->clear();
        CoUninitialize();
        delete late;

        // COM not initialized -> graceful nullptr, nothing cached.
        ArtworkCache cold;
        CHECK(cold.get_thumbnail_for_path(mp3_front.wstring(), 64) == nullptr);
        CHECK_EQ(cold.size(), static_cast<size_t>(0));
    }
}

} // namespace

void run_artwork_tests()
{
    const fs::path dir = make_test_dir();
    test_core_extraction(dir);
    test_sidecar_discovery(dir);

    // test_cache uninitializes COM itself at the end when it owns the init.
    const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    test_sidecar_cache(dir);
    test_cache(dir, SUCCEEDED(co_hr));

    std::error_code ec;
    fs::remove_all(dir, ec);
}
