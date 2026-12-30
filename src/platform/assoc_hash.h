#pragma once

#include <string>
#include <vector>

// Per-user Windows default-app association writer.
//
// Windows 10/11 protect the effective file association behind the UserChoice /
// UserChoiceLatest keys. This module computes the matching hash (including the
// newer UserChoiceLatest scheme 1 used by Windows 11 24H2+) and writes the
// per-user keys directly so a click in Options associates the extension with
// LightMusic without any system dialog. It never raises UAC and never writes
// outside HKCU. When the OS reports an unknown hash scheme or the built-in
// self-check cannot reproduce an existing live choice hash, it refuses to write
// and returns false so the caller can fall back to a manual picker.
//
// UserChoiceLatest hash algorithm and lookup tables adapted from
// cssxn/UserChoiceLatestHash and the PS-SFTA UserChoiceLatest fork (MIT).
// Legacy UserChoice hash algorithm from Danysys PS-SFTA (MIT).
namespace assoc_hash {

// Pure hash engines (exposed for unit tests).
std::string compute_userchoice_latest_hash(const std::wstring& canonical_input);
std::string compute_legacy_hash(const std::wstring& base_info);

// Writes the UserChoiceLatest and/or legacy UserChoice keys so ext (e.g.
// L".mp3") opens with progid (e.g. L"LightMusic.mp3") for the current user.
// Returns true when at least the authoritative key for this machine was written.
bool set_default(const wchar_t* ext, const std::wstring& progid);

// Removes the per-user default choice for ext only when it currently points at
// progid, so the extension falls back to the system/registered default.
bool clear_default(const wchar_t* ext, const std::wstring& progid);

// Batched form: computes the current-user SID, hash scheme, machine id and
// existing UserChoiceLatest verification ONCE for the whole list (cached per
// process), skips no-op enable writes when the effective ProgID already
// matches, applies every request in order and emits at most ONE SHChangeNotify
// at the end (unless notify=false so the caller can emit its own refresh).
// results is parallel to requests (enable: already/written successfully;
// disable: key removed).
struct DefaultRequest {
    std::wstring ext;
    std::wstring progid;
    bool enable = true;
};
bool apply_defaults_batch(const std::vector<DefaultRequest>& requests,
                          std::vector<bool>& results, bool notify = true);

} // namespace assoc_hash
