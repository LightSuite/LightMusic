// LightMusic Setup - self-contained installer and uninstaller.
//
// Modes:
//   (no args)                     Installer UI (asInvoker; elevates on Install)
//   --uninstall                   Uninstaller UI
//   --unattended [--dir <path>] [--no-system] [--no-shortcuts] [--no-launch] [--no-assoc]
//                [--no-shell] [--relaunch]
//                                 Silent install for QA/automation. Never
//                                 launches the app (--no-launch is accepted for
//                                 symmetry and has no additional effect) unless
//                                 --relaunch is passed (used by the in-app
//                                 updater to restart LightMusic after install).
//   --uninstall-continue <dir> <0|1>
//                                 Internal: cleanup step run from a temp copy
//   --elevated                    Internal: marks the elevated relaunch
//   --auto-install / --auto-uninstall
//                                 Internal: elevated relaunch continues the
//                                 requested action immediately (no second click)
//
// Interactive behavior: the app is NOT launched when installation finishes.
// It is launched unelevated only when the user clicks Finish on the Done
// screen, and only if the install succeeded and "Launch LightMusic after
// installing" was checked (--no-launch disables it). Closing the Done window
// with X skips the launch.
//
// Payloads embedded as RCDATA: 501 = LightMusic.exe, 502 = lmshellext.dll,
// 503 = AppxManifest.xml, 504-507 = shell package logos, 508 = identity msix,
// 509 = signing certificate.

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <initguid.h>
#include <knownfolders.h>
#include <tlhelp32.h>

#include "app_icon.h"
#include "app_version.h"
#include "assoc_registry.h"
#include "assoc_support.h"
#include "gfx.h"
#include "startup_support.h"
#include "text.h"
#include "theme.h"
#include "ui_style.h"

namespace {

constexpr UINT kPayloadResource = 501;
constexpr UINT kPayloadShellDll = 502;
constexpr UINT kPayloadManifest = 503;
constexpr UINT kPayloadLogoStore = 504;
constexpr UINT kPayloadLogo150 = 505;
constexpr UINT kPayloadLogo44 = 506;
constexpr UINT kPayloadLogoWide = 507;
constexpr UINT kPayloadIdentityMsix = 508;
constexpr UINT kPayloadIdentityCer = 509;
constexpr wchar_t kAppName[] = L"LightMusic";
constexpr wchar_t kPublisher[] = L"Daniel Khadour";
constexpr wchar_t kRepoUrl[] = L"https://github.com/LightSuite/LightMusic";
constexpr wchar_t kUninstallKey[] =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\LightMusic";
constexpr wchar_t kApprovedKey[] =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved";
// Fixed CLSID of lmshellext.dll (must match the sparse package manifest).
constexpr wchar_t kClsidString[] = L"{6F3C2A7E-8B41-4D5A-9C72-1E5B8D4F2A63}";
constexpr wchar_t kPackageName[] = L"LightMusic.ShellExtension";
constexpr wchar_t kShellSettingsKey[] = L"SOFTWARE\\LightMusic\\Shell";

std::wstring parent_dir(const std::wstring& path);
bool write_payload_resource(UINT resource_id, const std::wstring& target, std::wstring& error);
void stop_dllhost_for_module(const std::wstring& module_path);
void register_shell(const std::wstring& dir);
void unregister_shell();
void cleanup_associations();

struct Options {
    bool uninstall_mode = false;
    bool elevated = false;
    bool unattended = false;
    bool no_system = false;
    bool no_shortcuts = false;
    bool no_desktop = false;
    bool no_startmenu = false;
    bool no_launch = false;
    bool no_assoc = false;
    bool no_shell = false;
    bool startup = false;
    bool no_startup = false;
    std::wstring dir_override;
    std::wstring uninstall_dir;
    bool uninstall_remove_data = false;
    bool uninstall_continue = false;
    bool auto_install = false;
    bool auto_uninstall = false;
    bool relaunch = false;
};

Options g_opt;

struct SetupState {
    enum class Mode { Install, Uninstall };
    enum class Stage { Idle, Busy, Done };
    Mode mode = Mode::Install;
    Stage stage = Stage::Idle;
    bool opt_desktop = true;
    bool opt_start_menu = true;
    bool opt_launch = true;
    bool opt_assoc = true;
    bool opt_shell = true;
    bool opt_startup = false;
    bool opt_remove_data = false;
    bool installed_before = false;
    bool install_ok = false;
    bool launched = false;
    std::wstring install_dir;
    std::wstring status;
    bool status_error = false;
    HWND hwnd = nullptr;
    Theme theme;
    UiFonts fonts;
    int dpi = 96;
    HICON icon = nullptr;
    RECT rc_opt1{}, rc_opt2{}, rc_opt3{}, rc_opt4{}, rc_opt5{}, rc_opt6{}, rc_primary{},
        rc_secondary{};
    bool hover_primary = false, hover_secondary = false;
    int s(int v) const { return MulDiv(v, dpi, 96); }
};

// Splits text into lines that fit max_width (word wrap, breaks long words).
void wrap_lines(Canvas& c, const UiFont& font, const std::wstring& text, int max_width,
                std::vector<std::wstring>& lines)
{
    lines.clear();
    if (max_width < 8)
        max_width = 8;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find(L'\n', start);
        std::wstring paragraph =
            text.substr(start, end == std::wstring::npos ? std::wstring::npos : end - start);
        if (paragraph.empty()) {
            lines.push_back(L"");
        } else {
            size_t pos = 0;
            while (pos < paragraph.size()) {
                size_t lo = pos + 1, hi = paragraph.size();
                size_t best = pos + 1;
                while (lo <= hi) {
                    size_t mid = lo + (hi - lo) / 2;
                    SIZE sz = c.text_size(font, paragraph.substr(pos, mid - pos));
                    if (sz.cx <= max_width) {
                        best = mid;
                        lo = mid + 1;
                    } else {
                        if (mid == 0)
                            break;
                        hi = mid - 1;
                    }
                }
                if (best < paragraph.size() && best > pos) {
                    size_t brk = paragraph.rfind(L' ', best);
                    if (brk != std::wstring::npos && brk > pos)
                        best = brk;
                    else if (best == pos)
                        best = pos + 1;
                }
                std::wstring line = paragraph.substr(pos, best - pos);
                while (!line.empty() && line.back() == L' ')
                    line.pop_back();
                lines.push_back(line);
                pos = best;
                while (pos < paragraph.size() && paragraph[pos] == L' ')
                    ++pos;
            }
        }
        if (end == std::wstring::npos)
            break;
        start = end + 1;
        if (start == text.size())
            lines.push_back(L"");
    }
}

int draw_wrapped(Canvas& c, const UiFont& font, const std::wstring& text, RECT rect,
                 COLORREF color, int line_height, int max_lines)
{
    std::vector<std::wstring> lines;
    wrap_lines(c, font, text, rect.right - rect.left, lines);
    int y = rect.top;
    int count = 0;
    for (const std::wstring& line : lines) {
        if (count >= max_lines || y + line_height > rect.bottom + line_height / 2)
            break;
        RECT lr{ rect.left, y, rect.right, y + line_height };
        c.text(font, line, lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, color);
        y += line_height;
        ++count;
    }
    return y - rect.top;
}

