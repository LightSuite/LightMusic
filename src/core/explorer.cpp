#include "explorer.h"

#include <algorithm>
#include <cwctype>

namespace {

bool is_sep(wchar_t c)
{
    return c == L'\\' || c == L'/';
}

wchar_t path_compare_char(wchar_t c)
{
    if (c >= L'A' && c <= L'Z')
        return static_cast<wchar_t>(c - L'A' + L'a');
    const wint_t lowered = std::towlower(static_cast<wint_t>(c));
    if (lowered != WEOF)
        return static_cast<wchar_t>(lowered);
    return c;
}

bool path_iequal(const std::wstring& a, const std::wstring& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (path_compare_char(a[i]) != path_compare_char(b[i]))
            return false;
    }
    return true;
}

int path_icompare(const std::wstring& a, const std::wstring& b)
{
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const wchar_t ca = path_compare_char(a[i]);
        const wchar_t cb = path_compare_char(b[i]);
        if (ca != cb)
            return ca < cb ? -1 : 1;
    }
    if (a.size() != b.size())
        return a.size() < b.size() ? -1 : 1;
    if (a == b)
        return 0;
    return a < b ? -1 : 1;
}

std::wstring strip_trailing_seps(std::wstring path)
{
    while (path.size() > 1 && is_sep(path.back())) {
        // Keep drive roots like "F:\" intact.
        if (path.size() == 3 && path[1] == L':')
            break;
        path.pop_back();
    }
    return path;
}

bool is_drive_or_unc_root(const std::wstring& path)
{
    if (path.size() == 3 && path[1] == L':' && is_sep(path[2]))
        return true;
    if (path.size() == 1 && is_sep(path[0]))
        return true;
    // "\\server\share" (UNC root, no extra segments beyond share).
    if (path.size() >= 3 && is_sep(path[0]) && is_sep(path[1])) {
        size_t share = path.find_first_of(L"\\/", 2);
        return share == std::wstring::npos;
    }
    return false;
}

bool path_has_prefix(const std::wstring& path, const std::wstring& prefix, size_t* out_offset)
{
    if (prefix.empty() || path.size() < prefix.size())
        return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (path_compare_char(path[i]) != path_compare_char(prefix[i]))
            return false;
    }
    size_t offset = prefix.size();
    if (offset < path.size() && !is_sep(path[offset]))
        return false;
    while (offset < path.size() && is_sep(path[offset]))
        ++offset;
    if (out_offset)
        *out_offset = offset;
    return true;
}

} // namespace

bool path_is_within_folder(const std::wstring& path, const std::wstring& folder_path)
{
    if (path.empty() || folder_path.empty())
        return false;
    const std::wstring folder = strip_trailing_seps(folder_path);
    if (path_iequal(path, folder))
        return true;
    size_t offset = 0;
    if (!path_has_prefix(path, folder, &offset))
        return false;
    return offset > 0 && offset <= path.size();
}

std::vector<ExplorerEntry> list_folder_entries(const std::vector<Track>& tracks,
                                               const std::wstring& folder_path)
{
    std::vector<ExplorerEntry> entries;
    if (folder_path.empty())
        return entries;

    const std::wstring folder = strip_trailing_seps(folder_path);
    // Deduplicate folders case-insensitively.
    std::vector<std::wstring> seen_folders;
    std::vector<bool> seen_flags;
    const wchar_t sep = (folder.find(L'/') != std::wstring::npos && folder.find(L'\\') == std::wstring::npos)
                            ? L'/'
                            : L'\\';

    for (size_t i = 0; i < tracks.size(); ++i) {
        const std::wstring& path = tracks[i].path;
        if (path.empty())
            continue;
        size_t offset = 0;
        if (!path_has_prefix(path, folder, &offset))
            continue;
        if (offset >= path.size())
            continue;
        const std::wstring rest = path.substr(offset);
        const size_t sep_pos = rest.find_first_of(L"\\/");
        if (sep_pos != std::wstring::npos) {
            const std::wstring name = rest.substr(0, sep_pos);
            if (name.empty())
                continue;
            bool already = false;
            for (const std::wstring& existing : seen_folders) {
                if (path_iequal(existing, name)) {
                    already = true;
                    break;
                }
            }
            if (already)
                continue;
            seen_folders.push_back(name);
            ExplorerEntry entry;
            entry.is_folder = true;
            entry.name = name;
            entry.full_path = folder;
            if (!entry.full_path.empty() && !is_sep(entry.full_path.back()))
                entry.full_path.push_back(sep);
            entry.full_path += name;
            entries.push_back(std::move(entry));
        } else {
            const size_t slash = path.find_last_of(L"\\/");
            const std::wstring name = slash == std::wstring::npos ? path : path.substr(slash + 1);
            if (name.empty())
                continue;
            ExplorerEntry entry;
            entry.is_folder = false;
            entry.name = name;
            entry.full_path = path;
            entry.track_index = static_cast<uint32_t>(i);
            entries.push_back(std::move(entry));
        }
    }

    std::sort(entries.begin(), entries.end(), [](const ExplorerEntry& a, const ExplorerEntry& b) {
        if (a.is_folder != b.is_folder)
            return a.is_folder; // folders first
        const int cmp = path_icompare(a.name, b.name);
        if (cmp != 0)
            return cmp < 0;
        return a.full_path < b.full_path;
    });
    return entries;
}

std::vector<std::wstring> relative_path_segments(const std::wstring& root_path,
                                                 const std::wstring& folder_path)
{
    std::vector<std::wstring> segments;
    if (root_path.empty() || folder_path.empty())
        return segments;
    const std::wstring root = strip_trailing_seps(root_path);
    const std::wstring folder = strip_trailing_seps(folder_path);
    if (path_iequal(root, folder))
        return segments;
    size_t offset = 0;
    if (!path_has_prefix(folder, root, &offset) || offset >= folder.size())
        return segments;
    size_t pos = offset;
    while (pos < folder.size()) {
        size_t next = pos;
        while (next < folder.size() && !is_sep(folder[next]))
            ++next;
        if (next > pos)
            segments.push_back(folder.substr(pos, next - pos));
        while (next < folder.size() && is_sep(folder[next]))
            ++next;
        pos = next;
    }
    return segments;
}

std::wstring parent_folder_path(const std::wstring& folder_path)
{
    if (folder_path.empty())
        return std::wstring();
    std::wstring path = strip_trailing_seps(folder_path);
    if (is_drive_or_unc_root(path))
        return std::wstring();
    const size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos)
        return std::wstring();
    if (slash == 2 && path[1] == L':' && is_sep(path[2]))
        return path.substr(0, 3);
    if (slash == 0)
        return std::wstring();
    return path.substr(0, slash);
}
