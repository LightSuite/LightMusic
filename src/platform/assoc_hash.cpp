#include "assoc_hash.h"

#include <windows.h>

#include <shlobj.h>
#include <sddl.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "assoc_tables.inc"

namespace {

constexpr uint64_t kSentinel = 0xFBFFFFFFFFFFFFFFULL;
constexpr uint64_t kTokA = 0xFE00000000000000ULL;
constexpr uint64_t kTokB = 0xFE00800000000000ULL;
constexpr uint64_t kTokC = 0xFF00000000000000ULL;
constexpr uint64_t kTokD = 0xFE007DFFFFFFFFFFULL;
constexpr uint64_t kTokE = 0xFE00801F7FFFFFFFULL;
constexpr uint32_t kSeenMod = 0x2803U;

constexpr uint32_t kSeedA[4] = { 0x69FB0000U, 0x79F8A395U, 0x3CE8EC25U, 0x10FA9605U };
constexpr uint32_t kSeedB[4] = { 0x12CEB96DU, 0x2B890000U, 0x5B9F0000U, 0x2C7C6901U };

const wchar_t* const kSaltGuids[3] = {
    L"{3822B7CA-C2F4-4889-B8CC-4CE39A8FB81C}",
    L"{D185E0A1-E265-4724-AA21-3A17B038D72E}",
    L"{97B6BCF4-C367-4577-95BE-73BD3053A5E0}",
};
const int kFieldOrder[3][6] = {
    { 4, 0, 3, 5, 2, 1 },
    { 4, 3, 0, 1, 5, 2 },
    { 1, 3, 4, 0, 5, 2 },
};

// ---- base64 / MD5 -----------------------------------------------------------

std::string base64_encode(const uint8_t* data, size_t len)
{
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1]) << 8) | data[i + 2];
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(tbl[(v >> 6) & 63]);
        out.push_back(tbl[v & 63]);
        i += 3;
    }
    const size_t rem = len - i;
    if (rem == 1) {
        const uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1]) << 8);
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(tbl[(v >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

uint32_t rotl32(uint32_t x, uint32_t n)
{
    return (x << n) | (x >> (32 - n));
}

const uint32_t kMd5K[64] = {
    0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU, 0xf57c0fafU, 0x4787c62aU, 0xa8304613U,
    0xfd469501U, 0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU, 0x6b901122U, 0xfd987193U,
    0xa679438eU, 0x49b40821U, 0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU, 0xd62f105dU,
    0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U, 0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU,
    0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU, 0xfffa3942U, 0x8771f681U, 0x6d9d6122U,
    0xfde5380cU, 0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U, 0x289b7ec6U, 0xeaa127faU,
    0xd4ef3085U, 0x04881d05U, 0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U, 0xf4292244U,
    0x432aff97U, 0xab9423a7U, 0xfc93a039U, 0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
    0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U, 0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU,
    0xeb86d391U,
};
const uint32_t kMd5S[64] = {
    7,  12, 17, 22, 7,  12, 17, 22, 7,  12, 17, 22, 7,  12, 17, 22,
    5,  9,  14, 20, 5,  9,  14, 20, 5,  9,  14, 20, 5,  9,  14, 20,
    4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23, 4,  11, 16, 23,
    6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21, 6,  10, 15, 21,
};

void md5_block(const uint8_t* p, uint32_t state[4])
{
    uint32_t m[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = static_cast<uint32_t>(p[i * 4]) | (static_cast<uint32_t>(p[i * 4 + 1]) << 8) |
               (static_cast<uint32_t>(p[i * 4 + 2]) << 16) |
               (static_cast<uint32_t>(p[i * 4 + 3]) << 24);
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    for (uint32_t i = 0; i < 64; ++i) {
        uint32_t f = 0, g = 0;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) % 16;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) % 16;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) % 16;
        }
        const uint32_t tmp = d;
        d = c;
        c = b;
        b = b + rotl32(a + f + kMd5K[i] + m[g], kMd5S[i]);
        a = tmp;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

void md5_bytes(const std::vector<uint8_t>& msg, uint32_t out[4])
{
    std::vector<uint8_t> m = msg;
    const uint64_t bitlen = static_cast<uint64_t>(msg.size()) * 8;
    m.push_back(0x80);
    while (m.size() % 64 != 56)
        m.push_back(0);
    for (int i = 0; i < 8; ++i)
        m.push_back(static_cast<uint8_t>(bitlen >> (8 * i)));
    uint32_t state[4] = { 0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U };
    for (size_t off = 0; off < m.size(); off += 64)
        md5_block(m.data() + off, state);
    out[0] = state[0];
    out[1] = state[1];
    out[2] = state[2];
    out[3] = state[3];
}

// ---- UserChoiceLatest token encoder (ported from PS-SFTA / cssxn) -----------

struct State {
    std::vector<uint64_t> entries;
    uint64_t seen[161] = {};
    uint64_t last = kSentinel;
    uint32_t repeat = 0;
    uint32_t total_units = 0;
    State() { entries.push_back(0); }
    uint64_t count() const { return static_cast<uint64_t>(entries.size()); }
};

uint32_t seen_idx(uint64_t v)
{
    return static_cast<uint32_t>(v % kSeenMod);
}
bool test_seen(const State& s, uint64_t v)
{
    const uint32_t i = seen_idx(v);
    return (s.seen[i >> 6] & (1ULL << (i & 63))) != 0;
}
void mark_seen(State& s, uint64_t v)
{
    const uint32_t i = seen_idx(v);
    s.seen[i >> 6] |= (1ULL << (i & 63));
}
void push_entry(State& s, uint64_t v)
{
    s.entries.push_back(v);
}

bool find_previous(const State& s, uint64_t value, uint64_t& distance)
{
    distance = 0;
    if (!test_seen(s, value) || s.count() == 0)
        return false;
    const uint64_t count = s.count();
    const uint64_t start = count > 0x400 ? count - 0x400 : 0;
    for (uint64_t idx = count - 1;; --idx) {
        if (s.entries[static_cast<size_t>(idx)] == value) {
            distance = count - idx;
            return true;
        }
        if (idx == start)
            break;
    }
    return false;
}

uint8_t class_from_word(uint16_t ch)
{
    const uint8_t hi = static_cast<uint8_t>(ch >> 8);
    if (hi != 0)
        return static_cast<uint8_t>(kByteClass[hi] + 8);
    return kByteClass[ch & 0xFF];
}

bool build_token(const std::vector<uint16_t>& inp, int cursor, int end, uint64_t& token,
                 uint8_t& kind, uint8_t& len)
{
    token = 0;
    kind = 0;
    len = 0;
    if (cursor >= end)
        return false;
    uint32_t code = kTokenRegion[class_from_word(inp[cursor]) + 256];
    uint32_t token_len = kTokenRegion[code];
    if (cursor + static_cast<int>(token_len) > end)
        return false;
    uint32_t table_base = 168U * code;
    for (;;) {
        if (token_len == 0)
            break;
        uint32_t p = 0;
        int probe = cursor;
        bool done = false;
        while (static_cast<uint64_t>(inp[probe]) < (1ULL << kBitWidth[table_base + p])) {
            ++p;
            ++probe;
            if (p >= token_len) {
                done = true;
                break;
            }
        }
        if (done)
            break;
        ++code;
        table_base = 168U * code;
        token_len = kTokenRegion[code];
        if (token_len > static_cast<uint32_t>(end - cursor))
            break;
    }
    uint64_t t = static_cast<uint64_t>(static_cast<uint8_t>(code)) << 56;
    int shift = 56;
    for (uint32_t i = 0; i < static_cast<uint8_t>(token_len); ++i) {
        shift -= kBitWidth[table_base + i];
        t |= static_cast<uint64_t>(inp[cursor + i]) << shift;
    }
    token = t;
    kind = static_cast<uint8_t>(code);
    len = static_cast<uint8_t>(token_len);
    return true;
}

bool build_token_second(const std::vector<uint16_t>& inp, int cursor, int end, uint64_t& token,
                        uint8_t& kind, uint8_t& len)
{
    token = 0;
    kind = 0;
    len = 0;
    if (cursor >= end)
        return false;
    const uint32_t remain = static_cast<uint32_t>(end - cursor);
    uint32_t code = kTokenRegion[class_from_word(inp[cursor]) + 256];
    uint32_t token_len = kTokenRegion[code];
    if (token_len > remain) {
        code = kFallback[remain];
        token_len = kTokenRegion[code];
    }
    uint32_t table_base = 168U * code;
    bool retry = true;
    while (retry) {
        retry = false;
        uint32_t p = 0;
        if (token_len != 0) {
            int probe = cursor;
            while (probe < end) {
                if (static_cast<uint64_t>(inp[probe]) < (1ULL << kBitWidth[table_base + p])) {
                    ++p;
                    ++probe;
                    if (p >= token_len)
                        break;
                    continue;
                }
                ++code;
                table_base = 168U * code;
                token_len = kTokenRegion[code];
                if (token_len <= remain)
                    retry = true;
                break;
            }
        }
    }
    uint64_t t = static_cast<uint64_t>(static_cast<uint8_t>(code)) << 56;
    int shift = 56;
    for (uint32_t i = 0; i < static_cast<uint8_t>(token_len); ++i) {
        if (cursor + static_cast<int>(i) >= end)
            break;
        shift -= kBitWidth[table_base + i];
        t |= static_cast<uint64_t>(inp[cursor + i]) << shift;
    }
    token = t;
    kind = static_cast<uint8_t>(code);
    len = static_cast<uint8_t>(token_len);
    return true;
}

bool try_flush_repeat(State& s, int& cursor, uint64_t token, uint8_t kind)
{
    uint64_t distance = 0;
    if (!find_previous(s, s.last, distance))
        return false;
    const uint32_t rep1 = s.repeat - 1;
    uint64_t entry = 0;
    if (distance >= 0x800) {
        const uint64_t packed = (token >> 17) | (static_cast<uint64_t>(rep1) << 48) | kTokA;
        mark_seen(s, packed);
        push_entry(s, packed);
        entry = s.last;
    } else {
        const uint32_t packed =
            ((static_cast<uint32_t>(static_cast<uint16_t>(distance)) - 1U) & 0x3FFU) |
            (rep1 << 11);
        entry = (token >> 27) | (static_cast<uint64_t>(packed) << 37) | kTokB;
    }
    mark_seen(s, entry);
    push_entry(s, entry);
    s.last = kSentinel;
    s.repeat = 0;
    cursor -= (distance >= 0x800) ? kLongRewind[kind] : kShortRewind[kind];
    return true;
}

void emit_first(State& s, int& cursor, int end, const std::vector<uint16_t>& inp, uint64_t token,
                uint8_t kind)
{
    if (token == s.last && s.repeat < 0xFF) {
        ++s.repeat;
        return;
    }
    if (s.repeat != 0) {
        if (try_flush_repeat(s, cursor, token, kind))
            return;
    } else {
        uint64_t distance = 0;
        if (find_previous(s, token, distance) && cursor < end) {
            const uint8_t next_kind = kTokenRegion[class_from_word(inp[cursor]) + 256];
            const uint64_t entry = distance >= 0x800
                                       ? token
                                       : ((token >> 18) | ((distance - 1ULL) << 46) | kTokC);
            mark_seen(s, entry);
            push_entry(s, entry);
            if (distance < 0x800)
                cursor -= kShortRewind[next_kind + 256];
            s.last = token;
            return;
        }
    }
    mark_seen(s, token);
    push_entry(s, token);
    s.last = token;
}

void emit_second(State& s, int& cursor, uint64_t token, uint8_t kind)
{
    if (token == s.last && s.repeat < 0xFF) {
        ++s.repeat;
        return;
    }
    if (s.repeat != 0 && try_flush_repeat(s, cursor, token, kind))
        return;
    mark_seen(s, token);
    push_entry(s, token);
    s.last = token;
}

void flush_second(State& s)
{
    if (s.repeat == 0)
        return;
    uint64_t entry = 0;
    if (s.last == kSentinel) {
        entry = (static_cast<uint64_t>(s.repeat) << 48) | kTokD;
    } else {
        uint64_t distance = 0;
        if (find_previous(s, s.last, distance) && distance != 0) {
            const uint32_t packed =
                ((static_cast<uint32_t>(static_cast<uint16_t>(distance)) - 1U) & 0x3FFU) |
                ((s.repeat - 1U) << 11);
            entry = (static_cast<uint64_t>(packed) << 37) | kTokE;
        } else {
            const uint64_t rt = (static_cast<uint64_t>(s.repeat) << 48) | kTokD;
            mark_seen(s, rt);
            push_entry(s, rt);
            entry = s.last;
        }
    }
    mark_seen(s, entry);
    push_entry(s, entry);
    s.repeat = 0;
    s.last = kSentinel;
}

void first_pass(State& s, const std::vector<uint16_t>& inp, int n, uint32_t& consumed)
{
    const int end = n;
    int cursor = 0;
    uint64_t result = (2249744775ULL * static_cast<uint32_t>(n)) >> 32;
    consumed = 0;
    uint64_t quota = (result + ((static_cast<uint64_t>(n) - result) >> 1)) >> 7;
    while (static_cast<uint32_t>(quota) > 1) {
        const uint32_t limit = static_cast<uint32_t>(quota) - 1;
        uint32_t processed = 0;
        while (processed < limit) {
            uint64_t token = 0;
            uint8_t kind = 0, len = 0;
            if (!build_token(inp, cursor, end, token, kind, len))
                break;
            consumed += len;
            cursor += len;
            emit_first(s, cursor, end, inp, token, kind);
            ++processed;
        }
        result = (2249744775ULL * static_cast<uint32_t>(end - cursor)) >> 32;
        quota = (static_cast<uint32_t>(result) +
                 ((static_cast<uint32_t>(end - cursor) - static_cast<uint32_t>(result)) >> 1)) >>
                7;
    }
}

void second_pass(State& s, const std::vector<uint16_t>& inp, int start, int end)
{
    int cursor = start;
    while (cursor < end) {
        uint64_t token = 0;
        uint8_t kind = 0, len = 0;
        if (!build_token_second(inp, cursor, end, token, kind, len))
            break;
        s.total_units += len;
        cursor += len;
        emit_second(s, cursor, token, kind);
    }
    flush_second(s);
}

std::vector<uint16_t> encode_managed(const std::wstring& lowered)
{
    std::vector<uint16_t> inp;
    inp.reserve(lowered.size());
    for (wchar_t c : lowered)
        inp.push_back(static_cast<uint16_t>(c));
    State s;
    uint32_t first_consumed = 0;
    first_pass(s, inp, static_cast<int>(inp.size()), first_consumed);
    second_pass(s, inp, static_cast<int>(first_consumed), static_cast<int>(inp.size()));
    s.entries[0] = static_cast<uint64_t>(s.total_units) |
                   (static_cast<uint64_t>(s.entries.size()) << 32);
    std::vector<uint16_t> packed;
    for (uint64_t v : s.entries) {
        for (int sh = 0; sh < 64; sh += 16) {
            const uint16_t part = static_cast<uint16_t>(v >> sh);
            if (part != 0)
                packed.push_back(part);
        }
    }
    packed.push_back(0);
    return packed;
}

int mix_count_for(int byte_len)
{
    const int dword_len = byte_len >> 2;
    return ((byte_len & 4) == 0) ? dword_len : dword_len - 1;
}

void mix_a(const std::vector<uint32_t>& p, uint32_t count, const uint32_t md5[4],
           const uint32_t seed[4], uint32_t out_pair[2])
{
    const uint32_t md0 = md5[0] | 1U;
    const uint32_t md1 = (md5[1] | 1U) + 0x13DB0000U;
    uint32_t sum = 0, acc = 0;
    size_t i = 0;
    uint32_t loops = (((count - 2U) >> 1) + 1U);
    const uint32_t mul = md0 + seed[0];
    while (loops-- != 0) {
        acc += p[i];
        uint32_t x = acc;
        const uint32_t hi = x >> 16;
        i += 2;
        const uint32_t t = x * mul - hi * seed[3];
        const uint32_t ss = t * seed[1] + (t >> 16) * 0x689B6B9FU;
        const uint32_t part1 = ss * 0xEA970001U - (ss >> 16) * 0x3C101569U;
        const uint32_t w = p[i - 1] + part1;
        const uint32_t t2 = w * md1 - (w >> 16) * seed[2];
        const uint32_t temp = t2 * 0x59C3AF2DU - (t2 >> 16) * 0x2232E0F1U;
        acc = (temp >> 16) * 0x35BD1EC9U + temp * 0x1EC90001U;
        sum += part1 + acc;
    }
    out_pair[0] = acc;
    out_pair[1] = sum;
}

void mix_b(const std::vector<uint32_t>& p, uint32_t count, const uint32_t md5[4],
           const uint32_t seed[4], uint32_t out_pair[2])
{
    const uint32_t md1 = md5[1] | 1U;
    const uint32_t md0 = md5[0] | 1U;
    uint32_t sum = 0, acc = 0;
    size_t idx = 0;
    uint32_t loops = (((count - 2U) >> 1) + 1U);
    while (loops-- != 0) {
        const uint32_t x = p[idx] + acc;
        idx += 2;
        const uint32_t t = x * md0;
        const uint32_t a = t * 0xB1110000U - (t >> 16) * 0x30674EEFU;
        const uint32_t b = a * seed[2];
        uint32_t c = b - (a >> 16) * 0x78F7A461U;
        c = (c >> 16) * seed[0] - (a >> 16) * 0x164D0000U - b * 0x46930000U;
        const uint32_t d = (c >> 16) * 0x257E1D83U + c * 0x1D830000U;
        const uint32_t e = p[idx - 1] + d;
        const uint32_t f = e * md1;
        const uint32_t g = f * 0x16F50000U - (f >> 16) * 0x5D8BE90BU;
        const uint32_t h = (g >> 16) * seed[3];
        const uint32_t ii = g * 0x69010000U + h;
        const uint32_t j = ii * seed[1];
        const uint32_t k = ((0U - h) - g * 0x69010000U) >> 16;
        const uint32_t m = k * 0x7C932B89U - j;
        uint32_t nn = k * 0xF2310000U - (m >> 16) * 0x405B6097U;
        nn += j * 0x60970000U;
        acc = nn;
        sum += d + acc;
    }
    out_pair[0] = acc;
    out_pair[1] = sum;
}

std::string hash_from_packed(const std::vector<uint16_t>& packed)
{
    std::vector<uint8_t> bytes(packed.size() * 2);
    for (size_t i = 0; i < packed.size(); ++i) {
        bytes[2 * i] = static_cast<uint8_t>(packed[i]);
        bytes[2 * i + 1] = static_cast<uint8_t>(packed[i] >> 8);
    }
    uint32_t md5[4] = {};
    md5_bytes(bytes, md5);
    const int mix_count = mix_count_for(static_cast<int>(bytes.size()));
    const size_t dw_count = (packed.size() + 1) / 2;
    std::vector<uint32_t> dw(dw_count, 0);
    for (size_t i = 0; i < dw_count; ++i) {
        const uint32_t lo = packed[i * 2];
        const uint32_t hi = (i * 2 + 1 < packed.size()) ? packed[i * 2 + 1] : 0U;
        dw[i] = lo | (hi << 16);
    }
    uint32_t pa[2] = {}, pb[2] = {};
    if (mix_count >= 2) {
        mix_a(dw, static_cast<uint32_t>(mix_count), md5, kSeedA, pa);
        mix_b(dw, static_cast<uint32_t>(mix_count), md5, kSeedB, pb);
    }
    uint8_t final8[8];
    const uint32_t x0 = pa[0] ^ pb[0];
    const uint32_t x1 = pa[1] ^ pb[1];
    final8[0] = static_cast<uint8_t>(x0);
    final8[1] = static_cast<uint8_t>(x0 >> 8);
    final8[2] = static_cast<uint8_t>(x0 >> 16);
    final8[3] = static_cast<uint8_t>(x0 >> 24);
    final8[4] = static_cast<uint8_t>(x1);
    final8[5] = static_cast<uint8_t>(x1 >> 8);
    final8[6] = static_cast<uint8_t>(x1 >> 16);
    final8[7] = static_cast<uint8_t>(x1 >> 24);
    return base64_encode(final8, 8);
}

std::wstring ascii_lower(std::wstring s)
{
    for (wchar_t& c : s) {
        if (c >= L'A' && c <= L'Z')
            c = static_cast<wchar_t>(c - L'A' + L'a');
    }
    return s;
}

// ---- Registry and system helpers -------------------------------------------

bool reg_read_sz(HKEY root, const std::wstring& subkey, const wchar_t* name, std::wstring& out)
{
    out.clear();
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD size = 0;
    LSTATUS st = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
    if (st != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || size < sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::vector<wchar_t> buf(size / sizeof(wchar_t) + 1, L'\0');
    st = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buf.data()), &size);
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return false;
    out.assign(buf.data());
    return true;
}

bool reg_write_sz(HKEY root, const std::wstring& subkey, const wchar_t* name,
                  const std::wstring& value)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(root, subkey.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const LSTATUS st =
        RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                       static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

bool get_key_filetime(HKEY root, const std::wstring& subkey, FILETIME& ft)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    const LSTATUS st = RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                        nullptr, nullptr, nullptr, nullptr, &ft);
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

uint64_t filetime_ticks(const FILETIME& ft)
{
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

std::wstring ucl_timestamp_hex(const FILETIME& ft)
{
    const uint64_t ticks = filetime_ticks(ft);
    const uint64_t rounded = ticks - (ticks % 10000ULL);
    wchar_t buf[32];
    swprintf(buf, 32, L"%08x%08x", static_cast<unsigned>(rounded >> 32),
             static_cast<unsigned>(rounded & 0xFFFFFFFFULL));
    return buf;
}

std::wstring legacy_timestamp_hex(uint64_t ticks)
{
    const uint64_t minute = ticks - (ticks % 600000000ULL);
    wchar_t buf[32];
    swprintf(buf, 32, L"%08x%08x", static_cast<unsigned>(minute >> 32),
             static_cast<unsigned>(minute & 0xFFFFFFFFULL));
    return buf;
}

std::wstring current_user_sid()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    DWORD len = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &len);
    std::vector<BYTE> buf(len);
    std::wstring out;
    if (len > 0 && GetTokenInformation(token, TokenUser, buf.data(), len, &len)) {
        auto* tu = reinterpret_cast<TOKEN_USER*>(buf.data());
        LPWSTR str = nullptr;
        if (ConvertSidToStringSidW(tu->User.Sid, &str)) {
            out = str;
            LocalFree(str);
        }
    }
    CloseHandle(token);
    return out;
}