std::wstring known_folder(REFKNOWNFOLDERID id)
{
    PWSTR raw = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) {
        out = raw;
        CoTaskMemFree(raw);
    }
    return out;
}

std::wstring env_value(const wchar_t* name)
{
    DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n <= 1)
        return std::wstring();
    std::wstring value(n, L'\0');
    const DWORD m = GetEnvironmentVariableW(name, &value[0], n);
    if (m == 0 || m >= n)
        return std::wstring();
    value.resize(m);
    return value;
}

std::wstring join_ws(const std::wstring& a, const std::wstring& b)
{
    if (a.empty())
        return b;
    if (a.back() == L'\\')
        return a + b;
    return a + L"\\" + b;
}

std::wstring lower_ws(const std::wstring& s)
{
    std::wstring out = s;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return out;
}

bool file_exists(const std::wstring& path)
{
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

std::wstring module_path()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring default_install_dir()
{
    std::wstring pf = known_folder(FOLDERID_ProgramFiles);
    if (pf.empty()) {
        wchar_t buf[MAX_PATH] = L"";
        if (GetEnvironmentVariableW(L"ProgramFiles", buf, MAX_PATH))
            pf = buf;
    }
    return join_ws(pf.empty() ? L"C:\\Program Files" : pf, L"LightMusic");
}

std::wstring desktop_lnk()
{
    std::wstring dir = known_folder(FOLDERID_Desktop);
    return join_ws(dir, L"LightMusic.lnk");
}

std::wstring startmenu_lnk()
{
    std::wstring dir = known_folder(FOLDERID_Programs);
    return join_ws(dir, L"LightMusic.lnk");
}

bool is_elevated()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    TOKEN_ELEVATION elev{};
    DWORD size = 0;
    const bool ok = GetTokenInformation(token, TokenElevation, &elev, sizeof(elev), &size) &&
                    elev.TokenIsElevated;
    CloseHandle(token);
    return ok;
}

void notify_shell_item(DWORD event, const std::wstring& path)
{
    if (!path.empty())
        SHChangeNotify(event, SHCNF_PATHW, path.c_str(), nullptr);
}

bool create_link(const std::wstring& lnk, const std::wstring& target, const std::wstring& workdir,
                 const std::wstring& desc, const std::wstring& icon)
{
    if (lnk.empty() || target.empty())
        return false;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                reinterpret_cast<void**>(&link))) ||
        !link)
        return false;
    link->SetPath(target.c_str());
    if (!workdir.empty())
        link->SetWorkingDirectory(workdir.c_str());
    if (!desc.empty())
        link->SetDescription(desc.c_str());
    if (!icon.empty())
        link->SetIconLocation(icon.c_str(), 0);
    link->SetShowCmd(SW_SHOWNORMAL);
    IPersistFile* file = nullptr;
    bool ok = false;
    if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file))) && file) {
        SetFileAttributesW(lnk.c_str(), FILE_ATTRIBUTE_NORMAL);
        ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
        file->Release();
    }
    link->Release();
    if (ok)
        notify_shell_item(SHCNE_UPDATEITEM, lnk);
    return ok;
}

