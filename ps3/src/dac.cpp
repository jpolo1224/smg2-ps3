// The sound chip's program of Super Mario Galaxy 1 and 2 ("DAC", of Nintendo's Zelda family): its mails, its voices and
// its mixer, 80 samples at a time. Follows Dolphin's version of the program (Source/Core/Core/HW/DSPHLE/UCodes/Zelda.cpp,
// GPL-2.0-or-later) and Faceship's version of that (crates/audio/src/dac, GPL-3.0): sums that grow too large stop at the
// end of the range, and what the game mixes for speakers behind the player is left out.
// tools/dac compares it with Faceship's on the builder's computer.
#include "dac.h"
#ifdef DAC_SPU
#include "../spu/memory.h"
#elif !defined DAC_HOST
#include "dac_memory.h"
#endif
#include "dac_vec.h"
#include <string.h>

namespace {
constexpr int FRAME = 80, GROUP = 16, RAW = 0x510 + 16;
typedef int16_t Buffer[FRAME];
inline uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
inline int16_t sat(int64_t v) { return int16_t(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }
inline int16_t sat(int32_t v) { return int16_t(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

// ---- the mixing buffers, which the game names by where they are in the chip's memory
enum { FL, FR, BL, BR, FL_REVERB, FR_REVERB, BL_REVERB, BR_REVERB, REVERB0, REVERB1, UNK0, UNK1, UNK2, BUFFERS };
Buffer s_buf[BUFFERS] __attribute__((aligned(16)));
int buffer(uint32_t id) {
    switch (id) {
        case 0x0D00: return FL; case 0x0D60: return FR; case 0x0F40: return BL; case 0x0CA0: return BR; case 0x0E80: return FL_REVERB; case 0x0EE0: return FR_REVERB;
        case 0x0C00: return BL_REVERB; case 0x0C50: return BR_REVERB; case 0x0DC0: return REVERB0; case 0x0E20: return REVERB1; case 0x09A0: return UNK0; case 0x0FA0: return UNK1; case 0x0B00: return UNK2;
    }
    return -1;
}
constexpr int REVERBS[4] = {REVERB0, REVERB1, FL_REVERB, FR_REVERB};

// ---- a voice: 0xC0 words of the game's. The first 0x80 are the program's own and are written back
enum { ENABLED = 0, DONE = 1, RATIO = 2, RESET = 4, END_REACHED = 5, CONSTANT = 6, CHANNELS = 8, POSITION = 0x28, REVERB = 0x29, VOLUME = 0x2A, VOLUME_TO = 0x2B, PLACED = 0x2C,
    FRACTION = 0x30, DECODED = 0x32, CONSTANT_IS = 0x33, AT = 0x34, TO_LOOP = 0x36, ADDRESS = 0x38, LEFT = 0x3A, HISTORY = 0x3C, BQ_X1 = 0x54, BQ_X2, BQ_Y1, BQ_Y2, AFC = 0x58, AFC_Y2 = 0x66, AFC_Y1 = 0x67, LP_Y1 = 0x68, LP_X1 = 0x69,
    SOURCE = 0x80, LOOPS = 0x81, LOOP_Y1 = 0x82, LOOP_Y2 = 0x83, FILTERS = 0x84, ENDS = 0x85, LOOP_AT = 0x88, LENGTH = 0x8A, BASE = 0x8C, BQ_B1 = 0xA4, BQ_B2, BQ_A1, BQ_A2, LP = 0xA8, WORDS = 0xC0, KEPT = 0x80 };
struct Voice {
    uint16_t w[WORDS];
    int16_t s(int i) const { return int16_t(w[i]); }
    uint32_t l(int i) const { return uint32_t(w[i]) << 16 | w[i + 1]; }
    void l(int i, uint32_t v) { w[i] = uint16_t(v >> 16); w[i + 1] = uint16_t(v); }
};

uint32_t s_left, s_right, s_voices, s_samples, s_reverbs; uint16_t s_volume; bool s_prepared;
int16_t s_sine[0x80], s_patterns[0x100], s_taps[0x100] __attribute__((aligned(16))), s_afc[0x20], s_reverbLast[4][8]; uint16_t s_reverbAt[4];

void said(uint32_t what, uint32_t which) {
    static uint32_t seen[32]; static unsigned n; const uint32_t k = what << 16 | which;
    for (unsigned i = 0; i < n; i++) if (seen[i] == k) return;
    if (n < 32) { seen[n++] = k; dac_log(what, which); }
}
// The buffers, `in` and what is added lie at multiples of 16 bytes, and all of them are a whole number of eights long.
void ramp(Buffer& to, const Buffer& from, int32_t v, int32_t step) {
    if (!v && !step) return;
    if (!step) { const V16 h = v_all(int16_t(v >> 16)); for (int i = 0; i < FRAME; i += 8) v_st(v_adds(v_ld(to + i), v_mulhi(v_ld(from + i), h)), to + i); return; }
    V32 a = v_line(v, step), b = v_line(int32_t(uint32_t(v) + uint32_t(step) * 4), step); const V32 on = v_all32(int32_t(uint32_t(step) * 8));
    for (int i = 0; i < FRAME; i += 8) { v_st(v_adds(v_ld(to + i), v_mulhi(v_ld(from + i), v_highs(a, b))), to + i); a = v_addw(a, on); b = v_addw(b, on); }
}
void add(int16_t* to, const int16_t* from, int n, int16_t v) { const V16 h = v_all(v); for (int i = 0; i < n; i += 8) v_st(v_adds(v_ld(to + i), v_mul15(v_ld(from + i), h)), to + i); }
void scale(Buffer& b, uint16_t v, int whole) { for (int i = 0; i < FRAME; i += 8) v_st(v_scale(v_ld(b + i), v, 16 - whole), b + i); }

// ---- the reverb: four rings in the game's memory
void reverb(bool after) {
    if (!s_reverbs) return;
    for (int k = 0; k < 4; k++) {
        uint16_t p[16]; if (!dac_read(s_reverbs + 32 * k, p, 16) || !p[0]) continue;
        const uint32_t block = s_reverbAt[k], at = (uint32_t(p[2]) << 16 | p[3]) + block * FRAME * 2; Buffer& own = s_buf[REVERBS[k]];
        if (after) { dac_write(at, reinterpret_cast<uint16_t*>(own), FRAME); s_reverbAt[k] = p[1] ? uint16_t((block + 1) % p[1]) : 0; continue; }
        int16_t b[FRAME + 8] __attribute__((aligned(16))), to8[8] __attribute__((aligned(16))); memcpy(b, s_reverbLast[k], 16);
        if (!dac_read(at, reinterpret_cast<uint16_t*>(b + 8), FRAME)) memset(b + 8, 0, FRAME * 2);
        memcpy(s_reverbLast[k], b + FRAME, 16);
        // a place in b is written once nobody reads it any more: the eight before the next eight are done
        const auto filter = [&] { memcpy(to8, p + 8, 16); const V16 c = v_ld(to8); for (int i = 0; i < FRAME; i += 8) { int16_t o[8] __attribute__((aligned(16))); v_fir15(b + i, c, o); v_st(v_ld(o), b + i); } };
        if (p[0] & 1) filter();
        for (int d = 0; d < 2; d++) {
            const uint32_t id = p[4 + 2 * d]; if (!id) continue;
            const int to = buffer(id);
            if (to >= 0) add(s_buf[to], b, FRAME, int16_t(p[5 + 2 * d]));
            else if (id != 0xDC8 && id != 0xE28 && id != 0xE88 && id != 0xEE8) said(DAC_NO_REVERB, id);
        }
        if (p[0] & 2) filter();
        memcpy(own, b, sizeof own);
    }
}
void prepare() {
    if (s_prepared) return;
    s_prepared = true;
    memset(s_buf[FL], 0, sizeof(Buffer)); memset(s_buf[FR], 0, sizeof(Buffer));
    scale(s_buf[BL], 0x6784, 1); scale(s_buf[BR], 0x6784, 1);
    reverb(false);
    const int16_t fold = int16_t(0xB820);
    add(s_buf[FL_REVERB], s_buf[BL_REVERB], FRAME, 0x7FFF); add(s_buf[FR_REVERB], s_buf[BL_REVERB], FRAME, fold);
    add(s_buf[FL_REVERB], s_buf[BR_REVERB] + 0x28, 0x28, fold); add(s_buf[FR_REVERB], s_buf[BR_REVERB] + 0x28, 0x28, 0x7FFF);
    memset(s_buf[BL_REVERB], 0, sizeof(Buffer)); memset(s_buf[BR_REVERB], 0, sizeof(Buffer));
    // two of the four patterns are noise
    int16_t* p = s_patterns + 0x80; int32_t b = p[0x3E], a = p[0x3F];
    for (int i = 0; i < 0x40; i += 2) {
        uint32_t v = uint32_t(b * a) - (uint32_t(int32_t(p[i])) << 16); b = a; a = p[i]; p[i] = int16_t(int32_t(v) >> 16);
        v = (uint32_t(b * a) + (uint32_t(int32_t(p[i + 1])) << 16)) * 2; b = a; a = p[i + 1]; p[i + 1] = int16_t(int32_t(v) >> 16);
    }
    p = s_patterns + 0xC0; b = p[0x3E]; a = p[0x3F];
    const int32_t t = int32_t(uint32_t(a * b) + (uint32_t(b) << 16) + uint32_t(a)) >> 16; const int32_t step = ((p[0] + t) & 0x1FF) | 0x2000;
    for (int i = 0; i < 0x40; i++) p[i] = int16_t(a + (i + 1) * step);
}

// ---- where a voice's samples come from
void decode(Voice& v, int16_t* out, int blocks) {
    const int size = v.w[SOURCE]; const uint32_t at = v.l(ADDRESS); v.l(ADDRESS, at + blocks * size);
    static const uint8_t none[16] = {}; const uint8_t* p = dac_bytes(s_samples + at, blocks * size); const bool there = p;
    int32_t y1 = v.s(AFC_Y1), y2 = v.s(AFC_Y2);
    for (; blocks; blocks--) {
        if (!there) p = none;
        const int head = *p++; const int32_t scale = int16_t(1u << (head >> 4)), c1 = s_afc[2 * (head & 15)], c2 = s_afc[2 * (head & 15) + 1];
        for (int i = 0; i < 16; i++) {
            const int n = size == 9 ? int16_t(uint16_t((i & 1 ? p[i >> 1] : p[i >> 1] >> 4) << 12)) >> 1 : int16_t(uint16_t((p[i >> 2] >> (6 - 2 * (i & 3))) << 14)) >> 1;
            const int32_t u = scale * n, w = y1 * c1, x = y2 * c2; int32_t t = ((u >> 2) + (w >> 2) + (x >> 2) + (((u & 3) + (w & 3) + (x & 3)) >> 2)) >> 9; if (uint32_t(t + 32768) > 65535) t = t < 0 ? -32768 : 32767; const int32_t y = t;
            *out++ = int16_t(y); y2 = y1; y1 = y;
        }
        p += size - 1;
    }
    v.w[AFC_Y1] = uint16_t(y1); v.w[AFC_Y2] = uint16_t(y2);
}
void compressed(Voice& v, int16_t* to, uint32_t want) {
    if (v.w[RESET]) { v.w[AFC_Y1] = v.w[AFC_Y2] = v.w[DECODED] = 0; v.l(LEFT, v.l(LENGTH)); v.l(ADDRESS, v.l(BASE)); }
    if (v.w[DONE]) { memset(to, 0, want * 2); return; }
    if (v.w[DECODED] > 16) v.w[DECODED] = 16;
    for (;;) {
        const uint32_t had = v.w[DECODED], n = least(had, want);
        for (uint32_t i = 0; i < n; i++) *to++ = v.s(AFC + 16 - had + i);
        v.w[DECODED] = uint16_t(had - n); want -= n;
        if (!want) return;
        const uint32_t left = v.l(LEFT);
        if (want <= left) {
            const uint32_t blocks = (want + 15) >> 4, got = blocks << 4;
            if (got < left) { v.w[DECODED] = uint16_t(got - want); v.l(LEFT, left - got); } else { v.w[DECODED] = uint16_t(left - want); v.l(LEFT, 0); }
            decode(v, to, int(blocks));
            if (const int over = v.w[DECODED]) {
                memcpy(v.w + AFC, to + got - 16, 32);
                const uint32_t length = v.l(LENGTH);
                if (!v.l(LEFT) && length) { int from = AFC + int((length + 15) & 15); for (int i = 0; i < over; i++, from--) v.w[AFC + 15 - i] = v.w[from]; }
            }
            return;
        }
        if (left) { want -= left; decode(v, to, int((left + 15) >> 4)); to += left; }
        if (!v.w[LOOPS]) { v.w[DONE] = 1; memset(to, 0, want * 2); return; }
        const uint32_t loop = v.l(LOOP_AT); v.l(ADDRESS, v.l(BASE) + (loop >> 4) * v.w[SOURCE]);
        v.w[AFC_Y2] = v.w[LOOP_Y2]; v.w[AFC_Y1] = v.w[LOOP_Y1];
        int16_t b[16]; decode(v, b, 1); memcpy(v.w + AFC, b, 32);
        const uint32_t rest = 16 - (loop & 15); v.w[DECODED] = uint16_t(rest); v.l(LEFT, v.l(LENGTH) - rest - loop);
    }
}
void plain(Voice& v, int16_t* to, uint32_t want, int bytes) {
    if (v.w[DONE]) { memset(to, 0, want * 2); return; }
    const auto from = [&](uint32_t at) { v.l(LEFT, v.l(LENGTH) - at); v.l(ADDRESS, v.l(BASE) + at * bytes); };
    if (v.w[RESET]) from(v.l(AT));
    v.w[END_REACHED] = 0;
    for (int idle = 0; want;) {
        if (v.w[END_REACHED]) { v.w[END_REACHED] = 0; if (!v.w[LOOPS]) { memset(to, 0, want * 2); v.w[DONE] = 1; return; } const uint32_t at = v.l(LOOP_AT); v.l(AT, at); from(at); }
        const uint32_t n = least(v.l(LEFT), want); idle = n ? 0 : idle + 1;
        if (idle > 2) { memset(to, 0, want * 2); v.w[DONE] = 1; return; }  // a loop of no length
        const uint32_t at = s_samples + v.l(ADDRESS);
        if (bytes == 2) { if (!dac_read(at, reinterpret_cast<uint16_t*>(to), n)) memset(to, 0, n * 2); }
        else if (const uint8_t* p = dac_bytes(at, n)) for (uint32_t i = 0; i < n; i++) to[i] = int16_t(p[i] << 8); else memset(to, 0, n * 2);
        v.l(LEFT, v.l(LEFT) - n); v.l(ADDRESS, v.l(ADDRESS) + n * bytes); to += n; want -= n;
        if (!v.l(LEFT)) v.w[END_REACHED] = 1;
    }
}
void streamed(Voice& v, int16_t* to, uint32_t want) {
    const auto read = [](uint32_t at, int16_t* o, uint32_t n) { if (n && !dac_read(at, reinterpret_cast<uint16_t*>(o), n)) memset(o, 0, n * 2); };
    const uint32_t pos = v.w[AT], at = v.l(BASE) + pos * 2, left = v.l(LEFT);
    if (want > left) {
        read(at, to, left); const int16_t last = left ? to[left - 1] : 0; for (uint32_t i = left; i < want; i++) to[i] = last;
        v.w[AT] = uint16_t(pos + left); v.l(LEFT, 0); v.w[DONE] = 1; return;
    }
    v.l(LEFT, left - want); const uint32_t before = v.w[TO_LOOP] = uint16_t(v.w[LENGTH] - pos);
    if (want <= before) { read(at, to, want); v.w[AT] = uint16_t(pos + want); return; }
    read(at, to, before); v.w[AT] = uint16_t(want - before); read(v.l(LOOP_AT), to + before, want - before);
}
void resample(Voice& v, const int16_t* raw, Buffer& out) {
    const uint32_t ratio = v.w[RATIO]; uint32_t pos = v.w[FRACTION];
    if (ratio >> 12 >= 4) for (int i = 0; i < FRAME; i++) { pos += ratio; out[i] = raw[pos >> 12]; }
    else for (int i = 0; i < FRAME; i += 8) {
        const int16_t *c[8], *r[8];
        for (int k = 0; k < 8; k++, pos += ratio) { c[k] = s_taps + ((pos & 0xFFF) >> 6) * 4; r[k] = raw + (pos >> 12); }
        v_dots15(r, c, out + i);
    }
    memcpy(v.w + HISTORY, raw + (pos >> 12), 8); v.w[CONSTANT_IS] = uint16_t(out[FRAME - 1]); v.w[FRACTION] = uint16_t(pos & 0xFFF);
}
void samples(Voice& v, Buffer& out) {
    if (v.w[CONSTANT]) { for (int16_t& o : out) o = v.s(CONSTANT_IS); return; }
    const uint32_t ratio = v.w[RATIO], source = v.w[SOURCE], want = (v.w[FRACTION] + FRAME * ratio) >> 12;
    int16_t raw[4 + RAW + 8] __attribute__((aligned(16))); memcpy(raw, v.w + HISTORY, 8);
    int pattern = -1; bool bent = false;
    switch (source) {
        case 0: case 3: {
            const int by = source ? 2 : 1; const uint32_t mask = (1u << by) - 1, step = ratio << (by - 1); uint32_t pos = uint32_t(v.w[FRACTION]) << by;
            for (int16_t& o : out) { o = pos >> 16 & mask ? int16_t(0xC000) : 0x4000; pos += step; }
            v.w[FRACTION] = uint16_t(pos >> by); return;
        }
        case 1: { uint32_t pos = v.w[FRACTION]; for (int16_t& o : out) { o = int16_t(pos); pos += ratio >> 1; } v.w[FRACTION] = uint16_t(pos); return; }
        case 7: pattern = 0; break; case 10: pattern = 0; bent = true; break; case 4: pattern = 1; break; case 11: pattern = 2; break; case 12: pattern = 3; break;
        case 5: case 9: compressed(v, raw + 4, want); break;
        case 8: plain(v, raw + 4, want, 1); break;
        case 16: plain(v, raw + 4, want, 2); break;
        case 33: streamed(v, raw + 4, want); break;
        default: said(DAC_NO_SOURCE, source); memset(out, 0, sizeof out); return;
    }
    if (pattern < 0) { resample(v, raw, out); return; }
    uint32_t pos = uint32_t(v.w[FRACTION]) << 6;
    for (int i = 0; i < FRAME; i++) {
        const uint32_t k = pattern * 0x40 + (pos >> 16); out[i] = k < 0x100 ? s_patterns[k] : 0;
        pos = (pos + (ratio << 5)) % (0x40u << 16);
        if (bent) pos = ((pos << 10) + uint32_t(s_buf[BR][i]) * ratio) >> 10;
    }
    v.w[FRACTION] = uint16_t(pos >> 6);
}

// ---- a voice into the buffers
void place(Voice& v, const Buffer& in) {
    if (v.w[ENDS]) { const int16_t to = int16_t(v.s(VOLUME) / 2); v.w[VOLUME_TO] = uint16_t(to); if (!to) v.w[DONE] = 1; }
    const uint32_t x = v.w[POSITION] >> 8 & 0x7F, y = v.w[POSITION] & 0x7F;
    const int32_t right = s_sine[x], back = s_sine[y], left = s_sine[x ^ 0x7F], front = s_sine[y ^ 0x7F], now = v.s(VOLUME), change = int16_t(v.s(VOLUME_TO) - now), wet = v.s(REVERB);
    const int16_t part[4] = {int16_t(left * front >> 15), int16_t(left * back >> 15), int16_t(right * front >> 15), int16_t(right * back >> 15)};
    static constexpr int DRY[4] = {FL, BL, FR, BR}, WET[4] = {FL_REVERB, BL_REVERB, FR_REVERB, BR_REVERB};
    int16_t vol[4], step[4];
    for (int i = 0; i < 4; i++) {
        step[i] = int16_t(int32_t(uint16_t(part[i])) * change >> 15); vol[i] = int16_t(part[i] * now >> 15);
        ramp(s_buf[DRY[i]], in, int32_t(vol[i]) * 65536, int32_t(step[i]) * 65536 / FRAME);
    }
    for (int i = 0; i < 4; i++) ramp(s_buf[WET[i]], in, int32_t(int16_t(vol[i] * wet >> 15)) * 65536, int32_t(int16_t(step[i] * wet >> 15)) * 65536 / FRAME);
    v.w[VOLUME] = v.w[VOLUME_TO];
}
void mix(Voice& v, const Buffer& in) {
    if (v.w[ENDS]) { bool quiet = true; for (int i = 0; i < 6; i++) { uint16_t* c = v.w + CHANNELS + 4 * i; const int16_t to = int16_t(int16_t(c[2]) / 2); c[1] = uint16_t(to); quiet &= !to; } if (quiet) v.w[DONE] = 1; }
    for (int i = 0; i < 6; i++) {
        uint16_t* c = v.w + CHANNELS + 4 * i; if (!c[0]) continue;
        const int32_t now = int16_t(c[2]), step = int32_t(int16_t(int16_t(c[1]) - now)) * 65536 / FRAME; if (!now && !step) continue;
        const int to = buffer(c[0]); if (to < 0) { said(DAC_NO_BUFFER, c[0]); continue; }
        ramp(s_buf[to], in, now * 65536, step); c[2] = uint16_t(int32_t(uint32_t(now * 65536) + uint32_t(step) * FRAME) >> 16);
    }
}
void voice(uint32_t n) {
    const uint32_t at = s_voices + n * WORDS * 2; Voice v;
#ifdef DAC_SPU
    if (!dac_read(at, v.w, WORDS) || !v.w[ENABLED] || v.w[DONE]) return;
#else
    uint16_t on[2]; if (!dac_read(at, on, 2) || !on[0] || on[1] || !dac_read(at, v.w, WORDS)) return;
#endif
    Buffer in __attribute__((aligned(16))); samples(v, in);
    if (const int32_t k = v.w[LP]) {
        int32_t y1 = v.w[RESET] ? 0 : v.s(LP_Y1), x1 = v.w[RESET] ? 0 : v.s(LP_X1);
        for (int16_t& s : in) { const int32_t x = s; s = k < 0x4000 ? sat(((x - x1) * k >> 7) + y1) : sat((int64_t(x - x1) * k >> 7) + y1); y1 = s; x1 = x; }
        v.w[LP_Y1] = uint16_t(y1); v.w[LP_X1] = uint16_t(x1);
    }
    if (v.w[FILTERS] & 0x20 && (v.w[BQ_A2] || v.w[BQ_A1] || v.w[BQ_B2] || v.w[BQ_B1] != 0x7FFF)) {
        const int32_t b1 = v.s(BQ_B1), b2 = v.s(BQ_B2), a1 = v.s(BQ_A1), a2 = v.s(BQ_A2); int32_t x1 = v.s(BQ_X1), x2 = v.s(BQ_X2), y1 = v.s(BQ_Y1), y2 = v.s(BQ_Y2);
        for (int16_t& s : in) { const int32_t x = s; const int32_t p = b1 * x1, q = b2 * x2, u = a1 * y1, w = a2 * y2; s = sat(((p >> 2) + (q >> 2) + (u >> 2) + (w >> 2) + (((p & 3) + (q & 3) + (u & 3) + (w & 3)) >> 2)) >> 13); x2 = x1; x1 = x; y2 = y1; y1 = s; }
        v.w[BQ_X1] = uint16_t(x1); v.w[BQ_X2] = uint16_t(x2); v.w[BQ_Y1] = uint16_t(y1); v.w[BQ_Y2] = uint16_t(y2);
    }
    if (v.w[PLACED]) place(v, in); else mix(v, in);
    if (!v.w[CONSTANT]) v.w[RESET] = 0;
    dac_write(at, v.w, KEPT);
}
void finish() {
    scale(s_buf[FL], s_volume, 4); scale(s_buf[FR], s_volume, 4);
    dac_write(s_left, reinterpret_cast<uint16_t*>(s_buf[FL]), FRAME); dac_write(s_right, reinterpret_cast<uint16_t*>(s_buf[FR]), FRAME);
    s_left += FRAME * 2; s_right += FRAME * 2;
    reverb(true); s_prepared = false;
}

// ---- the mails. A command is its length, then its words. While a sound is mixed the game lets voices in 16 at a time
enum { WAITS, MIXES, LISTENS, HALTED } s_state; uint32_t s_expects, s_let, s_commands[64], s_get, s_put, s_pending, s_frames, s_count, s_frame, s_voice, s_next; uint16_t s_which[256]; bool s_may;
uint32_t word() { if (s_get == s_put) return 0; const uint32_t v = s_commands[s_get]; s_get = (s_get + 1) % 64; return v; }
void answer(uint32_t what) { dac_say(0xDCD10004u, true); dac_say(0xF3550000u | (what & 0xFFFF), false); }
void halt(uint32_t mail) { dac_log(DAC_HALTS, mail); s_state = HALTED; }
void render() {
    for (; s_frame < s_frames; s_frame++) {
        if (!s_voice) prepare();
        const uint32_t n = least(s_count, 256 * GROUP);
        for (; s_voice < n; s_voice++) { if (s_voice >= s_let) return; if (s_which[s_voice >> 4] >> (15 - (s_voice & 15)) & 1) voice(s_voice); }
        answer(0xFF00 | s_frame); finish(); s_voice = 0; s_let = 0;
    }
    dac_say(0xDCD10005u, true); s_may = false;
}
void run() {
    if (s_frame != s_frames || !s_may) return;
    while (s_pending) {
        if (s_get == s_put) { s_pending = 0; break; }
        const uint32_t c = word(); if (!(c >> 31)) continue;
        s_pending--;
        switch (c >> 24 & 0x7F) {
            case 0: case 3: case 0xA: case 0xB: case 0xC: case 0xF: break;
            case 1: {
                s_count = c & 0xFFFF; s_voices = word(); const uint32_t t = word(), a = word(); s_reverbs = word();
                const auto table = [](uint32_t at, int16_t* o, int n) { if (!dac_read(at, reinterpret_cast<uint16_t*>(o), n)) memset(o, 0, n * 2); };
                table(t, s_taps, 0x100); table(t + 0x200, s_patterns, 0x100); table(t + 0x400, s_sine, 0x80); table(a, s_afc, 0x20); break;
            }
            case 2: s_frames = c >> 16 & 0xFF; s_left = word(); s_right = word(); word(); word(); s_volume = uint16_t(c); s_frame = s_voice = 0; if (s_frames) render(); return;
            case 0xD: word(); break;
            case 0xE: s_samples = word(); break;
            default: halt(c); return;
        }
        answer(c >> 16);
    }
}
}
void dac_start() {
    s_state = WAITS; s_expects = s_let = s_get = s_put = s_pending = s_frames = s_count = s_frame = s_voice = s_next = 0; s_may = true; s_prepared = false;
    memset(s_which, 0, sizeof s_which); memset(s_buf, 0, sizeof s_buf); memset(s_reverbLast, 0, sizeof s_reverbLast); memset(s_reverbAt, 0, sizeof s_reverbAt); s_reverbs = s_samples = s_voices = 0;
    dac_say(0xDCD10000u, true); dac_say(0xF3551111u, false);
}
int dac_mail(uint32_t m) {
    if (s_next) { if (++s_next < 11) return DAC_STAYS; s_next = 0; return DAC_OTHER; }  // ten words about another program
    switch (s_state) {
        case WAITS:
            if (m >> 31) switch (m & 0xFFFF) {
                case 1: s_may = true; run(); s_state = WAITS; s_next = 1; break;
                case 2: s_state = HALTED; return DAC_RESETS;
                case 3: s_may = true; run(); break;
                default: halt(m);
            } else if (!(m & 0xFFFF)) { if (s_frame != s_frames) s_state = MIXES; else halt(m); }
            else { s_state = LISTENS; s_expects = m & 0xFFFF; }
            break;
        case MIXES: s_let = ((m >> 16 & 15) + 1) << 4; s_which[m >> 16 & 0xFF] = uint16_t(m); s_state = WAITS; render(); break;
        case LISTENS: s_commands[s_put] = m; s_put = (s_put + 1) % 64; if (!--s_expects) { s_pending++; s_state = WAITS; run(); } break;
        case HALTED: break;
    }
    return DAC_STAYS;
}