std::wstring read_machine_id()
{
    std::wstring id;
    if (!reg_read_sz(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\SQMClient", L"MachineId", id))
        return {};
    if (!id.empty() && id.front() == L'{')
        id.erase(id.begin());
    if (!id.empty() && id.back() == L'}')
        id.pop_back();
    return id;
}

DWORD hash_scheme_version(const std::wstring& sid)
{
    const std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\SystemProtectedUserData\\" +
                             sid + L"\\AnyoneRead\\AppDefaults";
    DWORD version = 0;
    DWORD size = sizeof(version);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"HashVersion", RRF_RT_REG_DWORD, nullptr,
                     &version, &size) != ERROR_SUCCESS)
        return 0;
    return version;
}

std::wstring read_utf16_file(const std::wstring& path)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return {};
    LARGE_INTEGER sz{};
    std::wstring out;
    if (GetFileSizeEx(f, &sz) && sz.QuadPart > 0 && sz.QuadPart < (64LL << 20)) {
        const size_t bytes = static_cast<size_t>(sz.QuadPart) & ~static_cast<size_t>(1);
        std::vector<wchar_t> buf(bytes / sizeof(wchar_t));
        DWORD read = 0;
        size_t done = 0;
        bool ok = true;
        while (done < bytes) {
            const DWORD chunk = static_cast<DWORD>(std::min<size_t>(bytes - done, 1u << 20));
            if (!ReadFile(f, reinterpret_cast<BYTE*>(buf.data()) + done, chunk, &read, nullptr) ||
                read != chunk) {
                ok = false;
                break;
            }
            done += chunk;
        }
        if (ok)
            out.assign(buf.data(), buf.size());
    }
    CloseHandle(f);
    return out;
}