bool delete_file_if_exists(const std::wstring& path)
{
    if (DeleteFileW(path.c_str()))
        return true;
    const DWORD e = GetLastError();
    return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

bool write_payload_resource(UINT resource_id, const std::wstring& target, std::wstring& error)
{
    HINSTANCE inst = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(inst, MAKEINTRESOURCEW(resource_id), RT_RCDATA);
    if (!res) {
        error = L"The installer payload is missing.";
        return false;
    }
    DWORD size = SizeofResource(inst, res);
    const void* data = LockResource(LoadResource(inst, res));
    if (!data || size == 0) {
        error = L"Could not read the installer payload.";
        return false;
    }
    HANDLE f = CreateFileW(target.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        error = L"Could not write " + target +
                L". If LightMusic is running, close it and try again.";
        return false;
    }
    const BYTE* p = static_cast<const BYTE*>(data);
    DWORD left = size;
    bool ok = true;
    while (left > 0) {
        DWORD wrote = 0;
        const DWORD chunk = std::min<DWORD>(left, 1u << 20);
        if (!WriteFile(f, p, chunk, &wrote, nullptr) || wrote != chunk) {
            ok = false;
            break;
        }
        p += chunk;
        left -= chunk;
    }
    CloseHandle(f);
    if (!ok) {
        DeleteFileW(target.c_str());
        error = L"Could not write " + target + L".";
        return false;
    }
    return true;
}

bool write_payload(const std::wstring& target, std::wstring& error)
{
    return write_payload_resource(kPayloadResource, target, error);
}

bool reg_set_string(HKEY root, const wchar_t* subkey, const wchar_t* name,
                    const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return false;
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG r = RegSetValueExW(key, name, 0, REG_SZ,
                                  reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool reg_set_dword(HKEY root, const wchar_t* subkey, const wchar_t* name, DWORD value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return false;
    const LONG r = RegSetValueExW(key, name, 0, REG_DWORD,
                                  reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

void reg_delete_tree(HKEY root, const wchar_t* subkey)
{
    RegDeleteTreeW(root, subkey);
}

bool reg_get_string(HKEY root, const wchar_t* subkey, const wchar_t* name, std::wstring& out)
{
    wchar_t buf[2048] = L"";
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, subkey, name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return false;
    out = buf;
    return true;
}

void reg_delete_value(HKEY root, const wchar_t* subkey, const wchar_t* name)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, name);
        RegCloseKey(key);
    }
}

bool run_startup_present()
{
    std::wstring value;
    return reg_get_string(HKEY_CURRENT_USER, lm::startup::kRunKey, lm::startup::kRunValue, value) &&
           lm::startup::is_lightmusic_command(value);
}

void apply_run_startup(const std::wstring& exe, bool on)
{
    if (on)
        reg_set_string(HKEY_CURRENT_USER, lm::startup::kRunKey, lm::startup::kRunValue,
                       lm::startup::run_command(exe));
    else
        reg_delete_value(HKEY_CURRENT_USER, lm::startup::kRunKey, lm::startup::kRunValue);
}

std::wstring backup_ini_path()
{
    std::wstring roaming = known_folder(FOLDERID_RoamingAppData);
    if (roaming.empty())
        roaming = env_value(L"APPDATA");
    if (roaming.empty())
        return std::wstring();
    return join_ws(join_ws(roaming, kAppName), L"assoc-backup.ini");
}

bool read_backup_entry(const std::wstring& ini, const wchar_t* key, std::wstring& out)
{
    wchar_t buf[512] = L"";
    const DWORD n = GetPrivateProfileStringW(L"Assoc", key, L"\x1", buf,
                                             static_cast<DWORD>(std::size(buf)), ini.c_str());
    if (n == 1 && buf[0] == L'\x1')
        return false;
    out = buf;
    return true;
}

bool is_our_progid_for(const wchar_t* ext, const std::wstring& value)
{
    return lm::assocreg::is_own_progid_for_ext(value, ext);
}

// Uninstall cleanup: restore/delete the HKCU Classes default when our claim
// or empty shadow is current, release our OpenWith claims and stale
// UserChoice keys pointing at us, then remove our per-user ProgIDs,
// Applications entry, capabilities mirror and shell settings. One
// non-blocking association refresh when anything changed.
void cleanup_associations()
{
    const std::wstring ini = backup_ini_path();
    bool changed = false;
    std::vector<lm::assocreg::ClaimRequest> claims;
    for (const wchar_t* ext : lm::assoc::kExts) {
        const std::wstring progid = std::wstring(L"LightMusic") + ext;
        claims.push_back(lm::assocreg::ClaimRequest{ ext, progid, false });
        const std::wstring ext_key = std::wstring(L"Software\\Classes\\") + ext;
        std::wstring current;
        const bool had = reg_get_string(HKEY_CURRENT_USER, ext_key.c_str(), L"", current);
        if (had && (current.empty() || is_our_progid_for(ext, current))) {
            std::wstring previous;
            const bool has_previous =
                !ini.empty() &&
                read_backup_entry(ini, std::wstring(ext).substr(1).c_str(), previous);
            if (has_previous && !previous.empty() && !is_our_progid_for(ext, previous)) {
                if (current != previous) {
                    if (reg_set_string(HKEY_CURRENT_USER, ext_key.c_str(), L"", previous))
                        changed = true;
                }
            } else {
                std::wstring hklm;
                const bool hklm_ours =
                    reg_get_string(HKEY_LOCAL_MACHINE, ext_key.c_str(), L"", hklm) &&
                    is_our_progid_for(ext, hklm);
                if (hklm_ours) {
                    if (current != L"") {
                        if (reg_set_string(HKEY_CURRENT_USER, ext_key.c_str(), L"", L""))
                            changed = true;
                    }
                } else if (had) {
                    reg_delete_value(HKEY_CURRENT_USER, ext_key.c_str(), L"");
                    changed = true;
                }
            }
        }
        const std::wstring progid_key = std::wstring(L"Software\\Classes\\") + progid;
        if (RegDeleteTreeW(HKEY_CURRENT_USER, progid_key.c_str()) == ERROR_SUCCESS)
            changed = true;
    }
    if (!claims.empty()) {
        std::vector<bool> results;
        if (lm::assocreg::apply_claims(claims, results, /*notify=*/false))
            changed = true;
    }
    if (RegDeleteTreeW(HKEY_CURRENT_USER,
                       L"Software\\Classes\\Applications\\LightMusic.exe") == ERROR_SUCCESS)
        changed = true;
    if (RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\LightMusic") == ERROR_SUCCESS)
        changed = true;
    HKEY registered = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", 0, KEY_SET_VALUE,
                      &registered) == ERROR_SUCCESS) {
        if (RegDeleteValueW(registered, L"LightMusic") == ERROR_SUCCESS)
            changed = true;
        RegCloseKey(registered);
    }
    if (!ini.empty())
        delete_file_if_exists(ini);
    if (changed)
        lm::assocreg::notify_changed();
}

bool dir_exists(const std::wstring& p)
{
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

// Recursive delete without following reparse points; best effort with retries.
bool remove_dir_recursive(const std::wstring& dir, int depth = 0)
{
    if (depth > 32)
        return false;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW(join_ws(dir, L"*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
                continue;
            const std::wstring child = join_ws(dir, fd.cFileName);
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                    RemoveDirectoryW(child.c_str());
                else
                    remove_dir_recursive(child, depth + 1);
            } else {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0)
                    SetFileAttributesW(child.c_str(), fd.dwFileAttributes & ~FILE_ATTRIBUTE_READONLY);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (RemoveDirectoryW(dir.c_str()))
            return true;
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND)
            return true;
        Sleep(120);
    }
    return !dir_exists(dir);
}

// Closes a running LightMusic instance gracefully (WM_ENDSESSION calls
// App::request_quit, which saves settings/session and exits even when the
// window is hidden in the tray).
void close_running_app()
{
    HWND w = FindWindowW(L"LightMusic.MainWindow", nullptr);
    if (!w)
        return;
    PostMessageW(w, WM_ENDSESSION, TRUE, 0);
    for (int i = 0; i < 30 && IsWindow(w); ++i)
        Sleep(100);
}

bool install_product(const std::wstring& dir, bool create_desktop, bool create_startmenu,
                     bool seed_associations, bool integrate_shell, bool opt_startup,
                     bool elevated_allowed_system, std::wstring& status, bool& error)
{
    error = false;
    auto fail = [&](const std::wstring& msg) {
        status = msg;
        error = true;
        return false;
    };
    const int mk = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (mk != ERROR_SUCCESS && mk != ERROR_ALREADY_EXISTS && mk != ERROR_FILE_EXISTS)
        return fail(L"Could not create " + dir);
    const std::wstring exe = join_ws(dir, L"LightMusic.exe");
    const std::wstring shell_dll = join_ws(dir, L"lmshellext.dll");
    const std::wstring uninst = join_ws(dir, L"Uninstall.exe");
    close_running_app();
    if (integrate_shell)
        stop_dllhost_for_module(shell_dll);
    std::wstring werr;
    if (!write_payload(exe, werr))
        return fail(werr);
    if (integrate_shell) {
        if (!write_payload_resource(kPayloadShellDll, shell_dll, werr))
            return fail(werr);
        write_payload_resource(kPayloadManifest, join_ws(dir, L"AppxManifest.xml"), werr);
        const std::wstring assets = join_ws(dir, L"Assets");
        SHCreateDirectoryExW(nullptr, assets.c_str(), nullptr);
        write_payload_resource(kPayloadLogoStore, join_ws(assets, L"StoreLogo.png"), werr);
        write_payload_resource(kPayloadLogo150, join_ws(assets, L"Square150x150Logo.png"), werr);
        write_payload_resource(kPayloadLogo44, join_ws(assets, L"Square44x44Logo.png"), werr);
        write_payload_resource(kPayloadLogoWide, join_ws(assets, L"Wide310x150Logo.png"), werr);
        // Unplated taskbar/app-list target sizes: without them the taskbar
        // draws the VisualElements background plate behind the rounded tile.
        static const struct { UINT id; const wchar_t* name; } kUnplated[] = {
    {510, L"Square44x44Logo.targetsize-16_altform-unplated.png"},
    {511, L"Square44x44Logo.targetsize-16_altform-lightunplated.png"},
    {512, L"Square44x44Logo.targetsize-20_altform-unplated.png"},
    {513, L"Square44x44Logo.targetsize-20_altform-lightunplated.png"},
    {514, L"Square44x44Logo.targetsize-24_altform-unplated.png"},
    {515, L"Square44x44Logo.targetsize-24_altform-lightunplated.png"},
    {516, L"Square44x44Logo.targetsize-30_altform-unplated.png"},
    {517, L"Square44x44Logo.targetsize-30_altform-lightunplated.png"},
    {518, L"Square44x44Logo.targetsize-32_altform-unplated.png"},
    {519, L"Square44x44Logo.targetsize-32_altform-lightunplated.png"},
    {520, L"Square44x44Logo.targetsize-36_altform-unplated.png"},
    {521, L"Square44x44Logo.targetsize-36_altform-lightunplated.png"},
    {522, L"Square44x44Logo.targetsize-40_altform-unplated.png"},
    {523, L"Square44x44Logo.targetsize-40_altform-lightunplated.png"},
    {524, L"Square44x44Logo.targetsize-48_altform-unplated.png"},
    {525, L"Square44x44Logo.targetsize-48_altform-lightunplated.png"},
    {526, L"Square44x44Logo.targetsize-60_altform-unplated.png"},
    {527, L"Square44x44Logo.targetsize-60_altform-lightunplated.png"},
    {528, L"Square44x44Logo.targetsize-64_altform-unplated.png"},
    {529, L"Square44x44Logo.targetsize-64_altform-lightunplated.png"},
    {530, L"Square44x44Logo.targetsize-72_altform-unplated.png"},
    {531, L"Square44x44Logo.targetsize-72_altform-lightunplated.png"},
    {532, L"Square44x44Logo.targetsize-80_altform-unplated.png"},
    {533, L"Square44x44Logo.targetsize-80_altform-lightunplated.png"},
    {534, L"Square44x44Logo.targetsize-96_altform-unplated.png"},
    {535, L"Square44x44Logo.targetsize-96_altform-lightunplated.png"},
    {536, L"Square44x44Logo.targetsize-256_altform-unplated.png"},
    {537, L"Square44x44Logo.targetsize-256_altform-lightunplated.png"},
        };
        for (const auto& a : kUnplated)
            write_payload_resource(a.id, join_ws(assets, a.name), werr);
        write_payload_resource(kPayloadIdentityMsix, join_ws(dir, L"LightMusic.identity.msix"),
                               werr);
        write_payload_resource(kPayloadIdentityCer, join_ws(dir, L"lm-sign.cer"), werr);
    }
    notify_shell_item(SHCNE_UPDATEITEM, exe);
    const std::wstring self = module_path();
    if (lower_ws(self) != lower_ws(uninst)) {
        if (!CopyFileW(self.c_str(), uninst.c_str(), FALSE))
            return fail(L"Could not install the uninstaller to " + uninst);
    }
    if (!g_opt.no_system)
        apply_run_startup(exe, opt_startup);
    if (seed_associations) {
        // First-launch marker: the app seeds default file associations
        // for the interactive user (HKCU) on its next start, then deletes it.
        const std::wstring flag = join_ws(dir, L"seed-associations.flag");
        HANDLE f = CreateFileW(flag.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
            CloseHandle(f);
    }
    bool shortcuts_changed = false;
    if (create_desktop) {
        if (!create_link(desktop_lnk(), exe, dir, L"LightMusic", exe))
            return fail(L"Could not create the Desktop shortcut.");
        shortcuts_changed = true;
    }
    if (create_startmenu) {
        if (!create_link(startmenu_lnk(), exe, dir, L"LightMusic", exe))
            return fail(L"Could not create the Start Menu shortcut.");
        shortcuts_changed = true;
    }
    if (shortcuts_changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (elevated_allowed_system) {
        wchar_t date[16] = L"";
        SYSTEMTIME st{};
        GetLocalTime(&st);
        swprintf(date, 16, L"%04d%02d%02d", st.wYear, st.wMonth, st.wDay);
        unsigned long long size_bytes = 0;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fad))
            size_bytes += (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        if (GetFileAttributesExW(uninst.c_str(), GetFileExInfoStandard, &fad))
            size_bytes += (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayName", kAppName);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayVersion",
                       LIGHTMUSIC_VERSION_WIDE);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"Publisher", kPublisher);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"DisplayIcon", exe + L",0");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallLocation", dir);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"UninstallString",
                       L"\"" + uninst + L"\" --uninstall");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"QuietUninstallString",
                       L"\"" + uninst + L"\" --uninstall --unattended");
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"InstallDate", date);
        reg_set_string(HKEY_LOCAL_MACHINE, kUninstallKey, L"URLInfoAbout", kRepoUrl);
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"EstimatedSize",
                      static_cast<DWORD>((size_bytes + 1023) / 1024));
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoModify", 1);
        reg_set_dword(HKEY_LOCAL_MACHINE, kUninstallKey, L"NoRepair", 1);
        if (integrate_shell)
            register_shell(dir);
        else
            unregister_shell();
    }
    status = L"LightMusic " LIGHTMUSIC_VERSION_WIDE L" installed to " + dir;
    return true;
}

