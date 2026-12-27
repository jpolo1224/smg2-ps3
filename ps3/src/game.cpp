// Parts of the game that only make sense on a Wii: the warning about the wrist strap, and the HOME menu, whose program is
// a file of its own on the disc. The places are Faceship's (game/app/src/removed.rs, GPL-3.0).
#include "ps3_runtime.h"
#include <initializer_list>
#include <cstring>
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

// "Shake (a picture of the remote)" is a button here. The game's picture of the 1 button, which none of its texts use, is
// drawn as the button that shakes (menu.cpp), and those texts are given it. Where the remote is tilted or pointed, its
// picture stays. A picture in a text is E, 3, which, 2, which once more, in 16-bit letters.
static bool shakes(const uint16_t* text, const uint16_t* at) {
    char said[33]; int n = 32; said[32] = 0;
    // the letters before it, from the back; what lies between E and the end of its data is no letter
    const uint16_t* from = at - text > 64 ? at - 64 : text; char all[65]; int k = 0;
    for (const uint16_t* p = from; p < at; p++) {
        if (*p == 0xE && p + 3 < at) { p += 3 + p[3] / 2; continue; }
        all[k++] = *p >= 'A' && *p <= 'z' ? char(*p | 32) : ' ';
    }
    while (n && k) said[--n] = all[--k];
    for (const char* verb : {"shak", "secou", "agit", "sacud"}) if (std::strstr(said + n, verb)) return true;
    return false;
}
GAME_FUNCTION(0x804DF7D0, OpenTexts) {
    uint8_t* const f = static_cast<uint8_t*>(ram(c.gpr[3])); const auto word = [&](uint32_t o) { uint32_t v; std::memcpy(&v, f + o, 4); return v; };
    if (!std::memcmp(f, "MsgStdBn", 8)) {
        const uint32_t size = word(18);
        for (uint32_t o = 32; o + 16 <= size && size < 4u << 20; o += 16 + ((word(o + 4) + 15) & ~15u)) {
            if (std::memcmp(f + o, "TXT2", 4)) continue;
            const uint32_t texts = o + 16, bytes = word(o + 4), count = word(texts);
            if (texts + bytes > size || count > bytes / 4) break;
            for (uint32_t i = 0; i < count; i++) {
                const uint32_t begin = word(texts + 4 + 4 * i), end = i + 1 < count ? word(texts + 8 + 4 * i) : bytes;
                if (begin > end || end > bytes || begin & 1) break;
                uint16_t* const text = reinterpret_cast<uint16_t*>(f + texts + begin); uint16_t* const stop = text + (end - begin) / 2;
                for (uint16_t* p = text; p + 4 < stop; p++) {
                    if (*p != 0xE) continue;
                    if (p[1] == 3 && p[2] == 3 && p[3] == 2 && p[4] == 3 && shakes(text, p)) p[2] = p[4] = 5;
                    p += 3 + p[3] / 2;
                }
            }
            break;
        }
    }
    return goOn(c);
}
