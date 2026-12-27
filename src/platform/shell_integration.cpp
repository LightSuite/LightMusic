#include "shell_integration.h"

#include "assoc_hash.h"
#include "util.h"

#include <windows.h>

#include <knownfolders.h>
#include <objbase.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <thread>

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

bool reg_write_none(HKEY base, const std::wstring& sub_key, const wchar_t* value_name)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(base, sub_key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS ok = RegSetValueExW(key, value_name, 0, REG_NONE, nullptr, 0);
    RegCloseKey(key);
    return ok == ERROR_SUCCESS;
}

std::wstring classes_key(const std::wstring& tail)
{
    return std::wstring(L"Software\\Classes\\") + tail;
}

bool reg_read_string(HKEY root, const std::wstring& sub_key, const wchar_t* value_name,
                     std::wstring& out)
{
    out.clear();
    wchar_t buf[512] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, sub_key.c_str(), value_name, RRF_RT_REG_SZ, nullptr, buf, &size) !=
        ERROR_SUCCESS)
        return false;
    out = buf;
    return !out.empty();
}

const wchar_t* const kExts[] = {
    L".mp3", L".flac", L".wav", L".aac", L".m4a", L".wma", L".mp2", L".ogg", L".opus", L".aiff",
};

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

struct ShortcutInfo {
    std::wstring target;
    std::wstring icon_path;
    int icon_index = 0;
};

bool read_shortcut(const std::wstring& lnk_path, ShortcutInfo& out)
{
    out = ShortcutInfo{};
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
    wchar_t icon[MAX_PATH * 2] = {};
    if (ok)
        ok = SUCCEEDED(link->GetPath(target, static_cast<int>(std::size(target)), nullptr, 0));
    if (ok) {
        if (SUCCEEDED(link->GetIconLocation(icon, static_cast<int>(std::size(icon)),
                                            &out.icon_index))) {
            out.icon_path = icon;
        } else {
            out.icon_index = 0;
        }
        out.target = target;
    }
    if (file)
        file->Release();
    link->Release();
    return ok && !out.target.empty();
}

bool shortcut_targets_us(const std::wstring& lnk_path)
{
    ShortcutInfo info;
    return read_shortcut(lnk_path, info) &&
           _wcsicmp(info.target.c_str(), exe_path().c_str()) == 0;
}

bool shortcut_matches_us(const std::wstring& lnk_path)
{
    ShortcutInfo info;
    if (!read_shortcut(lnk_path, info))
        return false;
    const std::wstring exe = exe_path();
    if (_wcsicmp(info.target.c_str(), exe.c_str()) != 0)
        return false;
    // Require the explicit fixed exe icon so shortcuts left behind by older
    // builds (which pointed at a generated .ico in the data folder) are
    // rewritten instead of keeping a stale or missing icon.
    const bool icon_ok =
        info.icon_path.empty()
            ? info.icon_index == 0
            : (_wcsicmp(info.icon_path.c_str(), exe.c_str()) == 0 && info.icon_index == 0);
    return icon_ok;
}

void notify_shell_item(DWORD event, const std::wstring& path)
{
    if (!path.empty())
        SHChangeNotify(event, SHCNF_PATHW | SHCNF_FLUSH, path.c_str(), nullptr);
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
    if (ok) {
        SetFileAttributesW(lnk_path.c_str(), FILE_ATTRIBUTE_NORMAL);
        ok = SUCCEEDED(file->Save(lnk_path.c_str(), TRUE));
    }
    if (file)
        file->Release();
    link->Release();
    if (ok)
        notify_shell_item(SHCNE_UPDATEITEM, lnk_path);
    return ok;
}

struct IOpenWithLauncher : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Launch(HWND hwnd_parent, LPCWSTR path, int flags) = 0;
};

void open_default_app_picker_sync(const std::wstring& ext)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool launched = false;
    wchar_t clsid_text[128] = {};
    DWORD size = sizeof(clsid_text);
    if (RegGetValueW(HKEY_LOCAL_MACHINE,
                     L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\OpenWith",
                     L"OpenWithLauncher", RRF_RT_REG_SZ, nullptr, clsid_text,
                     &size) == ERROR_SUCCESS) {
        CLSID clsid{};
        if (SUCCEEDED(CLSIDFromString(clsid_text, &clsid))) {
            static const IID kIidOpenWithLauncher = {
                0x6a283fe2, 0xecfa, 0x4599, { 0x91, 0xc4, 0xe8, 0x09, 0x57, 0x13, 0x7b, 0x26 }
            };
            void* obj = nullptr;
            if (SUCCEEDED(CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER,
                                           kIidOpenWithLauncher, &obj)) &&
                obj) {
                CoAllowSetForegroundWindow(static_cast<IUnknown*>(obj), nullptr);
                auto* launcher = static_cast<IOpenWithLauncher*>(obj);
                launched = SUCCEEDED(launcher->Launch(nullptr, ext.c_str(), 0x2004));
                launcher->Release();
            }
        }
    }
    if (!launched) {
        const std::wstring uri = L"ms-settings:defaultapps?registeredAppUser=LightMusic";
        ShellExecuteW(nullptr, L"open", uri.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}

} // namespace

