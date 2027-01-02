#include "youtube_policy.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <cwctype>

#include "json.h"
#include "utf8.h"

namespace {

std::wstring lower_ascii_copy(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return value;
}

bool contains_any(const std::wstring& haystack, std::initializer_list<const wchar_t*> needles)
{
    for (const wchar_t* needle : needles) {
        if (haystack.find(needle) != std::wstring::npos)
            return true;
    }
    return false;
}

std::string json_escape_utf8(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 8);
    static const char* kHex = "0123456789ABCDEF";
    for (const unsigned char c : s) {
        if (c == '"')
            out += "\\\"";
        else if (c == '\\')
            out += "\\\\";
        else if (c == '\n')
            out += "\\n";
        else if (c == '\r')
            out += "\\r";
        else if (c == '\t')
            out += "\\t";
        else if (c < 0x20) {
            out += "\\u00";
            out += kHex[(c >> 4) & 0xF];
            out += kHex[c & 0xF];
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

bool sane_version(const std::wstring& value)
{
    if (value.empty() || value.size() > 64)
        return false;
    for (wchar_t c : value) {
        if (c <= 0x20 || c >= 0x7F)
            return false;
    }
    return true;
}

bool sane_visitor(const std::wstring& value)
{
    if (value.size() < 8 || value.size() > 512)
        return false;
    for (wchar_t c : value) {
        if (c <= 0x20 || c >= 0x7F)
            return false;
    }
    return true;
}

// Finds `"KEY":"value"` in an HTML/JS blob, tolerating whitespace after the
// colon and JSON-style escaped quotes. Leaves out untouched on failure.
bool extract_json_string_key(const std::wstring& blob, const wchar_t* key, std::wstring& out)
{
    const std::wstring needle(key);
    size_t pos = 0;
    while (pos < blob.size()) {
        const size_t at = blob.find(needle, pos);
        if (at == std::wstring::npos)
            return false;
        pos = at + needle.size();
        if (at > 0 && (std::iswalnum(blob[at - 1]) || blob[at - 1] == L'_'))
            continue;
        size_t i = pos;
        if (i < blob.size() && blob[i] == L'\\')
            ++i;
        if (i < blob.size() && blob[i] == L'"')
            ++i;
        while (i < blob.size() && (blob[i] == L' ' || blob[i] == L'\t'))
            ++i;
        if (i >= blob.size() || blob[i] != L':')
            continue;
        ++i;
        while (i < blob.size() && (blob[i] == L' ' || blob[i] == L'\t' || blob[i] == L'\\'))
            ++i;
        if (i >= blob.size() || blob[i] != L'"')
            continue;
        ++i;
        std::wstring value;
        bool closed = false;
        while (i < blob.size()) {
            const wchar_t c = blob[i++];
            if (c == L'\\') {
                if (i >= blob.size())
                    break;
                const wchar_t esc = blob[i++];
                if (esc == L'"') {
                    // In escaped script blobs (`\"value\"`) the closing quote
                    // is followed by a delimiter; treat it as the end.
                    const wchar_t next = i < blob.size() ? blob[i] : L'\0';
                    if (next == L',' || next == L'}' || next == L']' || next == L'&' ||
                        next == L'<' || next == L'\0') {
                        closed = true;
                        break;
                    }
                    value.push_back(L'"');
                } else if (esc == L'\\' || esc == L'/')
                    value.push_back(esc);
                else if (esc == L'n')
                    value.push_back(L'\n');
                else if (esc == L't')
                    value.push_back(L'\t');
                else if (esc == L'u' && i + 4 <= blob.size()) {
                    uint32_t code = 0;
                    bool hex_ok = true;
                    for (int k = 0; k < 4; ++k) {
                        const int d = jsonmini::hex_digit(blob[i + static_cast<size_t>(k)]);
                        if (d < 0) {
                            hex_ok = false;
                            break;
                        }
                        code = (code << 4) | static_cast<uint32_t>(d);
                    }
                    if (hex_ok) {
                        i += 4;
                        append_codepoint_utf16(value, code);
                    } else {
                        value.push_back(esc);
                    }
                } else {
                    value.push_back(esc);
                }
            } else if (c == L'"') {
                closed = true;
                break;
            } else {
                value.push_back(c);
            }
        }
        if (!closed)
            return false;
        if (!value.empty()) {
            out = value;
            return true;
        }
        return false;
    }
    return false;
}

std::vector<std::wstring> split_lines(const std::string& text)
{
    std::vector<std::wstring> lines;
    const std::wstring wide = utf8_to_wide(text);
    size_t pos = 0;
    while (pos <= wide.size()) {
        const size_t eol = wide.find(L'\n', pos);
        std::wstring line = wide.substr(
            pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t'))
            line.pop_back();
        while (!line.empty() && line.front() == L' ')
            line.erase(line.begin());
        lines.push_back(line);
        if (eol == std::wstring::npos)
            break;
        pos = eol + 1;
    }
    return lines;
}

// ---- visionOS /player response scanner ----
struct PlayerFormat {
    std::wstring itag;
    std::wstring url;
    std::wstring mime_type;
    double bitrate = 0.0;
    bool has_cipher = false;
};

struct PlayerScanner {
    jsonmini::JsonParser& p;
    std::wstring status;
    std::wstring reason;
    double length_seconds = 0.0;
    bool has_status = false;
    std::vector<PlayerFormat> formats;

    bool parse_string_or_number(std::wstring& out)
    {
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'"')
            return p.parse_string(out);
        if (c == L'{' || c == L'[')
            return false;
        double num = 0.0;
        if (!p.parse_number(num))
            return false;
        wchar_t buf[48];
        swprintf(buf, 48, L"%.0f", num);
        out = buf;
        return true;
    }

    bool parse_duration(double& out)
    {
        wchar_t c = 0;
        if (!p.peek(c))
            return false;
        if (c == L'"') {
            std::wstring text;
            if (!p.parse_string(text))
                return false;
            const double value = wcstod(text.c_str(), nullptr);
            if (std::isfinite(value) && value > 0.0)
                out = value;
            return true;
        }
        double value = 0.0;
        if (!p.parse_number(value))
            return false;
        if (std::isfinite(value) && value > 0.0)
            out = value;
        return true;
    }

    bool parse_playability()
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"status") {
                if (!p.parse_string(status))
                    return false;
                has_status = true;
            } else if (key == L"reason") {
                if (!p.parse_string(reason))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    bool parse_video_details()
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"lengthSeconds") {
                if (!parse_duration(length_seconds))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    bool parse_format()
    {
        if (!p.consume(L'{'))
            return false;
        PlayerFormat format;
        for (;;) {
            if (p.consume(L'}')) {
                formats.push_back(std::move(format));
                return true;
            }
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"itag") {
                if (!parse_string_or_number(format.itag))
                    return false;
            } else if (key == L"url") {
                if (!p.parse_string(format.url))
                    return false;
            } else if (key == L"signatureCipher" || key == L"cipher") {
                std::wstring cipher;
                if (!p.parse_string(cipher))
                    return false;
                if (!cipher.empty())
                    format.has_cipher = true;
            } else if (key == L"mimeType") {
                if (!p.parse_string(format.mime_type))
                    return false;
            } else if (key == L"bitrate") {
                if (!p.parse_number(format.bitrate))
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}')) {
                formats.push_back(std::move(format));
                return true;
            }
            return false;
        }
    }

    bool parse_formats_array()
    {
        if (!p.consume(L'['))
            return false;
        for (;;) {
            if (p.consume(L']'))
                return true;
            if (!parse_format())
                return false;
            if (p.consume(L','))
                continue;
            if (p.consume(L']'))
                return true;
            return false;
        }
    }

    bool parse_streaming()
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            if (key == L"adaptiveFormats" || key == L"formats") {
                if (!parse_formats_array())
                    return false;
            } else if (!p.skip_value()) {
                return false;
            }
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }

