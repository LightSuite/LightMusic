// Shell-extension test harness: loads lmshellext.dll directly, drives the
// Root IExplorerCommand + cascade exactly like Explorer would (Initialize,
// GetTitle/GetFlags/GetState/GetIcon, EnumSubCommands, Invoke) against temp
// files. No Explorer involvement and no registry writes (settings overridden
// through the DLL's in-proc test hook).
//
// Usage: shell_harness.exe <lmshellext.dll> <workdir>
// When LM_SHELL_CAPTURE is set in the environment the same executable acts as
// a fake LightMusic.exe (copied next to the DLL by test_shell.ps1) and records
// its command line to that file.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <initguid.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

MIDL_INTERFACE("85075acf-231f-40ea-9610-d26b7b58f638")
ILmInitializeCommand : public IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE Initialize(IShellItemArray* psiItemArray) = 0;
};

// {6F3C2A7E-8B41-4D5A-9C72-1E5B8D4F2A63}
static const GUID kClsid = {
    0x6f3c2a7e, 0x8b41, 0x4d5a, {0x9c, 0x72, 0x1e, 0x5b, 0x8d, 0x4f, 0x2a, 0x63}};
static const IID kIidInit = {
    0x85075acf, 0x231f, 0x40ea, {0x96, 0x10, 0xd2, 0x6b, 0x7b, 0x58, 0xf6, 0x38}};

static int g_fail = 0;
static void check(bool ok, const char* what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        ++g_fail;
}

class ShellItemArray final : public IShellItemArray {
public:
    explicit ShellItemArray(std::vector<IShellItem*>&& items) : items_(std::move(items)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
    {
        if (!ppv)
            return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IShellItemArray) {
            *ppv = static_cast<IShellItemArray*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        if (--refs_ == 0) {
            for (auto* i : items_)
                i->Release();
            delete this;
            return 0;
        }
        return refs_;
    }
    HRESULT STDMETHODCALLTYPE GetCount(DWORD* count) override
    {
        if (!count)
            return E_POINTER;
        *count = static_cast<DWORD>(items_.size());
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetItemAt(DWORD index, IShellItem** item) override
    {
        if (!item)
            return E_POINTER;
        if (index >= items_.size())
            return E_INVALIDARG;
        *item = items_[index];
        (*item)->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE BindToHandler(IBindCtx*, REFGUID, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyStore(GETPROPERTYSTOREFLAGS, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetPropertyDescriptionList(REFPROPERTYKEY, REFIID, void**) override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(SIATTRIBFLAGS, SFGAOF, SFGAOF* attribs) override
    {
        if (!attribs)
            return E_POINTER;
        *attribs = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumItems(IEnumShellItems**) override { return E_NOTIMPL; }

private:
    long refs_ = 1;
    std::vector<IShellItem*> items_;
};

static IShellItemArray* make_array(const std::vector<std::wstring>& paths)
{
    std::vector<IShellItem*> items;
    for (const std::wstring& p : paths) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
            item)
            items.push_back(item);
    }
    if (items.empty())
        return nullptr;
    return new ShellItemArray(std::move(items));
}

static std::wstring title_of(IExplorerCommand* cmd, IShellItemArray* arr)
{
    LPWSTR name = nullptr;
    if (FAILED(cmd->GetTitle(arr, &name)))
        return L"<error>";
    std::wstring t = name ? name : L"";
    CoTaskMemFree(name);
    return t;
}

static EXPCMDSTATE state_of(IExplorerCommand* cmd, IShellItemArray* arr)
{
    EXPCMDSTATE st = ECS_ENABLED;
    if (FAILED(cmd->GetState(arr, TRUE, &st)))
        return ECS_DISABLED;
    return st;
}

static bool file_exists(const std::wstring& p)
{
    return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::string wide_to_utf8(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    const int need = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr,
                                         0, nullptr, nullptr);
    std::string out(static_cast<size_t>(need), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &out[0], need, nullptr,
                        nullptr);
    return out;
}

static std::wstring utf8_to_wide(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int need = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr,
                                         0);
    std::wstring out(static_cast<size_t>(need), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], need);
    return out;
}

static std::string read_file_utf8(const std::wstring& path)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return std::string();
    char buf[8192];
    DWORD got = 0;
    std::string out;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0)
        out.append(buf, got);
    CloseHandle(h);
    return out;
}