// --------------------------------------------------------- sparse package ---

std::wstring shell_log_path()
{
    const std::wstring pd = known_folder(FOLDERID_ProgramData);
    return join_ws(join_ws(pd, kAppName), L"shell-package.log");
}

void log_shell_package(const wchar_t* what, DWORD exit_code)
{
    const std::wstring path = shell_log_path();
    if (path.empty())
        return;
    SHCreateDirectoryExW(nullptr, parent_dir(path).c_str(), nullptr);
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

std::wstring ps_quote(std::wstring value)
{
    size_t pos = 0;
    while ((pos = value.find(L'\'', pos)) != std::wstring::npos) {
        value.insert(pos, L"'");
        pos += 2;
    }
    return value;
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

// Best effort: stop dllhost.exe processes that loaded our shell extension
// before overwriting the DLL on update (Explorer re-loads it on demand).
void stop_dllhost_for_module(const std::wstring& module_path)
{
    if (module_path.empty())
        return;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE)
        return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"dllhost.exe") != 0)
                continue;
            HANDLE proc = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_TERMINATE,
                                      FALSE, pe.th32ProcessID);
            if (!proc)
                continue;
            HANDLE mods = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32,
                                                   pe.th32ProcessID);
            if (mods != INVALID_HANDLE_VALUE) {
                MODULEENTRY32W me{};
                me.dwSize = sizeof(me);
                if (Module32FirstW(mods, &me)) {
                    do {
                        if (_wcsicmp(me.szExePath, module_path.c_str()) == 0) {
                            TerminateProcess(proc, 0);
                            break;
                        }
                    } while (Module32NextW(mods, &me));
                }
                CloseHandle(mods);
            }
            CloseHandle(proc);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
}

