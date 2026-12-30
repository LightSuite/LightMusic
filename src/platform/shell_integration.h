#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Per-user shell integration (HKCU + known folders only, never admin):
// Start Menu / Desktop shortcuts and Open-with / default-app file associations.
// Everything is opt-in via the Options dialog (or reconciled silently at
// startup when the persisted toggle is already on).

namespace shell_integration {

struct ExtToggle {
    const wchar_t* ext = nullptr;
    bool on = false;
};

// True when the effective Windows default handler for ext (e.g. L".mp3") is
// LightMusic (queried through Windows, not just our "Open with" registration).
bool ext_associated_with_us(const wchar_t* ext);

// Associates (on=true) or releases (on=false) one extension for the current
// user. Thin batch-of-one wrapper around apply_associations.
bool set_ext_association(const wchar_t* ext, bool on);

// Applies a batch of association changes with ONE registration refresh (only
// changed registry values are written), ONE assoc_hash::apply_defaults_batch
// (one context/verification pass), backup of each extension's previous
// effective ProgID in %APPDATA%\LightMusic\assoc-backup.ini (first change
// only) and ONE SHChangeNotify at the end. Disabling restores the saved
// previous handler when one was recorded. Returns the resulting effective
// state per requested extension (in the same order). DEV mode is a no-op
// that reports the live state.
std::vector<bool> apply_associations(const std::vector<ExtToggle>& changes);

// Rewrites the per-user candidate registration (Applications\<exe>,
// RegisteredApplications capabilities, ProgIDs, OpenWithProgids) for all
// supported formats so LightMusic stays listed in Windows Default apps.
// Values that already match are not rewritten.
void ensure_openwith_registration();

// First-launch-after-install seeding: associates every supported format
// with LightMusic for the current user in one batch.
void seed_file_associations();

// Fallback when the direct registry write is refused by a future Windows
// hash scheme: opens the system "Select a default app" picker for ext on a
// worker thread and posts notify_msg to notify_hwnd when it closes.
void open_default_app_picker_async(HWND notify_hwnd, UINT notify_msg, const wchar_t* ext);

// True when the .lnk in the Start Menu (start_menu=true) or on the Desktop
// exists and points at the current exe.
bool shortcut_is_current(bool start_menu);

// Creates (on=true) or removes (on=false) the shortcut. Returns the
// resulting state; removal only deletes a shortcut that points at us.
bool apply_shortcut(bool start_menu, bool on);

// "Start with Windows" (HKCU Run "LightMusic" = "<exe>" --minimized).
// Reads the live Run value; applying is a no-op in DEV mode.
bool autostart_enabled();
bool apply_autostart(bool on);

} // namespace shell_integration
