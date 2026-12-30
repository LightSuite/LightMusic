#pragma once

// Single source of truth for the audio formats LightMusic can open and
// associate. Shared by setup, shell integration and Options.

namespace lm::assoc {

inline constexpr const wchar_t* kExts[] = {
    L".mp3", L".flac", L".wav", L".aac", L".m4a", L".wma", L".mp2", L".ogg", L".opus", L".aiff",
};
inline constexpr int kCount = 10;

inline bool same_ext(const wchar_t* a, const wchar_t* b)
{
    if (!a || !b)
        return false;
    while (*a && *b) {
        wchar_t ca = *a++;
        wchar_t cb = *b++;
        if (ca >= L'A' && ca <= L'Z')
            ca = static_cast<wchar_t>(ca - L'A' + L'a');
        if (cb >= L'A' && cb <= L'Z')
            cb = static_cast<wchar_t>(cb - L'A' + L'a');
        if (ca != cb)
            return false;
    }
    return *a == *b;
}

inline bool is_supported_ext(const wchar_t* ext)
{
    for (const wchar_t* e : kExts) {
        if (same_ext(e, ext))
            return true;
    }
    return false;
}

} // namespace lm::assoc
