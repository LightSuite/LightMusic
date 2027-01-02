#include "test_util.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/cache.h"
#include "core/explorer.h"
#include "core/format.h"
#include "core/library.h"
#include "core/playlist.h"
#include "core/scan.h"
#include "core/tab_memory.h"
#include "core/sections.h"
#include "core/settings.h"
#include "core/smart_views.h"
#include "core/tags.h"
#include "core/text_fold.h"
#include "core/track.h"
#include "core/ui_scale.h"
#include "core/utf8.h"
#include "platform/util.h"

namespace {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Byte building helpers
// ---------------------------------------------------------------------------

void put_str(std::vector<uint8_t>& v, const char* s)
{
    while (*s != '\0') {
        v.push_back(static_cast<uint8_t>(*s++));
    }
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

void put_le64(std::vector<uint8_t>& v, uint64_t x)
{
    for (int i = 0; i < 8; ++i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

void put_be16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(x & 0xFF));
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

void put_syncsafe(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back(static_cast<uint8_t>((x >> 21) & 0x7F));
    v.push_back(static_cast<uint8_t>((x >> 14) & 0x7F));
    v.push_back(static_cast<uint8_t>((x >> 7) & 0x7F));
    v.push_back(static_cast<uint8_t>(x & 0x7F));
}

void write_le32_at(std::vector<uint8_t>& v, size_t off, uint32_t x)
{
    for (int i = 0; i < 4; ++i) {
        v[off + static_cast<size_t>(i)] = static_cast<uint8_t>((x >> (8 * i)) & 0xFF);
    }
}

void write_be32_at(std::vector<uint8_t>& v, size_t off, uint32_t x)
{
    for (int i = 0; i < 4; ++i) {
        v[off + static_cast<size_t>(i)] = static_cast<uint8_t>((x >> (8 * (3 - i))) & 0xFF);
    }
}

std::vector<uint8_t> utf16le(const std::wstring& s, bool bom)
{
    std::vector<uint8_t> v;
    if (bom) {
        v.push_back(0xFF);
        v.push_back(0xFE);
    }
    for (wchar_t c : s) {
        const uint16_t u = static_cast<uint16_t>(c);
        v.push_back(static_cast<uint8_t>(u & 0xFF));
        v.push_back(static_cast<uint8_t>(u >> 8));
    }
    return v;
}

fs::path make_test_dir(const wchar_t* name)
{
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec) {
        base = fs::path(L".");
    }
    wchar_t buf[32];
    std::swprintf(buf, 32, L"lm_core_%lu_%llu", static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(GetTickCount64()));
    fs::path dir = base / (std::wstring(buf) + L"_" + name);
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
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    return out.good();
}

// ---------------------------------------------------------------------------
// Synthetic media builders
// ---------------------------------------------------------------------------

struct Id3FrameSpec {
    const char* id;
    uint8_t encoding;
    std::vector<uint8_t> text;
};

Id3FrameSpec text_frame(const char* id, uint8_t encoding, const std::wstring& text)
{
    Id3FrameSpec f;
    f.id = id;
    f.encoding = encoding;
    std::vector<uint8_t> bytes;
    if (encoding == 1) {
        bytes = utf16le(text, true);
    } else {
        for (wchar_t c : text) {
            if (c < 0x80) {
                bytes.push_back(static_cast<uint8_t>(c));
            } else if (c < 0x800) {
                bytes.push_back(static_cast<uint8_t>(0xC0 | (c >> 6)));
                bytes.push_back(static_cast<uint8_t>(0x80 | (c & 0x3F)));
            } else {
                bytes.push_back(static_cast<uint8_t>(0xE0 | (c >> 12)));
                bytes.push_back(static_cast<uint8_t>(0x80 | ((c >> 6) & 0x3F)));
                bytes.push_back(static_cast<uint8_t>(0x80 | (c & 0x3F)));
            }
        }
    }
    f.text = std::move(bytes);
    return f;
}

std::vector<uint8_t> build_id3v2(uint8_t version, bool extended_header, const std::vector<Id3FrameSpec>& frames)
{
    std::vector<uint8_t> body;
    if (extended_header) {
        if (version == 3) {
            put_be32(body, 6);
            put_be16(body, 0);
            put_be32(body, 0);
        } else {
            put_syncsafe(body, 6);
            body.push_back(1);
            body.push_back(0);
        }
    }
    for (const Id3FrameSpec& frame : frames) {
        put_str(body, frame.id);
        const uint32_t size = static_cast<uint32_t>(frame.text.size() + 1);
        if (version == 4) {
            put_syncsafe(body, size);
        } else {
            put_be32(body, size);
        }
        body.push_back(0);
        body.push_back(0);
        body.push_back(frame.encoding);
        body.insert(body.end(), frame.text.begin(), frame.text.end());
    }
    std::vector<uint8_t> tag;
    put_str(tag, "ID3");
    tag.push_back(version);
    tag.push_back(0);
    tag.push_back(extended_header ? 0x40 : 0x00);
    put_syncsafe(tag, static_cast<uint32_t>(body.size()));
    tag.insert(tag.end(), body.begin(), body.end());
    return tag;
}

std::vector<uint8_t> mpeg_frame_128_44100_stereo(bool first_with_xing, uint32_t xing_frames)
{
    std::vector<uint8_t> frame;
    frame.push_back(0xFF);
    frame.push_back(0xFB); // MPEG1, Layer III, no CRC
    frame.push_back(0x90); // 128 kbps, 44100 Hz, no padding
    frame.push_back(0x00); // stereo
    if (first_with_xing) {
        for (int i = 0; i < 32; ++i) {
            frame.push_back(0);
        }
        put_str(frame, "Xing");
        put_be32(frame, 1); // frames field present
        put_be32(frame, xing_frames);
    }
    frame.resize(417, 0);
    return frame;
}

std::vector<uint8_t> build_id3v1(const char* title, const char* artist, const char* album, const char* year, uint8_t track)
{
    std::vector<uint8_t> v(128, 0);
    std::memcpy(v.data(), "TAG", 3);
    std::memcpy(v.data() + 3, title, std::min<size_t>(std::strlen(title), 30));
    std::memcpy(v.data() + 33, artist, std::min<size_t>(std::strlen(artist), 30));
    std::memcpy(v.data() + 63, album, std::min<size_t>(std::strlen(album), 30));
    std::memcpy(v.data() + 93, year, std::min<size_t>(std::strlen(year), 4));
    v[125] = 0;
    v[126] = track;
    v[127] = 17;
    return v;
}

std::vector<uint8_t> build_wav(bool with_info)
{
    const uint32_t rate = 44100;
    const uint32_t channels = 2;
    const uint32_t bits = 16;
    const uint32_t data_size = rate * channels * (bits / 8);
    std::vector<uint8_t> v;
    put_str(v, "RIFF");
    put_le32(v, 0);
    put_str(v, "WAVE");
    put_str(v, "fmt ");
    put_le32(v, 16);
    put_le16(v, 1);
    put_le16(v, static_cast<uint16_t>(channels));
    put_le32(v, rate);
    put_le32(v, rate * channels * (bits / 8));
    put_le16(v, static_cast<uint16_t>(channels * (bits / 8)));
    put_le16(v, static_cast<uint16_t>(bits));
    if (with_info) {
        std::vector<uint8_t> info;
        auto add = [&info](const char* id, const std::string& text) {
            put_str(info, id);
            put_le32(info, static_cast<uint32_t>(text.size() + 1));
            for (char c : text) {
                info.push_back(static_cast<uint8_t>(c));
            }
            info.push_back(0);
            if (((text.size() + 1) & 1u) != 0) {
                info.push_back(0);
            }
        };
        add("INAM", "Wav Title");
        add("IART", "Wav Artist");
        add("IPRD", "Wav Album");
        add("IGNR", "Rock");
        add("ITRK", "4");
        add("ICRD", "1999");
        std::vector<uint8_t> list;
        put_str(list, "INFO");
        list.insert(list.end(), info.begin(), info.end());
        put_str(v, "LIST");
        put_le32(v, static_cast<uint32_t>(list.size()));
        v.insert(v.end(), list.begin(), list.end());
    }
    put_str(v, "data");
    put_le32(v, data_size);
    v.resize(v.size() + data_size, 0);
    write_le32_at(v, 4, static_cast<uint32_t>(v.size() - 8));
    return v;
}

void put_extended80(std::vector<uint8_t>& v, double value)
{
    uint16_t sign_exp = 0;
    uint64_t mant = 0;
    if (value > 0.0) {
        int exp = 0;
        const double frac = std::frexp(value, &exp);
        const int e = exp - 1 + 16383;
        const long double m = std::ldexp(static_cast<long double>(frac), 64);
        mant = static_cast<uint64_t>(m);
        sign_exp = static_cast<uint16_t>(e);
    }
    put_be16(v, sign_exp);
    put_be64(v, mant);
}

std::vector<uint8_t> build_aiff(const char* form_type, bool with_comp, const char* comp, uint16_t channels,
                                uint32_t frames, uint16_t sample_size, double rate)
{
    std::vector<uint8_t> v;
    put_str(v, "FORM");
    put_be32(v, 0);
    put_str(v, form_type);
    std::vector<uint8_t> comm;
    put_be16(comm, channels);
    put_be32(comm, frames);
    put_be16(comm, sample_size);
    put_extended80(comm, rate);
    if (with_comp) {
        put_str(comm, comp);
        comm.push_back(0);
        comm.push_back(0);
    }
    put_str(v, "COMM");
    put_be32(v, static_cast<uint32_t>(comm.size()));
    v.insert(v.end(), comm.begin(), comm.end());
    auto add_text = [&v](const char* id, const char* s) {
        put_str(v, id);
        const uint32_t n = static_cast<uint32_t>(std::strlen(s));
        put_be32(v, n);
        for (uint32_t i = 0; i < n; ++i) {
            v.push_back(static_cast<uint8_t>(s[i]));
        }
        if ((n & 1u) != 0) {
            v.push_back(0);
        }
    };
    add_text("NAME", "Aiff Title");
    add_text("AUTH", "Aiff Artist");
    add_text("ANNO", "Annotation ignored");
    put_str(v, "SSND");
    put_be32(v, 8);
    put_be32(v, 0);
    put_be32(v, 0);
    write_be32_at(v, 4, static_cast<uint32_t>(v.size() - 8));
    return v;
}

std::vector<uint8_t> build_flac(uint32_t rate, uint32_t channels, uint32_t bits, uint64_t total_samples)
{
    std::vector<uint8_t> v;
    put_str(v, "fLaC");
    std::vector<uint8_t> info(34, 0);
    info[0] = 0x10;
    info[2] = 0x10;
    const uint64_t packed = (static_cast<uint64_t>(rate & 0xFFFFF) << 44) |
                            (static_cast<uint64_t>((channels - 1) & 7) << 41) |
                            (static_cast<uint64_t>((bits - 1) & 31) << 36) |
                            (total_samples & 0xFFFFFFFFFull);
    for (int i = 0; i < 8; ++i) {
        info[10 + static_cast<size_t>(i)] = static_cast<uint8_t>(packed >> (56 - 8 * i));
    }
    v.push_back(0x00);
    v.push_back(0);
    v.push_back(0);
    v.push_back(34);
    v.insert(v.end(), info.begin(), info.end());

    std::vector<uint8_t> vc;
    const std::string vendor = "LightMusicTest";
    put_le32(vc, static_cast<uint32_t>(vendor.size()));
    vc.insert(vc.end(), vendor.begin(), vendor.end());
    const std::vector<std::string> comments = {
        "TITLE=Flac Title", "ARTIST=Flac Artist", "ALBUM=Flac Album", "ALBUMARTIST=Flac Album Artist",
        "GENRE=Jazz", "TRACKNUMBER=7/12", "DATE=2019-04-02"};
    put_le32(vc, static_cast<uint32_t>(comments.size()));
    for (const std::string& c : comments) {
        put_le32(vc, static_cast<uint32_t>(c.size()));
        vc.insert(vc.end(), c.begin(), c.end());
    }
    v.push_back(0x84);
    v.push_back(static_cast<uint8_t>((vc.size() >> 16) & 0xFF));
    v.push_back(static_cast<uint8_t>((vc.size() >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(vc.size() & 0xFF));
    v.insert(v.end(), vc.begin(), vc.end());
    return v;
}

std::vector<uint8_t> ogg_page(uint8_t header_type, uint64_t granule, uint32_t serial, uint32_t seq,
                              const std::vector<uint8_t>& packet)
{
    std::vector<uint8_t> lacing;
    size_t pos = 0;
    while (true) {
        const size_t chunk = std::min<size_t>(255, packet.size() - pos);
        lacing.push_back(static_cast<uint8_t>(chunk));
        pos += chunk;
        if (chunk < 255) {
            break;
        }
    }
    std::vector<uint8_t> page;
    put_str(page, "OggS");
    page.push_back(0);
    page.push_back(header_type);
    put_le64(page, granule);
    put_le32(page, serial);
    put_le32(page, seq);
    put_le32(page, 0);
    page.push_back(static_cast<uint8_t>(lacing.size()));
    page.insert(page.end(), lacing.begin(), lacing.end());
    page.insert(page.end(), packet.begin(), packet.end());
    return page;
}

std::vector<uint8_t> vorbis_id_packet(uint8_t channels, uint32_t rate)
{
    std::vector<uint8_t> p;
    p.push_back(1);
    put_str(p, "vorbis");
    put_le32(p, 0);
    p.push_back(channels);
    put_le32(p, rate);
    put_le32(p, 0);
    put_le32(p, 128000);
    put_le32(p, 0);
    p.push_back(0xB8);
    p.push_back(0x01);
    p.push_back(1);
    return p;
}

std::vector<uint8_t> vorbis_comment_packet(const std::vector<std::string>& comments)
{
    std::vector<uint8_t> p;
    p.push_back(3);
    put_str(p, "vorbis");
    const std::string vendor = "LightMusicTest";
    put_le32(p, static_cast<uint32_t>(vendor.size()));
    p.insert(p.end(), vendor.begin(), vendor.end());
    put_le32(p, static_cast<uint32_t>(comments.size()));
    for (const std::string& c : comments) {
        put_le32(p, static_cast<uint32_t>(c.size()));
        p.insert(p.end(), c.begin(), c.end());
    }
    return p;
}

std::vector<uint8_t> opus_head_packet(uint8_t channels, uint16_t pre_skip)
{
    std::vector<uint8_t> p;
    put_str(p, "OpusHead");
    p.push_back(1);
    p.push_back(channels);
    put_le16(p, pre_skip);
    put_le32(p, 48000);
    put_le16(p, 0);
    p.push_back(0);
    return p;
}

std::vector<uint8_t> opus_tags_packet(const std::vector<std::string>& comments)
{
    std::vector<uint8_t> p;
    put_str(p, "OpusTags");
    const std::string vendor = "LightMusicTest";
    put_le32(p, static_cast<uint32_t>(vendor.size()));
    p.insert(p.end(), vendor.begin(), vendor.end());
    put_le32(p, static_cast<uint32_t>(comments.size()));
    for (const std::string& c : comments) {
        put_le32(p, static_cast<uint32_t>(c.size()));
        p.insert(p.end(), c.begin(), c.end());
    }
    return p;
}

std::vector<uint8_t> mp4_atom(const char* type, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    put_be32(v, static_cast<uint32_t>(8 + payload.size()));
    put_str(v, type);
    v.insert(v.end(), payload.begin(), payload.end());
    return v;
}

std::vector<uint8_t> mp4_atom64(const char* type, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    put_be32(v, 1);
    put_str(v, type);
    put_be64(v, static_cast<uint64_t>(16 + payload.size()));
    v.insert(v.end(), payload.begin(), payload.end());
    return v;
}

std::vector<uint8_t> mp4_data_atom(uint32_t data_type, const std::vector<uint8_t>& value)
{
    std::vector<uint8_t> payload;
    put_be32(payload, data_type);
    put_be32(payload, 0);
    payload.insert(payload.end(), value.begin(), value.end());
    return mp4_atom("data", payload);
}

std::vector<uint8_t> mp4_text_item(const char* type, uint32_t data_type, const std::string& text)
{
    std::vector<uint8_t> value(text.begin(), text.end());
    return mp4_atom(type, mp4_data_atom(data_type, value));
}

std::vector<uint8_t> build_m4a(bool use_alac, bool large_moov)
{
    std::vector<uint8_t> ftyp_payload;
    put_str(ftyp_payload, "M4A ");
    put_be32(ftyp_payload, 0);
    put_str(ftyp_payload, "isomM4A ");
    std::vector<uint8_t> file = mp4_atom("ftyp", ftyp_payload);

    std::vector<uint8_t> mvhd(100, 0);
    for (int i = 4; i < 12; ++i) mvhd[static_cast<size_t>(i)] = 0x11; // creation/modification
    write_be32_at(mvhd, 12, 1000);
    write_be32_at(mvhd, 16, 45000);
    const std::vector<uint8_t> mvhd_atom = mp4_atom("mvhd", mvhd);

    std::vector<uint8_t> mdhd(24, 0);
    write_be32_at(mdhd, 12, 44100);
    write_be32_at(mdhd, 16, 441000); // 10 seconds
    const std::vector<uint8_t> mdhd_atom = mp4_atom("mdhd", mdhd);

    std::vector<uint8_t> hdlr(28, 0);
    std::memcpy(hdlr.data() + 8, "soun", 4);
    const std::vector<uint8_t> hdlr_atom = mp4_atom("hdlr", hdlr);

    std::vector<uint8_t> entry(6, 0); // reserved
    put_be16(entry, 1);               // data reference index
    put_be16(entry, 0); // version
    put_be16(entry, 0); // revision
    put_be32(entry, 0); // vendor
    put_be16(entry, 2); // channels
    put_be16(entry, 16);
    put_be16(entry, 0);
    put_be16(entry, 0);
    put_be32(entry, 44100u << 16);
    std::vector<uint8_t> sample_entry;
    if (use_alac) {
        std::vector<uint8_t> cfg;
        put_be32(cfg, 0);
        put_be32(cfg, 4096);
        cfg.push_back(0);
        cfg.push_back(24); // bit depth
        cfg.push_back(40);
        cfg.push_back(10);
        cfg.push_back(14);
        cfg.push_back(2); // channels
        put_be16(cfg, 255);
        put_be32(cfg, 0);
        put_be32(cfg, 900000); // average bitrate
        put_be32(cfg, 96000);  // sample rate
        std::vector<uint8_t> inner = mp4_atom("alac", cfg);
        entry.insert(entry.end(), inner.begin(), inner.end());
        sample_entry = mp4_atom("alac", entry);
    } else {
        sample_entry = mp4_atom("mp4a", entry);
    }
    std::vector<uint8_t> stsd_payload;
    put_be32(stsd_payload, 0);
    put_be32(stsd_payload, 1);
    stsd_payload.insert(stsd_payload.end(), sample_entry.begin(), sample_entry.end());
    const std::vector<uint8_t> stsd_atom = mp4_atom("stsd", stsd_payload);
    const std::vector<uint8_t> stbl_atom = mp4_atom("stbl", stsd_atom);
    const std::vector<uint8_t> minf_atom = mp4_atom("minf", stbl_atom);

    std::vector<uint8_t> mdia_payload = mdhd_atom;
    mdia_payload.insert(mdia_payload.end(), hdlr_atom.begin(), hdlr_atom.end());
    mdia_payload.insert(mdia_payload.end(), minf_atom.begin(), minf_atom.end());
    const std::vector<uint8_t> mdia_atom = mp4_atom("mdia", mdia_payload);
    const std::vector<uint8_t> trak_atom = mp4_atom("trak", mdia_atom);

    std::vector<uint8_t> ilst_payload;
    auto add_item = [&ilst_payload](const std::vector<uint8_t>& item) {
        ilst_payload.insert(ilst_payload.end(), item.begin(), item.end());
    };
    add_item(mp4_text_item("\xA9" "nam", 1, "M4A T\xC3\xADtulo"));
    add_item(mp4_text_item("\xA9" "ART", 1, "M4A Artist"));
    add_item(mp4_text_item("\xA9" "alb", 1, "M4A Album"));
    add_item(mp4_text_item("aART", 1, "M4A Album Artist"));
    add_item(mp4_text_item("\xA9" "gen", 1, "Pop"));
    add_item(mp4_text_item("\xA9" "day", 1, "2015-06-01"));
    std::vector<uint8_t> trkn_data(8, 0);
    trkn_data[2] = 0;
    trkn_data[3] = 3;
    trkn_data[5] = 10;
    add_item(mp4_atom("trkn", mp4_data_atom(0, trkn_data)));
    // A cover art item with a large payload that the parser must not read as text.
    std::vector<uint8_t> covr(64, 0x55);
    add_item(mp4_atom("covr", mp4_data_atom(13, covr)));
    const std::vector<uint8_t> ilst_atom = mp4_atom("ilst", ilst_payload);
    std::vector<uint8_t> meta_payload(4, 0);
    meta_payload.insert(meta_payload.end(), ilst_atom.begin(), ilst_atom.end());
    const std::vector<uint8_t> meta_atom = mp4_atom("meta", meta_payload);
    const std::vector<uint8_t> udta_atom = mp4_atom("udta", meta_atom);

    std::vector<uint8_t> moov_payload = mvhd_atom;
    moov_payload.insert(moov_payload.end(), trak_atom.begin(), trak_atom.end());
    moov_payload.insert(moov_payload.end(), udta_atom.begin(), udta_atom.end());
    const std::vector<uint8_t> moov_atom = large_moov ? mp4_atom64("moov", moov_payload) : mp4_atom("moov", moov_payload);
    file.insert(file.end(), moov_atom.begin(), moov_atom.end());
    const std::vector<uint8_t> mdat_atom = mp4_atom("mdat", std::vector<uint8_t>(2048, 0));
    file.insert(file.end(), mdat_atom.begin(), mdat_atom.end());
    return file;
}

const uint8_t kGuidHeader[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
const uint8_t kGuidFileProps[16] = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11, 0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
const uint8_t kGuidContentDesc[16] = {0x75, 0xB2, 0x26, 0x33, 0x66, 0x8E, 0x11, 0xCF, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
const uint8_t kGuidExtContentDesc[16] = {0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11, 0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50};

std::vector<uint8_t> asf_object(const uint8_t* guid, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v(guid, guid + 16);
    put_le64(v, static_cast<uint64_t>(24 + payload.size()));
    v.insert(v.end(), payload.begin(), payload.end());
    return v;
}

std::vector<uint8_t> build_wma()
{
    std::vector<uint8_t> fp(80, 0);
    for (int i = 0; i < 16; ++i) fp[static_cast<size_t>(i)] = static_cast<uint8_t>(i + 1);
    write_le32_at(fp, 16, 4096);
    // play duration 30.5 s in 100 ns units, preroll 500 ms -> 30.0 s.
    const uint64_t play = 305000000ull;
    for (int i = 0; i < 8; ++i) fp[40 + i] = static_cast<uint8_t>((play >> (8 * i)) & 0xFF);
    for (int i = 0; i < 8; ++i) fp[56 + i] = static_cast<uint8_t>((500ull >> (8 * i)) & 0xFF);
    const uint32_t max_bitrate = 128000;
    for (int i = 0; i < 4; ++i) fp[76 + i] = static_cast<uint8_t>((max_bitrate >> (8 * i)) & 0xFF);
    const std::vector<uint8_t> fp_obj = asf_object(kGuidFileProps, fp);

    const std::wstring title = L"WMA T\u00EDtulo";
    const std::wstring author = L"WMA Artist";
    std::vector<uint8_t> cd;
    put_le16(cd, static_cast<uint16_t>(title.size() * 2));
    put_le16(cd, static_cast<uint16_t>(author.size() * 2));
    put_le16(cd, 0);
    put_le16(cd, 0);
    put_le16(cd, 0);
    std::vector<uint8_t> title_bytes = utf16le(title, false);
    std::vector<uint8_t> author_bytes = utf16le(author, false);
    cd.insert(cd.end(), title_bytes.begin(), title_bytes.end());
    cd.insert(cd.end(), author_bytes.begin(), author_bytes.end());
    const std::vector<uint8_t> cd_obj = asf_object(kGuidContentDesc, cd);

    std::vector<uint8_t> ext;
    put_le16(ext, 5);
    auto add_str_desc = [&ext](const std::wstring& name, const std::wstring& value) {
        std::vector<uint8_t> nb = utf16le(name, false);
        put_le16(ext, static_cast<uint16_t>(nb.size()));
        ext.insert(ext.end(), nb.begin(), nb.end());
        put_le16(ext, 0); // string type
        std::vector<uint8_t> vb = utf16le(value, false);
        put_le16(ext, static_cast<uint16_t>(vb.size()));
        ext.insert(ext.end(), vb.begin(), vb.end());
    };
    add_str_desc(L"WM/AlbumTitle", L"WMA Album");
    add_str_desc(L"WM/AlbumArtist", L"WMA Album Artist");
    add_str_desc(L"WM/Genre", L"Blues");
    add_str_desc(L"WM/Year", L"2008");
    {
        std::vector<uint8_t> nb = utf16le(L"WM/TrackNumber", false);
        put_le16(ext, static_cast<uint16_t>(nb.size()));
        ext.insert(ext.end(), nb.begin(), nb.end());
        put_le16(ext, 3); // DWORD
        put_le16(ext, 4);
        put_le32(ext, 11);
    }
    const std::vector<uint8_t> ext_obj = asf_object(kGuidExtContentDesc, ext);

    const uint64_t header_size = 30 + fp_obj.size() + cd_obj.size() + ext_obj.size();
    std::vector<uint8_t> file(kGuidHeader, kGuidHeader + 16);
    put_le64(file, header_size);
    put_le32(file, 3);
    file.push_back(1);
    file.push_back(2);
    file.insert(file.end(), fp_obj.begin(), fp_obj.end());
    file.insert(file.end(), cd_obj.begin(), cd_obj.end());
    file.insert(file.end(), ext_obj.begin(), ext_obj.end());
    file.resize(file.size() + 512, 0);
    return file;
}

std::vector<uint8_t> build_adts()
{
    std::vector<uint8_t> v;
    const uint32_t frame_len = 100;
    for (int i = 0; i < 4; ++i) {
        std::vector<uint8_t> f;
        f.push_back(0xFF);
        f.push_back(0xF1); // MPEG-4, no CRC
        f.push_back(0x50); // AAC LC, 44100 Hz (index 4), channel config high bits
        f.push_back(static_cast<uint8_t>(0x80 | ((frame_len >> 11) & 3)));
        f.push_back(static_cast<uint8_t>((frame_len >> 3) & 0xFF));
        f.push_back(static_cast<uint8_t>(((frame_len & 7) << 5) | 0x1F));
        f.push_back(0xFC);
        f.resize(frame_len, 0);
        v.insert(v.end(), f.begin(), f.end());
    }
    return v;
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

void test_formatting()
{
    CHECK_EQ(format_duration(0.0), std::wstring(L"0:00"));
    CHECK_EQ(format_duration(-5.0), std::wstring(L"0:00"));
    CHECK_EQ(format_duration(3.9), std::wstring(L"0:03"));
    CHECK_EQ(format_duration(222.9), std::wstring(L"3:42"));
    CHECK_EQ(format_duration(59.99), std::wstring(L"0:59"));
    CHECK_EQ(format_duration(60.0), std::wstring(L"1:00"));
    CHECK_EQ(format_duration(3723.0), std::wstring(L"1:02:03"));
    CHECK_EQ(format_duration(36000.0), std::wstring(L"10:00:00"));
    CHECK_EQ(format_total_duration(0.0), std::wstring(L"0s"));
    CHECK_EQ(format_total_duration(42.4), std::wstring(L"42s"));
    CHECK_EQ(format_total_duration(312.0), std::wstring(L"5m 12s"));
    CHECK_EQ(format_total_duration(3720.0), std::wstring(L"1h 2m"));

    CHECK_EQ(format_number(0), std::wstring(L"0"));
    CHECK_EQ(format_number(999), std::wstring(L"999"));
    CHECK_EQ(format_number(1000), std::wstring(L"1,000"));
    CHECK_EQ(format_number(12430), std::wstring(L"12,430"));
    CHECK_EQ(format_number(1234567), std::wstring(L"1,234,567"));

    CHECK_EQ(format_file_size(0), std::wstring(L"0 B"));
    CHECK_EQ(format_file_size(512), std::wstring(L"512 B"));
    CHECK_EQ(format_file_size(1024), std::wstring(L"1.0 KB"));
    CHECK_EQ(format_file_size(1536), std::wstring(L"1.5 KB"));
    CHECK_EQ(format_file_size(4404019), std::wstring(L"4.2 MB"));
    CHECK_EQ(format_file_size(5ull * 1024 * 1024 * 1024), std::wstring(L"5.0 GB"));

    CHECK_EQ(format_bitrate(0), std::wstring(L""));
    CHECK_EQ(format_bitrate(320), std::wstring(L"320 kbps"));

    CHECK_EQ(format_sample_rate(0), std::wstring(L""));
    CHECK_EQ(format_sample_rate(8000), std::wstring(L"8 kHz"));
    CHECK_EQ(format_sample_rate(22050), std::wstring(L"22.05 kHz"));
    CHECK_EQ(format_sample_rate(44100), std::wstring(L"44.1 kHz"));
    CHECK_EQ(format_sample_rate(48000), std::wstring(L"48 kHz"));

    CHECK_EQ(format_audio_info(44100, 2, 16), std::wstring(L"44.1 kHz / Stereo / 16-bit"));
    CHECK_EQ(format_audio_info(0, 1, 0), std::wstring(L"Mono"));
    CHECK_EQ(format_audio_info(0, 6, 0), std::wstring(L"6 ch"));
    CHECK_EQ(format_audio_info(0, 0, 24), std::wstring(L"24-bit"));
    CHECK_EQ(format_audio_info(0, 0, 0), std::wstring(L""));

    CHECK_EQ(to_lower_ascii(L"AbC.MP3-\u00C9"), std::wstring(L"abc.mp3-\u00C9"));
    CHECK_EQ(trim_ws(L" \t\r\n hello \r\n"), std::wstring(L"hello"));
    CHECK_EQ(trim_ws(L" \t "), std::wstring(L""));

    // _into/_buf forms match the allocating helpers and always NUL-terminate.
    const double durations[] = {0.0, -5.0, 222.9, 3723.0, 36000.0};
    for (double d : durations) {
        const std::wstring expected = format_duration(d);
        std::wstring into = L"stale";
        format_duration_into(d, into);
        CHECK_EQ(into, expected);
        wchar_t buf[32] = L"stale";
        format_duration_buf(d, buf, 32);
        CHECK_EQ(std::wstring(buf), expected);
    }
    wchar_t dur_small[5] = L"xxxx";
    format_duration_buf(3723.0, dur_small, 5);
    CHECK_EQ(std::wstring(dur_small), std::wstring(L"1:02"));
    wchar_t dur_tiny[1] = { L'x' };
    format_duration_buf(10.0, dur_tiny, 1);
    CHECK_EQ(dur_tiny[0], L'\0');
    format_duration_buf(10.0, nullptr, 0);
    format_duration_buf(10.0, dur_small, 0);

    const uint64_t sizes[] = {0ull, 512ull, 1024ull, 1536ull, 4404019ull,
                              1536ull * 1024ull * 1024ull,
                              5ull * 1024ull * 1024ull * 1024ull,
                              1024ull * 1024ull * 1024ull * 1024ull};
    for (uint64_t b : sizes) {
        const std::wstring expected = format_file_size(b);
        std::wstring into = L"stale";
        format_file_size_into(b, into);
        CHECK_EQ(into, expected);
        wchar_t buf[32] = L"stale";
        format_file_size_buf(b, buf, 32);
        CHECK_EQ(std::wstring(buf), expected);
    }
    CHECK_EQ(format_file_size(1536ull * 1024ull * 1024ull), std::wstring(L"1.5 GB"));
    CHECK_EQ(format_file_size(5ull * 1024ull * 1024ull * 1024ull), std::wstring(L"5.0 GB"));
    CHECK_EQ(format_file_size(1024ull * 1024ull * 1024ull * 1024ull), std::wstring(L"1024.0 GB"));
    wchar_t size_small[5] = L"xxxx";
    format_file_size_buf(4404019ull, size_small, 5);
    CHECK_EQ(std::wstring(size_small), std::wstring(L"4.2 "));

    const uint32_t bitrates[] = {0u, 1u, 320u, 1411u};
    for (uint32_t k : bitrates) {
        const std::wstring expected = format_bitrate(k);
        std::wstring into = L"stale";
        format_bitrate_into(k, into);
        CHECK_EQ(into, expected);
        wchar_t buf[32] = L"stale";
        format_bitrate_buf(k, buf, 32);
        CHECK_EQ(std::wstring(buf), expected);
    }
    wchar_t br_small[4] = L"xxx";
    format_bitrate_buf(320u, br_small, 4);
    CHECK_EQ(std::wstring(br_small), std::wstring(L"320"));

    CHECK_EQ(format_extension_upper(L"flac", L"C:\\a.mp3"), std::wstring(L"FLAC"));
    CHECK_EQ(format_extension_upper(L"", L"C:\\dir.v1\\song.flac"), std::wstring(L"FLAC"));
    CHECK_EQ(format_extension_upper(L"", L"C:\\dir.v1\\noext"), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L"C:\\dir.v1\\"), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L"trailing."), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L""), std::wstring(L""));
    CHECK_EQ(format_extension_upper(L"", L".mp3"), std::wstring(L"MP3"));
    std::wstring ext_into = L"stale";
    format_extension_upper_into(L"", L"C:/Music/song.Mp3", ext_into);
    CHECK_EQ(ext_into, std::wstring(L"MP3"));
    wchar_t ext_buf[16] = L"stale";
    format_extension_upper_buf(L"ogg", L"ignored.mp3", ext_buf, 16);
    CHECK_EQ(std::wstring(ext_buf), std::wstring(L"OGG"));
    wchar_t ext_small[4] = L"xxx";
    format_extension_upper_buf(L"flac", L"", ext_small, 4);
    CHECK_EQ(std::wstring(ext_small), std::wstring(L"FLA"));
}

void test_track_display()
{
    Track t;
    CHECK_EQ(track_display_title(t), std::wstring(L""));
    t.path = L"C:\\Music\\My Song.mp3";
    CHECK_EQ(track_display_title(t), std::wstring(L"My Song"));
    t.title = L"Tagged";
    CHECK_EQ(track_display_title(t), std::wstring(L"Tagged"));
    CHECK_EQ(track_display_artist(t), std::wstring(L"Unknown Artist"));
    t.album_artist = L"Various";
    CHECK_EQ(track_display_artist(t), std::wstring(L"Various"));
    t.artist = L"Real";
    CHECK_EQ(track_display_artist(t), std::wstring(L"Real"));
    CHECK_EQ(track_display_album(t), std::wstring(L"Unknown Album"));
    t.album = L"Disc";
    CHECK_EQ(track_display_album(t), std::wstring(L"Disc"));

    Track t2;
    t2.path = L"C:\\a.b\\noext";
    CHECK_EQ(track_display_title(t2), std::wstring(L"noext"));
    t2.path = L"C:\\a.b\\file.name.flac";
    CHECK_EQ(track_display_title(t2), std::wstring(L"file.name"));
    t2.title = L"   ";
    CHECK_EQ(track_display_title(t2), std::wstring(L"file.name"));

    CHECK_EQ(std::wstring(kUnknownArtist), std::wstring(L"Unknown Artist"));
    CHECK_EQ(std::wstring(kUnknownAlbum), std::wstring(L"Unknown Album"));

    // Whitespace-only tags behave like empty tags.
    Track blank;
    blank.path = L"C:\\Music\\Clip.mp3";
    blank.title = L" \t\r\n ";
    blank.artist = L"   ";
    blank.album_artist = L"\t\n";
    blank.album = L" \r ";
    CHECK_EQ(track_display_title(blank), std::wstring(L"Clip"));
    CHECK_EQ(track_display_artist(blank), std::wstring(kUnknownArtist));
    CHECK_EQ(track_display_album(blank), std::wstring(kUnknownAlbum));
    blank.album_artist = L"Fallback Artist";
    CHECK_EQ(track_display_artist(blank), std::wstring(L"Fallback Artist"));
    blank.artist = L"Primary";
    CHECK_EQ(track_display_artist(blank), std::wstring(L"Primary"));

    CHECK_EQ(track_path_stem(L"C:\\a.b\\noext"), std::wstring(L"noext"));
    CHECK_EQ(track_path_stem(L"C:\\a.b\\file.name.flac"), std::wstring(L"file.name"));
    CHECK_EQ(track_path_stem(L"C:\\Music\\song.mp3"), std::wstring(L"song"));
    CHECK_EQ(track_path_stem(L"C:/Music/song.ogg"), std::wstring(L"song"));
    CHECK_EQ(track_path_stem(L"C:\\Music\\dir\\"), std::wstring(L"dir"));
    CHECK_EQ(track_path_stem(L"C:\\Music\\.hidden"), std::wstring(L".hidden"));
    CHECK_EQ(track_path_stem(L""), std::wstring(L""));
}

void test_track_queue_display()
{
    // Local untagged: subtitle and album stay empty (never "Unknown ..."),
    // so the queue row can center the title; duration formats normally.
    Track local;
    local.path = L"C:\\Music\\Clip.mp3";
    local.duration_sec = 125.0;
    CHECK_EQ(track_queue_subtitle(local), std::wstring(L""));
    CHECK_EQ(track_queue_album(local), std::wstring(L""));
    CHECK_EQ(track_queue_duration_text(local), std::wstring(L"2:05"));
    CHECK(!track_path_is_stream(local.path));
    CHECK(!track_path_is_radio(local.path));

    local.artist = L"Real Artist";
    local.album = L"Real Album";
    CHECK_EQ(track_queue_subtitle(local), std::wstring(L"Real Artist"));
    CHECK_EQ(track_queue_album(local), std::wstring(L"Real Album"));

    // album_artist fills the subtitle when artist is missing.
    Track va;
    va.path = L"C:\\Music\\va.mp3";
    va.album_artist = L"Various";
    CHECK_EQ(track_queue_subtitle(va), std::wstring(L"Various"));

    // Whitespace-only and literal fallback labels count as missing.
    Track blank;
    blank.path = L"C:\\Music\\b.mp3";
    blank.artist = L"  ";
    blank.album = L"Unknown Album";
    CHECK_EQ(track_queue_subtitle(blank), std::wstring(L""));
    CHECK_EQ(track_queue_album(blank), std::wstring(L""));
    blank.artist = L"unknown artist";
    CHECK_EQ(track_queue_subtitle(blank), std::wstring(L""));

    // Radio: subtitle is the stream format (upper-case), else "Radio";
    // the duration text is LIVE regardless of the zero duration.
    Track radio;
    radio.path = L"http://stream.example.com/live";
    radio.title = L"Some Station";
    radio.format_ext = L"aac";
    CHECK(track_path_is_radio(radio.path));
    CHECK(track_path_is_stream(radio.path));
    CHECK_EQ(track_queue_subtitle(radio), std::wstring(L"AAC"));
    CHECK_EQ(track_queue_album(radio), std::wstring(L""));
    CHECK_EQ(track_queue_duration_text(radio), std::wstring(L"LIVE"));
    radio.format_ext = L"";
    CHECK_EQ(track_queue_subtitle(radio), std::wstring(L"Radio"));
    radio.path = L"HTTPS://stream.example.com/live";
    CHECK(track_path_is_radio(radio.path));

    // YouTube: a stream (no group header rule applies in core/track), the
    // channel is the subtitle, and the synthetic playlist album is kept
    // as-is for the Player "From:" line. Missing channel stays empty.
    Track yt;
    yt.path = L"youtube:abc123";
    yt.artist = L"Some Channel";
    yt.album = L"Some Playlist";
    yt.duration_sec = 200.0;
    CHECK(track_path_is_stream(yt.path));
    CHECK(!track_path_is_radio(yt.path));
    CHECK_EQ(track_queue_subtitle(yt), std::wstring(L"Some Channel"));
    CHECK_EQ(track_queue_album(yt), std::wstring(L"Some Playlist"));
    CHECK_EQ(track_queue_duration_text(yt), std::wstring(L"3:20"));
    yt.artist = L"";
    CHECK_EQ(track_queue_subtitle(yt), std::wstring(L""));
}

void test_settings()
{
    AppSettings def;
    CHECK(def.close_to_tray);
    CHECK_EQ(def.volume, 80);
    CHECK(!def.shuffle);
    CHECK_EQ(def.repeat_mode, 0);
    CHECK_EQ(def.sort_column, 0);
    CHECK(!def.sort_descending);
    CHECK_EQ(def.window_x, -32000);
    CHECK_EQ(def.window_y, -32000);
    CHECK_EQ(def.window_w, 1120);
    CHECK_EQ(def.window_h, 720);
    CHECK_EQ(def.library_roots.size(), static_cast<size_t>(0));

    AppSettings s;
    s.close_to_tray = false;
    s.volume = 55;
    s.shuffle = true;
    s.repeat_mode = 2;
    s.sort_column = 4;
    s.sort_descending = true;
    s.window_x = 120;
    s.window_y = 80;
    s.window_w = 1400;
    s.window_h = 900;
    s.library_roots = {L"C:\\M\u00FAsica\\\u00DCn\u00EFcode \u97F3\u697D", L"D:\\Library\\Rock & Roll"};
    s.zoom_percent = 105;
    s.shortcut_desktop = false;
    s.tray_quick_panel = false;
    s.library_column_widths = {40, 260, 180, 170, 60, 58, 74, 72, 250};
    s.explorer_column_widths = {220, 200, 180, 170, 60, 58, 74, 72};
    s.playlist_column_widths = {40, 260, 180, 170, 60, 60};
    s.sidebar_width = 300;
    s.playlist_sidebar_width = 350;
    s.sort_numbered_first = false;
    s.youtube_song_search_visible_columns = 0x7u;
    s.youtube_song_search_column_widths = {40, 240, 150, 60, 58, 56, 72, 72, 200};
    s.saved_playlist_order = {L"Road Trip", L"Liked Songs", L"Jazz"};
    s.saved_playlist_sorts = { { L"Road Trip", 2, true }, { L"Jazz", 4, false } };
    const std::wstring ini = settings_to_ini(s);
    CHECK(ini.find(L"root=C:\\M\u00FAsica") != std::wstring::npos);
    const AppSettings back = settings_from_ini(ini);
    CHECK_EQ(back.close_to_tray, s.close_to_tray);
    CHECK_EQ(back.volume, s.volume);
    CHECK_EQ(back.shuffle, s.shuffle);
    CHECK_EQ(back.repeat_mode, s.repeat_mode);
    CHECK_EQ(back.sort_column, s.sort_column);
    CHECK_EQ(back.sort_descending, s.sort_descending);
    CHECK_EQ(back.window_x, s.window_x);
    CHECK_EQ(back.window_y, s.window_y);
    CHECK_EQ(back.window_w, s.window_w);
    CHECK_EQ(back.window_h, s.window_h);
    CHECK_EQ(back.zoom_percent, 105);
    CHECK(back.shortcut_start_menu);
    CHECK(!back.shortcut_desktop);
    CHECK(!back.tray_quick_panel);
    CHECK(AppSettings{}.tray_quick_panel);
    CHECK(!settings_from_ini(L"tray_quick_panel=0\n").tray_quick_panel);
    CHECK(settings_from_ini(L"tray_quick_panel=junk\n").tray_quick_panel);
    CHECK(back.library_column_widths == s.library_column_widths);
    CHECK(back.explorer_column_widths == s.explorer_column_widths);
    CHECK(back.playlist_column_widths == s.playlist_column_widths);
    CHECK_EQ(back.youtube_song_search_visible_columns, uint32_t{0x7});
    CHECK(back.youtube_song_search_column_widths == s.youtube_song_search_column_widths);
    CHECK(back.saved_playlist_order == s.saved_playlist_order);
    CHECK_EQ(back.saved_playlist_sorts.size(), static_cast<size_t>(2));
    CHECK(back.saved_playlist_sorts.size() == 2 &&
          back.saved_playlist_sorts[0].name == L"Road Trip" &&
          back.saved_playlist_sorts[0].column == 2 &&
          back.saved_playlist_sorts[0].descending &&
          back.saved_playlist_sorts[1].name == L"Jazz" &&
          back.saved_playlist_sorts[1].column == 4 &&
          !back.saved_playlist_sorts[1].descending);
    CHECK_EQ(AppSettings{}.youtube_song_search_visible_columns, kYouTubeSongSearchColumnsDefault);
    CHECK_EQ(settings_from_ini(L"youtube_song_search_visible_columns=256\n")
                 .youtube_song_search_visible_columns,
             kYouTubeSongSearchColumnsDefault);
    CHECK_EQ(back.sidebar_width, 300);
    CHECK_EQ(back.playlist_sidebar_width, 350);
    CHECK(!back.sort_numbered_first);
    CHECK(AppSettings{}.sort_numbered_first);
    CHECK(!settings_from_ini(L"sort_numbered_first=0\n").sort_numbered_first);
    CHECK(settings_from_ini(L"sort_numbered_first=junk\n").sort_numbered_first);
    CHECK(back.library_roots == s.library_roots);
    CHECK_EQ(AppSettings{}.sidebar_width, kSidebarWidthDefault);
    CHECK_EQ(AppSettings{}.playlist_sidebar_width, kPlaylistWidthDefault);
    CHECK_EQ(settings_from_ini(L"sidebar_width=50\n").sidebar_width, kSidebarWidthMin);
    CHECK_EQ(settings_from_ini(L"sidebar_width=900\n").sidebar_width, kSidebarWidthMax);
    CHECK_EQ(settings_from_ini(L"sidebar_width=abc\n").sidebar_width, kSidebarWidthDefault);
    CHECK_EQ(settings_from_ini(L"playlist_sidebar_width=50\n").playlist_sidebar_width,
             kPlaylistWidthMin);
    CHECK_EQ(settings_from_ini(L"playlist_sidebar_width=900\n").playlist_sidebar_width,
             kPlaylistWidthMax);
    CHECK_EQ(settings_from_ini(L"playlist_sidebar_width=abc\n").playlist_sidebar_width,
             kPlaylistWidthDefault);
    CHECK(settings_from_ini(L"library_column_widths=40, 260, 180\n").library_column_widths.size() ==
          static_cast<size_t>(3));
    CHECK(settings_from_ini(L"library_column_widths=40,abc\n").library_column_widths.empty());
    CHECK(settings_from_ini(L"playlist_column_widths=5,5000\n").playlist_column_widths[0] == 20);
    CHECK(settings_from_ini(L"playlist_column_widths=5,5000\n").playlist_column_widths[1] == 2000);
    CHECK(AppSettings{}.library_column_widths.empty());

    const std::wstring text = L"\uFEFFvolume = 150\r\n"
                              L"repeat_mode=9\r\n"
                              L"sort_column=99\r\n"
                              L"window_w=100\r\n"
                              L"window_h=50\r\n"
                              L"unknown_key=foo\r\n"
                              L"shuffle=maybe\r\n"
                              L"window_x=abc\r\n"
                              L"window_y=12\r\n"
                              L"  root = \r\n"
                              L"root= C:\\Music \r\n"
                              L"# comment\r\n"
                              L"; comment\r\n"
                              L"close_to_tray=0\r\n";
    const AppSettings c = settings_from_ini(text);
    CHECK_EQ(c.volume, 100);
    CHECK_EQ(c.repeat_mode, 2);
    CHECK_EQ(c.sort_column, 5);
    CHECK_EQ(c.window_w, 640);
    CHECK_EQ(c.window_h, 480);
    CHECK_EQ(c.shuffle, false);
    CHECK_EQ(c.window_x, -32000);
    CHECK_EQ(c.window_y, 12);
    CHECK_EQ(c.close_to_tray, false);
    CHECK_EQ(c.sort_descending, false);
    CHECK_EQ(c.library_roots.size(), static_cast<size_t>(1));
    CHECK_EQ(c.library_roots[0], std::wstring(L"C:\\Music"));

    const std::wstring text2 = L"volume=-4\nvolume=abc\nrepeat_mode=-1\nsort_column=-2\nwindow_w=5000\n";
    const AppSettings c2 = settings_from_ini(text2);
    CHECK_EQ(c2.volume, 80);
    CHECK_EQ(c2.repeat_mode, 0);
    CHECK_EQ(c2.sort_column, 0);
    CHECK_EQ(c2.window_w, 5000);
    CHECK_EQ(c2.window_h, 720);

    const AppSettings c3 = settings_from_ini(L"volume=-4\n");
    CHECK_EQ(c3.volume, 0);
    const AppSettings c4 = settings_from_ini(L"");
    CHECK_EQ(c4.volume, 80);
    CHECK_EQ(c4.window_w, 1120);
    CHECK_EQ(volume_after_wheel_delta(50, 120), 55);
    CHECK_EQ(volume_after_wheel_delta(50, -120), 45);
    CHECK_EQ(volume_after_wheel_delta(50, 1), 55);
    CHECK_EQ(volume_after_wheel_delta(98, 120), 100);
    CHECK_EQ(volume_after_wheel_delta(2, -120), 0);
    CHECK_EQ(volume_after_wheel_delta(50, 0), 50);

    CHECK(def.shortcut_start_menu);
    CHECK(def.shortcut_desktop);
    CHECK(settings_from_ini(L"").shortcut_start_menu);
    CHECK(settings_from_ini(L"").shortcut_desktop);
    CHECK(!settings_from_ini(L"shortcut_start_menu=0\nshortcut_desktop=0\n").shortcut_start_menu);
    CHECK(!settings_from_ini(L"shortcut_start_menu=0\nshortcut_desktop=0\n").shortcut_desktop);
    CHECK_EQ(settings_from_ini(L"zoom_percent=200\n").zoom_percent, 110);
    CHECK_EQ(settings_from_ini(L"zoom_percent=10\n").zoom_percent, 90);
    CHECK_EQ(settings_from_ini(L"zoom_percent=110\n").zoom_percent, 110);
    CHECK_EQ(settings_from_ini(L"font_scale=0\n").zoom_percent, 95);
    CHECK_EQ(settings_from_ini(L"font_scale=1\n").zoom_percent, 100);
    CHECK_EQ(settings_from_ini(L"font_scale=2\n").zoom_percent, 105);
    CHECK_EQ(settings_from_ini(L"font_scale=2\nzoom_percent=105\n").zoom_percent, 105);
    CHECK_EQ(AppSettings{}.zoom_percent, 100);
    CHECK(!AppSettings{}.autoplay_youtube);
    CHECK(settings_from_ini(L"autoplay_youtube=1\n").autoplay_youtube);
    CHECK(!settings_from_ini(L"autoplay_youtube=0\n").autoplay_youtube);
    CHECK(!settings_from_ini(L"autoplay_youtube=junk\n").autoplay_youtube);
    CHECK(!AppSettings{}.autoplay_collapsed);
    CHECK(settings_from_ini(L"autoplay_collapsed=1\n").autoplay_collapsed);
    CHECK(!settings_from_ini(L"autoplay_collapsed=0\n").autoplay_collapsed);
    CHECK(!AppSettings{}.recommend_custom_balance);
    CHECK(settings_from_ini(L"recommend_custom_balance=1\n").recommend_custom_balance);
    CHECK_EQ(AppSettings{}.recommend_subgenre_pct, 70);
    CHECK_EQ(settings_from_ini(L"recommend_subgenre_pct=40\n").recommend_subgenre_pct, 40);
    CHECK_EQ(settings_from_ini(L"recommend_subgenre_pct=150\n").recommend_subgenre_pct, 100);
    CHECK_EQ(settings_from_ini(L"recommend_subgenre_pct=junk\n").recommend_subgenre_pct, 70);

    // Search history: push order, dedupe, cap and INI round-trip.
    {
        std::vector<std::wstring> history;
        push_last_search(history, L"papa roach");
        push_last_search(history, L"linkin park");
        CHECK_EQ(history.size(), size_t{2});
        CHECK_EQ(history[0], std::wstring(L"linkin park"));
        // Re-searching moves to front and keeps the latest casing.
        push_last_search(history, L"Papa Roach");
        CHECK_EQ(history.size(), size_t{2});
        CHECK_EQ(history[0], std::wstring(L"Papa Roach"));
        CHECK_EQ(find_last_search(history, L"LINKIN PARK"), 1);
        CHECK_EQ(find_last_search(history, L"absent"), -1);
        push_last_search(history, L"  \t ");
        CHECK_EQ(history.size(), size_t{2});
        for (int i = 0; i < 12; ++i)
            push_last_search(history, L"q" + std::to_wstring(i));
        CHECK_EQ(history.size(), kLastSearchLimit);
        CHECK_EQ(history[0], std::wstring(L"q11"));
        CHECK_EQ(find_last_search(history, L"papa roach"), -1); // evicted

        AppSettings with_history;
        with_history.youtube_last_song_searches = { L"papa roach", L"linkin park" };
        with_history.youtube_last_playlist_searches = { L"papa roach" };
        with_history.radio_last_searches = { L"jazz" };
        const AppSettings round = settings_from_ini(settings_to_ini(with_history));
        CHECK(round.youtube_last_song_searches == with_history.youtube_last_song_searches);
        CHECK(round.youtube_last_playlist_searches ==
              with_history.youtube_last_playlist_searches);
        CHECK(round.radio_last_searches == with_history.radio_last_searches);
        // Listening history: newest first, dedupe, cap and INI round-trip.
        {
            std::vector<std::wstring> listen;
            CHECK(push_youtube_listen_history(listen, L"vid1", 1700000001));
            CHECK(push_youtube_listen_history(listen, L"vid2", 1700000002));
            CHECK_EQ(listen.size(), size_t{2});
            CHECK_EQ(youtube_listen_id_of(listen[0]), std::wstring(L"vid2"));
            CHECK(push_youtube_listen_history(listen, L"vid1", 1700000003));
            CHECK_EQ(listen.size(), size_t{2});
            CHECK_EQ(youtube_listen_id_of(listen[0]), std::wstring(L"vid1"));
            CHECK(!push_youtube_listen_history(listen, L"  ", 1700000004));
            for (int i = 0; i < 40; ++i)
                push_youtube_listen_history(listen, L"v" + std::to_wstring(i), 1800000000 + i);
            CHECK_EQ(listen.size(), kListenHistoryLimit);
            std::vector<std::wstring> meta;
            CHECK(push_youtube_listen_history(meta, L"vidMeta", 1700000100, L"Korn",
                                              L"Freak on a Leash"));
            CHECK_EQ(youtube_listen_id_of(meta[0]), std::wstring(L"vidMeta"));
            CHECK_EQ(youtube_listen_ts_of(meta[0]), 1700000100LL);
            CHECK_EQ(youtube_listen_artist_of(meta[0]), std::wstring(L"Korn"));
            CHECK_EQ(youtube_listen_title_of(meta[0]), std::wstring(L"Freak on a Leash"));
            CHECK_EQ(youtube_listen_id_of(L"legacyid\t1700000001"), std::wstring(L"legacyid"));
            CHECK_EQ(youtube_listen_ts_of(L"legacyid\t1700000001"), 1700000001LL);
            CHECK(youtube_listen_artist_of(L"legacyid\t1700000001").empty());
            std::vector<std::wstring> enrich = { L"legacyfront\t1700000001" };
            CHECK(push_youtube_listen_history(enrich, L"legacyfront", 1800000000, L"Korn",
                                              L"Blind"));
            CHECK_EQ(youtube_listen_ts_of(enrich[0]), 1700000001LL);
            CHECK_EQ(youtube_listen_artist_of(enrich[0]), std::wstring(L"Korn"));
            CHECK_EQ(youtube_listen_title_of(enrich[0]), std::wstring(L"Blind"));
            CHECK(!push_youtube_listen_history(meta, L"vidMeta", 1700000200));
            CHECK_EQ(youtube_listen_artist_of(meta[0]), std::wstring(L"Korn"));
            AppSettings with_listen;
            with_listen.youtube_listen_history = listen;
            with_listen.youtube_home_seed = L"v39";
            const AppSettings listen_round = settings_from_ini(settings_to_ini(with_listen));
            CHECK(listen_round.youtube_listen_history == with_listen.youtube_listen_history);
            CHECK_EQ(listen_round.youtube_home_seed, std::wstring(L"v39"));
            with_listen.youtube_listen_history = meta;
            const AppSettings meta_round = settings_from_ini(settings_to_ini(with_listen));
            CHECK(meta_round.youtube_listen_history == meta);
        }
        // Local listening history: artist/title only (portable), dedupe, cap.
        {
            std::vector<std::wstring> local;
            CHECK(push_local_listen_history(local, L"Korn", L"Freak on a Leash", 1700000001));
            CHECK(push_local_listen_history(local, L"Korn", L"Blind", 1700000002));
            CHECK(!push_local_listen_history(local, L"KORN", L"blind", 1700000003));
            CHECK_EQ(local.size(), size_t{2});
            CHECK_EQ(local_listen_query_of(local[0]), std::wstring(L"Korn Blind"));
            CHECK_EQ(local_listen_artist_of(local[0]), std::wstring(L"Korn"));
            CHECK_EQ(local_listen_title_of(local[0]), std::wstring(L"Blind"));
            CHECK_EQ(local_listen_ts_of(local[0]), 1700000002LL);
            CHECK(local_listen_query_of(L"no tab").empty());
            CHECK(!push_local_listen_history(local, L"Korn", L"  ", 1700000004));
            CHECK(push_local_listen_history(local, L"", L"Title Only", 1700000005));
            CHECK_EQ(local_listen_query_of(local[0]), std::wstring(L"Title Only"));
            for (int i = 0; i < 40; ++i)
                push_local_listen_history(local, L"Artist", L"Track " + std::to_wstring(i),
                                          1800000000 + i);
            CHECK_EQ(local.size(), kListenHistoryLimit);
            AppSettings with_local;
            with_local.local_listen_history = local;
            const AppSettings local_round = settings_from_ini(settings_to_ini(with_local));
            CHECK(local_round.local_listen_history == with_local.local_listen_history);
        }
        {
            AppSettings with_history;
            with_history.playback_history = {
                L"0\tC:\\Music\\a.flac\tSong A\tArtist A\tAlbum A\tflac\t213.5",
                L"1\thttps://stream.example/a.mp3\tRadio A\t\t\tmp3\t0",
            };
            const AppSettings history_round =
                settings_from_ini(settings_to_ini(with_history));
            CHECK(history_round.playback_history == with_history.playback_history);
            with_history.youtube_egress_state = { L"s:\t1799999999\t1\t1" };
            const AppSettings egress_round =
                settings_from_ini(settings_to_ini(with_history));
            CHECK(egress_round.youtube_egress_state == with_history.youtube_egress_state);
        }
        AppSettings with_radio;
        with_radio.user_radios = {
            UserRadio{ L"Jazz FM", L"https://stream.example/jazz", L"mp3",
                       L"https://img.example/jazz.png", L"https://jazz.example/" },
            UserRadio{ L"Old FM", L"https://stream.example/old", L"aac", L"" },
        };
        const AppSettings radio_round = settings_from_ini(settings_to_ini(with_radio));
        CHECK_EQ(radio_round.user_radios.size(), size_t{2});
        CHECK_EQ(radio_round.user_radios[0].favicon,
                 std::wstring(L"https://img.example/jazz.png"));
        CHECK_EQ(radio_round.user_radios[0].homepage, std::wstring(L"https://jazz.example/"));
        CHECK(radio_round.user_radios[1].favicon.empty());
        CHECK(radio_round.user_radios[1].homepage.empty());
        CHECK_EQ(radio_round.user_radios[1].format, std::wstring(L"aac"));
        CHECK_EQ(settings_from_ini(L"radio=mp3\tLegacy FM\thttps://stream.example/legacy\n")
                     .user_radios.size(),
                 size_t{1});
        // Renamed entries: label<tab>query storage, legacy plain entries,
        // query-based find/push, INI round-trip, removal.
        {
            std::vector<std::wstring> entries;
            push_last_search(entries, L"papa roach");
            CHECK(rename_last_search_entry(entries, 0, L"PRS!"));
            CHECK_EQ(entries[0], std::wstring(L"PRS!\tpapa roach"));
            CHECK_EQ(last_search_label_of(entries[0]), std::wstring(L"PRS!"));
            CHECK_EQ(last_search_query_of(entries[0]), std::wstring(L"papa roach"));
            CHECK_EQ(find_last_search(entries, L"PAPA ROACH"), 0);
            // Renaming back to the query stores the plain legacy form.
            CHECK(rename_last_search_entry(entries, 0, L"Papa Roach"));
            CHECK_EQ(entries[0], std::wstring(L"papa roach"));
            // A fresh search keeps a custom label.
            CHECK(rename_last_search_entry(entries, 0, L"PRS!"));
            push_last_search(entries, L"linkin park");
            push_last_search(entries, L"PAPA ROACH");
            CHECK_EQ(entries[0], std::wstring(L"PRS!\tPAPA ROACH"));
            CHECK_EQ(last_search_label_of(L"plain"), std::wstring(L"plain"));
            CHECK_EQ(last_search_query_of(L"plain"), std::wstring(L"plain"));
            CHECK(!rename_last_search_entry(entries, 9, L"x"));
            CHECK(!rename_last_search_entry(entries, 0, L"  \t "));
            CHECK(remove_last_search_entry(entries, 0));
            CHECK(!remove_last_search_entry(entries, 9));
            AppSettings renamed;
            renamed.radio_last_searches = { L"Jazz FM\tjazz", L"rock" };
            const AppSettings renamed_round =
                settings_from_ini(settings_to_ini(renamed));
            CHECK(renamed_round.radio_last_searches == renamed.radio_last_searches);
        }
        // Timestamped entries: parse, stamp on push, rename keeps the
        // stamp, merged order newest-first with the legacy tail last.
        {
            std::vector<std::wstring> stamped;
            push_last_search(stamped, L"alpha", 1700000000LL);
            push_last_search(stamped, L"beta", 1700000100LL);
            CHECK_EQ(stamped[0], std::wstring(L"beta\t1700000100"));
            CHECK_EQ(last_search_ts_of(stamped[0]), 1700000100LL);
            CHECK_EQ(last_search_query_of(stamped[0]), std::wstring(L"beta"));
            CHECK(rename_last_search_entry(stamped, 0, L"B!"));
            CHECK_EQ(stamped[0], std::wstring(L"B!\tbeta\t1700000100"));
            CHECK_EQ(last_search_label_of(stamped[0]), std::wstring(L"B!"));
            // Re-push restamps and keeps the label; unstamped push keeps ts.
            push_last_search(stamped, L"BETA", 1700000200LL);
            CHECK_EQ(stamped[0], std::wstring(L"B!\tBETA\t1700000200"));
            push_last_search(stamped, L"gamma");
            CHECK_EQ(last_search_ts_of(stamped[0]), 0LL);
            CHECK_EQ(find_last_search(stamped, L"beta"), 1);
            // Short digit runs are query text, never timestamps.
            CHECK_EQ(last_search_ts_of(L"label\t12345"), 0LL);
            CHECK_EQ(last_search_query_of(L"label\t12345"), std::wstring(L"12345"));

            const std::vector<std::wstring> songs = {
                L"old song 1", L"new song\t1700000300", L"old song 2",
            };
            const std::vector<std::wstring> playlists = {
                L"mid list\t1700000200", L"old list",
            };
            const std::vector<RecentSearchItem> merged =
                merge_recent_searches(songs, 0, playlists, 1, 5);
            CHECK_EQ(merged.size(), size_t{5});
            CHECK_EQ(merged[0].source, 0);
            CHECK_EQ(merged[0].index, size_t{1}); // newest stamped first
            CHECK_EQ(merged[1].source, 1);
            CHECK_EQ(merged[1].index, size_t{0});
            CHECK_EQ(merged[2].source, 0); // legacy tail: songs in order
            CHECK_EQ(merged[2].index, size_t{0});
            CHECK_EQ(merged[3].index, size_t{2});
            CHECK_EQ(merged[4].source, 1);
            CHECK_EQ(merged[4].index, size_t{1});
            CHECK_EQ(merge_recent_searches(songs, 0, playlists, 1, 2).size(),
                     size_t{2});
            // Stamped entries round-trip through INI untouched.
            AppSettings with_ts;
            with_ts.youtube_last_song_searches = stamped;
            CHECK(settings_from_ini(settings_to_ini(with_ts))
                      .youtube_last_song_searches == stamped);
        }
        // Parse caps each list at the limit.
        std::wstring many;
        for (int i = 0; i < 15; ++i)
            many += L"radio_last_search=q" + std::to_wstring(i) + L"\n";
        CHECK_EQ(settings_from_ini(many).radio_last_searches.size(), kLastSearchLimit);
        // Tab memory: kind -> owning tab, and the restore decision for
        // every transition shape (remembered view wins, then a queue
        // whose origin is this tab, else the tab default).
        CHECK_EQ(tab_index_for_kind(TabViewKind::AllTracks), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::Folder), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::SavedPlaylist), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::SmartGroup), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::SmartList), 0);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioCatalog), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioUser), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioGroup), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::RadioSearch), 1);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTPlaylist), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTPreview), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTSongsSearch), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::YTPlaylistsSearch), 2);
        CHECK_EQ(tab_index_for_kind(TabViewKind::Recommended), 2);
        CHECK(decide_tab_restore(true, true, 2, 2) == TabRestoreAction::RestoreMemory);
        CHECK(decide_tab_restore(true, false, 0, 1) == TabRestoreAction::RestoreMemory);
        CHECK(decide_tab_restore(false, true, 2, 2) ==
              TabRestoreAction::OpenQueueOrigin);
        CHECK(decide_tab_restore(false, true, 2, 0) == TabRestoreAction::DefaultView);
        CHECK(decide_tab_restore(false, true, 1, 2) == TabRestoreAction::DefaultView);
        CHECK(decide_tab_restore(false, false, 0, 0) == TabRestoreAction::DefaultView);
        // History equality: kind+key fields, explorer location counts,
        // collection lists keyed by kind+param.
        {
            TabViewMemory a;
            a.kind = TabViewKind::YTPlaylist;
            a.playlist_index = 3;
            TabViewMemory b = a;
            CHECK(tab_view_equal(a, b));
            b.playlist_index = 4;
            CHECK(!tab_view_equal(a, b));
            b = a;
            b.explorer_folder = L"C:\\music\\sub";
            CHECK(!tab_view_equal(a, b));
            TabViewMemory list_a;
            list_a.kind = TabViewKind::CollectionList;
            list_a.collection_kind = static_cast<int>(CollectionKind::FavGroupPlaylists);
            list_a.collection_param = 3;
            TabViewMemory list_b = list_a;
            CHECK(tab_view_equal(list_a, list_b));
            list_b.collection_param = 4;
            CHECK(!tab_view_equal(list_a, list_b));
            CHECK_EQ(tab_index_for_kind(TabViewKind::CollectionList,
                                         static_cast<int>(CollectionKind::RadioCountries)),
                     1);
            CHECK_EQ(tab_index_for_kind(TabViewKind::CollectionList,
                                         static_cast<int>(CollectionKind::LocalSavedPlaylists)),
                     0);
            CHECK_EQ(tab_index_for_kind(TabViewKind::CollectionList,
                                         static_cast<int>(CollectionKind::RecentYT)),
                     2);
            TabViewMemory preview_a;
            preview_a.kind = TabViewKind::YTPreview;
            preview_a.preview_playlist.title = L"Mix";
            preview_a.preview_playlist.entries.push_back(
                YouTubeEntry{ L"vid1", L"", L"", 0.0 });
            TabViewMemory preview_b = preview_a;
            CHECK(tab_view_equal(preview_a, preview_b));
            preview_b.preview_playlist.entries.front().id = L"other";
            CHECK(!tab_view_equal(preview_a, preview_b));
        }
        CHECK_EQ(AppSettings{}.cue_import_mode, 1);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=0\n").cue_import_mode, 0);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=2\n").cue_import_mode, 2);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=9\n").cue_import_mode, 2);
        CHECK_EQ(settings_from_ini(L"cue_import_mode=junk\n").cue_import_mode, 1);
    }
}

