// How the sound program reaches the game's memory from its SPU: everything goes over in transfers. What is written goes out in
// order and is there before anything read or said later (the b in getb and putb).
#pragma once
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>
enum { DAC_NO_SOURCE, DAC_NO_BUFFER, DAC_NO_REVERB, DAC_HALTS, TAG = 1 };
void dac_log(uint32_t what, uint32_t which);
inline uint32_t cached(uint32_t a) { return a ? (a & 0x1FFFFFFFu) | 0x80000000u : 0; }
inline bool inRam(uint32_t a, uint32_t n) { return (a >= 0x80000000u && a < 0x81800000u && n <= 0x81800000u - a) || (a >= 0x90000000u && a < 0x94000000u && n <= 0x94000000u - a); }
inline void arrived() { mfc_write_tag_mask(1u << TAG); mfc_read_tag_status_all(); }
static uint8_t s_window[4096] __attribute__((aligned(128))), s_going[4096] __attribute__((aligned(128))); static uint32_t s_goingAt;
// good until the next call
inline const uint8_t* dac_bytes(uint32_t a, uint32_t n) {
    a = cached(a); const uint32_t skew = a & 127, all = (skew + n + 127) & ~127u; if (!inRam(a, n) || n > sizeof s_window || all > sizeof s_window) return nullptr;
    if (all) { mfc_getb(s_window, a - skew, all, TAG, 0, 0); arrived(); }
    return s_window + skew;
}
inline bool dac_read(uint32_t a, uint16_t* to, uint32_t words) { const uint8_t* p = dac_bytes(a, words * 2); if (!p) return false; memcpy(to, p, words * 2); return true; }
inline void dac_write(uint32_t a, const uint16_t* from, uint32_t words) {
    uint32_t n = words * 2; a = cached(a); if (!inRam(a, n) || n > 1024) return;
    if (s_goingAt + n + 16 > sizeof s_going) { arrived(); s_goingAt = 0; }
    uint8_t* p = s_going + s_goingAt + (a & 15); s_goingAt = (s_goingAt + (a & 15) + n + 15) & ~15u; memcpy(p, from, n);
    while (n) {     // whole sixteens, and what is before and behind them in 2, 4 or 8 bytes
        uint32_t k = n & ~15u; if (a & 15 || !k) for (k = 8; a & (k - 1) || k > n; k >>= 1) {}
        mfc_put(p, a, k, TAG, 0, 0); p += k; a += k; n -= k;
    }
}
