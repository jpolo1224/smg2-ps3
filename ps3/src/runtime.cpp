// What stands between the game's code and ours: the game's memory, the table of places its code can jump to, and the
// calls and instructions that end up with us.
#include "ps3_runtime.h"
#include "game_image.h"
#include "gx_front.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ppu-lv2.h>
#include <unistd.h>
#include <vector>

static_assert(CTX - game::R13 == 0x7300 && game::R13 == 0x807DBF00u && game::SDA2 == 0x807DECA0u);  // glue.S has these as numbers
extern "C" {
extern const uint8_t ps3_game_code[];
extern const uint32_t ps3_game_tables[];
void ps3_hle_entry(); void ps3_trap_entry(); void ps3_fast_entry();
uint64_t ps3_r2(); uint64_t ps3_r13();
}
static NativeFunction* s_functions;
NativeFunction::NativeFunction(uint32_t a, bool (*f)(CpuContext&), const char* n) : address(a), run(f), name(n), next(s_functions) { s_functions = this; }

namespace {
constexpr uint32_t FIFO_SIZE = 1u << 20;
alignas(128) uint8_t s_fifo[FIFO_SIZE];
struct Tables { uint32_t hles, traps, places, slots; const uint32_t *hle, *trap, *place, *slot; } T;
std::vector<const NativeFunction*> s_hle;
uint32_t s_gqr[8];  // addresses of the quantization registers in the shared block
uint32_t entry(void (*f)()) { return uint32_t(**reinterpret_cast<uint64_t**>(&f)); }
void readTables() {
    const uint32_t* t = ps3_game_tables;
    T.hles = t[0]; T.traps = t[1]; T.places = t[2];
    T.hle = t + 3; T.trap = T.hle + T.hles; T.place = T.trap + 2 * T.traps;
    T.slots = T.place[2 * T.places]; T.slot = T.place + 2 * T.places + 1;
}
}
uint64_t ticks() { uint64_t t; do __asm__ volatile("mftb %0" : "=r"(t)); while (!(t & 0xFFFFFFFFu)); return t; }
static uint64_t s_begun;
const char* ps3_seconds() { static char b[4][16]; static unsigned n; char* r = b[n++ & 3]; snprintf(r, 16, "%.2f", double(ticks() - s_begun) / double(TICKS)); return r; }
void ps3_log(const char* f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fflush(stderr); }
[[noreturn]] void ps3_fatal(const char* f, ...) {
    va_list a; va_start(a, f); fputs("[ps3] STOPPED: ", stderr); vfprintf(stderr, f, a); fputc('\n', stderr); va_end(a);
    kernel_status(); fflush(stderr); _exit(1);
}

