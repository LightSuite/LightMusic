#include "shell_integration.h"

#include "util.h"

#include <windows.h>

#include <knownfolders.h>
#include <objbase.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

namespace {

std::wstring exe_path()
{
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return len > 0 ? std::wstring(buf, len) : std::wstring();
}

std::wstring exe_name()
{
    const std::wstring path = exe_path();
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring exe_dir()
{
    std::wstring path = exe_path();
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos)
        path.resize(slash);
    return path;
}

std::wstring progid_for(const wchar_t* ext)
{
    return std::wstring(L"LightMusic") + ext;
}

bool reg_write_string(HKEY base, const std::wstring& sub_key, const wchar_t* value_name,
                      const std::wstring& value, DWORD type = REG_SZ)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(base, sub_key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS ok = RegSetValueExW(
        key, value_name, 0, type, reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return ok == ERROR_SUCCESS;
}

std::wstring classes_key(const std::wstring& tail)
{
    return std::wstring(L"Software\\Classes\\") + tail;
}

const wchar_t* const kExts[] = {
    L".mp3", L".flac", L".wav", L".aac", L".m4a", L".wma", L".mp2", L".ogg", L".opus", L".aiff",
};

bool any_extension_associated()
{
    for (const wchar_t* ext : kExts) {
        if (shell_integration::ext_associated_with_us(ext))
            return true;
    }
    return false;
}

std::wstring shortcut_path(bool start_menu)
{
    PWSTR folder = nullptr;
    const KNOWNFOLDERID& id = start_menu ? FOLDERID_Programs : FOLDERID_Desktop;
    if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &folder)) || !folder)
        return std::wstring();
    std::wstring path = folder;
    CoTaskMemFree(folder);
    path += L"\\LightMusic.lnk";
    return path;
}

bool shortcut_points_at_us(const std::wstring& lnk_path)
{
    if (lnk_path.empty())
        return false;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link))) ||
        !link)
        return false;
    IPersistFile* file = nullptr;
    bool ok = SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) &&
              file && SUCCEEDED(file->Load(lnk_path.c_str(), STGM_READ));
    wchar_t target[MAX_PATH * 2] = {};
    if (ok)
        ok = SUCCEEDED(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, 0));
    if (file)
        file->Release();
    link->Release();
    return ok && _wcsicmp(target, exe_path().c_str()) == 0;
}

bool create_shortcut(const std::wstring& lnk_path)
{
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link))) ||
        !link)
        return false;
    const std::wstring exe = exe_path();
    link->SetPath(exe.c_str());
    link->SetWorkingDirectory(exe_dir().c_str());
    // The exe resource artwork is the fixed blue shell icon; every surface
    // that resolves the exe (shortcuts, taskbar pins) shows the same colour.
    link->SetIconLocation(exe.c_str(), 0);
    link->SetDescription(L"LightMusic");
    link->SetShowCmd(SW_SHOWNORMAL);
    if (IPropertyStore* store = nullptr) {
        if (SUCCEEDED(link->QueryInterface(IID_IPropertyStore, reinterpret_cast<void**>(&store))) &&
            store) {
            PROPVARIANT pv{};
            if (SUCCEEDED(InitPropVariantFromString(L"LightSuite.LightMusic", &pv))) {
                store->SetValue(PKEY_AppUserModel_ID, pv);
                store->Commit();
                PropVariantClear(&pv);
            }
            store->Release();
        }
    }
    IPersistFile* file = nullptr;
    bool ok = SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) &&
              file;
    if (ok)
        ok = SUCCEEDED(file->Save(lnk_path.c_str(), TRUE));
    if (file)
        file->Release();
    link->Release();
    return ok;
}

} // namespace

