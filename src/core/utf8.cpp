#include "utf8.h"

namespace {

uint16_t rd16le(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

uint16_t rd16be(const uint8_t* p)
{
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]));
}

} // namespace

bool utf8_is_valid(const uint8_t* data, size_t size)
{
    size_t i = 0;
    while (i < size) {
        const uint8_t c = data[i];
        if (c < 0x80) {
            ++i;
            continue;
        }
        size_t need = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            cp = c & 0x07;
        } else {
            return false;
        }
        if (i + need >= size) {
            return false;
        }
        for (size_t k = 1; k <= need; ++k) {
            if ((data[i + k] & 0xC0) != 0x80) {
                return false;
            }
            cp = (cp << 6) | (data[i + k] & 0x3F);
        }
        if ((need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
            (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) {
            return false;
        }
        if (cp >= 0xD800 && cp <= 0xDFFF) {
            return false;
        }
        i += need + 1;
    }
    return true;
}

void append_codepoint_utf8(std::string& out, uint32_t cp)
{
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

void append_codepoint_utf16(std::wstring& out, uint32_t cp)
{
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        cp = 0xFFFD;
    }
    if (cp < 0x10000) {
        out.push_back(static_cast<wchar_t>(cp));
    } else {
        cp -= 0x10000;
        out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
        out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
    }
}

std::string& append_wide_as_utf8(std::string& out, const std::wstring& text)
{
    for (size_t i = 0; i < text.size(); ++i) {
        uint32_t cp = static_cast<uint32_t>(static_cast<uint16_t>(text[i]));
        if (cp >= 0xD800u && cp <= 0xDBFFu) {
            if (i + 1 < text.size()) {
                const uint32_t lo = static_cast<uint32_t>(static_cast<uint16_t>(text[i + 1]));
                if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    ++i;
                } else {
                    cp = 0xFFFDu;
                }
            } else {
                cp = 0xFFFDu;
            }
        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        append_codepoint_utf8(out, cp);
    }
    return out;
}

std::string wide_to_utf8(const std::wstring& text)
{
    std::string out;
    out.reserve(text.size());
    append_wide_as_utf8(out, text);
    return out;
}

std::wstring utf8_to_wide(const uint8_t* data, size_t size, bool stop_at_nul, Utf8InvalidPolicy invalid_policy)
{
    std::wstring out;
    if (data == nullptr || size == 0) {
        return out;
    }
    out.reserve(size);
    size_t i = 0;
    while (i < size) {
        const uint8_t c = data[i];
        if (c == 0 && stop_at_nul) {
            break;
        }
        if (c < 0x80) {
            out.push_back(static_cast<wchar_t>(c));
            ++i;
            continue;
        }
        size_t need = 0;
        uint32_t cp = 0;
        if ((c & 0xE0) == 0xC0) {
            need = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            need = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            need = 3;
            cp = c & 0x07;
        }
        bool framed = need != 0 && i + need < size;
        if (framed) {
            for (size_t k = 1; k <= need; ++k) {
                const uint8_t cc = data[i + k];
                if ((cc & 0xC0) != 0x80) {
                    framed = false;
                    break;
                }
                cp = (cp << 6) | (cc & 0x3F);
            }
        }
        if (!framed) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
            ++i;
            continue;
        }
        if ((need == 1 && cp < 0x80) || (need == 2 && cp < 0x800) ||
            (need == 3 && (cp < 0x10000 || cp > 0x10FFFF)) ||
            (cp >= 0xD800 && cp <= 0xDFFF)) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
            if (invalid_policy == Utf8InvalidPolicy::ConsumeSequence) {
                i += need + 1;
            } else {
                ++i;
            }
            continue;
        }
        append_codepoint_utf16(out, cp);
        i += need + 1;
    }
    return out;
}

std::wstring utf8_to_wide(std::string_view text, bool stop_at_nul, Utf8InvalidPolicy invalid_policy)
{
    return utf8_to_wide(reinterpret_cast<const uint8_t*>(text.data()), text.size(), stop_at_nul,
                        invalid_policy);
}

std::wstring utf16_to_wide(const uint8_t* data, size_t size, bool big_endian, bool stop_at_nul)
{
    std::wstring out;
    const size_t units = size / 2;
    out.reserve(units);
    if (data == nullptr) {
        return out;
    }
    size_t i = 0;
    while (i < units) {
        const uint16_t u = big_endian ? rd16be(data + i * 2) : rd16le(data + i * 2);
        ++i;
        if (u == 0 && stop_at_nul) {
            break;
        }
        if (u >= 0xD800 && u <= 0xDBFF) {
            if (i < units) {
                const uint16_t lo = big_endian ? rd16be(data + i * 2) : rd16le(data + i * 2);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    out.push_back(static_cast<wchar_t>(u));
                    out.push_back(static_cast<wchar_t>(lo));
                    ++i;
                    continue;
                }
            }
            out.push_back(static_cast<wchar_t>(0xFFFD));
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            out.push_back(static_cast<wchar_t>(0xFFFD));
        } else {
            out.push_back(static_cast<wchar_t>(u));
        }
    }
    return out;
}
