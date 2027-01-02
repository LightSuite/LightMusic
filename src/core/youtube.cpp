#include "youtube.h"

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "text_fold.h"
#include "utf8.h"

namespace {

std::wstring trim_ws(const std::wstring& value)
{
    const size_t first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return std::wstring();
    const size_t last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::wstring lower_ascii(std::wstring value)
{
    for (wchar_t& c : value) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return value;
}

bool starts_with(const std::wstring& text, const wchar_t* prefix)
{
    const size_t n = wcslen(prefix);
    return text.size() >= n && text.compare(0, n, prefix) == 0;
}

bool ends_with(const std::wstring& text, const wchar_t* suffix)
{
    const size_t n = wcslen(suffix);
    return text.size() >= n && text.compare(text.size() - n, n, suffix) == 0;
}

bool valid_video_id(const std::wstring& id)
{
    if (id.size() < 6 || id.size() > 24)
        return false;
    for (wchar_t c : id) {
        const bool ok = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                        (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
        if (!ok)
            return false;
    }
    return true;
}

bool valid_list_id(const std::wstring& id)
{
    if (id.size() < 2 || id.size() > 128)
        return false;
    for (wchar_t c : id) {
        const bool ok = (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
                        (c >= L'0' && c <= L'9') || c == L'-' || c == L'_';
        if (!ok)
            return false;
    }
    return true;
}

bool is_youtube_host(const std::wstring& host)
{
    return host == L"youtube.com" || host == L"youtu.be" || ends_with(host, L".youtube.com") ||
           ends_with(host, L".youtu.be");
}

std::wstring query_param(const std::wstring& query, const wchar_t* key)
{
    const std::wstring want = lower_ascii(key);
    size_t pos = 0;
    while (pos <= query.size()) {
        size_t amp = query.find(L'&', pos);
        const std::wstring pair =
            query.substr(pos, amp == std::wstring::npos ? std::wstring::npos : amp - pos);
        const size_t eq = pair.find(L'=');
        if (eq != std::wstring::npos) {
            const std::wstring name = lower_ascii(pair.substr(0, eq));
            if (name == want)
                return pair.substr(eq + 1);
        }
        if (amp == std::wstring::npos)
            break;
        pos = amp + 1;
    }
    return std::wstring();
}

std::wstring sanitize_field(const std::wstring& value)
{
    std::wstring out;
    out.reserve(value.size());
    bool pending_space = false;
    for (wchar_t ch : value) {
        if (ch == L'\t' || ch == L'\r' || ch == L'\n') {
            pending_space = true;
            continue;
        }
        if (pending_space && !out.empty())
            out.push_back(L' ');
        pending_space = false;
        out.push_back(ch);
    }
    return trim_ws(out);
}

std::wstring format_duration(double seconds)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.2f", seconds);
    return buf;
}

int hex_digit(wchar_t c)
{
    if (c >= L'0' && c <= L'9')
        return c - L'0';
    if (c >= L'a' && c <= L'f')
        return c - L'a' + 10;
    if (c >= L'A' && c <= L'F')
        return c - L'A' + 10;
    return -1;
}

// yt-dlp fields printed with %()j are JSON strings with ASCII-only escapes
// (works around Python's locale stdout encoding on Windows).
std::wstring decode_json_field(const std::wstring& raw)
{
    const std::wstring value = trim_ws(raw);
    if (value.size() < 2 || value.front() != L'"' || value.back() != L'"')
        return sanitize_field(value);
    std::wstring out;
    out.reserve(value.size());
    const size_t end = value.size() - 1;
    auto read_u16 = [&](size_t at, uint32_t& code) -> bool {
        if (at + 4 > end)
            return false;
        uint32_t result = 0;
        for (size_t k = 0; k < 4; ++k) {
            const int digit = hex_digit(value[at + k]);
            if (digit < 0)
                return false;
            result = (result << 4) | static_cast<uint32_t>(digit);
        }
        code = result;
        return true;
    };
    for (size_t i = 1; i < end; ++i) {
        const wchar_t c = value[i];
        if (c != L'\\') {
            out.push_back(c);
            continue;
        }
        if (i + 1 >= end)
            break;
        const wchar_t esc = value[++i];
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
            uint32_t code = 0;
            if (!read_u16(i + 1, code)) {
                out.push_back(L'u');
                break;
            }
            i += 4;
            if (code >= 0xD800 && code <= 0xDBFF && i + 6 < end && value[i + 1] == L'\\' &&
                value[i + 2] == L'u') {
                uint32_t low = 0;
                if (read_u16(i + 3, low) && low >= 0xDC00 && low <= 0xDFFF) {
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    i += 6;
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
    return sanitize_field(out);
}

} // namespace

YouTubeUrlInfo parse_youtube_url(const std::wstring& input)
{
    YouTubeUrlInfo info;
    std::wstring text = trim_ws(input);
    if (text.empty())
        return info;

    const std::wstring lower = lower_ascii(text);
    size_t scheme_len = 0;
    if (starts_with(lower, L"https://"))
        scheme_len = 8;
    else if (starts_with(lower, L"http://"))
        scheme_len = 7;
    else if (starts_with(lower, L"youtube.com/") || starts_with(lower, L"www.youtube.com/") ||
             starts_with(lower, L"m.youtube.com/") || starts_with(lower, L"music.youtube.com/") ||
             starts_with(lower, L"youtu.be/") || starts_with(lower, L"www.youtu.be/"))
        text = L"https://" + text;
    else
        return info;

    if (scheme_len == 0) {
        scheme_len = text.size() >= 8 && lower_ascii(text.substr(0, 8)) == L"https://" ? 8 : 7;
    }

    std::wstring rest = text.substr(scheme_len);
    const size_t hash = rest.find(L'#');
    if (hash != std::wstring::npos)
        rest.resize(hash);

    const size_t auth_end = rest.find_first_of(L"/?");
    std::wstring host = rest.substr(0, auth_end);
    const size_t colon = host.find(L':');
    if (colon != std::wstring::npos)
        host.resize(colon);
    host = lower_ascii(host);
    if (!is_youtube_host(host))
        return info;
    if (rest.size() <= host.size() && auth_end == std::wstring::npos) {
        // Bare host without a path/query.
    }

    std::wstring tail = auth_end == std::wstring::npos ? std::wstring() : rest.substr(auth_end);
    std::wstring path = tail;
    std::wstring query;
    const size_t qmark = tail.find(L'?');
    if (qmark != std::wstring::npos) {
        path = tail.substr(0, qmark);
        query = tail.substr(qmark + 1);
    }
    const std::wstring path_lower = lower_ascii(path);

    std::wstring video_id;
    std::wstring list_id = query_param(query, L"list");
    if (!valid_list_id(list_id))
        list_id.clear();

    if (host == L"youtu.be" || ends_with(host, L".youtu.be")) {
        size_t start = 0;
        while (start < path.size() && path[start] == L'/')
            ++start;
        const size_t slash = path.find(L'/', start);
        video_id = path.substr(start, slash == std::wstring::npos ? std::wstring::npos : slash - start);
        if (!valid_video_id(video_id))
            video_id.clear();
    } else {
        const std::wstring v = query_param(query, L"v");
        if (valid_video_id(v))
            video_id = v;
        if (video_id.empty()) {
            static const wchar_t* const kIdPrefixes[] = { L"/shorts/", L"/live/", L"/embed/" };
            for (const wchar_t* prefix : kIdPrefixes) {
                if (!starts_with(path_lower, prefix))
                    continue;
                const size_t start = wcslen(prefix);
                const size_t slash = path.find(L'/', start);
                const std::wstring candidate =
                    path.substr(start, slash == std::wstring::npos ? std::wstring::npos : slash - start);
                if (valid_video_id(candidate))
                    video_id = candidate;
                break;
            }
        }
        // Only /playlist URLs (or a bare list= when no video is present) are
        // treated as playlists unless a watch URL carries a real playlist id.
        if (path_lower == L"/playlist" && !valid_list_id(list_id))
            list_id.clear();
    }

    const bool is_mix = list_id.size() >= 2 && list_id[0] == L'R' && list_id[1] == L'D';
    if (!video_id.empty()) {
        if (!list_id.empty() && !is_mix) {
            info.valid = true;
            info.is_playlist = true;
            info.id = list_id;
            info.playlist_id = list_id;
            info.canonical_url = L"https://www.youtube.com/playlist?list=" + list_id;
            return info;
        }
        info.valid = true;
        info.is_playlist = false;
        info.id = video_id;
        info.playlist_id = L"v_" + video_id;
        info.canonical_url = L"https://www.youtube.com/watch?v=" + video_id;
        return info;
    }
    if (!list_id.empty()) {
        info.valid = true;
        info.is_playlist = true;
        info.id = list_id;
        info.playlist_id = list_id;
        info.canonical_url = L"https://www.youtube.com/playlist?list=" + list_id;
    }
    return info;
}

bool is_youtube_track_path(const std::wstring& path)
{
    return starts_with(path, kYouTubeTrackPrefix);
}

std::wstring youtube_track_path(const std::wstring& video_id)
{
    return std::wstring(kYouTubeTrackPrefix) + video_id;
}

std::wstring youtube_video_id_from_path(const std::wstring& path)
{
    if (!is_youtube_track_path(path))
        return std::wstring();
    return path.substr(wcslen(kYouTubeTrackPrefix));
}

std::wstring youtube_watch_url(const std::wstring& video_id)
{
    return L"https://www.youtube.com/watch?v=" + video_id;
}

std::wstring youtube_mix_url(const std::wstring& video_id)
{
    if (!valid_video_id(video_id))
        return std::wstring();
    // Watch URL carrying the RD mix: the playlist-only RD URL is rejected by
    // yt-dlp ("This playlist type is unviewable"), this form resolves.
    return L"https://www.youtube.com/watch?v=" + video_id + L"&list=RD" + video_id;
}

namespace {

std::wstring strip_bracket_segments(const std::wstring& text)
{
    std::wstring out;
    out.reserve(text.size());
    wchar_t closer = 0;
    int depth = 0;
    for (wchar_t c : text) {
        if (depth == 0) {
            if (c == L'(') {
                closer = L')';
                depth = 1;
            } else if (c == L'[') {
                closer = L']';
                depth = 1;
            } else if (c == L'{') {
                closer = L'}';
                depth = 1;
            } else {
                out.push_back(c);
            }
            continue;
        }
        if (c == L'(' || c == L'[' || c == L'{') {
            ++depth;
        } else if (c == closer) {
            if (--depth == 0)
                closer = 0;
        }
    }
    return out;
}

std::wstring normalize_title_key(const std::wstring& title)
{
    const std::wstring folded = text_fold_key(strip_bracket_segments(trim_ws(title)));
    std::wstring key;
    key.reserve(folded.size());
    for (wchar_t c : folded) {
        if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c >= 0x80)
            key.push_back(c);
    }
    return key;
}

std::vector<YouTubeEntry> select_diverse_entries(
    const std::vector<const YouTubeEntry*>& ordered,
    const std::unordered_set<std::wstring>& excluded_video_ids,
    const std::unordered_set<std::wstring>& excluded_song_keys, size_t limit,
    size_t max_per_artist, int seed_year, int subgenre_pct)
{
    std::vector<YouTubeEntry> result;
    if (limit == 0)
        return result;
    std::vector<const YouTubeEntry*> candidates;
    candidates.reserve(ordered.size());
    std::unordered_set<std::wstring> candidate_ids;
    for (const YouTubeEntry* entry : ordered) {
        if (!entry || entry->id.empty() || excluded_video_ids.count(entry->id))
            continue;
        if (!candidate_ids.insert(entry->id).second)
            continue;
        candidates.push_back(entry);
    }
    if (candidates.empty())
        return result;
    // The radio's top rows carry the seed's era; use their median year when
    // the caller did not resolve the exact seed year.
    std::vector<int> sample;
    sample.reserve(10);
    for (const YouTubeEntry* entry : candidates) {
        if (entry->year >= 1900 && entry->year <= 2099) {
            sample.push_back(entry->year);
            if (sample.size() >= 10)
                break;
        }
    }
    int target_year = 0;
    if (seed_year >= 1900 && seed_year <= 2099) {
        target_year = seed_year;
    } else if (sample.size() >= 3) {
        std::sort(sample.begin(), sample.end());
        target_year = sample[sample.size() / 2];
    }
    auto pick_ordered = [&](const std::vector<const YouTubeEntry*>& pool) {
        std::vector<YouTubeEntry> picked;
        std::unordered_set<std::wstring> seen_songs;
        std::unordered_map<std::wstring, size_t> per_artist;
        std::unordered_set<const YouTubeEntry*> accepted;
        // First pass honors the per-artist cap; the second fills remaining
        // room when the candidate pool has no other artists, never repeating.
        for (int pass = 0; pass < 2 && picked.size() < limit; ++pass) {
            for (const YouTubeEntry* entry : pool) {
                if (picked.size() >= limit)
                    break;
                if (accepted.count(entry))
                    continue;
                const std::wstring artist = youtube_artist_key(entry->channel);
                const std::wstring song = youtube_song_key(entry->channel, entry->title);
                if (!song.empty() &&
                    (excluded_song_keys.count(song) || seen_songs.count(song)))
                    continue;
                if (pass == 0 && max_per_artist > 0 && !artist.empty()) {
                    const auto it = per_artist.find(artist);
                    if (it != per_artist.end() && it->second >= max_per_artist)
                        continue;
                }
                accepted.insert(entry);
                if (!song.empty())
                    seen_songs.insert(song);
                if (!artist.empty())
                    ++per_artist[artist];
                picked.push_back(*entry);
            }
        }
        return picked;
    };
    // Default mode (subgenre_pct < 0): the approved era-aware selector —
    // scan ordered YTM candidates in a tight era lane (±7, then ±11, then all)
    // before applying the artist cap/song dedupe.
    if (subgenre_pct < 0) {
        if (target_year == 0)
            return pick_ordered(candidates);
        const size_t min_ok = std::min<size_t>(limit, 20);
        for (int window : { 7, 11, 0 }) {
            std::vector<const YouTubeEntry*> lane;
            lane.reserve(candidates.size());
            for (const YouTubeEntry* entry : candidates) {
                const bool known = entry->year >= 1900 && entry->year <= 2099;
                if (window == 0 || !known) {
                    lane.push_back(entry);
                    continue;
                }
                int diff = entry->year - target_year;
                if (diff < 0)
                    diff = -diff;
                if (diff <= window)
                    lane.push_back(entry);
            }
            std::vector<YouTubeEntry> picked = pick_ordered(lane);
            if (window == 0 || picked.size() >= min_ok)
                return picked;
        }
        return result;
    }
    // Custom soft blend (0..100% subgenre, remainder era): subgenre affinity
    // comes from YouTube's own radio rank (earlier = closer), era from
    // distance to the seed year; era never hard-excludes other decades.
    const int clamped_pct = std::clamp(subgenre_pct, 0, 100);
    const double sub_w = static_cast<double>(clamped_pct) / 100.0;
    const double era_w = 1.0 - sub_w;
    const size_t n = candidates.size();
    struct Scored {
        double score = 0.0;
        size_t index = 0;
    };
    std::vector<Scored> scored;
    scored.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const YouTubeEntry* entry = candidates[i];
        const double rank_score = n > 1 ? 1.0 - static_cast<double>(i) / (n - 1) : 1.0;
        double era_score = 0.5;
        if (target_year != 0 && entry->year >= 1900 && entry->year <= 2099) {
            int diff = entry->year - target_year;
            if (diff < 0)
                diff = -diff;
            era_score = 1.0 - static_cast<double>(diff) / 25.0;
            if (era_score < 0.0)
                era_score = 0.0;
        }
        scored.push_back(Scored{ sub_w * rank_score + era_w * era_score, i });
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        return a.score > b.score;
    });
    std::vector<const YouTubeEntry*> ordered_pool;
    ordered_pool.reserve(scored.size());
    for (const Scored& item : scored)
        ordered_pool.push_back(candidates[item.index]);
    return pick_ordered(ordered_pool);
}

} // namespace

std::wstring youtube_artist_key(const std::wstring& channel)
{
    std::wstring folded = text_fold_key(trim_ws(channel));
    while (!folded.empty() && folded.back() == L' ')
        folded.pop_back();
    const std::wstring topic = L" - topic";
    if (folded.size() > topic.size() &&
        folded.compare(folded.size() - topic.size(), topic.size(), topic) == 0) {
        folded.erase(folded.size() - topic.size());
        while (!folded.empty() && folded.back() == L' ')
            folded.pop_back();
    }
    if (folded.size() > 4 && folded.compare(folded.size() - 4, 4, L"vevo") == 0)
        folded.erase(folded.size() - 4);
    while (!folded.empty() && folded.back() == L' ')
        folded.pop_back();
    if (folded == L"na" || folded == L"unknown")
        return std::wstring();
    return folded;
}

std::wstring youtube_song_key(const std::wstring& artist, const std::wstring& title)
{
    const std::wstring title_key = normalize_title_key(title);
    if (title_key.empty())
        return std::wstring();
    const std::wstring artist_key = youtube_artist_key(artist);
    if (artist_key.empty())
        return title_key;
    return artist_key + L"\x1f" + title_key;
}

std::vector<YouTubeEntry> youtube_interleave_listings(
    const std::vector<std::vector<YouTubeEntry>>& seed_listings)
{
    std::vector<YouTubeEntry> result;
    size_t total = 0;
    for (const std::vector<YouTubeEntry>& listing : seed_listings)
        total += listing.size();
    result.reserve(total);
    size_t position = 0;
    bool progressed = true;
    while (progressed) {
        progressed = false;
        for (const std::vector<YouTubeEntry>& listing : seed_listings) {
            if (position >= listing.size())
                continue;
            progressed = true;
            result.push_back(listing[position]);
        }
        ++position;
    }
    return result;
}

std::vector<YouTubeEntry> autoplay_continuation_entries(
    const std::vector<YouTubeEntry>& entries,
    const std::unordered_set<std::wstring>& excluded_video_ids, size_t limit,
    size_t max_per_artist,
    const std::unordered_set<std::wstring>& excluded_song_keys, int seed_year,
    int subgenre_pct)
{
    std::vector<const YouTubeEntry*> ordered;
    ordered.reserve(entries.size());
    for (const YouTubeEntry& entry : entries)
        ordered.push_back(&entry);
    return select_diverse_entries(ordered, excluded_video_ids, excluded_song_keys, limit,
                                  max_per_artist, seed_year, subgenre_pct);
}

std::vector<YouTubeEntry> youtube_home_entries(
    const std::vector<std::vector<YouTubeEntry>>& seed_listings,
    const std::unordered_set<std::wstring>& excluded_video_ids, size_t limit,
    size_t max_per_artist,
    const std::unordered_set<std::wstring>& excluded_song_keys, int seed_year,
    int subgenre_pct)
{
    const std::vector<YouTubeEntry> interleaved =
        youtube_interleave_listings(seed_listings);
    std::vector<const YouTubeEntry*> ordered;
    ordered.reserve(interleaved.size());
    for (const YouTubeEntry& entry : interleaved)
        ordered.push_back(&entry);
    return select_diverse_entries(ordered, excluded_video_ids, excluded_song_keys, limit,
                                  max_per_artist, seed_year, subgenre_pct);
}

bool is_youtube_playlist_thumb_path(const std::wstring& path)
{
    return starts_with(path, kYouTubePlaylistThumbPrefix);
}

std::wstring youtube_playlist_thumb_path(const std::wstring& playlist_id)
{
    return std::wstring(kYouTubePlaylistThumbPrefix) + playlist_id;
}

std::wstring youtube_playlist_id_from_thumb_path(const std::wstring& path)
{
    if (!is_youtube_playlist_thumb_path(path))
        return std::wstring();
    return path.substr(wcslen(kYouTubePlaylistThumbPrefix));
}

bool is_youtube_artwork_path(const std::wstring& path)
{
    return is_youtube_track_path(path) || is_youtube_playlist_thumb_path(path);
}

std::wstring youtube_thumbnail_url(const std::wstring& video_id, const std::wstring& name)
{
    if (!valid_video_id(video_id))
        return std::wstring();
    static const wchar_t* const kNames[] = { L"maxresdefault", L"sddefault", L"hqdefault",
                                             L"mqdefault", L"default" };
    for (const wchar_t* known : kNames) {
        if (name == known)
            return L"https://i.ytimg.com/vi/" + video_id + L"/" + name + L".jpg";
    }
    return std::wstring();
}

std::vector<std::wstring> youtube_thumbnail_candidates(int edge_px)
{
    if (edge_px > 160)
        return { L"maxresdefault", L"sddefault", L"hqdefault", L"mqdefault" };
    return { L"mqdefault", L"hqdefault" };
}

bool jpeg_dimensions(const std::vector<uint8_t>& bytes, int& width_out, int& height_out)
{
    width_out = 0;
    height_out = 0;
    if (bytes.size() < 4 || bytes[0] != 0xFF || bytes[1] != 0xD8)
        return false;
    size_t pos = 2;
    while (pos + 4 <= bytes.size()) {
        if (bytes[pos] != 0xFF)
            return false;
        uint8_t marker = bytes[pos + 1];
        // Skip padding 0xFF bytes before the marker id.
        while (marker == 0xFF && pos + 2 < bytes.size()) {
            ++pos;
            marker = bytes[pos + 1];
        }
        if (marker == 0xD9 || marker == 0xDA) // EOI / SOS: no SOF found
            return false;
        const size_t seg_len =
            (static_cast<size_t>(bytes[pos + 2]) << 8) | bytes[pos + 3];
        if (seg_len < 2)
            return false;
        const bool is_sof = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 &&
                            marker != 0xC8 && marker != 0xCC;
        if (is_sof) {
            if (seg_len < 7 || pos + 2 + seg_len > bytes.size())
                return false;
            height_out = static_cast<int>((bytes[pos + 5] << 8) | bytes[pos + 6]);
            width_out = static_cast<int>((bytes[pos + 7] << 8) | bytes[pos + 8]);
            return width_out > 0 && height_out > 0;
        }
        if (pos + 2 + seg_len > bytes.size())
            return false;
        pos += 2 + seg_len;
    }
    return false;
}

bool youtube_thumbnail_acceptable(const std::wstring& name, int width, int height)
{
    if (width <= 0 || height <= 0)
        return false;
    // Missing sizes come back as a valid 120x90 grey JPEG (sometimes with a
    // real HTTP 200, sometimes 404); never accept it except for "default",
    // whose real size is exactly that.
    if (width <= 120 && height <= 90)
        return name == L"default";
    int min_width = 240;
    if (name == L"maxresdefault")
        min_width = 640;
    else if (name == L"sddefault")
        min_width = 480;
    else if (name == L"hqdefault")
        min_width = 320;
    return width >= min_width;
}

std::wstring youtube_playlist_cover_url(const std::wstring& playlist_id)
{
    if (playlist_id.size() < 4 || playlist_id.compare(0, 4, L"OLAK") != 0 ||
        !valid_list_id(playlist_id))
        return std::wstring();
    return L"https://i9.ytimg.com/s_p/" + playlist_id + L"/maxresdefault.jpg";
}

bool is_youtube_local_playlist_id(const std::wstring& id)
{
    return starts_with(id, kYouTubeLocalPlaylistPrefix);
}

bool is_default_youtube_playlist_id(const std::wstring& id)
{
    const std::wstring prefix = std::wstring(kYouTubeLocalPlaylistPrefix) + L"mtv";
    if (!starts_with(id, prefix.c_str()) || id.size() != prefix.size() + 4)
        return false;
    const std::wstring year = id.substr(prefix.size());
    if (year.find_first_not_of(L"0123456789") != std::wstring::npos)
        return false;
    const int parsed = std::stoi(year);
    return parsed >= 2000 && parsed <= 2005;
}

bool is_tatw_playlist_id(const std::wstring& id)
{
    return starts_with(id, (std::wstring(kYouTubeLocalPlaylistPrefix) + L"tatw").c_str());
}

bool is_numetal_playlist_id(const std::wstring& id)
{
    // Recommended NU METAL playlists embedded in resources\default_playlists.txt.
    static const wchar_t* const kNumetalPlaylists[] = {
        L"PLPwcQHNSUbNw",
        L"PLKSw3UOr_iQdvbt8pejvvfxOLj1ssq3lH",
        L"PLBNTR5hzaTMb2qe4r4VHd-RT6JLd576KQ",
        L"PL4aJXALWOT_s3rFnwC1nB7Q5TFquCPAr3",
        L"PLBup0GP6c5awyjTwiPJGh2geXcM7NWSoY",
        L"PLWqoFnq2SBBWwoqZkOCGA6byxArcHbUDI",
        L"PLcNnWb-FmHqtf5CYL50I8WV4SqlBoaZnX",
        L"PL11bOJGTrscPE1Ot1u6ixgs8PdnF9TiPN",
        L"PLZZCp_OgVD60",
        L"PLWZ1UDW1ir0k",
    };
    for (const wchar_t* known : kNumetalPlaylists) {
        if (id == known)
            return true;
    }
    return false;
}

namespace {

bool id_in_list(const std::wstring& id, const wchar_t* const* list, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        if (id == list[i])
            return true;
    }
    return false;
}

} // namespace

bool is_pop_playlist_id(const std::wstring& id)
{
    static const wchar_t* const kPopPlaylists[] = {
        L"PL_34_m4eTlaOrcFRHD9mG4zUilcXQS8uB",
        L"PLmXxqSJJq-yUvMWKuZQAB_8yxnjZaOZUp",
        L"PLeDakahyfrO8XW1gHVps0SnBDKh6CNSIO",
        L"PLGBuKfnErZlAH3yaYBpIXra0HxFGEJKsB",
        L"PLGBuKfnErZlAJvz_MjNOUBNbYqLcnXZLr",
        L"PLtfCRCix_2YjI631_DI1roWksMf3wG5lb",
        L"PL9tY0BWXOZFu4vlBOzIOmvT6wjYb2jNiV",
        L"PLh9YLVVv7T2Qj2CJlwahQQR6PxnP8bNz3",
        L"PLGBuKfnErZlBPtE7z4T4n32gd04BGEh2x",
        L"PLGBuKfnErZlB3AThAEKz8_3kbYTocgfbB",
    };
    return id_in_list(id, kPopPlaylists,
                      sizeof(kPopPlaylists) / sizeof(kPopPlaylists[0]));
}

bool is_dnb_playlist_id(const std::wstring& id)
{
    static const wchar_t* const kDnbPlaylists[] = {
        L"PLAEfXHuNOsEZ4jJbvF40VQhDHbXyMbtnM",
        L"PLAEfXHuNOsEaRu0IaaAuBOR-CNAPpE1jW",
        L"PLAEfXHuNOsEaAtLy5ctreVJc-pupfC5To",
        L"PLAEfXHuNOsEZpzvr4-pwRzzbvOtHcleR6",
        L"PLxGQNM_MbRMie94dnzcvwDch7GZShZp9k",
        L"PL4Xg1ttnx4A_gju2i1P31lM-Wd0VPR24i",
        L"PL48458F2C653DBF31",
        L"PLzrBOFJBsL7T5q1tGZL_Oj5EJcEx3K1Bo",
        L"PL27F7D4466F168C7A",
        L"PL0rn5w6V9IyrHVkLDKxOWJNTnlve5St-F",
        L"PL49Q6PYs54ZOK_9RLu5LoXCliC-PHShnq",
        L"PLQf3_HBnLZDx4-tAMwBCMdTirrfofrHmN",
        L"PLh2jJzMKoegh1HAJEElxvry9ZvIvl0pZE",
        L"PLTXqM53SpC7jas_EXFCdPE3TD4qeIn3WU",
        L"PLIEeU_WHsjR3pdp5ClA9j_mcvsonRQNw_",
        L"PLAEfXHuNOsEYZWOt1if5q0GHmMoc1ICIk",
        L"PLaaN2AkhvhFt3ailEU2i7OEy42sQ9lL6_",
        L"PLRBp0Fe2GpgnzYdHtTCoBYPyIJG9_opMn",
        L"PLjxjZwOpvhKJQy0JeYLO52eHpgScprpnL",
        L"PLeO2B1Tsa95khmlEkzhWVojL4O7a5X0HN",
    };
    return id_in_list(id, kDnbPlaylists,
                      sizeof(kDnbPlaylists) / sizeof(kDnbPlaylists[0]));
}

bool is_liquid_playlist_id(const std::wstring& id)
{
    static const wchar_t* const kLiquidPlaylists[] = {
        L"PLAEfXHuNOsEZu0Y42QOQ_GN88aUglZ8vN",
        L"PLAEfXHuNOsEZ-D4ec-WlINedWHPu9MEcK",
        L"PLAEfXHuNOsEbD-aVA5ibWbrjRNXTF-Ptj",
        L"PLlrdZZWiirNRQH0UTJarehRM9fk7blgkT",
        L"PL_zU3GYuCWI-bMKYTOyujtERtH3rSzOWP",
        L"PLv20LmEFj7upihnPn1lh9-ba3SBJ1ozEE",
        L"PLtAElIfERBFs5x-5-bbz8y1shiILKLJQQ",
        L"PLGvA4wOcSYU6FCrELJBJnsnNIz-lldGoL",
        L"PLhUZK4ON2ODT9opTTwVwwJloTb5Z8UeSS",
        L"PL9T4NTwGeIzA3PZlHaKYuf52Ulp3qZOdt",
        L"PLFTsA85sZ9X_ciM8gjHgDmGO4rbbg_4RF",
        L"PLln_hF13x8nTnQIUPCxtalXjz48MwUmNJ",
        L"PLDPQs_EQ0EVxju5qpgiLHFo7H6ho22Wmb",
        L"PLhpePRfRoyUfNvbIamsfmsYuh6yWUJxYQ",
        L"PLFIOVqoHqV78XkpxggGkouVGRQ-55YoSR",
        L"PLDtrpWzf7BLni4kPDh9i7CS-aBRVCIrcd",
        L"PLhFYqqslb1Hox4Tb6Hz_424xOrDVabBkk",
        L"PLN0QPwEg3sJA6uhmGNaoHnkiHUB8nr-h6",
        L"PLATwrXLxUrPFqxR2jvyd_x1vsnBwRp2WV",
        L"PLiRVPTuEEcvEq3Krc2cY4XdlpdXq_vkK7",
    };
    return id_in_list(id, kLiquidPlaylists,
                      sizeof(kLiquidPlaylists) / sizeof(kLiquidPlaylists[0]));
}

bool is_curated_youtube_playlist_id(const std::wstring& id)
{
    return is_default_youtube_playlist_id(id) || is_tatw_playlist_id(id) ||
           is_numetal_playlist_id(id) || is_pop_playlist_id(id) ||
           is_dnb_playlist_id(id) || is_liquid_playlist_id(id) ||
           id == kYouTubeLegacyFavsPlaylistId || id == kYouTubeHomePlaylistId;
}

std::wstring next_local_youtube_playlist_id(const std::vector<YouTubePlaylist>& playlists)
{
    for (int n = 1; n < 1000000; ++n) {
        const std::wstring candidate = std::wstring(kYouTubeLocalPlaylistPrefix) + std::to_wstring(n);
        bool used = false;
        for (const YouTubePlaylist& playlist : playlists) {
            if (playlist.id == candidate) {
                used = true;
                break;
            }
        }
        if (!used)
            return candidate;
    }
    return std::wstring(kYouTubeLocalPlaylistPrefix) + L"overflow";
}

int add_youtube_entries(YouTubePlaylist& playlist, const std::vector<YouTubeEntry>& entries)
{
    std::unordered_set<std::wstring> seen;
    seen.reserve(playlist.entries.size() + entries.size());
    for (const YouTubeEntry& entry : playlist.entries) {
        if (!entry.id.empty())
            seen.insert(entry.id);
    }
    int added = 0;
    for (const YouTubeEntry& entry : entries) {
        if (entry.id.empty() || !seen.insert(entry.id).second)
            continue;
        playlist.entries.push_back(entry);
        ++added;
    }
    return added;
}

Track youtube_entry_to_track(const YouTubeEntry& entry, const std::wstring& playlist_title)
{
    Track track;
    track.path = youtube_track_path(entry.id);
    track.title = entry.title;
    track.artist = entry.channel;
    track.album = playlist_title;
    track.format_ext = L"m4a";
    track.duration_sec = entry.duration_sec;
    return track;
}

bool parse_youtube_listing(const std::wstring& output, std::wstring& title_out,
                           std::vector<YouTubeEntry>& entries_out)
{
    title_out.clear();
    entries_out.clear();
    std::unordered_set<std::wstring> seen;
    size_t pos = 0;
    while (pos < output.size()) {
        size_t eol = output.find(L'\n', pos);
        std::wstring line =
            output.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? output.size() : eol + 1;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        if (line.empty())
            continue;
        if (starts_with(line, L"P\t")) {
            const std::wstring title = decode_json_field(line.substr(2));
            if (!title.empty())
                title_out = title;
            continue;
        }
        if (!starts_with(line, L"E\t"))
            continue;
        std::wstring rest = line.substr(2);
        std::vector<std::wstring> fields;
        for (int i = 0; i < 3; ++i) {
            const size_t tab = rest.find(L'\t');
            if (tab == std::wstring::npos) {
                fields.push_back(rest);
                rest.clear();
                break;
            }
            fields.push_back(rest.substr(0, tab));
            rest = rest.substr(tab + 1);
        }
        fields.push_back(rest);
        if (fields.size() < 4)
            continue;
        YouTubeEntry entry;
        entry.id = trim_ws(fields[0]);
        if (!valid_video_id(entry.id) || !seen.insert(entry.id).second)
            continue;
        entry.title = decode_json_field(fields[1]);
        entry.channel = decode_json_field(fields[2]);
        if (entry.title.empty() || entry.title == L"NA" || entry.title == L"[Deleted video]" ||
            entry.title == L"[Private video]")
            continue;
        if (entry.channel == L"NA")
            entry.channel.clear();
        const std::wstring dur = trim_ws(fields[3]);
        if (!dur.empty() && dur != L"NA" && dur != L"None") {
            wchar_t* end = nullptr;
            const double parsed = wcstod(dur.c_str(), &end);
            if (end && end != dur.c_str() && std::isfinite(parsed) && parsed > 0.0)
                entry.duration_sec = parsed;
        }
        // Optional trailing extractor_key (song search prints it last):
        // flat search mixes playlist entries into song results, and short
        // playlist IDs pass valid_video_id; they are not playable songs.
        const size_t key_tab = fields[3].rfind(L'\t');
        if (key_tab != std::wstring::npos) {
            const std::wstring key = trim_ws(fields[3].substr(key_tab + 1));
            if (!key.empty() && key != L"NA" && key != L"Youtube")
                continue;
        }
        entries_out.push_back(std::move(entry));
        if (entries_out.size() >= 10000)
            break;
    }
    if (title_out.empty()) {
        if (!entries_out.empty())
            title_out = entries_out.front().title;
        else
            title_out = L"YouTube";
    }
    return !entries_out.empty();
}

std::string serialize_youtube_playlists(const std::vector<YouTubePlaylist>& playlists)
{
    std::string out = "LMYOUTUBE 1\n";
    for (const YouTubePlaylist& playlist : playlists) {
        if (playlist.id.empty() || playlist.url.empty())
            continue;
        out += "P\t";
        out += wide_to_utf8(sanitize_field(playlist.id));
        out += "\t";
        out += wide_to_utf8(sanitize_field(playlist.url));
        out += "\t";
        out += wide_to_utf8(sanitize_field(playlist.title));
        out += "\n";
        for (const YouTubeEntry& entry : playlist.entries) {
            if (entry.id.empty())
                continue;
            out += "E\t";
            out += wide_to_utf8(sanitize_field(entry.id));
            out += "\t";
            out += wide_to_utf8(sanitize_field(entry.title));
            out += "\t";
            out += wide_to_utf8(sanitize_field(entry.channel));
            out += "\t";
            out += wide_to_utf8(format_duration(entry.duration_sec));
            out += "\n";
        }
    }
    return out;
}

namespace {

std::wstring encode_url_component(const std::wstring& query)
{
    const std::string utf8 = wide_to_utf8(trim_ws(query));
    std::string encoded;
    encoded.reserve(utf8.size() * 3);
    for (unsigned char byte : utf8) {
        const bool unreserved = (byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
                                (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' ||
                                byte == '.' || byte == '~';
        if (unreserved) {
            encoded.push_back(static_cast<char>(byte));
            continue;
        }
        static const char* kHex = "0123456789ABCDEF";
        encoded.push_back('%');
        encoded.push_back(kHex[(byte >> 4) & 0x0F]);
        encoded.push_back(kHex[byte & 0x0F]);
    }
    return utf8_to_wide(encoded);
}

} // namespace

std::wstring youtube_song_search_url(const std::wstring& query)
{
    return L"https://www.youtube.com/results?search_query=" + encode_url_component(query);
}

std::wstring youtube_playlist_search_url(const std::wstring& query)
{
    return L"https://www.youtube.com/results?search_query=" + encode_url_component(query) +
           L"&sp=EgIQAw%3D%3D";
}

bool parse_youtube_search_results(const std::wstring& output,
                                  std::vector<YouTubeSearchResult>& out)
{
    out.clear();
    std::unordered_set<std::wstring> seen;
    size_t pos = 0;
    while (pos < output.size()) {
        size_t eol = output.find(L'\n', pos);
        std::wstring line =
            output.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? output.size() : eol + 1;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        if (!starts_with(line, L"S\t"))
            continue;
        const std::wstring rest = line.substr(2);
        std::vector<std::wstring> fields;
        std::wstring copy = rest;
        for (int i = 0; i < 2; ++i) {
            const size_t tab = copy.find(L'\t');
            if (tab == std::wstring::npos) {
                fields.push_back(copy);
                copy.clear();
                break;
            }
            fields.push_back(copy.substr(0, tab));
            copy = copy.substr(tab + 1);
        }
        fields.push_back(copy);
        if (fields.size() < 3)
            continue;
        YouTubeSearchResult result;
        result.id = trim_ws(fields[0]);
        if (!valid_list_id(result.id) || !seen.insert(result.id).second)
            continue;
        result.title = decode_json_field(fields[1]);
        result.channel = decode_json_field(fields[2]);
        if (result.title.empty() || result.title == L"NA")
            continue;
        if (result.channel == L"NA")
            result.channel.clear();
        result.url = L"https://www.youtube.com/playlist?list=" + result.id;
        out.push_back(std::move(result));
        if (out.size() >= 100)
            break;
    }
    return !out.empty();
}

bool parse_youtube_playlists(const std::string& utf8, std::vector<YouTubePlaylist>& out)
{
    out.clear();
    const std::wstring text = utf8_to_wide(utf8);
    size_t pos = 0;
    bool first_line = true;
    YouTubePlaylist current;
    bool has_current = false;
    auto flush = [&]() {
        if (has_current && !current.id.empty() && !current.url.empty()) {
            if (current.title.empty())
                current.title = L"YouTube";
            out.push_back(std::move(current));
        }
        current = YouTubePlaylist{};
        has_current = false;
    };
    while (pos < text.size()) {
        size_t eol = text.find(L'\n', pos);
        std::wstring line =
            text.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? text.size() : eol + 1;
        if (!line.empty() && line.back() == L'\r')
            line.pop_back();
        if (first_line) {
            first_line = false;
            if (line != L"LMYOUTUBE 1")
                return false;
            continue;
        }
        if (line.empty())
            continue;
        if (starts_with(line, L"P\t")) {
            flush();
            const std::wstring rest = line.substr(2);
            const size_t t1 = rest.find(L'\t');
            if (t1 == std::wstring::npos)
                continue;
            const size_t t2 = rest.find(L'\t', t1 + 1);
            if (t2 == std::wstring::npos)
                continue;
            current.id = trim_ws(rest.substr(0, t1));
            current.url = trim_ws(rest.substr(t1 + 1, t2 - t1 - 1));
            current.title = sanitize_field(rest.substr(t2 + 1));
            has_current = true;
            if (out.size() >= 500)
                break;
            continue;
        }
        if (!has_current || !starts_with(line, L"E\t"))
            continue;
        const std::wstring rest = line.substr(2);
        std::vector<std::wstring> fields;
        std::wstring rest_copy = rest;
        for (int i = 0; i < 3; ++i) {
            const size_t tab = rest_copy.find(L'\t');
            if (tab == std::wstring::npos) {
                fields.push_back(rest_copy);
                rest_copy.clear();
                break;
            }
            fields.push_back(rest_copy.substr(0, tab));
            rest_copy = rest_copy.substr(tab + 1);
        }
        fields.push_back(rest_copy);
        if (fields.size() < 4)
            continue;
        YouTubeEntry entry;
        entry.id = trim_ws(fields[0]);
        if (entry.id.empty())
            continue;
        entry.title = sanitize_field(fields[1]);
        entry.channel = sanitize_field(fields[2]);
        const std::wstring dur = trim_ws(fields[3]);
        if (!dur.empty()) {
            wchar_t* end = nullptr;
            const double parsed = wcstod(dur.c_str(), &end);
            if (end && end != dur.c_str() && std::isfinite(parsed) && parsed > 0.0)
                entry.duration_sec = parsed;
        }
        if (current.entries.size() < 10000)
            current.entries.push_back(std::move(entry));
    }
    flush();
    for (YouTubePlaylist& playlist : out)
        playlist.entries.shrink_to_fit();
    out.shrink_to_fit();
    return !first_line;
}

int merge_missing_youtube_playlists(std::vector<YouTubePlaylist>& playlists,
                                    const std::vector<YouTubePlaylist>& defaults)
{
    std::unordered_set<std::wstring> present;
    for (const YouTubePlaylist& playlist : playlists)
        present.insert(playlist.id);
    int added = 0;
    for (const YouTubePlaylist& playlist : defaults) {
        if (playlist.id.empty() || playlist.url.empty() ||
            !present.insert(playlist.id).second)
            continue;
        playlists.push_back(playlist);
        ++added;
    }
    return added;
}

bool parse_youtube_stream_url(const std::wstring& output, std::wstring& url_out)
{
    url_out.clear();
    size_t pos = 0;
    while (pos < output.size()) {
        size_t eol = output.find(L'\n', pos);
        std::wstring line = trim_ws(output.substr(
            pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos));
        pos = eol == std::wstring::npos ? output.size() : eol + 1;
        if (line.empty())
            continue;
        const std::wstring lower = lower_ascii(line.substr(0, 8));
        if (lower.rfind(L"http://", 0) == 0 || lower.rfind(L"https://", 0) == 0) {
            url_out = line;
            return true;
        }
    }
    return false;
}
