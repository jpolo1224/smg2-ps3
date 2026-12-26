// The game's memory for tools/dac: 16 MB, in the Wii's byte order.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
enum { DAC_NO_SOURCE, DAC_NO_BUFFER, DAC_NO_REVERB, DAC_HALTS };
extern std::vector<uint8_t> g_mem;
inline void dac_log(uint32_t what, uint32_t which) { if (what == DAC_HALTS) fprintf(stderr, "halts at %08x\n", which); }
inline const uint8_t* dac_bytes(uint32_t a, uint32_t n) { return a >= 0x80000000u && a - 0x80000000u <= g_mem.size() && n <= g_mem.size() - (a - 0x80000000u) ? &g_mem[a - 0x80000000u] : nullptr; }
inline bool dac_read(uint32_t a, uint16_t* to, uint32_t w) { const uint8_t* p = dac_bytes(a, w * 2); if (!p) return false; for (uint32_t i = 0; i < w; i++) to[i] = uint16_t(p[2 * i] << 8 | p[2 * i + 1]); return true; }
inline void dac_write(uint32_t a, const uint16_t* f, uint32_t w) { uint8_t* p = const_cast<uint8_t*>(dac_bytes(a, w * 2)); if (p) for (uint32_t i = 0; i < w; i++) p[2 * i] = uint8_t(f[i] >> 8), p[2 * i + 1] = uint8_t(f[i]); }
