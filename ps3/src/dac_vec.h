// Eight samples at once for the sound program (dac.cpp): on the PS3's vector unit, and the same sums one by one on the Mac
#pragma once
#include <cstdint>
#include <cstring>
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
