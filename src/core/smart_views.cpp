#include "smart_views.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cwctype>
#include <map>
#include <utility>

#include "explorer.h"
#include "text_fold.h"

namespace {

const wchar_t* const kUnknownGenre = L"Unknown Genre";
const wchar_t* const kVariousArtists = L"Various Artists";

// Reserved sentinel keys (step 5 of canonicalization strips control chars,
// so these can never collide with a real normalized name).
const wchar_t* const kKeyUnknownArtist = L"\x01unknown-artist";
const wchar_t* const kKeyUnknownAlbum = L"\x01unknown-album";
const wchar_t* const kKeyUnknownGenre = L"\x01unknown-genre";
const wchar_t* const kKeyVariousArtists = L"\x01various-artists";

// Same blank definition as track.cpp: only spaces/tabs/newlines count as empty.
bool is_blank(const std::wstring& value)
{
    for (wchar_t c : value) {
        if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n') {
            return false;
        }
    }
    return true;
}

bool is_space_char(wchar_t c)
{
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x00A0;
}

// Trim + collapse whitespace runs to single spaces; drop zero-width/control.
std::wstring collapse_ws(const std::wstring& value)
{
    std::wstring out;
    out.reserve(value.size());
    bool pending_space = false;
    bool started = false;
    for (wchar_t c : value) {
        if (c == 0x200B || c == 0xFEFF || (c < 0x20 && !is_space_char(c)) || c == 0x7F) {
            continue;
        }
        if (is_space_char(c)) {
            if (started)
                pending_space = true;
            continue;
        }
        if (pending_space) {
            out.push_back(L' ');
            pending_space = false;
        }
        out.push_back(c);
        started = true;
    }
    return out;
}

// ASCII base replacement for common Latin diacritics (input already folded
// to lowercase). Returns nullptr when the char passes through unchanged.
const wchar_t* diacritic_replacement(wchar_t c)
{
    if (c >= 0xE0 && c <= 0xE5)
        return L"a";
    if (c == 0xE6)
        return L"ae";
    if (c == 0xE7)
        return L"c";
    if (c >= 0xE8 && c <= 0xEB)
        return L"e";
    if (c >= 0xEC && c <= 0xEF)
        return L"i";
    if (c == 0xF0)
        return L"d";
    if (c == 0xF1)
        return L"n";
    if (c >= 0xF2 && c <= 0xF6)
        return L"o";
    if (c == 0xF8)
        return L"o";
    if (c >= 0xF9 && c <= 0xFC)
        return L"u";
    if (c == 0xFD || c == 0xFF)
        return L"y";
    if (c == 0xFE)
        return L"th";
    if (c == 0xDF)
        return L"ss";
    switch (c) {
    case 0x101: case 0x103: case 0x105: return L"a";
    case 0x107: case 0x109: case 0x10B: case 0x10D: return L"c";
    case 0x10F: case 0x111: return L"d";
    case 0x113: case 0x115: case 0x117: case 0x119: case 0x11B: return L"e";
    case 0x11D: case 0x11F: case 0x121: case 0x123: return L"g";
    case 0x125: case 0x127: return L"h";
    case 0x129: case 0x12B: case 0x12D: case 0x12F: case 0x131: return L"i";
    case 0x133: return L"ij";
    case 0x135: return L"j";
    case 0x137: return L"k";
    case 0x139: case 0x13B: case 0x13D: case 0x13F: case 0x142: return L"l";
    case 0x144: case 0x146: case 0x148: case 0x14B: return L"n";
    case 0x14D: case 0x14F: case 0x151: return L"o";
    case 0x153: return L"oe";
    case 0x155: case 0x157: case 0x159: return L"r";
    case 0x15B: case 0x15D: case 0x15F: case 0x161: return L"s";
    case 0x163: case 0x165: case 0x167: return L"t";
    case 0x169: case 0x16B: case 0x16D: case 0x16F: case 0x171: case 0x173: return L"u";
    case 0x175: return L"w";
    case 0x177: case 0x178: return L"y";
    case 0x17A: case 0x17C: case 0x17E: return L"z";
    case 0x17F: return L"s";
    default:
        return nullptr;
    }
}

