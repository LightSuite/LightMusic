#pragma once

#include <cstddef>
#include <functional>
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
using PromptTextValidator = std::function<std::wstring(const std::wstring& value)>;
using PromptTextTestHook = bool (*)(const std::wstring& title, const std::wstring& label,
                                    const std::wstring& initial, std::wstring& out_text,
                                    const PromptTextValidator& validate);
void set_prompt_text_test_hook(PromptTextTestHook hook);
bool prompt_text(HWND owner, const Theme& theme, const std::wstring& title,
                 const std::wstring& label, const std::wstring& initial,
                 const std::wstring& ok_label, std::wstring& out_text,
                 size_t max_chars = 80, bool label_as_placeholder = false,
                 const PromptTextValidator& validate = {});

// Owner-modal confirmation dialog using the shared dialog component.
// Enter confirms, Esc/cancel/close dismiss as "no". Returns true on confirm.
bool confirm_dialog(HWND owner, const Theme& theme, const std::wstring& title,
                    const std::wstring& message);

// Owner-modal error/alert using the shared dialog component with a single
// "Close" action (replaces native MessageBox for in-app errors).
void error_dialog(HWND owner, const Theme& theme, const std::wstring& title,
                  const std::wstring& message);
