#include "settings.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cwchar>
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

bool parse_double(const std::wstring& value, double& out)
{
    if (value.empty())
        return false;
    errno = 0;
    wchar_t* end = nullptr;
    const double parsed = std::wcstod(value.c_str(), &end);
    if (end == value.c_str() || *end != L'\0' || errno == ERANGE)
        return false;
    out = parsed;
    return true;
}

void apply_double_clamped(const std::wstring& value, double lo, double hi, double fallback,
                          double& target)
{
    double parsed = 0.0;
    if (!parse_double(value, parsed))
        target = fallback;
    else if (parsed < lo)
        target = lo;
    else if (parsed > hi)
        target = hi;
    else
        target = parsed;
}

bool parse_width_list(const std::wstring& value, std::vector<int>& out)
{
    std::vector<int> parsed_widths;
    size_t pos = 0;
    while (pos <= value.size()) {
        size_t comma = value.find(L',', pos);
        if (comma == std::wstring::npos)
            comma = value.size();
        const std::wstring token = trim_ws(value.substr(pos, comma - pos));
        pos = comma + 1;
        if (token.empty())
            continue;
        long long parsed = 0;
        if (!parse_int(token, parsed) || !fits_int(parsed))
            return false;
        parsed_widths.push_back(static_cast<int>(std::clamp(parsed, 20LL, 2000LL)));
        if (comma == value.size())
            break;
    }
    out = std::move(parsed_widths);
    return true;
}