    bool parse_root()
    {
        if (!p.consume(L'{'))
            return false;
        for (;;) {
            if (p.consume(L'}'))
                return true;
            std::wstring key;
            if (!p.parse_string(key) || !p.consume(L':'))
                return false;
            bool ok = true;
            if (key == L"playabilityStatus")
                ok = parse_playability();
            else if (key == L"videoDetails")
                ok = parse_video_details();
            else if (key == L"streamingData")
                ok = parse_streaming();
            else
                ok = p.skip_value();
            if (!ok)
                return false;
            if (p.consume(L','))
                continue;
            if (p.consume(L'}'))
                return true;
            return false;
        }
    }
};

int format_rank(const std::wstring& itag)
{
    if (itag == L"251")
        return 0; // Opus ~128k
    if (itag == L"140")
        return 1; // AAC ~128k
    return 2;
}

} // namespace

std::wstring youtube_search_params(bool playlists)
{
    return playlists ? L"EgeKAQQoADgBahIQAxAEEAkQDhAKEAUQERAQEBU%3D"
                     : L"EgWKAQIIAWoQEAMQBBAJEAoQBRAREBAQFQ%3D%3D";
}

namespace {

std::string build_music_context(const std::wstring& client_version,
                                const std::wstring& visitor_data)
{
    const std::wstring version = client_version.empty()
                                     ? std::wstring(kYtMusicDefaultWebClientVersion)
                                     : client_version;
    std::string ctx =
        "{\"client\":{\"clientName\":\"WEB_REMIX\",\"clientVersion\":\"" +
        json_escape_utf8(wide_to_utf8(version)) +
        "\",\"platform\":\"DESKTOP\",\"originalUrl\":\"https://music.youtube.com\"";
    if (!visitor_data.empty())
        ctx += ",\"visitorData\":\"" + json_escape_utf8(wide_to_utf8(visitor_data)) + "\"";
    ctx += ",\"hl\":\"en\",\"gl\":\"US\"},\"request\":{\"useSsl\":true},"
           "\"user\":{\"lockedSafetyMode\":false}}";
    return ctx;
}

} // namespace

