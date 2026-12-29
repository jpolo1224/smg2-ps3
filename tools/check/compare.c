/* A stage that compares by red: which part of its operands the program takes (tev_program.c: emit_compare). */
#include "gx_state.h"
#include "fp_emitter.h"
#include "tev_program.h"
#include <stdio.h>
#include <string.h>
unsigned g_gx_state_mask = ~0u;
static GXState g;
static int compared(u32 color_env, unsigned want_a, unsigned want_b, const char *name)
{
    static u32 code[4096]; FPEmitter e; TevProgramInfo info; u32 w; int ok = 0, seen = 0;
    static const u32 fence[][2] = {{0x00, 0x000412}, {0x28, 0x049040}, {0xC0, 0x2AF862}, {0xC1, 0x089FF0}, {0xC3, 0x00FFF0}, {0xF6, 0xE338C4}, {0xF7, 0xE338CE},
        {0xF8, 0xE338C4}, {0xF9, 0xE338CE}, {0xFA, 0xE338C4}, {0xFB, 0xE338CE}, {0xFC, 0xE338C4}, {0xFD, 0xE338CE}, {0xE4, 0x0700FF}, {0xE5, 0x0FF0FF}};
    unsigned i;
    gx_state_init(&g, NULL);
    for (i = 0; i < sizeof fence / sizeof *fence; i++) gx_state_load_bp(&g, fence[i][0], fence[i][1]);
    gx_state_load_bp(&g, 0xC2, color_env);
    fp_init(&e, code, 4096); tev_generate(&g.bp, &e, &info);
    for (w = 0; w + 3 < e.used; w += 4) {
        u32 v[4]; unsigned k; for (k = 0; k < 4; k++) v[k] = code[w + k] << 16 | code[w + k] >> 16;
        if ((v[0] >> FP_OPCODE_SHIFT & 0x3Fu) == FP_OP_SGT) { seen++; ok = (v[1] >> FP_REG_SWZ_X_SHIFT & 0xFFu) == want_a * 0x55u && (v[2] >> FP_REG_SWZ_X_SHIFT & 0xFFu) == want_b * 0x55u;
            printf("%s: takes %c and %c%s\n", name, "rgba"[v[1] >> FP_REG_SWZ_X_SHIFT & 3], "rgba"[v[2] >> FP_REG_SWZ_X_SHIFT & 3], ok ? "" : ", WRONG"); }
        for (k = 1; k < 4; k++) if ((v[k] & 3u) == FP_REG_TYPE_CONST) { w += 4; break; }
    }
    return !(seen == 1 && ok);
}
int main(void)
{
    int bad = compared(0x03580F, 3, 0, "alpha of c1 with a texture (electric fences)");
    bad += compared(0x030380, 0, 3, "colour before with alpha of c0 (glider planets)");
    bad += compared(0x03480F, 0, 0, "colour of c1 with a texture");
    return bad != 0;
}
