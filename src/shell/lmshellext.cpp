// LightMusic shell extension - lmshellext.dll
//
// Minimal in-process COM server loaded by Explorer. It implements only
// IExplorerCommand (+ IInitializeCommand) and launches LightMusic.exe with
// the documented CLI contract. No decoder, player or core code loads into
// Explorer.
//
// Fixed CLSID (used by the sparse package manifest and by setup):
//   {6F3C2A7E-8B41-4D5A-9C72-1E5B8D4F2A63}
//
// CLI contract emitted here:
//   LightMusic.exe --play "<path>"
//   LightMusic.exe --enqueue "<path>" ["<path>"...]
//   LightMusic.exe --list "<file>"
// When the quoted command line would exceed ~8000 characters, selected paths
// are written one UTF-8 path per line to
// %LOCALAPPDATA%\LightMusic\shellsel.txt and passed as --list <file>
// (the app treats a bare --list as enqueue).

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shlguid.h>
#include <shellapi.h>
#include <shlobj.h>
#include <initguid.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

#include "assoc_support.h"

namespace {

// MinGW-w64 declares IInitializeCommand with a (name, property bag) shape;
// the interface Explorer calls is Initialize(IShellItemArray*) under the same
// IID. Define the real shape locally (identical vtable slot).
MIDL_INTERFACE("85075acf-231f-40ea-9610-d26b7b58f638")
ILightMusicInitializeCommand : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Initialize(IShellItemArray* psiItemArray) = 0;
};

class ExplorerCommandEnum;
// {6F3C2A7E-8B41-4D5A-9C72-1E5B8D4F2A63}
const GUID kClsidLightMusicShell = {
    0x6f3c2a7e, 0x8b41, 0x4d5a, {0x9c, 0x72, 0x1e, 0x5b, 0x8d, 0x4f, 0x2a, 0x63}};
constexpr wchar_t kClsidString[] = L"{6F3C2A7E-8B41-4D5A-9C72-1E5B8D4F2A63}";
constexpr wchar_t kAppExeName[] = L"LightMusic.exe";
constexpr wchar_t kShellSettingsKey[] = L"Software\\LightMusic\\Shell";
constexpr size_t kMaxCommandLineChars = 8000;

long g_module_refs = 0;
HMODULE g_module = nullptr;

// Test hook (harness in-proc only): -1 reads the registry; 0/1 overrides.
int g_test_integrate = -1;
int g_test_icons = -1;

enum class Action {
    Root,
    Play,
    Enqueue,
};

std::wstring lower_copy(std::wstring s)
{
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

std::wstring extension_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    const size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash))
        return L"";
    return lower_copy(path.substr(dot));
}

bool is_supported_audio_path(const std::wstring& path)
{
    const std::wstring ext = extension_of(path);
    if (ext.empty())
        return false;
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
        return false;
    return lm::assoc::is_supported_ext(ext.c_str());
}

std::vector<std::wstring> supported_paths(const std::vector<std::wstring>& paths)
{
    std::vector<std::wstring> out;
    for (const std::wstring& p : paths) {
        if (is_supported_audio_path(p))
            out.push_back(p);
    }
    return out;
}

std::wstring module_dir()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    const DWORD n = GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
    const std::wstring full(buf, n);
    const size_t slash = full.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : full.substr(0, slash);
}

std::wstring parent_dir_of(const std::wstring& path)
{
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

std::wstring app_exe_path()
{
    const std::wstring dir = module_dir();
    if (!dir.empty()) {
        const std::wstring candidate = dir + L"\\" + kAppExeName;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;
    }
    wchar_t pf[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH) != 0) {
        const std::wstring candidate = std::wstring(pf) + L"\\LightMusic\\" + kAppExeName;
        if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES)
            return candidate;
        return candidate;
    }
    return dir.empty() ? std::wstring(kAppExeName) : dir + L"\\" + kAppExeName;
}

// HKCU first, HKLM fallback, default true (installer/runtime semantics).
bool shell_setting_enabled(const wchar_t* name)
{
    if (wcscmp(name, L"Integrate") == 0 && g_test_integrate >= 0)
        return g_test_integrate != 0;
    if (wcscmp(name, L"Icons") == 0 && g_test_icons >= 0)
        return g_test_icons != 0;
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kShellSettingsKey, name, RRF_RT_REG_DWORD, nullptr, &value,
                     &size) == ERROR_SUCCESS)
        return value != 0;
    size = sizeof(value);
    value = 1;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kShellSettingsKey, name, RRF_RT_REG_DWORD, nullptr,
                     &value, &size) != ERROR_SUCCESS)
        return true;
    return value != 0;
}

