#include "cache.h"

#include <charconv>
#include <cmath>
#include <limits>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

namespace {

constexpr size_t kFieldCount = 19;
constexpr size_t kStringFieldCount = 7;

void append_codepoint_utf8(std::string& out, uint32_t cp)
{
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

void append_codepoint_utf16(std::wstring& out, uint32_t cp)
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

std::string wide_to_utf8(const std::wstring& value)
{
    std::string out;
    out.reserve(value.size());
    size_t i = 0;
    while (i < value.size()) {
        uint32_t cp = static_cast<uint32_t>(value[i++]);
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (i < value.size()) {
                uint32_t lo = static_cast<uint32_t>(value[i]);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    ++i;
                } else {
                    cp = 0xFFFD;
                }
            } else {
                cp = 0xFFFD;
            }
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            cp = 0xFFFD;
        }
        append_codepoint_utf8(out, cp);
    }
    return out;
}

std::wstring utf8_to_wide(std::string_view value)
{
    std::wstring out;
    out.reserve(value.size());
    size_t i = 0;
    const size_t n = value.size();
    while (i < n) {
        uint8_t c = static_cast<uint8_t>(value[i]);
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
                uint8_t cc = static_cast<uint8_t>(value[i + k]);
                if ((cc & 0xC0) != 0x80) {
                    ok = false;
                    break;
                }
                cp = (cp << 6) | (cc & 0x3F);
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
        }
        if (!ok) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
            ++i;
            continue;
        }
        append_codepoint_utf16(out, cp);
        i += need + 1;
    }
    return out;
}

void append_escaped(std::string& out, const std::wstring& value)
{
    const std::string utf8 = wide_to_utf8(value);
    out.reserve(out.size() + utf8.size());
    for (char c : utf8) {
        switch (c) {
        case '\\':
            out += "\\\\";
            break;
        case '\t':
            out += "\\t";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\n':
            out += "\\n";
            break;
        default:
            out.push_back(c);
            break;
        }
    }
}

std::string unescape_to_utf8(std::string_view value)
{
    std::string out;
    out.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        char c = value[i];
        if (c == '\\' && i + 1 < value.size()) {
            char next = value[++i];
            switch (next) {
            case '\\':
                out.push_back('\\');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 'n':
                out.push_back('\n');
                break;
            default:
                out.push_back(next);
                break;
            }
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::wstring unescape_to_wide(std::string_view value)
{
    return utf8_to_wide(unescape_to_utf8(value));
}

void append_u64(std::string& out, uint64_t value)
{
    char buf[32];
    auto res = std::to_chars(buf, buf + sizeof(buf), value);
    out.append(buf, static_cast<size_t>(res.ptr - buf));
}

void append_i64(std::string& out, int64_t value)
{
    char buf[32];
    auto res = std::to_chars(buf, buf + sizeof(buf), value);
    out.append(buf, static_cast<size_t>(res.ptr - buf));
}

void append_double(std::string& out, double value)
{
    if (!std::isfinite(value) || value < 0.0) {
        value = 0.0;
    }
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec != std::errc()) {
        out.push_back('0');
        return;
    }
    out.append(buf, static_cast<size_t>(res.ptr - buf));
}

template <typename T>
bool parse_int_exact(std::string_view text, T& out)
{
    if (text.empty()) {
        return false;
    }
    T value{};
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    auto res = std::from_chars(begin, end, value);
    if (res.ec != std::errc() || res.ptr != end) {
        return false;
    }
    out = value;
    return true;
}

bool parse_double_exact(std::string_view text, double& out)
{
    if (text.empty()) {
        return false;
    }
    double value = 0.0;
    const char* begin = text.data();
    const char* end = text.data() + text.size();
    auto res = std::from_chars(begin, end, value);
    if (res.ec != std::errc() || res.ptr != end || !std::isfinite(value)) {
        return false;
    }
    if (value < 0.0) {
        value = 0.0;
    }
    out = value;
    return true;
}

std::string cache_header()
{
    return "LMCACHE " + std::to_string(kLibraryCacheVersion);
}

} // namespace

