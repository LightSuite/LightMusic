#include "m3u.h"

#include <cmath>
#include <string_view>

#include "format.h"
#include "scan.h"
#include "text_util.h"
#include "utf8.h"

using text_util::is_ascii_alpha;
using text_util::is_ascii_digit;
using text_util::percent_decode_utf8;
using text_util::starts_with_ci;

namespace {

constexpr size_t kMaxM3uBytes = 16u * 1024u * 1024u;
constexpr size_t kMaxM3uEntries = 100000u;
constexpr size_t kMaxPathChars = 4096u;

// Decodes file:///C:/..., file://localhost/C:/... and file://server/share/...
// into a Windows path (slashes still forward at this point).
bool decode_file_url(const std::wstring& line, std::wstring& out)
{
    if (!starts_with_ci(line, L"file:"))
        return false;
    std::wstring rest = line.substr(5);
    if (rest.size() >= 2 && rest[0] == L'/' && rest[1] == L'/') {
        rest = rest.substr(2);
        const size_t slash = rest.find(L'/');
        const std::wstring authority = slash == std::wstring::npos ? rest : rest.substr(0, slash);
        std::wstring path = slash == std::wstring::npos ? std::wstring() : rest.substr(slash);
        if (!authority.empty() && to_lower_ascii(authority) != L"localhost") {
            path = L"\\\\" + authority + path;
        } else if (path.size() >= 3 && path[0] == L'/' && is_ascii_alpha(path[1]) && path[2] == L':') {
            path = path.substr(1);
        }
        out = percent_decode_utf8(path);
        return true;
    }
    // file:C:/path or file:/C:/path
    if (rest.size() >= 3 && rest[0] == L'/' && is_ascii_alpha(rest[1]) && rest[2] == L':')
        rest = rest.substr(1);
    out = percent_decode_utf8(rest);
    return true;
}

std::wstring normalize_windows_path(const std::wstring& raw, const std::wstring& base_dir)
{
    std::wstring p = raw;
    for (wchar_t& c : p) {
        if (c == L'/')
            c = L'\\';
    }
    if (p.empty())
        return p;

    bool drive = p.size() >= 2 && is_ascii_alpha(p[0]) && p[1] == L':';
    bool unc = p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\';

    if (drive && p.size() == 2)
        p.push_back(L'\\');
    else if (drive && p[2] != L'\\')
        p.insert(p.begin() + 2, L'\\');

    if (!drive && !unc && !base_dir.empty()) {
        std::wstring base = base_dir;
        for (wchar_t& c : base) {
            if (c == L'/')
                c = L'\\';
        }
        while (!base.empty() && base.back() == L'\\') {
            if (base.size() == 3 && base[1] == L':')
                break;
            if (base.size() == 2 && base[0] == L'\\' && base[1] == L'\\')
                break;
            base.pop_back();
        }
        if (!base.empty()) {
            if (!p.empty() && p[0] == L'\\')
                p = base + p;
            else
                p = base + L"\\" + p;
        }
    }

    std::wstring prefix;
    std::wstring rest;
    bool absolute = false;
    if (drive) {
        prefix = p.substr(0, 2) + L"\\";
        rest = p.substr(3);
        absolute = true;
    } else if (unc) {
        std::wstring body = p.substr(2);
        const size_t s1 = body.find(L'\\');
        if (s1 == std::wstring::npos) {
            return p;
        }
        const size_t s2 = body.find(L'\\', s1 + 1);
        if (s2 == std::wstring::npos) {
            prefix = L"\\\\" + body;
            rest.clear();
        } else {
            prefix = L"\\\\" + body.substr(0, s2);
            rest = body.substr(s2 + 1);
        }
        absolute = true;
    } else {
        rest = p;
        if (!rest.empty() && rest[0] == L'\\')
            rest = rest.substr(1);
    }

    std::vector<std::wstring> parts;
    size_t pos = 0;
    while (pos <= rest.size()) {
        const size_t sep = rest.find(L'\\', pos);
        const std::wstring seg =
            sep == std::wstring::npos ? rest.substr(pos) : rest.substr(pos, sep - pos);
        if (!seg.empty() && seg != L".") {
            if (seg == L"..") {
                if (!parts.empty() && parts.back() != L"..") {
                    parts.pop_back();
                } else if (!absolute) {
                    parts.push_back(seg);
                }
            } else {
                parts.push_back(seg);
            }
        }
        if (sep == std::wstring::npos)
            break;
        pos = sep + 1;
    }

    std::wstring out = prefix;
    if (!prefix.empty() && !parts.empty() && prefix.back() != L'\\')
        out.push_back(L'\\');
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0)
            out.push_back(L'\\');
        out += parts[i];
    }
    return out;
}

bool has_scheme(const std::wstring& line)
{
    const size_t p = line.find(L"://");
    return p != std::wstring::npos && p > 0;
}

bool valid_path_chars(const std::wstring& path)
{
    if (path.empty() || path.size() > kMaxPathChars)
        return false;
    for (size_t i = 0; i < path.size(); ++i) {
        const wchar_t c = path[i];
        const bool drive_colon = (i == 1 && is_ascii_alpha(path[0]) && c == L':');
        if (c < 0x20 || c == 0x7F)
            return false;
        if (c == L'<' || c == L'>' || c == L'"' || c == L'|' || c == L'?' || c == L'*')
            return false;
        if (c == L':' && !drive_colon)
            return false;
    }
    return true;
}

bool is_audio_file_path(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    const size_t name_start = slash == std::wstring::npos ? 0 : slash + 1;
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || dot <= name_start || dot + 1 >= path.size())
        return false;
    return is_supported_audio_ext(extension_of(path));
}

