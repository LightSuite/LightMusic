#include "test_core_common.h"

namespace core_tests {

void test_tags_media()
{
    const fs::path dir = make_core_test_dir(L"tags");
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

} // namespace core_tests