void test_scan()
{
    CHECK_EQ(extension_of(L"C:\\a.b\\song.MP3"), std::wstring(L"mp3"));
    CHECK_EQ(extension_of(L"C:\\dir.with.dot\\noext"), std::wstring(L""));
    CHECK_EQ(extension_of(L"archive.tar.FLAC"), std::wstring(L"flac"));
    CHECK_EQ(extension_of(L"C:\\dir.with.dot\\"), std::wstring(L""));
    CHECK_EQ(extension_of(L"trailing."), std::wstring(L""));
    CHECK_EQ(extension_of(L""), std::wstring(L""));
    CHECK_EQ(extension_of(L".mp3"), std::wstring(L"mp3"));

    static const wchar_t* const kSupported[] = {L"mp3", L"wav", L"flac", L"aac", L"m4a", L"mp4", L"m4b",
                                                L"wma", L"mp2", L"ogg", L"oga", L"aif", L"aiff", L"opus"};
    for (const wchar_t* ext : kSupported) {
        CHECK(is_supported_audio_ext(ext));
    }
    CHECK(!is_supported_audio_ext(L"wv"));
    CHECK(!is_supported_audio_ext(L"txt"));
    CHECK(!is_supported_audio_ext(L""));
    CHECK(is_supported_audio_ext(L"MP3"));

    const fs::path dir = make_test_dir(L"scan");
    const fs::path root = dir / L"root";
    std::error_code ec;
    fs::create_directories(root / L"sub" / L"deep", ec);
    CHECK(write_bytes(root / L"b.MP3", {1}));
    CHECK(write_bytes(root / L"a.flac", {1}));
    CHECK(write_bytes(root / L"notes.txt", {1}));
    CHECK(write_bytes(root / L"noext", {1}));
    CHECK(write_bytes(root / L"sub" / L"c.wav", {1}));
    CHECK(write_bytes(root / L"sub" / L"deep" / L"d.AIFF", {1}));
    CHECK(write_bytes(root / L"sub" / L"e.opus", {1}));
    CHECK(write_bytes(root / L"sub" / L"Z.ogg", {1}));

    const std::vector<std::wstring> found = list_audio_files(root.wstring());
    CHECK_EQ(found.size(), static_cast<size_t>(6));
    if (found.size() == 6) {
        CHECK(found[0] == (root / L"a.flac").wstring());
        CHECK(found[1] == (root / L"b.MP3").wstring());
        CHECK(found[2] == (root / L"sub" / L"c.wav").wstring());
        CHECK(found[3] == (root / L"sub" / L"deep" / L"d.AIFF").wstring());
        CHECK(found[4] == (root / L"sub" / L"e.opus").wstring());
        CHECK(found[5] == (root / L"sub" / L"Z.ogg").wstring());
    }
    const std::vector<std::wstring> again = list_audio_files(root.wstring());
    CHECK(again == found);
    CHECK(list_audio_files((dir / L"missing").wstring()).empty());
    CHECK(list_audio_files((root / L"a.flac").wstring()).empty());
    CHECK(list_audio_files(L"").empty());

    fs::remove_all(dir, ec);
}