// One segment after feat/multi-artist splitting: fold + diacritics +
// punctuation-to-space (apostrophes dropped), spaces collapsed.
std::wstring normalize_segment(const std::wstring& segment, bool amp_as_and)
{
    std::wstring out;
    bool last_was_space = true; // suppresses leading space
    auto emit_space = [&]() {
        if (!last_was_space) {
            out.push_back(L' ');
            last_was_space = true;
        }
    };
    const std::wstring folded = text_fold_key(segment);
    for (wchar_t c : folded) {
        if (const wchar_t* rep = diacritic_replacement(c)) {
            for (const wchar_t* p = rep; *p; ++p)
                out.push_back(*p);
            last_was_space = false;
            continue;
        }
        if (c == L'&' && amp_as_and) {
            emit_space();
            out += L"and";
            last_was_space = false;
            emit_space();
            continue;
        }
        if (c == L'\'' || c == 0x2019 || c == 0x2018) {
            continue; // apostrophes vanish ("Don't" -> "dont")
        }
        const bool alnum = (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c >= 0x80;
        if (!alnum) {
            emit_space();
            continue;
        }
        out.push_back(c);
        last_was_space = false;
    }
    while (!out.empty() && out.back() == L' ') {
        out.pop_back();
    }
    return out;
}

std::wstring trim_separators(std::wstring value)
{
    while (!value.empty()) {
        const wchar_t c = value.back();
        if (c == L' ' || c == L'-' || c == L'(' || c == L'[' || c == L',' || c == L';' || c == L'&') {
            value.pop_back();
        } else {
            break;
        }
    }
    while (!value.empty() && value.front() == L' ') {
        value.erase(value.begin());
    }
    return value;
}

// Truncates "Artist feat. Guest" / "Artist (ft. Guest)" to "Artist".
std::wstring strip_feat_credit(const std::wstring& collapsed)
{
    // Tokenize on spaces, keeping token start offsets.
    size_t i = 0;
    while (i < collapsed.size()) {
        while (i < collapsed.size() && collapsed[i] == L' ')
            ++i;
        const size_t start = i;
        while (i < collapsed.size() && collapsed[i] != L' ')
            ++i;
        std::wstring token = collapsed.substr(start, i - start);
        // Strip one trailing dot for the comparison ("feat." -> "feat").
        std::wstring folded = text_fold_key(token);
        if (!folded.empty() && folded.back() == L'.')
            folded.pop_back();
        if (folded == L"feat" || folded == L"ft" || folded == L"featuring" || folded == L"w" ||
            folded == L"with") {
            return trim_separators(collapsed.substr(0, start));
        }
        // Parenthesized credit: "(feat." token starts with '('.
        if (!folded.empty() && folded.front() == L'(') {
            std::wstring inner = folded.substr(1);
            if (inner == L"feat" || inner == L"ft" || inner == L"featuring") {
                return trim_separators(collapsed.substr(0, start));
            }
        }
    }
    return collapsed;
}

bool strip_leading_the(std::wstring& key)
{
    if (key.size() > 4 && key.compare(0, 4, L"the ") == 0) {
        key.erase(0, 4);
        return true;
    }
    return false;
}

enum class KeyKind { Artist, Album, Genre };

std::wstring sentinel_for(KeyKind kind)
{
    switch (kind) {
    case KeyKind::Artist:
        return kKeyUnknownArtist;
    case KeyKind::Album:
        return kKeyUnknownAlbum;
    case KeyKind::Genre:
        return kKeyUnknownGenre;
    }
    return kKeyUnknownArtist;
}

std::wstring canonical_key(KeyKind kind, const std::wstring& raw)
{
    const std::wstring collapsed = collapse_ws(raw);
    if (collapsed.empty())
        return sentinel_for(kind);

    std::wstring key;
    if (kind == KeyKind::Artist) {
        const std::wstring no_feat = strip_feat_credit(collapsed);
        // Split multi-artist credits on , ; & and " / " (slash only when
        // space-delimited, so AC/DC stays one segment).
        std::vector<std::wstring> segments;
        std::wstring current;
        for (size_t i = 0; i <= no_feat.size(); ++i) {
            const bool at_end = i == no_feat.size();
            bool split = at_end;
            size_t skip = 0;
            if (!at_end) {
                const wchar_t c = no_feat[i];
                if (c == L',' || c == L';' || c == L'&') {
                    split = true;
                    skip = 1;
                } else if (c == L'/' && i > 0 && i + 1 < no_feat.size() && no_feat[i - 1] == L' ' &&
                           no_feat[i + 1] == L' ') {
                    split = true;
                    skip = 1;
                }
            }
            if (split) {
                std::wstring norm = normalize_segment(current, false);
                if (!norm.empty())
                    segments.push_back(std::move(norm));
                current.clear();
                i += skip;
                if (at_end)
                    break;
                continue;
            }
            current.push_back(no_feat[i]);
        }
        std::sort(segments.begin(), segments.end());
        segments.erase(std::unique(segments.begin(), segments.end()), segments.end());
        for (size_t i = 0; i < segments.size(); ++i) {
            if (i > 0)
                key += L" & ";
            key += segments[i];
        }
    } else {
        key = normalize_segment(collapsed, true);
    }

    if (kind != KeyKind::Genre) {
        strip_leading_the(key);
    }
    if (key.empty())
        return sentinel_for(kind);

    if (kind == KeyKind::Artist) {
        if (key == L"various" || key == L"various artists" || key == L"variousartist" ||
            key == L"va" || key == L"v a" || key == L"compilation" || key == L"compilations") {
            return kKeyVariousArtists;
        }
        if (key == L"unknown" || key == L"unknown artist" || key == L"unknownartist" ||
            key == L"artist unknown") {
            return sentinel_for(kind);
        }
    } else if (kind == KeyKind::Album) {
        if (key == L"unknown" || key == L"unknown album" || key == L"album unknown") {
            return sentinel_for(kind);
        }
    } else {
        if (key == L"unknown" || key == L"unknown genre" || key == L"genre unknown") {
            return sentinel_for(kind);
        }
    }
    return key;
}

bool segment_is_disc(const std::wstring& segment)
{
    const std::wstring f = text_fold_key(segment);
    const wchar_t* prefixes[] = { L"disc", L"disk", L"cd" };
    for (const wchar_t* prefix : prefixes) {
        const size_t plen = std::char_traits<wchar_t>::length(prefix);
        if (f.compare(0, plen, prefix) != 0)
            continue;
        size_t i = plen;
        while (i < f.size() && (f[i] == L' ' || f[i] == L'_' || f[i] == L'.' || f[i] == L'-'))
            ++i;
        if (i >= f.size())
            return false;
        for (; i < f.size(); ++i) {
            if (f[i] < L'0' || f[i] > L'9')
                return false;
        }
        return true;
    }
    return false;
}

// Display variant voting: most tracks win; ties prefer tag-derived over
// folder-derived, no-feat over feat credits, mixed case, non-ASCII, longer.
struct VariantInfo {
    uint32_t count = 0;
    bool from_folder = false;
};

bool variant_better(const std::wstring& cand, const VariantInfo& cand_info, bool cand_has_feat,
                    const std::wstring& best, const VariantInfo& best_info, bool best_has_feat)
{
    if (cand_info.count != best_info.count)
        return cand_info.count > best_info.count;
    if (cand_info.from_folder != best_info.from_folder)
        return !cand_info.from_folder;
    if (cand_has_feat != best_has_feat)
        return !cand_has_feat;
    auto case_score = [](const std::wstring& s) {
        int lower = 0;
        bool upper = false;
        bool lower_any = false;
        for (wchar_t c : s) {
            if (c >= L'A' && c <= L'Z')
                upper = true;
            if (c >= L'a' && c <= L'z') {
                ++lower;
                lower_any = true;
            }
        }
        return std::pair<int, int>{ (upper && lower_any) ? 1 : 0, lower };
    };
    const auto cs_cand = case_score(cand);
    const auto cs_best = case_score(best);
    if (cs_cand != cs_best)
        return cs_cand > cs_best;
    const bool cand_non_ascii = std::any_of(cand.begin(), cand.end(), [](wchar_t c) { return c >= 0x80; });
    const bool best_non_ascii = std::any_of(best.begin(), best.end(), [](wchar_t c) { return c >= 0x80; });
    if (cand_non_ascii != best_non_ascii)
        return cand_non_ascii;
    if (cand.size() != best.size())
        return cand.size() > best.size();
    return cand < best;
}

std::wstring pick_display_variant(const std::map<std::wstring, VariantInfo>& variants, bool artist_kind)
{
    std::wstring best;
    VariantInfo best_info;
    bool best_has_feat = false;
    bool have_best = false;
    for (const auto& entry : variants) {
        const std::wstring& cand = entry.first;
        const VariantInfo& info = entry.second;
        const bool has_feat = artist_kind && strip_feat_credit(collapse_ws(cand)) != collapse_ws(cand);
        if (!have_best || variant_better(cand, info, has_feat, best, best_info, best_has_feat)) {
            best = cand;
            best_info = info;
            best_has_feat = has_feat;
            have_best = true;
        }
    }
    return best;
}

struct GroupAccumulator {
    SmartGroup group;
    std::wstring name_key;
    std::wstring artist_key;
    std::map<std::wstring, VariantInfo> name_variants;
    std::map<std::wstring, VariantInfo> artist_variants;
};

void note_variant(std::map<std::wstring, VariantInfo>& variants, const std::wstring& candidate,
                  bool from_folder)
{
    VariantInfo& info = variants[candidate];
    if (info.count == 0)
        info.from_folder = from_folder;
    ++info.count;
    // A variant seen from tags at least once is tag-derived.
    if (!from_folder)
        info.from_folder = false;
}

int compare_exact(const std::wstring& a, const std::wstring& b)
{
    return text_fold_compare(a, b);
}

// Sort key shown for sentinel groups is their display constant, so Unknown
// and Various Artists sort by name instead of by the \x01 sentinel prefix.
std::wstring sort_key_for(const std::wstring& key, const std::wstring& display)
{
    if (!key.empty() && key.front() == L'\x01')
        return smart_view_fold_key(display);
    return key;
}

} // namespace