HRESULT copy_to_task_string(const std::wstring& s, LPWSTR* out)
{
    if (!out)
        return E_POINTER;
    *out = nullptr;
    const size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    wchar_t* copy = static_cast<wchar_t*>(CoTaskMemAlloc(bytes));
    if (!copy)
        return E_OUTOFMEMORY;
    std::memcpy(copy, s.c_str(), bytes);
    *out = copy;
    return S_OK;
}

std::vector<std::wstring> paths_from_array(IShellItemArray* psi)
{
    std::vector<std::wstring> out;
    if (!psi)
        return out;
    DWORD count = 0;
    if (FAILED(psi->GetCount(&count)))
        return out;
    for (DWORD i = 0; i < count; ++i) {
        IShellItem* item = nullptr;
        if (FAILED(psi->GetItemAt(i, &item)) || !item)
            continue;
        PWSTR name = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name) {
            out.emplace_back(name);
            CoTaskMemFree(name);
        }
        item->Release();
    }
    return out;
}

std::wstring quote_arg(const std::wstring& arg)
{
    if (arg.empty())
        return L"\"\"";
    if (arg.find_first_of(L" \t\"") == std::wstring::npos)
        return arg;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            ++backslashes;
            out += c;
        } else if (c == L'"') {
            out.append(backslashes, L'\\');
            out += L"\\\"";
            backslashes = 0;
        } else {
            backslashes = 0;
            out += c;
        }
    }
    out.append(backslashes, L'\\');
    out += L'"';
    return out;
}

std::wstring join_args(const std::vector<std::wstring>& args)
{
    std::wstring out;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i)
            out += L' ';
        out += quote_arg(args[i]);
    }
    return out;
}

// %LOCALAPPDATA% (environment first so tests can redirect it), then the
// known-folder fallback.
std::wstring local_app_data_dir()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, static_cast<DWORD>(std::size(buf)));
    if (n != 0 && n < std::size(buf))
        return buf;
    if (SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, buf) == S_OK)
        return buf;
    return L"";
}

bool write_selection_list_file(const std::vector<std::wstring>& paths, std::wstring& file_out)
{
    const std::wstring dir = local_app_data_dir();
    if (dir.empty())
        return false;
    const std::wstring app_dir = dir + L"\\LightMusic";
    if (SHCreateDirectoryExW(nullptr, app_dir.c_str(), nullptr) != ERROR_SUCCESS &&
        GetFileAttributesW(app_dir.c_str()) == INVALID_FILE_ATTRIBUTES)
        return false;
    const std::wstring file = app_dir + L"\\shellsel.txt";
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    bool ok = true;
    for (const std::wstring& p : paths) {
        const int need = WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (need <= 0) {
            ok = false;
            break;
        }
        std::vector<char> utf8(static_cast<size_t>(need));
        if (WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, utf8.data(), need, nullptr, nullptr) <=
            0) {
            ok = false;
            break;
        }
        DWORD wrote = 0;
        if (!WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size() - 1), &wrote, nullptr) ||
            !WriteFile(h, "\r\n", 2, &wrote, nullptr)) {
            ok = false;
            break;
        }
    }
    CloseHandle(h);
    if (ok)
        file_out = file;
    return ok;
}

bool build_invocation(Action action, const std::vector<std::wstring>& supported,
                      std::wstring& params_out)
{
    if (supported.empty())
        return false;
    if (action == Action::Root)
        action = Action::Play;
    if (action == Action::Play) {
        params_out = join_args({ L"--play", supported.front() });
        return true;
    }
    std::vector<std::wstring> args;
    args.push_back(L"--enqueue");
    args.insert(args.end(), supported.begin(), supported.end());
    const std::wstring joined = join_args(args);
    if (joined.size() <= kMaxCommandLineChars) {
        params_out = joined;
        return true;
    }
    std::wstring list_file;
    if (!write_selection_list_file(supported, list_file))
        return false;
    params_out = join_args({ L"--list", list_file });
    return true;
}

HRESULT launch_app(Action action, const std::vector<std::wstring>& supported)
{
    std::wstring params;
    if (!build_invocation(action, supported, params))
        return E_INVALIDARG;
    const std::wstring exe = app_exe_path();
    HINSTANCE rc = ShellExecuteW(nullptr, L"open", exe.c_str(), params.c_str(),
                                  parent_dir_of(exe).c_str(), SW_SHOWNORMAL);
    return reinterpret_cast<INT_PTR>(rc) > 32 ? S_OK : HRESULT_FROM_WIN32(GetLastError());
}

