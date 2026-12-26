// The eight-at-once functions of dac_vec.h as the PS3 does them, against the same sums one by one
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cmath>
namespace plain {
#define DAC_HOST
#include "../../ps3/src/dac_vec.h"
#undef DAC_HOST
}
namespace ps3 {
static unsigned char none[1]; static void* ram(uint32_t) { return none; }
#include "../lift/vmx_host.h"
typedef Be<int16_t> B16; typedef Be<int32_t> B32; typedef Vec<int16_t> V16; typedef Vec<int32_t> V32; typedef Vec<uint8_t> V8;
inline V16 vec_ld(int o, const B16* p) { V16 r; memcpy(r.b, line((const char*)p + o), 16); return r; } inline V32 vec_ld(int o, const B32* p) { V32 r; memcpy(r.b, line((const char*)p + o), 16); return r; }
inline V16 vec_adds(V16 a, V16 b) { for (int i = 0; i < 8; i++) a.set(i, clampTo<int16_t>(a.get(i) + b.get(i), -32768, 32767)); return a; }
inline int32_t cut(int64_t v) { return v < -2147483648LL ? int32_t(-2147483648LL) : v > 2147483647LL ? 2147483647 : int32_t(v); }
inline V32 vec_adds(V32 a, V32 b) { for (int i = 0; i < 4; i++) a.set(i, cut(int64_t(a.get(i)) + b.get(i))); return a; }
inline V32 vec_add(V32 a, V32 b) { for (int i = 0; i < 4; i++) a.set(i, int32_t(uint32_t(a.get(i)) + uint32_t(b.get(i)))); return a; }
inline V32 vec_mule(V16 a, V16 b) { V32 r; for (int i = 0; i < 4; i++) r.set(i, a.get(2 * i) * b.get(2 * i)); return r; } inline V32 vec_mulo(V16 a, V16 b) { V32 r; for (int i = 0; i < 4; i++) r.set(i, a.get(2 * i + 1) * b.get(2 * i + 1)); return r; }
inline V16 vec_madds(V16 a, V16 b, V16 c) { for (int i = 0; i < 8; i++) a.set(i, clampTo<int16_t>((a.get(i) * b.get(i) >> 15) + c.get(i), -32768, 32767)); return a; }
inline V32 vec_msums(V16 a, V16 b, V32 c) { for (int i = 0; i < 4; i++) c.set(i, cut(int64_t(a.get(2 * i) * b.get(2 * i)) + a.get(2 * i + 1) * b.get(2 * i + 1) + c.get(i))); return c; }
inline V32 vec_sums(V32 a, V32 b) { int64_t t = b.get(3); for (int i = 0; i < 4; i++) t += a.get(i); V32 r; for (int i = 0; i < 4; i++) r.set(i, 0); r.set(3, cut(t)); return r; }
inline V32 vec_splat_s32(int x) { V32 r; for (int i = 0; i < 4; i++) r.set(i, x); return r; } inline V32 v_sra(V32 a, V32 s) { for (int i = 0; i < 4; i++) a.set(i, a.get(i) >> (s.get(i) & 31)); return a; }
#include "../../out/dac/vec.inc"
}
static uint32_t seed = 1; static int rnd(int n) { seed = seed * 1664525u + 1013904223u; return int((seed >> 8) % uint32_t(n)); }
static int16_t some() { const int k = rnd(12); return k == 0 ? -32768 : k == 1 ? 32767 : int16_t(k < 6 ? rnd(2001) - 1000 : rnd(65536)); }
int main(int, char** v) {
    int bad = 0; const int runs = atoi(v[1]); auto cmp = [&](const char* what, const int16_t* a, const ps3::B16* b, int r) { for (int i = 0; i < 8; i++) if (a[i] != int16_t(b[i])) { if (bad++ < 9) printf("%s, run %d, %d: %d, on the PS3 %d\n", what, r, i, a[i], int(int16_t(b[i]))); return; } };
    for (int r = 0; r < runs; r++) {
        int16_t a[16] __attribute__((aligned(16))), b[16] __attribute__((aligned(16))), o[8] __attribute__((aligned(16))), taps[64] __attribute__((aligned(16))); ps3::B16 A[16] __attribute__((aligned(16))), B[16] __attribute__((aligned(16))), O[8] __attribute__((aligned(16))), T[64] __attribute__((aligned(16)));
        for (int i = 0; i < 16; i++) { A[i] = a[i] = some(); B[i] = b[i] = some(); } for (int i = 0; i < 64; i++) T[i] = taps[i] = rnd(3) ? int16_t(rnd(30000) - 15000) : some();
        const int32_t from = int32_t(uint32_t(rnd(65536)) << 16 | rnd(65536)), step = int32_t(uint32_t(rnd(65536)) << 16 | rnd(65536)) >> rnd(16); const uint16_t k = uint16_t(rnd(65536)); const int down = rnd(2) ? 15 : 12;
        plain::v_st(plain::v_adds(plain::v_ld(a), plain::v_mulhi(plain::v_ld(b), plain::v_highs(plain::v_line(from, step), plain::v_addw(plain::v_line(from, step), plain::v_all32(step))))), o);
        ps3::v_st(ps3::v_adds(ps3::v_ld(A), ps3::v_mulhi(ps3::v_ld(B), ps3::v_highs(ps3::v_line(from, step), ps3::v_addw(ps3::v_line(from, step), ps3::v_all32(step))))), O); cmp("ramp", o, O, r);
        plain::v_st(plain::v_adds(plain::v_ld(a), plain::v_mul15(plain::v_ld(b), plain::v_all(taps[0]))), o); ps3::v_st(ps3::v_adds(ps3::v_ld(A), ps3::v_mul15(ps3::v_ld(B), ps3::v_all(taps[0]))), O); cmp("add", o, O, r);
        plain::v_st(plain::v_scale(plain::v_ld(a), k, down), o); ps3::v_st(ps3::v_scale(ps3::v_ld(A), k, down), O); cmp("scale", o, O, r);
        if (r % 4) for (int i = 0; i < 8; i++) if (b[i] == -32768) B[i] = b[i] = -32767;    // two of the largest products at once: the PS3 stops one earlier
        plain::v_fir15(a, plain::v_ld(b), o); ps3::v_fir15(A, ps3::v_ld(B), O); cmp("reverb", o, O, r);
        const int16_t *pr[8], *pc[8]; const ps3::B16 *qr[8], *qc[8]; for (int i = 0; i < 8; i++) { int x = rnd(12), y = rnd(16) * 4; pr[i] = a + x; qr[i] = A + x; pc[i] = taps + y; qc[i] = T + y; }
        plain::v_dots15(pr, pc, o); ps3::v_dots15(qr, qc, O); cmp("between samples", o, O, r);
    }
    printf("%d differ in %d runs\n", bad, runs); return bad != 0;
}
