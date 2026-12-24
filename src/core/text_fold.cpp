#include "text_fold.h"

#include <cstddef>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace {

bool is_ascii(const std::wstring& value)
{
    for (wchar_t c : value) {
        if (c >= 0x80) {
            return false;
        }
    }
    return true;
}

std::wstring lower_ascii_copy(const std::wstring& value)
{
    std::wstring out = value;
    for (wchar_t& c : out) {
        if (c >= L'A' && c <= L'Z') {
            c = static_cast<wchar_t>(c - L'A' + L'a');
        }
    }
    return out;
}

} // namespace

std::wstring text_fold_key(const std::wstring& value)
{
    if (value.empty()) {
        return std::wstring();
    }
    if (is_ascii(value)) {
        return lower_ascii_copy(value);
    }
    const int len = static_cast<int>(value.size());
    int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.c_str(), len, nullptr, 0,
                               nullptr, nullptr, 0);
    if (needed <= 0) {
        return lower_ascii_copy(value);
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    int written = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, value.c_str(), len, &out[0],
                                needed, nullptr, nullptr, 0);
    if (written <= 0) {
        return lower_ascii_copy(value);
    }
    out.resize(static_cast<size_t>(written));
    return out;
}

bool text_fold_equals(const std::wstring& a, const std::wstring& b)
{
    return text_fold_key(a) == text_fold_key(b);
}

int text_fold_compare(const std::wstring& a, const std::wstring& b)
{
    const std::wstring fa = text_fold_key(a);
    const std::wstring fb = text_fold_key(b);
    const int folded = fa.compare(fb);
    if (folded < 0) {
        return -1;
    }
    if (folded > 0) {
        return 1;
    }
    const int exact = a.compare(b);
    return exact < 0 ? -1 : (exact > 0 ? 1 : 0);
}
