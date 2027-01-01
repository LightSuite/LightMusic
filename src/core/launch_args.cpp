#include "launch_args.h"

#include <cstdio>
#include <cwchar>

#include "utf8.h"

namespace lm::launch {

Args parse_args(const std::vector<std::wstring>& argv, bool exe_is_dev)
{
    Args out;
    out.dev_mode = exe_is_dev;
    bool mode_explicit = false;
    bool list_seen = false;
    for (size_t i = 0; i < argv.size(); ++i) {
        const std::wstring& a = argv[i];
        if (a == L"--minimized" || a == L"--tray") {
            out.start_minimized = true;
        } else if (a == L"--silent") {
            out.start_silent = true;
        } else if (a == L"--dev") {
            out.dev_mode = true;
        } else if (a == L"--play") {
            out.mode = Mode::Play;
            mode_explicit = true;
        } else if (a == L"--enqueue") {
            out.mode = Mode::Enqueue;
            mode_explicit = true;
        } else if (a == L"--list") {
            if (i + 1 < argv.size()) {
                out.list_path = argv[++i];
                list_seen = true;
            }
        } else if (!a.empty() && a[0] != L'-') {
            out.paths.push_back(a);
        }
    }
    // A bare --list is the enqueue overflow form (paths come from the file).
    if (list_seen && !mode_explicit)
        out.mode = Mode::Enqueue;
    return out;
}

std::vector<std::wstring> parse_path_list_text(const std::string& utf8)
{
    std::vector<std::wstring> out;
    size_t pos = 0;
    if (utf8.size() >= 3 && static_cast<unsigned char>(utf8[0]) == 0xEF &&
        static_cast<unsigned char>(utf8[1]) == 0xBB &&
        static_cast<unsigned char>(utf8[2]) == 0xBF)
        pos = 3;
    while (pos < utf8.size()) {
        size_t end = utf8.find('\n', pos);
        if (end == std::string::npos)
            end = utf8.size();
        size_t line_end = end;
        if (line_end > pos && utf8[line_end - 1] == '\r')
            --line_end;
        if (line_end > pos) {
            std::wstring wide =
                utf8_to_wide(std::string_view(utf8.data() + pos, line_end - pos));
            if (!wide.empty())
                out.push_back(std::move(wide));
        }
        if (end == utf8.size())
            break;
        pos = end + 1;
    }
    return out;
}

bool read_path_list_file(const std::wstring& path, std::vector<std::wstring>& out)
{
    out.clear();
    if (path.empty())
        return false;
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f)
        return false;
    std::string data;
    char buf[8192];
    size_t got = 0;
    while ((got = fread(buf, 1, sizeof(buf), f)) > 0)
        data.append(buf, got);
    fclose(f);
    out = parse_path_list_text(data);
    return true;
}

} // namespace lm::launch
