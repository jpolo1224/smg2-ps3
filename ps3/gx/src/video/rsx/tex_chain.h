/* tex_chain.h: a texture and its smaller levels, in the order the RSX samples
 * quickest. Checked against the plain way by tools/check/chain.sh.
 *
 * A level begins in rows. In the RSX's own order sixteen texels in a row are a
 * square of 4x4, so a square is written at a time, from the first to the last:
 * graphics memory takes writes that follow each other far better than others. */
#ifndef TEX_CHAIN_H
#define TEX_CHAIN_H

static u32 chain_index(u32 x, u32 y, u32 w, u32 h)
{
    u32 idx = 0, shift = 0;
    while (w > 1 || h > 1) {
        if (w > 1) { idx |= (x & 1u) << shift; x >>= 1; w >>= 1; shift++; }
        if (h > 1) { idx |= (y & 1u) << shift; y >>= 1; h >>= 1; shift++; }
    }
    return idx;
}
/* Which square of a level w/4 x h/4 squares large comes n-th. */
static void chain_place(u32 n, u32 w, u32 h, u32 *x, u32 *y)
{
    u32 px = 0, py = 0, k = 0;
    while (w > 1 || h > 1) {
        if (w > 1) { px |= (n & 1u) << k; n >>= 1; w >>= 1; }
        if (h > 1) { py |= (n & 1u) << k; n >>= 1; h >>= 1; }
        k++;
    }
    *x = px; *y = py;
}
static u32 chain_texels(u32 w, u32 h, unsigned *levels)
{
    u32 total = 0; unsigned n = 0;
    for (;;) {
        total += w * h; n++;
        if (w == 1 && h == 1) break;
        w = w > 1 ? w >> 1 : 1; h = h > 1 ? h >> 1 : 1;
    }
    *levels = n;
    return total;
}

static void chain_put32(const u32 *in, u32 w, u32 h, u32 *out)
{
    u32 n, x, y;
    if (w < 4 || h < 4) {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) out[chain_index(x, y, w, h)] = in[y * w + x];
        return;
    }
    for (n = 0; n < (w * h) >> 4; n++, out += 16) {
        const u32 *a, *b, *c, *d;
        chain_place(n, w >> 2, h >> 2, &x, &y);
        a = in + (y * w + x) * 4u; b = a + w; c = b + w; d = c + w;
        out[0] = a[0]; out[1] = a[1]; out[2] = b[0]; out[3] = b[1]; out[4] = a[2]; out[5] = a[3]; out[6] = b[2]; out[7] = b[3];
        out[8] = c[0]; out[9] = c[1]; out[10] = d[0]; out[11] = d[1]; out[12] = c[2]; out[13] = c[3]; out[14] = d[2]; out[15] = d[3];
    }
}
/* One byte a texel. The caller's memory is a multiple of four large; sizes
 * below 4x4 go together byte by byte. */
static void chain_put8(const u8 *in, u32 w, u32 h, u8 *out)
{
    u32 n, x, y;
    if (w < 4 || h < 4) {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) out[chain_index(x, y, w, h)] = in[y * w + x];
        return;
    }
    for (n = 0; n < (w * h) >> 4; n++, out += 16) {
        const u8 *a, *b, *c, *d; u32 v[4];
        chain_place(n, w >> 2, h >> 2, &x, &y);
        a = in + (y * w + x) * 4u; b = a + w; c = b + w; d = c + w;
        { const u8 t[16] = {a[0], a[1], b[0], b[1], a[2], a[3], b[2], b[3], c[0], c[1], d[0], d[1], c[2], c[3], d[2], d[3]}; memcpy(v, t, 16); }
        ((u32 *)out)[0] = v[0]; ((u32 *)out)[1] = v[1]; ((u32 *)out)[2] = v[2]; ((u32 *)out)[3] = v[3];
    }
}