struct Cascade {
    IExplorerCommand* root = nullptr;
    std::vector<IExplorerCommand*> items;
    std::vector<std::wstring> titles;
};

static bool open_cascade(IClassFactory* factory, const std::vector<std::wstring>& paths,
                         Cascade& out)
{
    out.root = nullptr;
    if (FAILED(factory->CreateInstance(nullptr, IID_IExplorerCommand,
                                       reinterpret_cast<void**>(&out.root))) ||
        !out.root)
        return false;
    IShellItemArray* arr = make_array(paths);
    if (!arr)
        return false;
    ILmInitializeCommand* init = nullptr;
    if (SUCCEEDED(out.root->QueryInterface(kIidInit, reinterpret_cast<void**>(&init))) && init) {
        init->Initialize(arr);
        init->Release();
    }
    title_of(out.root, arr);
    IEnumExplorerCommand* en = nullptr;
    if (FAILED(out.root->EnumSubCommands(&en)) || !en) {
        arr->Release();
        return false;
    }
    IExplorerCommand* item = nullptr;
    while (en->Next(1, &item, nullptr) == S_OK && item) {
        ILmInitializeCommand* sub_init = nullptr;
        if (SUCCEEDED(item->QueryInterface(kIidInit, reinterpret_cast<void**>(&sub_init))) &&
            sub_init) {
            sub_init->Initialize(arr);
            sub_init->Release();
        }
        out.titles.push_back(title_of(item, arr));
        out.items.push_back(item);
        item = nullptr;
    }
    en->Release();
    arr->Release();
    return true;
}

static void close_cascade(Cascade& c)
{
    for (auto* i : c.items)
        i->Release();
    c.items.clear();
    c.titles.clear();
    if (c.root)
        c.root->Release();
    c.root = nullptr;
}

static IExplorerCommand* find_by_title(Cascade& c, const std::wstring& want, size_t* index_out = nullptr)
{
    for (size_t i = 0; i < c.items.size(); ++i) {
        if (c.titles[i] == want) {
            if (index_out)
                *index_out = i;
            return c.items[i];
        }
    }
    return nullptr;
}

static std::wstring capture_path()
{
    wchar_t buf[MAX_PATH * 2] = L"";
    const DWORD n = GetEnvironmentVariableW(L"LM_SHELL_CAPTURE", buf,
                                            static_cast<DWORD>(std::size(buf)));
    return n ? std::wstring(buf, n) : std::wstring();
}

static bool invoke_and_capture(IExplorerCommand* cmd, const std::vector<std::wstring>& paths,
                               std::wstring& cmdline_out)
{
    cmdline_out.clear();
    const std::wstring cap = capture_path();
    if (cap.empty())
        return false;
    DeleteFileW(cap.c_str());
    IShellItemArray* arr = make_array(paths);
    if (!arr)
        return false;
    ILmInitializeCommand* init = nullptr;
    if (SUCCEEDED(cmd->QueryInterface(kIidInit, reinterpret_cast<void**>(&init))) && init) {
        init->Initialize(arr);
        init->Release();
    }
    const HRESULT hr = cmd->Invoke(arr, nullptr);
    arr->Release();
    if (FAILED(hr)) {
        std::printf("  invoke hr=0x%08lX\n", static_cast<unsigned long>(hr));
        return false;
    }
    for (int i = 0; i < 100; ++i) {
        if (file_exists(cap) && GetFileAttributesW(cap.c_str()) != INVALID_FILE_ATTRIBUTES) {
            std::string data = read_file_utf8(cap);
            if (!data.empty()) {
                cmdline_out = utf8_to_wide(data);
                return true;
            }
        }
        Sleep(50);
    }
    return false;
}

