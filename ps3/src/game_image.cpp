#include "game_image.h"
#include <cstring>

namespace game {
static bool inside(uint32_t a, uint32_t n) { return a >= MEM1 && a <= IMAGE_END && n <= IMAGE_END - a; }

bool load_dol(Image& im, const uint8_t* d, size_t n) {
    if (n < 0x100) { im.error = "main.dol is too short"; return false; }
    uint32_t bss = be32(d + 0xD8), len = be32(d + 0xDC);
    if (!inside(bss, len)) { im.error = "main.dol: bad bss"; return false; }
    memset(im.mem + (bss - MEM1), 0, len); im.bss[im.bsses++] = {bss, bss + len};
    for (int i = 0; i < 18; i++) {
        uint32_t o = be32(d + 4 * i), a = be32(d + 0x48 + 4 * i), s = be32(d + 0x90 + 4 * i);
        if (!s) continue;
        if (o > n || s > n - o || !inside(a, s)) { im.error = "main.dol: bad section"; return false; }
        memcpy(im.mem + (a - MEM1), d + o, s);
        if (i < 7) im.code[im.codes++] = {a, a + s};
    }
    return true;
}

}
