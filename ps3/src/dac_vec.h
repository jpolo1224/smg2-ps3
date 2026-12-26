// Eight samples at once for the sound program (dac.cpp): on the PS3's vector unit, and the same sums one by one on the Mac
#pragma once
#include <stdint.h>
#include <string.h>
#ifdef DAC_HOST
struct V16 { int16_t v[8]; }; struct V32 { int32_t v[4]; };
inline V16 v_ld(const int16_t* p) { V16 r; memcpy(&r, p, 16); return r; }
inline void v_st(V16 a, int16_t* p) { memcpy(p, &a, 16); }
inline V16 v_ldu(const int16_t* p) { return v_ld(p); }
inline V16 v_all(int16_t x) { V16 r; for (auto& e : r.v) e = x; return r; }
inline int16_t v_sat(int64_t x) { return int16_t(x < -32768 ? -32768 : x > 32767 ? 32767 : x); }
inline V16 v_adds(V16 a, V16 b) { for (int i = 0; i < 8; i++) a.v[i] = v_sat(int64_t(a.v[i]) + b.v[i]); return a; }
inline V16 v_mulhi(V16 a, V16 b) { for (int i = 0; i < 8; i++) a.v[i] = int16_t(a.v[i] * b.v[i] >> 16); return a; }
inline V16 v_mul15(V16 a, V16 b) { for (int i = 0; i < 8; i++) a.v[i] = v_sat(a.v[i] * b.v[i] >> 15); return a; }
inline V16 v_scale(V16 a, uint16_t k, int down) { for (int i = 0; i < 8; i++) a.v[i] = v_sat(int32_t(uint32_t(int32_t(a.v[i])) * k) >> down); return a; }
inline V32 v_line(int32_t from, int32_t step) { V32 r; for (int i = 0; i < 4; i++) r.v[i] = int32_t(uint32_t(from) + uint32_t(step) * i); return r; }
inline V32 v_all32(int32_t x) { V32 r; for (auto& e : r.v) e = x; return r; }
inline V32 v_addw(V32 a, V32 b) { for (int i = 0; i < 4; i++) a.v[i] = int32_t(uint32_t(a.v[i]) + uint32_t(b.v[i])); return a; }
inline V16 v_highs(V32 a, V32 b) { V16 r; for (int i = 0; i < 4; i++) { r.v[i] = int16_t(a.v[i] >> 16); r.v[4 + i] = int16_t(b.v[i] >> 16); } return r; }
// the products of eight pairs added up, >> 15
inline int16_t v_dot15(V16 a, V16 b) { int64_t t = 0; for (int i = 0; i < 8; i++) t += a.v[i] * b.v[i]; return v_sat(t >> 15); }
inline void v_dots15(const int16_t* const* r, const int16_t* const* c, int16_t* out) { for (int i = 0; i < 8; i++) { int64_t t = 0; for (int j = 0; j < 4; j++) t += r[i][j] * c[i][j]; out[i] = v_sat(t >> 15); } }
inline void v_fir15(const int16_t* b, V16 c, int16_t* out) { for (int k = 0; k < 8; k++) out[k] = v_dot15(v_ldu(b + k), c); }
#elif defined DAC_SPU
#include <spu_intrinsics.h>
typedef vec_short8 V16; typedef vec_int4 V32; typedef vec_uchar16 V8;
inline V32 v_down(V32 a, int by) { return spu_rlmaska(a, -by); }
inline V32 v_cut(V32 a) { const V32 most = spu_splats(int(32767)), least = spu_splats(int(-32768)); a = spu_sel(a, most, spu_cmpgt(a, most)); return spu_sel(a, least, spu_cmpgt(least, a)); }
inline V16 v_ld(const int16_t* p) { return *reinterpret_cast<const V16*>(p); }
inline void v_st(V16 a, int16_t* p) { *reinterpret_cast<V16*>(p) = a; }
inline V16 v_ldu(const int16_t* p) { const int by = int(reinterpret_cast<uintptr_t>(p) & 15); const V8* q = reinterpret_cast<const V8*>(reinterpret_cast<uintptr_t>(p) & ~uintptr_t(15)); return (V16)spu_or(spu_slqwbyte(q[0], by), spu_rlmaskqwbyte(q[1], by - 16)); }
inline V16 v_all(int16_t x) { return spu_splats(x); }
inline V32 v_all32(int32_t x) { return spu_splats(int(x)); }
inline V32 v_line(int32_t from, int32_t step) { const V32 r = {int(from), int(uint32_t(from) + uint32_t(step)), int(uint32_t(from) + uint32_t(step) * 2), int(uint32_t(from) + uint32_t(step) * 3)}; return r; }
inline V16 v_adds(V16 a, V16 b) { const V16 s = spu_add(a, b), over = spu_and(spu_xor(a, s), spu_xor(b, s)), end = spu_xor(spu_rlmaska(a, -15), spu_splats(short(0x7FFF))); return spu_sel(s, end, spu_cmpgt(spu_splats(short(0)), over)); }
inline V32 v_addw(V32 a, V32 b) { return spu_add(a, b); }
inline V16 v_highs(V32 a, V32 b) { const V8 h = {0, 1, 4, 5, 8, 9, 12, 13, 16, 17, 20, 21, 24, 25, 28, 29}; return (V16)spu_shuffle(a, b, h); }
// the lower halves of two rows of four, each cut to a sample: one after the other, or in turns
inline V16 v_pack(V32 a, V32 b) { const V8 h = {2, 3, 6, 7, 10, 11, 14, 15, 18, 19, 22, 23, 26, 27, 30, 31}; return (V16)spu_shuffle(v_cut(a), v_cut(b), h); }
inline V16 v_turns(V32 e, V32 o) { const V8 h = {2, 3, 18, 19, 6, 7, 22, 23, 10, 11, 26, 27, 14, 15, 30, 31}; return (V16)spu_shuffle(v_cut(e), v_cut(o), h); }
inline V16 v_mulhi(V16 a, V16 b) { const V8 h = {0, 1, 16, 17, 4, 5, 20, 21, 8, 9, 24, 25, 12, 13, 28, 29}; return (V16)spu_shuffle(spu_mule(a, b), spu_mulo(a, b), h); }
inline V16 v_mul15(V16 a, V16 b) { return v_turns(v_down(spu_mule(a, b), 15), v_down(spu_mulo(a, b), 15)); }
inline V16 v_scale(V16 a, uint16_t k, int down) {
    const V16 m = v_all(int16_t(k)); V32 e = spu_mule(a, m), o = spu_mulo(a, m);
    if (k & 0x8000) { e = spu_add(e, spu_and((V32)a, int(0xFFFF0000u))); o = spu_add(o, spu_sl((V32)a, 16)); }
    return v_turns(v_down(e, down), v_down(o, down));
}
// Sums that would not fit 32 bits are taken in two parts: what is above the lowest bits, and those.
inline void v_dots15(const int16_t* const* r, const int16_t* const* c, int16_t* out) {
    const V8 pair = {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23}, first = {0, 1, 2, 3, 8, 9, 10, 11, 16, 17, 18, 19, 24, 25, 26, 27}, second = {4, 5, 6, 7, 12, 13, 14, 15, 20, 21, 22, 23, 28, 29, 30, 31};
    V32 t[2];
    for (int k = 0; k < 2; k++, r += 4, c += 4) {
        V32 hi[2], lo[2];
        for (int h = 0; h < 2; h++) {
            const V16 a = (V16)spu_shuffle(v_ldu(r[2 * h]), v_ldu(r[2 * h + 1]), pair), b = (V16)spu_shuffle(v_ldu(c[2 * h]), v_ldu(c[2 * h + 1]), pair);
            const V32 e = spu_mule(a, b), o = spu_mulo(a, b); hi[h] = spu_add(v_down(e, 2), v_down(o, 2)); lo[h] = spu_add(spu_and(e, 3), spu_and(o, 3));
        }
        const V32 up = spu_add((V32)spu_shuffle(hi[0], hi[1], first), (V32)spu_shuffle(hi[0], hi[1], second)), low = spu_add((V32)spu_shuffle(lo[0], lo[1], first), (V32)spu_shuffle(lo[0], lo[1], second));
        t[k] = v_down(spu_add(up, v_down(low, 2)), 13);
    }
    v_st(v_pack(t[0], t[1]), out);
}
inline void v_fir15(const int16_t* b, V16 c, int16_t* out) {
    for (int k = 0; k < 8; k++) {
        const V16 w = v_ldu(b + k); const V32 e = spu_mule(w, c), o = spu_mulo(w, c); V32 hi = spu_add(v_down(e, 3), v_down(o, 3)), lo = spu_add(spu_and(e, 7), spu_and(o, 7));
        hi = spu_add(hi, spu_rlqwbyte(hi, 8)); hi = spu_add(hi, spu_rlqwbyte(hi, 4)); lo = spu_add(lo, spu_rlqwbyte(lo, 8)); lo = spu_add(lo, spu_rlqwbyte(lo, 4));
        out[k] = int16_t(spu_extract(v_cut(v_down(spu_add(hi, v_down(lo, 3)), 12)), 0));
    }
}
#else
#ifndef DAC_VMX_TEST
#include <altivec.h>
typedef vector signed short V16; typedef vector signed int V32; typedef vector unsigned char V8;
#endif
#ifndef DAC_VMX_TEST
inline V32 v_sra(V32 a, V32 by) { return vec_sra(a, (vector unsigned int)by); }
#endif
inline V16 v_ld(const int16_t* p) { return vec_ld(0, p); }
inline void v_st(V16 a, int16_t* p) { vec_st(a, 0, p); }
inline V16 v_ldu(const int16_t* p) { return vec_perm(vec_ld(0, p), vec_ld(15, p), vec_lvsl(0, p)); }
inline V16 v_all(int16_t x) { int16_t t[8] __attribute__((aligned(16))); t[0] = x; return vec_splat(vec_ld(0, t), 0); }
inline V32 v_all32(int32_t x) { int32_t t[4] __attribute__((aligned(16))); t[0] = x; return vec_splat(vec_ld(0, t), 0); }
inline V32 v_line(int32_t from, int32_t step) { int32_t t[4] __attribute__((aligned(16))); for (int i = 0; i < 4; i++) t[i] = int32_t(uint32_t(from) + uint32_t(step) * i); return vec_ld(0, t); }
inline V16 v_adds(V16 a, V16 b) { return vec_adds(a, b); }
inline V32 v_addw(V32 a, V32 b) { return vec_add(a, b); }
inline V16 v_highs(V32 a, V32 b) { const V8 h = {0, 1, 4, 5, 8, 9, 12, 13, 16, 17, 20, 21, 24, 25, 28, 29}; return (V16)vec_perm((V8)a, (V8)b, h); }
inline V16 v_mulhi(V16 a, V16 b) { const V8 h = {0, 1, 16, 17, 4, 5, 20, 21, 8, 9, 24, 25, 12, 13, 28, 29}; return (V16)vec_perm((V8)vec_mule(a, b), (V8)vec_mulo(a, b), h); }
inline V16 v_mul15(V16 a, V16 b) { return vec_madds(a, b, (V16)vec_splat_s32(0)); }
// a signed times an unsigned number: the signed product, and a << 16 more when the unsigned one is 0x8000 or above
inline V16 v_scale(V16 a, uint16_t k, int down) {
    const V16 m = v_all(int16_t(k)), none = (V16)vec_splat_s32(0); V32 e = vec_mule(a, m), o = vec_mulo(a, m);
    if (k & 0x8000) { const V8 even = {0, 1, 16, 16, 4, 5, 16, 16, 8, 9, 16, 16, 12, 13, 16, 16}, odd = {2, 3, 16, 16, 6, 7, 16, 16, 10, 11, 16, 16, 14, 15, 16, 16}; e = vec_add(e, (V32)vec_perm((V8)a, (V8)none, even)); o = vec_add(o, (V32)vec_perm((V8)a, (V8)none, odd)); }
    const V32 s = v_all32(down); e = v_sra(e, s); o = v_sra(o, s);
    return vec_packs(vec_mergeh(e, o), vec_mergel(e, o));
}
// Sums of products that end a little outside 32 bits stop there: >> 15 and cut to a sample, both are the same.
inline V32 v_shift15(V32 t) { return v_sra(t, vec_splat_s32(15)); }
// four taps for each of eight places: r and c point at four samples each, c at a multiple of 8 bytes
inline void v_dots15(const int16_t* const* r, const int16_t* const* c, int16_t* out) {
    const V32 none = vec_splat_s32(0); V32 t[2];
    for (int k = 0; k < 2; k++, r += 4, c += 4) {
        const V8 pair = {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};
        const V16 r0 = v_ldu(r[0]), r1 = v_ldu(r[1]), r2 = v_ldu(r[2]), r3 = v_ldu(r[3]);
        const V16 c0 = vec_perm(vec_ld(0, c[0]), vec_ld(0, c[0]), vec_lvsl(0, c[0])), c1 = vec_perm(vec_ld(0, c[1]), vec_ld(0, c[1]), vec_lvsl(0, c[1])), c2 = vec_perm(vec_ld(0, c[2]), vec_ld(0, c[2]), vec_lvsl(0, c[2])), c3 = vec_perm(vec_ld(0, c[3]), vec_ld(0, c[3]), vec_lvsl(0, c[3]));
        const V32 a = vec_msums(vec_perm(r0, r1, pair), vec_perm(c0, c1, pair), none), b = vec_msums(vec_perm(r2, r3, pair), vec_perm(c2, c3, pair), none);
        const V8 first = {0, 1, 2, 3, 8, 9, 10, 11, 16, 17, 18, 19, 24, 25, 26, 27}, second = {4, 5, 6, 7, 12, 13, 14, 15, 20, 21, 22, 23, 28, 29, 30, 31};
        t[k] = v_shift15(vec_adds(vec_perm(a, b, first), vec_perm(a, b, second)));
    }
    v_st(vec_packs(t[0], t[1]), out);
}
// eight taps along eight places next to each other
inline void v_fir15(const int16_t* b, V16 c, int16_t* out) {
    const V32 none = vec_splat_s32(0); const V16 lo = vec_ld(0, b), hi = vec_ld(16, b); V32 t[8];
#define ONE(k) t[k] = vec_sums(vec_msums(k ? vec_sld(lo, hi, 2 * k) : lo, c, none), none);
    ONE(0) ONE(1) ONE(2) ONE(3) ONE(4) ONE(5) ONE(6) ONE(7)
#undef ONE
    const V8 last = {12, 13, 14, 15, 28, 29, 30, 31, 12, 13, 14, 15, 28, 29, 30, 31}, both = {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};
    const V32 a = vec_perm(vec_perm(t[0], t[1], last), vec_perm(t[2], t[3], last), both), d = vec_perm(vec_perm(t[4], t[5], last), vec_perm(t[6], t[7], last), both);
    v_st(vec_packs(v_shift15(a), v_shift15(d)), out);
}
#endif
