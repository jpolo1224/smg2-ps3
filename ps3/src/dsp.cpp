// The sound chip as the game's library sees it: mails to it and mails from it. A mail that tells the game at once does so
// when it is the only one waiting, or else when the one in front of it is read: the way the game's library expects them.
// The chip itself (dac_chip.h) runs on an SPU of its own, or right here when there is none (debug/nosoundspu.txt).
#include "ps3_runtime.h"
#include "dac_chip.h"
#include <cstdio>
#include <cstring>
#include <deque>
#include <unistd.h>
#include <pthread.h>
#include <sys/spu.h>
#include <sys/event_queue.h>
#include <sys/thread.h>

void kernel_ring(); uint32_t* kernel_asleep(); enum { DAC_LOG_KINDS = 4 };
namespace {
struct Mail { uint32_t mail; bool raise; };
std::deque<Mail> s_out; bool s_raise; uint64_t s_mails, s_ticks; Chip s_chip;
ChipLists s_lists __attribute__((aligned(128))); bool s_spu; uint32_t s_gen, s_woken; sys_spu_thread_t s_thread; sys_event_queue_t s_events;
inline volatile uint32_t& now(uint32_t& w) { return w; }

void* listen(void*) {  // the chip has said something while the game had nothing to do
    sys_ppu_thread_t self; sysThreadGetId(&self); sysThreadSetPriority(self, 101);
    for (sys_event_t e;;) { if (sysEventQueueReceive(s_events, &e, 0)) return nullptr; kernel_ring(); }
}
bool begin() {
    if (FILE* f = std::fopen(PS3_USRDIR "/debug/nosoundspu.txt", "r")) { std::fclose(f); return false; }
    static uint8_t elf[96 * 1024] __attribute__((aligned(128))); static sysSpuSegment segments[16]; static sysSpuImage image; static u32 group;
    FILE* f = std::fopen(PS3_USRDIR "/sound_spu.elf", "rb"); if (!f) { ps3_log("[sound] no program for an SPU\n"); return false; }
    const size_t n = std::fread(elf, 1, sizeof elf, f); std::fclose(f);
    u32 entry = 0, count = 0; int step = 0, r = 0;
    sysSpuInitialize(6, 0);  // the graphics do the same: whoever comes second is told so
    if (n < 512 || sysSpuElfGetInformation(elf, &entry, &count) || !count || count > 16 || sysSpuElfGetSegments(elf, segments, count)) { ps3_log("[sound] the SPU's program cannot be read\n"); return false; }
    image.type = SPU_IMAGE_TYPE_USER; image.entryPoint = entry; image.segments = u32(uintptr_t(segments)); image.segmentCount = count;
    std::memset(&s_lists, 0, sizeof s_lists); s_lists.pend = PEND; s_lists.asleep = uint32_t(uintptr_t(kernel_asleep())); __asm__ volatile("sync" ::: "memory");
    sysSpuThreadGroupAttribute g; std::memset(&g, 0, sizeof g); static const char name[] = "sound"; g.nsize = sizeof name; g.name = name;
    sysSpuThreadAttribute a; std::memset(&a, 0, sizeof a); a.nsize = sizeof name; a.name = name; a.option = SPU_THREAD_ATTR_NONE;
    sysSpuThreadArgument arg; std::memset(&arg, 0, sizeof arg); arg.arg0 = uint64_t(uintptr_t(&s_lists));
    sys_event_queue_attr_t q; std::memset(&q, 0, sizeof q); q.attr_protocol = SYS_EVENT_QUEUE_PRIO; q.type = SYS_EVENT_QUEUE_PPU; std::memcpy(q.name, "sound", 6);
    r = sysEventQueueCreate(&s_events, &q, SYS_EVENT_QUEUE_KEY_LOCAL, 64);
    if (!r) { step++; r = sysSpuThreadGroupCreate(&group, 1, 99, &g); }
    if (!r) { step++; r = sysSpuThreadInitialize(&s_thread, group, 0, &image, &a, &arg); }
    if (!r) { step++; r = sysSpuThreadConnectEvent(s_thread, s_events, SPU_THREAD_EVENT_USER, 0); }
    if (!r) { step++; r = sysSpuThreadGroupStart(group); }
    pthread_t t; if (!r) { step++; r = pthread_create(&t, nullptr, listen, nullptr); }
    if (r) { ps3_log("[sound] no SPU for it: step %d gave %x\n", step, r); return false; }
    pthread_detach(t);
    for (const uint64_t from = ticks(); now(s_lists.ready) != CHIP_READY; usleep(500)) if (ticks() - from > 79800000ull * 20) { ps3_log("[sound] its SPU does not answer\n"); return false; }
    ps3_log("[sound] mixed on an SPU\n"); return true;
}
// What the chip has said since the last time. Only the game's own thread comes here
void hear() {
    if (!s_spu) return;
    const uint32_t head = now(s_lists.out_head); uint32_t at_ = s_lists.out_done; if (head == at_) return;
    __asm__ volatile("lwsync" ::: "memory");
    for (; at_ != head; at_++) {
        const ChipWord w = s_lists.out[at_ % CHIP_ROOM]; if (w.what >> 8 != s_gen) continue;  // from before the game started the chip again
        switch (w.what & 15) {
            case OUT_SAY: dac_say(w.value, false); break; case OUT_RAISE: dac_say(w.value, true); break; case OUT_CLEAR: chip_clear(); break;
            case OUT_LOG: ps3_log("[sound] the chip's program does not know (%u): %x\n", unsigned(w.what >> 4 & 15), unsigned(w.value)); break;
        }
    }
    __asm__ volatile("lwsync" ::: "memory"); now(s_lists.out_done) = at_;
}
void send(uint32_t what, uint32_t value) {
    for (uint64_t from = 0; s_lists.in_head - now(s_lists.in_done) >= CHIP_ROOM; sysThreadYield()) { hear(); if (!from) from = ticks(); else if (ticks() - from > 79800000ull * 10) ps3_fatal("the sound's SPU does not go on"); }
    s_lists.in[s_lists.in_head % CHIP_ROOM] = {what, value}; __asm__ volatile("lwsync" ::: "memory"); now(s_lists.in_head) = s_lists.in_head + 1; __asm__ volatile("sync" ::: "memory");
    const uint32_t sleeps = now(s_lists.sleeps); if (sleeps != s_woken) { s_woken = sleeps; sysSpuThreadWriteSignal(s_thread, 0, 1); }
}
}
void dac_say(uint32_t m, bool raise) {
    if (raise) { if (s_out.empty()) { s_raise = true; at(PEND) = 1; } else s_out.front().raise = true; }
    s_out.push_back({m, false});
}
void chip_clear() { s_out.clear(); s_raise = false; }
void dsp_reset() {
    static bool begun; if (!begun) { begun = true; s_spu = begin(); }
    chip_clear(); if (s_spu) { s_gen = (s_gen + 1) & 0xFFFFFF; send(IN_RESET, s_gen); } else s_chip.reset();
    dac_say(CHIP_ROM, false);
}
bool dsp_answer(uint32_t* mail, bool take) {
    hear(); if (s_out.empty()) return false;
    *mail = s_out.front().mail;
    if (take) { if (s_out.front().raise) { s_raise = true; at(PEND) = 1; } s_out.pop_front(); }
    return true;
}
bool dsp_frame() { hear(); const bool r = s_raise; s_raise = false; return r; }
uint64_t dsp_frames() { return s_mails; }
uint64_t dsp_ticks() { return s_ticks; }
void dsp_mail(uint32_t m) { s_mails++; const uint64_t t = ticks(); if (s_spu) send(IN_MAIL, m); else s_chip.mail(m); s_ticks += ticks() - t; }
