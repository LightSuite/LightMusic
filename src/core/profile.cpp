#include "core/profile.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <utility>

#include "core/utf8.h"

namespace {

constexpr size_t kMaxProfileBytes = 64ull * 1024ull * 1024ull;
constexpr size_t kMaxPlaylists = 1000;
constexpr size_t kMaxPlaylistBytes = 8ull * 1024ull * 1024ull;
constexpr int kMaxLineLength = 24 * 1024 * 1024;

const char kBase64Alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::wstring lower_ascii(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return value;
}

bool starts_with_ci(const std::wstring& value, size_t pos, const wchar_t* needle)
{
    const size_t n = wcslen(needle);
    if (pos + n > value.size())
        return false;
    for (size_t i = 0; i < n; ++i) {
        wchar_t c = value[pos + i];
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
        if (c != needle[i])
            return false;
    }
    return true;
}

bool is_absolute_local_path(const std::wstring& path)
{
    if (path.size() >= 3 && std::iswalpha(path[0]) && path[1] == L':' &&
        (path[2] == L'\\' || path[2] == L'/'))
        return true;
    if (path.size() >= 2 && ((path[0] == L'\\' && path[1] == L'\\') ||
                             (path[0] == L'/' && path[1] == L'/')))
        return true;
    return false;
}

std::wstring trim_ws(const std::wstring& value)
{
    size_t a = 0;
    size_t b = value.size();
    while (a < b && (value[a] == L' ' || value[a] == L'\t' || value[a] == L'\r'))
        ++a;
    while (b > a && (value[b - 1] == L' ' || value[b - 1] == L'\t' || value[b - 1] == L'\r'))
        --b;
    return value.substr(a, b - a);
}

bool safe_playlist_name(const std::wstring& name)
{
    if (name.empty() || name == L"." || name == L"..")
        return false;
    if (name.find(L'/') != std::wstring::npos || name.find(L'\\') != std::wstring::npos)
        return false;
    if (name.find(L':') != std::wstring::npos)
        return false;
    return true;
}

} // namespace

int profile_schema_version()
{
    return 1;
}

std::string base64_encode(const std::string& bytes)
{
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= bytes.size()) {
        const uint32_t v = (static_cast<uint8_t>(bytes[i]) << 16) |
                           (static_cast<uint8_t>(bytes[i + 1]) << 8) |
                           static_cast<uint8_t>(bytes[i + 2]);
        out.push_back(kBase64Alphabet[(v >> 18) & 63]);
        out.push_back(kBase64Alphabet[(v >> 12) & 63]);
        out.push_back(kBase64Alphabet[(v >> 6) & 63]);
        out.push_back(kBase64Alphabet[v & 63]);
        i += 3;
    }
    if (i < bytes.size()) {
        uint32_t v = static_cast<uint8_t>(bytes[i]) << 16;
        if (i + 1 < bytes.size())
            v |= static_cast<uint8_t>(bytes[i + 1]) << 8;
        out.push_back(kBase64Alphabet[(v >> 18) & 63]);
        out.push_back(kBase64Alphabet[(v >> 12) & 63]);
        out.push_back(i + 1 < bytes.size() ? kBase64Alphabet[(v >> 6) & 63] : '=');
        out.push_back('=');
    }
    return out;
}

bool base64_decode(const std::string& text, std::string& out)
{
    out.clear();
    if (text.empty())
        return true;
    if (text.size() % 4 != 0)
        return false;
    if (text.size() > kMaxProfileBytes * 4 / 3 + 4)
        return false;
    auto value_of = [](unsigned char c) -> int {
        if (c >= 'A' && c <= 'Z')
            return c - 'A';
        if (c >= 'a' && c <= 'z')
            return c - 'a' + 26;
        if (c >= '0' && c <= '9')
            return c - '0' + 52;
        if (c == '+')
            return 62;
        if (c == '/')
            return 63;
        return -1;
    };
    out.reserve(text.size() / 4 * 3);
    for (size_t i = 0; i < text.size(); i += 4) {
        const int a = value_of(static_cast<unsigned char>(text[i]));
        const int b = value_of(static_cast<unsigned char>(text[i + 1]));
        const char c3 = text[i + 2];
        const char c4 = text[i + 3];
        const bool pad3 = c3 == '=';
        const bool pad4 = c4 == '=';
        const int c = pad3 ? 0 : value_of(static_cast<unsigned char>(c3));
        const int d = pad4 ? 0 : value_of(static_cast<unsigned char>(c4));
        if (a < 0 || b < 0 || c < 0 || d < 0)
            return false;
        if ((pad3 && !pad4) || (pad3 && i + 4 != text.size()))
            return false;
        if (pad4 && i + 4 != text.size())
            return false;
        const uint32_t v = (static_cast<uint32_t>(a) << 18) |
                           (static_cast<uint32_t>(b) << 12) |
                           (static_cast<uint32_t>(c) << 6) | static_cast<uint32_t>(d);
        out.push_back(static_cast<char>((v >> 16) & 0xFF));
        if (!pad3)
            out.push_back(static_cast<char>((v >> 8) & 0xFF));
        if (!pad4)
            out.push_back(static_cast<char>(v & 0xFF));
    }
    return true;
}

