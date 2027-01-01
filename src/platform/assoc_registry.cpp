#include "assoc_registry.h"

#include <windows.h>
#include <shlobj.h>

#include <cstddef>
#include <cwchar>

namespace lm::assocreg {
namespace {

bool reg_read_sz(HKEY root, const std::wstring& subkey, const wchar_t* name, std::wstring& out)
{
    out.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) ||
        size < sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
    st = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return false;
    out.assign(buf.data());
    return true;
}

bool reg_write_sz(HKEY root, const std::wstring& subkey, const wchar_t* name,
                  const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LSTATUS st =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool open_with_present(const std::wstring& ext_key, const std::wstring& progid)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, (ext_key + L"\\OpenWithProgids").c_str(), 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    const LSTATUS st = RegQueryValueExW(key, progid.c_str(), nullptr, &type, nullptr, nullptr);
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool ensure_open_with(const std::wstring& ext_key, const std::wstring& progid, bool& changed)
{
    changed = false;
    if (open_with_present(ext_key, progid))
        return true;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (ext_key + L"\\OpenWithProgids").c_str(), 0, nullptr, 0,
                        KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegSetValueExW(key, progid.c_str(), 0, REG_NONE, nullptr, 0);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return false;
    changed = true;
    return true;
}

bool remove_open_with(const std::wstring& ext_key, const std::wstring& progid)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, (ext_key + L"\\OpenWithProgids").c_str(), 0, KEY_SET_VALUE,
                      &key) != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegDeleteValueW(key, progid.c_str());
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool clear_user_choice_internal(const std::wstring& ext, const std::wstring& progid)
{
    const std::wstring base =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + ext;
    bool changed = false;
    std::wstring latest;
    if (!reg_read_sz(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest\\ProgId", L"ProgId", latest))
        reg_read_sz(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest", L"ProgId", latest);
    if (is_own_progid_for_ext(latest, ext.c_str()) || is_own_choice(latest, progid)) {
        if (RegDeleteTreeW(HKEY_CURRENT_USER, (base + L"\\UserChoiceLatest").c_str()) ==
            ERROR_SUCCESS)
            changed = true;
    }
    std::wstring legacy;
    if (reg_read_sz(HKEY_CURRENT_USER, base + L"\\UserChoice", L"ProgId", legacy) &&
        (is_own_progid_for_ext(legacy, ext.c_str()) || is_own_choice(legacy, progid))) {
        if (RegDeleteTreeW(HKEY_CURRENT_USER, (base + L"\\UserChoice").c_str()) == ERROR_SUCCESS)
            changed = true;
    }
    return changed;
}

} // namespace

bool valid_extension(const wchar_t* ext)
{
    if (!ext)
        return false;
    const std::wstring s(ext);
    if (s.size() < 2 || s.size() > 80 || s[0] != L'.')
        return false;
    for (size_t i = 1; i < s.size(); ++i) {
        const wchar_t c = s[i];
        const bool alnum = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') ||
                           (c >= L'0' && c <= L'9');
        const bool ok = alnum || c == L'.' || c == L'_' || c == L'-' || c == L'+';
        if (!ok)
            return false;
        if (c == L'.') {
            if (i == 1 || s[i - 1] == L'.' || i + 1 == s.size())
                return false;
        }
    }
    return true;
}

bool valid_progid(const wchar_t* progid)
{
    if (!progid || !*progid)
        return false;
    const std::wstring s(progid);
    if (s.size() > 128 || s.front() == L' ' || s.back() == L' ')
        return false;
    for (wchar_t c : s) {
        if (c < 0x20 || c == L'\\' || c == L'/' || c == L':')
            return false;
    }
    return true;
}

bool progid_equal(const std::wstring& a, const std::wstring& b)
{
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool is_own_choice(const std::wstring& stored_progid, const std::wstring& our_progid)
{
    return !stored_progid.empty() && !our_progid.empty() &&
           progid_equal(stored_progid, our_progid);
}

bool is_own_progid_for_ext(const std::wstring& stored_progid, const wchar_t* ext)
{
    if (stored_progid.empty() || !ext || !*ext)
        return false;
    if (progid_equal(stored_progid, std::wstring(L"LightMusic") + ext))
        return true;
    return progid_equal(stored_progid, L"Applications\\LightMusic.exe");
}

bool apply_claims(const std::vector<ClaimRequest>& requests, std::vector<bool>& results,
                  bool notify)
{
    results.assign(requests.size(), false);
    bool any_changed = false;
    for (size_t i = 0; i < requests.size(); ++i) {
        const ClaimRequest& r = requests[i];
        if (!valid_extension(r.ext.c_str()) || !valid_progid(r.progid.c_str()))
            continue;
        const std::wstring ext_key = L"Software\\Classes\\" + r.ext;
        if (r.enable) {
            bool ok = true;
            std::wstring current;
            if (!reg_read_sz(HKEY_CURRENT_USER, ext_key, nullptr, current) ||
                !progid_equal(current, r.progid)) {
                if (reg_write_sz(HKEY_CURRENT_USER, ext_key, nullptr, r.progid))
                    any_changed = true;
                else
                    ok = false;
            }
            bool ow_changed = false;
            if (!ensure_open_with(ext_key, r.progid, ow_changed))
                ok = false;
            else if (ow_changed)
                any_changed = true;
            results[i] = ok;
        } else {
            bool changed = remove_open_with(ext_key, r.progid);
            if (clear_user_choice_internal(r.ext, r.progid))
                changed = true;
            results[i] = changed;
            any_changed = any_changed || changed;
        }
    }
    if (notify && any_changed)
        notify_changed();
    return any_changed;
}

void notify_changed()
{
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

} // namespace lm::assocreg
