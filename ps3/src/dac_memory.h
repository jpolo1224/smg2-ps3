// How the sound program (dac.cpp) reaches the game's memory. tools/dac has its own version of this file for the Mac.
#pragma once
#include "ps3_runtime.h"
enum { DAC_NO_SOURCE, DAC_NO_BUFFER, DAC_NO_REVERB, DAC_HALTS };
inline void dac_log(uint32_t what, uint32_t which) {
    static const char* const text[] = {"a kind of sample nobody knows", "a voice for a buffer nobody knows", "a reverb for a buffer nobody knows", "the program stops at a mail nobody knows"};
    ps3_log("[sound] %s: %x\n", text[what], unsigned(which));
}
inline const uint8_t* dac_bytes(uint32_t a, uint32_t n) { a = cached(a); return inRam(a, n) ? ram(a) : nullptr; }
inline bool dac_read(uint32_t a, uint16_t* to, uint32_t words) { a = cached(a); if (!inRam(a, words * 2)) return false; std::memcpy(to, ram(a), words * 2); return true; }
inline void dac_write(uint32_t a, const uint16_t* from, uint32_t words) { a = cached(a); if (inRam(a, words * 2)) std::memcpy(ram(a), from, words * 2); }
