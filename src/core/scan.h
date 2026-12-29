#pragma once

#include <string>
#include <vector>

// Lower-case extension without the leading dot ("mp3", "flac", ...).
std::wstring extension_of(const std::wstring& path);

// True for every extension LightMusic lists as playable audio.
bool is_supported_audio_ext(const std::wstring& ext_lower_no_dot);

// Recursively lists supported audio files under root (sorted, deterministic).
// Skips symlinks/reparse loops and unreadable directories; never throws.
std::vector<std::wstring> list_audio_files(const std::wstring& root);

// Same walk restricted to .cue sheet files (cue expansion during scan).
std::vector<std::wstring> list_cue_files(const std::wstring& root);

// Single recursive directory walk returning both audio files and cue sheets,
// sorted deterministically. Used by the scanner to avoid walking every root
// twice (audio pass + cue pass).
void list_audio_and_cue_files(const std::wstring& root, std::vector<std::wstring>& audio,
                              std::vector<std::wstring>& cues);
