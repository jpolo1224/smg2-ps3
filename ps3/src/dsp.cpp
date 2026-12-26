// The sound chip as the game's library sees it: a program is loaded into it by mail, says that it is ready, and mixes the
// sound (dac.cpp). A mail that tells the game at once does so when it is the only one waiting, or else when the one in
// front of it is read: the way the game's library expects them.
#include "ps3_runtime.h"
#include "dac.h"
#include <deque>

namespace {
constexpr uint32_t ROM = 0x8071FEEDu;
struct Mail { uint32_t mail; bool raise; };
std::deque<Mail> s_out; bool s_loading = true, s_raise; uint32_t s_expect; uint64_t s_mails, s_ticks;
}
void dac_say(uint32_t m, bool raise) {
    if (raise) { if (s_out.empty()) { s_raise = true; at(PEND) = 1; } else s_out.front().raise = true; }
    s_out.push_back({m, false});
}
void dsp_reset() { s_out.clear(); s_loading = true; s_expect = 0; s_raise = false; dac_say(ROM, false); }
bool dsp_answer(uint32_t* mail, bool take) {
    if (s_out.empty()) return false;
    *mail = s_out.front().mail;
    if (take) { if (s_out.front().raise) { s_raise = true; at(PEND) = 1; } s_out.pop_front(); }
    return true;
}
bool dsp_frame() { const bool r = s_raise; s_raise = false; return r; }
uint64_t dsp_frames() { return s_mails; }
uint64_t dsp_ticks() { return s_ticks; }
static void begins() { s_loading = false; s_out.clear(); s_raise = false; ps3_log("[sound] the chip's program starts\n"); dac_start(); }
void dsp_mail(uint32_t m) {
    s_mails++;
    if (s_loading) {  // pairs: what, then the value
        if (!s_expect) { s_expect = m; return; }
        const uint32_t what = s_expect; s_expect = 0; if (what == 0x80F3D001u) begins();
        return;
    }
    const uint64_t t = ticks(); const int did = dac_mail(m); s_ticks += ticks() - t;
    switch (did) { case DAC_RESETS: dsp_reset(); break; case DAC_OTHER: begins(); break; }
}
