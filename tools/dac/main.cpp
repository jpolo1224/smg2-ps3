// dac <script>: runs our sound program. The script: 'M' address length bytes, or 'S' mail. Out: the replies and a sum of
// the memory after every mail. ref.rs does the same with Faceship's.
#include "dac.h"
#include "dac_memory.h"
std::vector<uint8_t> g_mem(4 << 20);
void dac_say(uint32_t m, bool r) { printf("%08x %d\n", m, r); }
int main(int, char** v) {
    FILE* f = fopen(v[1], "rb"); int c; auto w = [&] { uint32_t x = 0; for (int i = 0; i < 4; i++) x = x << 8 | uint32_t(fgetc(f)); return x; };
    dac_start(); unsigned n = 0;
    while ((c = fgetc(f)) != EOF) {
        if (c == 'M') { const uint32_t a = w(), l = w(); if (fread(&g_mem[a - 0x80000000u], 1, l, f) != l) return 1; continue; }
        dac_mail(w()); if (++n % 5) continue;
        uint64_t h = 0; for (size_t i = 0; i < g_mem.size(); i += 8) { uint64_t x; memcpy(&x, &g_mem[i], 8); h = (h ^ x) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } printf("mail %u %016llx\n", n, (unsigned long long)h);
    }
    FILE* o = fopen(v[2], "wb"); fwrite(g_mem.data(), 1, g_mem.size(), o); fclose(o);
}
