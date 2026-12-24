#pragma once

#include <string>
#include <vector>

// Per-user shell integration (HKCU + known folders only, never admin):
// Start Menu / Desktop shortcuts and "Open with" file associations.
// Everything is opt-in via the Options dialog (or reconciled silently at
// startup when the persisted toggle is already on).

namespace shell_integration {

// True when an association for ext (e.g. L".mp3") currently points at us
// (OpenWithProgids value, or legacy default-ProgID from older builds).
bool ext_associated_with_us(const wchar_t* ext);

// Registers/unregisters one extension: OpenWithProgids value + ProgID key
// (open command, icon, display name, AppUserModelID) and, while any
// association is active, the Applications\<exe> key that makes the app
// appear in the Windows "Open with" dialog. Never writes the extension's
// default value (Windows 10/11 default-app choice is user-controlled).
void set_ext_association(const wchar_t* ext, bool on);

// Rewrites the Applications\<exe> registration (open command, SupportedTypes)
// for exe moves/renames; deletes it when no extension is associated anymore.
void ensure_openwith_registration();

// True when the .lnk in the Start Menu (start_menu=true) or on the Desktop
// exists and points at the current exe.
bool shortcut_is_current(bool start_menu);

// Creates (on=true) or removes (on=false) the shortcut. Returns the
// resulting state; removal only deletes a shortcut that points at us.
bool apply_shortcut(bool start_menu, bool on);

} // namespace shell_integration