std::string build_innertube_search_body(const std::wstring& query, bool playlists,
                                        const std::wstring& continuation,
                                        const std::wstring& client_version,
                                        const std::wstring& visitor_data)
{
    std::string body = "{\"context\":" + build_music_context(client_version, visitor_data) + ",";
    if (!continuation.empty()) {
        body += "\"continuation\":\"" + json_escape_utf8(wide_to_utf8(continuation)) + "\"}";
    } else {
        body += "\"query\":\"" + json_escape_utf8(wide_to_utf8(query)) + "\",\"params\":\"" +
                json_escape_utf8(wide_to_utf8(youtube_search_params(playlists))) + "\"}";
    }
    return body;
}

std::string build_innertube_radio_body(const std::wstring& video_id,
                                       const std::wstring& client_version,
                                       const std::wstring& visitor_data)
{
    return "{\"context\":" + build_music_context(client_version, visitor_data) +
           ",\"playlistId\":\"" + json_escape_utf8(wide_to_utf8(L"RDAMVM" + video_id)) +
           "\",\"params\":\"wAEB8gECeAE%3D\",\"enablePersistentPlaylistPanel\":true,"
           "\"isAudioOnly\":true,\"tunerSettingValue\":\"AUTOMIX_SETTING_NORMAL\"}";
}

std::string build_innertube_music_video_body(const std::wstring& video_id,
                                             const std::wstring& client_version,
                                             const std::wstring& visitor_data)
{
    return "{\"context\":" + build_music_context(client_version, visitor_data) +
           ",\"videoId\":\"" + json_escape_utf8(wide_to_utf8(video_id)) +
           "\",\"enablePersistentPlaylistPanel\":true,\"isAudioOnly\":true}";
}

