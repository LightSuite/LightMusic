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

using PromptTextValidator = std::function<std::wstring(const std::wstring& value)>;
using PromptTextTestHook = bool (*)(const std::wstring& title, const std::wstring& label, const std::wstring& initial,
                                    std::wstring& out_text, const PromptTextValidator& validate);
void set_prompt_text_test_hook(PromptTextTestHook hook);
bool prompt_text(HWND owner, const Theme& theme, const std::wstring& title, const std::wstring& label, const std::wstring& initial,
                 const std::wstring& ok_label, std::wstring& out_text, size_t max_chars = 80, bool label_as_placeholder = false,
                 const PromptTextValidator& validate = {});
bool confirm_dialog(HWND owner, const Theme& theme, const std::wstring& title, const std::wstring& message);
void error_dialog(HWND owner, const Theme& theme, const std::wstring& title, const std::wstring& message);