std::string serialize_profile(const ProfileBundle& bundle)
{
    std::string out;
    out += "LMPROFILE 1\n";
    out += "schema=" + std::to_string(profile_schema_version()) + "\n";
    out += "app_version=" + wide_to_utf8(bundle.app_version) + "\n";
    out += "exported_at=" + std::to_string(bundle.exported_at_unix) + "\n";
    out += "settings=" + base64_encode(wide_to_utf8(bundle.settings_ini)) + "\n";
    out += "playlists=" + std::to_string(bundle.playlists.size()) + "\n";
    for (const ProfilePlaylistFile& playlist : bundle.playlists) {
        out += "playlist=" + base64_encode(wide_to_utf8(playlist.name)) + "\t" +
               base64_encode(playlist.bytes) + "\n";
    }
    out += "youtube_playlists=" + base64_encode(bundle.youtube_playlists) + "\n";
    out += "session=" + base64_encode(bundle.session) + "\n";
    out += "END\n";
    return out;
}

bool parse_profile(const std::string& bytes, ProfileBundle& out, std::wstring& error)
{
    error.clear();
    out = ProfileBundle{};
    if (bytes.empty()) {
        error = L"The selected file is empty.";
        return false;
    }
    if (bytes.size() > kMaxProfileBytes) {
        error = L"The selected profile is too large.";
        return false;
    }
    size_t pos = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF)
        pos = 3;
    auto next_line = [&](std::string& line) -> bool {
        if (pos >= bytes.size())
            return false;
        const size_t nl = bytes.find('\n', pos);
        const size_t end = nl == std::string::npos ? bytes.size() : nl;
        line.assign(bytes, pos, end - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        pos = nl == std::string::npos ? bytes.size() : nl + 1;
        return true;
    };
    std::string line;
    if (!next_line(line) || line != "LMPROFILE 1") {
        error = L"Not a LightMusic profile (missing LMPROFILE header).";
        return false;
    }
    bool saw_schema = false;
    bool saw_version = false;
    bool saw_exported = false;
    bool saw_settings = false;
    bool saw_end = false;
    long long declared_playlists = -1;
    while (next_line(line)) {
        if (line.empty())
            continue;
        if (line == "END") {
            saw_end = true;
            break;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key == "schema") {
            saw_schema = true;
            wchar_t* end = nullptr;
            const long parsed = std::wcstol(utf8_to_wide(value).c_str(), &end, 10);
            if (parsed != 1) {
                error = L"Unsupported profile schema version.";
                return false;
            }
        } else if (key == "app_version") {
            out.app_version = utf8_to_wide(value);
            saw_version = !out.app_version.empty();
        } else if (key == "exported_at") {
            wchar_t* end = nullptr;
            const std::wstring wide = utf8_to_wide(value);
            out.exported_at_unix = std::wcstoll(wide.c_str(), &end, 10);
            saw_exported = end && end != wide.c_str();
        } else if (key == "settings") {
            std::string decoded;
            if (!base64_decode(value, decoded)) {
                error = L"Corrupt profile settings section.";
                return false;
            }
            out.settings_ini = utf8_to_wide(decoded);
            saw_settings = !out.settings_ini.empty();
        } else if (key == "playlists") {
            wchar_t* end = nullptr;
            const std::wstring wide = utf8_to_wide(value);
            declared_playlists = std::wcstoll(wide.c_str(), &end, 10);
            if (!end || end == wide.c_str() || declared_playlists < 0 ||
                declared_playlists > static_cast<long long>(kMaxPlaylists)) {
                error = L"Invalid playlist count in profile.";
                return false;
            }
        } else if (key == "playlist") {
            if (out.playlists.size() >= kMaxPlaylists) {
                error = L"Profile contains too many playlists.";
                return false;
            }
            const size_t tab = value.find('\t');
            if (tab == std::string::npos) {
                error = L"Malformed playlist entry in profile.";
                return false;
            }
            std::string name_bytes;
            std::string data_bytes;
            if (!base64_decode(value.substr(0, tab), name_bytes) ||
                !base64_decode(value.substr(tab + 1), data_bytes)) {
                error = L"Corrupt playlist data in profile.";
                return false;
            }
            if (data_bytes.size() > kMaxPlaylistBytes) {
                error = L"A playlist in the profile is too large.";
                return false;
            }
            ProfilePlaylistFile playlist;
            playlist.name = utf8_to_wide(name_bytes);
            playlist.bytes = std::move(data_bytes);
            if (!safe_playlist_name(playlist.name)) {
                error = L"Invalid playlist name in profile.";
                return false;
            }
            out.playlists.push_back(std::move(playlist));
        } else if (key == "youtube_playlists") {
            if (!base64_decode(value, out.youtube_playlists)) {
                error = L"Corrupt YouTube section in profile.";
                return false;
            }
        } else if (key == "session") {
            if (!base64_decode(value, out.session)) {
                error = L"Corrupt session section in profile.";
                return false;
            }
        }
    }
    if (!saw_schema || !saw_version || !saw_exported || !saw_settings || !saw_end) {
        error = L"The profile is incomplete or corrupt.";
        return false;
    }
    if (declared_playlists >= 0 && declared_playlists != static_cast<long long>(out.playlists.size())) {
        error = L"Playlist section is incomplete.";
        return false;
    }
    out.schema = profile_schema_version();
    return true;
}