std::wstring smart_view_fold_key(const std::wstring& value)
{
    return text_fold_key(value);
}

SmartEffectiveFields smart_effective_fields(const Track& track, const SmartViewOptions& options)
{
    SmartEffectiveFields eff;
    eff.artist = !is_blank(track.artist) ? track.artist : track.album_artist;
    eff.album_artist = !is_blank(track.album_artist) ? track.album_artist : track.artist;
    eff.album = track.album;
    eff.genre = track.genre;

    const bool use_folder = options.folder_fallback && options.roots != nullptr &&
                            track.root_id >= 0 &&
                            static_cast<size_t>(track.root_id) < options.roots->size();
    if (!use_folder)
        return eff;

    const std::wstring& root = (*options.roots)[static_cast<size_t>(track.root_id)];
    std::vector<std::wstring> segs =
        relative_path_segments(root, parent_folder_path(track.path));
    std::vector<std::wstring> album_segs = segs;
    if (!album_segs.empty() && segment_is_disc(album_segs.back()))
        album_segs.pop_back();

    const std::wstring folder_album = album_segs.empty() ? std::wstring() : album_segs.back();
    const std::wstring folder_artist =
        album_segs.size() >= 2 ? album_segs[album_segs.size() - 2] : std::wstring();

    const bool artist_unknown =
        canonical_key(KeyKind::Artist, eff.artist) == kKeyUnknownArtist;
    const bool album_unknown = canonical_key(KeyKind::Album, eff.album) == kKeyUnknownAlbum;
    const bool album_artist_unknown =
        canonical_key(KeyKind::Artist, eff.album_artist) == kKeyUnknownArtist;

    if (!folder_artist.empty()) {
        const std::wstring folder_key = canonical_key(KeyKind::Artist, folder_artist);
        if (artist_unknown && folder_key != kKeyVariousArtists) {
            eff.artist = folder_artist;
            eff.artist_from_folder = true;
        }
        if (album_artist_unknown) {
            eff.album_artist = folder_artist;
            eff.album_artist_from_folder = true;
        }
    }
    if (album_unknown && !folder_album.empty()) {
        eff.album = folder_album;
        eff.album_from_folder = true;
    }
    return eff;
}

