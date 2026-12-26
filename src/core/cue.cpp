#include "cue.h"

#include <algorithm>
#include <cwchar>
#include <unordered_map>
#include <unordered_set>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "explorer.h"
#include "format.h"

namespace {

std::wstring decode_cue_bytes(const std::vector<uint8_t>& bytes)
{
    size_t offset = 0;
    if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF)
        offset = 3;
    const int len = static_cast<int>(bytes.size() - offset);
    if (len <= 0)
        return std::wstring();
    const char* data = reinterpret_cast<const char*>(bytes.data() + offset);
    auto convert = [&](UINT code_page, DWORD flags) -> std::wstring {
        const int needed = MultiByteToWideChar(code_page, flags, data, len, nullptr, 0);
        if (needed <= 0)
            return std::wstring();
        std::wstring out(static_cast<size_t>(needed), L'\0');
        if (MultiByteToWideChar(code_page, flags, data, len, out.data(), needed) != needed)
            return std::wstring();
        return out;
    };
    std::wstring utf8 = convert(CP_UTF8, MB_ERR_INVALID_CHARS);
    if (!utf8.empty())
        return utf8;
    return convert(1252, 0); // Windows-1252 fallback keeps ASCII structure intact
}

std::wstring upper_ascii(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    return value;
}

struct LineParts {
    std::wstring keyword; // upper-cased first token
    std::wstring rest;    // remainder after the keyword
};

LineParts split_keyword(const std::wstring& line)
{
    const size_t first = line.find_first_not_of(L" \t");
    if (first == std::wstring::npos)
        return {};
    size_t end = first;
    while (end < line.size() && line[end] != L' ' && line[end] != L'\t')
        ++end;
    LineParts parts;
    parts.keyword = upper_ascii(line.substr(first, end - first));
    parts.rest = end < line.size() ? line.substr(end) : std::wstring();
    return parts;
}

std::wstring quoted_value(const std::wstring& rest)
{
    const size_t open = rest.find(L'"');
    if (open != std::wstring::npos) {
        const size_t close = rest.find(L'"', open + 1);
        if (close != std::wstring::npos)
            return trim_ws(rest.substr(open + 1, close - open - 1));
    }
    return trim_ws(rest);
}

bool parse_index_time(const std::wstring& rest, int& index_number, double& seconds)
{
    // INDEX 01 02:11:57 (mm:ss:frames at 75 fps)
    std::wstring body = trim_ws(rest);
    const size_t sp = body.find_first_of(L" \t");
    if (sp == std::wstring::npos)
        return false;
    if (swscanf(body.c_str(), L"%d", &index_number) != 1)
        return false;
    const std::wstring stamp = trim_ws(body.substr(sp));
    int mm = 0, ss = 0, ff = 0;
    if (swscanf(stamp.c_str(), L"%d:%d:%d", &mm, &ss, &ff) != 3)
        return false;
    seconds = static_cast<double>(mm) * 60.0 + static_cast<double>(ss) +
              static_cast<double>(ff) / 75.0;
    return true;
}

std::wstring parent_dir_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring join_cue_path(const std::wstring& dir, const std::wstring& name)
{
    if (dir.empty())
        return name;
    const wchar_t last = dir.back();
    if (last == L'\\' || last == L'/')
        return dir + name;
    return dir + L"\\" + name;
}

std::wstring cue_fragment(int number)
{
    wchar_t buf[24];
    swprintf(buf, 24, L"#cue%02d", number);
    return buf;
}

} // namespace

bool parse_cue_sheet(const std::vector<uint8_t>& bytes, CueSheet& out)
{
    out = CueSheet{};
    const std::wstring text = decode_cue_bytes(bytes);
    if (text.empty())
        return false;

    CueFileEntry* current_file = nullptr;
    CueFileEntry::CueTrack* current_track = nullptr;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t eol = text.find(L'\n', pos);
        std::wstring line =
            text.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? text.size() + 1 : eol + 1;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        const LineParts parts = split_keyword(line);
        const std::wstring& kw = parts.keyword;
        if (kw == L"FILE") {
            out.files.push_back(CueFileEntry{});
            current_file = &out.files.back();
            current_file->file_name = quoted_value(parts.rest);
            current_track = nullptr;
        } else if (kw == L"TRACK" && current_file != nullptr) {
            const std::wstring body = trim_ws(parts.rest);
            const size_t sp = body.find_first_of(L" \t");
            const std::wstring num = sp == std::wstring::npos ? body : body.substr(0, sp);
            const std::wstring kind =
                sp == std::wstring::npos ? std::wstring() : upper_ascii(trim_ws(body.substr(sp)));
            if (kind != L"AUDIO") {
                current_track = nullptr;
                continue;
            }
            current_file->tracks.push_back(CueFileEntry::CueTrack{});
            current_track = &current_file->tracks.back();
            int parsed_number = 0;
            if (swscanf(num.c_str(), L"%d", &parsed_number) == 1)
                current_track->number = parsed_number;
        } else if (kw == L"TITLE") {
            const std::wstring value = quoted_value(parts.rest);
            if (current_track != nullptr) {
                if (current_track->title.empty())
                    current_track->title = value;
            } else if (out.album_title.empty()) {
                out.album_title = value;
            }
        } else if (kw == L"PERFORMER") {
            const std::wstring value = quoted_value(parts.rest);
            if (current_track != nullptr) {
                if (current_track->performer.empty())
                    current_track->performer = value;
            } else if (out.album_performer.empty()) {
                out.album_performer = value;
            }
        } else if (kw == L"INDEX" && current_track != nullptr && !current_track->has_index) {
            int number = 0;
            double seconds = 0.0;
            if (parse_index_time(parts.rest, number, seconds) && number == 1) {
                current_track->start_sec = seconds;
                current_track->has_index = true;
            }
        }
        // current_file/current_track pointers may dangle after push_back
        // reallocation; re-resolve them from the tail after any growth step
        // above by tracking counts instead. The vector only grows on FILE /
        // TRACK lines, which reset both pointers immediately afterwards.
        if (kw == L"FILE" || kw == L"TRACK") {
            current_file = out.files.empty() ? nullptr : &out.files.back();
            current_track =
                (current_file == nullptr || current_file->tracks.empty())
                    ? nullptr
                    : &current_file->tracks.back();
            if (kw == L"FILE")
                current_track = nullptr;
        }
    }
    bool any = false;
    for (const CueFileEntry& file : out.files) {
        for (const CueFileEntry::CueTrack& track : file.tracks) {
            if (track.has_index)
                any = true;
        }
    }
    return any;
}

