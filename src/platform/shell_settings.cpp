// Runtime per-user Explorer shell integration (Options dialog). HKCU only:
// no admin, no HKLM writes. Sparse package registration runs PowerShell hidden
// with a 60 s timeout and logs to %LOCALAPPDATA%\LightMusic\shell-package.log.
#include "shell_settings.h"

#include <windows.h>

#include <cwchar>
#include <vector>

#include "app_version.h"
#include "platform/util.h"

namespace lm::shellcfg {
namespace {

bool reg_get_dword(HKEY root, const wchar_t* subkey, const wchar_t* name, DWORD& out)
{
    DWORD size = sizeof(out);
    return RegGetValueW(root, subkey, name, RRF_RT_REG_DWORD, nullptr, &out, &size) ==
           ERROR_SUCCESS;
}

bool reg_set_dword(HKEY root, const wchar_t* subkey, const wchar_t* name, DWORD value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(key, name, 0, REG_DWORD,
                                  reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

std::wstring module_path()
{
    std::vector<wchar_t> buf(1024);
    for (int attempt = 0; attempt < 4; ++attempt) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0)
            return std::wstring();
        if (n < buf.size() - 1)
            return std::wstring(buf.data(), n);
        buf.resize(buf.size() * 2);
    }
    return std::wstring();
}

std::wstring parent_dir(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

std::wstring ps_quote(const std::wstring& value)
{
    std::wstring out = value;
    size_t pos = 0;
    while ((pos = out.find(L'\'', pos)) != std::wstring::npos) {
        out.insert(pos, L"'");
        pos += 2;
    }
    return out;
}

bool shell_package_registered_with_prefix(const std::wstring& prefix)
{
    const wchar_t* path =
        L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\CurrentVersion\\"
        L"AppModel\\Repository\\Packages";
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    bool found = false;
    for (DWORD index = 0;; ++index) {
        wchar_t name[512] = L"";
        DWORD len = static_cast<DWORD>(std::size(name));
        const LSTATUS rc = RegEnumKeyExW(key, index, name, &len, nullptr, nullptr, nullptr,
                                         nullptr);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_SUCCESS && _wcsnicmp(name, prefix.c_str(), prefix.size()) == 0) {
            found = true;
            break;
        }
    }
    RegCloseKey(key);
    return found;
}

DWORD run_powershell(const std::wstring& script)
{
    const std::wstring cmdline =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command \"" + script +
        L"\"";
    std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &si, &pi))
        return ERROR_FILE_NOT_FOUND;
    const DWORD waited = WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 0;
    if (waited == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        code = ERROR_TIMEOUT;
    } else {
        GetExitCodeProcess(pi.hProcess, &code);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

void stop_shell_surrogate()
{
    // Only the COM surrogate hosting our shell DLL, never explorer.exe.
    wchar_t cmd[] = L"taskkill.exe /F /FI \"MODULES eq lmshellext.dll\" /IM dllhost.exe";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                        &si, &pi))
        return;
    WaitForSingleObject(pi.hProcess, 8000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

void append_msg(std::wstring& acc, const std::wstring& msg)
{
    if (!acc.empty())
        acc += L" ";
    acc += msg;
}

} // namespace

std::wstring package_prefix()
{
    return L"LightMusic.ShellExtension_";
}

std::wstring package_version_prefix(const wchar_t* version)
{
    return package_prefix() + (version ? version : L"") + L".0_";
}

std::wstring package_current_prefix()
{
    return package_version_prefix(LIGHTMUSIC_VERSION_WIDE);
}

std::wstring msix_file_name()
{
    return L"LightMusic.identity.msix";
}

std::wstring shell_dll_name()
{
    return L"lmshellext.dll";
}

bool shell_files_sufficient(bool have_msix, bool have_dll, bool dev_mode)
{
    return !dev_mode && have_msix && have_dll;
}

bool shell_files_present(const std::wstring& dir)
{
    if (dir.empty())
        return false;
    return file_exists(join_path(dir, msix_file_name())) &&
           file_exists(join_path(dir, shell_dll_name()));
}

bool shell_available_in(const std::wstring& dir)
{
    const bool have_msix =
        !dir.empty() && file_exists(join_path(dir, msix_file_name()));
    const bool have_dll = !dir.empty() && file_exists(join_path(dir, shell_dll_name()));
    return shell_files_sufficient(have_msix, have_dll, lm_dev_mode());
}

bool shell_setting_enabled(const wchar_t* name)
{
    DWORD value = 1;
    if (reg_get_dword(HKEY_CURRENT_USER, kShellSettingsSubkey, name, value))
        return value != 0;
    if (reg_get_dword(HKEY_LOCAL_MACHINE, kShellSettingsSubkey, name, value))
        return value != 0;
    return true;
}

void refresh_settings(bool& integrate, bool& icons)
{
    integrate = shell_setting_enabled(L"Integrate");
    icons = shell_setting_enabled(L"Icons");
}

bool save_settings(bool integrate, bool icons)
{
    if (lm_dev_mode())
        return true;
    return reg_set_dword(HKEY_CURRENT_USER, kShellSettingsSubkey, L"Integrate",
                         integrate ? 1 : 0) &&
           reg_set_dword(HKEY_CURRENT_USER, kShellSettingsSubkey, L"Cascade", 1) &&
           reg_set_dword(HKEY_CURRENT_USER, kShellSettingsSubkey, L"Icons", icons ? 1 : 0);
}

bool developer_mode_enabled()
{
    DWORD value = 0;
    return reg_get_dword(HKEY_LOCAL_MACHINE,
                         L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\AppModelUnlock",
                         L"AllowDevelopmentWithoutDevLicense", value) &&
           value == 1;
}

bool shell_package_registered_any()
{
    return shell_package_registered_with_prefix(package_prefix());
}

bool shell_package_registered_current()
{
    return shell_package_registered_with_prefix(package_current_prefix());
}

void log_shell_package(const wchar_t* what, unsigned long exit_code)
{
    const std::wstring dir = local_app_data_dir();
    if (dir.empty())
        return;
    const std::wstring path = join_path(dir, L"shell-package.log");
    HANDLE f = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return;
    wchar_t line[256] = L"";
    swprintf(line, std::size(line), L"%ls exit=%lu\r\n", what, exit_code);
    DWORD wrote = 0;
    WriteFile(f, line, static_cast<DWORD>(wcslen(line) * sizeof(wchar_t)), &wrote, nullptr);
    CloseHandle(f);
}

bool apply_shell_options(bool integrate, bool icons, const std::wstring& exe_path,
                         std::wstring& note)
{
    note.clear();
    if (lm_dev_mode())
        return true;
    if (!save_settings(integrate, icons)) {
        append_msg(note, L"Could not save the Explorer menu settings.");
        return false;
    }
    const std::wstring exe = exe_path.empty() ? module_path() : exe_path;
    const std::wstring dir = parent_dir(exe);
    if (!shell_available_in(dir)) {
        if (integrate)
            append_msg(note, L"Installed build required for Explorer menu.");
        else if (shell_package_registered_any()) {
            const std::wstring script =
                L"$p = Get-AppxPackage -Name '" + std::wstring(kPackageName) +
                L"' -ErrorAction SilentlyContinue; "
                L"if ($p) { Remove-AppxPackage -Package $p.PackageFullName "
                L"-ErrorAction SilentlyContinue }";
            const DWORD code = run_powershell(script);
            log_shell_package(L"deregister-sparse", code);
            if (code != 0)
                append_msg(note, L"The Explorer menu package could not be removed.");
        }
        return true;
    }
    if (integrate) {
        if (!shell_package_registered_current()) {
            stop_shell_surrogate();
            const std::wstring msix = join_path(dir, msix_file_name());
            const std::wstring cer = join_path(dir, L"lm-sign.cer");
            const std::wstring qdir = ps_quote(dir);
            const std::wstring qmsix = ps_quote(msix);
            const std::wstring qcer = ps_quote(cer);
            const std::wstring script =
                L"if (Test-Path '" + qcer +
                L"') { Import-Certificate -FilePath '" + qcer +
                L"' -CertStoreLocation 'Cert:\\CurrentUser\\TrustedPeople' "
                L"-ErrorAction SilentlyContinue | Out-Null }; "
                L"try { Add-AppxPackage -Path '" + qmsix + L"' -ExternalLocation '" + qdir +
                L"' -ErrorAction Stop } catch { "
                L"if ($_.Exception.Message -match '80073CFB') { "
                L"Get-AppxPackage -Name '" + std::wstring(kPackageName) +
                L"' | Remove-AppxPackage -ErrorAction SilentlyContinue; "
                L"Add-AppxPackage -Path '" + qmsix + L"' -ExternalLocation '" + qdir +
                L"' -ErrorAction Stop } else { exit 1 } }";
            const DWORD code = run_powershell(script);
            log_shell_package(L"register-sparse-signed", code);
            if (code != 0) {
                if (code == ERROR_TIMEOUT)
                    append_msg(note, L"Explorer menu registration timed out; enable Developer "
                                     L"Mode and try again.");
                else if (!developer_mode_enabled())
                    append_msg(note, L"Explorer menu registration failed (exit " +
                                         std::to_wstring(code) +
                                         L"); enable Developer Mode for the unsigned dev package "
                                         L"and try again.");
                else
                    append_msg(note, L"Explorer menu registration failed (exit " +
                                         std::to_wstring(code) +
                                         L"); the rest of the options were applied.");
            }
        }
    } else if (shell_package_registered_any()) {
        stop_shell_surrogate();
        const std::wstring script =
            L"$p = Get-AppxPackage -Name '" + std::wstring(kPackageName) +
            L"' -ErrorAction SilentlyContinue; "
            L"if ($p) { Remove-AppxPackage -Package $p.PackageFullName "
            L"-ErrorAction SilentlyContinue }";
        const DWORD code = run_powershell(script);
        log_shell_package(L"deregister-sparse", code);
        if (code != 0)
            append_msg(note, L"The Explorer menu package could not be removed.");
    }
    return true;
}

} // namespace lm::shellcfg
