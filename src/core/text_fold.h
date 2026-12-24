#pragma once

#include <string>

// Shared case-insensitive fold key for search, grouping and sorting.
// ASCII fast path plus locale-independent Windows lower-case mapping for
// non-ASCII input; never depends on the user's locale.
std::wstring text_fold_key(const std::wstring& value);

// Compares two strings by their folded keys; ties fall back to an exact
// lexicographic compare so ordering stays deterministic.
int text_fold_compare(const std::wstring& a, const std::wstring& b);
bool text_fold_equals(const std::wstring& a, const std::wstring& b);