// ---- memory: MEM1 at 0x80000000 and MEM2 at 0x90000000, where the game's code expects them
bool ps3_map_memory() {
    s_begun = ticks();
    auto share = [](uint32_t where, uint32_t size) {
        uint32_t id = 0;
        { lv2syscall4(332, 0xFFFF000000000000ull, size, 0x400, uint64_t(uintptr_t(&id))); if (int32_t(p1)) { ps3_log("[ps3] no memory (%u KB): %x\n", unsigned(size >> 10), unsigned(p1)); return false; } }
        { lv2syscall3(334, where, id, 0x40000); if (int32_t(p1)) { ps3_log("[ps3] cannot map %08x: %x\n", unsigned(where), unsigned(p1)); return false; } }
        std::memset(ram(where), 0, size);
        return true;
    };
    uint32_t got = 0;
    // 512 MB of addresses that start at a multiple of 2 GB: only 0x80000000 fits
    { lv2syscall4(330, 0x20000000, 0x400 | 0xF, 0x80000000u, uint64_t(uintptr_t(&got))); if (int32_t(p1) || got != 0x80000000u) { ps3_log("[ps3] no addresses at 0x80000000: %x, got %x\n", unsigned(p1), unsigned(got)); return false; } }
    return share(0x80000000u, 25u << 20) /* the last one is for counting: ps3_report_counts */ && share(0x90000000u, 64u << 20) && share(0x9C000000u, 6u << 20);  // the last: gx_front.cpp
}
// The word at every place the game's code can jump to holds where that code went.
void ps3_fill_places(uint32_t from, uint32_t to) {
    const uint32_t code = uint32_t(uintptr_t(ps3_game_code));
    for (uint32_t i = 0; i < T.places; i++) { uint32_t a = T.place[2 * i]; if (a >= from && a < to) at(a) = code + T.place[2 * i + 1]; }
}
uint32_t host_place(uint32_t a) {
    if (a < 0x80000000u) return a;  // already ours: a return address
    uint32_t lo = 0, hi = T.places;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (T.place[2 * m] < a) lo = m + 1; else hi = m; }
    if (lo == T.places || T.place[2 * lo] != a) ps3_fatal("the game wants to go on at %08x, where there is no place to enter", unsigned(a));
    return uint32_t(uintptr_t(ps3_game_code)) + T.place[2 * lo + 1];
}
// for messages: the game's address of a place in the translated code, as near as is known
static uint32_t gamePlace(uint32_t h) {
    const uint32_t code = uint32_t(uintptr_t(ps3_game_code)); if (h < code || h >= 0x80000000u) return h;
    uint32_t best = 0, by = ~0u; h -= code;
    for (uint32_t i = 0; i < T.places; i++) { const uint32_t p = T.place[2 * i + 1]; if (p <= h && h - p < by) { by = h - p; best = T.place[2 * i]; } }
    return best;
}
void ps3_start_runtime() {
    readTables();
    std::vector<const NativeFunction*> own; for (const NativeFunction* f = s_functions; f; f = f->next) own.push_back(f);
    std::sort(own.begin(), own.end(), [](auto a, auto b) { return a->address < b->address; });
    s_hle.assign(T.hles, nullptr);
    for (uint32_t i = 0; i < T.hles; i++) for (auto f : own) if (f->address == T.hle[i]) s_hle[i] = f;
    static const NativeFunction waiting(0, kernel_waiting, "Waiting");
    for (uint32_t i = 0; i < T.hles; i++) for (uint32_t a : game::WAITS) if (a == T.hle[i]) s_hle[i] = &waiting;
    for (uint32_t i = 0; i < T.slots; i++) if (T.slot[i] >= 912 && T.slot[i] < 920) s_gqr[T.slot[i] - 912] = SPR + 4 * i;
    ps3_log("[ps3] %u of our functions (%u registered), %u instructions to stand in for, %u places\n", unsigned(T.hles), unsigned(own.size()), unsigned(T.traps), unsigned(T.places));
}
void ps3_start_shared_block() {
    std::memset(ram(CTX), 0, 0xD00);
    at(HLE) = entry(ps3_hle_entry); at(TRAP) = entry(ps3_trap_entry); at(FAST) = entry(ps3_fast_entry);
    at(FIFO) = uint32_t(uintptr_t(s_fifo)); at<float>(ONE) = 1.0f;
    static const float limit[8] = {255.0f, 0.0f, 65535.0f, 0.0f, 127.0f, -128.0f, 32767.0f, -32768.0f};
    for (int i = 0; i < 8; i++) at<float>(CTX + 0x160 + 4 * i) = limit[i];
    for (int i = 0; i < 16; i++) { at<float>(CTX + 0x180 + 4 * i) = std::ldexp(1.0f, -i); at<float>(CTX + 0x1C0 + 4 * i) = std::ldexp(1.0f, i); }
    at(MSR) = 0x2000u | 0x30u;  // the start code runs without interrupts
    at(HOST_TOC) = uint32_t(ps3_r2()); at(HOST_TLS) = uint32_t(ps3_r13());
}

