// The Wii's hardware as its registers show it: the screen's timing, the sound chip, the clock chip and what asks for
// attention. The graphics chip's registers are in gx_front.cpp, the other processor is in ios.cpp.
#include "ps3_runtime.h"
#include "gx_front.h"
#include <atomic>
#include <ctime>
#include <ppu-lv2.h>
#include <pthread.h>
#include <sys/thread.h>
#include <unistd.h>

void dsp_mail(uint32_t mail); bool dsp_answer(uint32_t* mail, bool take); void dsp_reset(); bool dsp_frame();  // dsp.cpp
namespace {
// ---- the clock: what happens at a time of its own rings the kernel
constexpr uint64_t FIELD = TICKS * 1001 / 60000;  // a refresh
uint32_t s_wake; std::atomic<uint64_t> s_alarm{~0ull}, s_sound{~0ull}, s_field{0}; std::atomic<uint32_t> s_fields{0}, s_blocks{0};
uint64_t s_blockTicks = TICKS * 3 / 1000;
void* clock(void*) {
    sys_ppu_thread_t self; sysThreadGetId(&self); sysThreadSetPriority(self, 100);  // before everything else of ours; it does next to nothing
    for (;;) {
        uint64_t t = ticks(), next = s_field.load(); bool ring = false;
        if (t >= next) { if (t - next > TICKS) next = t; next += FIELD; s_field = next; s_fields++; ring = true; }
        const uint64_t a = s_alarm.load(); if (t >= a) { ring = true; uint64_t was = a; s_alarm.compare_exchange_strong(was, ~0ull); } else if (a < next) next = a;
        uint64_t b = s_sound.load(); if (b != ~0ull) { if (t >= b) { if (t - b > TICKS / 5) b = t; uint64_t was = s_sound.load(); s_blocks++; ring = true; b += s_blockTicks; s_sound.compare_exchange_strong(was, b); } if (b < next) next = b; }
        if (ring) kernel_ring();
        t = ticks(); if (next > t) { const uint64_t us = (next - t) * 10 / 798; { lv2syscall2(92, s_wake, us ? us : 1); } }
    }
}
// ---- registers without a meaning here keep what was written
uint16_t s_vi[0x40], s_dsp[0x20]; uint32_t s_ai[8], s_exi[15], s_si[0x40], s_pi[0x10], s_misc[0x100];
uint32_t s_fieldSeen, s_blockSeen; bool s_odd;

// ---- the screen: four alarms at lines of the picture. The game's library sets the first to the end of the picture
void fields() {
    const uint32_t n = s_fields.load();
    if (n == s_fieldSeen) return;
    s_fieldSeen = n; s_odd = !s_odd; input_field();
    for (int i = 0; i < 4; i++) if (s_vi[0x18 + 2 * i] & 0x1000) s_vi[0x18 + 2 * i] |= 0x8000;
}
unsigned line() {  // of 525
    const uint64_t left = s_field.load(), t = ticks(); uint64_t into = left > t ? FIELD - (left - t) % FIELD : 0;
    return 1 + unsigned(into * 524 / FIELD);
}
// ---- the sound output: a block played, the next one wanted
bool s_playing; uint32_t s_from, s_bytes;
constexpr uint32_t MOST_LATE = 60; uint32_t s_lost;
void blocks() {
    const uint32_t n = s_blocks.load();
    if (n == s_blockSeen) return;
    if (!s_playing) { s_blockSeen = n; return; }
    // While the game's movie player works out a picture it takes no interrupt for tens of milliseconds. The blocks that came
    // due in that time follow one by one, each when the game is through with the one before: the ring in sound.cpp has some
    // in hand, and a movie goes by how much of its sound was played.
    if ((s_dsp[5] & 0x18) == 0x18 || (s_dsp[5] & 0x180) == 0x180) return;
    if (n - s_blockSeen > MOST_LATE) { s_lost += n - s_blockSeen - MOST_LATE; s_blockSeen = n - MOST_LATE; }
    s_blockSeen++;
    if (s_bytes && inRam(s_from, s_bytes)) sound_push(ram(s_from), s_bytes);
    s_from = cached(uint32_t(s_dsp[0x18]) << 16 | s_dsp[0x19]); s_bytes = (s_dsp[0x1B] & 0x7FFFu) * 32;
    s_dsp[5] |= 8;
}
void soundControl(uint16_t v) {
    const bool on = v & 0x8000; s_dsp[0x1B] = v;
    if (on && !s_playing) {
        s_from = cached(uint32_t(s_dsp[0x18]) << 16 | s_dsp[0x19]); s_bytes = (v & 0x7FFFu) * 32; s_playing = true;
        const uint32_t rate = s_ai[0] & 0x40 ? 32000 : 48000; sound_start(rate);
        s_blockTicks = s_bytes ? TICKS * (s_bytes / 4) / rate : TICKS / 100;
        ps3_log("[sound] blocks of %u bytes, %u a second\n", unsigned(s_bytes), unsigned(rate));
        s_blockSeen = s_blocks.load(); s_sound = ticks() + s_blockTicks; s_dsp[5] |= 8; { lv2syscall2(94, s_wake, 1); }
    } else if (!on) { s_playing = false; s_sound = ~0ull; }
}
// ---- the clock chip, the saved settings and the fonts hang on a serial line. Only the clock has something to say
struct { uint32_t command; int at; uint8_t reply[4]; } s_line;
uint32_t exiByte(uint8_t in) {
    uint8_t out = 0;
    if (s_line.at < 4) { s_line.command = s_line.command << 8 | in; if (s_line.at == 3 && (s_line.command & 0xFFFFFF00u) == 0x20000000u) { const uint32_t t = uint32_t(time(nullptr) - 946684800); std::memcpy(s_line.reply, &t, 4); } }
    else if ((s_line.command & 0xFFFFFF00u) == 0x20000000u && s_line.at < 8) out = s_line.reply[s_line.at - 4];
    s_line.at++;
    return out;
}
void exiWrite(uint32_t o, uint32_t v) {
    const unsigned ch = o / 20, r = o % 20 / 4; if (ch > 2) return; uint32_t* e = s_exi + 5 * ch;
    if (r == 0) {
        const uint32_t was = e[0]; e[0] = (v & ~0x80Au & ~0x1000u) | (was & 0x80Au & ~(v & 0x80Au));  // three bits are cleared by writing them
        if (ch == 0 && ((v ^ was) & 0x380)) { s_line.command = 0; s_line.at = 0; }
        return;
    }
    e[r] = v;
    if (r != 3 || !(v & 1)) return;
    const bool ours = ch == 0 && (e[0] >> 7 & 7) == 2;
    if (v & 2) { const uint32_t to = cached(e[1]), n = e[2]; if (v >> 2 & 1) { for (uint32_t i = 0; ours && i < n && i < 256; i++) exiByte(at<uint8_t>(to + i)); } else if (inRam(to, n)) std::memset(ram(to), 0, n); }
    else { const unsigned n = (v >> 4 & 3) + 1; uint32_t got = 0; for (unsigned i = 0; i < n; i++) got |= (ours ? exiByte(uint8_t(e[4] >> (24 - 8 * i))) : 0) << (24 - 8 * i); if ((v >> 2 & 3) != 1) e[4] = got; }
    e[3] &= ~1u; e[0] |= 8;
}
bool once(uint32_t a) { static uint32_t seen[96]; static unsigned n; for (unsigned i = 0; i < n; i++) if (seen[i] == a) return false; if (n < 96) { seen[n++] = a; return true; } return false; }
}
void clock_alarm(uint64_t when) { s_alarm = when; if (when) { lv2syscall2(94, s_wake, 1); } }

