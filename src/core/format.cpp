#include "format.h"

#include <cmath>
#include <cwchar>

namespace {

void append_uint(std::wstring& out, uint64_t value)
{
    wchar_t buf[24];
    int n = 0;
    do {
        buf[n++] = static_cast<wchar_t>(L'0' + static_cast<int>(value % 10));
        value /= 10;
    } while (value != 0);
    while (n > 0) {
        out.push_back(buf[--n]);
    }
}

void append_2digit(std::wstring& out, uint32_t value)
{
    out.push_back(static_cast<wchar_t>(L'0' + static_cast<int>((value / 10) % 10)));
    out.push_back(static_cast<wchar_t>(L'0' + static_cast<int>(value % 10)));
}

bool is_trim_char(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
}

void copy_to_buffer(const std::wstring& text, wchar_t* out, size_t size)
{
    if (out == nullptr || size == 0) {
        return;
    }
    const size_t max_chars = size - 1;
    const size_t n = text.size() < max_chars ? text.size() : max_chars;
    for (size_t i = 0; i < n; ++i) {
        out[i] = text[i];
    }
    out[n] = L'\0';
}

} // namespace

std::wstring format_duration(double seconds)
{
    std::wstring out;
    format_duration_into(seconds, out);
    return out;
}

std::wstring& format_duration_into(double seconds, std::wstring& out)
{
    out.clear();
    if (!(seconds > 0.0)) {
        seconds = 0.0;
    }
    if (seconds > 359999.0) {
        seconds = 359999.0;
    }
    uint64_t total = static_cast<uint64_t>(seconds);
    uint64_t hours = total / 3600;
    uint64_t minutes = (total % 3600) / 60;
    uint64_t secs = total % 60;

    if (hours > 0) {
        append_uint(out, hours);
        out.push_back(L':');
        append_2digit(out, static_cast<uint32_t>(minutes));
        out.push_back(L':');
        append_2digit(out, static_cast<uint32_t>(secs));
    } else {
        append_uint(out, minutes);
        out.push_back(L':');
        append_2digit(out, static_cast<uint32_t>(secs));
    }
    return out;
}

void format_duration_buf(double seconds, wchar_t* out, size_t size)
{
    std::wstring text;
    format_duration_into(seconds, text);
    copy_to_buffer(text, out, size);
}

std::wstring format_total_duration(double seconds)
{
    const long total = static_cast<long>(std::llround(seconds > 0.0 ? seconds : 0.0));
    const long h = total / 3600;
    const long m = (total % 3600) / 60;
    const long s = total % 60;
    wchar_t buf[64];
    if (h > 0)
        std::swprintf(buf, 64, L"%ldh %ldm", h, m);
    else if (m > 0)
        std::swprintf(buf, 64, L"%ldm %lds", m, s);
    else
        std::swprintf(buf, 64, L"%lds", s);
    return std::wstring(buf);
}

std::wstring format_number(uint64_t value)
{
    wchar_t digits[24];
    int n = 0;
    do {
        digits[n++] = static_cast<wchar_t>(L'0' + static_cast<int>(value % 10));
        value /= 10;
    } while (value != 0);

    std::wstring out;
    out.reserve(static_cast<size_t>(n) + static_cast<size_t>(n / 3));
    for (int i = n - 1; i >= 0; --i) {
        out.push_back(digits[i]);
        if (i > 0 && (i % 3) == 0) {
            out.push_back(L',');
        }
    }
    return out;
}

std::wstring format_file_size(uint64_t bytes)
{
    std::wstring out;
    format_file_size_into(bytes, out);
    return out;
}

std::wstring& format_file_size_into(uint64_t bytes, std::wstring& out)
{
    out.clear();
    if (bytes < 1024) {
        append_uint(out, bytes);
        out += L" B";
        return out;
    }

    static const wchar_t* const kUnits[3] = {L"KB", L"MB", L"GB"};
    uint64_t unit = 1024;
    int unit_index = 0;
    while (unit_index < 2 && bytes >= unit * 1024) {
        unit *= 1024;
        ++unit_index;
    }

    // Round to one decimal without locale-dependent floating point output.
    unsigned __int128 scaled = static_cast<unsigned __int128>(bytes) * 10 + unit / 2;
    uint64_t tenths = static_cast<uint64_t>(scaled / unit);

    append_uint(out, tenths / 10);
    out.push_back(L'.');
    out.push_back(static_cast<wchar_t>(L'0' + static_cast<int>(tenths % 10)));
    out.push_back(L' ');
    out += kUnits[unit_index];
    return out;
}

