// The game's own operating system runs as it is, threads and all. What a Wii's processor did for it is here: keeping and
// loading a thread's registers, and interrupts. An interrupt is taken where the game allows it again (OSRestoreInterrupts,
// OSEnableInterrupts) or where it has nothing to do.
#include "ps3_runtime.h"
#include "game_image.h"
#include "gx_front.h"
#include <atomic>
#include <deque>
#include <ppu-lv2.h>

void runtime_status(); void runtime_stack(uint32_t sp, uint32_t lr);
namespace {
constexpr uint32_t CURRENT_CONTEXT = 0x800000D4u, CURRENT_THREAD = 0x800000E4u, THREADS = 0x800000DCu;
constexpr uint32_t RUN_QUEUE = game::SDA - 3120u;                         // which priorities have a thread that is ready
constexpr uint32_t DISPATCH = 0x805B9EA0u, DECREMENTER = 0x805B4670u;    // the game's handlers: (exception, context)
constexpr uint32_t KEPT = 0x46507273u;                                    // in the context: its floats are there
uint32_t s_id; alignas(16) std::atomic<uint32_t> s_waiting{0};  // the sound's SPU reads it too
uint64_t s_alarm; bool s_alarmSet;  // the decrementer
uint64_t s_idle, s_taken[2], s_switches;
// Functions of the game's that ours want called, as an interrupt would
struct Call { uint32_t function, first, second; }; std::deque<Call> s_calls; bool s_last;
constexpr uint32_t RESCHEDULE = 0x805BCD90u;  // another thread may have become ready

// OSContext: r0-r31, cr, lr, ctr, xer, f0-f31 (0x90), fpscr, srr0 (0x198), srr1, mode, state (0x1A2), gqr (0x1A4), second halves (0x1C8)
void keep(uint32_t to, const CpuContext& c, bool all, uint32_t pc) {
    for (int i = all ? 0 : 13; i < 32; i++) at(to + 4 * i) = c.gpr[i];
    at(to + 4) = c.gpr[1]; if (!all) at(to + 12) = 1;
    at(to + 0x80) = c.cr; at(to + 0x84) = c.lr; at(to + 0x88) = c.ctr; at(to + 0x8C) = c.xer;
    std::memcpy(ram(to + 0x90), c.fpr, 256); std::memcpy(ram(to + 0x1C8), ram(PS1), 256);
    at(to + 0x198) = pc; at(to + 0x19C) = at(MSR);
    at(to + 0x1A4) = KEPT;
    if (all) at<uint16_t>(to + 0x1A2) |= 2;
}
}
uint32_t runtime_gqr(unsigned g); void runtime_set_gqr(unsigned g, uint32_t v);
static void keepForms(uint32_t to) { for (int g = 1; g < 8; g++) at(to + 0x1A4 + 4 * g) = runtime_gqr(g); }

void kernel_ring() {
    at(PEND) = 1; std::atomic_thread_fence(std::memory_order_seq_cst);
    if (s_waiting.load(std::memory_order_relaxed)) { lv2syscall2(94, s_id, 1); }
}
uint32_t* kernel_asleep() { return reinterpret_cast<uint32_t*>(&s_waiting); }
static void wait(uint64_t us) {
    s_waiting.store(1); std::atomic_thread_fence(std::memory_order_seq_cst);
    if (!at(PEND)) { lv2syscall2(92, s_id, us); }
    s_waiting.store(0);
}
void kernel_start() {
    struct { uint32_t protocol, shared; uint64_t key; int32_t flags; uint32_t pad; char name[8]; } a = {2, 0x200, 0, 0, 0, "kernel"};
    lv2syscall4(90, uint64_t(uintptr_t(&s_id)), uint64_t(uintptr_t(&a)), 0, 1);
    if (int32_t(p1)) ps3_fatal("no semaphore: %x", unsigned(p1));
}
// In the units of the clock, which the game was told runs at the PS3's rate (ps3_main.cpp)
void clock_alarm(uint64_t when);  // hw.cpp: rings then
void kernel_decrement(uint32_t v) { s_alarm = int32_t(v) < 0 ? 0 : ticks() + v; s_alarmSet = true; clock_alarm(s_alarm); if (!s_alarm) at(PEND) = 1; }

void kernel_call(uint32_t function, uint32_t first, uint32_t second) {
    if (!inRam(function, 4)) { ps3_log("[os] not a function to call: %08x\n", unsigned(function)); return; }
    if (s_calls.size() < 64) s_calls.push_back({function, first, second});
    at(PEND) = 1;
}
extern "C" void ps3_returned();
static void enter(CpuContext& c, const Call& call) {
    void (*back)() = ps3_returned;  // glue.S: goes on in kernel_returned
    c.pc = call.function; c.gpr[3] = call.first; c.gpr[4] = call.second; c.lr = uint32_t(**reinterpret_cast<uint64_t**>(&back));
}