std::wstring smart_view_artist_key(const std::wstring& raw)
{
    return canonical_key(KeyKind::Artist, raw);
}

std::wstring smart_view_album_key(const std::wstring& raw)
{
    return canonical_key(KeyKind::Album, raw);
}

std::wstring smart_view_genre_key(const std::wstring& raw)
{
    return canonical_key(KeyKind::Genre, raw);
}

std::vector<SmartGroup> build_smart_groups(const std::vector<Track>& tracks, SmartGroupKind kind,
                                           const SmartViewOptions& options)
{
    std::vector<SmartGroup> groups;
    if (tracks.empty()) {
        return groups;
    }

    std::vector<GroupAccumulator> accs;
    std::map<std::pair<std::wstring, std::wstring>, size_t> index_by_key;

    for (const Track& track : tracks) {
        const SmartEffectiveFields eff = smart_effective_fields(track, options);
        std::wstring name_key;
        std::wstring artist_key;
        std::wstring name_candidate;
        std::wstring artist_candidate;
        bool name_from_folder = false;
        bool artist_from_folder = false;

        if (kind == SmartGroupKind::Album) {
            name_key = canonical_key(KeyKind::Album, eff.album);
            artist_key = canonical_key(KeyKind::Artist, eff.album_artist);
            name_candidate = collapse_ws(eff.album);
            artist_candidate = collapse_ws(eff.album_artist);
            name_from_folder = eff.album_from_folder;
            artist_from_folder = eff.album_artist_from_folder;
        } else if (kind == SmartGroupKind::Artist) {
            name_key = canonical_key(KeyKind::Artist, eff.artist);
            artist_key = name_key;
            name_candidate = collapse_ws(eff.artist);
            artist_candidate = name_candidate;
            name_from_folder = eff.artist_from_folder;
            artist_from_folder = eff.artist_from_folder;
        } else {
            name_key = canonical_key(KeyKind::Genre, eff.genre);
            artist_key.clear();
            name_candidate = collapse_ws(eff.genre);
            artist_candidate.clear();
        }

        const std::pair<std::wstring, std::wstring> key(name_key, artist_key);
        auto found = index_by_key.find(key);
        size_t idx = 0;
        if (found == index_by_key.end()) {
            GroupAccumulator acc;
            acc.name_key = name_key;
            acc.artist_key = artist_key;
            acc.group.track_count = 1;
            acc.group.total_duration_sec = track.duration_sec;
            acc.group.total_bytes = track.file_size;
            acc.group.sample_path = track.path;
            idx = accs.size();
            index_by_key.emplace(key, idx);
            accs.push_back(std::move(acc));
        } else {
            idx = found->second;
            GroupAccumulator& acc = accs[idx];
            ++acc.group.track_count;
            acc.group.total_duration_sec += track.duration_sec;
            acc.group.total_bytes += track.file_size;
        }
        GroupAccumulator& acc = accs[idx];
        if (!name_candidate.empty())
            note_variant(acc.name_variants, name_candidate, name_from_folder);
        if (!artist_candidate.empty())
            note_variant(acc.artist_variants, artist_candidate, artist_from_folder);
    }

    groups.reserve(accs.size());
    std::vector<size_t> order(accs.size());
    for (size_t i = 0; i < accs.size(); ++i) {
        GroupAccumulator& acc = accs[i];
        if (acc.name_key == kKeyUnknownArtist || acc.name_key == kKeyUnknownAlbum ||
            acc.name_key == kKeyUnknownGenre) {
            acc.group.name =
                kind == SmartGroupKind::Album ? kUnknownAlbum
                : kind == SmartGroupKind::Artist ? kUnknownArtist
                                                 : kUnknownGenre;
        } else if (acc.name_key == kKeyVariousArtists) {
            acc.group.name = kVariousArtists;
        } else {
            acc.group.name = pick_display_variant(acc.name_variants, kind == SmartGroupKind::Artist);
        }
        if (kind == SmartGroupKind::Album) {
            if (acc.artist_key == kKeyVariousArtists) {
                acc.group.artist = kVariousArtists;
            } else if (acc.artist_key == kKeyUnknownArtist) {
                acc.group.artist = kUnknownArtist;
            } else {
                acc.group.artist = pick_display_variant(acc.artist_variants, true);
            }
        } else if (kind == SmartGroupKind::Artist) {
            acc.group.artist = acc.group.name;
        }
        order[i] = i;
        groups.push_back(std::move(acc.group));
    }

    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const GroupAccumulator& aa = accs[a];
        const GroupAccumulator& bb = accs[b];
        const int cname = compare_exact(sort_key_for(aa.name_key, groups[a].name),
                                        sort_key_for(bb.name_key, groups[b].name));
        if (cname != 0)
            return cname < 0;
        const int cartist = compare_exact(sort_key_for(aa.artist_key, groups[a].artist),
                                          sort_key_for(bb.artist_key, groups[b].artist));
        if (cartist != 0)
            return cartist < 0;
        const int exact_name = compare_exact(groups[a].name, groups[b].name);
        if (exact_name != 0)
            return exact_name < 0;
        return compare_exact(groups[a].artist, groups[b].artist) < 0;
    });
    std::vector<SmartGroup> sorted;
    sorted.reserve(groups.size());
    for (size_t i : order)
        sorted.push_back(std::move(groups[i]));
    return sorted;
}