void format_file_size_buf(uint64_t bytes, wchar_t* out, size_t size)
{
    std::wstring text;
    format_file_size_into(bytes, text);
    copy_to_buffer(text, out, size);
}

std::wstring format_bitrate(uint32_t kbps)
{
    std::wstring out;
    format_bitrate_into(kbps, out);
    return out;
}

std::wstring& format_bitrate_into(uint32_t kbps, std::wstring& out)
{
    out.clear();
    if (kbps == 0) {
        return out;
    }
    append_uint(out, kbps);
    out += L" kbps";
    return out;
}

void format_bitrate_buf(uint32_t kbps, wchar_t* out, size_t size)
{
    std::wstring text;
    format_bitrate_into(kbps, text);
    copy_to_buffer(text, out, size);
}

std::wstring format_sample_rate(uint32_t hz)
{
    if (hz == 0) {
        return std::wstring();
    }
    std::wstring out;
    append_uint(out, hz / 1000);
    uint32_t frac = hz % 1000;
    if (frac != 0) {
        wchar_t digits[3] = {
            static_cast<wchar_t>(L'0' + static_cast<int>((frac / 100) % 10)),
            static_cast<wchar_t>(L'0' + static_cast<int>((frac / 10) % 10)),
            static_cast<wchar_t>(L'0' + static_cast<int>(frac % 10)),
        };
        int len = 3;
        while (len > 0 && digits[len - 1] == L'0') {
            --len;
        }
        if (len > 0) {
            out.push_back(L'.');
            for (int i = 0; i < len; ++i) {
                out.push_back(digits[i]);
            }
        }
    }
    out += L" kHz";
    return out;
}

std::wstring format_audio_info(uint32_t sample_rate, uint32_t channels, uint32_t bits)
{
    std::wstring out;

    std::wstring rate = format_sample_rate(sample_rate);
    if (!rate.empty()) {
        out += rate;
    }

    if (channels > 0) {
        std::wstring ch;
        if (channels == 1) {
            ch = L"Mono";
        } else if (channels == 2) {
            ch = L"Stereo";
        } else {
            append_uint(ch, channels);
            ch += L" ch";
        }
        if (!out.empty()) {
            out += L" / ";
        }
        out += ch;
    }

    if (bits > 0) {
        if (!out.empty()) {
            out += L" / ";
        }
        append_uint(out, bits);
        out += L"-bit";
    }

    return out;
}

std::wstring format_extension_upper(const std::wstring& format_ext, const std::wstring& path)
{
    std::wstring out;
    format_extension_upper_into(format_ext, path, out);
    return out;
}

std::wstring& format_extension_upper_into(const std::wstring& format_ext, const std::wstring& path,
                                          std::wstring& out)
{
    out.clear();
    if (!format_ext.empty()) {
        out = format_ext;
    } else {
        const size_t slash = path.find_last_of(L"\\/");
        const size_t dot = path.find_last_of(L'.');
        if (dot != std::wstring::npos && (slash == std::wstring::npos || dot > slash)) {
            out = path.substr(dot + 1);
        }
    }
    for (wchar_t& c : out) {
        if (c >= L'a' && c <= L'z') {
            c = static_cast<wchar_t>(c - L'a' + L'A');
        }
    }
    return out;
}

void format_extension_upper_buf(const std::wstring& format_ext, const std::wstring& path,
                                wchar_t* out, size_t size)
{
    std::wstring text;
    format_extension_upper_into(format_ext, path, text);
    copy_to_buffer(text, out, size);
}

std::wstring to_lower_ascii(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z') {
            c = static_cast<wchar_t>(c - L'A' + L'a');
        }
    }
    return value;
}

std::wstring trim_ws(const std::wstring& value)
{
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && is_trim_char(value[begin])) {
        ++begin;
    }
    while (end > begin && is_trim_char(value[end - 1])) {
        --end;
    }
    return value.substr(begin, end - begin);
}