// An interrupt that can be taken now: the game's handler is entered with the context it is to go back to.
static bool take(CpuContext& c, uint32_t back) {
    if (!(at(MSR) & 0x8000u)) return false;
    const uint32_t context = at(CURRENT_CONTEXT); uint32_t handler = 0, kind = 0;
    if (hw_causes()) handler = DISPATCH, kind = 4;
    else if (s_alarmSet && ticks() >= s_alarm) { handler = DECREMENTER; kind = 8; s_alarmSet = false; }
    const bool own = !handler && !s_calls.empty();
    if ((!handler && !own) || !context) return false;
    s_taken[kind == 8]++;
    keep(context, c, true, back); keepForms(context);
    at(MSR) &= ~0x8000u;
    c.gpr[1] -= 16; at(c.gpr[1]) = c.gpr[1] + 16;
    if (own) { const Call call = s_calls.front(); s_calls.pop_front(); s_last = false; enter(c, call); return true; }
    c.gpr[3] = kind; c.gpr[4] = context; c.pc = handler; c.lr = back;
    return true;
}
// What is left to look at after an answer of "nothing now"
static void settle() {
    at(PEND) = 0; std::atomic_thread_fence(std::memory_order_seq_cst);
    if (hw_causes() || !s_calls.empty() || (s_alarmSet && ticks() >= s_alarm)) at(PEND) = 1;
}
// These two run as the game's own unless something is waiting (tools/lift/lift.cpp: soft)
static bool allow(CpuContext& c, bool on) {
    const uint32_t was = at(MSR); at(MSR) = on ? was | 0x8000u : was & ~0x8000u;
    c.gpr[3] = was >> 15 & 1;
    if (on) { if (take(c, c.lr)) return true; settle(); }
    return false;
}
GAME_FUNCTION(0x805B99F0, OSEnableInterrupts) { return allow(c, true); }
GAME_FUNCTION(0x805B9A10, OSRestoreInterrupts) { return allow(c, c.gpr[3] != 0); }

GAME_FUNCTION(0x805B5AF0, OSSaveContext) { keep(c.gpr[3], c, false, c.lr); keepForms(c.gpr[3]); c.gpr[3] = 0; return false; }
static bool load(CpuContext& c, uint32_t from) {
    s_switches++;
    for (int i = 0; i < 32; i++) c.gpr[i] = at(from + 4 * i);
    at<uint16_t>(from + 0x1A2) &= ~2;
    c.cr = at(from + 0x80); c.lr = at(from + 0x84); c.ctr = at(from + 0x88); c.xer = at(from + 0x8C); c.pc = at(from + 0x198);
    at(MSR) = at(from + 0x19C) | 0x2000u;
    if (at(from + 0x1A4) == KEPT) { std::memcpy(c.fpr, ram(from + 0x90), 256); std::memcpy(ram(PS1), ram(from + 0x1C8), 256); at(from + 0x1A4) = 0; }
    for (int g = 1; g < 8; g++) runtime_set_gqr(g, at(from + 0x1A4 + 4 * g));
    if (at(MSR) & 0x8000u) at(PEND) = 1;  // looked at the next time it allows interrupts
    return true;
}
GAME_FUNCTION(0x805B5B70, OSLoadContext) { return load(c, c.gpr[3]); }
bool kernel_returned(CpuContext& c) {
    if (!s_calls.empty()) { const Call call = s_calls.front(); s_calls.pop_front(); enter(c, call); return true; }
    if (!s_last) { s_last = true; enter(c, {RESCHEDULE, 0, 0}); return true; }
    return load(c, at(CURRENT_CONTEXT));
}
// No thread is ready: the loop in SelectThread that waits for one
GAME_FUNCTION(0x805BCCB0, Idle) {
    for (;;) {
        if (at(RUN_QUEUE)) { c.pc = 0x805BCCBCu; return true; }
        if (take(c, 0x805BCCB0u)) return true;
        settle();
        gx::flush();
        const uint64_t t = ticks();
        wait(20000);
        s_idle += ticks() - t;
    }
}
bool kernel_waiting(CpuContext& c) {
    c.pc = host_place(c.pc) + game::WAIT_SKIP;
    if (take(c, c.pc)) return true;
    settle(); gx::flush();
    const uint64_t t = ticks(); wait(500); s_idle += ticks() - t;
    take(c, c.pc);
    return true;
}
uint64_t kernel_idle() { return s_idle; }
void kernel_status() {
    ps3_log("[os] %s s: %llu interrupts, %llu alarms, %llu threads entered; interrupts %s, causes %08x\n", ps3_seconds(), (unsigned long long)s_taken[0], (unsigned long long)s_taken[1], (unsigned long long)s_switches, at(MSR) & 0x8000u ? "on" : "off", unsigned(hw_causes()));
    runtime_status();
    const uint32_t now = at(CURRENT_THREAD);
    for (uint32_t t = at(THREADS), n = 0; inRam(t, 0x318) && n < 40; t = at(t + 0x2FC), n++) {
        const unsigned state = at<uint16_t>(t + 0x2C8);
        ps3_log("[os]  thread %08x%s %s, priority %u, stack %08x\n", unsigned(t), t == now ? " (running)" : "", state == 1 ? "ready" : state == 2 ? "running" : state == 4 ? "waiting" : state == 8 ? "ended" : "?", unsigned(at(t + 0x2D0)), unsigned(at(t + 4)));
        if (state != 8) runtime_stack(t == now ? at(CTX + 0x154) : at(t + 4), t == now ? 0 : at(t + 0x198));  // of the running one: as our code last saw it
    }
}