namespace shell_integration {

bool ext_associated_with_us(const wchar_t* ext)
{
    if (!ext || !*ext)
        return false;
    // Read the per-user choice keys directly instead of QueryCurrentDefault:
    // the shell's association cache lags behind bulk writes/deletes (e.g.
    // Select all), which left checkboxes stale for several seconds.
    const std::wstring ours = progid_for(ext);
    const std::wstring app_progid = L"Applications\\" + exe_name();
    auto matches = [&](const std::wstring& value) {
        return _wcsicmp(value.c_str(), ours.c_str()) == 0 ||
               _wcsicmp(value.c_str(), app_progid.c_str()) == 0;
    };
    const std::wstring fe =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + std::wstring(ext);
    std::wstring value;
    // UserChoiceLatest (Windows 11 24H2+): ProgId subkey value, then parent value.
    if (reg_read_string(HKEY_CURRENT_USER, fe + L"\\UserChoiceLatest\\ProgId", L"ProgId",
                        value) ||
        reg_read_string(HKEY_CURRENT_USER, fe + L"\\UserChoiceLatest", L"ProgId", value))
        return matches(value);
    if (reg_read_string(HKEY_CURRENT_USER, fe + L"\\UserChoice", L"ProgId", value))
        return matches(value);
    if (reg_read_string(HKEY_CURRENT_USER, classes_key(ext), L"", value))
        return matches(value);
    return false;
}

void ensure_openwith_registration()
{
    // DEV instances run beside the installed app: never claim its registry
    // registrations, ProgIDs or shortcuts.
    if (lm_dev_mode())
        return;
    const std::wstring exe = exe_path();
    const std::wstring app_key = classes_key(L"Applications\\" + exe_name());
    reg_write_string(HKEY_CURRENT_USER, app_key, L"FriendlyAppName", L"LightMusic");
    reg_write_string(HKEY_CURRENT_USER, app_key + L"\\shell\\open\\command", L"",
                     L"\"" + exe + L"\" \"%1\"");
    reg_write_string(HKEY_CURRENT_USER, app_key + L"\\DefaultIcon", L"",
                     L"\"" + exe + L"\",0", REG_EXPAND_SZ);

    const std::wstring cap_key = L"Software\\LightMusic\\Capabilities";
    reg_write_string(HKEY_CURRENT_USER, cap_key, L"ApplicationName", L"LightMusic");
    reg_write_string(HKEY_CURRENT_USER, cap_key, L"ApplicationDescription",
                     L"LightMusic audio player");
    reg_write_string(HKEY_CURRENT_USER, cap_key, L"ApplicationIcon",
                     L"\"" + exe + L"\",0");

    for (const wchar_t* ext : kExts) {
        const std::wstring progid = progid_for(ext);
        reg_write_none(HKEY_CURRENT_USER, app_key + L"\\SupportedTypes", ext);
        reg_write_none(HKEY_CURRENT_USER, classes_key(std::wstring(ext) + L"\\OpenWithProgids"),
                       progid.c_str());
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid), L"", L"Music file");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid), L"AppUserModelID",
                         L"LightSuite.LightMusic");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid + L"\\shell\\open\\command"), L"",
                         L"\"" + exe + L"\" \"%1\"");
        reg_write_string(HKEY_CURRENT_USER, classes_key(progid + L"\\DefaultIcon"), L"",
                         L"\"" + exe + L"\",0", REG_EXPAND_SZ);
        reg_write_string(HKEY_CURRENT_USER, cap_key + L"\\FileAssociations", ext, progid);
    }
    reg_write_string(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", L"LightMusic",
                     L"Software\\LightMusic\\Capabilities");
}

void seed_file_associations()
{
    if (lm_dev_mode())
        return;
    for (const wchar_t* ext : kExts)
        set_ext_association(ext, true);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
}

bool set_ext_association(const wchar_t* ext, bool on)
{
    if (!ext || !*ext)
        return false;
    if (lm_dev_mode())
        return ext_associated_with_us(ext);
    const std::wstring progid = progid_for(ext);
    if (on) {
        // Candidate registration first so the ProgID exists for the choice.
        ensure_openwith_registration();
        reg_write_string(HKEY_CURRENT_USER, classes_key(ext), L"", progid);
        assoc_hash::set_default(ext, progid);
    } else {
        assoc_hash::clear_default(ext, progid);
        // Remove the legacy per-user extension default only when it is ours.
        wchar_t value[256] = {};
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, classes_key(ext).c_str(), L"", RRF_RT_REG_SZ, nullptr,
                         value, &size) == ERROR_SUCCESS &&
            std::wstring(value) == progid) {
            HKEY key = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, classes_key(ext).c_str(), 0, KEY_SET_VALUE,
                              &key) == ERROR_SUCCESS) {
                RegDeleteValueW(key, L"");
                RegCloseKey(key);
            }
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
    }
    return ext_associated_with_us(ext);
}

void open_default_app_picker_async(HWND notify_hwnd, UINT notify_msg, const wchar_t* ext)
{
    const std::wstring ext_str = ext ? ext : L"";
    std::thread([notify_hwnd, notify_msg, ext_str]() {
        open_default_app_picker_sync(ext_str);
        if (notify_hwnd && notify_msg && IsWindow(notify_hwnd))
            PostMessageW(notify_hwnd, notify_msg, 0, 0);
    }).detach();
}

bool shortcut_is_current(bool start_menu)
{
    return shortcut_matches_us(shortcut_path(start_menu));
}

bool apply_shortcut(bool start_menu, bool on)
{
    if (lm_dev_mode())
        return shortcut_is_current(start_menu);
    const std::wstring path = shortcut_path(start_menu);
    if (path.empty())
        return false;
    if (on) {
        if (!shortcut_matches_us(path))
            create_shortcut(path);
        return shortcut_matches_us(path);
    }
    if (shortcut_targets_us(path)) {
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileW(path.c_str()))
            notify_shell_item(SHCNE_DELETE, path);
    }
    return !shortcut_targets_us(path);
}

} // namespace shell_integration