std::string serialize_library_cache(const std::vector<Track>& tracks)
{
    std::string out;
    out += cache_header();
    out.push_back('\n');
    append_u64(out, static_cast<uint64_t>(tracks.size()));
    out.push_back('\n');

    for (const Track& track : tracks) {
        append_escaped(out, track.path);
        out.push_back('\t');
        append_escaped(out, track.title);
        out.push_back('\t');
        append_escaped(out, track.artist);
        out.push_back('\t');
        append_escaped(out, track.album);
        out.push_back('\t');
        append_escaped(out, track.album_artist);
        out.push_back('\t');
        append_escaped(out, track.genre);
        out.push_back('\t');
        append_escaped(out, track.format_ext);
        out.push_back('\t');
        append_u64(out, track.track_no);
        out.push_back('\t');
        append_u64(out, track.year);
        out.push_back('\t');
        append_u64(out, track.sample_rate);
        out.push_back('\t');
        append_u64(out, track.channels);
        out.push_back('\t');
        append_u64(out, track.bitrate_kbps);
        out.push_back('\t');
        append_u64(out, track.bits_per_sample);
        out.push_back('\t');
        append_double(out, track.duration_sec);
        out.push_back('\t');
        append_u64(out, track.file_size);
        out.push_back('\t');
        append_i64(out, track.mtime_unix);
        out.push_back('\t');
        append_i64(out, track.root_id);
        out.push_back('\t');
        // ReplayGain stored as milli-dB; std::numeric_limits<int64_t>::min() marks an absent tag.
        append_i64(out, track.has_replaygain_track
                            ? static_cast<int64_t>(std::llround(track.replaygain_track_gain_db * 1000.0))
                            : std::numeric_limits<int64_t>::min());
        out.push_back('\t');
        append_i64(out, track.has_replaygain_album
                            ? static_cast<int64_t>(std::llround(track.replaygain_album_gain_db * 1000.0))
                            : std::numeric_limits<int64_t>::min());
        out.push_back('\n');
    }
    return out;
}

bool deserialize_library_cache(const std::string& data, std::vector<Track>& out_tracks)
{
    size_t pos = 0;
    auto next_line = [&data, &pos](std::string_view& line) -> bool {
        if (pos >= data.size()) {
            return false;
        }
        size_t newline = data.find('\n', pos);
        if (newline == std::string::npos) {
            line = std::string_view(data.data() + pos, data.size() - pos);
            pos = data.size();
        } else {
            line = std::string_view(data.data() + pos, newline - pos);
            pos = newline + 1;
        }
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        return true;
    };

    std::string_view line;
    if (!next_line(line) || line != cache_header()) {
        return false;
    }
    if (!next_line(line) || line.empty() || line.size() > 12) {
        return false;
    }
    for (char c : line) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    uint64_t count = 0;
    if (!parse_int_exact<uint64_t>(line, count)) {
        return false;
    }
    if (count > data.size() / 16) {
        return false;
    }

    std::vector<Track> tracks;
    tracks.reserve(static_cast<size_t>(count));

    for (uint64_t i = 0; i < count; ++i) {
        if (!next_line(line)) {
            return false;
        }
        std::string_view fields[kFieldCount];
        size_t field_count = 0;
        size_t start = 0;
        while (true) {
            size_t tab = line.find('\t', start);
            if (field_count >= kFieldCount) {
                return false;
            }
            if (tab == std::string_view::npos) {
                fields[field_count++] = line.substr(start);
                break;
            }
            fields[field_count++] = line.substr(start, tab - start);
            start = tab + 1;
        }
        if (field_count != kFieldCount) {
            return false;
        }

        Track track;
        track.path = unescape_to_wide(fields[0]);
        track.title = unescape_to_wide(fields[1]);
        track.artist = unescape_to_wide(fields[2]);
        track.album = unescape_to_wide(fields[3]);
        track.album_artist = unescape_to_wide(fields[4]);
        track.genre = unescape_to_wide(fields[5]);
        track.format_ext = unescape_to_wide(fields[6]);

        int64_t rg_track_mdb = 0;
        int64_t rg_album_mdb = 0;
        if (!parse_int_exact<uint32_t>(fields[7], track.track_no) ||
            !parse_int_exact<uint32_t>(fields[8], track.year) ||
            !parse_int_exact<uint32_t>(fields[9], track.sample_rate) ||
            !parse_int_exact<uint32_t>(fields[10], track.channels) ||
            !parse_int_exact<uint32_t>(fields[11], track.bitrate_kbps) ||
            !parse_int_exact<uint32_t>(fields[12], track.bits_per_sample) ||
            !parse_double_exact(fields[13], track.duration_sec) ||
            !parse_int_exact<uint64_t>(fields[14], track.file_size) ||
            !parse_int_exact<int64_t>(fields[15], track.mtime_unix) ||
            !parse_int_exact<int64_t>(fields[16], track.root_id) ||
            !parse_int_exact<int64_t>(fields[17], rg_track_mdb) ||
            !parse_int_exact<int64_t>(fields[18], rg_album_mdb)) {
            return false;
        }
        if (rg_track_mdb != std::numeric_limits<int64_t>::min()) {
            track.has_replaygain_track = true;
            track.replaygain_track_gain_db = static_cast<double>(rg_track_mdb) / 1000.0;
        }
        if (rg_album_mdb != std::numeric_limits<int64_t>::min()) {
            track.has_replaygain_album = true;
            track.replaygain_album_gain_db = static_cast<double>(rg_album_mdb) / 1000.0;
        }
        tracks.push_back(std::move(track));
    }

    // Only trailing line breaks are allowed after the last record.
    for (size_t i = pos; i < data.size(); ++i) {
        if (data[i] != '\r' && data[i] != '\n') {
            return false;
        }
    }

    out_tracks = std::move(tracks);
    return true;
}
