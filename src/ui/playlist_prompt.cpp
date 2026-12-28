#include "playlist_prompt.h"

#include "dialog_component.h"

namespace {

PromptTextTestHook g_prompt_text_test_hook = nullptr;

std::wstring action_verb_from_title(const std::wstring& title)
{
    size_t end = title.find(L' ');
    const std::wstring first = title.substr(0, end);
    if (first == L"Remove" || first == L"Delete" || first == L"Clear" || first == L"Reset")
        return first;
    return first.empty() ? L"Delete" : first;
}

} // namespace

void set_prompt_text_test_hook(PromptTextTestHook hook)
{
    g_prompt_text_test_hook = hook;
}

bool prompt_text(HWND owner, const Theme& theme, const std::wstring& title,
                 const std::wstring& label, const std::wstring& initial,
                 const std::wstring& ok_label, std::wstring& out_text, size_t max_chars,
                 bool label_as_placeholder, const PromptTextValidator& validate)
{
    if (g_prompt_text_test_hook)
        return g_prompt_text_test_hook(title, label, initial, out_text, validate);
    const std::wstring placeholder = label_as_placeholder ? label : L"";
    return dialog_prompt(owner, theme, title, label, placeholder, initial, ok_label, false,
                         label_as_placeholder, out_text, max_chars, validate);
}

bool confirm_dialog(HWND owner, const Theme& theme, const std::wstring& title,
                    const std::wstring& message)
{
    return dialog_confirm(owner, theme, title, message, action_verb_from_title(title));
}

void error_dialog(HWND owner, const Theme& theme, const std::wstring& title,
                  const std::wstring& message)
{
    dialog_alert(owner, theme, title, message);
}
