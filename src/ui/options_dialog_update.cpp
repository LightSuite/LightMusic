#include "options_dialog_internal.h"

#include <algorithm>
#include <cwchar>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include <shellapi.h>

#include "core/update_check.h"
#include "platform/update_client.h"
#include "platform/util.h"

namespace {

std::wstring update_version_label(const OptionsState* state)
{
    const UpdateRelease& release = state->update_release;
    if (!release.tag.empty())
        return release.tag;
    if (!release.version.empty())
        return L"v" + release.version;
    return L"the update";
}

void start_update_check(OptionsState* state)
{
    if (!state->hwnd || lm_dev_mode())
        return;
    auto job = std::make_shared<UpdateJob>();
    job->phase = UpdatePhase::Checking;
    state->update_job = job;
    state->update_phase = UpdatePhase::Checking;
    state->update_error.clear();
    state->update_release = UpdateRelease{};
    state->update_installer_path.clear();
    state->update_received = 0;
    state->update_total = 0;
    const HWND hwnd = state->hwnd;
    std::thread([job, hwnd]() {
        UpdateRelease release;
        std::wstring error;
        const bool ok = fetch_latest_release(release, error);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            if (job->cancel.load())
                return;
            if (ok) {
                job->release = release;
                job->phase = update_is_newer(LIGHTMUSIC_VERSION_WIDE, release.version)
                                 ? UpdatePhase::Available
                                 : UpdatePhase::UpToDate;
            } else {
                job->phase = UpdatePhase::Error;
                job->error = error.empty() ? L"Could not check for updates." : error;
            }
        }
        PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
    }).detach();
}

void start_update_download(OptionsState* state)
{
    if (!state->hwnd || !state->update_release.found)
        return;
    const std::wstring dest = update_download_path(state->update_release);
    if (dest.empty()) {
        state->update_phase = UpdatePhase::Error;
        state->update_error = L"Could not create the update download folder.";
        return;
    }
    auto job = std::make_shared<UpdateJob>();
    job->phase = UpdatePhase::Downloading;
    job->release = state->update_release;
    job->total = state->update_release.size_bytes;
    state->update_job = job;
    state->update_phase = UpdatePhase::Downloading;
    state->update_error.clear();
    state->update_installer_path.clear();
    state->update_received = 0;
    state->update_total = job->total;
    const HWND hwnd = state->hwnd;
    std::thread([job, hwnd, dest]() {
        uint64_t last_post = 0;
        auto on_progress = [&](uint64_t received, uint64_t total) -> bool {
            if (job->cancel.load())
                return false;
            const uint64_t now = GetTickCount64();
            const bool post = last_post == 0 || now - last_post >= 80;
            if (now - last_post >= 80)
                last_post = now;
            {
                std::lock_guard<std::mutex> lock(job->mutex);
                job->received = received;
                job->total = total > 0 ? total : job->release.size_bytes;
            }
            if (post)
                PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
            return true;
        };
        std::wstring error;
        const bool ok = download_update_installer(job->release, dest, on_progress, error);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            if (job->cancel.load())
                return;
            if (ok) {
                job->phase = UpdatePhase::Ready;
                job->installer_path = dest;
            } else {
                job->phase = UpdatePhase::Error;
                job->error = error.empty() ? L"Download failed." : error;
            }
        }
        PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
    }).detach();
}

void start_update_install(OptionsState* state)
{
    if (!state->hwnd || state->update_installer_path.empty())
        return;
    const std::wstring dir = exe_dir();
    if (dir.empty() || !file_exists(state->update_installer_path)) {
        state->update_phase = UpdatePhase::Error;
        state->update_error = L"The downloaded installer is no longer available.";
        return;
    }
    const std::wstring params =
        L"--unattended --relaunch --no-shortcuts --no-assoc --dir \"" + dir + L"\"";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = state->update_installer_path.c_str();
    sei.lpParameters = params.c_str();
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        const DWORD error = GetLastError();
        state->update_phase = UpdatePhase::Error;
        state->update_error = error == ERROR_CANCELLED
                                  ? L"Administrator permission was declined."
                                  : L"Could not start the update installer.";
        return;
    }
    auto job = std::make_shared<UpdateJob>();
    job->phase = UpdatePhase::Installing;
    job->release = state->update_release;
    job->installer_path = state->update_installer_path;
    state->update_job = job;
    state->update_phase = UpdatePhase::Installing;
    state->update_error.clear();
    HANDLE process = sei.hProcess;
    const HWND hwnd = state->hwnd;
    if (process) {
        std::thread([job, hwnd, process]() {
            const DWORD waited = WaitForSingleObject(process, 10u * 60u * 1000u);
            DWORD code = 0;
            if (waited == WAIT_OBJECT_0)
                GetExitCodeProcess(process, &code);
            CloseHandle(process);
            bool failed = false;
            if (waited == WAIT_OBJECT_0 && code != 0) {
                std::lock_guard<std::mutex> lock(job->mutex);
                if (!job->cancel.load()) {
                    job->phase = UpdatePhase::Error;
                    job->error = L"Update installer failed (exit code " +
                                 std::to_wstring(code) + L").";
                    failed = true;
                }
            }
            if (failed)
                PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
        }).detach();
    }
}