std::wstring format_width_list(const std::vector<int>& widths)
{
    std::wstring out;
    for (size_t i = 0; i < widths.size(); ++i) {
        if (i > 0)
            out.push_back(L',');
        out += std::to_wstring(widths[i]);
    }
    return out;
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
    int_line(L"window_maximized", settings.window_maximized ? 1 : 0);
    int_line(L"playlist_sidebar", settings.playlist_sidebar ? 1 : 0);
    int_line(L"sidebar_width", settings.sidebar_width);
    int_line(L"playlist_sidebar_width", settings.playlist_sidebar_width);
    int_line(L"sort_numbered_first", settings.sort_numbered_first ? 1 : 0);
    int_line(L"explorer_view", settings.explorer_view ? 1 : 0);
    int_line(L"player_mode", settings.player_mode ? 1 : 0);
    int_line(L"visible_columns",
             static_cast<long long>(settings.visible_columns & kVisibleColumnsAllowed));
    int_line(L"youtube_visible_columns",
             static_cast<long long>(settings.youtube_visible_columns & kYouTubeColumnsAllowed));
    int_line(L"youtube_search_visible_columns",
             static_cast<long long>(settings.youtube_search_visible_columns &
                                    kYouTubeSearchColumnsAllowed));
    int_line(L"youtube_song_search_visible_columns",
             static_cast<long long>(settings.youtube_song_search_visible_columns &
                                    kYouTubeSongSearchColumnsAllowed));
    int_line(L"radio_visible_columns",
             static_cast<long long>(settings.radio_visible_columns & kRadioColumnsAllowed));
    int_line(L"theme_mode", settings.theme_mode);
    int_line(L"autoplay_youtube", settings.autoplay_youtube ? 1 : 0);
    int_line(L"autoplay_collapsed", settings.autoplay_collapsed ? 1 : 0);
    int_line(L"recommend_custom_balance", settings.recommend_custom_balance ? 1 : 0);
    int_line(L"recommend_subgenre_pct", settings.recommend_subgenre_pct);
    int_line(L"tray_enabled", settings.tray_enabled ? 1 : 0);
    int_line(L"tray_quick_panel", settings.tray_quick_panel ? 1 : 0);
    int_line(L"shortcut_start_menu", settings.shortcut_start_menu ? 1 : 0);
    int_line(L"shortcut_desktop", settings.shortcut_desktop ? 1 : 0);
    int_line(L"log_volume", settings.log_volume ? 1 : 0);
    int_line(L"fade_enabled", settings.fade_enabled ? 1 : 0);
    int_line(L"fade_seconds", settings.fade_seconds);
    int_line(L"zoom_percent", settings.zoom_percent);
    int_line(L"cue_import_mode", settings.cue_import_mode);
    int_line(L"layout_version", settings.layout_version);
    auto db_line = [&line](const wchar_t* key, double value) {
        wchar_t buf[32];
        swprintf(buf, 32, L"%.2f", value);
        line(key, buf);
    };
    int_line(L"rg_enabled", settings.replaygain_enabled ? 1 : 0);
    db_line(L"rg_default_db", settings.replaygain_default_db);
    int_line(L"rg_analyse", settings.replaygain_analyse_on_fly ? 1 : 0);
    db_line(L"rg_preamp_analyse_db", settings.replaygain_preamp_analyse_db);
    int_line(L"rg_use_tags", settings.replaygain_use_tags ? 1 : 0);
    db_line(L"rg_preamp_tags_db", settings.replaygain_preamp_tags_db);
    int_line(L"rg_album_source", settings.replaygain_album_source ? 1 : 0);
    if (!settings.library_column_widths.empty())
        line(L"library_column_widths", format_width_list(settings.library_column_widths));
    if (!settings.explorer_column_widths.empty())
        line(L"explorer_column_widths", format_width_list(settings.explorer_column_widths));
    if (!settings.playlist_column_widths.empty())
        line(L"playlist_column_widths", format_width_list(settings.playlist_column_widths));
    if (!settings.youtube_column_widths.empty())
        line(L"youtube_column_widths", format_width_list(settings.youtube_column_widths));
    if (!settings.youtube_search_column_widths.empty())
        line(L"youtube_search_column_widths", format_width_list(settings.youtube_search_column_widths));
    if (!settings.youtube_song_search_column_widths.empty())
        line(L"youtube_song_search_column_widths",
             format_width_list(settings.youtube_song_search_column_widths));
    if (!settings.radio_column_widths.empty())
        line(L"radio_column_widths", format_width_list(settings.radio_column_widths));
    for (const std::wstring& root : settings.library_roots) {
        line(L"root", root);
    }
    for (const std::wstring& file : settings.imported_files) {
        line(L"imported_file", file);
    }
    for (const std::wstring& name : settings.saved_playlist_order) {
        if (!name.empty())
            line(L"saved_playlist_order", name);
    }
    for (const SavedPlaylistSort& sort : settings.saved_playlist_sorts) {
        if (sort.name.empty())
            continue;
        const int column = std::clamp(sort.column, kSortColumnMin, kSortColumnMax);
        line(L"saved_playlist_sort",
             sort.name + L"\t" + std::to_wstring(column) + L"\t" +
                 (sort.descending ? L"1" : L"0"));
    }
    for (const UserRadio& radio : settings.user_radios) {
        if (radio.name.empty() || radio.url.empty())
            continue;
        const std::wstring& format = radio.format.empty() ? L"mp3" : radio.format;
        std::wstring entry = format + L"\t" + radio.name + L"\t" + radio.url;
        if (!radio.favicon.empty() || !radio.homepage.empty())
            entry += L"\t" + radio.favicon;
        if (!radio.homepage.empty())
            entry += L"\t" + radio.homepage;
        line(L"radio", entry);
    }
    for (const std::wstring& query : settings.youtube_last_song_searches)
        line(L"youtube_last_song_search", query);
    for (const std::wstring& query : settings.youtube_last_playlist_searches)
        line(L"youtube_last_playlist_search", query);
    for (const std::wstring& query : settings.radio_last_searches)
        line(L"radio_last_search", query);
    for (const std::wstring& entry : settings.youtube_listen_history)
        line(L"youtube_last_listen", entry);
    for (const std::wstring& entry : settings.local_listen_history)
        line(L"local_last_listen", entry);
    if (!settings.youtube_home_seed.empty())
        line(L"youtube_home_seed", settings.youtube_home_seed);
    for (const std::wstring& entry : settings.playback_history)
        line(L"play_history", entry);
    for (const std::wstring& entry : settings.youtube_egress_state)
        line(L"youtube_egress_state", entry);
    return out;
}