void test_library()
{
    auto mk = [](const wchar_t* path, const wchar_t* title, const wchar_t* artist, const wchar_t* album,
                 const wchar_t* ext, double duration, int64_t root_id) {
        Track t;
        t.path = path;
        t.title = title;
        t.artist = artist;
        t.album = album;
        t.format_ext = ext;
        t.duration_sec = duration;
        t.file_size = 1000;
        t.root_id = root_id;
        return t;
    };

    std::vector<Track> tracks;
    tracks.push_back(mk(L"C:\\Music\\Rock\\a.mp3", L"Alpha", L"The Rockers", L"First", L"mp3", 200.0, 0));
    tracks.push_back(mk(L"C:\\Music\\Rock\\b.flac", L"beta", L"", L"First", L"flac", 100.0, 0));
    tracks.push_back(mk(L"C:\\Music\\Rock2\\c.wav", L"", L"M\u00FAsica", L"Second", L"wav", 300.0, 1));
    tracks.push_back(mk(L"C:\\Music\\Jazz\\d.m4a", L"Delta", L"Miles", L"", L"m4a", 100.0, 1));
    tracks.push_back(mk(L"C:\\Music\\Rock\\E.ogg", L"alpha", L"The Rockers", L"First", L"ogg", 50.0, 0));

    Library lib;
    CHECK_EQ(lib.size(), static_cast<size_t>(0));
    lib.set_tracks(std::move(tracks));
    CHECK_EQ(lib.size(), static_cast<size_t>(5));
    CHECK_EQ(lib.tracks().size(), static_cast<size_t>(5));

    std::vector<uint32_t> out;
    TrackQuery q;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1, 2, 3}));

    q.filter = L"ROCK";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1, 2}));

    q = TrackQuery();
    q.filter = L"unknown artist";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({1}));

    q = TrackQuery();
    q.filter = L"M\u00DASICA";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2}));

    q = TrackQuery();
    q.root_id = 1;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2, 3}));

    q = TrackQuery();
    q.root_id = 0;
    q.sort_column = 3;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({4, 1, 0}));

    q = TrackQuery();
    q.sort_column = 3;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({4, 1, 3, 0, 2}));
    q.sort_descending = true;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2, 0, 1, 3, 4}));

    q = TrackQuery();
    q.sort_column = 1;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({3, 2, 0, 4, 1}));

    q = TrackQuery();
    q.sort_column = 4;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({1, 3, 0, 4, 2}));

    q = TrackQuery();
    q.sort_column = 5;
    lib.query(q, out);
    // Segment-wise natural path order with numbered-first segments:
    // numbered Rock2 first, then Jazz, then Rock (a, b, E).
    CHECK(out == std::vector<uint32_t>({2, 3, 0, 1, 4}));

    q = TrackQuery();
    q.sort_column = 2;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1, 2, 3}));

    q = TrackQuery();
    q.folder_prefix = L"C:\\Music\\Rock";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1}));

    q.folder_prefix = L"c:\\music\\rock\\";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1}));

    q.folder_prefix = L"C:\\Music\\Rock2";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({2}));

    q.folder_prefix = L"C:\\Music\\Rock\\a.mp3";
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0}));

    q = TrackQuery();
    q.filter = L"rock";
    q.folder_prefix = L"C:\\Music\\Rock";
    q.root_id = 0;
    lib.query(q, out);
    CHECK(out == std::vector<uint32_t>({0, 4, 1}));

    const LibraryStats stats = lib.stats();
    CHECK_EQ(stats.track_count, static_cast<size_t>(5));
    CHECK(std::fabs(stats.total_duration_sec - 750.0) < 1e-9);
    CHECK_EQ(stats.total_bytes, static_cast<uint64_t>(5000));

    lib.clear();
    CHECK_EQ(lib.size(), static_cast<size_t>(0));
    lib.query(TrackQuery(), out);
    CHECK(out.empty());
}