/* Half as large in both directions, in place; along one when the other is 1. */
static void chain_halve32(u32 *t, u32 w, u32 h)
{
    const u32 M = 0x00FF00FFu; u32 *out = t, x, y;
    if (w > 1 && h > 1) {
        for (y = 0; y < h; y += 2) {
            const u32 *a = t + y * w, *b = a + w;
            for (x = 0; x < w; x += 2, a += 2, b += 2) {
                const u32 lo = (a[0] & M) + (a[1] & M) + (b[0] & M) + (b[1] & M);
                const u32 hi = (a[0] >> 8 & M) + (a[1] >> 8 & M) + (b[0] >> 8 & M) + (b[1] >> 8 & M);
                *out++ = (lo >> 2 & M) | (hi >> 2 & M) << 8;
            }
        }
    } else for (x = 0; x < w * h; x += 2) {
        const u32 a = t[x], b = t[x + 1];
        *out++ = (((a & M) + (b & M)) >> 1 & M) | (((a >> 8 & M) + (b >> 8 & M)) >> 1 & M) << 8;
    }
}
static void chain_halve8(u8 *t, u32 w, u32 h)
{
    u8 *out = t; u32 x, y;
    if (w > 1 && h > 1) {
        for (y = 0; y < h; y += 2) {
            const u8 *a = t + y * w, *b = a + w;
            for (x = 0; x < w; x += 2) *out++ = (u8)((a[x] + a[x + 1] + b[x] + b[x + 1]) >> 2);
        }
    } else for (x = 0; x < w * h; x += 2) *out++ = (u8)((t[x] + t[x + 1]) >> 1);
}

/* All levels, the largest first; `t` is used up. */
static void chain_make32(u32 *t, u32 w, u32 h, u32 *out)
{
    for (;;) {
        chain_put32(t, w, h, out); out += w * h;
        if (w == 1 && h == 1) return;
        chain_halve32(t, w, h);
        w = w > 1 ? w >> 1 : 1; h = h > 1 ? h >> 1 : 1;
    }
}
static void chain_make8(u8 *t, u32 w, u32 h, u8 *out)
{
    for (;;) {
        chain_put8(t, w, h, out); out += w * h;
        if (w == 1 && h == 1) return;
        chain_halve8(t, w, h);
        w = w > 1 ? w >> 1 : 1; h = h > 1 ? h >> 1 : 1;
    }
}

/* Brightness only, 4 or 8 bits (GX formats 0 and 1), to one byte a texel in
 * rows. Sizes are multiples of 8x8. */
static void chain_bright(const u8 *in, int four, u32 w, u32 h, u8 *out)
{
    u32 x, y, k, i;
    if (four) {
        for (y = 0; y < h; y += 8) for (x = 0; x < w; x += 8)
            for (k = 0; k < 8; k++) { u8 *o = out + (y + k) * w + x; for (i = 0; i < 4; i++, in++) { const u32 v = *in; o[2 * i] = (u8)((v >> 4) * 17u); o[2 * i + 1] = (u8)((v & 15u) * 17u); } }
    } else {
        for (y = 0; y < h; y += 4) for (x = 0; x < w; x += 8)
            for (k = 0; k < 4; k++, in += 8) memcpy(out + (y + k) * w + x, in, 8);
    }
}

/* The game's compressed textures (CMPR) are the RSX's DXT1 with the bytes and
 * the two-bit numbers the other way round, and in squares of 8x8. Two things
 * differ in what is shown: the two colours between a block's own are at 1/3 and
 * 2/3 instead of 3/8 and 5/8, and a clear texel is black instead of the colour
 * between, which would give cut-out edges a dark rim. So one with clear texels
 * is not taken (0). `in` holds the game's own smaller levels too, each in whole
 * squares of 8x8, one after the other. */