void hw_start() {
    struct { uint32_t protocol, shared; uint64_t key; int32_t flags; uint32_t pad; char name[8]; } a = {2, 0x200, 0, 0, 0, "clock"};
    lv2syscall4(90, uint64_t(uintptr_t(&s_wake)), uint64_t(uintptr_t(&a)), 0, 1);
    s_field = ticks() + FIELD; s_vi[0x37] = 1;  // the lead that carries progressive pictures is plugged in
    pthread_t t; if (pthread_create(&t, nullptr, clock, nullptr)) ps3_fatal("cannot start the clock");
}
static uint32_t raised() {
    if (dsp_frame()) s_dsp[5] |= 0x80;  // before the next block: the game's library starts on a list only when the last is done
    fields(); blocks(); uint32_t c = 0;
    for (int i = 0; i < 4; i++) if ((s_vi[0x18 + 2 * i] & 0x9000) == 0x9000) c |= 0x100;
    if ((s_dsp[5] & 0x18) == 0x18 || (s_dsp[5] & 0x60) == 0x60 || (s_dsp[5] & 0x180) == 0x180) c |= 0x40;
    for (int i = 0; i < 3; i++) if ((s_exi[5 * i] & 0xC) == 0xC) c |= 0x10;
    if (ipc_wants()) c |= 0x4000;
    return c | gx::causes();
}
uint32_t hw_blocks_lost() { return s_lost; }
uint32_t hw_causes() { return raised() & s_pi[1]; }
uint32_t hw_read(uint32_t a, unsigned n) {
    if (gx::owns(a)) return gx::read(a, n);
    const uint32_t o = a & 0x01FFFFFFu;
    if (o >= 0x2000 && o < 0x2080) {
        const unsigned r = o - 0x2000 >> 1;
        if (n == 4) return uint32_t(s_vi[r]) << 16 | s_vi[r + 1];
        if (r == 0x16) return line(); if (r == 0x17) return 1;
        return s_vi[r];
    }
    if (o >= 0x3000 && o < 0x3040) {
        switch (o) { case 0x3000: return raised() | 0x10000u; case 0x3024: return 0; case 0x302C: return 0x20000000u; }
        return s_pi[(o - 0x3000) / 4];
    }
    if (o >= 0x4000 && o < 0x4080) return 0;
    if (o >= 0x5000 && o < 0x5040) {
        const unsigned r = o - 0x5000 >> 1; uint32_t mail = 0;
        switch (r) {
            case 0: return 0;                                                       // our mail was read at once
            case 2: return dsp_answer(&mail, false) ? mail >> 16 | 0x8000 : 0;
            case 3: return dsp_answer(&mail, true) ? mail & 0xFFFF : 0;
            case 5: blocks(); return s_dsp[5];
            case 0x1D: return s_playing ? s_bytes / 32 : 0;
        }
        return n == 4 ? uint32_t(s_dsp[r]) << 16 | s_dsp[r + 1] : s_dsp[r];
    }
    if (o >= 0x1006000 && o < 0x1007000) {
        const uint32_t k = o & 0xFFF;
        if (k >= 0x400 && k < 0x500) { if (k == 0x434) return s_si[13] & ~1u; if (k == 0x438) return 0; return s_si[(k & 0xFF) / 4]; }
        if (k >= 0x800 && k < 0x83C) return s_exi[(k - 0x800) / 4];
        if (k >= 0xC00 && k < 0xC20) { if (k == 0xC08) return uint32_t(ticks() * 48000 / TICKS); return s_ai[(k - 0xC00) / 4]; }
    }
    if (o >= 0x1000000 && o < 0x1000040) return ipc_read((o & 0x3F) / 4);
    if (o >= 0x1800000 && o < 0x1800400) return s_misc[(o & 0x3FF) / 4];
    if (once(a)) ps3_log("[hardware] read %08x (%u bytes)\n", unsigned(a), n);
    return 0;
}
void hw_write(uint32_t a, uint32_t v, unsigned n) {
    if ((a & 0x01FFFF00u) == 0x8000) { v <<= 32 - 8 * n; gx::feed(reinterpret_cast<const uint8_t*>(&v), n); return; }
    if (gx::owns(a)) { gx::write(a, v, n); return; }
    const uint32_t o = a & 0x01FFFFFFu;
    if (o >= 0x2000 && o < 0x2080) {
        const unsigned r = o - 0x2000 >> 1;
        if (n == 4) { hw_write(a, v >> 16, 2); hw_write(a + 2, v & 0xFFFF, 2); return; }
        if (r >= 0x18 && r < 0x20 && !(r & 1)) s_vi[r] = uint16_t((v & 0x7FFF) | (s_vi[r] & v & 0x8000)); else if (r != 0x37) s_vi[r] = uint16_t(v);
        return;
    }
    if (o >= 0x3000 && o < 0x3040) { if (o == 0x3024 && !(v & 4)) ps3_log("[hardware] reset asked for: %x\n", unsigned(v)); s_pi[(o - 0x3000) / 4] = v; if (o == 0x3004) at(PEND) = 1; return; }
    if (o >= 0x4000 && o < 0x4080) return;
    if (o >= 0x5000 && o < 0x5040) {
        const unsigned r = o - 0x5000 >> 1;
        if (n == 4) { hw_write(a, v >> 16, 2); hw_write(a + 2, v & 0xFFFF, 2); return; }
        switch (r) {
            case 1: s_dsp[1] = uint16_t(v); dsp_mail(uint32_t(s_dsp[0]) << 16 | s_dsp[1]); return;
            case 5: { const uint16_t was = s_dsp[5]; s_dsp[5] = uint16_t((v & 0x0157 & ~0x801) | (was & 0xA8 & ~(v & 0xA8))); if (v & 1) dsp_reset(); at(PEND) = 1; return; }
            case 0x1B: soundControl(uint16_t(v)); return;
        }
        s_dsp[r] = uint16_t(v); if (r == 0x15) s_dsp[5] |= 0x20;  // a copy to the sound memory is done at once
        return;
    }
    if (o >= 0x1006000 && o < 0x1007000) {
        const uint32_t k = o & 0xFFF;
        if (k >= 0x400 && k < 0x500) { s_si[(k & 0xFF) / 4] = v; return; }
        if (k >= 0x800 && k < 0x83C) { exiWrite(k - 0x800, v); return; }
        if (k >= 0xC00 && k < 0xC20) { s_ai[(k - 0xC00) / 4] = v & ~0x28u; return; }
    }
    if (o >= 0x1000000 && o < 0x1000040) { ipc_write((o & 0x3F) / 4, v); return; }
    if (o >= 0x1800000 && o < 0x1800400) { s_misc[(o & 0x3FF) / 4] = v; return; }
    if (once(a | 1)) ps3_log("[hardware] write %08x = %x (%u bytes)\n", unsigned(a), unsigned(v), n);
}
// (x, y, where it goes): how far away the picture is there. The game asks it under each star pointer, for what the pointer may
// touch, and for the bubbles of those who talk. The picture lies in the graphics chip's memory, and reading it back would make the
// game wait (in ARMSX3 it is only there with Write Depth Buffer), so nothing is ever in front: a Star Bit is picked up behind a
// wall too. With 0, as before, all of them counted as hidden.
GAME_FUNCTION(0x805CC270, GXPeekZ) { at(c.gpr[5]) = 0x00FFFFFFu; return false; }
GAME_FUNCTION(0x805E3F60, IPCReadReg) { c.gpr[3] = ipc_read(c.gpr[3]); return false; }
GAME_FUNCTION(0x805E3F70, IPCWriteReg) { ipc_write(c.gpr[3], c.gpr[4]); return false; }
// These two load a program into the sound chip and measure it; ours needs neither (dsp.cpp)
GAME_FUNCTION(0x805B5150, OSInitAudioSystem) { (void)c; dsp_reset(); return false; }
GAME_FUNCTION(0x805B5320, OSStopAudioSystem) { (void)c; return false; }
