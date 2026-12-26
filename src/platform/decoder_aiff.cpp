#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "platform/decoder_internal.h"

namespace {

enum class SampleKind { SInt, Float };

struct PcmLayout {
    SampleKind kind = SampleKind::SInt;
    int bits = 16;
    bool big_endian = true;
    bool unsigned8 = false;
    uint32_t channels = 0;
    uint32_t rate = 0;
    uint64_t total_frames = 0;
    uint64_t data_offset = 0;
    uint32_t frame_bytes = 0;
    double duration = 0.0;
};

uint16_t rd16(const uint8_t* p, bool be)
{
    if (be)
        return static_cast<uint16_t>((static_cast<uint32_t>(p[0]) << 8) | static_cast<uint32_t>(p[1]));
    return static_cast<uint16_t>(static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8));
}

uint32_t rd32(const uint8_t* p, bool be)
{
    if (be) {
        return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
               (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
    }
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint64_t rd64(const uint8_t* p, bool be)
{
    uint64_t v = 0;
    if (be) {
        for (int i = 0; i < 8; ++i)
            v = (v << 8) | static_cast<uint64_t>(p[i]);
    } else {
        for (int i = 7; i >= 0; --i)
            v = (v << 8) | static_cast<uint64_t>(p[i]);
    }
    return v;
}

bool read_exact(FILE* f, void* buf, size_t n)
{
    if (n == 0)
        return true;
    return fread(buf, 1, n, f) == n;
}

uint64_t file_size_of(FILE* f)
{
    __int64 cur = _ftelli64(f);
    if (_fseeki64(f, 0, SEEK_END) != 0)
        return 0;
    __int64 end = _ftelli64(f);
    if (_fseeki64(f, cur, SEEK_SET) != 0)
        return 0;
    return end > 0 ? static_cast<uint64_t>(end) : 0;
}

// AIFF sample rate is a 10-byte big-endian IEEE 754 extended precision value.
bool read_extended80(const uint8_t b[10], double& out)
{
    int sign = (b[0] & 0x80) ? -1 : 1;
    int exp = (static_cast<int>(b[0] & 0x7F) << 8) | static_cast<int>(b[1]);
    uint64_t mant = 0;
    for (int i = 2; i < 10; ++i)
        mant = (mant << 8) | static_cast<uint64_t>(b[i]);
    if (exp == 0 && mant == 0) {
        out = 0.0;
        return true;
    }
    if (exp == 0x7FFF)
        return false;
    double value;
    if (exp == 0) {
        // Denormal (pseudo-denormal handled the same way).
        value = std::ldexp(static_cast<double>(mant), 1 - 16383 - 63);
    } else {
        value = std::ldexp(static_cast<double>(mant), exp - 16383 - 63);
    }
    if (!std::isfinite(value))
        return false;
    out = sign < 0 ? -value : value;
    return true;
}

class PcmStreamDecoder final : public AudioDecoder {
public:
    ~PcmStreamDecoder() override { close(); }

    bool open(const std::wstring& path, std::wstring& error, const DecoderOpenInfo&) override
    {
        close();
        error.clear();
        FILE* f = _wfopen(path.c_str(), L"rb");
        if (!f) {
            error = L"Failed to open file";
            return false;
        }
        uint8_t hdr[12] = {};
        if (!read_exact(f, hdr, sizeof(hdr))) {
            fclose(f);
            error = L"Failed to open file";
            return false;
        }
        bool ok = false;
        if (std::memcmp(hdr, "FORM", 4) == 0 &&
            (std::memcmp(hdr + 8, "AIFF", 4) == 0 || std::memcmp(hdr + 8, "AIFC", 4) == 0)) {
            ok = parse_aiff(f, hdr + 8, error);
        } else if (std::memcmp(hdr, "RIFF", 4) == 0 && std::memcmp(hdr + 8, "WAVE", 4) == 0) {
            ok = parse_wav(f, error);
        } else {
            error = L"Unsupported format";
        }
        if (!ok) {
            fclose(f);
            return false;
        }
        f_ = f;
        cur_frame_ = 0;
        fmt_.sample_rate = layout_.rate;
        fmt_.channels = layout_.channels;
        fmt_.duration_sec = layout_.duration;
        return true;
    }

    DecodedFormat format() const override { return fmt_; }

    int read(float* out, uint32_t max_frames) override
    {
        if (!f_ || !out)
            return -1;
        if (max_frames == 0)
            return 0;
        if (cur_frame_ >= layout_.total_frames)
            return 0;
        uint64_t remaining = layout_.total_frames - cur_frame_;
        uint32_t want = static_cast<uint32_t>(
            std::min<uint64_t>(max_frames, std::min<uint64_t>(remaining, kBlockFrames)));
        size_t bytes = static_cast<size_t>(want) * layout_.frame_bytes;
        if (scratch_.size() < bytes)
            scratch_.resize(bytes);
        size_t got = fread(scratch_.data(), layout_.frame_bytes, want, f_);
        if (got == 0) {
            if (std::ferror(f_))
                return -1;
            // Truncated file: treat the missing tail as end of stream.
            cur_frame_ = layout_.total_frames;
            return 0;
        }
        convert(scratch_.data(), out, static_cast<uint32_t>(got));
        cur_frame_ += got;
        return static_cast<int>(got);
    }

    bool seek(double seconds) override
    {
        if (!f_ || layout_.rate == 0)
            return false;
        if (!(seconds >= 0.0))
            seconds = 0.0;
        double target = std::floor(seconds * static_cast<double>(layout_.rate) + 0.5);
        uint64_t frame;
        if (!(target >= 0.0))
            frame = 0;
        else if (target >= static_cast<double>(layout_.total_frames))
            frame = layout_.total_frames;
        else
            frame = static_cast<uint64_t>(target);
        uint64_t offset = layout_.data_offset + frame * layout_.frame_bytes;
        if (offset > 0x7FFFFFFFFFFFFFFFull)
            return false;
        if (_fseeki64(f_, static_cast<__int64>(offset), SEEK_SET) != 0)
            return false;
        cur_frame_ = frame;
        return true;
    }

    void close() override
    {
        if (f_) {
            fclose(f_);
            f_ = nullptr;
        }
        layout_ = PcmLayout{};
        fmt_ = DecodedFormat{};
        cur_frame_ = 0;
        scratch_.clear();
    }

private:
    static constexpr uint32_t kBlockFrames = 4096;

    void convert(const uint8_t* src, float* dst, uint32_t frames) const
    {
        const uint32_t ch = layout_.channels;
        const uint32_t bps = layout_.frame_bytes / ch;
        const bool be = layout_.big_endian;
        size_t out_index = 0;
        for (uint32_t f = 0; f < frames; ++f) {
            const uint8_t* frame = src + static_cast<size_t>(f) * layout_.frame_bytes;
            for (uint32_t c = 0; c < ch; ++c) {
                const uint8_t* p = frame + static_cast<size_t>(c) * bps;
                float v = 0.0f;
                if (layout_.kind == SampleKind::Float) {
                    if (layout_.bits == 32 && bps == 4) {
                        uint32_t u = rd32(p, be);
                        float fv;
                        std::memcpy(&fv, &u, sizeof(fv));
                        v = std::isfinite(fv) ? fv : 0.0f;
                    } else if (layout_.bits == 64 && bps == 8) {
                        uint64_t u = rd64(p, be);
                        double dv;
                        std::memcpy(&dv, &u, sizeof(dv));
                        v = std::isfinite(dv) ? static_cast<float>(dv) : 0.0f;
                    }
                } else {
                    switch (layout_.bits) {
                    case 8:
                        if (layout_.unsigned8)
                            v = static_cast<float>(static_cast<int>(p[0]) - 128) / 128.0f;
                        else
                            v = static_cast<float>(static_cast<int8_t>(p[0])) / 128.0f;
                        break;
                    case 16:
                        v = static_cast<float>(static_cast<int16_t>(rd16(p, be))) / 32768.0f;
                        break;
                    case 24: {
                        uint32_t u;
                        if (be) {
                            u = (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) |
                                static_cast<uint32_t>(p[2]);
                        } else {
                            u = (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[1]) << 8) |
                                static_cast<uint32_t>(p[0]);
                        }
                        if (u & 0x800000u)
                            u |= 0xFF000000u;
                        v = static_cast<float>(static_cast<int32_t>(u)) / 8388608.0f;
                        break;
                    }
                    case 32:
                        v = static_cast<float>(static_cast<int32_t>(rd32(p, be))) / 2147483648.0f;
                        break;
                    default:
                        break;
                    }
                }
                dst[out_index++] = v;
            }
        }
    }

    bool parse_aiff(FILE* f, const uint8_t* form_type, std::wstring& error)
    {
        const bool is_aifc = std::memcmp(form_type, "AIFC", 4) == 0;
        const uint64_t file_size = file_size_of(f);
        if (file_size < 12) {
            error = L"Malformed AIFF file";
            return false;
        }

        bool have_comm = false;
        bool have_ssnd = false;
        uint16_t channels = 0;
        uint16_t sample_size = 0;
        uint32_t num_frames = 0;
        double rate = 0.0;
        char comp[4] = { 'N', 'O', 'N', 'E' };
        uint64_t sound_start = 0;
        uint64_t sound_size = 0;

        for (;;) {
            uint64_t pos = static_cast<uint64_t>(_ftelli64(f));
            if (pos + 8 > file_size)
                break;
            uint8_t chdr[8];
            if (!read_exact(f, chdr, sizeof(chdr)))
                break;
            uint64_t csize = rd32(chdr + 4, true);
            uint64_t data_pos = pos + 8;

            if (std::memcmp(chdr, "COMM", 4) == 0) {
                if (csize < 18 || csize > 4096 || data_pos + csize > file_size) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                uint8_t buf[64];
                size_t want = static_cast<size_t>(std::min<uint64_t>(csize, sizeof(buf)));
                if (!read_exact(f, buf, want)) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                channels = rd16(buf, true);
                num_frames = rd32(buf + 2, true);
                sample_size = rd16(buf + 6, true);
                if (!read_extended80(buf + 8, rate)) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                if (is_aifc) {
                    if (csize < 22 || want < 22) {
                        error = L"Malformed AIFF file";
                        return false;
                    }
                    std::memcpy(comp, buf + 18, 4);
                } else {
                    std::memcpy(comp, "NONE", 4);
                }
                have_comm = true;
            } else if (std::memcmp(chdr, "SSND", 4) == 0) {
                if (csize < 8 || data_pos + 8 > file_size) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                uint8_t buf[8];
                if (!read_exact(f, buf, sizeof(buf))) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                uint32_t offset = rd32(buf, true);
                uint64_t declared = csize - 8;
                if (offset > declared) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                uint64_t start = data_pos + 8 + offset;
                if (start > file_size) {
                    error = L"Malformed AIFF file";
                    return false;
                }
                uint64_t in_chunk = declared - offset;
                uint64_t avail = file_size - start;
                sound_start = start;
                sound_size = std::min(in_chunk, avail);
                have_ssnd = true;
            }

            if (have_comm && have_ssnd)
                break;
            uint64_t next = data_pos + csize + (csize & 1);
            if (next <= pos || next >= file_size)
                break;
            if (_fseeki64(f, static_cast<__int64>(next), SEEK_SET) != 0)
                break;
        }

        if (!have_comm || !have_ssnd) {
            error = L"Malformed AIFF file";
            return false;
        }

        PcmLayout layout;
        layout.channels = channels;
        const bool is_none = std::memcmp(comp, "NONE", 4) == 0;
        const bool is_twos = std::memcmp(comp, "twos", 4) == 0;
        const bool is_sowt = std::memcmp(comp, "sowt", 4) == 0;
        const bool is_fl32 = std::memcmp(comp, "fl32", 4) == 0 || std::memcmp(comp, "FL32", 4) == 0;
        const bool is_fl64 = std::memcmp(comp, "fl64", 4) == 0 || std::memcmp(comp, "FL64", 4) == 0;
        if (is_none || is_twos) {
            layout.kind = SampleKind::SInt;
            layout.big_endian = true;
            layout.bits = sample_size;
        } else if (is_sowt) {
            layout.kind = SampleKind::SInt;
            layout.big_endian = false;
            layout.bits = sample_size;
        } else if (is_fl32) {
            layout.kind = SampleKind::Float;
            layout.big_endian = true;
            layout.bits = 32;
        } else if (is_fl64) {
            layout.kind = SampleKind::Float;
            layout.big_endian = true;
            layout.bits = 64;
        } else {
            error = L"Unsupported AIFF compression";
            return false;
        }

        if (layout.kind == SampleKind::SInt &&
            !(layout.bits == 8 || layout.bits == 16 || layout.bits == 24 || layout.bits == 32)) {
            error = L"Unsupported AIFF bit depth";
            return false;
        }
        if (layout.channels == 0 || layout.channels > 32) {
            error = L"Unsupported AIFF channel count";
            return false;
        }
        if (!(rate >= 1.0 && rate <= 1536000.0)) {
            error = L"Unsupported AIFF sample rate";
            return false;
        }
        layout.rate = static_cast<uint32_t>(std::llround(rate));
        if (layout.rate == 0) {
            error = L"Unsupported AIFF sample rate";
            return false;
        }
        layout.frame_bytes = layout.channels * static_cast<uint32_t>(layout.bits / 8);
        uint64_t frames_in_data = sound_size / layout.frame_bytes;
        uint64_t total = num_frames > 0 ? std::min<uint64_t>(num_frames, frames_in_data) : frames_in_data;
        if (total == 0) {
            error = L"AIFF file has no audio data";
            return false;
        }
        layout.total_frames = total;
        layout.data_offset = sound_start;
        layout.duration = static_cast<double>(total) / static_cast<double>(layout.rate);
        layout_ = layout;
        return true;
    }

    bool parse_wav(FILE* f, std::wstring& error)
    {
        const uint64_t file_size = file_size_of(f);
        if (file_size < 12) {
            error = L"Malformed WAV file";
            return false;
        }

        bool have_fmt = false;
        bool have_data = false;
        uint16_t tag = 0;
        uint16_t channels = 0;
        uint16_t block_align = 0;
        uint16_t bits = 0;
        uint32_t rate = 0;
        uint64_t data_pos = 0;
        uint64_t data_size = 0;

        for (;;) {
            uint64_t pos = static_cast<uint64_t>(_ftelli64(f));
            if (pos + 8 > file_size)
                break;
            uint8_t chdr[8];
            if (!read_exact(f, chdr, sizeof(chdr)))
                break;
            uint64_t csize = rd32(chdr + 4, false);
            uint64_t cdata = pos + 8;

            if (std::memcmp(chdr, "fmt ", 4) == 0) {
                if (csize < 16 || csize > 4096 || cdata + csize > file_size) {
                    error = L"Malformed WAV file";
                    return false;
                }
                uint8_t buf[64];
                size_t want = static_cast<size_t>(std::min<uint64_t>(csize, sizeof(buf)));
                if (!read_exact(f, buf, want)) {
                    error = L"Malformed WAV file";
                    return false;
                }
                tag = rd16(buf, false);
                channels = rd16(buf + 2, false);
                rate = rd32(buf + 4, false);
                block_align = rd16(buf + 12, false);
                bits = rd16(buf + 14, false);
                if (tag == 0xFFFE) {
                    if (csize < 40 || want < 40) {
                        error = L"Malformed WAV file";
                        return false;
                    }
                    uint16_t cb = rd16(buf + 16, false);
                    if (cb < 22) {
                        error = L"Malformed WAV file";
                        return false;
                    }
                    // The SubFormat GUID starts with the actual format tag.
                    tag = rd16(buf + 24, false);
                }
                have_fmt = true;
            } else if (std::memcmp(chdr, "data", 4) == 0) {
                uint64_t avail = file_size - cdata;
                data_pos = cdata;
                data_size = std::min<uint64_t>(csize, avail);
                have_data = true;
            }

            if (have_fmt && have_data)
                break;
            uint64_t next = cdata + csize + (csize & 1);
            if (next <= pos || next >= file_size)
                break;
            if (_fseeki64(f, static_cast<__int64>(next), SEEK_SET) != 0)
                break;
        }

        if (!have_fmt || !have_data) {
            error = L"Malformed WAV file";
            return false;
        }

        PcmLayout layout;
        if (tag == 1) {
            layout.kind = SampleKind::SInt;
            if (!(bits == 8 || bits == 16 || bits == 24 || bits == 32)) {
                error = L"Unsupported WAV bit depth";
                return false;
            }
        } else if (tag == 3) {
            layout.kind = SampleKind::Float;
            if (!(bits == 32 || bits == 64)) {
                error = L"Unsupported WAV bit depth";
                return false;
            }
        } else {
            error = L"Unsupported WAV format";
            return false;
        }
        if (channels == 0 || channels > 32) {
            error = L"Unsupported WAV channel count";
            return false;
        }
        if (rate == 0 || rate > 1536000) {
            error = L"Unsupported WAV sample rate";
            return false;
        }
        layout.bits = bits;
        layout.big_endian = false;
        layout.unsigned8 = (tag == 1 && bits == 8);
        layout.channels = channels;
        layout.rate = rate;
        layout.frame_bytes = static_cast<uint32_t>(channels) * static_cast<uint32_t>(bits / 8);
        if (block_align != 0 && block_align != layout.frame_bytes) {
            error = L"Malformed WAV file";
            return false;
        }
        uint64_t total = data_size / layout.frame_bytes;
        if (total == 0) {
            error = L"WAV file has no audio data";
            return false;
        }
        layout.total_frames = total;
        layout.data_offset = data_pos;
        layout.duration = static_cast<double>(total) / static_cast<double>(rate);
        layout_ = layout;
        return true;
    }

    FILE* f_ = nullptr;
    PcmLayout layout_;
    DecodedFormat fmt_;
    uint64_t cur_frame_ = 0;
    std::vector<uint8_t> scratch_;
};

} // namespace

std::unique_ptr<AudioDecoder> make_aiff_decoder()
{
    return std::unique_ptr<AudioDecoder>(new PcmStreamDecoder());
}

std::unique_ptr<AudioDecoder> make_wav_decoder()
{
    return std::unique_ptr<AudioDecoder>(new PcmStreamDecoder());
}
