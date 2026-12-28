#include "artwork.h"

#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

std::wstring ascii_lower_wide(const std::wstring& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
        out.push_back(ch);
    }
    return out;
}

// Adds the \\?\ prefix for long absolute paths so directory enumeration keeps
// working past MAX_PATH. Relative paths are returned unchanged.
std::wstring extend_search_path(const std::wstring& path)
{
    if (path.size() < 240 || path.compare(0, 4, L"\\\\?\\") == 0) {
        return path;
    }
    if (path.compare(0, 2, L"\\\\") == 0) {
        return L"\\\\?\\UNC\\" + path.substr(2);
    }
    if (path.size() >= 2 && path[1] == L':') {
        return L"\\\\?\\" + path;
    }
    return path;
}

} // namespace

bool find_sidecar_artwork(const std::wstring& track_path, std::wstring& out_image_path)
{
    out_image_path.clear();
    try {
        if (track_path.empty()) {
            return false;
        }
        static const wchar_t* const kCandidates[] = {
            L"cover.jpg",   L"cover.jpeg",  L"cover.png",     L"folder.jpg",   L"folder.jpeg",
            L"folder.png",  L"front.jpg",   L"front.jpeg",    L"front.png",    L"album.jpg",
            L"album.png",   L"albumart.jpg", L"albumart.png", L"thumb.jpg",
        };
        constexpr size_t kCandidateCount = sizeof(kCandidates) / sizeof(kCandidates[0]);

        // Parent folder of the track (handles both separators and drive roots).
        const size_t sep = track_path.find_last_of(L"\\/");
        std::wstring dir;
        if (sep == std::wstring::npos) {
            dir.clear();
        } else if (sep == 0) {
            dir = track_path.substr(0, 1);
        } else {
            dir = track_path.substr(0, sep);
        }

        std::wstring search = dir.empty() ? std::wstring(L".") : dir;
        if (search.back() != L'\\' && search.back() != L'/') {
            search.push_back(L'\\');
        }
        search.push_back(L'*');
        search = extend_search_path(search);

        WIN32_FIND_DATAW data{};
        HANDLE find = FindFirstFileW(search.c_str(), &data);
        if (find == INVALID_HANDLE_VALUE) {
            return false;
        }
        size_t best = kCandidateCount;
        std::wstring best_name;
        do {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ||
                (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0 ||
                (data.dwFileAttributes & FILE_ATTRIBUTE_SYSTEM) != 0) {
                continue;
            }
            if (data.nFileSizeHigh == 0 && data.nFileSizeLow == 0) {
                continue;
            }
            const std::wstring name(data.cFileName);
            if (name == L"." || name == L"..") {
                continue;
            }
            const std::wstring lower = ascii_lower_wide(name);
            for (size_t i = 0; i < best && i < kCandidateCount; ++i) {
                if (lower == kCandidates[i]) {
                    best = i;
                    best_name = name;
                    break;
                }
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);

        if (best >= kCandidateCount || best_name.empty()) {
            return false;
        }
        if (dir.empty()) {
            out_image_path = best_name;
        } else if (dir.back() == L'\\' || dir.back() == L'/') {
            out_image_path = dir + best_name;
        } else {
            out_image_path = dir + L"\\" + best_name;
        }
        return true;
    } catch (...) {
        out_image_path.clear();
        return false;
    }
}

bool artwork_mime_from_extension(const std::wstring& path, std::wstring& mime)
{
    mime.clear();
    try {
        const size_t sep = path.find_last_of(L"\\/");
        const size_t start = sep == std::wstring::npos ? 0 : sep + 1;
        const size_t dot = path.find_last_of(L'.');
        if (dot == std::wstring::npos || dot < start) {
            return false;
        }
        const std::wstring ext = ascii_lower_wide(path.substr(dot + 1));
        if (ext == L"jpg" || ext == L"jpeg") {
            mime = L"image/jpeg";
            return true;
        }
        if (ext == L"png") {
            mime = L"image/png";
            return true;
        }
        return false;
    } catch (...) {
        mime.clear();
        return false;
    }
}
