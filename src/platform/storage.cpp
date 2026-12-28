#include "platform/storage.h"

#include <string>
#include <utility>
#include <vector>

#include "core/cache.h"
#include "core/settings.h"
#include "platform/platform_internal.h"
#include "platform/util.h"

namespace {

bool load_text_file(const wchar_t* name, std::wstring& out)
{
    out.clear();
    const std::wstring path = platform_data_file(name);
    if (path.empty())
        return false;
    std::string bytes;
    if (!lm_read_file_bytes(path, bytes))
        return false;
    // Tolerate a UTF-8 BOM written by other editors.
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    out = lm_utf8_to_wide(bytes);
    return true;
}

bool save_text_file(const wchar_t* name, const std::wstring& text)
{
    const std::wstring path = platform_data_file(name);
    if (path.empty())
        return false;
    std::string bytes = lm_wide_to_utf8(text);
    return lm_write_file_atomic(path, bytes);
}

} // namespace

bool load_settings(AppSettings& out)
{
    std::wstring text;
    if (!load_text_file(L"config.ini", text))
        return false;
    out = settings_from_ini(text);
    return true;
}

bool save_settings(const AppSettings& settings)
{
    return save_text_file(L"config.ini", settings_to_ini(settings));
}

bool load_library_cache(std::vector<Track>& out)
{
    const std::wstring path = platform_data_file(L"library.cache");
    if (path.empty())
        return false;
    std::string bytes;
    if (!lm_read_file_bytes(path, bytes))
        return false;
    std::vector<Track> parsed;
    if (!deserialize_library_cache(bytes, parsed))
        return false;
    out = std::move(parsed);
    return true;
}

bool save_library_cache(const std::vector<Track>& tracks)
{
    const std::wstring path = platform_data_file(L"library.cache");
    if (path.empty())
        return false;
    std::string bytes = serialize_library_cache(tracks);
    return lm_write_file_atomic(path, bytes);
}
