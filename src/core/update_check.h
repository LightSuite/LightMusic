#pragma once

#include <cstdint>
#include <string>

// Parsed GitHub "latest release" payload for the in-app updater.
struct UpdateRelease {
    bool found = false;
    std::wstring tag;        // raw release tag, e.g. "v1.6.0"
    std::wstring version;    // normalized numeric version, e.g. "1.6.0"
    std::wstring setup_name; // installer asset filename
    std::wstring setup_url;  // https URL of the installer asset
    std::wstring sha256;     // lowercase hex digest when the API provides one
    uint64_t size_bytes = 0; // installer asset size, 0 when unknown
};

// Normalizes a version string ("v1.6.0" -> "1.6.0"). Numeric dot-separated
// components only; build/pre-release suffixes are ignored for comparison.
std::wstring normalize_version(const std::wstring& raw);
// Compares two versions numerically, component by component: <0, 0 or >0.
int compare_versions(const std::wstring& a, const std::wstring& b);
// True when latest is strictly newer than current.
bool update_is_newer(const std::wstring& current, const std::wstring& latest);

// Parses the GitHub API /releases/latest JSON object, picking the *-setup.exe
// asset (never the .sha256 or portable zip). Returns false on invalid input.
bool parse_github_latest_release_json(const std::string& utf8, UpdateRelease& out,
                                      std::wstring* error_out = nullptr);

// Safe local filename for the downloaded installer (no path separators).
std::wstring update_installer_file_name(const UpdateRelease& release);
