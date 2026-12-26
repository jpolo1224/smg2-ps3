// Parts of the game that only make sense on a Wii: the warning about the wrist strap, and the HOME menu, whose program is
// a file of its own on the disc. The places are Faceship's (game/app/src/removed.rs, GPL-3.0).
#include "ps3_runtime.h"
// The first scene goes straight to the state in which it waits for the system
GAME_FUNCTION(0x80453A00, StrapScreen) { c.gpr[4] = 0x807D5350u; c.pc = 0x804C4CC0u; return true; }
#define NOT_HERE(address, name) GAME_FUNCTION(address, name) { c.gpr[3] = 0; return false; }
NOT_HERE(0x80025970, HomeMenuFile)      // the six files read this way are all the menu's
NOT_HERE(0x80474C90, HomeMenuData)
NOT_HERE(0x804BD040, HomeMenuLoad)
NOT_HERE(0x804BD160, HBMCreate)
NOT_HERE(0x804BD170, HBMInit)
NOT_HERE(0x804BD180, HBMCalc)
NOT_HERE(0x804BD190, HBMDraw)
NOT_HERE(0x804BD1A0, HBMGetSelectBtnNum)  // 0: closed, back to the game
NOT_HERE(0x804BD1B0, HBMSetAdjustFlag)
NOT_HERE(0x804BD1C0, HBMStartBlackOut)

// debug/level.txt, "<stage> <star>": a new game begins there and not in the castle's gardens, to try out and measure levels
#include <cstdio>
constexpr uint32_t LEVEL_NAME = 0x80002800u;  // between what the system leaves behind and the program: nobody's
static unsigned s_level;
static bool goOn(CpuContext& c) { c.pc = host_place(c.pc) + 16; return true; }  // the game's own function after all (game_image.h: WAIT_SKIP)
GAME_FUNCTION(0x804D62C0, AfterFileSelect) {
    s_level = 0;
    if (FILE* f = std::fopen(PS3_USRDIR "/debug/level.txt", "r")) {
        char name[64]; unsigned star = 1;
        if (std::fscanf(f, "%63s %u", name, &star) >= 1) { std::memcpy(ram(LEVEL_NAME), name, sizeof name); s_level = star ? star : 1; ps3_log("[ps3] the game begins in %s, star %u, as asked\n", name, s_level); }
        std::fclose(f);
    }
    return goOn(c);
}
GAME_FUNCTION(0x804D8410, ChangeStage) { if (s_level) { c.gpr[3] = LEVEL_NAME; c.gpr[4] = s_level; } return goOn(c); }
GAME_FUNCTION(0x804B3ED0, SetOpening) { if (!s_level) return goOn(c); s_level = 0; c.gpr[4] = LEVEL_NAME; c.pc = 0x804B3F00u; return true; }