std::string build_innertube_player_body(const std::wstring& video_id,
                                        const std::wstring& client_version,
                                        const std::wstring& visitor_data)
{
    const std::wstring version =
        client_version.empty() ? std::wstring(kVisionosClientVersion) : client_version;
    std::string body = "{\"context\":{\"client\":{\"clientName\":\"VISIONOS\",\"clientVersion\":\"" +
                       json_escape_utf8(wide_to_utf8(version)) +
                       "\",\"hl\":\"en\",\"gl\":\"US\",\"osName\":\"visionOS\",\"osVersion\":\"26.5\","
                       "\"deviceMake\":\"Apple\",\"deviceModel\":\"RealityDevice17,1\"";
    if (!visitor_data.empty())
        body += ",\"visitorData\":\"" + json_escape_utf8(wide_to_utf8(visitor_data)) + "\"";
    body += "}},\"videoId\":\"" + json_escape_utf8(wide_to_utf8(video_id)) +
            "\",\"contentCheckOk\":true,\"racyCheckOk\":true}";
    return body;
}

std::wstring build_innertube_headers(const std::wstring& client_version,
                                     const std::wstring& visitor_data, int client_id)
{
    const std::wstring version =
        client_version.empty()
            ? std::wstring(client_id == kYtMusicWebClientId ? kYtMusicDefaultWebClientVersion
                                                            : kYtDefaultWebClientVersion)
            : client_version;
    std::wstring headers = L"Content-Type: application/json\r\n";
    headers += L"Accept-Language: en-US,en;q=0.9\r\n";
    if (client_id == kYtMusicWebClientId) {
        headers += L"Origin: https://music.youtube.com\r\n";
        headers += L"X-Origin: https://music.youtube.com\r\n";
        headers += L"Referer: https://music.youtube.com/\r\n";
        headers += L"Cookie: SOCS=CAISAiAD\r\n";
    }
    if (!visitor_data.empty())
        headers += L"X-Goog-Visitor-Id: " + visitor_data + L"\r\n";
    headers += L"X-YouTube-Client-Name: " + std::to_wstring(client_id) + L"\r\n";
    headers += L"X-YouTube-Client-Version: " + version + L"\r\n";
    return headers;
}

bool parse_ytcfg_from_html(const std::wstring& html, std::wstring& client_version_out,
                           std::wstring& visitor_data_out)
{
    client_version_out.clear();
    visitor_data_out.clear();
    if (html.empty())
        return false;
    std::wstring version;
    std::wstring visitor;
    extract_json_string_key(html, L"INNERTUBE_CLIENT_VERSION", version);
    if (!extract_json_string_key(html, L"VISITOR_DATA", visitor))
        extract_json_string_key(html, L"visitorData", visitor);
    if (!sane_version(version) || !sane_visitor(visitor))
        return false;
    client_version_out = version;
    visitor_data_out = visitor;
    return true;
}

std::string serialize_yt_client_context(const std::wstring& client_version,
                                        const std::wstring& visitor_data, uint64_t fetched_at)
{
    std::string out = "LMYTCLIENT 2\n";
    out += std::to_string(fetched_at);
    out += "\n";
    out += wide_to_utf8(client_version);
    out += "\n";
    out += wide_to_utf8(visitor_data);
    out += "\n";
    return out;
}

bool parse_yt_client_context(const std::string& text, uint64_t now_sec, uint64_t ttl_sec,
                             std::wstring& client_version_out, std::wstring& visitor_data_out,
                             uint64_t& fetched_at_out)
{
    client_version_out.clear();
    visitor_data_out.clear();
    fetched_at_out = 0;
    const std::vector<std::wstring> lines = split_lines(text);
    if (lines.size() < 4 || lines[0] != L"LMYTCLIENT 2")
        return false;
    uint64_t fetched = 0;
    if (lines[1].empty())
        return false;
    for (wchar_t c : lines[1]) {
        if (c < L'0' || c > L'9')
            return false;
        fetched = fetched * 10 + static_cast<uint64_t>(c - L'0');
    }
    if (!sane_version(lines[2]) || !sane_visitor(lines[3]))
        return false;
    if (ttl_sec != UINT64_MAX) {
        const uint64_t age = now_sec >= fetched ? now_sec - fetched : 0;
        if (age > ttl_sec)
            return false;
    }
    client_version_out = lines[2];
    visitor_data_out = lines[3];
    fetched_at_out = fetched;
    return true;
}