namespace shell_integration {

bool ext_associated_with_us(const wchar_t* ext)
{
    // Preferred mechanism: OpenWithProgids value named after our ProgID.
    wchar_t value[256] = {};
    DWORD size = sizeof(value);
    const std::wstring progid = progid_for(ext);
    if (RegGetValueW(HKEY_CURRENT_USER, classes_key(ext + std::wstring(L"\\OpenWithProgids")).c_str(),
                     progid.c_str(), RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS) {
        return true;
    }
    // Legacy: extension default value points at our ProgID (older builds).
    size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, classes_key(ext).c_str(), L"", RRF_RT_REG_SZ, nullptr,
                     value, &size) == ERROR_SUCCESS) {
        return std::wstring(value) == progid;
    }
    return false;
}

void ensure_openwith_registration()
{
    const std::wstring app_key = classes_key(L"Applications\\" + exe_name());
    if (!any_extension_associated()) {
        RegDeleteTreeW(HKEY_CURRENT_USER, app_key.c_str());
        return;
    }
    const std::wstring exe = exe_path();
    reg_write_string(HKEY_CURRENT_USER, app_key, L"FriendlyAppName", L"LightMusic");
    reg_write_string(HKEY_CURRENT_USER, app_key + L"\\shell\\open\\command", L"",
                     L"\"" + exe + L"\" \"%1\"");
    reg_write_string(HKEY_CURRENT_USER, app_key + L"\\DefaultIcon", L"", L"\"" + exe + L"\",0",
                     REG_EXPAND_SZ);
    for (const wchar_t* ext : kExts) {
        reg_write_string(HKEY_CURRENT_USER, app_key + L"\\SupportedTypes", ext, L"");
        const std::wstring progid = progid_for(ext);
        if (ext_associated_with_us(ext)) {
            reg_write_string(HKEY_CURRENT_USER, classes_key(progid), L"", L"Music file");
            reg_write_string(HKEY_CURRENT_USER, classes_key(progid), L"AppUserModelID",
                             L"LightSuite.LightMusic");
        }
    }
}

void set_ext_association(const wchar_t* ext, bool on)
{
    const std::wstring progid = progid_for(ext);
    const std::wstring exe = exe_path();
    if (on) {
        reg_write_string(HKEY_CURRENT_USER,
                         classes_key(ext + std::wstring(L"\\OpenWithProgids")), progid.c_str(), L"");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid), L"", L"Music file");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid), L"AppUserModelID",
                         L"LightSuite.LightMusic");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid + L"\\shell\\open\\command"), L"",
                         L"\"" + exe + L"\" \"%1\"");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid + L"\\DefaultIcon"), L"",
                         L"\"" + exe + L"\",0", REG_EXPAND_SZ);
    } else {
        HKEY key = nullptr;
        const std::wstring ow_key = classes_key(ext + std::wstring(L"\\OpenWithProgids"));
        if (RegOpenKeyExW(HKEY_CURRENT_USER, ow_key.c_str(), 0, KEY_SET_VALUE, &key) ==
            ERROR_SUCCESS) {
            RegDeleteValueW(key, progid.c_str());
            RegCloseKey(key);
        }
        // Legacy default value: delete only when it still points at us, and
        // never delete the whole extension key (it may hold other apps' data).
        wchar_t value[256] = {};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, classes_key(ext).c_str(), L"", RRF_RT_REG_SZ, nullptr,
                         value, &size) == ERROR_SUCCESS &&
            std::wstring(value) == progid) {
            if (RegOpenKeyExW(HKEY_CURRENT_USER, classes_key(ext).c_str(), 0, KEY_SET_VALUE,
                              &key) == ERROR_SUCCESS) {
                RegDeleteValueW(key, L"");
                RegCloseKey(key);
            }
        }
        RegDeleteTreeW(HKEY_CURRENT_USER, classes_key(progid).c_str());
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
}

bool shortcut_is_current(bool start_menu)
{
    return shortcut_points_at_us(shortcut_path(start_menu));
}

bool apply_shortcut(bool start_menu, bool on)
{
    const std::wstring path = shortcut_path(start_menu);
    if (path.empty())
        return false;
    if (on) {
        if (!shortcut_points_at_us(path)) {
            create_shortcut(path);
        }
    } else if (shortcut_points_at_us(path)) {
        DeleteFileW(path.c_str());
    }
    return shortcut_points_at_us(path);
}

} // namespace shell_integration
