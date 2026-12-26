// chain.c: see chain.sh
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32;
static u8 *ram; static u32 ramSize;
static u8 mem_read8(u32 a) { return a < ramSize ? ram[a] : 0; }
static u16 mem_read16(u32 a) { return a + 1 < ramSize ? ram[a] << 8 | ram[a + 1] : 0; }
static u32 mem_read32(u32 a) { return a + 3 < ramSize ? (u32)ram[a] << 24 | ram[a + 1] << 16 | ram[a + 2] << 8 | ram[a + 3] : 0; }
static u32 mem_valid_span(u32 a) { return 0; }  // so that the plain way is what is compared with
static void *mem_ptr(u32 a) { return 0; }
#define LOG_WARN_ONCE(...) ((void)0)
#include "../../out/check/decode.h"
#include "../../out/check/decode.inc"
#include "../../ps3/gx/src/video/rsx/tex_chain.h"
static u32 swap(u32 v) { return __builtin_bswap32(v); }
// the plain way, as it was
static u32 oldIndex(u32 x, u32 y, u32 w, u32 h) { u32 idx = 0, shift = 0; while (w > 1 || h > 1) { if (w > 1) { idx |= (x & 1u) << shift; x >>= 1; w >>= 1; shift++; } if (h > 1) { idx |= (y & 1u) << shift; y >>= 1; h >>= 1; shift++; } } return idx; }
static void oldChain(u32 *l, u32 w, u32 h, u32 *sw) {
    u32 off = 0;
    for (;;) {
        for (u32 y = 0; y < h; y++) for (u32 x = 0; x < w; x++) sw[off + oldIndex(x, y, w, h)] = l[y * w + x];
        off += w * h; if (w == 1 && h == 1) return;
        const u32 nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        for (u32 y = 0; y < nh; y++) for (u32 x = 0; x < nw; x++) {
            u32 o = 0;
            for (int s = 0; s < 32; s += 8) {
                u32 q; const u32 *p = l;
                if (w > 1 && h > 1) q = ((p[2*y*w+2*x] >> s & 255) + (p[2*y*w+2*x+1] >> s & 255) + (p[(2*y+1)*w+2*x] >> s & 255) + (p[(2*y+1)*w+2*x+1] >> s & 255)) >> 2;
                else { const u32 i = y * nw + x; q = ((p[2*i] >> s & 255) + (p[2*i+1] >> s & 255)) >> 1; }
                o |= q << s;
            }
            l[y * nw + x] = o;
        }
        w = nw; h = nh;
    }
}
int main(int argc, char **argv) {
    const int runs = atoi(argv[1]); long bad = 0, blocks = 0; int taken = 0; srand(5);
    for (int r = 0; r < runs; r++) {
        const u32 w = 8u << rand() % 6, h = 8u << rand() % 6; unsigned lv; const u32 all = chain_texels(w, h, &lv);
        const int kind = r % 3;  // 0: 4 bits, 1: 8 bits, 2: compressed
        const unsigned some = 1 + rand() % lv; ramSize = kind == 2 ? chain_dxt_bytes(w, h, some, 1) : w * h >> (kind == 0);
        ram = malloc(ramSize); for (u32 i = 0; i < ramSize; i++) ram[i] = rand() >> 7;
        if (kind == 2) for (u32 i = 0; i < ramSize; i += 8) {
            if (rand() % 9 == 0) { ram[i + 2] = ram[i]; ram[i + 3] = ram[i + 1]; }
            if (r % 2 && (ram[i] << 8 | ram[i + 1]) <= (ram[i + 2] << 8 | ram[i + 3])) for (int k = 4; k < 8; k++) ram[i + k] &= ~(ram[i + k] >> 1 & 0x55);  // no clear ones
        }
        u32 *row = malloc(w * h * 4), *a = malloc(all * 4), *b = malloc(all * 4);
        if (tex_decode(kind == 0 ? GX_TF_I4 : kind == 1 ? GX_TF_I8 : GX_TF_CMPR, 0, w, h, row)) return printf("no decoding\n"), 1;
        if (kind < 2) {
            u8 *t = malloc(w * h), *o = malloc((all + 3) & ~3u); chain_bright(ram, kind == 0, w, h, t); chain_make8(t, w, h, o); oldChain(row, w, h, a);
            for (u32 i = 0; i < all; i++) bad += a[i] != o[i] * 0x01010101u;
            free(t); free(o);
        } else {
            u32 *be = malloc(ramSize); for (u32 i = 0; i < ramSize / 4; i++) be[i] = mem_read32(i * 4);
            u32 *mine = malloc(w * h * 4); chain_cmpr((u8 *)be, w, h, mine); for (u32 i = 0; i < w * h; i++) bad += mine[i] != row[i];
            int clear = 0; for (u32 i = 0; i < w * h; i++) clear |= !(row[i] & 255);
            bad += clear != chain_dxt_clear((u8 *)be, w, h);
            if (!clear) {   // read it back as the RSX does, but with the game's in-between colours: every level has to be the game's
                taken++; const u32 n = chain_dxt_bytes(w, h, some, 0); u32 *d = malloc(n); chain_dxt((u8 *)be, w, h, some, d);
                for (u32 i = 0; i < n / 4; i++) d[i] = swap(d[i]);
                const u8 *p = (u8 *)d; u32 at = 0, lw = w, lh = h;
                for (unsigned l = 0; l < some; l++) {
                    u32 *want = malloc(lw * lh * 4); decode_cmpr(at, lw, lh, want);
                    for (u32 y = 0; y < (lh + 3) / 4; y++) for (u32 x = 0; x < (lw + 3) / 4; x++, p += 8, blocks++) {
                        const u32 c0 = p[0] | p[1] << 8, c1 = p[2] | p[3] << 8, v = p[4] | p[5] << 8 | p[6] << 16 | (u32)p[7] << 24, A = tex_rgb565_to_rgba8(c0), B = tex_rgb565_to_rgba8(c1);
                        for (int k = 0; k < 16; k++) { const u32 X = x * 4 + k % 4, Y = y * 4 + k / 4, i = v >> 2 * k & 3; if (X >= lw || Y >= lh) continue;
                            u32 q = i == 0 ? A : i == 1 ? B : 255; if (i > 1) for (int s = 8; s < 32; s += 8) { const u32 m = A >> s & 255, o = B >> s & 255; q |= (c0 > c1 ? i == 2 ? (o * 3 + m * 5) >> 3 : (m * 3 + o * 5) >> 3 : (m + o) / 2) << s; }
                            if (l && c0 <= c1 && i == 3) continue;  // only the first level was looked through for clear ones
                            bad += q != want[Y * lw + X]; }
                    }
                    at += ((lw + 7) / 8) * ((lh + 7) / 8) * 32; free(want); lw = lw > 1 ? lw / 2 : 1; lh = lh > 1 ? lh / 2 : 1;
                }
                bad += p != (u8 *)d + n; free(d);
            }
            free(be); free(mine);
        }
        // the general way
        memcpy(b, row, 0); { u32 *t = malloc(w * h * 4), *q = malloc(w * h * 4); for (u32 i = 0; i < w * h; i++) t[i] = q[i] = (u32)rand() * 2654435761u; oldChain(t, w, h, a); chain_make32(q, w, h, b); for (u32 i = 0; i < all; i++) bad += a[i] != b[i]; free(t); free(q); }
        free(row); free(a); free(b); free(ram);
    }
    printf("%d textures, %d of them kept compressed with %ld blocks, %ld wrong: %s\n", runs, taken, blocks, bad, bad || !taken ? "FAIL" : "PASS"); return bad || !taken;
}
