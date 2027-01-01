#pragma once

#include <string>

// Runtime per-user Explorer shell-integration service used by the Options
// dialog. Reads/writes HKCU\Software\LightMusic\Shell (Integrate, Icons,
// Cascade=1; the shell DLL reads HKCU first, then HKLM) and registers or
// removes the sparse explorer command package from files next to the exe.
// DEV mode is always a no-op (no registry writes, no PowerShell spawn).
namespace lm::shellcfg {

constexpr wchar_t kPackageName[] = L"LightMusic.ShellExtension";
constexpr wchar_t kShellSettingsSubkey[] = L"Software\\LightMusic\\Shell";

// Pure helpers (unit tested without touching the filesystem/registry).
std::wstring package_prefix();
std::wstring package_version_prefix(const wchar_t* version);
std::wstring package_current_prefix();
std::wstring msix_file_name();
std::wstring shell_dll_name();
bool shell_files_sufficient(bool have_msix, bool have_dll, bool dev_mode);

// True when lmshellext.dll + LightMusic.identity.msix sit next to the exe and
// this is not a DEV instance.
bool shell_available_in(const std::wstring& dir);
bool shell_files_present(const std::wstring& dir);

// HKCU first, HKLM fallback, default true (installer semantics).
void refresh_settings(bool& integrate, bool& icons);
bool shell_setting_enabled(const wchar_t* name);
bool save_settings(bool integrate, bool icons);

bool developer_mode_enabled();
bool shell_package_registered_any();
bool shell_package_registered_current();

// Logs a one-line result to local_app_data_dir()\shell-package.log.
void log_shell_package(const wchar_t* what, unsigned long exit_code);

// Applies the Options shell toggles from the running app (worker-safe):
// persists HKCU settings and registers/deregisters the sparse package from
// the directory next to the exe. Never fatal: failures are reported via note.
// Returns false only when the settings could not be saved.
bool apply_shell_options(bool integrate, bool icons, const std::wstring& exe_path,
                         std::wstring& note);

} // namespace lm::shellcfg