YoutubeErrorKind classify_youtube_error(const std::wstring& text)
{
    if (text.empty())
        return YoutubeErrorKind::None;
    const std::wstring lower = lower_ascii_copy(text);
    if (contains_any(lower, { L"all egress routes are cooling down",
                              L"all sources are cooling down" }))
        return YoutubeErrorKind::Network;
    if (contains_any(lower, { L"cancelled", L"canceled" }))
        return YoutubeErrorKind::Cancelled;
    // Bot check first: "Sign in to confirm you're not a bot" also contains
    // the generic sign-in wording.
    if (contains_any(lower, { L"not a bot", L"not a robot", L"bot check", L"botcheck",
                              L"confirm you're not", L"confirm you\u2019re not",
                              L"unusual traffic", L"google.com/sorry" }))
        return YoutubeErrorKind::BotCheck;
    if (contains_any(lower, { L"sign in to confirm your age", L"confirm your age",
                              L"age-restricted", L"age restricted", L"age restriction",
                              L"sign in to confirm", L"login_required", L"premium",
                              L"members-only", L"members only", L"channel's members",
                              L"join this channel",
                              L"requires payment", L"paid content", L"purchase",
                              L"this video is only available to", L"account is required" }))
        return YoutubeErrorKind::NeedsAccount;
    if (contains_any(lower, { L"signaturecipher", L"cipher", L"nsig", L"po token",
                              L"po_token", L"no url", L"url not found", L"no video formats",
                              L"requested format is not available", L"no formats" }))
        return YoutubeErrorKind::Cipher;
    if (contains_any(lower, { L"video unavailable", L"unavailable", L"not available",
                              L"private video", L"deleted video",
                              L"removed by the uploader", L"has been removed",
                              L"does not exist", L"copyright", L"unplayable",
                              L"incomplete youtube id", L"no longer available",
                              L"video has been terminated", L"this video is not available",
                              L"not found" }))
        return YoutubeErrorKind::NotAvailable;
    if (contains_any(lower, { L"failed to establish a new connection",
                              L"unable to download api page", L"connectionerror",
                              L"connection reset", L"connection refused", L"timed out",
                              L"timeout", L"network is unreachable",
                              L"temporary failure in name resolution",
                              L"name or service not known", L"getaddrinfo", L"http error 5",
                              L"http error 429", L"ssl", L"eof occurred",
                              L"could not resolve host", L"remote end closed connection",
                              L"winhttp", L"offline" }))
        return YoutubeErrorKind::Network;
    return YoutubeErrorKind::Other;
}

bool youtube_error_blames_egress(YoutubeErrorKind kind)
{
    return kind == YoutubeErrorKind::BotCheck || kind == YoutubeErrorKind::Network;
}

std::wstring youtube_error_user_message(const std::wstring& raw_error, YoutubeErrorKind* kind_out)
{
    const YoutubeErrorKind kind = classify_youtube_error(raw_error);
    if (kind_out != nullptr)
        *kind_out = kind;
    switch (kind) {
    case YoutubeErrorKind::BotCheck:
        return L"YouTube: connection refused by YouTube (bot check). Try again later or switch "
               L"egress (VPN/proxies.txt).";
    case YoutubeErrorKind::NeedsAccount:
        return L"YouTube: this song requires signing in to YouTube (age-restricted, Premium, or "
               L"members-only).";
    case YoutubeErrorKind::NotAvailable:
        return L"YouTube: this video is unavailable.";
    case YoutubeErrorKind::Network: {
        const std::wstring lower = lower_ascii_copy(raw_error);
        if (lower.find(L"all egress routes are cooling down") != std::wstring::npos ||
            lower.find(L"all sources are cooling down") != std::wstring::npos) {
            if (raw_error.rfind(L"YouTube", 0) == 0)
                return raw_error;
            return L"YouTube: " + raw_error;
        }
        return L"YouTube: network problem while contacting YouTube.";
    }
    case YoutubeErrorKind::Cipher:
        return L"YouTube: YouTube did not return a playable audio URL (newer resolver needed).";
    case YoutubeErrorKind::Cancelled:
        return L"YouTube: request cancelled.";
    case YoutubeErrorKind::None:
        return raw_error;
    case YoutubeErrorKind::Other:
        break;
    }
    if (raw_error.empty())
        return L"YouTube: request failed.";
    if (raw_error.rfind(L"YouTube", 0) == 0 || raw_error.rfind(L"ERROR:", 0) == 0)
        return raw_error;
    return L"YouTube: " + raw_error;
}