void register_shell(const std::wstring& dir)
{
    const std::wstring dll = join_ws(dir, L"lmshellext.dll");
    const std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    reg_set_string(HKEY_LOCAL_MACHINE, clsid_key.c_str(), nullptr, L"LightMusic");
    reg_set_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(), nullptr, dll);
    reg_set_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(), L"ThreadingModel",
                   L"Apartment");
    reg_set_string(HKEY_LOCAL_MACHINE, kApprovedKey, kClsidString, L"LightMusic");
    reg_set_dword(HKEY_LOCAL_MACHINE, kShellSettingsKey, L"Integrate", 1);
    reg_set_dword(HKEY_LOCAL_MACHINE, kShellSettingsKey, L"Cascade", 1);
    reg_set_dword(HKEY_LOCAL_MACHINE, kShellSettingsKey, L"Icons", 1);

    const std::wstring msix = join_ws(dir, L"LightMusic.identity.msix");
    const std::wstring cer = join_ws(dir, L"lm-sign.cer");
    if (file_exists(msix) && file_exists(cer)) {
        const std::wstring qdir = ps_quote(dir);
        const std::wstring qmsix = ps_quote(msix);
        const std::wstring qcer = ps_quote(cer);
        const std::wstring script =
            L"Import-Certificate -FilePath '" + qcer +
            L"' -CertStoreLocation 'Cert:\\CurrentUser\\TrustedPeople' -ErrorAction SilentlyContinue | Out-Null; "
            L"Import-Certificate -FilePath '" + qcer +
            L"' -CertStoreLocation 'Cert:\\LocalMachine\\TrustedPeople' -ErrorAction SilentlyContinue | Out-Null; "
            L"try { Add-AppxPackage -Path '" + qmsix + L"' -ExternalLocation '" + qdir +
            L"' -ErrorAction Stop } catch { "
            L"if ($_.Exception.Message -match '80073CFB') { "
            L"Get-AppxPackage -Name '" + std::wstring(kPackageName) +
            L"' | Remove-AppxPackage -ErrorAction SilentlyContinue; "
            L"Add-AppxPackage -Path '" + qmsix + L"' -ExternalLocation '" + qdir +
            L"' -ErrorAction Stop } else { exit 1 } }";
        log_shell_package(L"register-sparse-signed", run_powershell(script));
    } else {
        log_shell_package(L"register-sparse-missing-payload", 0);
    }
}

void unregister_shell()
{
    const std::wstring script =
        L"$p = Get-AppxPackage -Name '" + std::wstring(kPackageName) +
        L"' -ErrorAction SilentlyContinue; "
        L"if ($p) { Remove-AppxPackage -Package $p.PackageFullName -ErrorAction SilentlyContinue }";
    log_shell_package(L"deregister-sparse", run_powershell(script));
    RegDeleteTreeW(HKEY_LOCAL_MACHINE,
                   (std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString).c_str());
    reg_delete_value(HKEY_LOCAL_MACHINE, kApprovedKey, kClsidString);
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, kShellSettingsKey);
}

bool uninstall_cleanup(const std::wstring& dir, bool remove_data, bool remove_system,
                       bool remove_shortcuts, std::wstring& status)
{
    close_running_app();
    bool ok = true;
    if (remove_shortcuts) {
        const std::wstring desktop = desktop_lnk();
        if (!delete_file_if_exists(desktop))
            ok = false;
        else
            notify_shell_item(SHCNE_DELETE, desktop);
        const std::wstring startmenu = startmenu_lnk();
        if (!delete_file_if_exists(startmenu))
            ok = false;
        else
            notify_shell_item(SHCNE_DELETE, startmenu);
    }
    if (remove_system) {
        unregister_shell();
        apply_run_startup(std::wstring(), false);
    }
    cleanup_associations();
    if (remove_system)
        reg_delete_tree(HKEY_LOCAL_MACHINE, kUninstallKey);
    if (remove_data) {
        std::wstring roaming = known_folder(FOLDERID_RoamingAppData);
        if (roaming.empty())
            roaming = env_value(L"APPDATA");
        if (!roaming.empty() && !remove_dir_recursive(join_ws(roaming, L"LightMusic")))
            ok = false;
        std::wstring local = known_folder(FOLDERID_LocalAppData);
        if (local.empty())
            local = env_value(L"LOCALAPPDATA");
        if (!local.empty() && !remove_dir_recursive(join_ws(local, L"LightMusic")))
            ok = false;
    }
    if (!dir.empty() && !remove_dir_recursive(dir))
        ok = false;
    status = ok ? L"LightMusic was uninstalled."
                : L"Some files could not be removed; close LightMusic and try again.";
    return ok;
}

std::vector<std::wstring> split_args(const std::wstring& cmd)
{
    std::vector<std::wstring> out;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmd.c_str(), &argc);
    if (!argv)
        return out;
    for (int i = 1; i < argc; ++i)
        out.emplace_back(argv[i]);
    LocalFree(argv);
    return out;
}