size_t find_ignore_case(const std::wstring& hay, const std::wstring& needle)
{
    if (needle.empty() || needle.size() > hay.size())
        return std::wstring::npos;
    const size_t limit = hay.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        if (hay[i] != needle[0])
            continue;
        size_t j = 0;
        for (; j < needle.size(); ++j) {
            wchar_t a = hay[i + j];
            wchar_t b = needle[j];
            if (a >= L'A' && a <= L'Z')
                a = static_cast<wchar_t>(a - L'A' + L'a');
            if (b >= L'A' && b <= L'Z')
                b = static_cast<wchar_t>(b - L'A' + L'a');
            if (a != b)
                break;
        }
        if (j == needle.size())
            return i;
    }
    return std::wstring::npos;
}

std::wstring system_dll_path(const wchar_t* name)
{
    wchar_t dir[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return {};
    return std::wstring(dir, n) + L"\\" + name;
}

std::wstring salt_for_class(int cls)
{
    if (cls < 0 || cls > 2)
        return {};
    struct Cache {
        bool ready = false;
        std::wstring value;
    };
    static Cache cache[3];
    if (cache[cls].ready)
        return cache[cls].value;
    cache[cls].ready = true;
    const wchar_t* dlls[2] = { L"windows.storage.dll", L"shell32.dll" };
    for (const wchar_t* dll : dlls) {
        const std::wstring text = read_utf16_file(system_dll_path(dll));
        if (text.empty())
            continue;
        const size_t pos = find_ignore_case(text, kSaltGuids[cls]);
        if (pos == std::wstring::npos)
            continue;
        size_t start = pos;
        while (start > 0 && text[start - 1] != L'\0')
            --start;
        size_t end = pos;
        while (end < text.size() && text[end] != L'\0')
            ++end;
        if (end > start) {
            cache[cls].value = text.substr(start, end - start);
            break;
        }
    }
    return cache[cls].value;
}

std::wstring build_canonical(const std::wstring& assoc, const std::wstring& progid,
                             const std::wstring& sid, const std::wstring& machine_id,
                             const std::wstring& timestamp_hex)
{
    if (machine_id.empty())
        return {};
    const int cls = static_cast<int>(static_cast<unsigned>(machine_id.back())) % 3;
    const std::wstring salt = salt_for_class(cls);
    if (salt.empty())
        return {};
    const std::wstring fields[6] = { assoc, sid, progid, timestamp_hex, salt, machine_id };
    std::wstring out;
    for (int i = 0; i < 6; ++i)
        out += fields[kFieldOrder[cls][i]];
    return out;
}

std::wstring widen_ascii(const std::string& s)
{
    std::wstring out;
    out.reserve(s.size());
    for (char c : s)
        out.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return out;
}

// Returns 0 = verified, 1 = mismatch, 2 = no existing entries.
int verify_existing_ucl(const std::wstring& sid, const std::wstring& machine_id)
{
    const std::wstring root_path =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts";
    HKEY root = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, root_path.c_str(), 0, KEY_READ, &root) != ERROR_SUCCESS)
        return 2;
    int tested = 0;
    for (DWORD idx = 0;; ++idx) {
        wchar_t name[256];
        DWORD len = 256;
        const LSTATUS st =
            RegEnumKeyExW(root, idx, name, &len, nullptr, nullptr, nullptr, nullptr);
        if (st == ERROR_NO_MORE_ITEMS)
            break;
        if (st != ERROR_SUCCESS)
            continue;
        const std::wstring assoc(name, len);
        const std::wstring base =
            root_path + L"\\" + assoc + L"\\UserChoiceLatest";
        std::wstring hash;
        if (!reg_read_sz(HKEY_CURRENT_USER, base, L"Hash", hash) || hash.empty())
            continue;
        std::wstring progid;
        if (!reg_read_sz(HKEY_CURRENT_USER, base + L"\\ProgId", L"ProgId", progid) ||
            progid.empty())
            continue;
        FILETIME ft{};
        if (!get_key_filetime(HKEY_CURRENT_USER, base + L"\\ProgId", ft))
            continue;
        const std::wstring canon =
            build_canonical(assoc, progid, sid, machine_id, ucl_timestamp_hex(ft));
        if (canon.empty())
            continue;
        ++tested;
        if (widen_ascii(assoc_hash::compute_userchoice_latest_hash(canon)) == hash) {
            RegCloseKey(root);
            return 0;
        }
    }
    RegCloseKey(root);
    return tested == 0 ? 2 : 1;
}