bool parse_youtube_player_response(const std::wstring& json, YoutubeStreamChoice& out)
{
    out = YoutubeStreamChoice{};
    if (json.empty())
        return false;
    jsonmini::JsonParser parser(json);
    PlayerScanner scanner{ parser, {}, {}, 0.0, false, {} };
    if (!scanner.parse_root()) {
        out.error_kind = YoutubeErrorKind::Other;
        return false;
    }
    out.status = scanner.status;
    out.reason = scanner.reason;
    out.has_playability_status = scanner.has_status;
    out.duration_sec = scanner.length_seconds;

    int best_index = -1;
    int best_rank = 99;
    bool any_audio = false;
    bool any_audio_cipher = false;
    for (size_t i = 0; i < scanner.formats.size(); ++i) {
        const PlayerFormat& format = scanner.formats[i];
        const std::wstring lower_mime = lower_ascii_copy(format.mime_type);
        const bool audio_only = lower_mime.rfind(L"audio/", 0) == 0;
        if (!audio_only)
            continue;
        any_audio = true;
        if (format.url.empty()) {
            if (format.has_cipher)
                any_audio_cipher = true;
            continue;
        }
        const int rank = format_rank(format.itag);
        if (rank < best_rank) {
            best_rank = rank;
            best_index = static_cast<int>(i);
        }
    }
    if (best_index >= 0) {
        const PlayerFormat& chosen = scanner.formats[static_cast<size_t>(best_index)];
        out.ok = true;
        out.url = chosen.url;
        out.itag = chosen.itag;
        out.mime_type = chosen.mime_type;
        out.error_kind = YoutubeErrorKind::None;
        return true;
    }
    out.ok = false;
    out.has_cipher_only = any_audio_cipher;
    const std::wstring upper_status = lower_ascii_copy(scanner.status);
    const std::wstring lower_reason = lower_ascii_copy(scanner.reason);
    const YoutubeErrorKind reason_kind = classify_youtube_error(scanner.reason);
    if (contains_any(lower_reason, { L"not a bot", L"not a robot" })) {
        out.error_kind = YoutubeErrorKind::BotCheck;
    } else if (upper_status == L"login_required") {
        out.error_kind = YoutubeErrorKind::NeedsAccount;
    } else if (upper_status == L"error" || upper_status == L"unplayable") {
        out.error_kind = (reason_kind == YoutubeErrorKind::NeedsAccount ||
                          reason_kind == YoutubeErrorKind::BotCheck ||
                          reason_kind == YoutubeErrorKind::NotAvailable)
                             ? reason_kind
                             : YoutubeErrorKind::NotAvailable;
    } else if (reason_kind == YoutubeErrorKind::BotCheck ||
               reason_kind == YoutubeErrorKind::NeedsAccount) {
        out.error_kind = reason_kind;
    } else if (any_audio_cipher) {
        out.error_kind = YoutubeErrorKind::Cipher;
    } else if (any_audio) {
        out.error_kind = YoutubeErrorKind::Other;
    } else if (contains_any(upper_status, { L"live_stream_offline" })) {
        out.error_kind = YoutubeErrorKind::NotAvailable;
    } else {
        out.error_kind = YoutubeErrorKind::Cipher;
    }
    return false;
}

const wchar_t* youtube_source_name(YoutubeSource source)
{
    switch (source) {
    case YoutubeSource::VisionOs:
        return L"visionos";
    case YoutubeSource::YtDlp:
        return L"ytdlp";
    case YoutubeSource::Sabr:
        return L"sabr";
    }
    return L"?";
}

