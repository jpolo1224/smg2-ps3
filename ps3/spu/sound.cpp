// The sound chip on an SPU of its own: takes the game's mails out of a list in main memory, runs the program (../src/dac.cpp)
// and puts what it says into another. The game's side: ../src/dsp.cpp.
#define DAC_SPU
#include "../src/dac.cpp"
#include "../src/dac_chip.h"

namespace {
uint32_t s_lists, s_done, s_gen, s_sleeps, s_said; bool s_told; Chip s_chip;
ChipWord s_in[CHIP_ROOM] __attribute__((aligned(128))), s_out[CHIP_ROOM] __attribute__((aligned(128)));
uint32_t s_theirs[32] __attribute__((aligned(128))), s_mine[32] __attribute__((aligned(128))), s_word[4] __attribute__((aligned(16)));
constexpr uint32_t MINE = 128, IN = 256, OUT = IN + sizeof(ChipWord) * CHIP_ROOM;
void look() { mfc_getb(s_theirs, s_lists, 128, TAG, 0, 0); arrived(); }
void tell() { arrived(); s_mine[0] = s_said; s_mine[1] = s_done; s_mine[2] = s_sleeps; s_mine[3] = CHIP_READY; mfc_putb(s_mine, s_lists + MINE, 128, TAG, 0, 0); arrived(); }
void out(uint32_t kind, uint32_t value) {
    while (s_said - s_theirs[1] >= CHIP_ROOM) { tell(); look(); }
    ChipWord* w = s_out + s_said % CHIP_ROOM; arrived(); w->what = kind | s_gen << 8; w->value = value;
    mfc_putb(w, s_lists + OUT + (s_said % CHIP_ROOM) * sizeof *w, sizeof *w, TAG, 0, 0); s_said++;
}
// Something for the game to look at: it looks at its next turn, and is woken when it has nothing to do
void raise() {
    s_told = false; const uint32_t pend = s_theirs[2], asleep = s_theirs[3];
    s_word[pend >> 2 & 3] = 1; mfc_putb(&s_word[pend >> 2 & 3], pend, 4, TAG, 0, 0); mfc_sync(TAG); mfc_getb(s_word, asleep & ~15u, 16, TAG, 0, 0); arrived();
    if (s_word[asleep >> 2 & 3]) { spu_writech(SPU_WrOutMbox, 0); spu_writech(SPU_WrOutIntrMbox, 64u << 24); }
}
}
void dac_say(uint32_t m, bool raised) { out(raised ? OUT_RAISE : OUT_SAY, m); s_told |= raised; }
void dac_log(uint32_t what, uint32_t which) { out(OUT_LOG | what << 4, which); }
void chip_clear() { out(OUT_CLEAR, 0); }

int main(uint64_t lists, uint64_t, uint64_t, uint64_t) {
    s_lists = uint32_t(lists); spu_write_decrementer(~0u); look(); tell();
    for (uint32_t idle = spu_read_decrementer();;) {
        look();
        if (s_theirs[0] == s_done) {
            if (idle - spu_read_decrementer() < 1600) continue;  // 20 us
            // The game's side stores a mail, then reads the number of our sleep: one of the two always sees the other.
            s_sleeps++; tell(); mfc_sync(TAG); arrived(); look();
            if (s_theirs[0] == s_done) (void)spu_read_signal1();
            idle = spu_read_decrementer(); continue;
        }
        mfc_getb(s_in, s_lists + IN, sizeof s_in, TAG, 0, 0); arrived();
        for (const uint32_t head = s_theirs[0]; s_done != head;) {
            const ChipWord w = s_in[s_done % CHIP_ROOM]; const uint32_t before = s_said; s_done++;
            if (w.what == IN_RESET) { s_gen = w.value & 0xFFFFFFu; s_chip.reset(); } else s_chip.mail(w.value);
            if (s_said != before) tell();
            if (s_told) raise();
        }
        tell(); idle = spu_read_decrementer();
    }
}
