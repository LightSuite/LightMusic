#pragma once

#include <string>
#include <vector>

// Per-user file-association registration (supported Windows model).
//
// Windows 10/11 protect the effective default behind hash-protected
// UserChoice/UserChoiceLatest keys. Applications must not forge those keys.
// This module only:
//   - registers/unregisters a per-user claim for an extension
//     (HKCU\Software\Classes\.ext default + OpenWithProgids value), and
//   - deletes OUR OWN stale UserChoice/UserChoiceLatest keys when the user
//     turns an association off (cleanup of choices written by older builds).
// It never writes UserChoice/UserChoiceLatest and never needs UAC. When Windows
// keeps a user's existing default from another app, the caller asks the user
// to confirm in Windows Default apps.
namespace lm::assocreg {

struct ClaimRequest {
    std::wstring ext;     // e.g. L".mp3"
    std::wstring progid;  // e.g. L"LightMusic.mp3"
    bool enable = true;   // true = claim/register, false = release/cleanup
};

// Pure: extension key name is a safe single registry subkey (starts with '.',
// ASCII letters/digits/._+- only, no separator/traversal, no consecutive dots).
bool valid_extension(const wchar_t* ext);
bool valid_progid(const wchar_t* progid);
bool progid_equal(const std::wstring& a, const std::wstring& b);

// Pure: exact ProgID equality (case-insensitive, non-empty).
bool is_own_choice(const std::wstring& stored_progid, const std::wstring& our_progid);

// Pure: stored_progid refers to a LightMusic installation for ext, accepting
// both "LightMusic<ext>" and the legacy "Applications\\LightMusic.exe" form.
bool is_own_progid_for_ext(const std::wstring& stored_progid, const wchar_t* ext);

// Applies claim changes in one batch. For enable: ensures the per-user Classes
// default and OpenWithProgids value (results[i] = write succeeded). For
// disable: removes our OpenWithProgids value and deletes our stale
// UserChoice/UserChoiceLatest keys (results[i] = something was removed).
// Emits at most one non-blocking SHChangeNotify when notify=true and anything
// changed. Invalid extensions/ProgIDs are rejected without touching the
// registry.
bool apply_claims(const std::vector<ClaimRequest>& requests, std::vector<bool>& results,
                  bool notify = true);

// Non-blocking shell association refresh (no SHCNF_FLUSH).
void notify_changed();

} // namespace lm::assocreg
