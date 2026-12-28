// The Wii's graphics hardware as the game's own graphics library sees it. Its commands arrive as bytes; a second
// thread reads them the way the Wii's graphics chip does and hands them to the renderer (ps3/gx).
// After gx_hw.cpp of mkwps3 by rooklz (https://github.com/rooklz/mkwps3), GPL-3.0.
#include "game_image.h"
#include "gx_front.h"
#include "menu.h"
#include "ps3_runtime.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <ppu-lv2.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sysutil/sysutil.h>
#include <unistd.h>
uint32_t hw_blocks_lost();                // hw.cpp

uint64_t kernel_idle(), dsp_frames(), dsp_ticks(), ps3_fed_ticks(), ps3_feeds();
void ps3_free_memory(unsigned* system, unsigned* own);
extern "C" unsigned gx_copies_kb(unsigned* count);
extern "C" int g_pixel_report, g_job_record, g_kept_forget; extern "C" uint32_t g_narrow_pictures, g_narrow_changes; extern "C" volatile int rsx_hold_flips; extern "C" volatile uint32_t g_flips_lost; extern "C" uint64_t g_rsx_behind_ticks; extern "C" uint32_t g_rsx_behind_count, g_rsx_behind_long;
extern "C" {
void spu_vtx_health(uint32_t* left_out, uint32_t* first4, uint32_t* one_by_one, uint32_t* odd);
struct GxSink {  // the same table as in ps3/gx/src/platform/ps3/renderer_glue.c
    void* ctx;
    void (*load_cp)(void*, uint8_t, uint32_t);
    void (*load_xf)(void*, uint16_t, const uint32_t*, unsigned);
    void (*load_bp)(void*, uint32_t);
    void (*load_index)(void*, uint8_t, uint16_t, uint16_t, uint8_t);
    void (*draw)(void*, uint8_t, unsigned, uint16_t, const uint8_t*, uint32_t);
    void (*present)(void*, uint32_t, uint32_t, uint32_t, bool);
    void (*idle)(void*);
    void (*ram_written)(void*, uint32_t, uint32_t);
    void (*start)(void*);
    void (*draw_run)(void*, unsigned, const uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
};
static_assert(sizeof(GxSink) == 11 * sizeof(void*));
// the commonest entries of that table, called straight: a call through a pointer costs a PS3 more than what most of them do
void mkw_sink_load_cp(void*, uint8_t, uint32_t); void mkw_sink_load_xf(void*, uint16_t, const uint32_t*, unsigned); void mkw_sink_load_bp(void*, uint32_t);
void mkw_sink_load_index(void*, uint8_t, uint16_t, uint16_t, uint8_t); const uint8_t* mkw_sink_load_rows(const uint8_t*, const uint8_t*); void mkw_sink_draw(void*, uint8_t, unsigned, uint16_t, const uint8_t*, uint32_t);
void mkw_sink_draw_run(void*, unsigned, const uint8_t*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
const GxSink* mkw_renderer_sink(void); const uint32_t* mkw_renderer_bp(void); uint32_t dirty_seq(void); int dirty_since(uint32_t, uint32_t, uint32_t);
int mkw_renderer_stats(char*, unsigned);
uint64_t mkw_renderer_frames(void);
void dirty_mark(uint32_t, uint32_t);
void spu_vtx_join(void);
void rsx_ring_release(void);
extern unsigned long long g_spu_join_ticks, g_ring_wait_ticks, g_flip_wait_ticks;
extern uint64_t g_ring_wraps, g_kept_single, g_kept_hits, g_kept_made, g_kept_changed, g_kept_full, g_spu_jobs, g_spu_signals;
extern uint64_t g_ppu_draws, g_ppu_verts, g_spu_too_big;
extern uint32_t g_keep_used, g_cuts_known, g_cuts_made;
void gx_render_texture_cost(char* out, unsigned n);
void gx_render_left(char* to, unsigned size);
const char* mkw_renderer_profile(); void mkw_prof_parse_begin(); void mkw_prof_parse_end();
void gx_render_why(char* to, unsigned size, double pictures);
void vram_state(uint32_t out[4]);
extern uint64_t g_sg_count, g_sg_ticks[4], g_fp_recolored, g_small_joined, g_small_begun, g_small_cut[6], g_small_no[2][5];
extern struct SmallXf { uint32_t at, n; } g_small_xf[24];
extern int g_light_report; extern int g_xf_light_none; extern uint32_t g_bp_by[256];
extern "C" void (*g_fp_say)(const char*, ...); extern int g_ftrace_arm; extern uint32_t g_ftrace_from, g_draw_skip_min, g_draw_skip_max, g_draw_info_idx, g_draw_info_minv, g_draw_info_tex; extern int g_draw_info_arm; int gx_render_dump_copy(unsigned index, void (*say)(const char*, ...));
double rsx_display_hz(void);
void log_init(void);
// what the renderer asks of its surroundings
uint8_t* MkwGuestArenaBase(void) { return reinterpret_cast<uint8_t*>(uintptr_t(0x80000000u)); }
const char* mkw_app_dir(void) { return PS3_USRDIR; }
void mkw_lv2_memory(uint64_t* free, uint64_t* total) {
    uint32_t info[2] = {}; lv2syscall1(352, uint64_t(uintptr_t(info))); *total = info[0]; *free = info[1];
}
}

namespace {
// ---- waiting: one lv2 semaphore, so that nobody has to spin
struct Bell {
    uint32_t id = 0;
    std::atomic<bool> waiting{false};
    void make() {
        struct { uint32_t protocol, shared; uint64_t key; int32_t flags; uint32_t pad; char name[8]; } a = {2, 0x200, 0, 0, 0, "gx"};
        lv2syscall4(90, uint64_t(uintptr_t(&id)), uint64_t(uintptr_t(&a)), 0, 1);
        if (int32_t(p1)) ps3_fatal("no semaphore: %x", uint32_t(p1));
    }
    void ring() { std::atomic_thread_fence(std::memory_order_seq_cst); if (waiting.load(std::memory_order_relaxed)) { lv2syscall2(94, id, 1); } }
    template <class F> void wait(uint64_t us, F still) {
        waiting.store(true); std::atomic_thread_fence(std::memory_order_seq_cst);
        if (still()) { lv2syscall2(92, id, us); }
        waiting.store(false);
    }
} s_work;  // for the graphics thread

// ---- the registers, at their offsets from 0xCC000000
constexpr uint32_t CP_STATUS = 0, CP_CONTROL = 2, CP_CLEAR = 4, PE_INTERRUPT = 0x100A, PE_TOKEN = 0x100E, PI_BASE = 0x300C, PI_END = 0x3010, PI_WPTR = 0x3014;
alignas(8) uint8_t s_reg[0x3020];
template <class T> T reg(uint32_t o) { T v; std::memcpy(&v, s_reg + o, sizeof v); return v; }
template <class T> void setReg(uint32_t o, T v) { std::memcpy(s_reg + o, &v, sizeof v); }

// ---- the ring between the two threads. It lies in the game's address range, so that a corner in it has an address like
// one in a display list. In front of it is room for the head of a command that the ring's end cuts in two.
constexpr uint32_t RING_MEMORY = 0x9C000000u, BEFORE = 512u << 10, RING = 2u << 20, LEFT = 256u << 10;
uint8_t* const s_ring = reinterpret_cast<uint8_t*>(uintptr_t(RING_MEMORY + BEFORE));
std::atomic<uint64_t> s_written{0}, s_read{0};
uint64_t s_rung = 0, s_stalls = 0;
bool s_up = false;

void publish() { s_rung = s_written.load(std::memory_order_relaxed); s_work.ring(); }
void toRing(const uint8_t* p, uint32_t n) {
    while (n) {
        const uint64_t at = s_written.load(std::memory_order_relaxed);
        // the SPUs may still be reading corners from commands already gone through
        const uint64_t used = at - s_read.load(std::memory_order_acquire), room = used < RING - LEFT ? RING - LEFT - used : 0;
        if (!room) { s_stalls++; publish(); usleep(50); continue; }
        const uint32_t off = uint32_t(at % RING);
        uint32_t k = n < room ? n : uint32_t(room);
        if (k > RING - off) k = RING - off;
        std::memcpy(s_ring + off, p, k);
        s_written.store(at + k, std::memory_order_release);
        p += k; n -= k;
    }
    if (s_written.load(std::memory_order_relaxed) - s_rung >= 4096) publish();
}

// ---- a display list being made: the bytes go to the game's memory, 32 at a time
uint8_t s_burst[32];
uint32_t s_burstSize = 0;
bool linked() { return reg<uint16_t>(CP_CONTROL) & 0x10; }
void toList(const uint8_t* p, uint32_t n) {
    while (n) {
        uint32_t k = 32 - s_burstSize; if (k > n) k = n;
        std::memcpy(s_burst + s_burstSize, p, k); s_burstSize += k; p += k; n -= k;
        if (s_burstSize < 32) return;
        s_burstSize = 0;
        const uint32_t base = reg<uint32_t>(PI_BASE) & 0x1FFFFFE0u, end = reg<uint32_t>(PI_END) & 0x1FFFFFE0u, raw = reg<uint32_t>(PI_WPTR);
        uint32_t w = raw & 0x1FFFFFE0u, wrap = raw & 0x20000000u;
        if (end <= base) continue;  // no place to write to yet
        if (inRam(w | 0x80000000u, 32)) { std::memcpy(reinterpret_cast<void*>(uintptr_t(w | 0x80000000u)), s_burst, 32); dirty_mark(w | 0x80000000u, 32); }
        w += 32; if (w >= end) { w = base; wrap = 0x20000000u; }
        setReg<uint32_t>(PI_WPTR, w | wrap);
    }
}

// ---- the second thread: reading commands
const GxSink* s_sink;
std::atomic<uint32_t> s_finish{0}, s_token{0};
uint32_t s_finishSeen = 0, s_tokenSeen = 0;
uint32_t s_vcdLo, s_vcdHi, s_vatA[8], s_vatB[8], s_vatC[8], s_size[8];
uint8_t s_sizeKnown;
uint64_t s_draws, s_lists, s_unknown;

template <class T> T rd(const uint8_t* p) { T v; std::memcpy(&v, p, sizeof v); return v; }
uint32_t bits(uint32_t v, unsigned low, unsigned n) { return v >> low & ((1u << n) - 1); }
uint32_t part(uint32_t format) { return format < 2 ? 1 : format < 4 ? 2 : 4; }
uint32_t stored(uint32_t type, uint32_t direct) { return type == 1 ? direct : type == 2 ? 1 : type == 3 ? 2 : 0; }
uint32_t vertexSize(unsigned vat) {  // one byte off here and every command after it is misread
    if (s_sizeKnown >> vat & 1) return s_size[vat];
    const uint32_t lo = s_vcdLo, hi = s_vcdHi, a = s_vatA[vat], b = s_vatB[vat], c = s_vatC[vat];
    static const uint8_t color[8] = {2, 3, 4, 2, 3, 4, 0, 0}, elem[8] = {21, 0, 9, 18, 27, 5, 14, 23}, fmt[8] = {22, 1, 10, 19, 28, 6, 15, 24};
    uint32_t n = 0;
    for (unsigned i = 0; i < 9; i++) n += bits(lo, i, 1);
    n += stored(bits(lo, 9, 2), (bits(a, 0, 1) ? 3 : 2) * part(bits(a, 1, 3)));
    const uint32_t vectors = bits(a, 9, 1) ? 3 : 1, type = bits(lo, 11, 2);
    uint32_t normal = stored(type, 3 * vectors * part(bits(a, 10, 3)));
    if (bits(a, 31, 1) && vectors == 3 && type >= 2) normal *= 3;
    n += normal + stored(bits(lo, 13, 2), color[bits(a, 14, 3)]) + stored(bits(lo, 15, 2), color[bits(a, 18, 3)]);
    const uint32_t group[8] = {a, b, b, b, b, c, c, c};
    for (unsigned i = 0; i < 8; i++) n += stored(bits(hi, 2 * i, 2), (bits(group[i], elem[i], 1) ? 2 : 1) * part(bits(group[i], fmt[i], 3)));
    s_sizeKnown |= 1u << vat;
    return s_size[vat] = n;
}
void loadCp(uint8_t r, uint32_t v) {
    const unsigned n = r & 15;
    switch (r & 0xF0) {
        case 0x50: if (s_vcdLo != v) { s_vcdLo = v; s_sizeKnown = 0; } break;
        case 0x60: if (s_vcdHi != v) { s_vcdHi = v; s_sizeKnown = 0; } break;
        case 0x70: if (n < 8 && s_vatA[n] != v) { s_vatA[n] = v; s_sizeKnown &= ~(1u << n); } break;
        case 0x80: if (n < 8 && s_vatB[n] != v) { s_vatB[n] = v; s_sizeKnown &= ~(1u << n); } break;
        case 0x90: if (n < 8 && s_vatC[n] != v) { s_vatC[n] = v; s_sizeKnown &= ~(1u << n); } break;
    }
    mkw_sink_load_cp(nullptr, r, v);
}
// Where the time of the slowest picture since the last line in the log went
struct Slow { uint32_t whole, idle, spu, build, builds, drawing, buffer, ring; } s_slow;
extern "C" unsigned prof_since(uint32_t* out);
uint32_t s_slowParts[32];
uint64_t s_idle; unsigned s_over20, s_over30;
struct Late { uint32_t picture, whole, idle, buffer, spu, build, shapes, points, corners, textures; } s_late[12]; unsigned s_lates;  // every slow one, not only the slowest
void pictureDone() {
    static uint64_t at, idle, spu, build, builds, drawn, buffer, ring, s_pictures, lateDraws, lateVerts;
    uint32_t parts[32] = {}; prof_since(parts);  // all nothing unless the phases are being timed
    const uint64_t t = ticks(), b = g_sg_ticks[0] + g_sg_ticks[1] + g_sg_ticks[2] + g_sg_ticks[3], w = t - at;
    if (at && w < 79800000u * 2ull) {
        if (w > 79800u * 20) s_over20++;
        if (w > 79800u * 20 && s_lates < 12) s_late[s_lates++] = {uint32_t(s_pictures), uint32_t(w), uint32_t(s_idle - idle), uint32_t(g_flip_wait_ticks - buffer), uint32_t(g_spu_join_ticks - spu), uint32_t(b - build), uint32_t(g_ppu_draws - lateDraws), uint32_t(g_ppu_verts - lateVerts), parts[7], parts[9]};
        if (w > 79800u * 30) s_over30++;
        if (w > s_slow.whole) std::memcpy(s_slowParts, parts, sizeof parts);
        if (w > s_slow.whole) s_slow = {uint32_t(w), uint32_t(s_idle - idle), uint32_t(g_spu_join_ticks - spu), uint32_t(b - build), uint32_t(g_sg_count - builds), uint32_t(s_draws - drawn), uint32_t(g_flip_wait_ticks - buffer), uint32_t(g_ring_wait_ticks - ring)};
    }
    ps3_mark_picture(); s_pictures++; lateDraws = g_ppu_draws; lateVerts = g_ppu_verts;
    at = t; idle = s_idle; spu = g_spu_join_ticks; build = b; builds = g_sg_count; drawn = s_draws; buffer = g_flip_wait_ticks; ring = g_ring_wait_ticks;
}
uint32_t s_skipBp[8] = {};  // the registers from 0x49 on, for a copy
// A picture that takes longer than its refresh would slow the whole game down. So once the time lost adds up, a picture is
// left out: its commands are read, but nothing is drawn or copied, and the game goes on at its own speed. The game also
// makes textures by drawing (light, coins); one picture without them only leaves those as they were. That holds as long
// as every picture makes the same ones, so nothing is left out until this has been so for a while. And it only helps
// where the drawing is what takes long, not the game.
struct { bool now; unsigned row, same; int64_t late; uint32_t copies, wereCopies, hash, wasHash[2]; uint64_t at, idle, flip, count; bool slow; } s_skip;
constexpr bool SKIPS = false;  // not yet: how this game counts its pictures has to be known first
unsigned s_slowerDrawing = 0, s_slowerGame = 0;
void skipCopy(uint32_t w) {
    const uint32_t* const b = s_skipBp;  // where from, how large, where to
    for (const uint32_t v : {b[0x49 - 0x49], b[0x4A - 0x49], b[0x4B - 0x49], b[0x4D - 0x49], w}) s_skip.hash = (s_skip.hash ^ v) * 16777619u;
    s_skip.copies++;
}
extern uint32_t s_picture;
void skipPicture() {
    s_picture++;
    // for trying this out where everything is fast: the file holds how many milliseconds each picture shall take longer
    // (tenths of them), and the second number how many more the game itself takes
    static bool asked = false;
    if (!asked) {
        asked = true;
        if (FILE* f = std::fopen("/dev_hdd0/game/" PS3_ID "/USRDIR/debug/slower.txt", "r")) {
            unsigned a = 0, b = 0; std::fscanf(f, "%u %u", &a, &b); std::fclose(f);
            if (a > 1000) a = 0; if (b > 1000) b = 0;
            s_slowerDrawing = a; s_slowerGame = b; ps3_log("[gx] every picture takes %u tenths of a ms longer to draw and %u to make, as asked\n", a, b);
        }
    }
    if (s_slowerDrawing && !s_skip.now) usleep(s_slowerDrawing * 100);
    const uint64_t t = ticks(); const double hz = rsx_display_hz();
    const int64_t refresh = int64_t(79800000.0 / (hz > 0.0 ? hz : 59.94)), took = int64_t(t - s_skip.at);
    if (!s_skip.now) {
        const int64_t busy = took - int64_t(s_idle - s_skip.idle) - int64_t(g_flip_wait_ticks - s_skip.flip);
        s_skip.slow = busy > refresh * 9 / 10;
    }
    s_skip.at = t; s_skip.idle = s_idle; s_skip.flip = g_flip_wait_ticks;
    s_skip.same = (s_skip.hash == s_skip.wasHash[0] || s_skip.hash == s_skip.wasHash[1]) && s_skip.copies == s_skip.wereCopies ? s_skip.same + 1 : 0;
    s_skip.wasHash[1] = s_skip.wasHash[0]; s_skip.wasHash[0] = s_skip.hash; s_skip.wereCopies = s_skip.copies; s_skip.hash = 0; s_skip.copies = 0;
    s_skip.late += took - refresh * 51 / 50;  // two clocks are never quite the same
    if (s_skip.late < 0) s_skip.late = 0;
    if (s_skip.late > refresh * 2) s_skip.late = refresh * 2;
    if (s_skip.now) s_skip.count++;
    s_skip.row = s_skip.now ? s_skip.row + 1 : 0;
    s_skip.now = SKIPS && s_skip.slow && s_skip.same >= 10 && (s_skip.row == 0 ? s_skip.late > refresh * 6 / 10 : s_skip.row == 1 && s_skip.late > refresh);
}
uint64_t s_gameJoin;
void joinForGame() { const unsigned long long t = g_spu_join_ticks; spu_vtx_join(); s_gameJoin += g_spu_join_ticks - t; }
// A finished picture goes to the screen with the next command after it, or once there is none. What follows it in the stream
// is the game asking whether all is done, and it need not wait for the screen: nothing is read from its memory any more.
uint32_t s_later = 0;
void showNow() {
    const uint32_t w = s_later; s_later = 0;
    if (!s_skip.now) { menu_play(); mkw_sink_load_bp(nullptr, w); }
    pictureDone(); skipPicture();
}
inline void before() { if (s_later) showNow(); }
void finished() { joinForGame(); s_finish.fetch_add(1, std::memory_order_release); kernel_ring(); }
void loadBp(uint32_t w) {
    if (s_later) { if (w == 0x45000002u) { finished(); showNow(); mkw_sink_load_bp(nullptr, w); return; } showNow(); }
    if (w >> 24 >= 0x49 && w >> 24 < 0x51) s_skipBp[(w >> 24) - 0x49] = w;
    if (w >> 24 == 0x52) {
        if (w & 0x4000) { s_later = w; return; }
        skipCopy(w);
        if (!s_skip.now) mkw_sink_load_bp(nullptr, w);
        return;
    }
    mkw_sink_load_bp(nullptr, w);
    switch (w >> 24) {
        case 0x45: if (w & 2) finished(); break;  // the game may change its corners now
        case 0x47: case 0x48:
            if (w >> 24 == 0x48) joinForGame();
            __atomic_store_n(reinterpret_cast<uint16_t*>(s_reg + PE_TOKEN), uint16_t(w), __ATOMIC_RELEASE);
            if (w >> 24 == 0x48) { s_token.fetch_add(1, std::memory_order_release); kernel_ring(); }
            break;
    }
}
bool joinable(uint8_t op) { const uint8_t k = op & 0xF8; return k == 0x80 || k == 0x88 || k == 0x90 || k == 0x98 || k == 0xA0; }
uint32_t indices(uint8_t op, uint32_t n) { switch (op & 0xF8) { case 0x90: return n / 3 * 3; case 0x98: case 0xA0: return n >= 3 ? (n - 2) * 3 : 0; default: return n / 4 * 6; } }

// The last commands read, for the log when one is not known: then the size of one before it was wrong
struct Seen { const uint8_t* at; uint32_t n, size; uint8_t op, a; } s_seen[16]; unsigned s_seenN;
constexpr bool SEES = false;  // when commands get lost: remember the last ones
inline void saw(const uint8_t* at, uint8_t op, uint8_t a, uint32_t n, uint32_t size) { if (SEES) s_seen[s_seenN++ & 15] = {at, n, size, op, a}; }
void lost(const uint8_t* start, const uint8_t* p, const uint8_t* end, bool list) {
    static unsigned times = 0; if (times >= 3 || s_unknown >= 8) return; times++;
    ps3_log("[gx] lost at %p (%s, begins at %p), corners %08x %08x\n", (const void*)p, list ? "a list" : "the stream", (const void*)start, unsigned(s_vcdLo), unsigned(s_vcdHi));
    for (unsigned i = 0; i < 8; i++) if (s_sizeKnown >> i & 1) ps3_log("[gx]   format %u: %08x %08x %08x, %u bytes\n", i, unsigned(s_vatA[i]), unsigned(s_vatB[i]), unsigned(s_vatC[i]), unsigned(s_size[i]));
    for (unsigned i = 0; i < 16; i++) { const Seen& e = s_seen[(s_seenN + i) & 15]; ps3_log("[gx]   %p: %02x %02x, %u of %u\n", (const void*)e.at, e.op, e.a, unsigned(e.n), unsigned(e.size)); }
    const uint8_t* q = p - start > 160 ? p - 160 : start;
    for (; q < end && q < p + 64; q += 32) { char line[72]; unsigned k = 0; for (unsigned i = 0; i < 32 && q + i < end; i++) k += unsigned(snprintf(line + k, 4, "%02x", q[i])); ps3_log("[gx]   %p %s\n", (const void*)q, line); }
}

// A pixel register that holds this already: nothing to do, unless it is one that acts, or a mask waits for the next write
const uint32_t* s_bpNow = nullptr; uint64_t s_bpAll, s_bpSame;
struct Acts { bool at[256] = {}; constexpr Acts() { for (int i : {0x45, 0x47, 0x48, 0x52, 0x64, 0x65, 0x66, 0x67, 0x68, 0xFE}) at[i] = true; } };
constexpr Acts s_acts;

// A mask and the write it is for, together: whether nothing is different afterwards
inline bool sameMasked(uint32_t mask, uint32_t w) {
    const uint32_t r = w >> 24, now = s_bpNow[r];
    return mask >> 24 == 0xFE && r != 0xFE && !s_acts.at[r] && (r < 0xE0 || r > 0xE7) && s_bpNow[0xFE] == 0xFFFFFF && !((now ^ w) & mask & 0xFFFFFF);
}

// Where the strips of a shape in a display list end. To find that, the head of every strip has to be looked at, and on a PS3
// each lies in a line of memory of its own. So it is kept until the list's memory changes; the head of
// the last strip, next to what is read afterwards anyway, is compared as well, and now and then all is read again.
struct alignas(64) Kept { uint32_t at, limit, bytes, prims, corners, index, seq, made, last, word; uint16_t size; uint8_t vat, op; };
constexpr uint32_t KEPT = 4096; alignas(128) Kept s_kept[KEPT]; uint32_t s_picture = 0; uint64_t s_keptHits, s_keptMade, s_keptWrong;

// Reads whole commands; what is left of one that has not arrived in full waits for the next turn.
size_t parse(const uint8_t* const start, size_t n, bool list) {
    const uint8_t *p = start, *const end = start + n;
    // Commands are read in the order they lie in memory, and a PS3 waits 450 cycles for a line it has not asked for before.
    // Three lines ahead for the stream; a short list is registers, all of it; a long one is a shape, whose strips are passed over.
    const auto lineOf = [](const uint8_t* a) { return reinterpret_cast<const uint8_t*>(uintptr_t(a) & ~uintptr_t(127)); };
    const uint8_t* ahead = lineOf(start) + 128; const size_t by = !list || n <= 1024 ? 384 : 0;
    while (p < end) {
        if (ahead < p + by) { if (ahead < p) ahead = lineOf(p); for (; ahead < p + by && ahead < end; ahead += 128) __builtin_prefetch(ahead); }
        const size_t have = size_t(end - p);
        const uint8_t op = *p;
        if (op >= 0x80 && op < 0xC0) {
            if (have < 3) break;
            before();
            const unsigned vat = op & 7; const uint32_t count = rd<uint16_t>(p + 1), size = vertexSize(vat);
            const size_t total = 3 + size_t(count) * size;
            saw(p, op, 0, count, size);
            if (!size && count) { lost(start, p, end, list); s_unknown++; p += 3; continue; }
            if (have < total) break;
            if (list && count && joinable(op)) {  // the strips of one shape go over together
                const uint32_t where = uint32_t(uintptr_t(p)), limit = uint32_t(end - p), now = dirty_seq();
                Kept& e = s_kept[(where >> 5) * 2654435761u >> 20];
                const bool known = e.at == where && e.limit == limit && e.size == size && e.vat == vat && e.op == op;
                bool right = known && s_picture - e.made < 256 + (where >> 5 & 63);
                if (right && e.seq != now) { if (dirty_since(where, e.bytes, e.seq)) right = false; else e.seq = now; }
                if (right && rd<uint32_t>(p + e.last) != e.word) { right = false; s_keptWrong++; }
                const uint8_t* stop; uint32_t prims, corners, index;
                if (right) { stop = p + e.bytes; prims = e.prims; corners = e.corners; index = e.index; s_keptHits++; }
                else {
                    const uint8_t *q = stop = p + total, *head = p; prims = 1; corners = count; index = indices(op, count);
                    for (;;) {
                        while (q < end && !*q) q++;
                        if (end - q < 3 || *q < 0x80 || *q >= 0xC0 || (*q & 7) != vat || !joinable(*q)) break;
                        const uint32_t c2 = rd<uint16_t>(q + 1), i2 = indices(*q, c2); const size_t t2 = 3 + size_t(c2) * size;
                        if (size_t(end - q) < t2 || corners + c2 > 4096 || index + i2 > 8192 || size_t(q + t2 - p) > 60u * 1024 || prims >= 4096) break;
                        head = q; q += t2; stop = q; prims++; corners += c2; index += i2;
                    }
                    if (known && s_picture - e.made >= 256 && e.bytes != uint32_t(stop - p)) s_keptWrong++;  // changed, and nobody said so
                    e = {where, limit, uint32_t(stop - p), prims, corners, index, now, s_picture, uint32_t(head - p), size >= 1 ? rd<uint32_t>(head) : 0, uint16_t(size), uint8_t(vat), op}; s_keptMade++;
                }
                if (prims > 1) { if (!s_skip.now) mkw_sink_draw_run(nullptr, vat, p, uint32_t(stop - p), prims, corners, index, size); s_draws += prims; p = stop; continue; }
            }
            if (!s_skip.now) mkw_sink_draw(nullptr, op & 0xF8, vat, uint16_t(count), p + 3, size);
            s_draws++; p += total; continue;
        }
        switch (op) {
            case 0x00:  // the lists are filled up with these, and there are more of them than of anything else
                for (p++; p < end && uintptr_t(p) & 7; p++) if (*p) goto next;
                while (end - p >= 8 && !*reinterpret_cast<const uint64_t*>(p)) p += 8;
                while (p < end && !*p) p++;
                continue;
            case 0x44: case 0x48: p++; continue;
            case 0x08: if (have < 6) goto out; saw(p, op, p[1], 1, rd<uint32_t>(p + 2)); before(); loadCp(p[1], rd<uint32_t>(p + 2)); p += 6; continue;
            case 0x10: {
                if (have < 5) goto out;
                const uint32_t head = rd<uint32_t>(p + 1); const unsigned count = (head >> 16 & 15) + 1;
                if (have < 5 + count * 4) goto out;
                saw(p, op, 0, count, head);
                before();
                mkw_sink_load_xf(nullptr, uint16_t(head), reinterpret_cast<const uint32_t*>(p + 5), count);
                p += 5 + count * 4; continue;
            }
            case 0x20: case 0x28: case 0x30: case 0x38: {
                if (have < 5) goto out;
                before();
                p = mkw_sink_load_rows(p, end);  // they come in rows, one for each bone and kind
                continue;
            }
            case 0x40: {
                if (have < 9) goto out;
                before();
                const uint32_t a = rd<uint32_t>(p + 1) | 0x80000000u, size = rd<uint32_t>(p + 5);
                saw(p, op, 0, size, a);
                p += 9;
                if (list) { s_unknown++; continue; }
                s_lists++;
                if (!size) continue;
                if (!inRam(a, size)) { if (s_unknown++ < 8) ps3_log("[gx] display list %08x (%x bytes) is outside the game's memory\n", a, size); continue; }
                parse(reinterpret_cast<const uint8_t*>(uintptr_t(a)), size, true);
                continue;
            }
            case 0x61: for (;;) {   // registers come in long rows, and most of them hold the value already: those are passed over in one go
                if (end - p < 5) goto out;
                if (const uint32_t* const now = s_bpNow; now && !SEES && now[0xFE] == 0xFFFFFF) {
                    const uint8_t* const from = p;
                    while (end - p >= 5 && *p == 0x61) {
                        const uint32_t w = rd<uint32_t>(p + 1), r = w >> 24;
                        if (r == 0xFE) { if (end - p < 10 || p[5] != 0x61 || !sameMasked(w, rd<uint32_t>(p + 6))) break; p += 10; continue; }
                        if ((now[r] ^ w) & 0xFFFFFF || s_acts.at[r]) break;
                        p += 5;
                    }
                    if (p != from) { s_bpSame += unsigned(p - from) / 5; if (end - p < 5 || *p != 0x61) break; }
                    s_bpAll++;
                }
                saw(p, op, p[1], 1, rd<uint32_t>(p + 1)); loadBp(rd<uint32_t>(p + 1)); p += 5;
                if (p >= end || *p != 0x61) break;
            }
            continue;
            default:
                lost(start, p, end, list);
                if (s_unknown++ < 8) ps3_log("[gx] unknown command %02x %s, after %llu drawn\n", op, list ? "in a display list" : "in the stream", (unsigned long long)s_draws);
                p++; continue;
        }
        next:;
    }
out:
    return size_t(p - start);
}

volatile bool s_menu = false; uint32_t s_menuFlips; extern "C" uint32_t rsx_flips_shown(void);
void systemEvent(u64 status, u64, void*) {
    if (status == SYSUTIL_EXIT_GAME) ps3_quit("by the player");
    if (status == SYSUTIL_MENU_OPEN) { s_menu = true; s_menuFlips = rsx_flips_shown(); ps3_log("[ps3] the PS button's menu opens\n"); }
    if (status == SYSUTIL_MENU_CLOSE) { s_menu = false; ps3_log("[ps3] the PS button's menu closes, %u pictures shown under it, %u flips were never told of\n", unsigned(rsx_flips_shown() - s_menuFlips), unsigned(g_flips_lost)); }
}
void housekeeping() {
    static uint64_t last, report; static uint64_t shown;
    const uint64_t t = ticks();
    if (t - last < 79800000u / 60) return;
    last = t; sysUtilCheckCallback();
    {   // debug/ps_menu.txt: as if the PS button's menu were open for six seconds out of every twenty, holding the screen
        static int test = -1; static uint64_t from; if (test < 0) { FILE* f = std::fopen("/dev_hdd0/game/" PS3_ID "/USRDIR/debug/ps_menu.txt", "r"); test = 0; if (f) { if (std::fscanf(f, "%d", &test) != 1) test = 1; std::fclose(f); } from = t; }
        if (test) { const bool open = (t - from) / 79800000u % 20 >= 14; if (open != s_menu) { ps3_log("[ps3] the test menu %s, %u pictures shown, %u flips were never told of\n", open ? "opens" : "closes", unsigned(rsx_flips_shown()), unsigned(g_flips_lost)); s_menu = open; rsx_hold_flips = open ? test : 0; } }
    }
    {   // debug/trace.txt: one picture's shapes, the textures made by drawing and the game's memory are written to files next to it, and it is removed
        static int asks = -1; static uint64_t looked; struct stat st; static const char file[] = "/dev_hdd0/game/" PS3_ID "/USRDIR/debug/trace.txt";
        if (asks < 0) { asks = !stat("/dev_hdd0/game/" PS3_ID "/USRDIR/debug", &st); if (asks) g_fp_say = ps3_log; }
        if (asks == 2 && !g_ftrace_arm) { asks = 1; for (unsigned i = 0; i < 96; i++) gx_render_dump_copy(i, ps3_log);
            const struct { const char* name; uint32_t from, size; } parts[] = {{"mem1", 0x80000000u, 24u << 20}, {"mem2", 0x90000000u, 64u << 20}};
            for (auto& m : parts) { char p[128]; std::sprintf(p, "/dev_hdd0/game/%s/USRDIR/debug/%s.bin", PS3_ID, m.name); if (FILE* f = std::fopen(p, "wb")) { std::fwrite(ram(m.from), 1, m.size, f); std::fclose(f); } }
            if (FILE* f = std::fopen(PS3_USRDIR "/debug/stream.bin", "wb")) {  // the last commands the game sent, oldest first
                const uint64_t to = s_read.load(); const size_t off = size_t(to % RING); if (to > RING) std::fwrite(s_ring + off, 1, RING - off, f); std::fwrite(s_ring, 1, off, f); std::fclose(f); }
            ps3_log("[gx] a picture and the game's memory were written down\n"); }
        // debug/mem.txt: the game's memory alone, also when it no longer draws; with that, what each thread does
        if (asks == 1 && t - looked > TICKS && !std::remove("/dev_hdd0/game/" PS3_ID "/USRDIR/debug/mem.txt")) {
            const struct { const char* name; uint32_t from, size; } parts[] = {{"mem1", 0x80000000u, 24u << 20}, {"mem2", 0x90000000u, 64u << 20}};
            for (auto& m : parts) { char p[128]; std::sprintf(p, "/dev_hdd0/game/%s/USRDIR/debug/%s.bin", PS3_ID, m.name); if (FILE* f = std::fopen(p, "wb")) { std::fwrite(ram(m.from), 1, m.size, f); std::fclose(f); } }
            kernel_status(); ps3_log("[gx] the game's memory was written down\n"); }
        if (asks == 1 && t - looked > TICKS) { looked = t; 
            // debug/trace.txt may hold the first shape to write down; debug/skip.txt holds the first and last + 1 of the shapes to leave out
            unsigned a = 0, b = 0; if (FILE* f = std::fopen("/dev_hdd0/game/" PS3_ID "/USRDIR/debug/skip.txt", "r")) { if (std::fscanf(f, "%u %u", &a, &b) != 2) a = b = 0; std::fclose(f); }
            g_draw_skip_min = a; g_draw_skip_max = b;
            // debug/info.txt: the number of a shape to describe in the log, each time it is another one
            static unsigned told = ~0u; if (FILE* f = std::fopen("/dev_hdd0/game/" PS3_ID "/USRDIR/debug/info.txt", "r")) { if (std::fscanf(f, "%u", &a) == 1 && a != told) { told = a; g_draw_info_minv = g_draw_info_tex = 0; g_draw_info_idx = a; g_draw_info_arm = 1; } std::fclose(f); }
            if (!stat(file, &st)) { a = 0; if (FILE* f = std::fopen(file, "r")) { if (std::fscanf(f, "%u", &a) != 1) a = 0; std::fclose(f); } g_ftrace_from = a; unlink(file); g_ftrace_arm = 1; asks = 2; } }
    }
    if (t - report < 79800000ull * 10) return;
    const uint64_t frames = mkw_renderer_frames(); static char text[4096];
    ps3_log("[gx] %.1f pictures a second, %llu drawn, %llu lists, %llu unknown, %llu waits for room, %u gaps in the sound\n", report ? double(frames - shown) * 79800000.0 / double(t - report) : 0.0,
        (unsigned long long)s_draws, (unsigned long long)s_lists, (unsigned long long)s_unknown, (unsigned long long)s_stalls, unsigned(ps3_sound_gaps()));
    const auto ms = [](uint32_t v) { return double(v) / 79800.0; };
    {
        uint32_t left = 0, first[4], single = 0, odd = 0; spu_vtx_health(&left, first, &single, &odd);
        ps3_log("[gx] SPUs: %u transfers left out (first: %s %05x and %08x, %u bytes), %u points fetched one by one, %u of them not at a multiple of 16\n", unsigned(left), first[0] ? "from" : "to", unsigned(first[1]), unsigned(first[2]), unsigned(first[3]), unsigned(single), unsigned(odd));
    }
    ps3_log("[gx] slowest picture %.1f ms: %.1f waiting for the game, %.1f for the SPUs, %.1f for a free buffer, %.1f for the RSX to read on, %.1f making %u shaders, %u drawn; %u over 20 ms, %u over 30\n",
        ms(s_slow.whole), ms(s_slow.idle), ms(s_slow.spu), ms(s_slow.buffer), ms(s_slow.ring), ms(s_slow.build), unsigned(s_slow.builds), unsigned(s_slow.drawing), s_over20, s_over30);
    if (s_slowParts[0]) ps3_log("[gx] of it: %.1f reading and waiting, %.1f lists, %.1f state, %.1f drawing begun %.1f + %.1f, %.1f SPU jobs, %.1f corners, %.1f textures, %.1f programs (%.1f written), %.1f commands, %.1f constants, %.1f lights, %.1f waiting for SPUs, %.1f for the refresh, %.1f for the RSX\n",
        ms(s_slowParts[0]), ms(s_slowParts[3]), ms(s_slowParts[4]), ms(s_slowParts[2] + s_slowParts[5]), ms(s_slowParts[2]), ms(s_slowParts[5]), ms(s_slowParts[6]), ms(s_slowParts[7]), ms(s_slowParts[9]), ms(s_slowParts[10]), ms(s_slowParts[1]), ms(s_slowParts[11]), ms(s_slowParts[15]), ms(s_slowParts[16]), ms(s_slowParts[8]), ms(s_slowParts[13]), ms(s_slowParts[14]));
    std::memset(s_slowParts, 0, sizeof s_slowParts);
    for (unsigned i = 0; i < s_lates; i++) { const Late& l = s_late[i]; ps3_log("[gx] slow picture %u: %.1f ms, %.1f waiting for the game, %.1f for a buffer, %.1f for the SPUs, %.1f making shaders; %u shapes with %u points on the main processor; %.1f corners, %.1f textures\n",
        unsigned(l.picture), ms(l.whole), ms(l.idle), ms(l.buffer), ms(l.spu), ms(l.build), unsigned(l.shapes), unsigned(l.points), ms(l.corners), ms(l.textures)); }
    s_lates = 0;
    {   // where an average picture's time goes
        static uint64_t was[7], n0; const uint64_t now[7] = {t, s_idle, g_spu_join_ticks, g_ring_wait_ticks, g_flip_wait_ticks, g_ring_wraps, s_gameJoin}, n = frames - n0;
        if (n0 && n) ps3_log("[gx] an average picture: %.1f ms, %.1f waiting for the game, %.1f for the SPUs (%.1f before the game goes on), %.1f for the RSX to read on, %.1f for a free buffer, %.0f runs of commands\n",
            double(now[0] - was[0]) / 79800.0 / double(n), double(now[1] - was[1]) / 79800.0 / double(n), double(now[2] - was[2]) / 79800.0 / double(n), double(now[6] - was[6]) / 79800.0 / double(n),
            double(now[3] - was[3]) / 79800.0 / double(n), double(now[4] - was[4]) / 79800.0 / double(n), double(now[5] - was[5]) / double(n));
        { uint32_t v[4]; vram_state(v); ps3_log("[gx] graphics memory: %u KB in %u pieces, %u KB free, the largest %u KB\n", unsigned(v[0]), unsigned(v[3]), unsigned(v[1]), unsigned(v[2])); }
        char cost[256]; gx_render_texture_cost(cost, sizeof cost); ps3_log("[gx] textures in these ten seconds: %s\n", cost);
        static uint64_t kept[4]; const uint64_t k[4] = {g_kept_hits, g_kept_made, g_kept_changed, g_spu_jobs};
        // debug/phases.txt: where the drawing thread's time goes (measuring costs some itself)
        { static int phases = -1; if (phases < 0) { FILE* f = std::fopen(PS3_USRDIR "/debug/phases.txt", "r"); phases = f != nullptr; if (f) std::fclose(f); }
          if (phases) { char line[1100]; snprintf(line, sizeof line, "%s", mkw_renderer_profile()); for (char* p = std::strtok(line, "\n"); p; p = std::strtok(nullptr, "\n")) ps3_log("[phase] %s\n", p); } }
        { static uint64_t w[8]; const uint64_t v[8] = {g_small_begun, g_small_joined, g_small_cut[0], g_small_cut[1], g_small_cut[2], g_small_cut[3], g_small_cut[4], 0}; double d[8]; for (unsigned i = 0; i < 8; i++) { d[i] = n ? double(v[i] - w[i]) / double(n) : 0.0; w[i] = v[i]; }
          ps3_log("[gx] small shapes a picture: %.0f begin a draw, %.0f join it; what follows does not join for its colours or textures %.0f, matrices %.0f, format %.0f, size %.0f, else %.0f\n", d[0], d[1], d[2], d[3], d[4], d[5], d[6]); }
        { static uint64_t w[10]; double d[10]; for (unsigned i = 0; i < 10; i++) { const uint64_t v = g_small_no[i / 5][i % 5]; d[i] = n ? double(v - w[i]) / double(n) : 0.0; w[i] = v; }
          for (unsigned i = 0; i < 10; i += 5) ps3_log("[gx] small shapes %s that go alone, a picture: kind %.0f, joints %.0f, textures placed by corners %.0f, by directions %.0f, else %.0f\n", i ? "the game writes" : "out of lists", d[i], d[i + 1], d[i + 2], d[i + 3], d[i + 4]); }
        { static uint64_t was; if (n) ps3_log("[gx] single shapes drawn as they were: %.1f a picture\n", double(g_kept_single - was) / double(n)); was = g_kept_single; }
        { char line[300]; unsigned at = 0; line[0] = 0; for (auto& x : g_small_xf) if (x.n && n && at + 24 < sizeof line) at += unsigned(snprintf(line + at, sizeof line - at, " %x %.1f", unsigned(x.at), double(x.n) / double(n)));
          std::memset(g_small_xf, 0, sizeof g_small_xf); ps3_log("[gx] matrix memory that ended a shared draw, each with how often a picture:%s\n", line); }
        { static uint32_t was[256]; char line[200]; unsigned at = 0; line[0] = 0; uint32_t d[256]; for (unsigned i = 0; i < 256; i++) { d[i] = g_bp_by[i] - was[i]; was[i] = g_bp_by[i]; }
          for (unsigned k = 0; k < 12 && n; k++) { unsigned best = 0; for (unsigned i = 1; i < 256; i++) if (d[i] > d[best]) best = i; if (!d[best]) break; at += unsigned(snprintf(line + at, sizeof line - at, " %02x %.0f", best, double(d[best]) / double(n))); d[best] = 0; }
          ps3_log("[gx] pixel registers that changed most, each with how often a picture:%s\n", line); }
        { static uint64_t built, again; ps3_log("[gx] programs made: %llu, of them %llu the same as an earlier one in other colours\n", (unsigned long long)(g_sg_count - built), (unsigned long long)(g_fp_recolored - again)); built = g_sg_count; again = g_fp_recolored; }
        { static uint64_t w[5]; const uint64_t q[5] = {s_keptHits, s_keptMade, s_keptWrong, s_bpSame, s_bpAll}; if (n0 && n)
            ps3_log("[gx] ends of shapes a picture: %.0f known, %.1f looked for; %llu had changed unsaid; pixel registers: %.0f that hold it already, %.0f others\n", double(q[0] - w[0]) / double(n), double(q[1] - w[1]) / double(n), (unsigned long long)(q[2] - w[2]), double(q[3] - w[3]) / double(n), double(q[4] - w[4]) / double(n));
          std::memcpy(w, q, sizeof w); }
        if (n0 && n) { char why[500]; gx_render_why(why, sizeof why, double(n)); ps3_log("[gx] converted a picture: %s\n", why); }
        if (n0 && n) ps3_log("[gx] shapes a picture: %.0f drawn as they were, %.0f converted jobs; in ten seconds %llu newly kept, %llu had changed; %u KB kept, begun again %llu times\n",
            double(k[0] - kept[0]) / double(n), double(k[3] - kept[3]) / double(n), (unsigned long long)(k[1] - kept[1]), (unsigned long long)(k[2] - kept[2]), g_keep_used >> 10, (unsigned long long)g_kept_full);
        static uint64_t ppu[3]; const uint64_t q[3] = {g_ppu_draws, g_ppu_verts, g_spu_too_big};
        if (n0 && n) ps3_log("[gx] left to the main processor a picture: %.1f shapes, %.0f points; %.1f shapes were more than one job\n", double(q[0] - ppu[0]) / double(n), double(q[1] - ppu[1]) / double(n), double(q[2] - ppu[2]) / double(n));
        std::memcpy(ppu, q, sizeof ppu);
        { char left[400]; gx_render_left(left, sizeof left); if (left[0]) ps3_log("[gx] their formats:%s\n", left); }
        { static uint32_t w[2]; if (n0 && n) ps3_log("[gx] shapes cut into jobs a picture: %.0f as before, %.1f anew\n", double(uint32_t(g_cuts_known - w[0])) / double(n), double(uint32_t(g_cuts_made - w[1])) / double(n)); w[0] = g_cuts_known; w[1] = g_cuts_made; }
        { static uint64_t w; if (n0 && n) ps3_log("[gx] calls to wake the SPUs: %.1f a picture\n", double(g_spu_signals - w) / double(n)); w = g_spu_signals; }
        std::memcpy(kept, k, sizeof kept);
        std::memcpy(was, now, sizeof was); n0 = frames;
    }
    { static uint64_t n0; if (n0) ps3_report_counts(double(frames - n0)); n0 = frames; }
    {
        static uint64_t idle, time; const uint64_t i = kernel_idle(); static uint64_t sounds; const uint64_t f = dsp_frames();
        if (time) ps3_log("[gx] the game's side: %.0f%% of the time at work, %.1f blocks of sound a second, %u lost so far\n", 100.0 - 100.0 * double(i - idle) / double(t - time), double(f - sounds) * 79800000.0 / double(t - time), unsigned(hw_blocks_lost()));
        { static uint64_t w[4]; const uint64_t v[4] = {dsp_ticks(), ps3_fed_ticks(), ps3_feeds(), frames}; const double p = double(v[3] - w[3]);
          if (time && p > 0) ps3_log("[gx] of it, a picture: %.2f ms for the sound, %.2f ms to hand over the graphics in %.0f pieces; the rest is the game's own code\n", double(v[0] - w[0]) / 79800.0 / p, double(v[1] - w[1]) / 79800.0 / p, double(v[2] - w[2]) / p); std::memcpy(w, v, sizeof w); }
        idle = i; time = t; sounds = f;
    }
    { static uint64_t left; if (s_skip.count != left) ps3_log("[gx] %llu pictures left out to keep the game at its speed\n", (unsigned long long)(s_skip.count - left)); left = s_skip.count; }
    if (const uint64_t from = s_read.load(), to = s_written.load(); from != to && frames == shown) {
        const uint8_t* const b = s_ring + from % RING; ps3_log("[gx] %u bytes of commands are waiting: %02x %02x %02x %02x %02x %02x %02x %02x\n", unsigned(to - from), b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
    }
    { unsigned system, own; ps3_free_memory(&system, &own); ps3_log("[ps3] main memory: %u KB not taken yet, %u KB free in what was\n", system, own); }
    { unsigned n, kb = gx_copies_kb(&n); ps3_log("[gx] copies of the screen: %u, %u KB of graphics memory\n", n, kb); }
    {   // is it the RSX that is too slow?
        static uint64_t ticksWas; static uint32_t countWas, longWas; const uint64_t a = g_rsx_behind_ticks; const uint32_t n = g_rsx_behind_count, l = g_rsx_behind_long;
        if (n != countWas) ps3_log("[gx] the RSX is through with a picture %.1f ms after its last command; over 14 ms for %u of %u\n", double(a - ticksWas) / 79800.0 / double(n - countWas), unsigned(l - longWas), unsigned(n - countWas));
        ticksWas = a; countWas = n; longWas = l;
        static uint32_t narrowWas; if (g_narrow_pictures != narrowWas) ps3_log("[gx] %u pictures drawn narrower to keep up, %u changes of width so far\n", unsigned(g_narrow_pictures - narrowWas), unsigned(g_narrow_changes)); narrowWas = g_narrow_pictures;
    }
    s_slow = {}; s_over20 = s_over30 = 0;
    if (FILE* f = std::fopen(PS3_USRDIR "/debug/none.txt", "r")) { std::fscanf(f, "%d", &g_xf_light_none); std::fclose(f); std::remove(PS3_USRDIR "/debug/none.txt"); }
    if (!std::remove("/dev_hdd0/game/" PS3_ID "/USRDIR/debug/light.txt")) g_light_report = 1;
    if (!std::remove(PS3_USRDIR "/debug/pixels.txt")) g_pixel_report = 1;
    if (!std::remove(PS3_USRDIR "/debug/jobs.txt")) g_job_record = 1;
    if (!std::remove(PS3_USRDIR "/debug/forget.txt")) g_kept_forget = 1;
    static unsigned reports;
    if (reports++ < 6 || reports % 30 == 0) { mkw_renderer_stats(text, sizeof text); ps3_log("%s\n", text); }
    report = t; shown = frames;
}
void* thread(void*) {
    log_init();
    s_sink->start(s_sink->ctx); s_bpNow = mkw_renderer_bp();
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, systemEvent, nullptr);
    uint64_t at = 0;
    for (;;) {
        housekeeping();
        const uint64_t to = s_written.load(std::memory_order_acquire);
        size_t used = 0;
        if (to != at) {
            const size_t off = size_t(at % RING), have = size_t(to - at), first = off + have <= RING ? have : RING - off;
            mkw_prof_parse_begin(); used = parse(s_ring + off, first, false); mkw_prof_parse_end();
            if (used < first && first < have) {  // cut in two by the end of the ring: its head goes in front of the start
                const size_t head = first - used;
                if (head > BEFORE) ps3_fatal("a graphics command of more than %u bytes", unsigned(head));
                std::memcpy(s_ring - head, s_ring + off + used, head);
                const size_t more = parse(s_ring - head, head + (have - first), false);
                if (more >= head) used += more;
                else if (more) ps3_fatal("the graphics commands went out of step");
            }
            at += used; s_read.store(at, std::memory_order_release);
        }
        if (!used && s_later) { showNow(); continue; }
        if (!used) { const uint64_t t = ticks(); rsx_ring_release(); s_work.wait(2000, [&] { return s_written.load(std::memory_order_acquire) == to; }); s_idle += ticks() - t; }
    }
}
}

extern "C" int rsx_xmb_menu_open(void) { return s_menu; }
// memory the renderer may have made a texture from has changed
extern "C" void GxNotifyGuestRamDmaWrite(uint32_t a, uint32_t n) { dirty_mark(a, n); }

namespace gx {
void start() {
    s_work.make(); setReg<uint16_t>(CP_STATUS, 0x000C); s_sink = mkw_renderer_sink(); s_up = true;
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 1 << 20);
    pthread_t t; if (pthread_create(&t, &a, thread, nullptr)) ps3_fatal("cannot start the graphics thread");
}
void feed(const uint8_t* p, uint32_t n) { if (linked()) toRing(p, n); else toList(p, n); }
void flush() { if (!s_up) return; ps3_drain_fifo(); if (s_rung != s_written.load(std::memory_order_relaxed)) publish(); }
bool owns(uint32_t a) { const uint32_t o = a & 0x01FFFFFFu; return o < 0x80 || (o >= 0x1000 && o < 0x1100) || (o >= PI_BASE && o < 0x3018); }
uint32_t read(uint32_t a, uint32_t size) {
    const uint32_t o = a & 0x01FFFFFFu;
    // What is waiting for an answer does not show: the game writes back what it read, and would answer the other one too
    if (o == PE_INTERRUPT) return reg<uint16_t>(o) & 3;
    return size == 4 ? reg<uint32_t>(o) : size == 2 ? __atomic_load_n(reinterpret_cast<uint16_t*>(s_reg + o), __ATOMIC_ACQUIRE) : s_reg[o];
}
void write(uint32_t a, uint32_t v, uint32_t size) {
    const uint32_t o = a & 0x01FFFFFFu; const bool was = linked();
    switch (o) {
        case CP_STATUS: setReg<uint16_t>(o, uint16_t(reg<uint16_t>(o) & ~(v & 0x10))); return;
        case CP_CLEAR: setReg<uint16_t>(CP_STATUS, uint16_t(reg<uint16_t>(CP_STATUS) & ~(v & 3))); return;
        case PE_INTERRUPT: { const uint16_t old = reg<uint16_t>(o); setReg<uint16_t>(o, uint16_t((v & 3) | (old & 0xC & ~(v & 0xC)))); return; }
    }
    if (size == 4) setReg<uint32_t>(o, v); else if (size == 2) setReg<uint16_t>(o, uint16_t(v)); else s_reg[o] = uint8_t(v);
    if (o == CP_CONTROL && linked() && !was && s_burstSize) { const uint32_t n = s_burstSize; s_burstSize = 0; toRing(s_burst, n); }
    if (o == PI_WPTR && !linked()) s_burstSize = 0;
}

// What the graphics chip asks attention for: the picture is done, a mark in the stream was reached
uint32_t causes() {
    const uint32_t finish = s_finish.load(std::memory_order_acquire), token = s_token.load(std::memory_order_acquire);
    uint16_t pe = reg<uint16_t>(PE_INTERRUPT);
    if (finish != s_finishSeen) { s_finishSeen = finish; pe |= 8; }
    if (token != s_tokenSeen) { s_tokenSeen = token; pe |= 4; }
    setReg<uint16_t>(PE_INTERRUPT, pe);
    return ((pe & 0xA) == 0xA ? 0x400u : 0) | ((pe & 5) == 5 ? 0x200u : 0);
}
}

// The game empties the processor's cache after it writes something the graphics chip will read. There is nothing to empty
// here, but it says which memory has changed.
static bool changed(CpuContext& c) { if (c.gpr[4]) dirty_mark(c.gpr[3], c.gpr[4]); return false; }
GAME_FUNCTION(0x805B5440, DCFlushRange) { return changed(c); }
GAME_FUNCTION(0x805B5470, DCStoreRange) { return changed(c); }
GAME_FUNCTION(0x805B54A0, DCFlushRangeNoSync) { return changed(c); }
GAME_FUNCTION(0x805B54D0, DCStoreRangeNoSync) { return changed(c); }