AppSettings settings_from_ini(const std::wstring& ini_text)
{
    AppSettings settings;

    size_t pos = 0;
    if (!ini_text.empty() && ini_text[0] == 0xFEFF) {
        pos = 1;
    }
    bool has_zoom_percent = false;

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
            apply_int_clamped(value, 0, 100, kVolumeDefault, settings.volume);
        } else if (key == L"shuffle") {
            apply_bool(value, false, settings.shuffle);
        } else if (key == L"repeat_mode") {
            apply_int_clamped(value, 0, 2, 0, settings.repeat_mode);
        } else if (key == L"sort_column") {
            apply_int_clamped(value, kSortColumnMin, kSortColumnMax, kSortColumnMin,
                              settings.sort_column);
        } else if (key == L"sort_descending") {
            apply_bool(value, false, settings.sort_descending);
        } else if (key == L"window_x") {
            apply_window_pos(value, -32000, settings.window_x);
        } else if (key == L"window_y") {
            apply_window_pos(value, -32000, settings.window_y);
        } else if (key == L"window_w") {
            apply_window_size(value, 640, kWindowDefaultWidth, settings.window_w);
        } else if (key == L"window_h") {
            apply_window_size(value, 480, kWindowDefaultHeight, settings.window_h);
        } else if (key == L"window_maximized") {
            apply_bool(value, false, settings.window_maximized);
        } else if (key == L"playlist_sidebar") {
            apply_bool(value, true, settings.playlist_sidebar);
        } else if (key == L"sidebar_width") {
            apply_int_clamped(value, kSidebarWidthMin, kSidebarWidthMax, kSidebarWidthDefault,
                              settings.sidebar_width);
        } else if (key == L"playlist_sidebar_width") {
            apply_int_clamped(value, kPlaylistWidthMin, kPlaylistWidthMax, kPlaylistWidthDefault,
                              settings.playlist_sidebar_width);
        } else if (key == L"sort_numbered_first") {
            apply_bool(value, true, settings.sort_numbered_first);
        } else if (key == L"explorer_view") {
            apply_bool(value, false, settings.explorer_view);
        } else if (key == L"player_mode") {
            apply_bool(value, false, settings.player_mode);
        } else if (key == L"visible_columns") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed)) {
                uint32_t mask = static_cast<uint32_t>(parsed) & kVisibleColumnsAllowed;
                // Legacy "all columns" default hid nothing; Artist now lives
                // under the title, so migrate that exact old default.
                if (mask == 0x1FFu)
                    mask = kVisibleColumnsDefault;
                settings.visible_columns = mask != 0 ? mask : kVisibleColumnsDefault;
            } else {
                settings.visible_columns = kVisibleColumnsDefault;
            }
        } else if (key == L"youtube_visible_columns") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed)) {
                uint32_t mask = static_cast<uint32_t>(parsed) & kYouTubeColumnsAllowed;
                if (mask == 0x1Fu)
                    mask = kYouTubeColumnsDefault;
                settings.youtube_visible_columns = mask != 0 ? mask : kYouTubeColumnsDefault;
            }
        } else if (key == L"youtube_search_visible_columns") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed)) {
                uint32_t mask = static_cast<uint32_t>(parsed) & kYouTubeSearchColumnsAllowed;
                if (mask == 0x107u)
                    mask = kYouTubeSearchColumnsDefault;
                settings.youtube_search_visible_columns =
                    mask != 0 ? mask : kYouTubeSearchColumnsDefault;
            }
        } else if (key == L"youtube_song_search_visible_columns") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed)) {
                uint32_t mask = static_cast<uint32_t>(parsed) & kYouTubeSongSearchColumnsAllowed;
                if (mask == 0x17u)
                    mask = kYouTubeSongSearchColumnsDefault;
                settings.youtube_song_search_visible_columns =
                    mask != 0 ? mask : kYouTubeSongSearchColumnsDefault;
            }
        } else if (key == L"radio_visible_columns") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed)) {
                const uint32_t mask = static_cast<uint32_t>(parsed) & kRadioColumnsAllowed;
                settings.radio_visible_columns = mask != 0 ? mask : kRadioColumnsDefault;
            }
        } else if (key == L"theme_mode") {
            apply_int_clamped(value, 0, 2, 0, settings.theme_mode);
        } else if (key == L"autoplay_youtube") {
            apply_bool(value, false, settings.autoplay_youtube);
        } else if (key == L"autoplay_collapsed") {
            apply_bool(value, false, settings.autoplay_collapsed);
        } else if (key == L"recommend_custom_balance") {
            apply_bool(value, false, settings.recommend_custom_balance);
        } else if (key == L"recommend_subgenre_pct") {
            apply_int_clamped(value, 0, 100, kRecommendSubgenreDefaultPct,
                              settings.recommend_subgenre_pct);
        } else if (key == L"tray_enabled") {
            apply_bool(value, true, settings.tray_enabled);
        } else if (key == L"tray_quick_panel") {
            apply_bool(value, true, settings.tray_quick_panel);
        } else if (key == L"shortcut_start_menu") {
            apply_bool(value, true, settings.shortcut_start_menu);
        } else if (key == L"shortcut_desktop") {
            apply_bool(value, true, settings.shortcut_desktop);
        } else if (key == L"log_volume") {
            apply_bool(value, false, settings.log_volume);
        } else if (key == L"fade_enabled") {
            apply_bool(value, false, settings.fade_enabled);
        } else if (key == L"fade_seconds") {
            apply_int_clamped(value, 0, 30, 3, settings.fade_seconds);
        } else if (key == L"zoom_percent") {
            long long parsed = kZoomDefaultPercent;
            if (parse_int(value, parsed)) {
                settings.zoom_percent =
                    std::clamp(static_cast<int>(parsed), kZoomMinPercent, kZoomMaxPercent);
                has_zoom_percent = true;
            }
        } else if (key == L"cue_import_mode") {
            apply_int_clamped(value, 0, 2, 1, settings.cue_import_mode);
        } else if (key == L"layout_version") {
            long long parsed = 0;
            if (parse_int(value, parsed) && fits_int(parsed))
                settings.layout_version = static_cast<int>(std::clamp(parsed, 0LL, 100LL));
        } else if (key == L"font_scale") {
            // Legacy config: 0 small, 1 medium, 2 large (100 = medium/default).
            if (!has_zoom_percent) {
                long long legacy = 1;
                if (parse_int(value, legacy)) {
                    settings.zoom_percent = legacy == 0 ? 95 : (legacy == 2 ? 105 : 100);
                }
            }
        } else if (key == L"rg_enabled") {
            apply_bool(value, false, settings.replaygain_enabled);
        } else if (key == L"rg_default_db") {
            apply_double_clamped(value, -30.0, 30.0, 0.0, settings.replaygain_default_db);
        } else if (key == L"rg_analyse") {
            apply_bool(value, false, settings.replaygain_analyse_on_fly);
        } else if (key == L"rg_preamp_analyse_db") {
            apply_double_clamped(value, -30.0, 30.0, 0.0, settings.replaygain_preamp_analyse_db);
        } else if (key == L"rg_use_tags") {
            apply_bool(value, true, settings.replaygain_use_tags);
        } else if (key == L"rg_preamp_tags_db") {
            apply_double_clamped(value, -30.0, 30.0, 0.0, settings.replaygain_preamp_tags_db);
        } else if (key == L"rg_album_source") {
            apply_bool(value, false, settings.replaygain_album_source);
        } else if (key == L"library_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.library_column_widths = std::move(widths);
        } else if (key == L"explorer_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.explorer_column_widths = std::move(widths);
        } else if (key == L"playlist_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.playlist_column_widths = std::move(widths);
        } else if (key == L"youtube_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.youtube_column_widths = std::move(widths);
        } else if (key == L"youtube_search_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.youtube_search_column_widths = std::move(widths);
        } else if (key == L"youtube_song_search_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.youtube_song_search_column_widths = std::move(widths);
        } else if (key == L"radio_column_widths") {
            std::vector<int> widths;
            if (parse_width_list(value, widths))
                settings.radio_column_widths = std::move(widths);
        } else if (key == L"root") {
            if (!value.empty()) {
                settings.library_roots.push_back(value);
            }
        } else if (key == L"imported_file") {
            if (!value.empty()) {
                settings.imported_files.push_back(value);
            }
        } else if (key == L"saved_playlist_order") {
            if (!value.empty())
                settings.saved_playlist_order.push_back(value);
        } else if (key == L"saved_playlist_sort") {
            const size_t tab1 = value.find(L'\t');
            const size_t tab2 = tab1 == std::wstring::npos ? std::wstring::npos
                                                           : value.find(L'\t', tab1 + 1);
            if (tab1 != std::wstring::npos && tab2 != std::wstring::npos) {
                SavedPlaylistSort entry;
                entry.name = trim_ws(value.substr(0, tab1));
                long long column = 0;
                if (!entry.name.empty() &&
                    parse_int(trim_ws(value.substr(tab1 + 1, tab2 - tab1 - 1)), column) &&
                    fits_int(column)) {
                    entry.column = std::clamp(static_cast<int>(column), kSortColumnMin,
                                              kSortColumnMax);
                    bool parsed = false;
                    entry.descending =
                        parse_bool(trim_ws(value.substr(tab2 + 1)), parsed) ? parsed : false;
                    settings.saved_playlist_sorts.push_back(std::move(entry));
                }
            }
        } else if (key == L"radio") {
            const size_t tab1 = value.find(L'\t');
            const size_t tab2 = tab1 == std::wstring::npos ? std::wstring::npos
                                                           : value.find(L'\t', tab1 + 1);
            if (tab1 != std::wstring::npos && tab2 != std::wstring::npos) {
                const size_t tab3 = value.find(L'\t', tab2 + 1);
                const size_t tab4 =
                    tab3 == std::wstring::npos ? std::wstring::npos : value.find(L'\t', tab3 + 1);
                UserRadio radio;
                radio.format = to_lower_ascii(trim_ws(value.substr(0, tab1)));
                radio.name = trim_ws(value.substr(tab1 + 1, tab2 - tab1 - 1));
                radio.url = trim_ws(tab3 == std::wstring::npos
                                        ? value.substr(tab2 + 1)
                                        : value.substr(tab2 + 1, tab3 - tab2 - 1));
                if (tab3 != std::wstring::npos) {
                    const std::wstring favicon =
                        trim_ws(tab4 == std::wstring::npos
                                    ? value.substr(tab3 + 1)
                                    : value.substr(tab3 + 1, tab4 - tab3 - 1));
                    const std::wstring lower = to_lower_ascii(favicon);
                    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0)
                        radio.favicon = favicon;
                }
                if (tab4 != std::wstring::npos) {
                    const std::wstring homepage = trim_ws(value.substr(tab4 + 1));
                    const std::wstring lower = to_lower_ascii(homepage);
                    if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0)
                        radio.homepage = homepage;
                }
                if (radio.format != L"aac" && radio.format != L"aacp")
                    radio.format = L"mp3";
                if (!radio.name.empty() && !radio.url.empty())
                    settings.user_radios.push_back(std::move(radio));
            }
        } else if (key == L"youtube_last_song_search") {
            if (!value.empty() &&
                settings.youtube_last_song_searches.size() < kLastSearchLimit)
                settings.youtube_last_song_searches.push_back(value);
        } else if (key == L"youtube_last_playlist_search") {
            if (!value.empty() &&
                settings.youtube_last_playlist_searches.size() < kLastSearchLimit)
                settings.youtube_last_playlist_searches.push_back(value);
        } else if (key == L"radio_last_search") {
            if (!value.empty() && settings.radio_last_searches.size() < kLastSearchLimit)
                settings.radio_last_searches.push_back(value);
        } else if (key == L"youtube_last_listen") {
            if (!youtube_listen_id_of(value).empty() &&
                settings.youtube_listen_history.size() < kListenHistoryLimit)
                settings.youtube_listen_history.push_back(value);
        } else if (key == L"local_last_listen") {
            if (!local_listen_query_of(value).empty() &&
                settings.local_listen_history.size() < kListenHistoryLimit)
                settings.local_listen_history.push_back(value);
        } else if (key == L"youtube_home_seed") {
            settings.youtube_home_seed = value;
        } else if (key == L"play_history") {
            if (!value.empty() && settings.playback_history.size() < 100)
                settings.playback_history.push_back(value);
        } else if (key == L"youtube_egress_state") {
            if (!value.empty() && settings.youtube_egress_state.size() < 32)
                settings.youtube_egress_state.push_back(value);
        }
    }

    return settings;
}