std::vector<Track> expand_cue_tracks(
    const std::vector<Track>& physical,
    const std::vector<std::pair<std::wstring, CueSheet>>& cue_sheets, int mode)
{
    if (mode == kCueModeIgnore || cue_sheets.empty())
        return physical;

    std::unordered_map<std::wstring, size_t> by_path;
    by_path.reserve(physical.size() * 2 + 8);
    for (size_t i = 0; i < physical.size(); ++i)
        by_path.emplace(path_fold_key(cue_real_path(physical[i].path)), i);

    // Folded real path -> virtual segments, first covering cue wins.
    std::unordered_map<std::wstring, std::vector<Track>> virtuals_by_key;
    std::unordered_set<std::wstring> covered;
    for (const auto& cue_and_sheet : cue_sheets) {
        const std::wstring& cue_path = cue_and_sheet.first;
        const CueSheet& sheet = cue_and_sheet.second;
        const std::wstring dir = parent_dir_of(cue_path);
        for (const CueFileEntry& file : sheet.files) {
            if (file.file_name.empty())
                continue;
            const std::wstring real = join_cue_path(dir, file.file_name);
            const std::wstring key = path_fold_key(real);
            if (covered.count(key) != 0)
                continue;
            const auto it = by_path.find(key);
            if (it == by_path.end())
                continue;
            const Track& base = physical[it->second];
            std::vector<Track> segments;
            for (size_t ti = 0; ti < file.tracks.size(); ++ti) {
                const CueFileEntry::CueTrack& cue_track = file.tracks[ti];
                if (!cue_track.has_index)
                    continue;
                double end = -1.0;
                for (size_t tj = ti + 1; tj < file.tracks.size(); ++tj) {
                    if (file.tracks[tj].has_index) {
                        end = file.tracks[tj].start_sec;
                        break;
                    }
                }
                if (end < 0.0 && base.duration_sec > cue_track.start_sec)
                    end = base.duration_sec;
                if (end > 0.0 && end <= cue_track.start_sec)
                    continue;
                Track segment = base;
                segment.path = cue_real_path(base.path) + cue_fragment(cue_track.number);
                if (!cue_track.title.empty())
                    segment.title = cue_track.title;
                if (!cue_track.performer.empty())
                    segment.artist = cue_track.performer;
                else if (!sheet.album_performer.empty())
                    segment.artist = sheet.album_performer;
                if (!sheet.album_title.empty())
                    segment.album = sheet.album_title;
                segment.track_no = cue_track.number > 0
                                       ? static_cast<uint32_t>(cue_track.number)
                                       : segment.track_no;
                segment.cue_start_sec = cue_track.start_sec;
                segment.cue_end_sec = end;
                segment.duration_sec = end > 0.0 ? end - cue_track.start_sec : 0.0;
                segments.push_back(std::move(segment));
            }
            if (!segments.empty()) {
                covered.insert(key);
                virtuals_by_key.emplace(key, std::move(segments));
            }
        }
    }
    if (virtuals_by_key.empty())
        return physical;

    std::vector<Track> out;
    out.reserve(physical.size() + virtuals_by_key.size() * 4);
    for (const Track& track : physical) {
        const std::wstring key = path_fold_key(cue_real_path(track.path));
        const auto it = virtuals_by_key.find(key);
        if (it == virtuals_by_key.end()) {
            out.push_back(track);
            continue;
        }
        if (mode != kCueModeReplace)
            out.push_back(track);
        out.insert(out.end(), it->second.begin(), it->second.end());
    }
    return out;
}
