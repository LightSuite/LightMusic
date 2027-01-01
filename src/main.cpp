#include <cwchar>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <commctrl.h>

#include "platform/action_log.h"
#include "platform/util.h"
#include "core/launch_args.h"
#include "app.h"
#include "main_window.h"
#include "text.h"

namespace {

struct ComScope {
    HRESULT hr;
    ComScope()
        : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE))
    {
    }
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

void enable_per_monitor_dpi()
{
    /* The embedded manifest declares PerMonitorV2 for modern Windows; this
       runtime fallback keeps older toolchains and Windows builds covered. */
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32)
        return;
    using SetProcessDpiAwarenessContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto set_context = reinterpret_cast<SetProcessDpiAwarenessContextFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
    if (set_context) {
        if (set_context(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
            return;
        if (GetLastError() == ERROR_ACCESS_DENIED)
            return; // Already set by the manifest.
    }
    using SetProcessDpiAwareFn = BOOL(WINAPI*)();
    auto set_aware = reinterpret_cast<SetProcessDpiAwareFn>(
        reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDPIAware")));
    if (set_aware)
        set_aware();
}

// A renamed copy (LightMusic-DEV.exe) runs in dev mode even without --dev.
bool exe_name_is_dev()
{
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    if (len == 0)
        return false;
    std::wstring name(buf, len);
    for (wchar_t& c : name) {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    return name.find(L"-DEV.") != std::wstring::npos;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    if (wcsstr(GetCommandLineW(), L"--startup-trace"))
        lm_startup_trace_enable(true);
    lm_startup_mark(L"wWinMain entry");
    enable_per_monitor_dpi();
    ComScope com;
    lm_startup_mark(L"com+cmdline pending");

    bool start_minimized = false;
    bool start_silent = false;
    bool dev_mode = exe_name_is_dev();
    bool forward_enqueue = false;
    std::vector<std::wstring> open_paths;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        std::vector<std::wstring> raw;
        raw.reserve(argc > 1 ? static_cast<size_t>(argc - 1) : 0);
        for (int i = 1; i < argc; ++i)
            raw.emplace_back(argv[i]);
        LocalFree(argv);
        lm::launch::Args parsed = lm::launch::parse_args(raw, dev_mode);
        start_minimized = parsed.start_minimized;
        start_silent = parsed.start_silent;
        dev_mode = parsed.dev_mode;
        forward_enqueue = parsed.mode == lm::launch::Mode::Enqueue;
        open_paths = parsed.paths;
        if (!parsed.list_path.empty()) {
            std::vector<std::wstring> listed;
            if (lm::launch::read_path_list_file(parsed.list_path, listed)) {
                open_paths.insert(open_paths.end(), listed.begin(), listed.end());
            }
        }
    }
    // Dev mode must be known before any data path, identity or window-class
    // lookup: it swaps in isolated folders/names so a DEV instance can run
    // beside the installed app without touching its data or registration.
    lm_set_dev_mode(dev_mode);

    if (dev_mode) {
        // Fail closed: a DEV instance whose isolated folders cannot be
        // resolved must abort here, never fall back to the installed app's
        // %APPDATA% data. (Class/mutex failures surface the same way below:
        // mutex creation is checked, and window creation failure exits 1.)
        const std::wstring roaming = app_data_dir();
        const std::wstring local = local_app_data_dir();
        const auto ends_dev = [](const std::wstring& dir) {
            const std::wstring leaf = L"LightMusic-DEV";
            return dir.size() >= leaf.size() &&
                   dir.compare(dir.size() - leaf.size(), leaf.size(), leaf) == 0;
        };
        if (!ends_dev(roaming) || !ends_dev(local)) {
            MessageBoxW(nullptr,
                        L"LightMusic DEV could not resolve its isolated data folders. "
                        L"Aborting instead of touching the installed app's data.",
                        L"LightMusic DEV", MB_ICONERROR | MB_OK);
            return 1;
        }
    }

    // Explicit AppUserModelID: without a shortcut the taskbar then takes the
    // button icon from the window (WM_SETICON/class icon) instead of the exe
    // file icon, so the theme-recoloured icon reaches the taskbar button.
    SetCurrentProcessExplicitAppUserModelID(
        dev_mode ? L"LightSuite.LightMusic-DEV" : L"LightSuite.LightMusic");
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    HANDLE mutex = CreateMutexW(nullptr, TRUE,
                                dev_mode ? L"Local\\LightMusic-DEV.SingleInstance"
                                         : L"Local\\LightMusic.SingleInstance");
    if (dev_mode && !mutex) {
        MessageBoxW(nullptr,
                    L"LightMusic DEV could not create its single-instance mutex. "
                    L"Aborting instead of risking the installed app's instance.",
                    L"LightMusic DEV", MB_ICONERROR | MB_OK);
        return 1;
    }
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        const UINT show_message = app_show_main_message();
        HWND existing = FindWindowW(MainWindow::class_name(), nullptr);
        // The first instance owns the mutex from process start, before its main
        // window exists. A quick second launch (double-click or file open while
        // the app is still starting) must wait briefly for that window instead
        // of dropping the show/open-paths message and exiting silently.
        if (!existing && (!start_silent || !open_paths.empty())) {
            for (int attempt = 0; attempt < 100 && !existing; ++attempt) {
                Sleep(40);
                existing = FindWindowW(MainWindow::class_name(), nullptr);
            }
        }
        if (existing) {
            DWORD existing_pid = 0;
            GetWindowThreadProcessId(existing, &existing_pid);
            if (existing_pid)
                AllowSetForegroundWindow(existing_pid);
        }
        if (existing && show_message && !start_silent)
            PostMessageW(existing, show_message, 0, 0);
        if (existing && !open_paths.empty()) {
            // Forward the paths to the running instance (WM_COPYDATA):
            // header {magic, count} followed by NUL-separated wide paths.
            // The magic selects play vs enqueue mode.
            const UINT_PTR mode_magic = forward_enqueue ? kLightMusicEnqueuePathsMagic
                                                        : kLightMusicOpenPathsMagic;
            struct Payload {
                DWORD magic;
                DWORD count;
            };
            std::vector<wchar_t> buffer;
            Payload header{ static_cast<DWORD>(mode_magic),
                            static_cast<DWORD>(open_paths.size()) };
            const wchar_t* header_ptr = reinterpret_cast<const wchar_t*>(&header);
            buffer.insert(buffer.end(), header_ptr, header_ptr + sizeof(header) / sizeof(wchar_t));
            for (const std::wstring& path : open_paths) {
                buffer.insert(buffer.end(), path.begin(), path.end());
                buffer.push_back(L'\0');
            }
            buffer.push_back(L'\0');
            COPYDATASTRUCT cds{};
            cds.dwData = mode_magic;
            cds.cbData = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
            cds.lpData = buffer.data();
            LRESULT result = 0;
            SendMessageTimeoutW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                                SMTO_ABORTIFHUNG, 5000, reinterpret_cast<PDWORD_PTR>(&result));
        }
        CloseHandle(mutex);
        return 0;
    }

    lm_startup_mark(L"single-instance checked");
    if (!text_init()) {
        MessageBoxW(nullptr, L"LightMusic could not initialize DirectWrite text rendering.",
                    L"LightMusic", MB_ICONERROR | MB_OK);
        if (mutex) {
            ReleaseMutex(mutex);
            CloseHandle(mutex);
        }
        return 1;
    }

    int exit_code = 0;
    {
        App app;
        lm_log(L"app", L"started");
        lm_startup_mark(L"text_init done, App::init next");
        if (app.init(instance, start_minimized, start_silent)) {
            lm_startup_mark(L"App::init returned, entering message loop");
            if (!open_paths.empty()) {
                if (forward_enqueue)
                    app.enqueue_external_paths(open_paths);
                else
                    app.open_external_paths(open_paths);
            }
            MSG msg{};
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            app.shutdown();
            exit_code = static_cast<int>(msg.wParam);
        } else {
            exit_code = 1;
        }
    }

    text_shutdown();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return exit_code;
}
