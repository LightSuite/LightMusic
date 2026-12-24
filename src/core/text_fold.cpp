#include "text_fold.h"

#include <atomic>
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

std::atomic<bool> g_numbered_first{ true };

bool is_digit(wchar_t c)
{
    return c >= L'0' && c <= L'9';
}

bool has_number_token(const std::wstring& folded)
{
    // Ignore digits that belong to a known media/playlist extension (mp3,
    // m4a, mp4...) so "a.mp3" is not classified as a numbered item.
    size_t end = folded.size();
    const size_t dot = folded.find_last_of(L'.');
    if (dot != std::wstring::npos && dot + 1 < folded.size()) {
        const std::wstring ext = folded.substr(dot + 1);
        static const wchar_t* const kExtensions[] = {
            L"mp3", L"mp2", L"mp4", L"m4a", L"m4b", L"aac", L"wav", L"flac", L"ogg", L"oga",
            L"opus", L"wma", L"aif", L"aiff", L"ape", L"wv", L"ac3", L"cue", L"m3u", L"m3u8",
        };
        for (const wchar_t* known : kExtensions) {
            if (ext == known) {
                end = dot;
                break;
            }
        }
    }
    for (size_t i = 0; i < end; ++i) {
        if (is_digit(folded[i]))
            return true;
    }
    return false;
}

bool is_significant(wchar_t c)
{
    if (c < 0x80) {
        return is_digit(c) || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
    }
    return true; // non-ASCII letters/scripts stay significant
}

// Natural compare over already-folded text: ignore ASCII separators, compare
// digit runs by numeric value (leading zeros ignored, arbitrary length).
int natural_compare_folded(const std::wstring& a, const std::wstring& b)
{
    size_t i = 0;
    size_t j = 0;
    const size_t na = a.size();
    const size_t nb = b.size();
    while (true) {
        while (i < na && !is_significant(a[i]))
            ++i;
        while (j < nb && !is_significant(b[j]))
            ++j;
        const bool end_a = i >= na;
        const bool end_b = j >= nb;
        if (end_a || end_b) {
            if (end_a && end_b)
                return 0;
            return end_a ? -1 : 1;
        }
        if (is_digit(a[i]) && is_digit(b[j])) {
            size_t ea = i;
            while (ea < na && is_digit(a[ea]))
                ++ea;
            size_t eb = j;
            while (eb < nb && is_digit(b[eb]))
                ++eb;
            size_t za = i;
            while (za < ea && a[za] == L'0')
                ++za;
            size_t zb = j;
            while (zb < eb && b[zb] == L'0')
                ++zb;
            const size_t la = ea - za;
            const size_t lb = eb - zb;
            if (la != lb)
                return la < lb ? -1 : 1;
            for (size_t k = 0; k < la; ++k) {
                if (a[za + k] != b[zb + k])
                    return a[za + k] < b[zb + k] ? -1 : 1;
            }
            i = ea;
            j = eb;
            continue;
        }
        if (a[i] != b[j])
            return a[i] < b[j] ? -1 : 1;
        ++i;
        ++j;
    }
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
    const int natural = natural_compare_folded(fa, fb);
    if (natural != 0)
        return natural;
    const int exact = a.compare(b);
    return exact < 0 ? -1 : (exact > 0 ? 1 : 0);
}

void text_set_numbered_first(bool enabled)
{
    g_numbered_first.store(enabled, std::memory_order_relaxed);
}

bool text_numbered_first()
{
    return g_numbered_first.load(std::memory_order_relaxed);
}

int text_name_compare(const std::wstring& a, const std::wstring& b)
{
    const std::wstring fa = text_fold_key(a);
    const std::wstring fb = text_fold_key(b);
    if (g_numbered_first.load(std::memory_order_relaxed)) {
        const bool da = has_number_token(fa);
        const bool db = has_number_token(fb);
        if (da != db)
            return da ? -1 : 1;
    }
    const int natural = natural_compare_folded(fa, fb);
    if (natural != 0)
        return natural;
    const int exact = a.compare(b);
    return exact < 0 ? -1 : (exact > 0 ? 1 : 0);
}

int text_path_compare(const std::wstring& a, const std::wstring& b)
{
    auto next_segment = [](const std::wstring& s, size_t& pos, std::wstring& out) -> bool {
        while (pos < s.size() && (s[pos] == L'\\' || s[pos] == L'/'))
            ++pos;
        if (pos >= s.size())
            return false;
        size_t end = pos;
        while (end < s.size() && s[end] != L'\\' && s[end] != L'/')
            ++end;
        out.assign(s, pos, end - pos);
        pos = end;
        return true;
    };
    size_t pa = 0;
    size_t pb = 0;
    std::wstring sa;
    std::wstring sb;
    while (true) {
        const bool ha = next_segment(a, pa, sa);
        const bool hb = next_segment(b, pb, sb);
        if (!ha || !hb) {
            if (ha == hb)
                break;
            return ha ? 1 : -1; // parent folder sorts before its children
        }
        const int cmp = text_name_compare(sa, sb);
        if (cmp != 0)
            return cmp;
    }
    const int exact = a.compare(b);
    return exact < 0 ? -1 : (exact > 0 ? 1 : 0);
}
