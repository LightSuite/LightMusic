#include "explorer.h"

#include <algorithm>

#include "text_fold.h"

namespace {

bool is_sep(wchar_t c)
{
    return c == L'\\' || c == L'/';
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

bool path_key_is_within_folder(const std::wstring& path_key, const std::wstring& folder_key)
{
    if (path_key.empty() || folder_key.empty())
        return false;
    if (path_key == folder_key)
        return true;
    if (path_key.size() <= folder_key.size())
        return false;
    if (path_key.compare(0, folder_key.size(), folder_key) != 0)
        return false;
    // Root folder keys already end with a separator ("f:\"), so any child
    // path passing the prefix compare is inside them.
    if (folder_key.back() == L'\\')
        return true;
    return path_key[folder_key.size()] == L'\\';
}

} // namespace

std::wstring path_trimmed_dir(const std::wstring& path)
{
    std::wstring trimmed = path;
    while (trimmed.size() > 1 && is_sep(trimmed.back())) {
        // Keep drive roots like "F:\" intact.
        if (trimmed.size() == 3 && trimmed[1] == L':')
            break;
        trimmed.pop_back();
    }
    return trimmed;
}

std::wstring path_display_name(const std::wstring& path)
{
    const std::wstring trimmed = path_trimmed_dir(path);
    if (trimmed.empty())
        return std::wstring();
    const size_t slash = trimmed.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash + 1 < trimmed.size())
        return trimmed.substr(slash + 1);
    return trimmed;
}

std::wstring path_fold_key(const std::wstring& path)
{
    std::wstring key = text_fold_key(path_trimmed_dir(path));
    for (wchar_t& c : key) {
        if (c == L'/')
            c = L'\\';
    }
    return key;
}

bool path_equals(const std::wstring& a, const std::wstring& b)
{
    return path_fold_key(a) == path_fold_key(b);
}

bool path_is_within_folder(const std::wstring& path, const std::wstring& folder_path)
{
    if (path.empty() || folder_path.empty())
        return false;
    return path_key_is_within_folder(path_fold_key(path), path_fold_key(folder_path));
}

std::vector<ExplorerEntry> list_folder_entries(const std::vector<Track>& tracks,
                                               const std::wstring& folder_path)
{
    std::vector<ExplorerEntry> entries;
    if (folder_path.empty())
        return entries;

    const std::wstring folder = path_trimmed_dir(folder_path);
    const std::wstring folder_key = path_fold_key(folder);
    // Deduplicate folders case-insensitively.
    std::vector<std::wstring> seen_folder_keys;
    const wchar_t sep = (folder.find(L'/') != std::wstring::npos && folder.find(L'\\') == std::wstring::npos)
                            ? L'/'
                            : L'\\';

    for (size_t i = 0; i < tracks.size(); ++i) {
        const std::wstring& path = tracks[i].path;
        if (path.empty())
            continue;
        const std::wstring path_key = path_fold_key(path);
        if (!path_key_is_within_folder(path_key, folder_key))
            continue;
        const std::wstring trimmed_path = path_trimmed_dir(path);
        if (trimmed_path.size() <= folder.size())
            continue;
        size_t offset = folder.size();
        while (offset < trimmed_path.size() && is_sep(trimmed_path[offset]))
            ++offset;
        if (offset >= trimmed_path.size())
            continue;
        const std::wstring rest = trimmed_path.substr(offset);
        const size_t sep_pos = rest.find_first_of(L"\\/");
        if (sep_pos != std::wstring::npos) {
            const std::wstring name = rest.substr(0, sep_pos);
            if (name.empty())
                continue;
            const std::wstring name_key = text_fold_key(name);
            bool already = false;
            for (const std::wstring& existing : seen_folder_keys) {
                if (existing == name_key) {
                    already = true;
                    break;
                }
            }
            if (already)
                continue;
            seen_folder_keys.push_back(name_key);
            ExplorerEntry entry;
            entry.is_folder = true;
            entry.name = name;
            entry.full_path = folder;
            if (!entry.full_path.empty() && !is_sep(entry.full_path.back()))
                entry.full_path.push_back(sep);
            entry.full_path += name;
            entries.push_back(std::move(entry));
        } else {
            if (rest.empty())
                continue;
            ExplorerEntry entry;
            entry.is_folder = false;
            entry.name = rest;
            entry.full_path = path;
            entry.track_index = static_cast<uint32_t>(i);
            entries.push_back(std::move(entry));
        }
    }

    std::sort(entries.begin(), entries.end(), [](const ExplorerEntry& a, const ExplorerEntry& b) {
        if (a.is_folder != b.is_folder)
            return a.is_folder; // folders first
        const int cmp = text_name_compare(a.name, b.name);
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
    const std::wstring root = path_trimmed_dir(root_path);
    const std::wstring folder = path_trimmed_dir(folder_path);
    if (path_equals(root, folder))
        return segments;
    const std::wstring root_key = path_fold_key(root);
    const std::wstring folder_key = path_fold_key(folder);
    if (!path_key_is_within_folder(folder_key, root_key))
        return segments;
    size_t pos = root.size();
    while (pos < folder.size() && is_sep(folder[pos]))
        ++pos;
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
    std::wstring path = path_trimmed_dir(folder_path);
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
