#pragma once

#include <windows.h>

#include <string>
#include <vector>

// Per-user shell integration (HKCU + known folders only, never admin):
// Start Menu / Desktop shortcuts and supported file-association claims.
// Associations never write hash-protected UserChoice/UserChoiceLatest keys;
// when Windows keeps another app as the effective default, the user confirms
// in Settings > Default apps. Everything is opt-in via the Options dialog (or
// the installer's first-launch seed flag).

namespace shell_integration {

struct ExtToggle {
    const wchar_t* ext = nullptr;
    bool on = false;
};

// True when ext is claimed by us (HKCU Classes default) or the effective
// Windows default handler resolves to LightMusic (UserChoiceLatest ->
// UserChoice -> HKCU Classes -> HKCR).
bool ext_associated_with_us(const wchar_t* ext);

// Associates (on=true) or releases (on=false) one extension for the current
// user. Thin batch-of-one wrapper around apply_associations.
bool set_ext_association(const wchar_t* ext, bool on);

// Applies a batch of association changes with ONE registration refresh (only
// changed registry values are written), claims through lm::assocreg (never
// forging UserChoice), backup of each extension's previous effective ProgID in
// %APPDATA%\LightMusic\assoc-backup.ini (first change only) and ONE
// non-blocking SHChangeNotify at the end. Disabling restores the saved
// previous handler when one was recorded (or writes an empty shadow when
// HKLM claims the extension for us). Returns the resulting claimed/effective
// state per requested extension (same order). DEV mode is a no-op that reports
// the live state. When Windows keeps another effective default after enabling,
// *needs_confirmation is set; with interactive=true and a changed batch the
// Windows Default apps page for LightMusic is opened once.
std::vector<bool> apply_associations(const std::vector<ExtToggle>& changes, bool interactive = false,
                                     bool* needs_confirmation = nullptr);

// Rewrites the per-user candidate registration (Applications\<exe>,
// RegisteredApplications capabilities, ProgIDs, OpenWithProgids) for all
// supported formats so LightMusic stays listed in Windows Default apps.
// Values that already match are not rewritten.
void ensure_openwith_registration();

// First-launch-after-install seeding: claims every supported format with
// LightMusic for the current user in one batch (opens Default apps once when
// Windows keeps another default).
void seed_file_associations();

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