bool write_ucl(const std::wstring& ext, const std::wstring& progid, const std::wstring& sid,
               const std::wstring& machine_id)
{
    const std::wstring base =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + ext +
        L"\\UserChoiceLatest";
    const std::wstring progid_key = base + L"\\ProgId";
    RegDeleteTreeW(HKEY_CURRENT_USER, progid_key.c_str());
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, progid_key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                        &key, nullptr) != ERROR_SUCCESS)
        return false;
    const LSTATUS st =
        RegSetValueExW(key, L"ProgId", 0, REG_SZ, reinterpret_cast<const BYTE*>(progid.c_str()),
                       static_cast<DWORD>((progid.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (st != ERROR_SUCCESS)
        return false;
    FILETIME ft{};
    if (!get_key_filetime(HKEY_CURRENT_USER, progid_key, ft))
        return false;
    const std::wstring canon =
        build_canonical(ext, progid, sid, machine_id, ucl_timestamp_hex(ft));
    if (canon.empty())
        return false;
    const std::wstring hash = widen_ascii(assoc_hash::compute_userchoice_latest_hash(canon));
    return reg_write_sz(HKEY_CURRENT_USER, base, L"Hash", hash) &&
           reg_write_sz(HKEY_CURRENT_USER, base, L"ProgId", progid);
}

std::wstring user_experience_string()
{
    static bool loaded = false;
    static std::wstring cached;
    if (!loaded) {
        loaded = true;
        const std::wstring text = read_utf16_file(system_dll_path(L"shell32.dll"));
        if (!text.empty()) {
            const std::wstring search = L"User Choice set via Windows User Experience";
            const size_t pos = find_ignore_case(text, search);
            if (pos != std::wstring::npos) {
                size_t end = pos;
                while (end < text.size() && text[end] != L'}')
                    ++end;
                if (end < text.size())
                    cached = text.substr(pos, end - pos + 1);
            }
        }
        if (cached.empty())
            cached = L"User Choice set via Windows User Experience "
                     L"{D18B6DD5-6124-4341-9318-804003BAFA0B}";
    }
    return cached;
}

bool write_legacy(const std::wstring& ext, const std::wstring& progid, const std::wstring& sid)
{
    const std::wstring base =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + ext +
        L"\\UserChoice";
    const std::wstring ue = user_experience_string();
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    uint64_t ticks = filetime_ticks(now);
    for (int attempt = 0; attempt < 3; ++attempt) {
        const std::wstring ts = legacy_timestamp_hex(ticks);
        const std::wstring base_info = ascii_lower(ext + sid + progid + ts + ue);
        const std::wstring hash = widen_ascii(assoc_hash::compute_legacy_hash(base_info));
        if (hash.empty())
            return false;
        RegDeleteTreeW(HKEY_CURRENT_USER, base.c_str());
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, base.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr,
                            &key, nullptr) != ERROR_SUCCESS)
            return false;
        const LSTATUS st1 =
            RegSetValueExW(key, L"Hash", 0, REG_SZ, reinterpret_cast<const BYTE*>(hash.c_str()),
                           static_cast<DWORD>((hash.size() + 1) * sizeof(wchar_t)));
        const LSTATUS st2 =
            RegSetValueExW(key, L"ProgId", 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(progid.c_str()),
                           static_cast<DWORD>((progid.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
        if (st1 != ERROR_SUCCESS || st2 != ERROR_SUCCESS)
            return false;
        FILETIME written{};
        if (!get_key_filetime(HKEY_CURRENT_USER, base, written))
            return false;
        if (legacy_timestamp_hex(filetime_ticks(written)) == ts)
            return true;
        ticks = filetime_ticks(written);
    }
    return false;
}

} // namespace

namespace assoc_hash {

std::string compute_userchoice_latest_hash(const std::wstring& canonical_input)
{
    return hash_from_packed(encode_managed(ascii_lower(canonical_input)));
}

std::string compute_legacy_hash(const std::wstring& base_info)
{
    std::vector<uint16_t> units;
    units.reserve(base_info.size() + 1);
    for (wchar_t c : base_info)
        units.push_back(static_cast<uint16_t>(c));
    units.push_back(0);
    if (mix_count_for(static_cast<int>(units.size() * 2)) < 2)
        return {};
    return hash_from_packed(units);
}

namespace {

struct MachineContext {
    std::wstring sid;
    std::wstring machine_id;
    DWORD version = 0;
    bool valid = false;
};

bool compute_machine_context(MachineContext& ctx)
{
    ctx = MachineContext{};
    ctx.sid = current_user_sid();
    if (ctx.sid.empty())
        return false;
    ctx.version = hash_scheme_version(ctx.sid);
    if (ctx.version > 1)
        return false; // Unknown future scheme: never write a wrong hash.
    if (ctx.version >= 1) {
        ctx.machine_id = read_machine_id();
        if (ctx.machine_id.empty())
            return false;
        if (verify_existing_ucl(ctx.sid, ctx.machine_id) == 1)
            return false; // Live hashes do not match this implementation.
    }
    ctx.valid = true;
    return true;
}

// Cache the verified machine context for the process (one SID/scheme/machine
// id lookup and one UserChoiceLatest verification scan per process instead of
// per extension). Failures are not cached.
bool init_machine_context(MachineContext& ctx)
{
    static std::mutex mutex;
    static MachineContext cached;
    static bool have_cached = false;
    std::lock_guard<std::mutex> lock(mutex);
    if (have_cached) {
        ctx = cached;
        return true;
    }
    MachineContext fresh;
    if (!compute_machine_context(fresh))
        return false;
    cached = fresh;
    have_cached = true;
    ctx = fresh;
    return true;
}

std::wstring effective_progid(const wchar_t* ext)
{
    const std::wstring name(ext ? ext : L"");
    const std::wstring fe =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + name;
    std::wstring value;
    if (reg_read_sz(HKEY_CURRENT_USER, fe + L"\\UserChoiceLatest\\ProgId", L"ProgId", value) ||
        reg_read_sz(HKEY_CURRENT_USER, fe + L"\\UserChoiceLatest", L"ProgId", value) ||
        reg_read_sz(HKEY_CURRENT_USER, fe + L"\\UserChoice", L"ProgId", value) ||
        reg_read_sz(HKEY_CURRENT_USER, L"Software\\Classes\\" + name, L"", value) ||
        reg_read_sz(HKEY_CLASSES_ROOT, name, L"", value))
        return value;
    return {};
}

bool write_default_internal(const wchar_t* ext, const std::wstring& progid,
                            const MachineContext& ctx)
{
    if (!ext || !*ext || progid.empty() || !ctx.valid)
        return false;
    if (ctx.version >= 1)
        return write_ucl(ext, progid, ctx.sid, ctx.machine_id);
    return write_legacy(ext, progid, ctx.sid);
}

bool clear_default_internal(const wchar_t* ext, const std::wstring& progid)
{
    if (!ext || !*ext || progid.empty())
        return false;
    const std::wstring base =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + std::wstring(ext);
    bool changed = false;
    std::wstring latest;
    if (!reg_read_sz(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest\\ProgId", L"ProgId", latest))
        reg_read_sz(HKEY_CURRENT_USER, base + L"\\UserChoiceLatest", L"ProgId", latest);
    if (!latest.empty() && _wcsicmp(latest.c_str(), progid.c_str()) == 0) {
        RegDeleteTreeW(HKEY_CURRENT_USER, (base + L"\\UserChoiceLatest").c_str());
        changed = true;
    }
    std::wstring legacy;
    if (reg_read_sz(HKEY_CURRENT_USER, base + L"\\UserChoice", L"ProgId", legacy) &&
        _wcsicmp(legacy.c_str(), progid.c_str()) == 0) {
        RegDeleteTreeW(HKEY_CURRENT_USER, (base + L"\\UserChoice").c_str());
        changed = true;
    }
    return changed;
}

} // namespace

bool set_default(const wchar_t* ext, const std::wstring& progid)
{
    if (!ext || !*ext || progid.empty())
        return false;
    MachineContext ctx;
    if (!init_machine_context(ctx))
        return false;
    const bool ok = write_default_internal(ext, progid, ctx);
    if (ok)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
    return ok;
}

bool clear_default(const wchar_t* ext, const std::wstring& progid)
{
    const bool changed = clear_default_internal(ext, progid);
    if (changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
    return changed;
}

bool apply_defaults_batch(const std::vector<DefaultRequest>& requests,
                          std::vector<bool>& results, bool notify)
{
    results.assign(requests.size(), false);
    std::vector<bool> skip(requests.size(), false);
    bool needs_context = false;
    for (size_t i = 0; i < requests.size(); ++i) {
        const DefaultRequest& r = requests[i];
        if (!r.enable || r.ext.empty() || r.progid.empty())
            continue;
        const std::wstring current = effective_progid(r.ext.c_str());
        if (!current.empty() && _wcsicmp(current.c_str(), r.progid.c_str()) == 0) {
            skip[i] = true;
            results[i] = true;
        } else {
            needs_context = true;
        }
    }
    MachineContext ctx;
    if (needs_context && !init_machine_context(ctx))
        ctx.valid = false; // enables fail; disables below can still clear keys
    bool any_changed = false;
    for (size_t i = 0; i < requests.size(); ++i) {
        const DefaultRequest& r = requests[i];
        if (r.enable) {
            if (skip[i])
                continue;
            const bool ok = write_default_internal(r.ext.c_str(), r.progid, ctx);
            results[i] = ok;
            any_changed = any_changed || ok;
        } else {
            const bool ok = clear_default_internal(r.ext.c_str(), r.progid);
            results[i] = ok;
            any_changed = any_changed || ok;
        }
    }
    if (notify && any_changed)
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
    return any_changed;
}

} // namespace assoc_hash
