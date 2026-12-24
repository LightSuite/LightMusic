#include "session_store.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/cache.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

namespace {

constexpr const char* kSessionMagicPaths = "LMSESSION 2";
constexpr const char* kSessionMagicLegacy = "LMSESSION 1";

std::wstring session_path()
{
    const std::wstring dir = app_data_dir();
    if (dir.empty())
        return std::wstring();
    return join_path(dir, L"session.dat");
}

bool parse_int_line(const std::string& value, int& out)
{
    if (value.empty())
        return false;
    char* end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != '\0')
        return false;
    out = static_cast<int>(parsed);
    return true;
}

bool parse_double_line(const std::string& value, double& out)
{
    if (value.empty())
        return false;
    char* end = nullptr;
    const double parsed = std::strtod(value.c_str(), &end);
    if (end == value.c_str() || *end != '\0')
        return false;
    if (parsed != parsed) // NaN
        return false;
    out = parsed;
    return true;
}

} // namespace

bool load_queue_session(QueueSession& out)
{
    out = QueueSession{};
    const std::wstring path = session_path();
    if (path.empty())
        return false;
    std::string data;
    if (!lm_read_file_bytes(path, data) || data.empty())
        return false;

    size_t pos = 0;
    auto next_line = [&](std::string& line) -> bool {
        if (pos >= data.size())
            return false;
        const size_t eol = data.find('\n', pos);
        if (eol == std::string::npos) {
            line = data.substr(pos);
            pos = data.size();
        } else {
            line = data.substr(pos, eol - pos);
            pos = eol + 1;
        }
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        return true;
    };

    std::string line;
    if (!next_line(line))
        return false;
    const bool paths_format = line == kSessionMagicPaths;
    if (!paths_format && line != kSessionMagicLegacy)
        return false;

    int current = -1;
    double position = 0.0;
    const char* marker = paths_format ? "PATHS" : "QUEUE";
    while (next_line(line)) {
        if (line == marker)
            break;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key == "current")
            parse_int_line(value, current);
        else if (key == "position")
            parse_double_line(value, position);
    }
    if (line != marker)
        return false;

    if (paths_format) {
        std::vector<std::wstring> paths;
        while (next_line(line)) {
            if (line.empty())
                continue;
            paths.push_back(lm_utf8_to_wide(line));
        }
        if (paths.empty())
            return false;
        if (current < 0 || current >= static_cast<int>(paths.size()))
            current = 0;
        out.paths = std::move(paths);
        out.current_index = current;
        out.position_sec = position > 0.0 ? position : 0.0;
        out.valid = true;
        return true;
    }

    if (pos >= data.size())
        return false;
    std::vector<Track> tracks;
    if (!deserialize_library_cache(data.substr(pos), tracks))
        return false;
    if (tracks.empty())
        return false;

    if (current < 0 || current >= static_cast<int>(tracks.size()))
        current = tracks.empty() ? -1 : 0;
    out.tracks = std::move(tracks);
    out.current_index = current;
    out.position_sec = position > 0.0 ? position : 0.0;
    out.valid = true;
    return true;
}

bool save_queue_session(const std::vector<std::wstring>& paths, int current_index,
                        double position_sec)
{
    const std::wstring path = session_path();
    if (path.empty())
        return false;
    if (current_index < 0 || current_index >= static_cast<int>(paths.size()))
        current_index = paths.empty() ? -1 : 0;
    if (position_sec < 0.0 || position_sec != position_sec)
        position_sec = 0.0;

    std::string data;
    data += kSessionMagicPaths;
    data += "\ncurrent=";
    data += std::to_string(current_index);
    data += "\nposition=";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.3f", position_sec);
    data += buf;
    data += "\nPATHS\n";
    for (const std::wstring& item : paths) {
        if (item.empty())
            continue;
        data += lm_wide_to_utf8(item);
        data.push_back('\n');
    }
    return lm_write_file_atomic(path, data);
}
