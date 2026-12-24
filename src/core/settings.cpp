#include "settings.h"

#include <cerrno>
#include <cstdlib>
#include <limits>

#include "format.h"

namespace {

bool parse_int(const std::wstring& value, long long& out)
{
    if (value.empty()) {
        return false;
    }
    errno = 0;
    wchar_t* end = nullptr;
    long long parsed = std::wcstoll(value.c_str(), &end, 10);
    if (end == value.c_str() || *end != L'\0' || errno == ERANGE) {
        return false;
    }
    out = parsed;
    return true;
}

bool parse_bool(const std::wstring& value, bool& out)
{
    std::wstring lower = to_lower_ascii(value);
    if (lower == L"1" || lower == L"true" || lower == L"yes" || lower == L"on") {
        out = true;
        return true;
    }
    if (lower == L"0" || lower == L"false" || lower == L"no" || lower == L"off") {
        out = false;
        return true;
    }
    return false;
}

bool fits_int(long long value)
{
    return value >= std::numeric_limits<int>::min() && value <= std::numeric_limits<int>::max();
}

void apply_int_clamped(const std::wstring& value, int lo, int hi, int fallback, int& target)
{
    long long parsed = 0;
    if (!parse_int(value, parsed) || !fits_int(parsed)) {
        target = fallback;
        return;
    }
    if (parsed < lo) {
        parsed = lo;
    }
    if (parsed > hi) {
        parsed = hi;
    }
    target = static_cast<int>(parsed);
}

void apply_bool(const std::wstring& value, bool fallback, bool& target)
{
    bool parsed = false;
    target = parse_bool(value, parsed) ? parsed : fallback;
}

void apply_window_pos(const std::wstring& value, int fallback, int& target)
{
    long long parsed = 0;
    target = (parse_int(value, parsed) && fits_int(parsed)) ? static_cast<int>(parsed) : fallback;
}

void apply_window_size(const std::wstring& value, int minimum, int fallback, int& target)
{
    long long parsed = 0;
    if (!parse_int(value, parsed) || !fits_int(parsed)) {
        target = fallback;
        return;
    }
    if (parsed < minimum) {
        parsed = minimum;
    }
    target = static_cast<int>(parsed);
}

} // namespace

std::wstring settings_to_ini(const AppSettings& settings)
{
    std::wstring out;
    auto line = [&out](const wchar_t* key, const std::wstring& value) {
        out += key;
        out.push_back(L'=');
        out += value;
        out += L"\r\n";
    };
    auto int_line = [&line](const wchar_t* key, long long value) {
        line(key, std::to_wstring(value));
    };

    int_line(L"close_to_tray", settings.close_to_tray ? 1 : 0);
    int_line(L"volume", settings.volume);
    int_line(L"shuffle", settings.shuffle ? 1 : 0);
    int_line(L"repeat_mode", settings.repeat_mode);
    int_line(L"sort_column", settings.sort_column);
    int_line(L"sort_descending", settings.sort_descending ? 1 : 0);
    int_line(L"window_x", settings.window_x);
    int_line(L"window_y", settings.window_y);
    int_line(L"window_w", settings.window_w);
    int_line(L"window_h", settings.window_h);
    int_line(L"playlist_sidebar", settings.playlist_sidebar ? 1 : 0);
    int_line(L"explorer_view", settings.explorer_view ? 1 : 0);
    int_line(L"minimal_mode", settings.minimal_mode ? 1 : 0);
    int_line(L"visible_columns", static_cast<long long>(settings.visible_columns & 0x1FFu));
    for (const std::wstring& root : settings.library_roots) {
        line(L"root", root);
    }
    for (const std::wstring& file : settings.imported_files) {
        line(L"imported_file", file);
    }
    return out;
}

AppSettings settings_from_ini(const std::wstring& ini_text)
{
    AppSettings settings;

    size_t pos = 0;
    if (!ini_text.empty() && ini_text[0] == 0xFEFF) {
        pos = 1;
    }

    while (pos < ini_text.size()) {
        size_t newline = ini_text.find(L'\n', pos);
        size_t end = newline == std::wstring::npos ? ini_text.size() : newline;
        std::wstring raw = ini_text.substr(pos, end - pos);
        pos = newline == std::wstring::npos ? ini_text.size() : newline + 1;

        std::wstring text = trim_ws(raw);
        if (text.empty() || text[0] == L';' || text[0] == L'#' || text[0] == L'[') {
            continue;
        }
        size_t eq = text.find(L'=');
        if (eq == std::wstring::npos) {
            continue;
        }
        std::wstring key = to_lower_ascii(trim_ws(text.substr(0, eq)));
        std::wstring value = trim_ws(text.substr(eq + 1));

        if (key == L"close_to_tray") {
            apply_bool(value, true, settings.close_to_tray);
        } else if (key == L"volume") {
            apply_int_clamped(value, 0, 100, 80, settings.volume);
        } else if (key == L"shuffle") {
            apply_bool(value, false, settings.shuffle);
        } else if (key == L"repeat_mode") {
            apply_int_clamped(value, 0, 2, 0, settings.repeat_mode);
        } else if (key == L"sort_column") {
            apply_int_clamped(value, 0, 5, 0, settings.sort_column);
        } else if (key == L"sort_descending") {
            apply_bool(value, false, settings.sort_descending);
        } else if (key == L"window_x") {
            apply_window_pos(value, -32000, settings.window_x);
        } else if (key == L"window_y") {
            apply_window_pos(value, -32000, settings.window_y);
        } else if (key == L"window_w") {
            apply_window_size(value, 640, 1120, settings.window_w);
        } else if (key == L"window_h") {
            apply_window_size(value, 480, 720, settings.window_h);
        } else if (key == L"playlist_sidebar") {
            apply_bool(value, true, settings.playlist_sidebar);
        } else if (key == L"explorer_view") {
            apply_bool(value, false, settings.explorer_view);
        } else if (key == L"minimal_mode") {
            apply_bool(value, false, settings.minimal_mode);
        } else if (key == L"visible_columns") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed)) {
                const uint32_t mask = static_cast<uint32_t>(parsed) & 0x1FFu;
                settings.visible_columns = mask != 0 ? mask : 0x1FFu;
            } else {
                settings.visible_columns = 0x1FFu;
            }
        } else if (key == L"root") {
            if (!value.empty()) {
                settings.library_roots.push_back(value);
            }
        } else if (key == L"imported_file") {
            if (!value.empty()) {
                settings.imported_files.push_back(value);
            }
        }
    }

    return settings;
}