std::vector<uint32_t> tracks_for_artist(const std::vector<Track>& tracks, const std::wstring& artist,
                                        const SmartViewOptions& options)
{
    std::vector<uint32_t> result;
    if (tracks.empty()) {
        return result;
    }
    const std::wstring wanted = canonical_key(KeyKind::Artist, artist);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const SmartEffectiveFields eff = smart_effective_fields(tracks[i], options);
        if (canonical_key(KeyKind::Artist, eff.artist) == wanted) {
            result.push_back(static_cast<uint32_t>(i));
        }
    }
    return result;
}

std::vector<uint32_t> tracks_for_album(const std::vector<Track>& tracks, const std::wstring& album,
                                       const std::wstring& artist, const SmartViewOptions& options)
{
    std::vector<uint32_t> result;
    if (tracks.empty()) {
        return result;
    }
    const std::wstring wanted_album = canonical_key(KeyKind::Album, album);
    const std::wstring wanted_artist = canonical_key(KeyKind::Artist, artist);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const SmartEffectiveFields eff = smart_effective_fields(tracks[i], options);
        if (canonical_key(KeyKind::Album, eff.album) == wanted_album &&
            canonical_key(KeyKind::Artist, eff.album_artist) == wanted_artist) {
            result.push_back(static_cast<uint32_t>(i));
        }
    }
    return result;
}