// ---- the graphics FIFO: the game's code writes to s_fifo, which we hand on before anything of ours runs
static uint64_t s_fed, s_feeds;
void ps3_drain_fifo() {
    const uint32_t base = uint32_t(uintptr_t(s_fifo)), n = at(FIFO) - base;
    if (!n) return;
    if (n > FIFO_SIZE) ps3_fatal("the game wrote %u bytes of graphics at once", unsigned(n));
    at(FIFO) = base;
    const uint64_t t = ticks(); gx::feed(s_fifo, n); s_fed += ticks() - t; s_feeds++;
}
uint64_t ps3_fed_ticks() { return s_fed; }
uint64_t ps3_feeds() { return s_feeds; }

// ---- the game calls one of our functions
// only in a program made with LIFT_COUNT=1 (tools/lift): how much the game's code does, where, and what its calls to ours cost
static inline bool counting() { return at(CTX + 0x600) != 0; }
struct Cost { uint64_t ticks; uint32_t n; };
static Cost s_ours[4096], s_traps[4096];
extern "C" uint32_t __start_blkcnt[] __attribute__((weak)), __stop_blkcnt[] __attribute__((weak));   // tools/blocks.pl: how often each block of ours ran
static void reportBlocks(double pictures, unsigned part) {
    const size_t n = __stop_blkcnt - __start_blkcnt; if (!__start_blkcnt || !n) return;
    char name[96]; snprintf(name, sizeof name, PS3_USRDIR "/debug/blocks-%u.bin", part % 40);
    if (FILE* f = std::fopen(name, "wb")) { const float p = float(pictures); std::fwrite(&p, 4, 1, f); std::fwrite(__start_blkcnt, 4, n, f); std::fclose(f); }
    std::memset(__start_blkcnt, 0, 4 * n);
}
// tools/loads.pl: what our code read and wrote last. The big ring is only in the build that asks for it
#ifdef TRACE_LOADS
extern "C" { uint32_t ps3_load_lines[128], ps3_load_at, ps3_loads[0x400000 / 4 + 4] __attribute__((aligned(128))); }
void ps3_mark_picture() { const uint32_t n = ps3_load_at / 4; ps3_loads[n] = ps3_loads[n + 1] = ~0u; ps3_loads[n + 2] = 0; ps3_load_at = (4 * n + 16) & 0x3FFFFF; }
static void reportLoads(unsigned part) {
    char name[96]; snprintf(name, sizeof name, PS3_USRDIR "/debug/loads-%u.bin", part % 4);
    const uint32_t at = ps3_load_at; if (FILE* f = std::fopen(name, "wb")) { std::fwrite(&at, 4, 1, f); std::fwrite(ps3_loads, 1, 0x400000, f); std::fclose(f); }
}
#else
void ps3_mark_picture() {}
static void reportLoads(unsigned) {}
#endif
void ps3_report_counts(double pictures) {
    if (pictures <= 0) return;
    static unsigned rings; reportLoads(rings++);
    static unsigned blocks; reportBlocks(pictures, blocks++);
    if (!counting()) return;
    static uint32_t before[13]; double p[13]; for (int i = 0; i < 13; i++) { const uint32_t v = at(CTX + 0x600 + 4 * i); p[i] = double(v - before[i]) / pictures; before[i] = v; }
    ps3_log("[count] a picture: %.0f instructions, fifo %.0f + floats %.0f, pairs %.0f, pair loads and stores %.0f, halves %.0f, looked-up jumps %.0f, floats kept %.0f, ours %.0f, addresses %.0f, two registers %.0f, carries %.0f, estimates %.0f\n",
        p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8], p[9], p[10], p[11], p[12]);
    for (int kind = 0; kind < 2; kind++) {
        Cost* c = kind ? s_traps : s_ours; double all = 0, n = 0;
        for (int i = 0; i < 4096; i++) { all += double(c[i].ticks); n += c[i].n; }
        ps3_log("[count] %s: %.0f a picture, %.3f ms\n", kind ? "instructions stood in for" : "our functions (with what they wait for)", n / pictures, all / 79800.0 / pictures);
        for (int k = 0; k < 14; k++) {
            int best = 0; for (int i = 1; i < 4096; i++) if (c[i].ticks > c[best].ticks) best = i;
            if (!c[best].ticks) break;
            ps3_log("[count]   %08x %s: %.1f, %.3f ms\n", unsigned(kind ? T.trap[2 * best] : T.hle[best]), kind ? "" : s_hle[best]->name, c[best].n / pictures, double(c[best].ticks) / 79800.0 / pictures);
            c[best].ticks = 0;
        }
        std::memset(c, 0, sizeof s_ours);
    }
    // for tools/profile.py: the number of pictures, then a count for every 64 bytes of code since the last time
    static unsigned part; char name[96]; snprintf(name, sizeof name, PS3_USRDIR "/debug/profile-%u.bin", part++ % 40);
    if (FILE* f = std::fopen(name, "wb")) { const float n = float(pictures); std::fwrite(&n, 4, 1, f); std::fwrite(ram(0x81890000u), 1, 0x68000, f); std::fclose(f); std::memset(ram(0x81890000u), 0, 0x68000); ps3_log("[count] profile %u\n", (part - 1) % 40); }
}
static uint32_t s_seen[4096 / 32], s_last[16], s_lastN, s_from;
extern "C" uint32_t ps3_hle_dispatch(uint32_t i, CpuContext* c) {
    ps3_drain_fifo();
    if (i == 0x7FFF) { kernel_returned(*c); c->pc = host_place(c->pc); if (inRam(c->lr, 4)) c->lr = host_place(c->lr); return 1; }  // glue.S: ps3_returned
    if (i >= T.hles || !s_hle[i]) ps3_fatal("the game called %08x, which has no function here", unsigned(i < T.hles ? T.hle[i] : i));
    s_last[s_lastN++ & 15] = i; s_from = c->lr;
    if (i < 4096 && !(s_seen[i / 32] >> (i % 32) & 1)) { s_seen[i / 32] |= 1u << (i % 32); ps3_log("[call] %08x %s (from %08x)\n", unsigned(T.hle[i]), s_hle[i]->name, unsigned(gamePlace(c->lr))); }
    c->pc = T.hle[i];
    if (counting()) {
        const uint64_t t = ticks(); const bool back = s_hle[i]->run(*c); s_ours[i % 4096].ticks += ticks() - t; s_ours[i % 4096].n++;
        if (!back) return 0;
    } else if (!s_hle[i]->run(*c)) return 0;
    c->pc = host_place(c->pc); if (inRam(c->lr, 4)) c->lr = host_place(c->lr);
    return 1;
}