static u32 chain_dxt_bytes(u32 w, u32 h, unsigned levels, int game)
{
    u32 n = 0;
    while (levels--) {
        n += game ? ((w + 7) >> 3) * ((h + 7) >> 3) * 32u : ((w + 3) >> 2) * ((h + 3) >> 2) * 8u;
        w = w > 1 ? w >> 1 : 1; h = h > 1 ? h >> 1 : 1;
    }
    return n;
}
static int chain_dxt_clear(const u8 *in, u32 w, u32 h)
{
    const u32 *p = (const u32 *)in, *end = p + ((w + 7) >> 3) * ((h + 7) >> 3) * 8u;
    for (; p < end; p += 2) if (p[0] >> 16 <= (p[0] & 0xFFFFu) && (p[1] & p[1] >> 1 & 0x55555555u)) return 1;
    return 0;
}
static void chain_dxt(const u8 *in, u32 w, u32 h, unsigned levels, u32 *out)
{
    while (levels--) {
        const u32 bw = (w + 3) >> 2, bh = (h + 3) >> 2, sw = (w + 7) >> 3; u32 x, y;
        const u32 *p = (const u32 *)in;
        for (y = 0; y < bh; y++) for (x = 0; x < bw; x++, out += 2) {
            const u32 *s = p + ((y >> 1) * sw + (x >> 1)) * 8u + ((y & 1u) * 2u + (x & 1u)) * 2u;
            const u32 c = s[0], v = (s[1] & 0x33333333u) << 2 | (s[1] >> 2 & 0x33333333u);
            out[0] = (c & 0x00FF00FFu) << 8 | (c >> 8 & 0x00FF00FFu);
            out[1] = (v & 0x0F0F0F0Fu) << 4 | (v >> 4 & 0x0F0F0F0Fu);
        }
        in += sw * ((h + 7) >> 3) * 32u;
        w = w > 1 ? w >> 1 : 1; h = h > 1 ? h >> 1 : 1;
    }
}
/* The same compressed textures, to full colours in rows, clear texels and all.
 * Sizes are multiples of 8x8. (texture_decode.c: decode_cmpr) */
static void chain_cmpr(const u8 *in, u32 w, u32 h, u32 *out)
{
    const u32 *s = (const u32 *)in; u32 x, y, k, i;
    for (y = 0; y < h; y += 8) for (x = 0; x < w; x += 8) for (k = 0; k < 4; k++, s += 2) {
        u32 *o = out + (y + (k >> 1) * 4u) * w + x + (k & 1u) * 4u, c[4], v = s[1];
        const u32 a = s[0] >> 16, b = s[0] & 0xFFFFu;
        const u32 r0 = (a >> 11) << 3 | a >> 13, g0 = (a >> 5 & 63u) << 2 | (a >> 9 & 3u), b0 = (a & 31u) << 3 | (a >> 2 & 7u);
        const u32 r1 = (b >> 11) << 3 | b >> 13, g1 = (b >> 5 & 63u) << 2 | (b >> 9 & 3u), b1 = (b & 31u) << 3 | (b >> 2 & 7u);
        c[0] = r0 << 24 | g0 << 16 | b0 << 8 | 255u; c[1] = r1 << 24 | g1 << 16 | b1 << 8 | 255u;
        if (a > b) {
            c[2] = (r1 * 3u + r0 * 5u) >> 3 << 24 | (g1 * 3u + g0 * 5u) >> 3 << 16 | (b1 * 3u + b0 * 5u) >> 3 << 8 | 255u;
            c[3] = (r0 * 3u + r1 * 5u) >> 3 << 24 | (g0 * 3u + g1 * 5u) >> 3 << 16 | (b0 * 3u + b1 * 5u) >> 3 << 8 | 255u;
        } else {
            c[3] = (r0 + r1) >> 1 << 24 | (g0 + g1) >> 1 << 16 | (b0 + b1) >> 1 << 8; c[2] = c[3] | 255u;
        }
        for (i = 0; i < 4; i++, o += w, v <<= 8) { o[0] = c[v >> 30]; o[1] = c[v >> 28 & 3u]; o[2] = c[v >> 26 & 3u]; o[3] = c[v >> 24 & 3u]; }
    }
}
#endif