bool remap_known_folder_path(const std::wstring& path, const KnownFolders& current,
                             std::wstring& out_path)
{
    out_path.clear();
    if (path.empty())
        return false;
    // Normalize slash direction without touching the original.
    std::wstring norm = path;
    for (wchar_t& c : norm) {
        if (c == L'/')
            c = L'\\';
    }
    const std::wstring lower = lower_ascii(norm);
    // Find "\users\<old>\", then optionally "onedrive\", then a known folder.
    const size_t users_pos = lower.find(L"\\users\\");
    if (users_pos == std::wstring::npos)
        return false;
    size_t cursor = users_pos + 7;
    const size_t user_end = norm.find(L'\\', cursor);
    if (user_end == std::wstring::npos)
        return false;
    cursor = user_end + 1;
    if (starts_with_ci(lower, cursor, L"onedrive\\"))
        cursor += 9;
    const size_t folder_end = norm.find(L'\\', cursor);
    const std::wstring folder =
        lower_ascii(norm.substr(cursor, folder_end == std::wstring::npos
                                           ? std::wstring::npos
                                           : folder_end - cursor));
    const std::wstring suffix =
        folder_end == std::wstring::npos ? std::wstring() : norm.substr(folder_end);
    const std::wstring* target = nullptr;
    if (folder == L"music")
        target = &current.music;
    else if (folder == L"desktop")
        target = &current.desktop;
    else if (folder == L"documents")
        target = &current.documents;
    else if (folder == L"downloads")
        target = &current.downloads;
    else if (folder == L"pictures")
        target = &current.pictures;
    else if (folder == L"videos")
        target = &current.videos;
    if (!target || target->empty())
        return false;
    std::wstring base = *target;
    while (base.size() > 3 && (base.back() == L'\\' || base.back() == L'/'))
        base.pop_back();
    out_path = base + suffix;
    return !out_path.empty();
}

ProfilePlaylistFile rewrite_playlist_paths(
    const ProfilePlaylistFile& input, const KnownFolders& current,
    const std::function<bool(const std::wstring&)>& file_exists, int& remapped_entries)
{
    remapped_entries = 0;
    ProfilePlaylistFile out = input;
    out.bytes.clear();
    out.bytes.reserve(input.bytes.size());
    size_t pos = 0;
    while (pos < input.bytes.size()) {
        const size_t nl = input.bytes.find('\n', pos);
        const size_t end = nl == std::string::npos ? input.bytes.size() : nl;
        std::string line = input.bytes.substr(pos, end - pos);
        std::string newline = nl == std::string::npos ? std::string() : std::string("\n");
        const bool cr = !line.empty() && line.back() == '\r';
        if (cr)
            line.pop_back();
        const size_t start = line.find_first_not_of(" \t");
        if (start != std::string::npos && line[start] != '#' &&
            line.find("://") == std::string::npos) {
            const std::wstring wide = utf8_to_wide(line.substr(start));
            if (is_absolute_local_path(wide)) {
                std::wstring remapped;
                if (remap_known_folder_path(wide, current, remapped) &&
                    remapped != wide && file_exists(remapped)) {
                    line = line.substr(0, start) + wide_to_utf8(remapped);
                    ++remapped_entries;
                }
            }
        }
        out.bytes += line;
        if (cr)
            out.bytes.push_back('\r');
        out.bytes += newline;
        pos = nl == std::string::npos ? input.bytes.size() : nl + 1;
    }
    return out;
}

int count_missing_playlist_entries(const ProfilePlaylistFile& playlist,
                                   const std::function<bool(const std::wstring&)>& file_exists)
{
    int missing = 0;
    size_t pos = 0;
    if (playlist.bytes.size() >= 3 && static_cast<unsigned char>(playlist.bytes[0]) == 0xEF &&
        static_cast<unsigned char>(playlist.bytes[1]) == 0xBB &&
        static_cast<unsigned char>(playlist.bytes[2]) == 0xBF)
        pos = 3;
    while (pos < playlist.bytes.size()) {
        const size_t nl = playlist.bytes.find('\n', pos);
        const size_t end = nl == std::string::npos ? playlist.bytes.size() : nl;
        std::string line = playlist.bytes.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        pos = nl == std::string::npos ? playlist.bytes.size() : nl + 1;
        const size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#')
            continue;
        if (line.find("://") != std::string::npos)
            continue;
        const std::wstring path = trim_ws(utf8_to_wide(line));
        if (path.empty())
            continue;
        if (!file_exists(path))
            ++missing;
    }
    return missing;
}