void test_cache()
{
    std::wstring tricky = L"C:\\M\u00FAsica\\";
    tricky.push_back(L'\t');
    tricky += L"tab";
    tricky.push_back(L'\n');
    tricky += L"line";
    tricky.push_back(L'\r');
    tricky += L"cr\\slash \u97F3\u697D \U0001F3B5";

    Track a;
    a.path = tricky;
    a.title = L"Title\twith tab";
    a.artist = L"Artista\nNuevo";
    a.album = L"Album\\Backslash";
    a.album_artist = L"\u00C4lbum \u00C5rtist";
    a.genre = L"R&B\rPop";
    a.format_ext = L"flac";
    a.track_no = 7;
    a.year = 2021;
    a.sample_rate = 44100;
    a.channels = 2;
    a.bitrate_kbps = 987;
    a.bits_per_sample = 16;
    a.duration_sec = 234.567;
    a.file_size = 1234567890123ull;
    a.mtime_unix = -1234567890;
    a.root_id = -1;
    a.has_replaygain_track = true;
    a.replaygain_track_gain_db = -7.321;
    a.has_replaygain_album = true;
    a.replaygain_album_gain_db = 2.5;

    Track b;
    b.path = L"D:\\Music\\plain.wav";
    b.title = L"Plain";
    b.format_ext = L"wav";
    b.duration_sec = 0.0;
    b.root_id = 42;

    const std::vector<Track> tracks = {a, b};
    const std::string data = serialize_library_cache(tracks);
    CHECK(data.rfind("LMCACHE 2\n2\n", 0) == 0);

    std::vector<Track> back;
    CHECK(deserialize_library_cache(data, back));
    CHECK_EQ(back.size(), static_cast<size_t>(2));
    if (back.size() == 2) {
        CHECK(back[0].path == a.path);
        CHECK(back[0].title == a.title);
        CHECK(back[0].artist == a.artist);
        CHECK(back[0].album == a.album);
        CHECK(back[0].album_artist == a.album_artist);
        CHECK(back[0].genre == a.genre);
        CHECK_EQ(back[0].format_ext, a.format_ext);
        CHECK_EQ(back[0].track_no, a.track_no);
        CHECK_EQ(back[0].year, a.year);
        CHECK_EQ(back[0].sample_rate, a.sample_rate);
        CHECK_EQ(back[0].channels, a.channels);
        CHECK_EQ(back[0].bitrate_kbps, a.bitrate_kbps);
        CHECK_EQ(back[0].bits_per_sample, a.bits_per_sample);
        CHECK(std::fabs(back[0].duration_sec - a.duration_sec) < 1e-9);
        CHECK_EQ(back[0].file_size, a.file_size);
        CHECK_EQ(back[0].mtime_unix, a.mtime_unix);
        CHECK_EQ(back[0].root_id, a.root_id);
        CHECK(back[0].has_replaygain_track);
        CHECK(std::fabs(back[0].replaygain_track_gain_db - a.replaygain_track_gain_db) < 1e-9);
        CHECK(back[0].has_replaygain_album);
        CHECK(std::fabs(back[0].replaygain_album_gain_db - a.replaygain_album_gain_db) < 1e-9);
        CHECK(!back[1].has_replaygain_track);
        CHECK(back[1].path == b.path);
        CHECK(back[1].title == b.title);
        CHECK(back[1].artist.empty());
        CHECK_EQ(back[1].duration_sec, 0.0);
        CHECK_EQ(back[1].root_id, static_cast<int64_t>(42));
    }

    std::vector<Track> empty_in;
    CHECK(deserialize_library_cache(serialize_library_cache(empty_in), empty_in));
    CHECK(empty_in.empty());

    std::string crlf;
    for (char c : data) {
        if (c == '\n') {
            crlf.push_back('\r');
        }
        crlf.push_back(c);
    }
    std::vector<Track> crlf_out;
    CHECK(deserialize_library_cache(crlf, crlf_out));
    CHECK(crlf_out.size() == tracks.size());

    auto rejects = [](const std::string& bad) {
        std::vector<Track> sentinel;
        Track marker;
        marker.title = L"sentinel";
        sentinel.push_back(marker);
        const bool ok = deserialize_library_cache(bad, sentinel);
        return !ok && sentinel.size() == 1 && sentinel[0].title == L"sentinel";
    };
    CHECK(rejects(""));
    CHECK(rejects("LMCACHE 3\n0\n"));
    CHECK(rejects("LMCACHE 2\n"));
    CHECK(rejects("LMCACHE 2\nx\n"));
    CHECK(rejects("LMCACHE 2\n1\n"));
    CHECK(rejects("LMCACHE 2\n999999999999999999999\n"));
    CHECK(rejects("LMCACHE 2\n3\n" + data.substr(data.find('\n', data.find('\n') + 1) + 1)));
    CHECK(rejects("LMCACHE 2\n1\nonly\tone\tfield\n"));

    const std::string one = serialize_library_cache({b});
    const std::string one_body = one.substr(one.find('\n', one.find('\n') + 1) + 1);
    CHECK(rejects("LMCACHE 2\n1\n" + one_body + "garbage\n"));
    CHECK(rejects("LMCACHE 2\n1\n" + one_body.substr(0, one_body.size() / 2)));

    // Drop a field and corrupt a number.
    {
        std::string line = one_body;
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        std::string fewer = line.substr(0, line.rfind('\t'));
        CHECK(rejects("LMCACHE 2\n1\n" + fewer + "\n"));
        std::string more = line + "\textra";
        CHECK(rejects("LMCACHE 2\n1\n" + more + "\n"));
        std::string bad_num = line;
        const size_t tab7 = [&line]() {
            size_t pos = 0;
            for (int i = 0; i < 7; ++i) pos = line.find('\t', pos) + 1;
            return pos;
        }();
        bad_num.replace(tab7, 1, "x");
        CHECK(rejects("LMCACHE 2\n1\n" + bad_num + "\n"));
        std::string bad_dur = line;
        size_t pos = 0;
        for (int i = 0; i < 13; ++i) pos = bad_dur.find('\t', pos) + 1;
        const size_t end = bad_dur.find('\t', pos);
        bad_dur.replace(pos, end - pos, "nan");
        CHECK(rejects("LMCACHE 2\n1\n" + bad_dur + "\n"));
    }
}