static bool contains(const std::wstring& haystack, const std::wstring& needle)
{
    return haystack.find(needle) != std::wstring::npos;
}

typedef HRESULT(STDMETHODCALLTYPE* DllGetClassObjectFn)(REFCLSID, REFIID, void**);
typedef void (*SetTestSettingsFn)(int, int);

// When launched as the fake LightMusic.exe by the DLL's ShellExecute: record
// the command line and exit before any harness logic runs.
static int run_capture_stub()
{
    const std::wstring cap = capture_path();
    if (cap.empty())
        return 0;
    const std::wstring cmd = GetCommandLineW();
    const std::string data = wide_to_utf8(cmd);
    HANDLE h = CreateFileW(cap.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &wrote, nullptr);
        CloseHandle(h);
    }
    return 0;
}

int main(int argc, char** argv)
{
    wchar_t self[MAX_PATH * 2] = L"";
    const DWORD self_len = GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    const std::wstring self_path(self, self_len);
    const size_t slash = self_path.find_last_of(L"\\/");
    const std::wstring self_name = slash == std::wstring::npos ? self_path : self_path.substr(slash + 1);
    if (_wcsicmp(self_name.c_str(), L"LightMusic.exe") == 0 && !capture_path().empty())
        return run_capture_stub();
    if (argc < 3) {
        std::printf("usage: shell_harness.exe <lmshellext.dll> <workdir>\n");
        return 2;
    }
    wchar_t dllpath[MAX_PATH * 2] = L"";
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, dllpath, MAX_PATH * 2);
    wchar_t workdir[MAX_PATH * 2] = L"";
    MultiByteToWideChar(CP_ACP, 0, argv[2], -1, workdir, MAX_PATH * 2);
    const std::wstring dir(workdir);
    const std::wstring capture = dir + L"\\invoke-capture.txt";
    SetEnvironmentVariableW(L"LM_SHELL_CAPTURE", capture.c_str());

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        std::printf("FAIL CoInitialize 0x%08lX\n", hr);
        return 1;
    }
    HMODULE dll = LoadLibraryW(dllpath);
    check(dll != nullptr, "LoadLibrary lmshellext.dll");
    if (!dll)
        return 1;
    auto get_class_object =
        reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(dll, "DllGetClassObject"));
    check(get_class_object != nullptr, "DllGetClassObject present");
    IClassFactory* factory = nullptr;
    check(get_class_object &&
              SUCCEEDED(get_class_object(kClsid, IID_IClassFactory,
                                         reinterpret_cast<void**>(&factory))) &&
              factory,
          "ClassFactory created");
    if (!factory) {
        FreeLibrary(dll);
        CoUninitialize();
        return 1;
    }
    auto set_settings =
        reinterpret_cast<SetTestSettingsFn>(GetProcAddress(dll, "LmShellTestSetSettings"));
    check(set_settings != nullptr, "settings test hook present");
    if (set_settings)
        set_settings(1, 1);

    const std::wstring mp3 = dir + L"\\song one.mp3";
    const std::wstring flac = dir + L"\\song2.flac";
    const std::wstring txt = dir + L"\\note.txt";
    const std::wstring folder = dir + L"\\folder";

    // ---- Hidden for unsupported selection ------------------------------------
    {
        Cascade c;
        check(open_cascade(factory, { txt }, c), "cascade opens for txt");
        if (c.root) {
            IShellItemArray* arr = make_array({ txt });
            check(arr && state_of(c.root, arr) == ECS_HIDDEN, "txt: root hidden");
            bool all_hidden = true;
            for (auto* item : c.items)
                all_hidden &= state_of(item, arr) == ECS_HIDDEN;
            check(all_hidden, "txt: subcommands hidden");
            if (arr)
                arr->Release();
        }
        close_cascade(c);
    }
    {
        Cascade c;
        check(open_cascade(factory, { folder }, c), "cascade opens for directory");
        if (c.root) {
            IShellItemArray* arr = make_array({ folder });
            check(arr && state_of(c.root, arr) == ECS_HIDDEN, "directory: root hidden");
            if (arr)
                arr->Release();
        }
        close_cascade(c);
    }

    // ---- Visible for supported audio, cascade titles/flags -------------------
    {
        Cascade c;
        check(open_cascade(factory, { mp3 }, c), "cascade opens for mp3");
        if (c.root) {
            IShellItemArray* arr = make_array({ mp3 });
            check(arr && state_of(c.root, arr) == ECS_ENABLED, "mp3: root visible");
            EXPCMDFLAGS flags = ECF_DEFAULT;
            check(SUCCEEDED(c.root->GetFlags(&flags)) && (flags & ECF_HASSUBCOMMANDS),
                  "root is cascade (ECF_HASSUBCOMMANDS)");
            size_t idx = 0;
            check(find_by_title(c, L"Play with LightMusic", &idx) != nullptr,
                  "title: Play with LightMusic present");
            check(find_by_title(c, L"Add to LightMusic queue") != nullptr,
                  "title: Add to LightMusic queue present");
            bool all_visible = true;
            for (auto* item : c.items)
                all_visible &= state_of(item, arr) == ECS_ENABLED;
            check(all_visible, "mp3: subcommands visible");
            if (arr)
                arr->Release();
        }
        close_cascade(c);
    }
    {
        // Multi-select with an unsupported file mixed in stays visible.
        Cascade c;
        check(open_cascade(factory, { mp3, flac, txt }, c), "cascade opens for multi-select");
        if (c.root) {
            IShellItemArray* arr = make_array({ mp3, flac, txt });
            check(arr && state_of(c.root, arr) == ECS_ENABLED, "multi-select: root visible");
            if (arr)
                arr->Release();
        }
        close_cascade(c);
    }

    // ---- Icons on/off ---------------------------------------------------------
    if (set_settings) {
        set_settings(1, 1);
        Cascade c;
        open_cascade(factory, { mp3 }, c);
        if (c.root) {
            LPWSTR icon = nullptr;
            const HRESULT ih = c.root->GetIcon(nullptr, &icon);
            check(SUCCEEDED(ih) && icon != nullptr, "icons on: GetIcon returns path");
            if (icon) {
                std::wstring s(icon);
                check(contains(s, L"LightMusic.exe") && contains(s, L",0"),
                      "icons on: icon is LightMusic.exe,0");
                CoTaskMemFree(icon);
            }
        }
        close_cascade(c);

        set_settings(1, 0);
        open_cascade(factory, { mp3 }, c);
        if (c.root) {
            LPWSTR icon = nullptr;
            const HRESULT ih = c.root->GetIcon(nullptr, &icon);
            check(ih == E_NOTIMPL && icon == nullptr, "icons off: GetIcon E_NOTIMPL");
            if (icon)
                CoTaskMemFree(icon);
        }
        close_cascade(c);
    }

    // ---- Integrate=0 hides root and subcommands ------------------------------
    if (set_settings) {
        set_settings(0, 1);
        Cascade c;
        open_cascade(factory, { mp3 }, c);
        if (c.root) {
            IShellItemArray* arr = make_array({ mp3 });
            check(arr && state_of(c.root, arr) == ECS_HIDDEN, "Integrate=0: root hidden");
            bool all_hidden = true;
            for (auto* item : c.items)
                all_hidden &= state_of(item, arr) == ECS_HIDDEN;
            check(all_hidden, "Integrate=0: subcommands hidden");
            if (arr)
                arr->Release();
        }
        close_cascade(c);
        set_settings(1, 1);
    }

    // ---- Invoke: Play single --------------------------------------------------
    {
        Cascade c;
        open_cascade(factory, { mp3 }, c);
        auto* play = find_by_title(c, L"Play with LightMusic");
        check(play != nullptr, "play: command found");
        std::wstring cmdline;
        if (play && invoke_and_capture(play, { mp3 }, cmdline)) {
            check(contains(cmdline, L"--play \"" + mp3 + L"\""),
                  "play: argv --play \"<path>\"");
        } else {
            check(false, "play: capture command line");
        }
        close_cascade(c);
    }

    // ---- Invoke: Enqueue multi-select (filters unsupported txt) --------------
    {
        Cascade c;
        open_cascade(factory, { mp3, flac, txt }, c);
        auto* enq = find_by_title(c, L"Add to LightMusic queue");
        check(enq != nullptr, "enqueue: command found");
        std::wstring cmdline;
        if (enq && invoke_and_capture(enq, { mp3, flac, txt }, cmdline)) {
            const bool has_mp3 = contains(cmdline, L"--enqueue \"" + mp3 + L"\"");
            const size_t p_mp3 = cmdline.find(mp3);
            const size_t p_flac = cmdline.find(flac);
            check(has_mp3 && p_flac != std::wstring::npos && p_mp3 < p_flac,
                  "enqueue: argv --enqueue with both audio paths in order");
            check(!contains(cmdline, L"note.txt"), "enqueue: unsupported txt omitted");
        } else {
            check(false, "enqueue: capture command line");
        }
        close_cascade(c);
    }

    // ---- Invoke: enqueue overflow -> --list file -----------------------------
    {
        std::vector<std::wstring> many;
        wchar_t appdata[MAX_PATH] = L"";
        const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", appdata,
                                                static_cast<DWORD>(std::size(appdata)));
        std::wstring list_file;
        if (n)
            list_file = std::wstring(appdata) + L"\\LightMusic\\shellsel.txt";
        for (int i = 0; i < 70; ++i) {
            wchar_t name[64] = L"";
            swprintf(name, std::size(name), L"longtrack_%03d_", i);
            std::wstring leaf(name);
            leaf.append(130, L'a');
            leaf += L".mp3";
            many.push_back(dir + L"\\" + leaf);
        }
        Cascade c;
        open_cascade(factory, many, c);
        auto* enq = find_by_title(c, L"Add to LightMusic queue");
        std::wstring cmdline;
        if (enq && invoke_and_capture(enq, many, cmdline)) {
            check(contains(cmdline, L"--list ") && contains(cmdline, list_file),
                  "overflow: argv --list <shellsel.txt>");
            check(cmdline.size() < 2000, "overflow: command line short");
            std::string bytes = read_file_utf8(list_file);
            std::vector<std::wstring> lines;
            size_t pos = 0;
            while (pos < bytes.size()) {
                size_t end = bytes.find('\n', pos);
                if (end == std::string::npos)
                    end = bytes.size();
                size_t le = end;
                if (le > pos && bytes[le - 1] == '\r')
                    --le;
                if (le > pos)
                    lines.push_back(utf8_to_wide(bytes.substr(pos, le - pos)));
                if (end == bytes.size())
                    break;
                pos = end + 1;
            }
            check(lines.size() == many.size(), "overflow: list file has 70 UTF-8 lines");
            check(!lines.empty() && lines.front() == many.front(),
                  "overflow: first listed path matches selection");
        } else {
            check(false, "overflow: capture command line");
        }
        close_cascade(c);
    }

    factory->Release();
    FreeLibrary(dll);
    CoUninitialize();
    if (g_fail == 0)
        std::printf("SHELLTEST_OK\n");
    else
        std::printf("SHELLTEST_FAIL %d checks failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
