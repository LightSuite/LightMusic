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

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    enable_per_monitor_dpi();
    ComScope com;
    // Explicit AppUserModelID: without a shortcut the taskbar then takes the
    // button icon from the window (WM_SETICON/class icon) instead of the exe
    // file icon, so the theme-recoloured icon reaches the taskbar button.
    SetCurrentProcessExplicitAppUserModelID(L"LightSuite.LightMusic");
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    bool start_minimized = false;
    bool start_silent = false;
    std::vector<std::wstring> open_paths;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            if (wcscmp(argv[i], L"--minimized") == 0 || wcscmp(argv[i], L"--tray") == 0) {
                start_minimized = true;
            } else if (wcscmp(argv[i], L"--silent") == 0) {
                start_silent = true;
            } else if (argv[i][0] != L'-') {
                open_paths.emplace_back(argv[i]);
            }
        }
        LocalFree(argv);
    }

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\LightMusic.SingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        const UINT show_message = app_show_main_message();
        HWND existing = FindWindowW(MainWindow::kClassName, nullptr);
        if (existing && show_message && !start_silent) {
            if (IsIconic(existing))
                ShowWindow(existing, SW_RESTORE);
            PostMessageW(existing, show_message, 0, 0);
        }
        if (existing && !open_paths.empty()) {
            // Forward the paths to the running instance (WM_COPYDATA):
            // header {magic, count} followed by NUL-separated wide paths.
            struct Payload {
                DWORD magic;
                DWORD count;
            };
            std::vector<wchar_t> buffer;
            Payload header{ static_cast<DWORD>(kLightMusicOpenPathsMagic),
                            static_cast<DWORD>(open_paths.size()) };
            const wchar_t* header_ptr = reinterpret_cast<const wchar_t*>(&header);
            buffer.insert(buffer.end(), header_ptr, header_ptr + sizeof(header) / sizeof(wchar_t));
            for (const std::wstring& path : open_paths) {
                buffer.insert(buffer.end(), path.begin(), path.end());
                buffer.push_back(L'\0');
            }
            buffer.push_back(L'\0');
            COPYDATASTRUCT cds{};
            cds.dwData = kLightMusicOpenPathsMagic;
            cds.cbData = static_cast<DWORD>(buffer.size() * sizeof(wchar_t));
            cds.lpData = buffer.data();
            LRESULT result = 0;
            SendMessageTimeoutW(existing, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&cds),
                                SMTO_ABORTIFHUNG, 5000, reinterpret_cast<PDWORD_PTR>(&result));
        }
        CloseHandle(mutex);
        return 0;
    }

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
        if (app.init(instance, start_minimized, start_silent)) {
            if (!open_paths.empty())
                app.open_external_paths(open_paths);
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
