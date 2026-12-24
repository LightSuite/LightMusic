#pragma once

#include <string>

// Shared case-insensitive fold key for search, grouping and sorting.
// ASCII fast path plus locale-independent Windows lower-case mapping for
// non-ASCII input; never depends on the user's locale.
std::wstring text_fold_key(const std::wstring& value);

// Compares two strings by their folded keys using natural (numeric-aware)
// ordering: digit runs compare by value, separators/punctuation/whitespace are
// ignored for ordering (so "Vol. 2" < "Vol 10" and "Vol.(121)" follows
// "vol (120)"); ties fall back to an exact lexicographic compare so ordering
// stays deterministic. Used for metadata and general text sorting.
int text_fold_compare(const std::wstring& a, const std::wstring& b);

// Filesystem-style name compare for folders, files, paths and playlists:
// same natural ordering, plus a global preference (default ON) that puts names
// containing a number token ("Vol 2", "CD1", "Track 03") before unnumbered
// names ("Bonus", "Loved Ones Mix"). Toggleable from Options for messy lists.
int text_name_compare(const std::wstring& a, const std::wstring& b);
// Path-aware variant: compares segment by segment with text_name_compare so
// shared parent paths containing digits (e.g. "Trance in Motion 1-300") never
// mask the numbered-first rule for the differing folder/file segment.
int text_path_compare(const std::wstring& a, const std::wstring& b);
void text_set_numbered_first(bool enabled);
bool text_numbered_first();
bool text_fold_equals(const std::wstring& a, const std::wstring& b);