Track make_queue_track(int i)
{
    Track t;
    wchar_t buf[32];
    std::swprintf(buf, 32, L"T%d", i);
    t.title = buf;
    std::swprintf(buf, 32, L"C:\\q\\%d.mp3", i);
    t.path = buf;
    t.format_ext = L"mp3";
    return t;
}

std::vector<Track> make_queue_items(int count)
{
    std::vector<Track> items;
    for (int i = 0; i < count; ++i) {
        items.push_back(make_queue_track(i));
    }
    return items;
}

bool is_permutation(const std::vector<int>& order, int count)
{
    if (static_cast<int>(order.size()) != count) {
        return false;
    }
    std::vector<int> sorted = order;
    std::sort(sorted.begin(), sorted.end());
    for (int i = 0; i < count; ++i) {
        if (sorted[static_cast<size_t>(i)] != i) {
            return false;
        }
    }
    return true;
}

void test_queue_basic()
{
    PlayQueue q;
    CHECK(q.empty());
    CHECK_EQ(q.size(), static_cast<size_t>(0));
    CHECK_EQ(q.current_index(), -1);
    CHECK(!q.has_current());
    CHECK(q.current() == nullptr);
    CHECK(!q.advance(true));
    CHECK(!q.advance(false));
    CHECK(!q.has_next());
    CHECK(!q.previous());
    CHECK(!q.shuffle());
    CHECK(q.repeat() == RepeatMode::Off);
    CHECK(q.order().empty());

    const std::vector<Track> items = make_queue_items(5);
    q.set_items(items, 0);
    CHECK_EQ(q.size(), static_cast<size_t>(5));
    CHECK(q.has_current());
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.current() != nullptr && q.current()->title == L"T0");
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4}));

    for (int expected = 1; expected <= 4; ++expected) {
        CHECK(q.has_next());
        CHECK(q.advance(false));
        CHECK_EQ(q.current_index(), expected);
    }
    CHECK_EQ(q.current_index(), 4);
    CHECK(!q.has_next());
    CHECK(!q.advance(false));
    CHECK_EQ(q.current_index(), 4);
    CHECK(!q.advance(true));
    CHECK_EQ(q.current_index(), 4);

    q.set_repeat(RepeatMode::All);
    CHECK(q.repeat() == RepeatMode::All);
    CHECK(q.has_next());
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 3);

    q.set_repeat(RepeatMode::One);
    CHECK(q.repeat() == RepeatMode::One);
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 4);
    CHECK(!q.advance(false));
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 4);

    q.set_repeat(RepeatMode::Off);
    CHECK(!q.advance(true));
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 3);
    q.previous();
    q.previous();
    q.previous();
    CHECK_EQ(q.current_index(), 0);
    CHECK(!q.previous());
    CHECK_EQ(q.current_index(), 0);

    q.set_items(items, 99);
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.current()->title == L"T4");
    q.set_items(items, -5);
    CHECK_EQ(q.current_index(), 0);

    q.set_items({}, 3);
    CHECK(q.empty());
    CHECK_EQ(q.current_index(), -1);
    CHECK(!q.has_current());
    CHECK(!q.advance(true));
    CHECK(!q.previous());
    CHECK(q.order().empty());
}

void test_queue_shuffle()
{
    const std::vector<Track> items = make_queue_items(5);
    PlayQueue s;
    PlayQueue s2;
    s.set_shuffle(true);
    s2.set_shuffle(true);
    s.set_items(items, 2);
    s2.set_items(items, 2);
    CHECK(s.shuffle());
    CHECK_EQ(s.current_index(), 2);
    CHECK(is_permutation(s.order(), 5));
    CHECK_EQ(s.order()[0], 2);
    CHECK(s.order() == s2.order());

    std::vector<int> visited;
    visited.push_back(s.current_index());
    for (int k = 0; k < 4; ++k) {
        CHECK(s.advance(false));
        visited.push_back(s.current_index());
    }
    std::sort(visited.begin(), visited.end());
    CHECK(visited == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(!s.advance(false)); // end without Repeat All
    s.set_repeat(RepeatMode::All);
    CHECK(s.advance(true));
    CHECK_EQ(s.current_index(), 2);
    CHECK_EQ(s.order()[0], 2);

    // Disabling shuffle restores identity order and keeps the current track.
    PlayQueue d;
    d.set_shuffle(true);
    d.set_items(items, 1);
    CHECK_EQ(d.current_index(), 1);
    const int before_disable = d.current_index();
    d.set_shuffle(false);
    CHECK(!d.shuffle());
    CHECK(d.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK_EQ(d.current_index(), before_disable);
    CHECK(d.advance(false));
    CHECK_EQ(d.current_index(), before_disable + 1);

    // Enabling shuffle moves the current track to the front.
    d.set_shuffle(true);
    CHECK(is_permutation(d.order(), 5));
    CHECK_EQ(d.order()[0], before_disable + 1);
    CHECK_EQ(d.current_index(), before_disable + 1);
    CHECK(d.advance(false));
    CHECK_EQ(d.current_index(), d.order()[1]);

    // Previous wraps only with Repeat All, using the shuffle order.
    CHECK(d.previous());
    CHECK_EQ(d.current_index(), before_disable + 1);
    PlayQueue one;
    one.set_shuffle(true);
    one.set_repeat(RepeatMode::One);
    one.set_items(items, 0);
    one.set_repeat(RepeatMode::Off);
    CHECK(!one.previous());
    CHECK_EQ(one.current_index(), 0);
    one.set_repeat(RepeatMode::All);
    CHECK(one.previous());
    CHECK_EQ(one.current_index(), one.order().back());
    CHECK(one.advance(false));
    CHECK_EQ(one.current_index(), one.order()[0]);
}

void test_queue_mutations()
{
    const std::vector<Track> items = make_queue_items(5);

    // Append in identity order.
    PlayQueue q;
    q.set_items(make_queue_items(2), 0);
    const Track t2 = make_queue_track(2);
    q.append(t2);
    CHECK_EQ(q.size(), static_cast<size_t>(3));
    CHECK(q.order() == std::vector<int>({0, 1, 2}));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 1);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T2");

    // Append while shuffled places the new track at the end of the play order.
    PlayQueue s;
    s.set_shuffle(true);
    s.set_items(items, 2);
    const Track t5 = make_queue_track(5);
    s.append(t5);
    CHECK_EQ(s.size(), static_cast<size_t>(6));
    CHECK(is_permutation(s.order(), 6));
    CHECK_EQ(s.order().back(), 5);
    CHECK_EQ(s.order()[0], 2);
    CHECK_EQ(s.current_index(), 2);
    for (int k = 0; k < 5; ++k) {
        CHECK(s.advance(false));
    }
    CHECK_EQ(s.current_index(), 5);

    // insert_next in identity order.
    PlayQueue iq;
    iq.set_items(make_queue_items(4), 1);
    const Track x = make_queue_track(99);
    iq.insert_next(x);
    CHECK_EQ(iq.size(), static_cast<size_t>(5));
    CHECK_EQ(iq.current_index(), 1);
    CHECK(iq.current()->title == L"T1");
    CHECK(iq.track_at(2) != nullptr && iq.track_at(2)->title == L"T99");
    CHECK(iq.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(iq.advance(false));
    CHECK_EQ(iq.current_index(), 2);
    CHECK(iq.current()->title == L"T99");
    CHECK(iq.advance(false));
    CHECK_EQ(iq.current_index(), 3);
    CHECK(iq.current()->title == L"T2");
    CHECK(iq.previous());
    CHECK(iq.current()->title == L"T99");

    // insert_next while positioned at the last item.
    PlayQueue last;
    last.set_items(make_queue_items(4), 3);
    last.insert_next(x);
    CHECK_EQ(last.size(), static_cast<size_t>(5));
    CHECK_EQ(last.current_index(), 3);
    CHECK(last.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(last.advance(false));
    CHECK_EQ(last.current_index(), 4);
    CHECK(last.current()->title == L"T99");

    // insert_next with no current track.
    PlayQueue empty_q;
    empty_q.insert_next(make_queue_track(7));
    CHECK_EQ(empty_q.size(), static_cast<size_t>(1));
    CHECK_EQ(empty_q.current_index(), -1);
    CHECK(empty_q.order() == std::vector<int>({0}));
    empty_q.append(make_queue_track(8));
    CHECK_EQ(empty_q.size(), static_cast<size_t>(2));
    CHECK(empty_q.order() == std::vector<int>({0, 1}));
    CHECK_EQ(empty_q.current_index(), -1);
    CHECK(!empty_q.advance(true));

    // insert_next while shuffled puts the new item right after the current one in order.
    PlayQueue sq;
    sq.set_shuffle(true);
    sq.set_items(items, 2);
    const std::vector<int> old_order = sq.order();
    sq.insert_next(x);
    CHECK_EQ(sq.size(), static_cast<size_t>(6));
    CHECK(is_permutation(sq.order(), 6));
    CHECK_EQ(sq.current_index(), 2);
    CHECK_EQ(sq.order()[0], 2);
    CHECK_EQ(sq.order()[1], 3);
    CHECK(sq.track_at(3) != nullptr && sq.track_at(3)->title == L"T99");
    CHECK_EQ(sq.order()[2], old_order[1] > 2 ? old_order[1] + 1 : old_order[1]);
    CHECK(sq.advance(false));
    CHECK_EQ(sq.current_index(), 3);
    CHECK(sq.current()->title == L"T99");

    // remove_at in identity order.
    PlayQueue rq;
    rq.set_items(items, 2);
    rq.remove_at(0);
    CHECK_EQ(rq.size(), static_cast<size_t>(4));
    CHECK_EQ(rq.current_index(), 1);
    CHECK(rq.current()->title == L"T2");
    CHECK(rq.order() == std::vector<int>({0, 1, 2, 3}));
    rq.remove_at(1); // removes the current track
    CHECK_EQ(rq.size(), static_cast<size_t>(3));
    CHECK_EQ(rq.current_index(), 1);
    CHECK(rq.current()->title == L"T3");
    CHECK(rq.order() == std::vector<int>({0, 1, 2}));
    rq.remove_at(2); // removes the last track, current stays on the new last
    CHECK_EQ(rq.size(), static_cast<size_t>(2));
    CHECK_EQ(rq.current_index(), 1);
    CHECK(rq.current()->title == L"T3");
    CHECK(!rq.advance(false));
    CHECK(rq.previous());
    CHECK(rq.current()->title == L"T1");
    rq.remove_at(99);
    CHECK_EQ(rq.size(), static_cast<size_t>(2));
    rq.remove_at(0);
    CHECK_EQ(rq.current_index(), 0);
    CHECK(rq.current()->title == L"T3");
    rq.remove_at(0);
    CHECK(rq.empty());
    CHECK_EQ(rq.current_index(), -1);
    CHECK(rq.order().empty());
    CHECK(!rq.advance(true));
    CHECK(!rq.previous());

    // remove_at of the current track while shuffled continues with the next in play order.
    PlayQueue sr;
    sr.set_shuffle(true);
    sr.set_items(items, 2);
    const std::vector<int> order = sr.order();
    sr.remove_at(2);
    CHECK_EQ(sr.size(), static_cast<size_t>(4));
    CHECK(is_permutation(sr.order(), 4));
    const int expected_next = order[1] > 2 ? order[1] - 1 : order[1];
    CHECK_EQ(sr.current_index(), expected_next);
    CHECK_EQ(sr.order()[0], expected_next);
    std::vector<int> seen;
    seen.push_back(sr.current_index());
    while (sr.advance(false)) {
        seen.push_back(sr.current_index());
    }
    std::sort(seen.begin(), seen.end());
    CHECK(seen == std::vector<int>({0, 1, 2, 3}));

    // Removing a non-current item keeps the current track playing.
    PlayQueue nr;
    nr.set_shuffle(true);
    nr.set_items(items, 3);
    const int cur_before = nr.current_index();
    const int removed = cur_before == 0 ? 1 : 0;
    nr.remove_at(static_cast<size_t>(removed));
    CHECK_EQ(nr.size(), static_cast<size_t>(4));
    CHECK(nr.current()->title == L"T3");
    CHECK(is_permutation(nr.order(), 4));
    const int expected_cur = cur_before > removed ? cur_before - 1 : cur_before;
    CHECK_EQ(nr.current_index(), expected_cur);
    CHECK_EQ(nr.order()[0], expected_cur);

    // clear() resets items and position.
    nr.clear();
    CHECK(nr.empty());
    CHECK_EQ(nr.current_index(), -1);
    CHECK(nr.order().empty());
    CHECK(!nr.advance(false));
}

void test_queue_snapshot()
{
    auto snapshot = std::make_shared<const std::vector<Track>>(make_queue_items(7));
    const std::vector<uint32_t> indices = {5, 2, 6, 1};

    // Snapshot-backed queue with filtered/sorted indices.
    PlayQueue q;
    q.set_snapshot_items(snapshot, indices, 2); // row 2 -> source track T6
    CHECK_EQ(q.size(), static_cast<size_t>(4));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current() != nullptr && q.current()->title == L"T6");
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3}));
    CHECK(q.track_at(0) != nullptr && q.track_at(0)->title == L"T5");
    CHECK(q.track_at(1) != nullptr && q.track_at(1)->title == L"T2");
    CHECK(q.track_at(3) != nullptr && q.track_at(3)->title == L"T1");
    CHECK(q.track_at(4) == nullptr);

    // Advance/previous/repeat across snapshot entries.
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current()->title == L"T1");
    CHECK(!q.advance(false));
    CHECK_EQ(q.current_index(), 3);
    q.set_repeat(RepeatMode::All);
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.current()->title == L"T5");
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current()->title == L"T1");
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T6");
    q.set_repeat(RepeatMode::Off);

    // Invalid indices are skipped and the current row maps to its track.
    PlayQueue filtered;
    filtered.set_snapshot_items(snapshot, {1, 99, 3}, 2);
    CHECK_EQ(filtered.size(), static_cast<size_t>(2));
    CHECK_EQ(filtered.current_index(), 1);
    CHECK(filtered.current() != nullptr && filtered.current()->title == L"T3");

    // Mixed queue: snapshot entries plus owned ad-hoc tracks.
    q.set_shuffle(false);
    q.set_current(2);
    const Track extra = make_queue_track(99);
    const uint64_t rev_before = q.revision();
    q.append(extra);
    CHECK(q.revision() > rev_before);
    CHECK_EQ(q.size(), static_cast<size_t>(5));
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(q.track_at(4) != nullptr && q.track_at(4)->title == L"T99");
    CHECK(q.current() != nullptr && q.current()->title == L"T6");

    q.insert_next(make_queue_track(98));
    CHECK_EQ(q.size(), static_cast<size_t>(6));
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4, 5}));
    CHECK(q.track_at(3) != nullptr && q.track_at(3)->title == L"T98");
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current()->title == L"T98");
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T6");

    // Removing the current owned item continues with the next playable row.
    q.advance(false); // current row 3 (owned T98)
    q.remove_at(3);
    CHECK_EQ(q.size(), static_cast<size_t>(5));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current() != nullptr && q.current()->title == L"T1");
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4}));

    // Remove snapshot entries around the current row.
    q.remove_at(0); // removes T5, current shifts to row 2 (T1)
    CHECK_EQ(q.size(), static_cast<size_t>(4));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T1");
    q.remove_at(2); // removes current T1, continues with owned T99
    CHECK_EQ(q.size(), static_cast<size_t>(3));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T99");
    q.remove_at(0); // removes T2, current shifts to row 1 (T99)
    CHECK_EQ(q.size(), static_cast<size_t>(2));
    CHECK_EQ(q.current_index(), 1);
    CHECK(q.current()->title == L"T99");
    q.remove_at(1); // removes last owned item, current becomes T6
    CHECK_EQ(q.size(), static_cast<size_t>(1));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.current() != nullptr && q.current()->title == L"T6");
    const std::vector<Track> flat = q.materialize();
    CHECK_EQ(flat.size(), static_cast<size_t>(1));
    CHECK(flat[0].title == L"T6");

    // Shuffle with snapshot + owned append, then remove the current snapshot row.
    PlayQueue sq;
    sq.set_shuffle(true);
    sq.set_snapshot_items(snapshot, {0, 1, 2, 3, 4}, 1);
    CHECK(is_permutation(sq.order(), 5));
    CHECK_EQ(sq.order()[0], 1);
    CHECK(sq.current() != nullptr && sq.current()->title == L"T1");
    const std::vector<int> order = sq.order();
    sq.append(make_queue_track(50));
    CHECK_EQ(sq.size(), static_cast<size_t>(6));
    CHECK(is_permutation(sq.order(), 6));
    CHECK_EQ(sq.order().back(), 5);
    CHECK_EQ(sq.order()[0], 1);
    sq.remove_at(1);
    CHECK_EQ(sq.size(), static_cast<size_t>(5));
    CHECK(is_permutation(sq.order(), 5));
    const int expected_next = order[1] > 1 ? order[1] - 1 : order[1];
    CHECK_EQ(sq.current_index(), expected_next);
    CHECK(sq.current() != nullptr);

    // set_current keeps items/order alive and rebuilds order around the row.
    PlayQueue jump;
    jump.set_snapshot_items(snapshot, {0, 1, 2, 3}, 0);
    jump.set_shuffle(true);
    jump.set_current(2);
    CHECK_EQ(jump.size(), static_cast<size_t>(4));
    CHECK_EQ(jump.current_index(), 2);
    CHECK_EQ(jump.order()[0], 2);
    CHECK(is_permutation(jump.order(), 4));
    CHECK(jump.current() != nullptr && jump.current()->title == L"T2");

    // Queue keeps its snapshot alive after the caller/library replaces it.
    auto old_snapshot = std::make_shared<const std::vector<Track>>(make_queue_items(3));
    PlayQueue life;
    life.set_snapshot_items(old_snapshot, {2, 0}, 0);
    const Track* pinned = life.current();
    CHECK(pinned != nullptr && pinned->title == L"T2");
    old_snapshot.reset();
    auto replacement = std::make_shared<const std::vector<Track>>(make_queue_items(5));
    CHECK(life.current() == pinned);
    CHECK(life.current()->title == L"T2");
    CHECK(life.track_at(1) != nullptr && life.track_at(1)->title == L"T0");
    life.set_snapshot_items(replacement, {4, 1}, 1);
    CHECK(life.current() != nullptr && life.current()->title == L"T1");

    // Owned fallback compaction on repeated removals keeps remaining rows valid.
    PlayQueue big;
    big.set_items(make_queue_items(120), 0);
    for (int i = 0; i < 117; ++i) {
        big.remove_at(0);
    }
    CHECK_EQ(big.size(), static_cast<size_t>(3));
    CHECK_EQ(big.current_index(), 0);
    CHECK(big.track_at(0) != nullptr && big.track_at(0)->title == L"T117");
    CHECK(big.track_at(1) != nullptr && big.track_at(1)->title == L"T118");
    CHECK(big.track_at(2) != nullptr && big.track_at(2)->title == L"T119");
    const std::vector<Track> remaining = big.materialize();
    CHECK_EQ(remaining.size(), static_cast<size_t>(3));
    CHECK(remaining[0].title == L"T117");
    CHECK(remaining[2].title == L"T119");
    big.append(make_queue_track(121));
    CHECK_EQ(big.size(), static_cast<size_t>(4));
    CHECK(big.track_at(3) != nullptr && big.track_at(3)->title == L"T121");
    big.clear();
    CHECK(big.empty());

    // Manual playlist move keeps the currently playing track.
    PlayQueue moved;
    moved.set_items(make_queue_items(5), 2);
    moved.move_item(0, 4);
    CHECK(moved.track_at(0) != nullptr && moved.track_at(0)->title == L"T1");
    CHECK(moved.track_at(4) != nullptr && moved.track_at(4)->title == L"T0");
    CHECK_EQ(moved.current_index(), 1);
    CHECK(moved.current() != nullptr && moved.current()->title == L"T2");
    moved.move_item(4, 0);
    CHECK(moved.track_at(0) != nullptr && moved.track_at(0)->title == L"T0");
    CHECK_EQ(moved.current_index(), 2);

    // Full reorder by permutation maps the current row and keeps snapshot data.
    auto snap = std::make_shared<const std::vector<Track>>(make_queue_items(4));
    PlayQueue reordered;
    reordered.set_snapshot_items(snap, {0, 1, 2, 3}, 1);
    CHECK(reordered.reorder({3, 1, 0, 2}));
    CHECK(reordered.track_at(0) != nullptr && reordered.track_at(0)->title == L"T3");
    CHECK(reordered.track_at(1) != nullptr && reordered.track_at(1)->title == L"T1");
    CHECK_EQ(reordered.current_index(), 1);
    CHECK(!reordered.reorder({0, 1, 1, 2}));
}