uint64_t youtube_refusal_cooldown_sec(YoutubeErrorKind kind)
{
    switch (kind) {
    case YoutubeErrorKind::BotCheck:
        return 300;
    case YoutubeErrorKind::Network:
        return 120;
    case YoutubeErrorKind::NeedsAccount:
        return 3600;
    case YoutubeErrorKind::NotAvailable:
        return 86400;
    case YoutubeErrorKind::Cipher:
        return 3600;
    default:
        return 0;
    }
}

void YoutubeRefusalMemory::mark_refused(const std::wstring& video_id, YoutubeSource source,
                                        YoutubeErrorKind kind, uint64_t now_sec)
{
    const uint64_t cooldown = youtube_refusal_cooldown_sec(kind);
    if (video_id.empty() || cooldown == 0)
        return;
    const std::wstring key = video_id + L"|" + youtube_source_name(source);
    const uint64_t until = now_sec + cooldown;
    for (Entry& e : entries_) {
        if (e.key == key) {
            e.until = until;
            e.kind = kind;
            return;
        }
    }
    constexpr size_t kMaxEntries = 256;
    if (entries_.size() >= kMaxEntries) {
        prune(now_sec);
        if (entries_.size() >= kMaxEntries)
            entries_.erase(entries_.begin());
    }
    entries_.push_back(Entry{ key, until, kind });
}

bool YoutubeRefusalMemory::is_cooling(const std::wstring& video_id, YoutubeSource source,
                                      uint64_t now_sec) const
{
    const std::wstring key = video_id + L"|" + youtube_source_name(source);
    for (const Entry& e : entries_) {
        if (e.key == key)
            return e.until > now_sec;
    }
    return false;
}

YoutubeErrorKind YoutubeRefusalMemory::last_kind(const std::wstring& video_id, YoutubeSource source,
                                                 uint64_t now_sec) const
{
    const std::wstring key = video_id + L"|" + youtube_source_name(source);
    for (const Entry& e : entries_) {
        if (e.key == key)
            return e.until > now_sec ? e.kind : YoutubeErrorKind::None;
    }
    return YoutubeErrorKind::None;
}

void YoutubeRefusalMemory::clear_video(const std::wstring& video_id)
{
    if (video_id.empty())
        return;
    const std::wstring prefix = video_id + L"|";
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&prefix](const Entry& e) {
                                      return e.key.compare(0, prefix.size(), prefix) == 0;
                                  }),
                   entries_.end());
}

void YoutubeRefusalMemory::prune(uint64_t now_sec)
{
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [now_sec](const Entry& e) { return e.until <= now_sec; }),
                   entries_.end());
}

void YoutubeRefusalMemory::clear()
{
    entries_.clear();
}

const std::vector<std::wstring>& youtube_cache_extensions()
{
    static const std::vector<std::wstring> kExtensions = {
        L".opus", L".m4a", L".webm", L".mp4",
    };
    return kExtensions;
}

std::wstring youtube_ytdlp_resolve_format_selector()
{
    return L"251/140/bestaudio[acodec=opus]/bestaudio[ext=m4a]/bestaudio";
}

std::wstring youtube_ytdlp_download_format_selector(bool opus_cache_safe)
{
    if (opus_cache_safe)
        return youtube_ytdlp_resolve_format_selector();
    return L"140/bestaudio[ext=m4a]/bestaudio[ext=mp4]";
}

std::vector<std::wstring> youtube_ytdlp_download_extra_args(
    bool opus_cache_safe, const std::wstring& ffmpeg_location)
{
    if (!opus_cache_safe)
        return {};
    std::vector<std::wstring> args = { L"--remux-video", L"opus" };
    if (!ffmpeg_location.empty()) {
        args.push_back(L"--ffmpeg-location");
        args.push_back(ffmpeg_location);
    }
    return args;
}

bool youtube_visionos_should_retry(YoutubeErrorKind kind,
                                   const std::wstring& playability_status)
{
    if (kind == YoutubeErrorKind::BotCheck || kind == YoutubeErrorKind::Network)
        return true;
    const std::wstring status = lower_ascii_copy(playability_status);
    return status == L"login_required" || status == L"unplayable";
}