bool parse_extinf(const std::wstring& line, double& duration, std::wstring& title)
{
    // line starts with "#EXTINF:" (8 chars).
    const std::wstring body = line.substr(8);
    const size_t comma = body.find(L',');
    const std::wstring num = trim_ws(comma == std::wstring::npos ? body : body.substr(0, comma));
    size_t pos = 0;
    bool negative = false;
    if (pos < num.size() && (num[pos] == L'-' || num[pos] == L'+')) {
        negative = num[pos] == L'-';
        ++pos;
    }
    double value = 0.0;
    size_t digits = 0;
    while (pos < num.size() && is_ascii_digit(num[pos])) {
        value = value * 10.0 + static_cast<double>(num[pos] - L'0');
        ++pos;
        ++digits;
    }
    if (pos < num.size() && num[pos] == L'.') {
        ++pos;
        double scale = 0.1;
        while (pos < num.size() && is_ascii_digit(num[pos])) {
            value += static_cast<double>(num[pos] - L'0') * scale;
            scale *= 0.1;
            ++pos;
            ++digits;
        }
    }
    if (digits == 0)
        return false;
    if (!std::isfinite(value))
        return false;
    duration = negative ? -value : value;
    title = comma == std::wstring::npos ? std::wstring() : trim_ws(body.substr(comma + 1));
    return true;
}

std::wstring sanitize_metadata(const std::wstring& text)
{
    std::wstring out;
    out.reserve(text.size());
    bool last_space = false;
    for (wchar_t c : text) {
        if (c == L'\r' || c == L'\n' || c == L'\t') {
            if (!last_space)
                out.push_back(L' ');
            last_space = true;
            continue;
        }
        out.push_back(c);
        last_space = c == L' ';
    }
    return trim_ws(out);
}

} // namespace

std::string format_m3u8(const std::vector<Track>& tracks)
{
    std::string out;
    out.reserve(64 + tracks.size() * 96);
    out += "#EXTM3U\r\n";
    for (const Track& track : tracks) {
        // Cue segments export as their physical file (segment timing is not
        // expressible in plain M3U); duration/metadata stay per-segment.
        const std::wstring path = sanitize_metadata(cue_real_path(track.path));
        if (path.empty())
            continue;
        long long seconds = 0;
        if (track.duration_sec > 0.0 && std::isfinite(track.duration_sec)) {
            const double rounded = std::floor(track.duration_sec + 0.5);
            seconds = rounded > 359999.0 ? 359999 : static_cast<long long>(rounded);
        }
        std::wstring artist = sanitize_metadata(track.artist);
        std::wstring title = sanitize_metadata(track.title.empty() ? track_display_title(track)
                                                                   : track.title);
        out += "#EXTINF:";
        out += std::to_string(seconds);
        out += ",";
        if (!artist.empty() && !title.empty()) {
            append_wide_as_utf8(out, artist);
            out += " - ";
            append_wide_as_utf8(out, title);
        } else {
            append_wide_as_utf8(out, artist.empty() ? title : artist);
        }
        out += "\r\n";
        append_wide_as_utf8(out, path);
        out += "\r\n";
    }
    return out;
}

namespace {

bool parse_m3u8_impl(const std::string& text, const std::wstring& base_dir,
                     std::vector<M3uEntry>& out_entries)
{
    out_entries.clear();
    if (text.size() > kMaxM3uBytes)
        return false;
    const size_t start = text_util::utf8_bom_prefix_len(std::string_view(text));
    const std::string_view body(text.data() + start, text.size() - start);
    const std::wstring wide =
        utf8_to_wide(body, false, Utf8InvalidPolicy::ConsumeSequence);

    std::wstring pending_title;
    double pending_duration = -1.0;

    size_t pos = 0;
    while (pos <= wide.size()) {
        const size_t nl = wide.find(L'\n', pos);
        std::wstring line =
            nl == std::wstring::npos ? wide.substr(pos) : wide.substr(pos, nl - pos);
        pos = nl == std::wstring::npos ? wide.size() + 1 : nl + 1;

        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        line = trim_ws(line);
        if (line.empty())
            continue;

        if (line[0] == L'#') {
            if (line.size() >= 8 && starts_with_ci(line, L"#EXTINF:")) {
                double duration = -1.0;
                std::wstring title;
                if (parse_extinf(line, duration, title)) {
                    pending_duration = duration;
                    pending_title = title;
                } else {
                    pending_duration = -1.0;
                    pending_title.clear();
                }
            }
            continue;
        }

        if (out_entries.size() >= kMaxM3uEntries)
            break;

        std::wstring candidate = line;
        if (has_scheme(candidate)) {
            std::wstring decoded;
            if (starts_with_ci(candidate, L"file:") && decode_file_url(candidate, decoded))
                candidate = decoded;
            else {
                pending_duration = -1.0;
                pending_title.clear();
                continue;
            }
        }

        if (candidate.size() >= 2 && candidate.front() == L'"' && candidate.back() == L'"')
            candidate = trim_ws(candidate.substr(1, candidate.size() - 2));

        const std::wstring resolved = normalize_windows_path(candidate, base_dir);
        if (!valid_path_chars(resolved) || !is_audio_file_path(resolved)) {
            pending_duration = -1.0;
            pending_title.clear();
            continue;
        }

        M3uEntry entry;
        entry.path = resolved;
        entry.duration_sec = pending_duration;
        entry.title = pending_title;
        out_entries.push_back(std::move(entry));
        pending_duration = -1.0;
        pending_title.clear();
    }
    return true;
}

} // namespace

bool parse_m3u8(const std::string& text, const std::wstring& base_dir,
                std::vector<M3uEntry>& out_entries)
{
    try {
        return parse_m3u8_impl(text, base_dir, out_entries);
    } catch (...) {
        out_entries.clear();
        return false;
    }
}