void test_tags_media()
{
    const fs::path dir = make_test_dir(L"tags");
    Track t;

    // --- WAV with LIST/INFO ---
    const fs::path wav_path = dir / L"tagged.wav";
    const std::vector<uint8_t> wav = build_wav(true);
    CHECK(write_bytes(wav_path, wav));
    t = Track();
    CHECK(inspect_audio_file(wav_path.wstring(), 7, t));
    CHECK(t.path == wav_path.wstring());
    CHECK_EQ(t.format_ext, std::wstring(L"wav"));
    CHECK_EQ(t.file_size, static_cast<uint64_t>(wav.size()));
    CHECK(t.mtime_unix > 0);
    CHECK_EQ(t.root_id, static_cast<int64_t>(7));
    CHECK_EQ(t.title, std::wstring(L"Wav Title"));
    CHECK_EQ(t.artist, std::wstring(L"Wav Artist"));
    CHECK_EQ(t.album, std::wstring(L"Wav Album"));
    CHECK_EQ(t.genre, std::wstring(L"Rock"));
    CHECK_EQ(t.track_no, 4u);
    CHECK_EQ(t.year, 1999u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.bits_per_sample, 16u);
    CHECK_EQ(t.bitrate_kbps, 1411u);
    CHECK(std::fabs(t.duration_sec - 1.0) < 1e-6);

    // --- WAV without tags: title falls back to the file stem ---
    const fs::path wav_plain = dir / L"noinfo track.WAV";
    CHECK(write_bytes(wav_plain, build_wav(false)));
    t = Track();
    CHECK(inspect_audio_file(wav_plain.wstring(), -1, t));
    CHECK_EQ(t.format_ext, std::wstring(L"wav"));
    CHECK_EQ(t.title, std::wstring(L"noinfo track"));
    CHECK(t.artist.empty());
    CHECK(t.album.empty());
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK(std::fabs(t.duration_sec - 1.0) < 1e-6);
    CHECK_EQ(t.root_id, static_cast<int64_t>(-1));

    // --- AIFF ---
    const fs::path aiff_path = dir / L"tagged.aiff";
    CHECK(write_bytes(aiff_path, build_aiff("AIFF", false, nullptr, 2, 88200, 16, 44100.0)));
    t = Track();
    CHECK(inspect_audio_file(aiff_path.wstring(), 1, t));
    CHECK_EQ(t.format_ext, std::wstring(L"aiff"));
    CHECK_EQ(t.title, std::wstring(L"Aiff Title"));
    CHECK_EQ(t.artist, std::wstring(L"Aiff Artist"));
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.bits_per_sample, 16u);
    CHECK_EQ(t.bitrate_kbps, 1411u);
    CHECK(std::fabs(t.duration_sec - 2.0) < 1e-6);

    // --- AIFF-C sowt ---
    const fs::path aifc_path = dir / L"sowt.aif";
    CHECK(write_bytes(aifc_path, build_aiff("AIFC", true, "sowt", 1, 48000, 16, 48000.0)));
    t = Track();
    CHECK(inspect_audio_file(aifc_path.wstring(), 1, t));
    CHECK_EQ(t.format_ext, std::wstring(L"aif"));
    CHECK_EQ(t.sample_rate, 48000u);
    CHECK_EQ(t.channels, 1u);
    CHECK_EQ(t.bits_per_sample, 16u);
    CHECK_EQ(t.bitrate_kbps, 768u);
    CHECK(std::fabs(t.duration_sec - 1.0) < 1e-6);

    // --- AIFF-C fl32 reports 32-bit float depth ---
    const fs::path fl32_path = dir / L"float.aiff";
    CHECK(write_bytes(fl32_path, build_aiff("AIFC", true, "fl32", 1, 44100, 16, 44100.0)));
    t = Track();
    CHECK(inspect_audio_file(fl32_path.wstring(), 1, t));
    CHECK_EQ(t.bits_per_sample, 32u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.bitrate_kbps, 1411u);
    CHECK(std::fabs(t.duration_sec - 1.0) < 1e-6);

    // --- FLAC ---
    const fs::path flac_path = dir / L"tagged.flac";
    const std::vector<uint8_t> flac = build_flac(44100, 2, 16, 441000);
    CHECK(write_bytes(flac_path, flac));
    t = Track();
    CHECK(inspect_audio_file(flac_path.wstring(), 3, t));
    CHECK_EQ(t.format_ext, std::wstring(L"flac"));
    CHECK_EQ(t.title, std::wstring(L"Flac Title"));
    CHECK_EQ(t.artist, std::wstring(L"Flac Artist"));
    CHECK_EQ(t.album, std::wstring(L"Flac Album"));
    CHECK_EQ(t.album_artist, std::wstring(L"Flac Album Artist"));
    CHECK_EQ(t.genre, std::wstring(L"Jazz"));
    CHECK_EQ(t.track_no, 7u);
    CHECK_EQ(t.year, 2019u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.bits_per_sample, 16u);
    CHECK(std::fabs(t.duration_sec - 10.0) < 1e-9);
    CHECK_EQ(t.bitrate_kbps, static_cast<uint32_t>(static_cast<double>(flac.size()) * 8.0 / 10.0 / 1000.0 + 0.5));

    // --- Ogg Vorbis ---
    const fs::path ogg_path = dir / L"tagged.ogg";
    std::vector<uint8_t> ogg;
    {
        const std::vector<uint8_t> id = vorbis_id_packet(2, 44100);
        const std::vector<uint8_t> comment = vorbis_comment_packet(
            {"TITLE=Ogg Title", "ARTIST=Ogg Artist", "ALBUM=Ogg Album", "ALBUMARTIST=Ogg Album Artist",
             "GENRE=Electronic", "TRACKNUMBER=3", "DATE=2005",
             std::string("COMMENT=") + std::string(300, 'x')});
        const std::vector<uint8_t> audio(20, 0x11);
        auto append = [&ogg](const std::vector<uint8_t>& page) { ogg.insert(ogg.end(), page.begin(), page.end()); };
        append(ogg_page(0x02, 0, 77, 0, id));
        append(ogg_page(0x00, 0, 77, 1, comment));
        append(ogg_page(0x04, 132300, 77, 2, audio));
    }
    CHECK(write_bytes(ogg_path, ogg));
    t = Track();
    CHECK(inspect_audio_file(ogg_path.wstring(), 4, t));
    CHECK_EQ(t.format_ext, std::wstring(L"ogg"));
    CHECK_EQ(t.title, std::wstring(L"Ogg Title"));
    CHECK_EQ(t.artist, std::wstring(L"Ogg Artist"));
    CHECK_EQ(t.album, std::wstring(L"Ogg Album"));
    CHECK_EQ(t.album_artist, std::wstring(L"Ogg Album Artist"));
    CHECK_EQ(t.genre, std::wstring(L"Electronic"));
    CHECK_EQ(t.track_no, 3u);
    CHECK_EQ(t.year, 2005u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK(std::fabs(t.duration_sec - 3.0) < 1e-9);
    CHECK_EQ(t.bitrate_kbps, static_cast<uint32_t>(static_cast<double>(ogg.size()) * 8.0 / 3.0 / 1000.0 + 0.5));

    // --- Opus in Ogg ---
    const fs::path opus_path = dir / L"tagged.oga";
    std::vector<uint8_t> opus;
    {
        const std::vector<uint8_t> head = opus_head_packet(2, 0);
        const std::vector<uint8_t> tags = opus_tags_packet({"TITLE=Opus Title", "ARTIST=Opus Artist"});
        const std::vector<uint8_t> audio(16, 0x22);
        auto append = [&opus](const std::vector<uint8_t>& page) { opus.insert(opus.end(), page.begin(), page.end()); };
        append(ogg_page(0x02, 0, 88, 0, head));
        append(ogg_page(0x00, 0, 88, 1, tags));
        append(ogg_page(0x04, 96000, 88, 2, audio));
    }
    CHECK(write_bytes(opus_path, opus));
    t = Track();
    CHECK(inspect_audio_file(opus_path.wstring(), 4, t));
    CHECK_EQ(t.format_ext, std::wstring(L"oga"));
    CHECK_EQ(t.title, std::wstring(L"Opus Title"));
    CHECK_EQ(t.artist, std::wstring(L"Opus Artist"));
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.sample_rate, 48000u);
    CHECK(std::fabs(t.duration_sec - 2.0) < 1e-9);

    // --- MP3 with ID3v2.3 (extended header) and CBR frames ---
    const fs::path mp3_path = dir / L"tagged.mp3";
    std::vector<uint8_t> mp3;
    {
        const std::vector<Id3FrameSpec> frames = {
            text_frame("TIT2", 0, L"MP3 Title"), text_frame("TPE1", 0, L"MP3 Artist"),
            text_frame("TPE2", 0, L"MP3 Album Artist"), text_frame("TALB", 0, L"MP3 Album"),
            text_frame("TCON", 0, L"Rock"), text_frame("TRCK", 0, L"5/10"), text_frame("TYER", 0, L"2001")};
        const std::vector<uint8_t> tag = build_id3v2(3, true, frames);
        mp3.insert(mp3.end(), tag.begin(), tag.end());
        for (int i = 0; i < 10; ++i) {
            const std::vector<uint8_t> frame = mpeg_frame_128_44100_stereo(false, 0);
            mp3.insert(mp3.end(), frame.begin(), frame.end());
        }
    }
    CHECK(write_bytes(mp3_path, mp3));
    t = Track();
    CHECK(inspect_audio_file(mp3_path.wstring(), 5, t));
    CHECK_EQ(t.format_ext, std::wstring(L"mp3"));
    CHECK_EQ(t.title, std::wstring(L"MP3 Title"));
    CHECK_EQ(t.artist, std::wstring(L"MP3 Artist"));
    CHECK_EQ(t.album_artist, std::wstring(L"MP3 Album Artist"));
    CHECK_EQ(t.album, std::wstring(L"MP3 Album"));
    CHECK_EQ(t.genre, std::wstring(L"Rock"));
    CHECK_EQ(t.track_no, 5u);
    CHECK_EQ(t.year, 2001u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.bitrate_kbps, 128u);
    CHECK(std::fabs(t.duration_sec - 4170.0 * 8.0 / 128000.0) < 1e-9);

    // --- MP3 with Xing header ---
    const fs::path xing_path = dir / L"vbr.mp3";
    std::vector<uint8_t> xing_file;
    {
        const std::vector<uint8_t> first = mpeg_frame_128_44100_stereo(true, 100);
        xing_file.insert(xing_file.end(), first.begin(), first.end());
        for (int i = 0; i < 2; ++i) {
            const std::vector<uint8_t> frame = mpeg_frame_128_44100_stereo(false, 0);
            xing_file.insert(xing_file.end(), frame.begin(), frame.end());
        }
    }
    CHECK(write_bytes(xing_path, xing_file));
    t = Track();
    CHECK(inspect_audio_file(xing_path.wstring(), 5, t));
    CHECK_EQ(t.title, std::wstring(L"vbr"));
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK(std::fabs(t.duration_sec - 100.0 * 1152.0 / 44100.0) < 1e-6);
    CHECK_EQ(t.bitrate_kbps, 4u);

    // --- MP3 with ID3v1 fallback only ---
    const fs::path v1_path = dir / L"v1only.mp3";
    std::vector<uint8_t> v1_file;
    for (int i = 0; i < 3; ++i) {
        const std::vector<uint8_t> frame = mpeg_frame_128_44100_stereo(false, 0);
        v1_file.insert(v1_file.end(), frame.begin(), frame.end());
    }
    {
        const std::vector<uint8_t> v1 = build_id3v1("V1 Title", "V1 Artist", "V1 Album", "1987", 9);
        v1_file.insert(v1_file.end(), v1.begin(), v1.end());
    }
    CHECK(write_bytes(v1_path, v1_file));
    t = Track();
    CHECK(inspect_audio_file(v1_path.wstring(), 5, t));
    CHECK_EQ(t.title, std::wstring(L"V1 Title"));
    CHECK_EQ(t.artist, std::wstring(L"V1 Artist"));
    CHECK_EQ(t.album, std::wstring(L"V1 Album"));
    CHECK_EQ(t.year, 1987u);
    CHECK_EQ(t.track_no, 9u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.bitrate_kbps, 128u);
    CHECK(std::fabs(t.duration_sec - static_cast<double>(3 * 417 + 128) * 8.0 / 128000.0) < 1e-9);

    // --- MP3 with ID3v2.4 UTF-8 and UTF-16 text ---
    const fs::path mp24_path = dir / L"utf8.mp3";
    std::vector<uint8_t> mp24;
    {
        const std::vector<Id3FrameSpec> frames = {
            text_frame("TIT2", 3, L"Caf\u00E9 \u97F3\u697D"), text_frame("TPE1", 1, L"\u00C4rtist \U0001F3B5"),
            text_frame("TDRC", 3, L"2022-01-02")};
        const std::vector<uint8_t> tag = build_id3v2(4, false, frames);
        mp24.insert(mp24.end(), tag.begin(), tag.end());
    }
    CHECK(write_bytes(mp24_path, mp24));
    t = Track();
    CHECK(inspect_audio_file(mp24_path.wstring(), 5, t));
    CHECK_EQ(t.title, std::wstring(L"Caf\u00E9 \u97F3\u697D"));
    CHECK_EQ(t.artist, std::wstring(L"\u00C4rtist \U0001F3B5"));
    CHECK_EQ(t.year, 2022u);
    CHECK_EQ(t.sample_rate, 0u);
    CHECK_EQ(t.duration_sec, 0.0);

    // --- M4A (AAC) ---
    const fs::path m4a_path = dir / L"tagged.m4a";
    const std::vector<uint8_t> m4a = build_m4a(false, false);
    CHECK(write_bytes(m4a_path, m4a));
    t = Track();
    CHECK(inspect_audio_file(m4a_path.wstring(), 6, t));
    CHECK_EQ(t.format_ext, std::wstring(L"m4a"));
    CHECK_EQ(t.title, std::wstring(L"M4A T\u00EDtulo"));
    CHECK_EQ(t.artist, std::wstring(L"M4A Artist"));
    CHECK_EQ(t.album, std::wstring(L"M4A Album"));
    CHECK_EQ(t.album_artist, std::wstring(L"M4A Album Artist"));
    CHECK_EQ(t.genre, std::wstring(L"Pop"));
    CHECK_EQ(t.track_no, 3u);
    CHECK_EQ(t.year, 2015u);
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.bits_per_sample, 16u);
    CHECK(std::fabs(t.duration_sec - 10.0) < 1e-9);
    CHECK_EQ(t.bitrate_kbps, static_cast<uint32_t>(static_cast<double>(m4a.size()) * 8.0 / 10.0 / 1000.0 + 0.5));

    // --- M4A with a 64-bit moov atom size ---
    const fs::path m4a64_path = dir / L"large.m4a";
    CHECK(write_bytes(m4a64_path, build_m4a(false, true)));
    t = Track();
    CHECK(inspect_audio_file(m4a64_path.wstring(), 6, t));
    CHECK_EQ(t.title, std::wstring(L"M4A T\u00EDtulo"));
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK(std::fabs(t.duration_sec - 10.0) < 1e-9);

    // --- ALAC in M4A ---
    const fs::path alac_path = dir / L"tagged_alac.m4a";
    CHECK(write_bytes(alac_path, build_m4a(true, false)));
    t = Track();
    CHECK(inspect_audio_file(alac_path.wstring(), 6, t));
    CHECK_EQ(t.sample_rate, 96000u);
    CHECK_EQ(t.channels, 2u);
    CHECK_EQ(t.bits_per_sample, 24u);
    CHECK_EQ(t.bitrate_kbps, 900u);
    CHECK_EQ(t.title, std::wstring(L"M4A T\u00EDtulo"));

    // --- WMA (ASF) ---
    const fs::path wma_path = dir / L"tagged.wma";
    CHECK(write_bytes(wma_path, build_wma()));
    t = Track();
    CHECK(inspect_audio_file(wma_path.wstring(), 8, t));
    CHECK_EQ(t.format_ext, std::wstring(L"wma"));
    CHECK_EQ(t.title, std::wstring(L"WMA T\u00EDtulo"));
    CHECK_EQ(t.artist, std::wstring(L"WMA Artist"));
    CHECK_EQ(t.album, std::wstring(L"WMA Album"));
    CHECK_EQ(t.album_artist, std::wstring(L"WMA Album Artist"));
    CHECK_EQ(t.genre, std::wstring(L"Blues"));
    CHECK_EQ(t.year, 2008u);
    CHECK_EQ(t.track_no, 11u);
    CHECK_EQ(t.bitrate_kbps, 128u);
    CHECK(std::fabs(t.duration_sec - 30.0) < 1e-9);

    // --- ADTS AAC ---
    const fs::path aac_path = dir / L"stream.aac";
    CHECK(write_bytes(aac_path, build_adts()));
    t = Track();
    CHECK(inspect_audio_file(aac_path.wstring(), 9, t));
    CHECK_EQ(t.format_ext, std::wstring(L"aac"));
    CHECK_EQ(t.sample_rate, 44100u);
    CHECK_EQ(t.channels, 2u);
    CHECK(std::fabs(t.duration_sec - 4.0 * 1024.0 / 44100.0) < 1e-9);
    CHECK_EQ(t.bitrate_kbps, 34u);
    CHECK_EQ(t.title, std::wstring(L"stream"));

    // --- Missing file ---
    t = Track();
    CHECK(!inspect_audio_file((dir / L"does_not_exist.mp3").wstring(), 1, t));

    // --- Corrupt and truncated files never crash and still return true ---
    struct BadCase {
        const wchar_t* name;
        std::vector<uint8_t> bytes;
        const wchar_t* stem;
    };
    const std::vector<BadCase> bad_cases = {
        {L"bad.mp3", {0xFF, 0xFB, 0x90}, L"bad"},
        {L"bad.flac", {'f', 'L', 'a', 'C', 0x00, 0x00}, L"bad"},
        {L"bad.ogg", {'O', 'g', 'g', 'S', 0, 2, 0xFF}, L"bad"},
        {L"bad.m4a", {'\0', '\0', '\0', '\x08', 'm', 'o', 'o', 'v', 0, 0, 0, 0}, L"bad"},
        {L"bad.wav", {'R', 'I', 'F', 'F', 0x24, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' '}, L"bad"},
        {L"bad.wma", std::vector<uint8_t>(kGuidHeader, kGuidHeader + 16), L"bad"},
        {L"bad.aif", {'F', 'O', 'R', 'M', 0, 0, 0, 0, 'A', 'I', 'F', 'F'}, L"bad"},
        {L"bad.aac", {0xFF, 0xF1, 0x50}, L"bad"},
        {L"empty.flac", {}, L"empty"},
    };
    for (const BadCase& c : bad_cases) {
        const fs::path p = dir / c.name;
        CHECK(write_bytes(p, c.bytes));
        t = Track();
        const bool ok = inspect_audio_file(p.wstring(), 2, t);
        CHECK(ok);
        CHECK_EQ(t.title, std::wstring(c.stem));
        CHECK_EQ(t.root_id, static_cast<int64_t>(2));
        CHECK_EQ(t.file_size, static_cast<uint64_t>(c.bytes.size()));
    }

    // --- Truncated FLAC header with a valid STREAMINFO prefix ---
    {
        std::vector<uint8_t> truncated = build_flac(48000, 1, 24, 48000);
        truncated.resize(4 + 4 + 20);
        const fs::path p = dir / L"trunc.flac";
        CHECK(write_bytes(p, truncated));
        t = Track();
        CHECK(inspect_audio_file(p.wstring(), 2, t));
        CHECK_EQ(t.title, std::wstring(L"trunc"));
        CHECK_EQ(t.sample_rate, 0u);
    }

    // --- Large file (> 4 MB) uses seek-based reads instead of the full-file cache ---
    {
        std::vector<uint8_t> big = build_wav(false);
        const uint32_t data_size = 44100u * 4u * 30u; // 30 seconds of 16-bit stereo
        write_le32_at(big, 40, data_size);
        write_le32_at(big, 4, 36 + data_size);
        big.resize(44 + data_size, 0);
        CHECK(big.size() > 4u * 1024u * 1024u);
        const fs::path big_path = dir / L"big.wav";
        CHECK(write_bytes(big_path, big));
        t = Track();
        CHECK(inspect_audio_file(big_path.wstring(), 0, t));
        CHECK_EQ(t.title, std::wstring(L"big"));
        CHECK_EQ(t.sample_rate, 44100u);
        CHECK_EQ(t.channels, 2u);
        CHECK_EQ(t.bits_per_sample, 16u);
        CHECK(std::fabs(t.duration_sec - 30.0) < 1e-6);
        CHECK_EQ(t.file_size, static_cast<uint64_t>(big.size()));
    }

    // --- Deterministic truncation and corruption sweep over valid files ---
    {
        const std::vector<std::vector<uint8_t>> valid_files = {
            wav, flac, ogg, mp3, m4a, build_wma(), build_adts(),
            build_aiff("AIFF", false, nullptr, 2, 88200, 16, 44100.0)};
        const wchar_t* const sweep_exts[] = {L"wav", L"flac", L"ogg", L"mp3", L"m4a", L"wma", L"aac", L"aiff"};
        uint32_t rng_state = 12345u;
        auto next_rand = [&rng_state]() {
            rng_state = rng_state * 1664525u + 1013904223u;
            return rng_state;
        };
        for (size_t f = 0; f < valid_files.size(); ++f) {
            const std::vector<uint8_t>& base = valid_files[f];
            const fs::path p = dir / (std::wstring(L"sweep_") + std::to_wstring(f) + L"." + sweep_exts[f]);
            const std::vector<size_t> cuts = {0, 1, 4, 8, 12, 16, 27, 40, 70, base.size() / 3, base.size() / 2,
                                              base.size() - 1, base.size()};
            for (size_t cut : cuts) {
                std::vector<uint8_t> data(base.begin(), base.begin() + static_cast<std::ptrdiff_t>(std::min(cut, base.size())));
                CHECK(write_bytes(p, data));
                t = Track();
                CHECK(inspect_audio_file(p.wstring(), 0, t));
                CHECK(!t.title.empty());
            }
            for (int k = 0; k < 25; ++k) {
                std::vector<uint8_t> data = base;
                const int flips = 1 + static_cast<int>(next_rand() % 8);
                for (int j = 0; j < flips; ++j) {
                    const size_t pos = next_rand() % data.size();
                    data[pos] ^= static_cast<uint8_t>(1u << (next_rand() % 8));
                }
                CHECK(write_bytes(p, data));
                t = Track();
                CHECK(inspect_audio_file(p.wstring(), 0, t));
                CHECK(!t.title.empty());
            }
        }
    }

    std::error_code ec;
    fs::remove_all(dir, ec);
}

