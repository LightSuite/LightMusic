#pragma once

// Shared synthetic media fixture builders and byte helpers used by the
// core/tag/artwork test translation units. Inline so every TU can include it
// without ODR violations; byte layouts must stay identical to real decoders.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

// ---------------------------------------------------------------------------
// Byte building helpers
// ---------------------------------------------------------------------------

inline void put_str(std::vector<uint8_t>& v, const char* s)
{
    while (*s != '\0') {
        v.push_back(static_cast<uint8_t>(*s++));
    }
}

inline void append(std::vector<uint8_t>& dst, const std::vector<uint8_t>& src)
{
    dst.insert(dst.end(), src.begin(), src.end());
}

inline void put_le16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(static_cast<uint8_t>(x & 0xFF));
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
}

inline void put_le32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int i = 0; i < 4; ++i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

inline void put_le64(std::vector<uint8_t>& v, uint64_t x)
{
    for (int i = 0; i < 8; ++i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

inline void put_be16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(static_cast<uint8_t>((x >> 8) & 0xFF));
    v.push_back(static_cast<uint8_t>(x & 0xFF));
}

inline void put_be32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int i = 3; i >= 0; --i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

inline void put_be64(std::vector<uint8_t>& v, uint64_t x)
{
    for (int i = 7; i >= 0; --i) {
        v.push_back(static_cast<uint8_t>((x >> (8 * i)) & 0xFF));
    }
}

inline void put_syncsafe(std::vector<uint8_t>& v, uint32_t x)
{
    v.push_back(static_cast<uint8_t>((x >> 21) & 0x7F));
    v.push_back(static_cast<uint8_t>((x >> 14) & 0x7F));
    v.push_back(static_cast<uint8_t>((x >> 7) & 0x7F));
    v.push_back(static_cast<uint8_t>(x & 0x7F));
}

inline std::vector<uint8_t> syncsafe_bytes(uint32_t v)
{
    return { static_cast<uint8_t>((v >> 21) & 0x7F), static_cast<uint8_t>((v >> 14) & 0x7F),
             static_cast<uint8_t>((v >> 7) & 0x7F), static_cast<uint8_t>(v & 0x7F) };
}

inline void write_le32_at(std::vector<uint8_t>& v, size_t off, uint32_t x)
{
    for (int i = 0; i < 4; ++i) {
        v[off + static_cast<size_t>(i)] = static_cast<uint8_t>((x >> (8 * i)) & 0xFF);
    }
}

inline void write_be32_at(std::vector<uint8_t>& v, size_t off, uint32_t x)
{
    for (int i = 0; i < 4; ++i) {
        v[off + static_cast<size_t>(i)] = static_cast<uint8_t>((x >> (8 * (3 - i))) & 0xFF);
    }
}

inline std::vector<uint8_t> utf16le(const std::wstring& s, bool bom)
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

inline std::filesystem::path make_core_test_dir(const wchar_t* name)
{
    std::error_code ec;
    std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        base = std::filesystem::path(L".");
    }
    wchar_t buf[32];
    std::swprintf(buf, 32, L"lm_core_%lu_%llu", static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(GetTickCount64()));
    std::filesystem::path dir = base / (std::wstring(buf) + L"_" + name);
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

inline bool write_bytes(const std::filesystem::path& path, const std::vector<uint8_t>& data)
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

inline Id3FrameSpec text_frame(const char* id, uint8_t encoding, const std::wstring& text)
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

inline std::vector<uint8_t> build_id3v2(uint8_t version, bool extended_header,
                                        const std::vector<Id3FrameSpec>& frames)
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

inline std::vector<uint8_t> mpeg_frame_128_44100_stereo(bool first_with_xing, uint32_t xing_frames)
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

inline std::vector<uint8_t> build_id3v1(const char* title, const char* artist, const char* album,
                                        const char* year, uint8_t track)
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

inline std::vector<uint8_t> build_wav(bool with_info)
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

inline void put_extended80(std::vector<uint8_t>& v, double value)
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

inline std::vector<uint8_t> build_aiff(const char* form_type, bool with_comp, const char* comp,
                                       uint16_t channels, uint32_t frames, uint16_t sample_size,
                                       double rate)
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

inline std::vector<uint8_t> build_flac(uint32_t rate, uint32_t channels, uint32_t bits,
                                       uint64_t total_samples)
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
        "TITLE=Flac Title", "ARTIST=Flac Artist", "ALBUM=Flac Album",
        "ALBUMARTIST=Flac Album Artist", "GENRE=Jazz", "TRACKNUMBER=7/12", "DATE=2019-04-02"};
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

