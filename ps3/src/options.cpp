// What the renderer asks about the picture
#include "ps3_runtime.h"
extern "C" int ps3_picture_height(void) { return 720; }
extern "C" int ps3_four_three(void) { return 0; }
extern "C" int ps3_soft_picture(void) { return 0; }
// Texture packs: none here
#include "hd_textures.h"
extern "C" {
int hd_find(const void*, uint32_t, uint32_t, uint32_t, uint32_t, int, const void*, uint32_t) { return -1; }
int hd_view(int, uint32_t, uint32_t, HdView*) { return 0; }
int hd_tick(uint32_t) { return 0; }
int hd_drop(void) { return 0; }
}
