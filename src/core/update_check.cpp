#include "update_check.h"

#include <algorithm>
#include <cwchar>
#include <string>
#include <vector>

#include "json.h"
#include "utf8.h"

namespace {

std::wstring trim_ws(const std::wstring& value)
{
    const size_t first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return std::wstring();
    const size_t last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::wstring lower_ascii(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return value;
}

bool ends_with_ci(const std::wstring& value, const std::wstring& suffix)
{
    if (value.size() < suffix.size())
        return false;
    return lower_ascii(value.substr(value.size() - suffix.size())) == lower_ascii(suffix);
}

bool starts_with_https(const std::wstring& value)
{
    const std::wstring lower = lower_ascii(value.substr(0, std::min<size_t>(8, value.size())));
    return lower.rfind(L"https://", 0) == 0;
}

bool is_hex_digest(const std::wstring& value)
{
    if (value.size() != 64)
        return false;
    for (wchar_t c : value) {
        const bool hex = (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') ||
                         (c >= L'A' && c <= L'F');
        if (!hex)
            return false;
    }
    return true;
}

std::vector<unsigned long long> version_parts(const std::wstring& raw)
{
    std::vector<unsigned long long> parts;
    size_t i = 0;
    const std::wstring text = trim_ws(raw);
    if (i < text.size() && (text[i] == L'v' || text[i] == L'V'))
        ++i;
    while (i < text.size()) {
        if (text[i] < L'0' || text[i] > L'9')
            break;
        unsigned long long value = 0;
        while (i < text.size() && text[i] >= L'0' && text[i] <= L'9') {
            if (value > 1000000000ULL)
                value = 1000000000ULL;
            else
                value = value * 10 + static_cast<unsigned long long>(text[i] - L'0');
            ++i;
        }
        parts.push_back(value);
        if (i < text.size() && text[i] == L'.') {
            ++i;
            continue;
        }
        break;
    }
    return parts;
}

struct ParsedAsset {
    std::wstring name;
    std::wstring url;
    std::wstring digest;
    uint64_t size = 0;
};

bool parse_asset(jsonmini::JsonParser& parser, ParsedAsset& asset)
{
    if (!parser.consume(L'{'))
        return false;
    wchar_t ch = 0;
    while (parser.peek(ch)) {
        if (ch == L'}') {
            parser.consume(L'}');
            return true;
        }
        if (ch == L',') {
            parser.consume(L',');
            continue;
        }
        std::wstring key;
        if (!parser.parse_string(key) || !parser.consume(L':'))
            return false;
        if (key == L"name") {
            if (!parser.parse_string(asset.name))
                return false;
        } else if (key == L"browser_download_url") {
            if (!parser.parse_string(asset.url))
                return false;
        } else if (key == L"digest") {
            if (!parser.parse_string(asset.digest))
                return false;
        } else if (key == L"size") {
            double value = 0.0;
            if (parser.parse_number(value) && value > 0.0)
                asset.size = static_cast<uint64_t>(value);
            else if (!parser.skip_value())
                return false;
        } else if (!parser.skip_value()) {
            return false;
        }
    }
    return false;
}

} // namespace

std::wstring normalize_version(const std::wstring& raw)
{
    const std::vector<unsigned long long> parts = version_parts(raw);
    if (parts.empty())
        return std::wstring();
    std::wstring out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0)
            out.push_back(L'.');
        out += std::to_wstring(parts[i]);
    }
    return out;
}

int compare_versions(const std::wstring& a, const std::wstring& b)
{
    const std::vector<unsigned long long> left = version_parts(a);
    const std::vector<unsigned long long> right = version_parts(b);
    const size_t count = std::max(left.size(), right.size());
    for (size_t i = 0; i < count; ++i) {
        const unsigned long long l = i < left.size() ? left[i] : 0;
        const unsigned long long r = i < right.size() ? right[i] : 0;
        if (l < r)
            return -1;
        if (l > r)
            return 1;
    }
    return 0;
}

bool update_is_newer(const std::wstring& current, const std::wstring& latest)
{
    return compare_versions(latest, current) > 0;
}

bool parse_github_latest_release_json(const std::string& utf8, UpdateRelease& out,
                                      std::wstring* error_out)
{
    out = UpdateRelease{};
    const std::wstring text = utf8_to_wide(utf8);
    jsonmini::JsonParser parser(text);
    if (!parser.consume(L'{')) {
        if (error_out)
            *error_out = L"Update server returned an invalid response.";
        return false;
    }
    std::wstring tag;
    bool have_assets = false;
    wchar_t ch = 0;
    while (parser.peek(ch)) {
        if (ch == L'}') {
            parser.consume(L'}');
            break;
        }
        if (ch == L',') {
            parser.consume(L',');
            continue;
        }
        std::wstring key;
        if (!parser.parse_string(key) || !parser.consume(L':')) {
            if (error_out)
                *error_out = L"Update server returned an invalid response.";
            return false;
        }
        if (key == L"tag_name") {
            if (!parser.parse_string(tag)) {
                if (error_out)
                    *error_out = L"Update server returned an invalid response.";
                return false;
            }
        } else if (key == L"assets") {
            if (!parser.consume(L'[')) {
                if (error_out)
                    *error_out = L"Update server returned an invalid response.";
                return false;
            }
            have_assets = true;
            wchar_t ac = 0;
            while (parser.peek(ac)) {
                if (ac == L']') {
                    parser.consume(L']');
                    break;
                }
                if (ac == L',') {
                    parser.consume(L',');
                    continue;
                }
                if (ac != L'{') {
                    if (!parser.skip_value())
                        return false;
                    continue;
                }
                ParsedAsset asset;
                if (!parse_asset(parser, asset)) {
                    if (error_out)
                        *error_out = L"Update server returned an invalid response.";
                    return false;
                }
                if (!ends_with_ci(asset.name, L"-setup.exe") || out.found)
                    continue;
                if (!starts_with_https(asset.url))
                    continue;
                out.found = true;
                out.setup_name = asset.name;
                out.setup_url = asset.url;
                out.size_bytes = asset.size;
                const std::wstring digest = lower_ascii(trim_ws(asset.digest));
                if (digest.rfind(L"sha256:", 0) == 0) {
                    const std::wstring hex = digest.substr(7);
                    if (is_hex_digest(hex))
                        out.sha256 = hex;
                }
            }
        } else if (!parser.skip_value()) {
            if (error_out)
                *error_out = L"Update server returned an invalid response.";
            return false;
        }
    }
    const std::wstring version = normalize_version(tag);
    if (version.empty() || !have_assets || !out.found) {
        if (error_out)
            *error_out = out.found ? L"Update response has no version."
                                   : L"No installer was found in the latest release.";
        out = UpdateRelease{};
        return false;
    }
    out.tag = trim_ws(tag);
    out.version = version;
    return true;
}

std::wstring update_installer_file_name(const UpdateRelease& release)
{
    const std::wstring source = trim_ws(release.setup_name);
    std::wstring name;
    name.reserve(source.size());
    for (wchar_t c : source) {
        const bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                        (c >= L'0' && c <= L'9') || c == L'.' || c == L'-' || c == L'_';
        if (ok)
            name.push_back(c);
        else if (!name.empty() && name.back() != L'_')
            name.push_back(L'_');
    }
    while (!name.empty() && name.front() == L'.')
        name.erase(name.begin());
    while (name.find(L"..") != std::wstring::npos)
        name.replace(name.find(L".."), 2, L"_");
    if (name.empty())
        name = L"LightMusic-update-setup.exe";
    if (!ends_with_ci(name, L".exe"))
        name += L".exe";
    return name;
}