namespace {

std::wstring clean_last_search_query(const std::wstring& query)
{
    std::wstring cleaned;
    cleaned.reserve(query.size());
    for (wchar_t ch : query) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            cleaned.push_back(ch);
    }
    return trim_ws(cleaned);
}

} // namespace

int find_last_search(const std::vector<std::wstring>& list, const std::wstring& query)
{
    const std::wstring wanted = to_lower_ascii(clean_last_search_query(query));
    if (wanted.empty())
        return -1;
    for (size_t i = 0; i < list.size(); ++i) {
        if (to_lower_ascii(clean_last_search_query(last_search_query_of(list[i]))) ==
            wanted)
            return static_cast<int>(i);
    }
    return -1;
}

namespace {

struct ParsedLastSearch {
    std::wstring label;
    std::wstring query;
    long long ts = 0;
};

bool parse_ts_part(const std::wstring& part, long long& out_ts)
{
    // Unix seconds (10 digits from 2001 on). Shorter digit runs stay
    // query text, so numeric legacy queries are never misread.
    if (part.size() < 10)
        return false;
    long long value = 0;
    for (wchar_t ch : part) {
        if (ch < L'0' || ch > L'9')
            return false;
        value = value * 10 + (ch - L'0');
    }
    if (value < 1000000000LL)
        return false;
    out_ts = value;
    return true;
}

ParsedLastSearch parse_last_search_entry(const std::wstring& entry)
{
    std::vector<std::wstring> parts;
    size_t begin = 0;
    while (true) {
        const size_t tab = entry.find(L'\t', begin);
        if (tab == std::wstring::npos) {
            parts.push_back(entry.substr(begin));
            break;
        }
        parts.push_back(entry.substr(begin, tab - begin));
        begin = tab + 1;
    }
    ParsedLastSearch parsed;
    if (parts.size() >= 2 && parse_ts_part(parts.back(), parsed.ts))
        parts.pop_back();
    if (parts.size() == 1) {
        parsed.query = parts[0];
        parsed.label = parts[0];
    } else if (parts.size() >= 2) {
        parsed.query = parts[1];
        parsed.label = parts[0].empty() ? parts[1] : parts[0];
    }
    return parsed;
}

std::wstring format_last_search_entry(const std::wstring& label,
                                      const std::wstring& query, long long ts)
{
    std::wstring entry = to_lower_ascii(label) == to_lower_ascii(query)
                             ? query
                             : label + L'\t' + query;
    if (ts > 0)
        entry += L'\t' + std::to_wstring(ts);
    return entry;
}

} // namespace

