#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "update_check.h"

// Blocking GitHub release helpers. Call only from background threads.
bool fetch_latest_release(UpdateRelease& out, std::wstring& error_out);

// Downloads the installer to dest_path (writes a .part file first, verifies
// size/SHA-256/PE magic, then atomically replaces dest_path). on_progress is
// called with (received, total) and returns false to cancel.
bool download_update_installer(
    const UpdateRelease& release, const std::wstring& dest_path,
    const std::function<bool(uint64_t received, uint64_t total)>& on_progress,
    std::wstring& error_out);

// Local cache path for the release installer under %LOCALAPPDATA%\<app>\updates.
std::wstring update_download_path(const UpdateRelease& release);