bool youtube_native_botcheck_refusal(YoutubeErrorKind kind)
{
    return kind == YoutubeErrorKind::BotCheck || kind == YoutubeErrorKind::Network;
}

bool youtube_ytdlp_should_retry_alt_clients(YoutubeErrorKind native_kind,
                                            YoutubeErrorKind first_kind, bool cancelled)
{
    if (cancelled || !youtube_native_botcheck_refusal(native_kind))
        return false;
    return first_kind == YoutubeErrorKind::BotCheck ||
           first_kind == YoutubeErrorKind::Network ||
           first_kind == YoutubeErrorKind::Other;
}

std::vector<std::wstring> youtube_ytdlp_extractor_args(const std::wstring& player_clients)
{
    const std::wstring clients =
        player_clients.empty() ? std::wstring(kYtDlpPlayerClients) : player_clients;
    return { L"--extractor-args", L"youtube:player_client=" + clients };
}

std::vector<std::wstring> youtube_js_runtime_args(
    const std::vector<std::wstring>& available_runtimes)
{
    std::vector<std::wstring> args;
    for (const std::wstring& runtime : available_runtimes) {
        if (runtime != L"node" && runtime != L"deno" && runtime != L"quickjs")
            continue;
        args.push_back(L"--js-runtimes");
        args.push_back(runtime);
    }
    return args;
}

bool ytdlp_needs_refresh(uint64_t mtime_sec, uint64_t now_sec)
{
    if (mtime_sec == 0)
        return true;
    if (now_sec <= mtime_sec)
        return false;
    return now_sec - mtime_sec > kYtDlpMaxAgeSec;
}

bool verify_sha256_in_sums(const std::wstring& sums_text, const std::wstring& file_name,
                           const std::wstring& actual_hex)
{
    if (file_name.empty() || actual_hex.size() != 64)
        return false;
    std::wstring actual = lower_ascii_copy(actual_hex);
    size_t pos = 0;
    while (pos <= sums_text.size()) {
        const size_t eol = sums_text.find(L'\n', pos);
        std::wstring line = sums_text.substr(
            pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? sums_text.size() + 1 : eol + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ' || line.back() == L'\t'))
            line.pop_back();
        if (line.empty())
            continue;
        const size_t sp = line.find_first_of(L" \t");
        if (sp == std::wstring::npos)
            continue;
        std::wstring hash = lower_ascii_copy(line.substr(0, sp));
        size_t name_at = sp;
        while (name_at < line.size() && (line[name_at] == L' ' || line[name_at] == L'\t'))
            ++name_at;
        if (name_at < line.size() && line[name_at] == L'*')
            ++name_at;
        std::wstring name = line.substr(name_at);
        const size_t slash = name.find_last_of(L"/\\");
        if (slash != std::wstring::npos)
            name = name.substr(slash + 1);
        if (name == file_name && hash == actual)
            return true;
    }
    return false;
}

YoutubePrefetchDecision decide_youtube_next_prefetch(const YoutubePrefetchInput& in)
{
    YoutubePrefetchDecision out;
    if (in.radio_active || !in.player_playing)
        return out;
    if (!in.current_is_youtube || !in.has_next || !in.next_is_youtube)
        return out;
    if (in.next_id.empty() || in.next_id == in.current_id || in.repeat_one)
        return out;
    if (in.next_cached)
        return out;
    if (!in.current_settled) {
        // Never start a prefetch resolve/download while the current track is
        // still resolving or downloading: both jobs are single-flight and
        // starting another would cancel the current one.
        out.video_id = in.next_id;
        return out;
    }
    out.video_id = in.next_id;
    out.resolve_stream = !in.next_resolve_inflight && !in.next_resolve_attempted;
    // Background cache download only when the single download job is idle
    // (bounded: one job, one target).
    out.start_download =
        !in.any_download_active &&
        (out.resolve_stream || in.next_resolve_attempted || in.next_resolve_inflight);
    return out;
}
