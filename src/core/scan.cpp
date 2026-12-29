#include "scan.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "format.h"

namespace {

namespace fs = std::filesystem;

constexpr int kMaxScanDepth = 32;

bool is_supported_ext(const std::wstring& ext)
{
    static const wchar_t* const kExts[] = {
        L"mp3", L"wav", L"flac", L"aac", L"m4a", L"mp4", L"m4b",
        L"wma", L"mp2", L"ogg", L"oga", L"opus", L"aif", L"aiff",
    };
    for (const wchar_t* candidate : kExts) {
        if (ext == candidate) {
            return true;
        }
    }
    return false;
}

bool is_reparse_point(const std::wstring& path)
{
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

bool path_less(const std::wstring& a, const std::wstring& b)
{
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        wchar_t ca = a[i];
        wchar_t cb = b[i];
        if (ca >= L'A' && ca <= L'Z') {
            ca = static_cast<wchar_t>(ca - L'A' + L'a');
        }
        if (cb >= L'A' && cb <= L'Z') {
            cb = static_cast<wchar_t>(cb - L'A' + L'a');
        }
        if (ca != cb) {
            return ca < cb;
        }
    }
    if (a.size() != b.size()) {
        return a.size() < b.size();
    }
    return a < b;
}

} // namespace

std::wstring extension_of(const std::wstring& path)
{
    size_t end = path.size();
    while (end > 0 && (path[end - 1] == L'\\' || path[end - 1] == L'/')) {
        --end;
    }
    if (end != path.size() || end == 0) {
        return std::wstring(); // directory-like path or empty
    }
    size_t start = end;
    while (start > 0 && path[start - 1] != L'\\' && path[start - 1] != L'/') {
        --start;
    }
    size_t dot = path.find_last_of(L'.', end - 1);
    if (dot == std::wstring::npos || dot < start || dot + 1 >= end) {
        return std::wstring();
    }
    return to_lower_ascii(path.substr(dot + 1, end - dot - 1));
}

bool is_supported_audio_ext(const std::wstring& ext_lower_no_dot)
{
    if (ext_lower_no_dot.empty()) {
        return false;
    }
    return is_supported_ext(to_lower_ascii(ext_lower_no_dot));
}

namespace {

void walk_audio_and_cues(const std::wstring& root, std::vector<std::wstring>* audio,
                         std::vector<std::wstring>* cues)
{
    try {
        if (root.empty())
            return;
        std::error_code ec;
        fs::path root_path(root);
        fs::file_status root_status = fs::symlink_status(root_path, ec);
        if (ec || !fs::is_directory(root_status))
            return;

        struct DirItem {
            fs::path path;
            int depth;
        };
        std::vector<DirItem> stack;
        stack.push_back(DirItem{root_path, 0});

        while (!stack.empty()) {
            DirItem current = std::move(stack.back());
            stack.pop_back();

            ec.clear();
            fs::directory_iterator it(current.path, fs::directory_options::skip_permission_denied, ec);
            if (ec)
                continue;
            const fs::directory_iterator end;

            while (it != end) {
                fs::directory_entry entry = *it;
                ec.clear();
                it.increment(ec);
                if (ec)
                    break;

                const fs::path entry_path = entry.path();
                ec.clear();
                fs::file_status status = entry.symlink_status(ec);
                if (ec || fs::is_symlink(status))
                    continue;
                if (fs::is_directory(status)) {
                    if (current.depth < kMaxScanDepth) {
                        const std::wstring wide = entry_path.wstring();
                        if (!is_reparse_point(wide))
                            stack.push_back(DirItem{entry_path, current.depth + 1});
                    }
                } else if (fs::is_regular_file(status)) {
                    const std::wstring wide = entry_path.wstring();
                    const std::wstring ext = extension_of(wide);
                    if (ext == L"cue") {
                        if (cues)
                            cues->push_back(wide);
                    } else if (is_supported_audio_ext(ext)) {
                        if (audio)
                            audio->push_back(wide);
                    }
                }
            }
        }

        if (audio)
            std::sort(audio->begin(), audio->end(), path_less);
        if (cues)
            std::sort(cues->begin(), cues->end(), path_less);
    } catch (...) {
        // Never throw from the folder walk.
    }
}

} // namespace

std::vector<std::wstring> list_audio_files(const std::wstring& root)
{
    std::vector<std::wstring> result;
    walk_audio_and_cues(root, &result, nullptr);
    return result;
}

std::vector<std::wstring> list_cue_files(const std::wstring& root)
{
    std::vector<std::wstring> result;
    walk_audio_and_cues(root, nullptr, &result);
    return result;
}

void list_audio_and_cue_files(const std::wstring& root, std::vector<std::wstring>& audio,
                              std::vector<std::wstring>& cues)
{
    audio.clear();
    cues.clear();
    walk_audio_and_cues(root, &audio, &cues);
}