void cancel_update_download(OptionsState* state)
{
    if (state->update_job)
        state->update_job->cancel.store(true);
    state->update_job.reset();
    state->update_phase =
        state->update_release.found &&
                update_is_newer(LIGHTMUSIC_VERSION_WIDE, state->update_release.version)
            ? UpdatePhase::Available
            : UpdatePhase::Idle;
    state->update_received = 0;
    state->update_total = state->update_release.size_bytes;
    state->update_error.clear();
}

} // namespace

bool update_button_enabled(const OptionsState* state)
{
    switch (state->update_phase) {
    case UpdatePhase::Idle:
    case UpdatePhase::UpToDate:
    case UpdatePhase::Available:
    case UpdatePhase::Downloading:
    case UpdatePhase::Ready:
    case UpdatePhase::Error:
        return true;
    default:
        return false;
    }
}

bool update_button_primary(const OptionsState* state)
{
    return state->update_phase == UpdatePhase::Available || state->update_phase == UpdatePhase::Ready ||
           state->update_phase == UpdatePhase::Error;
}

const wchar_t* update_button_label(const OptionsState* state)
{
    switch (state->update_phase) {
    case UpdatePhase::Idle:
    case UpdatePhase::DevDisabled:
        return L"Check";
    case UpdatePhase::Checking:
        return L"Checking...";
    case UpdatePhase::UpToDate:
        return L"Check again";
    case UpdatePhase::Available:
        return L"Download";
    case UpdatePhase::Downloading:
        return L"Cancel";
    case UpdatePhase::Ready:
        return L"Install";
    case UpdatePhase::Installing:
        return L"Installing...";
    case UpdatePhase::Error:
        if (!state->update_installer_path.empty())
            return L"Install";
        if (state->update_release.found)
            return L"Download";
        return L"Retry";
    }
    return L"Check";
}

std::wstring update_status_line(const OptionsState* state)
{
    const std::wstring version = update_version_label(state);
    switch (state->update_phase) {
    case UpdatePhase::Idle:
        return L"Check GitHub for the latest version.";
    case UpdatePhase::Checking:
        return L"Checking for updates...";
    case UpdatePhase::UpToDate:
        return std::wstring(L"Up to date (v") + LIGHTMUSIC_VERSION_WIDE + L").";
    case UpdatePhase::Available: {
        std::wstring text = version + L" is available";
        if (state->update_release.size_bytes > 0) {
            wchar_t size[32] = {};
            swprintf(size, 32, L" (%.1f MB)", static_cast<double>(state->update_release.size_bytes) /
                                                   (1024.0 * 1024.0));
            text += size;
        }
        return text + L".";
    }
    case UpdatePhase::Downloading: {
        if (state->update_total > 0) {
            const uint64_t percent =
                std::min<uint64_t>(100, state->update_received * 100 / state->update_total);
            return L"Downloading " + version + L" - " + std::to_wstring(percent) + L"%";
        }
        return L"Downloading " + version;
    }
    case UpdatePhase::Ready:
        return version + L" is ready to install.";
    case UpdatePhase::Installing:
        return L"Installing " + version;
    case UpdatePhase::Error:
        return state->update_error.empty() ? L"Update failed." : state->update_error;
    case UpdatePhase::DevDisabled:
        return L"Updates are disabled in DEV mode.";
    }
    return std::wstring();
}

void sync_update_from_job(OptionsState* state)
{
    const std::shared_ptr<UpdateJob> job = state->update_job;
    if (!job)
        return;
    std::lock_guard<std::mutex> lock(job->mutex);
    state->update_phase = job->phase;
    if (job->release.found)
        state->update_release = job->release;
    state->update_error = job->error;
    if (!job->installer_path.empty())
        state->update_installer_path = job->installer_path;
    state->update_received = job->received;
    state->update_total = job->total;
}

void handle_update_action(OptionsState* state)
{
    if (lm_dev_mode())
        return;
    switch (state->update_phase) {
    case UpdatePhase::Idle:
    case UpdatePhase::UpToDate:
        start_update_check(state);
        break;
    case UpdatePhase::Available:
        start_update_download(state);
        break;
    case UpdatePhase::Downloading:
        cancel_update_download(state);
        break;
    case UpdatePhase::Ready:
        start_update_install(state);
        break;
    case UpdatePhase::Error:
        if (!state->update_installer_path.empty())
            start_update_install(state);
        else if (state->update_release.found)
            start_update_download(state);
        else
            start_update_check(state);
        break;
    default:
        break;
    }
}

void cancel_update_on_close(OptionsState* state)
{
    if (state->update_job && state->update_phase != UpdatePhase::Installing)
        state->update_job->cancel.store(true);
}