std::wstring last_search_query_of(const std::wstring& entry)
{
    return parse_last_search_entry(entry).query;
}

std::wstring last_search_label_of(const std::wstring& entry)
{
    return parse_last_search_entry(entry).label;
}

long long last_search_ts_of(const std::wstring& entry)
{
    return parse_last_search_entry(entry).ts;
}

bool rename_last_search_entry(std::vector<std::wstring>& list, size_t index,
                              const std::wstring& label)
{
    if (index >= list.size())
        return false;
    const ParsedLastSearch parsed = parse_last_search_entry(list[index]);
    const std::wstring cleaned = clean_last_search_query(label);
    if (cleaned.empty() || parsed.query.empty())
        return false;
    list[index] = format_last_search_entry(cleaned, parsed.query, parsed.ts);
    return true;
}

bool remove_last_search_entry(std::vector<std::wstring>& list, size_t index)
{
    if (index >= list.size())
        return false;
    list.erase(list.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

void push_last_search(std::vector<std::wstring>& list, const std::wstring& query,
                      long long ts)
{
    const std::wstring cleaned = clean_last_search_query(query);
    if (cleaned.empty())
        return;
    const int existing = find_last_search(list, cleaned);
    std::wstring label = cleaned;
    long long entry_ts = ts;
    if (existing >= 0) {
        // A fresh search for a renamed entry keeps its custom label
        // (and its stamp when the caller passes none).
        const ParsedLastSearch parsed =
            parse_last_search_entry(list[static_cast<size_t>(existing)]);
        label = parsed.label;
        if (entry_ts <= 0)
            entry_ts = parsed.ts;
        list.erase(list.begin() + existing);
    }
    list.insert(list.begin(), format_last_search_entry(label, cleaned, entry_ts));
    if (list.size() > kLastSearchLimit)
        list.resize(kLastSearchLimit);
}

std::vector<RecentSearchItem> merge_recent_searches(
    const std::vector<std::wstring>& list_a, int source_a,
    const std::vector<std::wstring>& list_b, int source_b, size_t limit)
{
    struct Stamped {
        RecentSearchItem item;
        size_t order = 0; // global collection order, stable tie-break
    };
    std::vector<Stamped> stamped;
    std::vector<RecentSearchItem> legacy;
    size_t order = 0;
    const auto collect = [&](const std::vector<std::wstring>& list, int source) {
        for (size_t i = 0; i < list.size(); ++i) {
            RecentSearchItem item;
            item.source = source;
            item.index = i;
            item.ts = last_search_ts_of(list[i]);
            if (item.ts > 0)
                stamped.push_back({ item, order });
            else
                legacy.push_back(item);
            ++order;
        }
    };
    collect(list_a, source_a);
    collect(list_b, source_b);
    std::stable_sort(stamped.begin(), stamped.end(),
                     [](const Stamped& left, const Stamped& right) {
                         return left.item.ts > right.item.ts;
                     });
    std::vector<RecentSearchItem> merged;
    merged.reserve(std::min(limit, stamped.size() + legacy.size()));
    for (const Stamped& entry : stamped) {
        if (merged.size() >= limit)
            break;
        merged.push_back(entry.item);
    }
    for (const RecentSearchItem& item : legacy) {
        if (merged.size() >= limit)
            break;
        merged.push_back(item);
    }
    return merged;
}

namespace {

std::wstring clean_listen_text(const std::wstring& text)
{
    std::wstring cleaned;
    cleaned.reserve(text.size());
    for (wchar_t ch : text) {
        if (ch != L'\t' && ch != L'\r' && ch != L'\n')
            cleaned.push_back(ch);
    }
    return trim_ws(cleaned);
}

std::vector<std::wstring> split_tab_fields(const std::wstring& entry)
{
    std::vector<std::wstring> parts;
    size_t begin = 0;
    while (true) {
        const size_t tab = entry.find(L'\t', begin);
        if (tab == std::wstring::npos) {
            parts.push_back(entry.substr(begin));
            break;
        }
        parts.push_back(entry.substr(begin, tab - begin));
        begin = tab + 1;
    }
    return parts;
}

long long parse_history_ts(const std::wstring& part)
{
    if (part.empty())
        return 0;
    long long value = 0;
    for (wchar_t ch : part) {
        if (ch < L'0' || ch > L'9')
            return 0;
        value = value * 10 + (ch - L'0');
    }
    return value;
}

} // namespace

std::wstring youtube_listen_id_of(const std::wstring& entry)
{
    std::wstring id = entry.substr(0, entry.find(L'\t'));
    std::wstring cleaned;
    cleaned.reserve(id.size());
    for (wchar_t ch : id) {
        if (ch != L' ' && ch != L'\r' && ch != L'\n')
            cleaned.push_back(ch);
    }
    return cleaned;
}

std::wstring youtube_listen_artist_of(const std::wstring& entry)
{
    const std::vector<std::wstring> parts = split_tab_fields(entry);
    return parts.size() >= 3 ? trim_ws(parts[2]) : std::wstring();
}

std::wstring youtube_listen_title_of(const std::wstring& entry)
{
    const std::vector<std::wstring> parts = split_tab_fields(entry);
    return parts.size() >= 4 ? trim_ws(parts[3]) : std::wstring();
}

long long youtube_listen_ts_of(const std::wstring& entry)
{
    const std::vector<std::wstring> parts = split_tab_fields(entry);
    return parts.size() >= 2 ? parse_history_ts(parts[1]) : 0;
}

bool push_youtube_listen_history(std::vector<std::wstring>& list,
                                 const std::wstring& video_id, long long ts,
                                 const std::wstring& artist, const std::wstring& title)
{
    const std::wstring id = youtube_listen_id_of(video_id);
    if (id.empty())
        return false;
    const std::wstring clean_artist = clean_listen_text(artist);
    const std::wstring clean_title = clean_listen_text(title);
    auto format_entry = [&](long long stamp) {
        std::wstring entry = id;
        if (stamp > 0 || !clean_artist.empty() || !clean_title.empty()) {
            entry += L'\t' + std::to_wstring(stamp > 0 ? stamp : 0);
            if (!clean_artist.empty() || !clean_title.empty())
                entry += L'\t' + clean_artist + L'\t' + clean_title;
        }
        return entry;
    };
    // Replaying the most recent track keeps its entry (and timestamp); only
    // enrich legacy entries missing artist/title without changing the stamp.
    if (!list.empty() && youtube_listen_id_of(list.front()) == id) {
        const bool has_meta = !youtube_listen_artist_of(list.front()).empty() &&
                              !youtube_listen_title_of(list.front()).empty();
        const bool new_meta = !clean_artist.empty() || !clean_title.empty();
        if (!has_meta && new_meta) {
            const long long old_ts = youtube_listen_ts_of(list.front());
            list.front() = format_entry(old_ts > 0 ? old_ts : ts);
            return true;
        }
        return false;
    }
    std::vector<std::wstring> next;
    next.reserve(std::min(list.size() + 1, kListenHistoryLimit));
    next.push_back(format_entry(ts));
    for (const std::wstring& entry : list) {
        if (next.size() >= kListenHistoryLimit)
            break;
        if (youtube_listen_id_of(entry) == id)
            continue;
        next.push_back(entry);
    }
    if (next == list)
        return false;
    list = std::move(next);
    return true;
}

namespace {

struct ParsedLocalListen {
    std::wstring artist;
    std::wstring title;
    long long ts = 0;
};

ParsedLocalListen parse_local_listen(const std::wstring& entry)
{
    ParsedLocalListen parsed;
    const size_t tab1 = entry.find(L'\t');
    if (tab1 == std::wstring::npos)
        return parsed;
    const size_t tab2 = entry.find(L'\t', tab1 + 1);
    parsed.artist = trim_ws(entry.substr(0, tab1));
    parsed.title = trim_ws(tab2 == std::wstring::npos
                               ? entry.substr(tab1 + 1)
                               : entry.substr(tab1 + 1, tab2 - tab1 - 1));
    if (tab2 != std::wstring::npos) {
        const std::wstring stamp = trim_ws(entry.substr(tab2 + 1));
        if (!stamp.empty()) {
            long long value = 0;
            bool digits = true;
            for (wchar_t ch : stamp) {
                if (ch < L'0' || ch > L'9') {
                    digits = false;
                    break;
                }
                value = value * 10 + (ch - L'0');
            }
            if (digits)
                parsed.ts = value;
        }
    }
    return parsed;
}

std::wstring format_local_listen(const std::wstring& artist, const std::wstring& title,
                                 long long ts)
{
    std::wstring entry = artist + L'\t' + title;
    if (ts > 0)
        entry += L'\t' + std::to_wstring(ts);
    return entry;
}

} // namespace

std::wstring local_listen_query_of(const std::wstring& entry)
{
    const ParsedLocalListen parsed = parse_local_listen(entry);
    if (parsed.title.empty())
        return std::wstring();
    if (parsed.artist.empty())
        return parsed.title;
    return parsed.artist + L" " + parsed.title;
}

std::wstring local_listen_artist_of(const std::wstring& entry)
{
    return parse_local_listen(entry).artist;
}

std::wstring local_listen_title_of(const std::wstring& entry)
{
    return parse_local_listen(entry).title;
}

long long local_listen_ts_of(const std::wstring& entry)
{
    return parse_local_listen(entry).ts;
}

bool push_local_listen_history(std::vector<std::wstring>& list,
                               const std::wstring& artist, const std::wstring& title,
                               long long ts)
{
    const std::wstring clean_artist = clean_listen_text(artist);
    const std::wstring clean_title = clean_listen_text(title);
    if (clean_title.empty())
        return false;
    const std::wstring key = to_lower_ascii(clean_artist) + L"\t" + to_lower_ascii(clean_title);
    if (!list.empty()) {
        const ParsedLocalListen front = parse_local_listen(list.front());
        if (to_lower_ascii(front.artist) + L"\t" + to_lower_ascii(front.title) == key)
            return false;
    }
    std::vector<std::wstring> next;
    next.reserve(std::min(list.size() + 1, kListenHistoryLimit));
    next.push_back(format_local_listen(clean_artist, clean_title, ts));
    for (const std::wstring& entry : list) {
        if (next.size() >= kListenHistoryLimit)
            break;
        const ParsedLocalListen parsed = parse_local_listen(entry);
        if (to_lower_ascii(parsed.artist) + L"\t" + to_lower_ascii(parsed.title) == key)
            continue;
        next.push_back(entry);
    }
    if (next == list)
        return false;
    list = std::move(next);
    return true;
}