inline std::vector<uint8_t> ogg_page(uint8_t header_type, uint64_t granule, uint32_t serial,
                                     uint32_t seq, const std::vector<uint8_t>& packet)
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

inline std::vector<uint8_t> vorbis_id_packet(uint8_t channels, uint32_t rate)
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

inline std::vector<uint8_t> vorbis_comment_packet(const std::vector<std::string>& comments)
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

inline std::vector<uint8_t> opus_head_packet(uint8_t channels, uint16_t pre_skip)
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

inline std::vector<uint8_t> opus_tags_packet(const std::vector<std::string>& comments)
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

inline std::vector<uint8_t> mp4_atom(const char* type, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    put_be32(v, static_cast<uint32_t>(8 + payload.size()));
    put_str(v, type);
    v.insert(v.end(), payload.begin(), payload.end());
    return v;
}

inline std::vector<uint8_t> mp4_atom64(const char* type, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v;
    put_be32(v, 1);
    put_str(v, type);
    put_be64(v, static_cast<uint64_t>(16 + payload.size()));
    v.insert(v.end(), payload.begin(), payload.end());
    return v;
}

inline std::vector<uint8_t> mp4_data_atom(uint32_t data_type, const std::vector<uint8_t>& value)
{
    std::vector<uint8_t> payload;
    put_be32(payload, data_type);
    put_be32(payload, 0);
    payload.insert(payload.end(), value.begin(), value.end());
    return mp4_atom("data", payload);
}

inline std::vector<uint8_t> mp4_text_item(const char* type, uint32_t data_type,
                                          const std::string& text)
{
    std::vector<uint8_t> value(text.begin(), text.end());
    return mp4_atom(type, mp4_data_atom(data_type, value));
}

inline std::vector<uint8_t> build_m4a(bool use_alac, bool large_moov)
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
    const std::vector<uint8_t> moov_atom =
        large_moov ? mp4_atom64("moov", moov_payload) : mp4_atom("moov", moov_payload);
    file.insert(file.end(), moov_atom.begin(), moov_atom.end());
    const std::vector<uint8_t> mdat_atom = mp4_atom("mdat", std::vector<uint8_t>(2048, 0));
    file.insert(file.end(), mdat_atom.begin(), mdat_atom.end());
    return file;
}

inline constexpr uint8_t kGuidHeader[16] = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11,
                                            0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
inline constexpr uint8_t kGuidFileProps[16] = {0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11,
                                               0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65};
inline constexpr uint8_t kGuidContentDesc[16] = {0x75, 0xB2, 0x26, 0x33, 0x66, 0x8E, 0x11, 0xCF,
                                                 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
inline constexpr uint8_t kGuidExtContentDesc[16] = {0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11,
                                                    0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50};

inline std::vector<uint8_t> asf_object(const uint8_t* guid, const std::vector<uint8_t>& payload)
{
    std::vector<uint8_t> v(guid, guid + 16);
    put_le64(v, static_cast<uint64_t>(24 + payload.size()));
    v.insert(v.end(), payload.begin(), payload.end());
    return v;
}

inline std::vector<uint8_t> build_wma()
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

inline std::vector<uint8_t> build_adts()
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