// Starts the cleanup step from a temp copy of this exe (so the install
// directory, including the running Uninstall.exe, can be fully deleted).
bool spawn_temp_uninstaller(const std::wstring& dir, bool remove_data, bool no_system,
                            bool no_shortcuts)
{
    wchar_t tmp[MAX_PATH] = L"";
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring temp_exe = join_ws(tmp, L"LightMusicUninstall.exe");
    const std::wstring self = module_path();
    if (lower_ws(self) != lower_ws(temp_exe)) {
        if (!CopyFileW(self.c_str(), temp_exe.c_str(), FALSE))
            return false;
    }
    std::wstring args = L"--uninstall-continue \"" + dir + L"\" " + (remove_data ? L"1" : L"0");
    if (no_system)
        args += L" --no-system";
    if (no_shortcuts)
        args += L" --no-shortcuts";
    std::wstring cmd = L"\"" + temp_exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    if (!CreateProcessW(temp_exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        nullptr, &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool elevate_and_relaunch(const std::wstring& extra_args)
{
    const std::wstring self = module_path();
    std::wstring args = extra_args;
    if (!args.empty())
        args.push_back(L' ');
    args += L"--elevated";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei))
        return false;
    if (sei.hProcess)
        CloseHandle(sei.hProcess);
    return true;
}

std::wstring parent_dir(const std::wstring& path)
{
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

void allow_child_foreground(DWORD pid)
{
    if (pid != 0)
        AllowSetForegroundWindow(pid);
}

bool spawn_direct(const std::wstring& exe, DWORD& pid)
{
    const std::wstring cmd = L"\"" + exe + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const std::wstring workdir = parent_dir(exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        workdir.empty() ? nullptr : workdir.c_str(), &si, &pi))
        return false;
    pid = pi.dwProcessId;
    allow_child_foreground(pid);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool spawn_with_shell_token(const std::wstring& exe, DWORD& pid)
{
    // Run the app at the desktop shell's normal (non-elevated) integrity level
    // by duplicating explorer's token. Deterministic, unlike passing the path
    // through explorer.exe, which can fall back to opening a Documents window.
    HWND shell = GetShellWindow();
    if (!shell)
        return false;
    DWORD shell_pid = 0;
    GetWindowThreadProcessId(shell, &shell_pid);
    if (!shell_pid)
        return false;
    HANDLE shell_proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, shell_pid);
    if (!shell_proc)
        return false;
    HANDLE token = nullptr;
    const bool opened = OpenProcessToken(shell_proc, TOKEN_DUPLICATE | TOKEN_QUERY, &token) != FALSE;
    CloseHandle(shell_proc);
    if (!opened || !token)
        return false;
    HANDLE primary = nullptr;
    const bool duplicated =
        DuplicateTokenEx(token, MAXIMUM_ALLOWED, nullptr, SecurityImpersonation, TokenPrimary,
                         &primary) != FALSE;
    CloseHandle(token);
    if (!duplicated || !primary)
        return false;
    const std::wstring cmd = L"\"" + exe + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    const std::wstring workdir = parent_dir(exe);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    const bool created =
        CreateProcessWithTokenW(primary, LOGON_WITH_PROFILE, exe.c_str(), mutable_cmd.data(), 0,
                                nullptr, workdir.empty() ? nullptr : workdir.c_str(), &si, &pi) !=
        FALSE;
    CloseHandle(primary);
    if (!created)
        return false;
    pid = pi.dwProcessId;
    allow_child_foreground(pid);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool launch_app_unelevated(const std::wstring& exe)
{
    DWORD pid = 0;
    if (spawn_with_shell_token(exe, pid))
        return true;
    // Non-elevated callers (sandbox/QA runs) can spawn directly: the child
    // already inherits the normal integrity level.
    if (!is_elevated() && spawn_direct(exe, pid))
        return true;
    // Last-resort elevated fallback: explicit explorer.exe command line.
    wchar_t win[MAX_PATH] = L"";
    const UINT n = GetWindowsDirectoryW(win, static_cast<UINT>(std::size(win)));
    if (n == 0 || n >= std::size(win))
        return false;
    const std::wstring explorer = join_ws(win, L"explorer.exe");
    const std::wstring cmd = L"\"" + explorer + L"\" \"" + exe + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(explorer.c_str(), mutable_cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        nullptr, &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

// ------------------------------------------------------------------ UI ----

void paint_setup(SetupState& st)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(st.hwnd, &ps);
    RECT rc{};
    GetClientRect(st.hwnd, &rc);
    const int w = rc.right, h = rc.bottom;
    Canvas c;
    if (!c.begin(dc, w, h, st.theme.bg, st.dpi)) {
        EndPaint(st.hwnd, &ps);
        return;
    }
    const int pad = st.s(24);
    if (st.icon) {
        DrawIconEx(c.dc(), pad, pad, st.icon, st.s(44), st.s(44), 0, nullptr, DI_NORMAL);
        c.sync_gdi();
    }
    const int tx = pad + st.s(58);
    const bool uninstall = st.mode == SetupState::Mode::Uninstall;
    c.text(st.fonts.title, uninstall ? L"Uninstall LightMusic" : L"LightMusic Setup",
           RECT{ tx, pad - st.s(2), w - pad, pad + st.s(24) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text);
    std::wstring subtitle = uninstall ? (L"LightMusic " LIGHTMUSIC_VERSION_WIDE)
                                      : (L"Version " LIGHTMUSIC_VERSION_WIDE
                                         L" \u00B7 Created by Daniel Khadour");
    c.text(st.fonts.small, subtitle, RECT{ tx, pad + st.s(22), w - pad, pad + st.s(42) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, st.theme.text2);

    int y = pad + st.s(68);
    const int left = pad;
    const int right = w - pad;

    auto checkbox = [&](RECT r, const std::wstring& label, bool checked) {
        const int size = st.s(18);
        RECT box{ r.left, r.top + (r.bottom - r.top - size) / 2, r.left + size,
                  r.top + (r.bottom - r.top - size) / 2 + size };
        c.boxed(box.left, box.top, box.right, box.bottom, st.s(4),
                checked ? st.theme.accent : st.theme.bg,
                checked ? st.theme.accent : blend_color(st.theme.bg, st.theme.text2, 0.65));
        if (checked)
            c.text(st.fonts.icons_small, L"\uE73E", box,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.on_accent);
        c.text(st.fonts.body, label, RECT{ box.right + st.s(10), r.top, r.right, r.bottom },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               st.theme.text);
    };
    auto button = [&](RECT r, const std::wstring& label, bool primary, bool danger, bool hover,
                      bool enabled) {
        COLORREF fill = primary ? (hover ? style_accent_hover(st.theme) : st.theme.accent)
                                : danger ? (hover ? blend_color(st.theme.bad, st.theme.text, 0.12)
                                                  : st.theme.bad)
                                         : (hover ? st.theme.hover : st.theme.control);
        COLORREF edge = primary || danger ? fill : st.theme.border;
        COLORREF fg = primary ? st.theme.on_accent
                              : danger ? (st.theme.dark ? RGB(0, 0, 0) : RGB(255, 255, 255))
                                       : st.theme.text;
        if (!enabled) {
            fill = st.theme.control;
            edge = st.theme.border;
            fg = style_disabled(st.theme);
        }
        c.boxed(r.left, r.top, r.right, r.bottom, st.s(6), fill, edge);
        c.text(st.fonts.button, label, r,
               DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX, fg);
    };

    if (st.stage == SetupState::Stage::Done) {
        const std::wstring heading =
            st.status_error ? (uninstall ? L"Uninstall failed." : L"Installation failed.")
                            : (uninstall ? L"LightMusic was uninstalled."
                                         : L"LightMusic is installed.");
        c.text(st.fonts.body_strong, heading, RECT{ left, y, right, y + st.s(26) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text);
        y += st.s(34);
        draw_wrapped(c, st.fonts.body, st.status, RECT{ left, y, right, y + st.s(80) },
                     st.status_error ? st.theme.bad : st.theme.text2, st.s(20), 4);
        RECT btn{ right - st.s(116), h - pad - st.s(32), right, h - pad };
        st.rc_primary = btn;
        button(btn, uninstall ? L"Close" : L"Finish", true, false, st.hover_primary, true);
        c.end(0, 0);
        EndPaint(st.hwnd, &ps);
        return;
    }

    if (uninstall) {
        draw_wrapped(c, st.fonts.body,
                     L"Remove LightMusic from this computer? The installed files, shortcuts and "
                     L"the uninstall entry in Windows Settings will be removed.",
                     RECT{ left, y, right, y + st.s(70) }, st.theme.text2, st.s(20), 4);
        y += st.s(58);
        st.rc_opt1 = RECT{ left, y, right, y + st.s(26) };
        checkbox(st.rc_opt1, L"Also remove settings, cached audio and playlists",
                 st.opt_remove_data);
        y += st.s(42);
        if (!st.status.empty()) {
            draw_wrapped(c, st.fonts.small_strong, st.status,
                         RECT{ left, y, right, y + st.s(44) },
                         st.status_error ? st.theme.bad : st.theme.accent, st.s(17), 2);
        }
        const int bw = st.s(116), bh = st.s(32);
        st.rc_primary = RECT{ right - bw, h - pad - bh, right, h - pad };
        st.rc_secondary = RECT{ st.rc_primary.left - st.s(8) - st.s(96), h - pad - bh,
                                st.rc_primary.left - st.s(8), h - pad };
        button(st.rc_secondary, L"Cancel", false, false, st.hover_secondary,
               st.stage == SetupState::Stage::Idle);
        button(st.rc_primary, L"Uninstall", false, true, st.hover_primary,
               st.stage == SetupState::Stage::Idle);
        c.end(0, 0);
        EndPaint(st.hwnd, &ps);
        return;
    }

    // Install / update.
    if (st.installed_before)
        c.text(st.fonts.small_strong, L"An existing installation will be updated in place.",
               RECT{ left, y, right, y + st.s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.accent);
    else
        c.text(st.fonts.small,
               L"Installs LightMusic for all users. Windows will ask for administrator rights.",
               RECT{ left, y, right, y + st.s(18) },
               DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
               st.theme.text2);
    y += st.s(26);
    c.text(st.fonts.section, L"INSTALL LOCATION", RECT{ left, y, right, y + st.s(16) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, st.theme.text2);
    y += st.s(18);
    c.boxed(left, y, right, y + st.s(32), st.s(6), st.theme.card, st.theme.border);
    c.text(st.fonts.small, st.install_dir,
           RECT{ left + st.s(10), y, right - st.s(10), y + st.s(32) },
           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_PATH_ELLIPSIS | DT_NOPREFIX,
           st.theme.text);
    y += st.s(44);

    st.rc_opt1 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt1, L"Create a Desktop shortcut", st.opt_desktop);
    y += st.s(26);
    st.rc_opt2 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt2, L"Create a Start Menu shortcut", st.opt_start_menu);
    y += st.s(26);
    st.rc_opt3 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt3, L"Launch LightMusic after installing", st.opt_launch);
    y += st.s(26);
    st.rc_opt4 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt4, L"Associate audio files with LightMusic", st.opt_assoc);
    y += st.s(26);
    st.rc_opt5 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt5, L"Start with Windows (minimized to tray)", st.opt_startup);
    y += st.s(26);
    st.rc_opt6 = RECT{ left, y, right, y + st.s(26) };
    checkbox(st.rc_opt6, L"Integrate with Explorer", st.opt_shell);
    y += st.s(26);
    y += st.s(10);
    if (!st.status.empty()) {
        draw_wrapped(c, st.fonts.small_strong, st.status,
                     RECT{ left, y, right, y + st.s(44) },
                     st.status_error ? st.theme.bad : st.theme.accent, st.s(17), 2);
    }

    const int bw = st.s(116), bh = st.s(32);
    st.rc_primary = RECT{ right - bw, h - pad - bh, right, h - pad };
    st.rc_secondary = RECT{ st.rc_primary.left - st.s(8) - st.s(96), h - pad - bh,
                            st.rc_primary.left - st.s(8), h - pad };
    const bool idle = st.stage == SetupState::Stage::Idle;
    button(st.rc_secondary, L"Cancel", false, false, st.hover_secondary, idle);
    button(st.rc_primary, st.installed_before ? L"Update" : L"Install", true, false,
           st.hover_primary, idle);
    c.end(0, 0);
    EndPaint(st.hwnd, &ps);
}

void do_install(SetupState& st)
{
    st.stage = SetupState::Stage::Busy;
    st.status = L"Installing...";
    st.status_error = false;
    InvalidateRect(st.hwnd, nullptr, FALSE);
    UpdateWindow(st.hwnd);
    const bool system = !g_opt.no_system && g_opt.elevated;
    const bool ok = install_product(st.install_dir, st.opt_desktop, st.opt_start_menu,
                                    st.opt_assoc, st.opt_shell, st.opt_startup, system, st.status,
                                    st.status_error);
    st.install_ok = ok;
    st.stage = SetupState::Stage::Done;
    InvalidateRect(st.hwnd, nullptr, FALSE);
}

void do_uninstall(SetupState& st)
{
    if (!g_opt.elevated && !g_opt.no_system) {
        std::wstring args = L"--uninstall";
        if (st.opt_remove_data)
            args += L" --remove-data";
        if (!g_opt.dir_override.empty())
            args += L" --dir \"" + g_opt.dir_override + L"\"";
        args += L" --auto-uninstall";
        if (!elevate_and_relaunch(args)) {
            st.status = L"Administrator rights are required to uninstall.";
            st.status_error = true;
            return;
        }
        PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    st.stage = SetupState::Stage::Busy;
    close_running_app();
    if (!spawn_temp_uninstaller(st.install_dir, st.opt_remove_data, g_opt.no_system,
                                g_opt.no_shortcuts)) {
        st.stage = SetupState::Stage::Idle;
        st.status = L"Could not prepare the uninstaller.";
        st.status_error = true;
        return;
    }
    PostMessageW(st.hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK setup_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    SetupState* st = reinterpret_cast<SetupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        st = static_cast<SetupState*>(cs->lpCreateParams);
        st->hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        // Let DefWindowProc apply the window title from CREATESTRUCT.
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    if (!st)
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    switch (msg) {
    case WM_PAINT:
        paint_setup(*st);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        auto in = [&](RECT r) {
            return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
        };
        st->hover_primary = in(st->rc_primary);
        st->hover_secondary = in(st->rc_secondary);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
        auto in = [&](RECT r) {
            return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
        };
        auto in_row = [&](RECT r) {
            return pt.x >= r.left && pt.x < r.right && pt.y >= r.top - st->s(3) &&
                   pt.y < r.bottom + st->s(3);
        };
        if (st->stage == SetupState::Stage::Done) {
            if (in(st->rc_primary)) {
                // Launch only on an explicit Finish click, never on X/Close,
                // and only after a successful install with the option enabled.
                if (st->mode == SetupState::Mode::Install && st->install_ok &&
                    st->opt_launch && !st->launched) {
                    st->launched = launch_app_unelevated(join_ws(st->install_dir, L"LightMusic.exe"));
                }
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        }
        if (st->stage != SetupState::Stage::Idle)
            return 0;
        if (st->mode == SetupState::Mode::Uninstall) {
            if (in_row(st->rc_opt1)) {
                st->opt_remove_data = !st->opt_remove_data;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in(st->rc_primary)) {
                do_uninstall(*st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        } else {
            if (in_row(st->rc_opt1)) {
                st->opt_desktop = !st->opt_desktop;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt2)) {
                st->opt_start_menu = !st->opt_start_menu;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt3)) {
                st->opt_launch = !st->opt_launch;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt4)) {
                st->opt_assoc = !st->opt_assoc;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt5)) {
                st->opt_startup = !st->opt_startup;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in_row(st->rc_opt6)) {
                st->opt_shell = !st->opt_shell;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (in(st->rc_primary)) {
                if (!g_opt.elevated && !g_opt.no_system) {
                    std::wstring extra;
                    if (!st->opt_desktop)
                        extra += L" --no-desktop";
                    if (!st->opt_start_menu)
                        extra += L" --no-startmenu";
                    if (!st->opt_launch)
                        extra += L" --no-launch";
                    if (!st->opt_assoc)
                        extra += L" --no-assoc";
                    if (!st->opt_shell)
                        extra += L" --no-shell";
                    extra += st->opt_startup ? L" --startup" : L" --no-startup";
                    if (!g_opt.dir_override.empty())
                        extra += L" --dir \"" + g_opt.dir_override + L"\"";
                    extra += L" --auto-install";
                    if (!elevate_and_relaunch(extra)) {
                        st->status = L"Administrator rights are required to install for all users.";
                        st->status_error = true;
                        InvalidateRect(hwnd, nullptr, FALSE);
                    } else {
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                    return 0;
                }
                do_install(*st);
                return 0;
            }
        }
        if (in(st->rc_secondary)) {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void enable_dpi_awareness()
{
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    auto fn = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return;
    using SetProcessDPIAwareFn = BOOL(WINAPI*)();
    auto aware = reinterpret_cast<SetProcessDPIAwareFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (aware)
        aware();
}

Options parse_options()
{
    Options o;
    for (const std::wstring& a : split_args(GetCommandLineW())) {
        if (a == L"--uninstall")
            o.uninstall_mode = true;
        else if (a == L"--elevated")
            o.elevated = true;
        else if (a == L"--unattended")
            o.unattended = true;
        else if (a == L"--no-system")
            o.no_system = true;
        else if (a == L"--no-shortcuts")
            o.no_shortcuts = true;
        else if (a == L"--no-desktop")
            o.no_desktop = true;
        else if (a == L"--no-startmenu")
            o.no_startmenu = true;
        else if (a == L"--no-launch")
            o.no_launch = true;
        else if (a == L"--relaunch")
            o.relaunch = true;
        else if (a == L"--no-assoc")
            o.no_assoc = true;
        else if (a == L"--no-shell")
            o.no_shell = true;
        else if (a == L"--startup")
            o.startup = true;
        else if (a == L"--no-startup")
            o.no_startup = true;
        else if (a == L"--remove-data")
            o.uninstall_remove_data = true;
        else if (a == L"--uninstall-continue")
            o.uninstall_continue = true;
        else if (a == L"--auto-install")
            o.auto_install = true;
        else if (a == L"--auto-uninstall")
            o.auto_uninstall = true;
    }
    // Second pass with index access for value-taking flags.
    std::vector<std::wstring> args = split_args(GetCommandLineW());
    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == L"--dir" && i + 1 < args.size())
            o.dir_override = args[++i];
        else if (args[i] == L"--uninstall-continue" && i + 2 < args.size()) {
            o.uninstall_continue = true;
            o.uninstall_dir = args[++i];
            o.uninstall_remove_data = args[++i] == L"1";
        }
    }
    return o;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    enable_dpi_awareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    g_opt = parse_options();
    g_opt.elevated = g_opt.elevated || is_elevated();

    if (g_opt.uninstall_continue) {
        std::wstring status;
        const bool ok = uninstall_cleanup(g_opt.uninstall_dir, g_opt.uninstall_remove_data,
                                          !g_opt.no_system, !g_opt.no_shortcuts, status);
        // Self-delete the temp copy after this process exits.
        wchar_t cmd[MAX_PATH + 64] = L"";
        swprintf(cmd, std::size(cmd), L"cmd.exe /c ping -n 2 127.0.0.1 >nul & del /f /q \"%ls\"",
                 module_path().c_str());
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> mutable_cmd(cmd, cmd + wcslen(cmd));
        mutable_cmd.push_back(L'\0');
        if (CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        return ok ? 0 : 1;
    }

    if (g_opt.unattended) {
        if (g_opt.uninstall_mode) {
            const std::wstring dir = !g_opt.dir_override.empty() ? g_opt.dir_override
                                      : !g_opt.uninstall_dir.empty() ? g_opt.uninstall_dir
                                                                     : default_install_dir();
            close_running_app();
            return spawn_temp_uninstaller(dir, g_opt.uninstall_remove_data, g_opt.no_system,
                                          g_opt.no_shortcuts)
                       ? 0
                       : 1;
        }
        const std::wstring dir =
            g_opt.dir_override.empty() ? default_install_dir() : g_opt.dir_override;
        const bool installed_before = file_exists(join_ws(dir, L"LightMusic.exe"));
        const bool opt_startup = g_opt.startup
                                     ? true
                                     : g_opt.no_startup
                                           ? false
                                           : (installed_before && run_startup_present());
        std::wstring status;
        bool error = false;
        const bool ok = install_product(dir, !g_opt.no_shortcuts, !g_opt.no_shortcuts,
                                        !g_opt.no_assoc, !g_opt.no_shell, opt_startup,
                                        !g_opt.no_system && g_opt.elevated, status, error);
        if (ok && g_opt.relaunch)
            launch_app_unelevated(join_ws(dir, L"LightMusic.exe"));
        return ok ? 0 : 1;
    }

    if (!text_init())
        return 1;

    auto* st = new SetupState();
    st->mode = g_opt.uninstall_mode ? SetupState::Mode::Uninstall : SetupState::Mode::Install;
    st->theme = load_theme(0);
    HDC screen = GetDC(nullptr);
    st->dpi = GetDeviceCaps(screen, LOGPIXELSX);
    ReleaseDC(nullptr, screen);
    if (st->dpi < 96)
        st->dpi = 96;
    st->fonts = make_ui_fonts(st->dpi, 100);
    st->icon = create_themed_app_icon(st->theme, st->s(44));
    st->install_dir = g_opt.dir_override.empty() ? default_install_dir() : g_opt.dir_override;
    if (st->mode == SetupState::Mode::Install) {
        st->installed_before = file_exists(join_ws(st->install_dir, L"LightMusic.exe"));
        st->opt_desktop = !g_opt.no_desktop && !g_opt.no_shortcuts;
        st->opt_start_menu = !g_opt.no_startmenu && !g_opt.no_shortcuts;
        st->opt_launch = !g_opt.no_launch;
        st->opt_assoc = !g_opt.no_assoc;
        st->opt_shell = !g_opt.no_shell;
        st->opt_startup = g_opt.startup
                              ? true
                              : g_opt.no_startup
                                    ? false
                                    : (st->installed_before && run_startup_present());
    }
    st->opt_remove_data = g_opt.uninstall_remove_data;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = setup_proc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"LightMusic.Setup";
    RegisterClassExW(&wc);

    const int cw = st->s(560), ch = st->s(462);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    RECT wr{ 0, 0, cw, ch };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    const int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    const int x = work.left + ((work.right - work.left) - ww) / 2;
    const int y = work.top + ((work.bottom - work.top) - wh) / 2;
    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        st->mode == SetupState::Mode::Uninstall ? L"Uninstall LightMusic" : L"LightMusic Setup",
        style, x, y, ww, wh, nullptr, nullptr, instance, st);
    if (!hwnd) {
        delete st;
        text_shutdown();
        return 1;
    }
    apply_window_theme(hwnd, st->theme);
    // Auto-continuation after UAC elevation: the elevated relaunch performs the
    // requested action immediately and shows the result/Done screen without
    // painting the Idle form or requiring a second click. The flags are only
    // honored in an elevated process so a stray flag cannot trigger a
    // non-admin install/uninstall.
    bool auto_started = false;
    if (g_opt.elevated && st->mode == SetupState::Mode::Install && g_opt.auto_install) {
        auto_started = true;
        do_install(*st);
        if (IsWindow(hwnd))
            UpdateWindow(hwnd); // paint the Done/result screen
    } else if (g_opt.elevated && st->mode == SetupState::Mode::Uninstall &&
               g_opt.auto_uninstall) {
        auto_started = true;
        do_uninstall(*st);
        if (IsWindow(hwnd) && st->status_error)
            UpdateWindow(hwnd); // show an elevation/cleanup error
    }
    if (!auto_started)
        UpdateWindow(hwnd);
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (st->icon)
        DestroyIcon(st->icon);
    delete st;
    text_shutdown();
    return 0;
}