std::vector<uint32_t> tracks_for_genre(const std::vector<Track>& tracks, const std::wstring& genre,
                                       const SmartViewOptions& options)
{
    std::vector<uint32_t> result;
    if (tracks.empty()) {
        return result;
    }
    const std::wstring wanted = canonical_key(KeyKind::Genre, genre);
    for (size_t i = 0; i < tracks.size(); ++i) {
        const SmartEffectiveFields eff = smart_effective_fields(tracks[i], options);
        if (canonical_key(KeyKind::Genre, eff.genre) == wanted) {
            result.push_back(static_cast<uint32_t>(i));
        }
    }
    return result;
}

namespace {

// Standard ID3v1 genre list (index = numeric code, 0..147).
const wchar_t* const kId3GenreNames[] = {
    L"Blues",        L"Classic Rock", L"Country",     L"Dance",      L"Disco",
    L"Funk",         L"Grunge",       L"Hip-Hop",     L"Jazz",       L"Metal",
    L"New Age",      L"Oldies",       L"Other",       L"Pop",        L"R&B",
    L"Rap",          L"Reggae",       L"Rock",        L"Techno",     L"Industrial",
    L"Alternative",  L"Ska",          L"Death Metal", L"Pranks",     L"Soundtrack",
    L"Euro-Techno",  L"Ambient",      L"Trip-Hop",    L"Vocal",      L"Jazz+Funk",
    L"Fusion",       L"Trance",       L"Classical",   L"Instrumental", L"Acid",
    L"House",        L"Game",         L"Sound Clip",  L"Gospel",     L"Noise",
    L"AlternRock",   L"Bass",         L"Soul",        L"Punk",       L"Space",
    L"Meditative",   L"Instrumental Pop", L"Instrumental Rock", L"Ethnic", L"Gothic",
    L"Darkwave",     L"Techno-Industrial", L"Electronic", L"Pop-Folk", L"Eurodance",
    L"Dream",        L"Southern Rock", L"Comedy",     L"Cult",       L"Gangsta",
    L"Top 40",       L"Christian Rap", L"Pop/Funk",   L"Jungle",     L"Native American",
    L"Cabaret",      L"New Wave",     L"Psychadelic", L"Rave",       L"Showtunes",
    L"Trailer",      L"Lo-Fi",        L"Tribal",      L"Acid Punk",  L"Acid Jazz",
    L"Polka",        L"Retro",        L"Musical",     L"Rock & Roll", L"Hard Rock",
    L"Folk",         L"Folk-Rock",    L"National Folk", L"Swing",    L"Fast Fusion",
    L"Bebob",        L"Latin",        L"Revival",     L"Celtic",     L"Bluegrass",
    L"Avantgarde",   L"Gothic Rock",  L"Progressive Rock", L"Psychedelic Rock", L"Symphonic Rock",
    L"Slow Rock",    L"Big Band",     L"Chorus",      L"Easy Listening", L"Acoustic",
    L"Humour",       L"Speech",       L"Chanson",     L"Opera",      L"Chamber Music",
    L"Sonata",       L"Symphony",     L"Booty Brass", L"Primus",     L"Porn Groove",
    L"Satire",       L"Slow Jam",     L"Club",        L"Tango",      L"Samba",
    L"Folklore",     L"Ballad",       L"Power Ballad", L"Rhythmic Soul", L"Freestyle",
    L"Duet",         L"Punk Rock",    L"Drum Solo",   L"A capella",  L"Euro-House",
    L"Dance Hall",   L"Goa",          L"Drum & Bass", L"Club-House", L"Hardcore",
    L"Terror",       L"Indie",        L"BritPop",     L"Negerpunk",  L"Polsk Punk",
    L"Beat",         L"Christian Gangsta Rap", L"Heavy Metal", L"Black Metal", L"Crossover",
    L"Contemporary Christian", L"Christian Rock", L"Merengue", L"Salsa", L"Thrash Metal",
    L"Anime",        L"JPop",         L"Synthpop",
};

} // namespace

std::wstring genre_display_name(const std::wstring& genre)
{
    // Only the exact "(N)" form (optionally followed by refinement text,
    // which is dropped in favor of the canonical name) is translated.
    if (genre.size() < 3 || genre[0] != L'(')
        return genre;
    size_t i = 1;
    long code = 0;
    bool any_digit = false;
    while (i < genre.size() && genre[i] >= L'0' && genre[i] <= L'9') {
        code = code * 10 + (genre[i] - L'0');
        any_digit = true;
        ++i;
    }
    if (!any_digit || i >= genre.size() || genre[i] != L')')
        return genre;
    if (code < 0 || code >= static_cast<long>(sizeof(kId3GenreNames) / sizeof(kId3GenreNames[0])))
        return genre;
    return kId3GenreNames[code];
}
