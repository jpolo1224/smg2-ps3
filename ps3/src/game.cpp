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
