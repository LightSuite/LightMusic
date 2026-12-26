#pragma once

// Minimal pull-style JSON scanner shared by the radio directory parser
// and the YouTube Innertube search parser. Deliberately not a DOM:
// callers walk objects/arrays with skip_value() and read fields of
// interest as they pass.

#include <cstdint>
#include <cwchar>
#include <string>

#include "utf8.h"

namespace jsonmini {

inline int hex_digit(wchar_t c)
{
    if (c >= L'0' && c <= L'9')
        return c - L'0';
    if (c >= L'a' && c <= L'f')
        return c - L'a' + 10;
    if (c >= L'A' && c <= L'F')
        return c - L'A' + 10;
    return -1;
}

class JsonParser {
public:
    explicit JsonParser(const std::wstring& text) : text_(text) {}

    void skip_ws()
    {
        while (pos_ < text_.size() &&
               (text_[pos_] == L' ' || text_[pos_] == L'\t' || text_[pos_] == L'\r' ||
                text_[pos_] == L'\n'))
            ++pos_;
    }

    bool consume(wchar_t ch)
    {
        skip_ws();
        if (pos_ >= text_.size() || text_[pos_] != ch)
            return false;
        ++pos_;
        return true;
    }

    bool peek(wchar_t& ch)
    {
        skip_ws();
        if (pos_ >= text_.size())
            return false;
        ch = text_[pos_];
        return true;
    }

    bool parse_string(std::wstring& out)
    {
        out.clear();
        skip_ws();
        if (pos_ >= text_.size() || text_[pos_] != L'"')
            return false;
        ++pos_;
        while (pos_ < text_.size()) {
            const wchar_t c = text_[pos_++];
            if (c == L'"')
                return true;
            if (c != L'\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= text_.size())
                return false;
            const wchar_t esc = text_[pos_++];
            switch (esc) {
            case L'"': out.push_back(L'"'); break;
            case L'\\': out.push_back(L'\\'); break;
            case L'/': out.push_back(L'/'); break;
            case L'b': out.push_back(L'\b'); break;
            case L'f': out.push_back(L'\f'); break;
            case L'n': out.push_back(L'\n'); break;
            case L'r': out.push_back(L'\r'); break;
            case L't': out.push_back(L'\t'); break;
            case L'u': {
                auto read_hex4 = [&](uint32_t& code) -> bool {
                    if (pos_ + 4 > text_.size())
                        return false;
                    uint32_t result = 0;
                    for (int k = 0; k < 4; ++k) {
                        const int digit = hex_digit(text_[pos_ + static_cast<size_t>(k)]);
                        if (digit < 0)
                            return false;
                        result = (result << 4) | static_cast<uint32_t>(digit);
                    }
                    pos_ += 4;
                    code = result;
                    return true;
                };
                uint32_t code = 0;
                if (!read_hex4(code))
                    return false;
                if (code >= 0xD800 && code <= 0xDBFF && pos_ + 6 <= text_.size() &&
                    text_[pos_] == L'\\' && text_[pos_ + 1] == L'u') {
                    const size_t save = pos_;
                    pos_ += 2;
                    uint32_t low = 0;
                    if (read_hex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    } else {
                        pos_ = save;
                    }
                }
                append_codepoint_utf16(out, code);
                break;
            }
            default:
                out.push_back(esc);
                break;
            }
        }
        return false;
    }

    bool parse_number(double& out)
    {
        skip_ws();
        const size_t start = pos_;
        if (pos_ < text_.size() && (text_[pos_] == L'-' || text_[pos_] == L'+'))
            ++pos_;
        bool digits = false;
        while (pos_ < text_.size() &&
               ((text_[pos_] >= L'0' && text_[pos_] <= L'9') || text_[pos_] == L'.' ||
                text_[pos_] == L'e' || text_[pos_] == L'E' || text_[pos_] == L'-' ||
                text_[pos_] == L'+')) {
            if (text_[pos_] >= L'0' && text_[pos_] <= L'9')
                digits = true;
            ++pos_;
        }
        if (!digits)
            return false;
        const std::wstring token = text_.substr(start, pos_ - start);
        wchar_t* end = nullptr;
        const double value = wcstod(token.c_str(), &end);
        if (!end || end == token.c_str())
            return false;
        out = value;
        return true;
    }

    bool parse_bool(bool& out)
    {
        skip_ws();
        if (text_.compare(pos_, 4, L"true") == 0) {
            pos_ += 4;
            out = true;
            return true;
        }
        if (text_.compare(pos_, 5, L"false") == 0) {
            pos_ += 5;
            out = false;
            return true;
        }
        return false;
    }

    bool skip_value()
    {
        skip_ws();
        if (pos_ >= text_.size())
            return false;
        const wchar_t c = text_[pos_];
        if (c == L'"') {
            std::wstring ignored;
            return parse_string(ignored);
        }
        if (c == L'{' || c == L'[') {
            const wchar_t close = c == L'{' ? L'}' : L']';
            ++pos_;
            skip_ws();
            if (pos_ < text_.size() && text_[pos_] == close) {
                ++pos_;
                return true;
            }
            while (pos_ < text_.size()) {
                if (c == L'{') {
                    std::wstring key;
                    if (!parse_string(key) || !consume(L':'))
                        return false;
                }
                if (!skip_value())
                    return false;
                skip_ws();
                if (pos_ >= text_.size())
                    return false;
                if (text_[pos_] == L',') {
                    ++pos_;
                    continue;
                }
                if (text_[pos_] == close) {
                    ++pos_;
                    return true;
                }
                return false;
            }
            return false;
        }
        if (text_.compare(pos_, 4, L"null") == 0) {
            pos_ += 4;
            return true;
        }
        double number = 0.0;
        if (parse_number(number))
            return true;
        bool flag = false;
        return parse_bool(flag);
    }

    size_t pos() const { return pos_; }
    bool at_end()
    {
        skip_ws();
        return pos_ >= text_.size();
    }

private:
    const std::wstring& text_;
    size_t pos_ = 0;
};


} // namespace jsonmini