// ---- the game reaches an instruction the PS3 does not have
static float unpack(uint32_t a, unsigned type, int scale) {
    float v;
    switch (type) {
        case 4: v = at<uint8_t>(a); break;
        case 5: v = at<uint16_t>(a); break;
        case 6: v = at<int8_t>(a); break;
        case 7: v = at<int16_t>(a); break;
        default: return at<float>(a);
    }
    return std::ldexp(v, -scale);
}
static void pack(uint32_t a, double v, unsigned type, int scale) {
    if (type < 4) { at<float>(a) = float(v); return; }
    v = std::ldexp(v, scale);
    const double lo = type == 6 ? -128 : type == 7 ? -32768 : 0, hi = type == 4 ? 255 : type == 5 ? 65535 : type == 6 ? 127 : 32767;
    const int n = v != v ? int(hi) : int(v < lo ? lo : v > hi ? hi : v);
    if (type & 1) at<uint16_t>(a) = uint16_t(n); else at<uint8_t>(a) = uint8_t(n);
}
static void paired(CpuContext* c, uint32_t a, unsigned reg, unsigned g, bool one, bool load) {
    const uint32_t q = s_gqr[g] ? at(s_gqr[g]) : 0;
    const unsigned type = load ? q >> 16 & 7 : q & 7, step = type < 4 ? 4 : type & 1 ? 2 : 1;
    const int scale = int32_t((load ? q >> 24 : q >> 8) << 26) >> 26;
    double& second = at<double>(PS1 + 8 * reg);
    if (load) { c->fpr[reg] = unpack(a, type, scale); second = one ? 1.0 : unpack(a + step, type, scale); }
    else { pack(a, c->fpr[reg], type, scale); if (!one) pack(a + step, second, type, scale); }
}
static uint32_t rd(uint32_t a, unsigned n) { if (a >> 25 == 0xCC000000u >> 25) return hw_read(a, n); a = cached(a); return n == 4 ? at(a) : n == 2 ? at<uint16_t>(a) : at<uint8_t>(a); }
static void wr(uint32_t a, uint32_t v, unsigned n) { if (a >> 25 == 0xCC000000u >> 25) { hw_write(a, v, n); return; } a = cached(a); if (n == 4) at(a) = v; else if (n == 2) at<uint16_t>(a) = uint16_t(v); else at<uint8_t>(a) = uint8_t(v); }
extern "C" void ps3_trap_dispatch(uint32_t i, CpuContext* c) {
    if (i >= T.traps) ps3_fatal("unknown instruction number %u", unsigned(i));
    const uint32_t pc = T.trap[2 * i], w = T.trap[2 * i + 1];
    const unsigned op = w >> 26, d = w >> 21 & 31, a = w >> 16 & 31, b = w >> 11 & 31, x = w >> 1 & 0x3FF;
    const uint32_t ra = a == 2 ? game::SDA2 : a == 13 ? game::SDA : c->gpr[a], rb = b == 2 ? game::SDA2 : b == 13 ? game::SDA : c->gpr[b];
    if (op == 56 || op == 57 || op == 60 || op == 61) {
        const uint32_t e = (a ? ra : 0) + (int32_t(w << 20) >> 20);
        if (e >> 25 == 0xCC000000u >> 25) ps3_fatal("a pair for the hardware at %08x", unsigned(pc));
        paired(c, e, d, w >> 12 & 7, w >> 15 & 1, op < 60);
        if (op & 1) c->gpr[a] = e;
        return;
    }
    unsigned form = op >= 32 && op < 56 && op != 46 && op != 47 ? op : 0;
    if (op == 31) switch (x) {
        case 23: form = 32; break; case 55: form = 33; break; case 87: form = 34; break; case 119: form = 35; break; case 279: form = 40; break; case 311: form = 41; break;
        case 343: form = 42; break; case 375: form = 43; break; case 151: form = 36; break; case 183: form = 37; break; case 215: form = 38; break; case 247: form = 39; break;
        case 407: form = 44; break; case 439: form = 45; break; case 535: form = 48; break; case 567: form = 49; break; case 599: form = 50; break; case 631: form = 51; break;
        case 663: form = 52; break; case 695: form = 53; break; case 727: form = 54; break; case 759: form = 55; break;
    }
    if (form) {  // a register of the hardware, or memory seen without the cache
        const uint32_t e = (a ? ra : 0) + (op == 31 ? rb : uint32_t(int32_t(int16_t(w)))), v = d == 2 ? game::SDA2 : c->gpr[d];
        ps3_drain_fifo();
        if (form & 1) c->gpr[a] = e;
        switch (form & ~1u) {
            case 32: c->gpr[d] = rd(e, 4); break; case 34: c->gpr[d] = rd(e, 1); break;
            case 40: c->gpr[d] = rd(e, 2); break; case 42: c->gpr[d] = uint32_t(int32_t(int16_t(rd(e, 2)))); break;
            case 36: wr(e, v, 4); break; case 38: wr(e, v, 1); break; case 44: wr(e, v, 2); break;
            case 48: { uint32_t t = rd(e, 4); float f; std::memcpy(&f, &t, 4); c->fpr[d] = at<double>(PS1 + 8 * d) = f; break; }
            case 52: { float f = float(c->fpr[d]); uint32_t t; std::memcpy(&t, &f, 4); wr(e, t, 4); break; }
            case 50: c->fpr[d] = at<double>(cached(e)); break; case 54: at<double>(cached(e)) = c->fpr[d]; break;
        }
        return;
    }
    if (op == 4 && x != 1014) {
        const unsigned x6 = x & 63;
        if (x6 == 6 || x6 == 7 || x6 == 38 || x6 == 39) {
            const uint32_t e = (a ? ra : 0) + rb;
            paired(c, e, d, w >> 7 & 7, w >> 10 & 1, !(x6 & 1));
            if (x6 >= 38) c->gpr[a] = e;
            return;
        }
    }
    if ((op == 31 || op == 4) && x == 1014) { std::memset(ram(((a ? ra : 0) + rb) & ~31u), 0, 32); return; }
    if (op == 31 && x == 467) { kernel_decrement(c->gpr[d]); return; }
    if (op == 31 && (x == 210 || x == 242 || x == 310 || x == 438)) return;  // segment registers: nothing here uses them
    if (op == 31 && (x == 595 || x == 659)) { c->gpr[d] = 0; return; }
    ps3_fatal("instruction %08x at %08x (called from %08x)", unsigned(w), unsigned(pc), unsigned(gamePlace(c->lr)));
}
uint32_t runtime_gqr(unsigned g) { return s_gqr[g] ? at(s_gqr[g]) : 0; }
void runtime_set_gqr(unsigned g, uint32_t v) {
    if (s_gqr[g]) at(s_gqr[g]) = v;
    const unsigned n = v >> 8 & 15; at(DYN + 8 * g) = at(CTX + 0x180 + 4 * n); at(DYN + 8 * g + 4) = at(CTX + 0x1C0 + 4 * n);
}
void runtime_status() {
    ps3_log("[ps3] our functions called last:");
    for (unsigned k = 16; k; k--) if (s_lastN >= k) { const uint32_t i = s_last[(s_lastN - k) & 15]; if (s_hle[i]) ps3_log(" %s", s_hle[i]->name); }
    ps3_log("\n");
}
// The calls a thread of the game's is in: its stack holds where each goes back to
void runtime_stack(uint32_t sp, uint32_t lr) {
    if (!lr) lr = s_from;
    ps3_log("      %08x/%x", unsigned(gamePlace(lr)), unsigned(lr));
    for (int i = 0; i < 14 && inRam(sp, 8) && !(sp & 3); i++) { const uint32_t up = at(sp); if (!inRam(up, 8) || up <= sp) break; ps3_log(" < %08x/%x", unsigned(gamePlace(at(up + 4))), unsigned(at(up + 4))); sp = up; }
    ps3_log("\n");
}

extern "C" {
void ps3_missing(const char* name) {  // stands in for what has no PS3 version yet (tools/link.sh)
    static const char* seen[256]; static unsigned n;
    for (unsigned i = 0; i < n; i++) if (seen[i] == name) return;
    if (n < 256) seen[n++] = name;
    ps3_log("[missing] %s\n", name);
}
}
// The console's own menu takes over the screen, the sound and the SPUs. So they are at rest before the program ends.
extern "C" void rsx_quiet(void); extern "C" void spu_vtx_quiet(void);
[[noreturn]] void ps3_quit(const char* why) {
    ps3_log("[ps3] closed %s\n", why);
    ps3_sound_quiet(); rsx_quiet(); usleep(60000);
    spu_vtx_quiet(); _exit(0);
}
