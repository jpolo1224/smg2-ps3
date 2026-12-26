// The sound chip as a whole: a program is loaded into it by mail, says that it is ready, and mixes (dac.cpp). It runs on an SPU
// of its own (ps3/spu/sound.cpp), as it did beside the game on a Wii, or on the main processor when there is none.
// And the two lists the game's side and the SPU write to each other.
#pragma once
#include "dac.h"
#include <stdint.h>
constexpr uint32_t CHIP_ROM = 0x8071FEEDu;
void chip_clear();                              // what was said before does not count any more

struct Chip {
    bool loading = true; uint32_t expect = 0;
    void reset() { loading = true; expect = 0; }
    void begins() { loading = false; chip_clear(); dac_start(); }
    void mail(uint32_t m) {
        if (loading) {                          // pairs: what, then the value
            if (!expect) { expect = m; return; }
            const uint32_t what = expect; expect = 0; if (what == 0x80F3D001u) begins();
            return;
        }
        switch (dac_mail(m)) { case DAC_RESETS: reset(); chip_clear(); dac_say(CHIP_ROM, false); break; case DAC_OTHER: begins(); break; }
    }
};

enum { IN_MAIL, IN_RESET, OUT_SAY = 0, OUT_RAISE, OUT_CLEAR, OUT_LOG, CHIP_ROOM = 128, CHIP_READY = 0x50554421 };
struct ChipWord { uint32_t what, value; };      // to the game: the kind, what a report is about << 4, and which start of the chip it belongs to << 8
struct ChipLists {
    // the game's side writes these
    uint32_t in_head, out_done, pend, asleep;   // pend, asleep: where the game keeps "something waits" and "nothing to do"
    uint32_t pad0[28];
    // the SPU these
    uint32_t out_head, in_done, sleeps, ready, pad1[28];
    ChipWord in[CHIP_ROOM], out[CHIP_ROOM];
} __attribute__((aligned(128)));
