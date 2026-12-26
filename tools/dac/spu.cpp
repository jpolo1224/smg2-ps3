// spu <script> <memory out> <sound_spu.elf> [profile]: the same as main.cpp, by the SPU's program on a model of an SPU (tools/spu_step.h). Its
// time goes to stderr. As the game's side (ps3/src/dsp.cpp) it puts mails in the list, wakes the SPU and reads what it says.
#include "../spu_step.h"
#include "../../ps3/src/dac_chip.h"
void chip_clear() {} void dac_start() {} int dac_mail(uint32_t) { return 0; } void dac_say(uint32_t, bool) {}
static std::vector<u8> g_mem(4 << 20), g_lists(sizeof(ChipLists)), g_low(4096); constexpr u32 LISTS = 0x7F000000, LOW = 0x7F100000;
static u32 be32(const u8* p) { return u32(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; } static void wr32(u8* p, u32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static std::vector<u8> file(const char* n) { FILE* f = fopen(n, "rb"); if (!f) exit(1); std::vector<u8> v; u8 b[65536]; size_t k; while ((k = fread(b, 1, sizeof b, f))) v.insert(v.end(), b, b + k); fclose(f); return v; }
static void die(const char* s, u32 a = 0) { fprintf(stderr, "%s %08x\n", s, a); exit(3); }
static u8* mem(u32 a, u32 n) { if (a >= 0x80000000u && a - 0x80000000u + n <= g_mem.size()) return &g_mem[a - 0x80000000u]; if (a >= LISTS && a - LISTS + n <= g_lists.size()) return &g_lists[a - LISTS]; if (a >= LOW && a - LOW + n <= 4096) return &g_low[a - LOW]; die("a transfer from nowhere", a); return 0; }
static M m; static u64 cyc, busy, rdy[128], done_, bus, waits, insns, turns; static u32 ch[32], events; static std::vector<u64> prof(0x10000);
static u32 hintAt = ~0u, hintTo; static u64 hintWhen; static u32 lastpc = ~0u; static int lastpipe;
static void run() {  // until it sleeps
    Eff e; std::string why; u64 work = cyc;
    for (;;) {
        const u32 pc = m.pc, x = be32(&m.ls[pc]), op = x >> 21, ra = x >> 7 & 127, rt = x & 127; int p, l, s; cls(x, p, l, s); const bool chan = op == 0xd || op == 0xf || op == 0x10d; u64 extra = 0; e.rd.clear(); e.wr = -1;
        if (chan) {
            if (op == 0xd && ra == 3) { static bool woken = false; if (!woken) { woken = true; busy += work - 0; return; } woken = false; }
            m.pc += 4;
            if (op == 0x10d) {
                e.rd.push_back(rt); const u32 v = m.r[rt].w(0); ch[ra] = v; if (ra == 30) events++;
                if (ra == 21) { const u32 c = v & 0xff, ls = ch[16], ea = ch[18], sz = ch[19]; if (c == 0xCC || c == 0xC0) {} else {
                    if (!(sz <= 16384 && ((sz & 15) == 0 ? !((ls | ea) & 15) : (sz == 1 || sz == 2 || sz == 4 || sz == 8) && !(ea & (sz - 1)) && (ls & 15) == (ea & 15))) || ls + sz > 0x40000) die("a transfer no SPU takes", ea);
                    if (c == 0x41 || c == 0x40) memcpy(&m.ls[ls], mem(ea, sz), sz); else if (c == 0x21 || c == 0x20) memcpy(mem(ea, sz), &m.ls[ls], sz); else die("what transfer", c);
                    bus = std::max(bus, cyc) + sz / 8; done_ = std::max(done_, bus + (c & 0x40 ? 700 : 300)); } }
            } else { e.wr = rt; V d{}; d.sw(0, op == 0xf ? 1 : ra == 8 ? (u32)-(s64)(cyc / 40) : ra == 24 ? ch[22] : 0); if (ra == 24 && done_ > cyc) { extra = done_ - cyc; waits += extra; } m.r[rt] = d; }
        } else if (!step(m, e, why)) { fprintf(stderr, "stopped at %05x (%08x): %s\n", pc, x, why.c_str()); exit(3); }
        u64 at = 0; for (int r : e.rd) at = std::max(at, rdy[r]); const u64 c0 = cyc; const bool pair = lastpc != ~0u && !(lastpc & 7) && pc == lastpc + 4 && lastpipe == 0 && p == 1 && at <= cyc; at = pair ? cyc : std::max(at, cyc + 1);
        cyc = at + s + extra; if (e.wr >= 0) rdy[e.wr] = (chan ? cyc : at) + l; lastpipe = p; lastpc = pair ? ~0u : pc; insns++;
        if (x >> 25 == 8 || x >> 25 == 9) { const s32 ro = s32((x >> 14 & 0x180 | (x & 127)) << 23) >> 21; hintAt = (pc + ro) & 0x3fffc; hintTo = ((x >> 25 == 9 ? pc : 0) + (s32(x << 9) >> 16) * 4) & 0x3fffc; hintWhen = at; }
        else if (op == 0x1ac && !(x & 0x100000)) { const s32 ro = s32((x >> 7 & 0x180 | (x & 127)) << 23) >> 21; hintAt = (pc + ro) & 0x3fffc; hintTo = m.r[ra].w(0) & 0x3fffc; hintWhen = at; }
        const u32 o9 = x >> 23; if (o9 == 0x60 || o9 == 0x62 || o9 == 0x64 || o9 == 0x66 || o9 == 0x40 || o9 == 0x42 || o9 == 0x44 || o9 == 0x46 || (op >= 0x128 && op <= 0x12b) || op == 0x1a8 || op == 0x1a9) {
            const bool taken = m.pc != ((pc + 4) & 0x3fffc); if (taken) lastpc = ~0u; u64 c = 0; if (hintAt == pc) { if (m.pc != hintTo) c = 18; else if (cyc - hintWhen < 15) c = 15 - (cyc - hintWhen); } else if (taken) c = 18; turns += c; cyc += c; }
        prof[pc >> 2] += cyc - c0;
    }
}
static u32 said; static void hear() { while (said != be32(&g_lists[128])) { const u8* w = &g_lists[256 + 1024 + said % CHIP_ROOM * 8]; said++; const u32 k = be32(w) & 15, v = be32(w + 4); if (k < OUT_CLEAR) printf("%08x %d\n", v, int(k)); if (k == OUT_LOG && (be32(w) >> 4 & 15) == 3) fprintf(stderr, "halts at %08x\n", v); } wr32(&g_lists[4], said); }
static void send(u32 what, u32 v) { const u32 h = be32(&g_lists[0]); u8* w = &g_lists[256 + h % CHIP_ROOM * 8]; wr32(w, what); wr32(w + 4, v); wr32(&g_lists[0], h + 1); run(); hear(); }
int main(int c, char** v) {
    if (c < 4) return 1; fesetround(FE_TOWARDZERO); const auto elf = file(v[3]); m.ls.assign(0x40000, 0); const u32 ph = be32(&elf[28]); for (int i = 0; i < elf[45]; i++) { const u8* h = &elf[ph + i * 32]; if (be32(h) == 1) memcpy(&m.ls[be32(h + 8)], &elf[be32(h + 4)], be32(h + 16)); }
    m.pc = be32(&elf[24]); memset(m.r, 0, sizeof m.r); m.r[1].sw(0, 0x3FFF0); m.r[3].sw(1, LISTS); wr32(&g_lists[8], LOW + 4); wr32(&g_lists[12], LOW + 32); g_low[35] = 1;
    run(); if (be32(&g_lists[128 + 12]) != CHIP_READY) die("it does not say that it is ready");
    send(IN_RESET, 5); send(IN_MAIL, 0x80F3D001u); send(IN_MAIL, 0);
    FILE* f = fopen(v[1], "rb"); int k; auto w = [&] { u32 x = 0; for (int i = 0; i < 4; i++) x = x << 8 | u32(fgetc(f)); return x; }; unsigned n = 0; const u64 from = cyc; std::fill(prof.begin(), prof.end(), 0);
    while ((k = fgetc(f)) != EOF) {
        if (k == 'M') { const u32 a = w(), l = w(); if (fread(&g_mem[a - 0x80000000u], 1, l, f) != l) return 1; continue; }
        send(IN_MAIL, w()); if (++n % 5) continue;
        u64 h = 0; for (size_t i = 0; i < g_mem.size(); i += 8) { u64 x; memcpy(&x, &g_mem[i], 8); h = (h ^ x) * 0x9E3779B97F4A7C15ull; h ^= h >> 29; } printf("mail %u %016llx\n", n, (unsigned long long)h);
    }
    FILE* o = fopen(v[2], "wb"); fwrite(g_mem.data(), 1, g_mem.size(), o); fclose(o);
    if (!be32(&g_low[4]) || !events) die("the game was never told");
    fprintf(stderr, "%.2f M cycles for %u mails, with 20 us of looking out after each; %.0f%% transfers, %.0f%% wrong turns\n", (cyc - from) / 1e6, n, 100. * waits / cyc, 100. * turns / cyc);
    if (c > 4) { f = fopen(v[4], "w"); for (u32 i = 0; i < prof.size(); i++) if (prof[i]) fprintf(f, "%05x %08x %llu\n", i * 4, be32(&m.ls[i * 4]), prof[i]); fclose(f); }
}