class ExplorerCommand final : public IExplorerCommand, public ILightMusicInitializeCommand {
public:
    explicit ExplorerCommand(Action action) : action_(action) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IExplorerCommand) {
            *ppv = static_cast<IExplorerCommand*>(this);
        } else if (riid == IID_IInitializeCommand) {
            *ppv = static_cast<ILightMusicInitializeCommand*>(this);
        } else {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refs_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (r == 0)
            delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Initialize(IShellItemArray* psiItemArray) override
    {
        paths_ = paths_from_array(psiItemArray);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetTitle(IShellItemArray* psiItemArray, LPWSTR* name) override
    {
        if (!name)
            return E_POINTER;
        const std::vector<std::wstring> paths =
            paths_.empty() ? paths_from_array(psiItemArray) : paths_;
        if (!paths.empty())
            paths_ = paths;
        std::wstring title;
        switch (action_) {
        case Action::Root:
            title = L"LightMusic";
            break;
        case Action::Play:
            title = L"Play with LightMusic";
            break;
        case Action::Enqueue:
            title = L"Add to LightMusic queue";
            break;
        }
        return copy_to_task_string(title, name);
    }

    HRESULT STDMETHODCALLTYPE GetIcon(IShellItemArray*, LPWSTR* icon) override
    {
        if (!icon)
            return E_POINTER;
        *icon = nullptr;
        if (!shell_setting_enabled(L"Icons"))
            return E_NOTIMPL;
        std::wstring path = app_exe_path();
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            wchar_t buf[MAX_PATH * 4] = L"";
            const DWORD n = GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
            path.assign(buf, n);
        }
        return copy_to_task_string(path + L",0", icon);
    }

    HRESULT STDMETHODCALLTYPE GetToolTip(IShellItemArray*, LPWSTR* tip) override
    {
        if (!tip)
            return E_POINTER;
        *tip = nullptr;
        return S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE GetCanonicalName(GUID* guid) override
    {
        if (!guid)
            return E_POINTER;
        *guid = kClsidLightMusicShell;
        guid->Data4[7] = static_cast<BYTE>(action_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetState(IShellItemArray* psiItemArray, WINBOOL,
                                       EXPCMDSTATE* state) override
    {
        if (!state)
            return E_POINTER;
        const std::vector<std::wstring> paths =
            paths_.empty() ? paths_from_array(psiItemArray) : paths_;
        if (!paths.empty())
            paths_ = paths;
        const bool hidden = !shell_setting_enabled(L"Integrate") ||
                            supported_paths(paths).empty();
        *state = hidden ? ECS_HIDDEN : ECS_ENABLED;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Invoke(IShellItemArray* psiItemArray, IBindCtx*) override
    {
        if (!shell_setting_enabled(L"Integrate"))
            return E_INVALIDARG;
        const std::vector<std::wstring> paths =
            paths_.empty() ? paths_from_array(psiItemArray) : paths_;
        const std::vector<std::wstring> supported = supported_paths(paths);
        if (supported.empty())
            return E_INVALIDARG;
        return launch_app(action_, supported);
    }

    HRESULT STDMETHODCALLTYPE GetFlags(EXPCMDFLAGS* flags) override
    {
        if (!flags)
            return E_POINTER;
        *flags = action_ == Action::Root
                     ? static_cast<EXPCMDFLAGS>(ECF_DEFAULT | ECF_HASSUBCOMMANDS)
                     : static_cast<EXPCMDFLAGS>(ECF_DEFAULT);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE EnumSubCommands(IEnumExplorerCommand** ppEnum) override;

    void mark_module_counted() { counted_ = true; }
    void set_paths(const std::vector<std::wstring>& paths) { paths_ = paths; }

private:
    ~ExplorerCommand()
    {
        if (counted_)
            InterlockedDecrement(&g_module_refs);
    }
    long refs_ = 1;
    bool counted_ = false;
    Action action_;
    std::vector<std::wstring> paths_;
};

class ExplorerCommandEnum final : public IEnumExplorerCommand {
public:
    static HRESULT Create(const std::vector<std::wstring>& paths, IEnumExplorerCommand** out)
    {
        auto* e = new ExplorerCommandEnum();
        if (!e)
            return E_OUTOFMEMORY;
        const std::vector<std::wstring> supported = supported_paths(paths);
        auto add = [&](Action a) {
            auto* cmd = new ExplorerCommand(a);
            cmd->set_paths(paths);
            e->items_.push_back(cmd);
        };
        (void)supported;
        add(Action::Play);
        add(Action::Enqueue);
        *out = e;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IEnumExplorerCommand) {
            *ppv = static_cast<IEnumExplorerCommand*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refs_));
    }

    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (r == 0) {
            for (ExplorerCommand* c : items_)
                c->Release();
            delete this;
        }
        return r;
    }

    HRESULT STDMETHODCALLTYPE Next(ULONG celt, IExplorerCommand** rgelt, ULONG* fetched) override
    {
        if (!rgelt)
            return E_POINTER;
        ULONG done = 0;
        while (done < celt && index_ < items_.size()) {
            ExplorerCommand* cmd = items_[index_++];
            cmd->AddRef();
            rgelt[done++] = cmd;
        }
        if (fetched)
            *fetched = done;
        return done == celt ? S_OK : S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE Skip(ULONG celt) override
    {
        index_ = std::min(index_ + celt, items_.size());
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Reset() override
    {
        index_ = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Clone(IEnumExplorerCommand** ppEnum) override
    {
        if (!ppEnum)
            return E_POINTER;
        auto* e = new ExplorerCommandEnum();
        if (!e)
            return E_OUTOFMEMORY;
        e->items_ = items_;
        for (ExplorerCommand* c : e->items_)
            c->AddRef();
        *ppEnum = e;
        return S_OK;
    }

private:
    ~ExplorerCommandEnum() = default;
    long refs_ = 1;
    size_t index_ = 0;
    std::vector<ExplorerCommand*> items_;
};

HRESULT STDMETHODCALLTYPE ExplorerCommand::EnumSubCommands(IEnumExplorerCommand** ppEnum)
{
    if (!ppEnum)
        return E_POINTER;
    *ppEnum = nullptr;
    if (action_ != Action::Root)
        return S_FALSE;
    return ExplorerCommandEnum::Create(paths_, ppEnum);
}

HRESULT set_reg_string(HKEY root, const wchar_t* subkey, const wchar_t* name,
                       const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey, 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key,
                        nullptr) != ERROR_SUCCESS)
        return HRESULT_FROM_WIN32(GetLastError());
    const DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    const LONG r =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
    RegCloseKey(key);
    return r == ERROR_SUCCESS ? S_OK : HRESULT_FROM_WIN32(r);
}

std::wstring module_file_name()
{
    wchar_t buf[MAX_PATH * 4] = L"";
    const DWORD n = GetModuleFileNameW(g_module, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

class ClassFactory final : public IClassFactory {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override
    {
        return static_cast<ULONG>(InterlockedIncrement(&refs_));
    }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG r = static_cast<ULONG>(InterlockedDecrement(&refs_));
        if (r == 0)
            delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (outer)
            return CLASS_E_NOAGGREGATION;
        if (riid != IID_IExplorerCommand && riid != IID_IUnknown && riid != IID_IInitializeCommand)
            return E_NOINTERFACE;
        auto* cmd = new ExplorerCommand(Action::Root);
        if (!cmd)
            return E_OUTOFMEMORY;
        cmd->mark_module_counted();
        InterlockedIncrement(&g_module_refs);
        const HRESULT hr = cmd->QueryInterface(riid, ppv);
        cmd->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override
    {
        if (lock)
            InterlockedIncrement(&g_module_refs);
        else
            InterlockedDecrement(&g_module_refs);
        return S_OK;
    }

private:
    long refs_ = 1;
};

} // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllGetClassObject(REFCLSID clsid,
                                                                              REFIID riid,
                                                                              void** ppv)
{
    if (clsid != kClsidLightMusicShell)
        return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new ClassFactory();
    if (!factory)
        return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllCanUnloadNow()
{
    return g_module_refs == 0 ? S_OK : S_FALSE;
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllRegisterServer()
{
    const std::wstring dll = module_file_name();
    const std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    HRESULT hr = set_reg_string(HKEY_LOCAL_MACHINE, clsid_key.c_str(), nullptr, L"LightMusic");
    if (FAILED(hr))
        return hr;
    hr = set_reg_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(), nullptr, dll);
    if (FAILED(hr))
        return hr;
    hr = set_reg_string(HKEY_LOCAL_MACHINE, (clsid_key + L"\\InprocServer32").c_str(),
                        L"ThreadingModel", L"Apartment");
    if (FAILED(hr))
        return hr;
    return set_reg_string(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved", kClsidString,
        L"LightMusic");
}

extern "C" __declspec(dllexport) HRESULT STDMETHODCALLTYPE DllUnregisterServer()
{
    const std::wstring clsid_key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidString;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, clsid_key.c_str());
    HKEY approved = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                      L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Approved",
                      0, KEY_SET_VALUE | KEY_WOW64_64KEY, &approved) == ERROR_SUCCESS) {
        RegDeleteValueW(approved, kClsidString);
        RegCloseKey(approved);
    }
    return S_OK;
}

// Test-only hook used by scripts\shell_harness.cpp (Explorer never calls it).
extern "C" __declspec(dllexport) void LmShellTestSetSettings(int integrate, int icons)
{
    g_test_integrate = integrate;
    g_test_icons = icons;
}