void test_utf8_helpers()
{
    const std::wstring unicode = L"Caf\u00E9 \u97F3\u697D \U0001F3B5";
    const std::string utf8 = wide_to_utf8(unicode);
    CHECK_EQ(utf8, std::string("Caf\xC3\xA9 \xE9\x9F\xB3\xE6\xA5\xBD \xF0\x9F\x8E\xB5"));
    CHECK_EQ(utf8_to_wide(utf8), unicode);
    CHECK_EQ(utf8_to_wide(reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size()), unicode);
    CHECK(utf8_is_valid(reinterpret_cast<const uint8_t*>(utf8.data()), utf8.size()));
    CHECK(utf8_is_valid(nullptr, 0));
    CHECK(utf8_to_wide(static_cast<const uint8_t*>(nullptr), 0).empty());
    CHECK(utf8_to_wide(std::string_view()).empty());

    std::string appended = "prefix:";
    append_wide_as_utf8(appended, unicode);
    CHECK_EQ(appended, std::string("prefix:") + utf8);

    std::string cps;
    append_codepoint_utf8(cps, 0x24);
    append_codepoint_utf8(cps, 0xA2);
    append_codepoint_utf8(cps, 0x20AC);
    append_codepoint_utf8(cps, 0x1F3B5);
    CHECK_EQ(cps, std::string("$\xC2\xA2\xE2\x82\xAC\xF0\x9F\x8E\xB5"));
    CHECK_EQ(utf8_to_wide(cps), std::wstring(L"$\u00A2\u20AC\U0001F3B5"));

    std::wstring cp16;
    append_codepoint_utf16(cp16, 0x24);
    append_codepoint_utf16(cp16, 0x1F3B5);
    CHECK_EQ(cp16, std::wstring(L"$\U0001F3B5"));
    std::wstring bad16;
    append_codepoint_utf16(bad16, 0xD800);
    append_codepoint_utf16(bad16, 0x110000);
    CHECK_EQ(bad16, std::wstring(L"\uFFFD\uFFFD"));

    // Unpaired surrogates in UTF-16 become U+FFFD in UTF-8.
    std::wstring lone;
    lone.push_back(static_cast<wchar_t>(0xD83C));
    lone += L"x";
    lone.push_back(static_cast<wchar_t>(0xDFB5));
    CHECK_EQ(wide_to_utf8(lone), std::string("\xEF\xBF\xBDx\xEF\xBF\xBD"));

    auto is_valid = [](std::initializer_list<uint8_t> bytes) {
        const std::vector<uint8_t> v(bytes);
        return utf8_is_valid(v.data(), v.size());
    };
    CHECK(is_valid({0x00, 0x7F, 0xC2, 0xA2, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x8E, 0xB5}));
    CHECK(!is_valid({0x80}));
    CHECK(!is_valid({0xC3}));
    CHECK(!is_valid({0xC3, 0x28}));
    CHECK(!is_valid({0xC0, 0xAF})); // overlong
    CHECK(!is_valid({0xED, 0xA0, 0x80})); // surrogate
    CHECK(!is_valid({0xF4, 0x90, 0x80, 0x80})); // > U+10FFFF

    const std::vector<uint8_t> malformed = {'A', 0xC3, 'B'};
    CHECK_EQ(utf8_to_wide(malformed.data(), malformed.size()), std::wstring(L"A\uFFFDB"));
    const std::vector<uint8_t> truncated = {'A', 0xC3};
    CHECK_EQ(utf8_to_wide(truncated.data(), truncated.size()), std::wstring(L"A\uFFFD"));

    const std::vector<uint8_t> overlong = {0xE0, 0x80, 0x80};
    CHECK_EQ(utf8_to_wide(overlong.data(), overlong.size(), false, Utf8InvalidPolicy::ConsumeSingleByte),
             std::wstring(L"\uFFFD\uFFFD\uFFFD"));
    CHECK_EQ(utf8_to_wide(overlong.data(), overlong.size(), false, Utf8InvalidPolicy::ConsumeSequence),
             std::wstring(L"\uFFFD"));

    const std::string with_nul("AB\0CD", 5);
    CHECK_EQ(utf8_to_wide(std::string_view(with_nul), true), std::wstring(L"AB"));
    CHECK_EQ(utf8_to_wide(std::string_view(with_nul), false), std::wstring(L"AB\0CD", 5));

    const std::wstring u16_text = L"A\u00E9\u20AC\U0001F3B5";
    const std::vector<uint8_t> le = utf16le(u16_text, false);
    CHECK_EQ(utf16_to_wide(le.data(), le.size(), false), u16_text);
    std::vector<uint8_t> be;
    for (size_t i = 0; i + 1 < le.size(); i += 2) {
        be.push_back(le[i + 1]);
        be.push_back(le[i]);
    }
    CHECK_EQ(utf16_to_wide(be.data(), be.size(), true), u16_text);
    CHECK(utf16_to_wide(nullptr, 0, false).empty());

    std::vector<uint8_t> nul16;
    put_le16(nul16, 'A');
    put_le16(nul16, 0);
    put_le16(nul16, 'B');
    CHECK_EQ(utf16_to_wide(nul16.data(), nul16.size(), false, true), std::wstring(L"A"));
    CHECK_EQ(utf16_to_wide(nul16.data(), nul16.size(), false, false), std::wstring(L"A\0B", 3));

    std::vector<uint8_t> bad_le;
    put_le16(bad_le, 0xD800);
    put_le16(bad_le, 0x0041);
    put_le16(bad_le, 0xDC00);
    put_le16(bad_le, 0x1234);
    CHECK_EQ(utf16_to_wide(bad_le.data(), bad_le.size(), false),
             std::wstring(L"\uFFFDA\uFFFD\u1234"));
    CHECK_EQ(utf16_to_wide(bad_le.data(), bad_le.size() - 1, false), std::wstring(L"\uFFFDA\uFFFD"));
}

