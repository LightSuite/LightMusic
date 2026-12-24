#pragma once

#include <cstddef>
#include <string>

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "theme.h"

// Small themed, owner-modal text prompt used for playlist names. Enter
// confirms, Esc cancels (and the title bar close button). The initial text is
// selected so typing replaces it. Returns true and writes the trimmed value
// to out_text only when the user confirms a non-empty value.
bool prompt_text(HWND owner, const Theme& theme, const std::wstring& title,
                 const std::wstring& label, const std::wstring& initial,
                 const std::wstring& ok_label, std::wstring& out_text,
                 size_t max_chars = 80);

// Owner-modal confirmation dialog using the same themed borderless window
// as prompt_text (no classic MessageBox). Enter/Esc/cancel dismiss as
// "no" (former MB_DEFBUTTON2 default). Returns true on OK.
bool confirm_dialog(HWND owner, const Theme& theme, const std::wstring& title,
                    const std::wstring& message);