void test_text_fold_and_paths()
{
    CHECK_EQ(text_fold_key(L"AbC.MP3"), std::wstring(L"abc.mp3"));
    CHECK_EQ(text_fold_key(L""), std::wstring(L""));
    CHECK_EQ(text_fold_key(L"\u00C4BC"), std::wstring(L"\u00E4bc"));
    CHECK(text_fold_equals(L"Alpha", L"aLPHA"));
    CHECK(text_fold_equals(L"\u00C4BC", L"\u00E4bc"));
    CHECK(!text_fold_equals(L"alpha", L"beta"));
    CHECK_EQ(text_fold_compare(L"alpha", L"BETA"), -1);
    CHECK_EQ(text_fold_compare(L"BETA", L"alpha"), 1);
    CHECK_EQ(text_fold_compare(L"same", L"same"), 0);
    CHECK_EQ(text_fold_compare(L"abc", L"ABD"), -1);
    // Folded ties fall back to an exact lexicographic compare.
    CHECK_EQ(text_fold_compare(L"Alpha", L"alpha"), -1);
    CHECK_EQ(text_fold_compare(L"alpha", L"Alpha"), 1);
    // Natural ordering: numeric runs by value, separators ignored.
    CHECK(text_fold_compare(L"Track 2", L"Track 10") < 0);
    CHECK(text_fold_compare(L"vol  (1)", L"vol  (2)") < 0);
    CHECK(text_fold_compare(L"vol  (2)", L"vol  (10)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion vol  (113)",
                            L"Trance In Motion vol (114)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion vol (120)",
                            L"Trance In Motion vol.(121)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion vol.(280)",
                            L"Trance In Motion Vol.281 (2019)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion Vol.299 (2020)",
                            L"Trance In Motion Vol.300 (2020)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion (Loved Ones We've Lost) Mix",
                            L"Trance In Motion vol  (1)") < 0);
    CHECK(text_fold_compare(L"Trance In Motion (Still The Only Thing On My Mind) Mix",
                            L"Trance In Motion vol  (1)") < 0);

    // Name ordering: numbered names first by default, toggleable globally.
    CHECK(text_numbered_first());
    CHECK(text_name_compare(L"Trance In Motion vol  (1)",
                            L"Trance In Motion (Loved Ones We've Lost) Mix") < 0);
    CHECK(text_name_compare(L"Trance In Motion vol  (1)",
                            L"Trance In Motion (Still The Only Thing On My Mind) Mix") < 0);
    CHECK(text_name_compare(L"Trance In Motion vol  (10)",
                            L"Trance In Motion vol  (2)") > 0);
    CHECK(text_name_compare(L"CD1", L"Bonus") < 0);
    CHECK(text_name_compare(L"(01) Intro", L"Outro") < 0);
    // Digits inside media extensions are not numbering tokens.
    CHECK(text_name_compare(L"a.flac", L"z.mp3") < 0);
    CHECK(text_name_compare(L"a.wav", L"z.m4a") < 0);
    CHECK(text_name_compare(L"Vol.2", L"Bonus") < 0);
    // Shared parent path digits must not mask numbered-first on the leaf.
    CHECK(text_path_compare(
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (1)",
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion (Loved Ones We've Lost) Mix") <
          0);
    CHECK(text_path_compare(
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (2)",
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (10)") < 0);
    text_set_numbered_first(false);
    CHECK(!text_numbered_first());
    CHECK(text_name_compare(L"Trance In Motion (Loved Ones We've Lost) Mix",
                            L"Trance In Motion vol  (1)") < 0);
    CHECK(text_name_compare(L"Bonus", L"CD1") < 0);
    CHECK(text_name_compare(L"Trance In Motion vol  (2)",
                            L"Trance In Motion vol  (10)") < 0);
    CHECK(text_path_compare(
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion (Loved Ones We've Lost) Mix",
              L"F:\\Music\\Trance In Motion 1-300\\Trance In Motion vol  (1)") < 0);
    text_set_numbered_first(true);
    CHECK(text_numbered_first());

    CHECK_EQ(path_trimmed_dir(L"C:\\Music\\Rock\\\\"), std::wstring(L"C:\\Music\\Rock"));
    CHECK_EQ(path_trimmed_dir(L"C:/Music/Rock/"), std::wstring(L"C:/Music/Rock"));
    CHECK_EQ(path_trimmed_dir(L"F:\\"), std::wstring(L"F:\\"));
    CHECK_EQ(path_trimmed_dir(L"F:\\\\"), std::wstring(L"F:\\"));
    CHECK_EQ(path_trimmed_dir(L""), std::wstring(L""));

    CHECK_EQ(path_display_name(L"F:\\A\\B\\"), std::wstring(L"B"));
    CHECK_EQ(path_display_name(L"F:/A/B"), std::wstring(L"B"));
    CHECK_EQ(path_display_name(L"F:\\"), std::wstring(L"F:\\"));
    CHECK_EQ(path_display_name(L"song.mp3"), std::wstring(L"song.mp3"));
    CHECK_EQ(path_display_name(L""), std::wstring(L""));

    CHECK_EQ(path_fold_key(L"C:/Music/Rock/"), std::wstring(L"c:\\music\\rock"));
    CHECK_EQ(path_fold_key(L"C:\\M\u00DASICA\\Rock"), std::wstring(L"c:\\m\u00FAsica\\rock"));
    CHECK(path_equals(L"C:/Music/Rock/", L"c:\\music\\rock"));
    CHECK(!path_equals(L"C:\\Music\\Rock", L"C:\\Music\\Rock2"));

    CHECK(path_is_within_folder(L"C:\\Music\\Rock\\a.mp3", L"C:\\Music\\Rock"));
    CHECK(path_is_within_folder(L"C:\\Music\\Rock\\a.mp3", L"C:/MUSIC/rock/"));
    CHECK(path_is_within_folder(L"C:\\Music\\Rock", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"C:\\Music\\Rocky\\a.mp3", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"D:\\Music\\Rock\\a.mp3", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"", L"C:\\Music\\Rock"));
    CHECK(!path_is_within_folder(L"C:\\Music\\Rock\\a.mp3", L""));
    CHECK(path_is_within_folder(L"F:\\song.mp3", L"F:\\"));

    CHECK_EQ(parent_folder_path(L"C:\\Music\\Rock"), std::wstring(L"C:\\Music"));
    CHECK_EQ(parent_folder_path(L"C:\\Music"), std::wstring(L"C:\\"));
    CHECK_EQ(parent_folder_path(L"C:\\"), std::wstring(L""));
    CHECK_EQ(parent_folder_path(L"F:\\Album\\"), std::wstring(L"F:\\"));
    CHECK_EQ(parent_folder_path(L"relative"), std::wstring(L""));
    CHECK_EQ(parent_folder_path(L""), std::wstring(L""));
}

void test_sections()
{
    auto mk = [](const wchar_t* path, const wchar_t* artist, const wchar_t* album,
                 const wchar_t* album_artist, int64_t root_id) {
        Track t;
        t.path = path;
        t.artist = artist != nullptr ? artist : L"";
        t.album = album != nullptr ? album : L"";
        t.album_artist = album_artist != nullptr ? album_artist : L"";
        t.root_id = root_id;
        return t;
    };

    Track both = mk(L"C:\\Music\\AlbumA\\01.mp3", L"Artist X", L"Album A", nullptr, -1);
    const TrackSection s = track_section_for_track(both);
    CHECK_EQ(s.key, L"f:" + path_fold_key(L"C:\\Music\\AlbumA"));
    CHECK_EQ(s.label, std::wstring(L"Artist X - Album A"));

    Track album_only = mk(L"C:\\Music\\AlbumA\\02.mp3", L"", L"Album A", nullptr, -1);
    CHECK_EQ(track_section_for_track(album_only).key, s.key);
    CHECK_EQ(track_section_for_track(album_only).label, std::wstring(L"Album A"));

    Track artist_fallback = mk(L"C:\\Music\\AlbumA\\03.mp3", L"  ", L"Album A", L"Various", -1);
    CHECK_EQ(track_section_for_track(artist_fallback).label, std::wstring(L"Various - Album A"));

    Track folder_label = mk(L"C:\\Music\\Folder Leaf\\04.mp3", L"", L"", nullptr, -1);
    const TrackSection leaf_section = track_section_for_track(folder_label);
    CHECK_EQ(leaf_section.key, L"f:" + path_fold_key(L"C:\\Music\\Folder Leaf"));
    CHECK_EQ(leaf_section.label, std::wstring(L"Folder Leaf"));

    Track no_parent = mk(L"loose.mp3", L"", L"", nullptr, -1);
    const TrackSection fallback = track_section_for_track(no_parent);
    CHECK_EQ(fallback.key, std::wstring(L"a:\x1f"));
    CHECK_EQ(fallback.label, std::wstring(L"Unknown album"));
    Track no_parent_artist = mk(L"loose.mp3", L"Some Artist", L"", nullptr, -1);
    CHECK_EQ(track_section_for_track(no_parent_artist).label, std::wstring(L"Unknown album"));
    Track no_parent_fields = mk(L"loose.mp3", L"Some Artist", L"Disc", nullptr, -1);
    CHECK_EQ(track_section_for_track(no_parent_fields).key,
             std::wstring(L"a:some artist\x1f" L"disc"));

    const std::vector<std::wstring> roots = {L"C:\\Music"};
    SmartViewOptions opts;
    opts.roots = &roots;
    opts.folder_fallback = true;
    Track folder_fallback = mk(L"C:\\Music\\Band\\Record\\Disc 1\\01.mp3", L"", L"", nullptr, 0);
    const TrackSection eff = track_section_for_track(folder_fallback, opts);
    CHECK_EQ(eff.key, L"f:" + path_fold_key(L"C:\\Music\\Band\\Record\\Disc 1"));
    CHECK_EQ(eff.label, std::wstring(L"Band - Record"));
    SmartViewOptions no_fallback;
    no_fallback.roots = &roots;
    no_fallback.folder_fallback = false;
    CHECK_EQ(track_section_for_track(folder_fallback, no_fallback).label, std::wstring(L"Disc 1"));

    const std::vector<Track> ordered = {
        mk(L"C:\\Music\\AlbumA\\01.mp3", L"Artist X", L"Album A", nullptr, -1),
        mk(L"C:\\Music\\AlbumA\\02.mp3", L"Other", L"Other Album", nullptr, -1),
        mk(L"C:\\Music\\AlbumB\\01.mp3", L"Artist Y", L"Album B", nullptr, -1),
        mk(L"C:\\Music\\AlbumA\\03.mp3", L"Artist X", L"Album A", nullptr, -1),
    };
    const std::vector<TrackSectionSpan> spans = build_track_sections(ordered);
    CHECK_EQ(spans.size(), static_cast<size_t>(3));
    if (spans.size() == 3) {
        CHECK_EQ(spans[0].row_start, static_cast<size_t>(0));
        CHECK_EQ(spans[0].key, L"f:" + path_fold_key(L"C:\\Music\\AlbumA"));
        CHECK_EQ(spans[0].label, std::wstring(L"Artist X - Album A"));
        CHECK_EQ(spans[1].row_start, static_cast<size_t>(2));
        CHECK_EQ(spans[1].key, L"f:" + path_fold_key(L"C:\\Music\\AlbumB"));
        CHECK_EQ(spans[1].label, std::wstring(L"Artist Y - Album B"));
        CHECK_EQ(spans[2].row_start, static_cast<size_t>(3));
        CHECK_EQ(spans[2].key, spans[0].key);
        CHECK_EQ(spans[2].label, std::wstring(L"Artist X - Album A"));
    }
    CHECK(build_track_sections({}).empty());

    // Queue group headers: only a local file with a real album tag shows
    // one. Label is "Artist - Album" with an effective artist, else album.
    const QueueGroup local_both = queue_group_for_track(both);
    CHECK(local_both.show);
    CHECK_EQ(local_both.label, std::wstring(L"Artist X - Album A"));
    CHECK_EQ(local_both.key, std::wstring(L"a:artist x\x1f" L"album a"));
    const QueueGroup local_album_only = queue_group_for_track(album_only);
    CHECK(local_album_only.show);
    CHECK_EQ(local_album_only.label, std::wstring(L"Album A"));
    const QueueGroup local_va = queue_group_for_track(artist_fallback);
    CHECK(local_va.show);
    CHECK_EQ(local_va.label, std::wstring(L"Various - Album A"));

    // Untagged local tracks (folder leaf or not) never show a header --
    // and never an "Unknown album" one.
    CHECK(!queue_group_for_track(folder_label).show);
    CHECK(queue_group_for_track(folder_label).label.empty());
    CHECK(!queue_group_for_track(no_parent).show);
    CHECK(!queue_group_for_track(no_parent_artist).show);
    Track blank_album = mk(L"C:\\Music\\AlbumA\\05.mp3", L"Artist X", L"  ", nullptr, -1);
    CHECK(!queue_group_for_track(blank_album).show);
    Track unknown_album = mk(L"C:\\Music\\AlbumA\\06.mp3", L"Artist X", L"Unknown Album", nullptr, -1);
    CHECK(!queue_group_for_track(unknown_album).show);

    // YouTube tracks carry a synthetic playlist title as their album:
    // no header, for songs and playlist tracks alike.
    Track yt_song = mk(L"youtube:abc123", L"Channel", L"", nullptr, -1);
    CHECK(!queue_group_for_track(yt_song).show);
    Track yt_playlist = mk(L"youtube:def456", L"Channel", L"Some Playlist", nullptr, -1);
    CHECK(!queue_group_for_track(yt_playlist).show);
    CHECK(queue_group_for_track(yt_playlist).label.empty());

    // Radio stations: stream paths never show a header, even if an album
    // field were populated; scheme matching is case-insensitive.
    Track radio = mk(L"http://stream.example.com/live", L"", L"Some Group", nullptr, -1);
    CHECK(!queue_group_for_track(radio).show);
    Track radio_upper = mk(L"HTTPS://stream.example.com/live", L"", L"Some Group", nullptr, -1);
    CHECK(!queue_group_for_track(radio_upper).show);
}

void test_library_sort()
{
    auto mk = [](const wchar_t* path, const wchar_t* title, const wchar_t* artist, const wchar_t* album,
                 const wchar_t* ext, double duration, uint32_t bitrate, uint64_t size) {
        Track t;
        t.path = path;
        t.title = title;
        t.artist = artist;
        t.album = album;
        t.format_ext = ext;
        t.duration_sec = duration;
        t.bitrate_kbps = bitrate;
        t.file_size = size;
        return t;
    };

    const Track a = mk(L"C:\\Music\\b.flac", L"Beta", L"Zed", L"Two", L"flac", 100.0, 900, 300);
    const Track b = mk(L"C:\\Music\\a.mp3", L"alpha", L"Zed", L"One", L"mp3", 100.0, 128, 100);
    const Track c = mk(L"C:\\Music\\c.mp3", L"Alpha", L"Amy", L"One", L"", 200.0, 320, 200);

    const TrackSortFields fa = make_track_sort_fields(a);
    const TrackSortFields fb = make_track_sort_fields(b);
    const TrackSortFields fc = make_track_sort_fields(c);
    CHECK_EQ(fa.title, std::wstring(L"beta"));
    CHECK_EQ(fb.title, std::wstring(L"alpha"));
    CHECK_EQ(fa.artist, std::wstring(L"zed"));
    CHECK_EQ(fa.path, std::wstring(L"c:\\music\\b.flac"));
    CHECK_EQ(fa.name, std::wstring(L"b.flac"));
    CHECK_EQ(fc.format_ext, std::wstring(L"mp3"));
    CHECK_EQ(make_track_sort_fields(c, false).format_ext, std::wstring(L""));
    CHECK(track_sort_key_from_column(0) == TrackSortKey::Title);
    CHECK(track_sort_key_from_column(1) == TrackSortKey::Artist);
    CHECK(track_sort_key_from_column(5) == TrackSortKey::Path);
    CHECK(track_sort_key_from_column(99) == TrackSortKey::Title);

    Track blank;
    blank.path = L"C:\\Music\\My Song.FLAC";
    const TrackSortFields fblank = make_track_sort_fields(blank);
    CHECK_EQ(fblank.title, std::wstring(L"my song"));
    CHECK_EQ(fblank.artist, std::wstring(L"unknown artist"));
    CHECK_EQ(fblank.album, std::wstring(L"unknown album"));
    CHECK_EQ(fblank.name, std::wstring(L"my song.flac"));
    CHECK_EQ(fblank.format_ext, std::wstring(L"flac"));
    CHECK_EQ(fblank.exact_path, std::wstring(L"C:\\Music\\My Song.FLAC"));

    // Direction applies to the primary key only; ties sort ascending by title.
    CHECK(compare_track_sort_fields(fa, fc, TrackSortKey::Duration, false) < 0);
    CHECK(compare_track_sort_fields(fa, fc, TrackSortKey::Duration, true) > 0);
    CHECK(compare_track_sort_fields(fb, fa, TrackSortKey::Duration, false) < 0);
    CHECK(compare_track_sort_fields(fb, fa, TrackSortKey::Duration, true) < 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Title, false) > 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Title, true) < 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Bitrate, false) > 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Bitrate, true) < 0);
    CHECK(compare_track_sort_fields(fa, fb, TrackSortKey::Size, false) > 0);

    // Same title and folded path: exact path tie-break stays ascending.
    TrackSortFields x;
    x.title = L"same";
    x.path = L"c:\\music\\same.mp3";
    x.exact_path = L"C:\\Music\\Same.mp3";
    TrackSortFields y = x;
    y.exact_path = L"C:\\Music\\same.mp3";
    CHECK(compare_track_sort_fields(x, y, TrackSortKey::Title, false) < 0);
    CHECK(compare_track_sort_fields(x, y, TrackSortKey::Title, true) < 0);
    CHECK(compare_track_sort_fields(x, y, TrackSortKey::Duration, false) < 0);

    const std::vector<TrackSortFields> fields = {fb, fa, fc};
    CHECK(sort_track_indices(fields, TrackSortKey::Title, false) == std::vector<uint32_t>({0, 2, 1}));
    CHECK(sort_track_indices(fields, TrackSortKey::Title, true) == std::vector<uint32_t>({1, 0, 2}));
    CHECK(sort_track_indices(fields, TrackSortKey::Duration, false) == std::vector<uint32_t>({0, 1, 2}));
    CHECK(sort_track_indices(fields, TrackSortKey::Duration, true) == std::vector<uint32_t>({2, 0, 1}));

    TrackSortFields eq1;
    eq1.title = L"same";
    eq1.path = L"c:\\same.mp3";
    eq1.exact_path = L"C:\\same.mp3";
    eq1.duration_sec = 10.0;
    TrackSortFields eq2 = eq1;
    eq2.duration_sec = 99.0;
    const std::vector<TrackSortFields> ties = {eq2, eq1};
    CHECK_EQ(compare_track_sort_fields(ties[0], ties[1], TrackSortKey::Title, false), 0);
    CHECK(sort_track_indices(ties, TrackSortKey::Title, false) == std::vector<uint32_t>({0, 1}));

    TrackSortFields n2;
    n2.title = L"track 2";
    n2.path = L"c:\\music\\track 2.mp3";
    TrackSortFields n10;
    n10.title = L"track 10";
    n10.path = L"c:\\music\\track 10.mp3";
    CHECK(compare_track_sort_fields(n2, n10, TrackSortKey::Title, false) < 0);
    CHECK(compare_track_sort_fields(n2, n10, TrackSortKey::Title, true) > 0);

    const std::vector<Track> tracks = {a, b, c};
    CHECK(sort_track_indices(tracks, TrackSortKey::Duration, false) ==
          std::vector<uint32_t>({1, 0, 2}));
    CHECK(sort_track_indices(tracks, TrackSortKey::Duration, true) ==
          std::vector<uint32_t>({2, 1, 0}));
}

// Dev-mode identity: without --dev / *-DEV the process must behave exactly
// as the production build always did (prod folder leaf, dev flag off).
void test_dev_identity()
{
    CHECK(!lm_dev_mode());
    CHECK(std::wstring(lm_data_folder_name()) == L"LightMusic");
    lm_set_dev_mode(true);
    CHECK(lm_dev_mode());
    CHECK(std::wstring(lm_data_folder_name()) == L"LightMusic-DEV");
    lm_set_dev_mode(false);
    CHECK(!lm_dev_mode());
    CHECK(std::wstring(lm_data_folder_name()) == L"LightMusic");
}

void test_ui_scale()
{
    CHECK(resolve_ui_dpi(96, 1920, 1040, 1120, 720) == 96);
    CHECK(resolve_ui_dpi(96, 2560, 1400, 1120, 720) == 129);
    CHECK(resolve_ui_dpi(96, 3840, 2120, 1120, 720) == 196);
    CHECK(resolve_ui_dpi(144, 3840, 2120, 1120, 720) == 196);
    CHECK(resolve_ui_dpi(240, 3840, 2120, 1120, 720) == 240);
    CHECK(resolve_ui_dpi(96, 1366, 728, 1120, 720) == 88);
    CHECK(resolve_ui_dpi(144, 0, 0, 1120, 720) == 144);
}

} // namespace

void run_core_tests()
{
    test_formatting();
    test_track_display();
    test_track_queue_display();
    test_settings();
    test_scan();
    test_library();
    test_cache();
    test_queue_basic();
    test_queue_shuffle();
    test_queue_mutations();
    test_queue_snapshot();
    test_tags_media();
    test_utf8_helpers();
    test_text_fold_and_paths();
    test_sections();
    test_library_sort();
    test_dev_identity();
    test_ui_scale();
}
