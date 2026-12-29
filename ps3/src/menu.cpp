// The port's own settings and their menu, after the one of the author's 3D Land port. It lies over the finished picture and is
// drawn with the commands the game itself uses (as in nsmbw-ps3's overlay.cpp): the game's state is put back afterwards.
#include "menu.h"
#include "ps3_runtime.h"
#include "font.h"
#include "hd_textures.h"
#include "../gx/src/video/rsx/pad_pictures.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <initializer_list>
#include <vector>
#include <sysutil/sysutil.h>

struct GxSink {  // ps3/gx/src/platform/ps3/renderer_glue.c
    void* ctx;
    void (*load_cp)(void*, uint8_t, uint32_t);
    void (*load_xf)(void*, uint16_t, const uint32_t*, unsigned);
    void (*load_bp)(void*, uint32_t);
    void (*load_index)(void*, uint8_t, uint16_t, uint16_t, uint8_t);
    void (*draw)(void*, uint8_t, unsigned, uint16_t, const uint8_t*, uint32_t);
};
extern "C" const GxSink* mkw_renderer_sink();
extern "C" void gx_overlay_begin(uint32_t* copyFrom, uint32_t* copySize);
extern "C" void gx_overlay_end(void);

// ---- the settings
#define FILE_AT PS3_USRDIR "/settings.txt"
namespace {
const char *const OFF_ON[] = {"Off", "On"}, *const MOVES[] = {"Left stick", "D-pad", "D-pad, swapped"}, *const LANGUAGES[] = {"The console's", "English", "French", "Spanish"},
    *const ACTS[] = {"Nothing", "A (jump, OK)", "B (Star Bits, back)", "Z (crouch)", "C (camera)", "Shake (spin)"};
struct Setting { const char *key, *name; int low, high, step, standard; const char* const* names; };
const Setting SETTINGS[S_COUNT] = {
    {"language", "Language", 0, 3, 1, 0, LANGUAGES}, {"volume", "Volume", 0, 100, 5, 100, nullptr},
    {"cross", "Cross", 0, 5, 1, ACT_A, ACTS}, {"circle", "Circle", 0, 5, 1, ACT_B, ACTS}, {"square", "Square", 0, 5, 1, ACT_SHAKE, ACTS}, {"triangle", "Triangle", 0, 5, 1, ACT_C, ACTS},
    {"l1", "L1", 0, 5, 1, ACT_Z, ACTS}, {"r1", "R1", 0, 5, 1, ACT_B, ACTS}, {"l2", "L2", 0, 5, 1, ACT_Z, ACTS}, {"r2", "R2", 0, 5, 1, ACT_B, ACTS},
    {"pointer_speed", "Pointer speed", 40, 200, 10, 100, nullptr}, {"pointer_turned", "Pointer up and down swapped", 0, 1, 1, 0, OFF_ON}, {"dead_zone", "Stick dead zone", 5, 50, 1, 18, nullptr},
    {"vibration", "Vibration", 0, 1, 1, 1, OFF_ON}, {"vibration_strength", "Vibration strength", 10, 100, 10, 100, nullptr},
    {"hd_textures", "HD textures", 0, 1, 1, 1, OFF_ON}, {"move_with", "Move with", 0, 2, 1, 0, MOVES}};
// Without A nobody gets past the title: what the game cannot be played without always stays on a button
const int NEEDED[] = {ACT_A, ACT_B, ACT_Z, ACT_SHAKE};
int holders(int act) { int n = 0; for (int i = S_CROSS; i <= S_R2; i++) n += set[i] == act; return n; }
bool needed(int act) { for (int a : NEEDED) if (a == act) return true; return false; }
void giveOn(int id, int act) {  // button id lost act: if no other has it, the one with id's new action takes it, or one that can be spared
    if (!needed(act) || holders(act)) return;
    for (int i = S_CROSS; i <= S_R2; i++) if (i != id && set[i] == set[id]) { set[i] = act; return; }
    for (int i = S_CROSS; i <= S_R2; i++) if (i != id && (!needed(set[i]) || holders(set[i]) > 1)) { set[i] = act; return; }
}
void standard(int i) { set[i] = SETTINGS[i].standard; }
// The game's pictures show the button that does it: the first one that has the action
int s_shown[WII_KINDS];
void showButtons() {
    static constexpr int act[WII_KINDS] = {ACT_A, ACT_B, ACT_C, ACT_Z, 0, 0, 0, 0, ACT_SHAKE}, pad[] = {PAD_CROSS, PAD_CIRCLE, PAD_SQUARE, PAD_TRIANGLE, PAD_L1, PAD_R1, PAD_L2, PAD_R2};
    int now[WII_KINDS] = {}; now[WII_PLUS] = PAD_START; now[WII_MINUS] = PAD_SELECT;
    for (int k = 0; k < WII_KINDS; k++) for (int i = S_CROSS; act[k] && !now[k] && i <= S_R2; i++) if (set[i] == act[k]) now[k] = pad[i - S_CROSS];
    if (memcmp(now, s_shown, sizeof now)) { memcpy(s_shown, now, sizeof now); g_pad_pictures_asked++; }
}
void apply() { showButtons(); const float v = set[S_VOLUME] / 100.0f; ps3_sound_volume(v * v); }
void save() {
    FILE* f = fopen(FILE_AT ".part", "wb"); if (!f) return;
    for (int i = 0; i < S_COUNT; i++) fprintf(f, "%s %d\n", SETTINGS[i].key, set[i]);
    if (!fclose(f)) { remove(FILE_AT); rename(FILE_AT ".part", FILE_AT); }
}
}
int set[S_COUNT];
extern "C" int pad_picture_for(int wii) { return wii >= 0 && wii < WII_KINDS ? s_shown[wii] : PAD_NONE; }
void settings_load() {
    for (int i = 0; i < S_COUNT; i++) standard(i);
    if (FILE* f = fopen(FILE_AT, "rb")) {
        char line[128], key[64]; int v;
        while (fgets(line, sizeof line, f)) if (sscanf(line, "%63s %d", key, &v) == 2) for (int i = 0; i < S_COUNT; i++) if (!strcmp(key, SETTINGS[i].key) && v >= SETTINGS[i].low && v <= SETTINGS[i].high) set[i] = v;
        fclose(f);
    }
    for (int a : NEEDED) if (!holders(a)) { ps3_log("[menu] action %d was on no button: the buttons are reset\n", a); for (int i = S_CROSS; i <= S_R2; i++) standard(i); break; }
    apply();
}
int settings_language() {
    int l = set[S_LANGUAGE];
    if (!l) { s32 v = 1; sysUtilGetSystemParamInt(0x0111, &v); l = v == 2 ? 2 : v == 3 ? 3 : 1; ps3_log("[menu] the console's language is %d\n", int(v)); }
    return l == 2 ? 3 : l == 3 ? 4 : 1;
}

// ---- what is drawn: rectangles out of two pictures. One is made here (letters to fall back on, a white spot, round shapes), the
// other is the game's own font, read from the player's disc. Places are of a screen of 1280 x 720
namespace {
constexpr uint32_t CORNERS = 0x9C280000u, LIST_BYTES = 192u << 10, OURS = 0x9C400000u, GAMES = 0x9C420000u;  // behind the ring of gx_front.cpp
enum { LISTS = 4, MOST = 4000, SIDE = 512, BATCHES = 256, ROUND_X = 4, RING_X = 80, ROUND_Y = 340, ROUND = 64 };
struct Corner { int16_t x, y; uint32_t color; uint16_t u, v; };
static_assert(sizeof(Corner) == 12 && MOST * 4 * sizeof(Corner) <= LIST_BYTES);
struct Picture { uint32_t at; uint16_t w, h; } s_picture[2] = {{OURS, SIDE, SIDE}, {GAMES, 256, 512}};
struct Batch { uint32_t picture, first, count; };
struct List { Batch batch[BATCHES]; uint32_t batches; } s_list[LISTS];
Corner* s_to; List* s_now; uint32_t s_n;
std::atomic<int> s_newest{-1}, s_playing{-1}, s_before{-1};

// a place in a picture, drawn from color c above to d below
void put(uint32_t picture, float x, float y, float w, float h, float u, float v, float uw, float vh, uint32_t c, uint32_t d) {
    if (s_n + 4 > MOST * 4) return;
    if (!s_now->batches || s_now->batch[s_now->batches - 1].picture != picture) { if (s_now->batches == BATCHES) return; s_now->batch[s_now->batches++] = {picture, s_n, 0}; }
    const float ku = 32768.0f / s_picture[picture].w, kv = 32768.0f / s_picture[picture].h; const auto at = [](float a) { return int16_t(a * 8); };
    const int16_t l = at(x), r = at(x + w), t = at(y), b = at(y + h); const uint16_t ul = uint16_t(u * ku), ur = uint16_t((u + uw) * ku), vt = uint16_t(v * kv), vb = uint16_t((v + vh) * kv);
    Corner* const p = s_to + s_n; p[0] = {l, t, c, ul, vt}; p[1] = {r, t, c, ur, vt}; p[2] = {r, b, d, ur, vb}; p[3] = {l, b, d, ul, vb}; s_n += 4; s_now->batch[s_now->batches - 1].count += 4;
}
void box(float x, float y, float w, float h, uint32_t c, uint32_t d) { put(0, x, y, w, h, 84, FONT_RING + 4, 6, 6, c, d); }
void box(float x, float y, float w, float h, uint32_t c) { box(x, y, w, h, c, c); }
uint32_t mix(uint32_t a, uint32_t b, float t) { uint32_t o = 0; for (int s = 0; s < 32; s += 8) o |= uint32_t(float(a >> s & 255) * (1 - t) + float(b >> s & 255) * t) << s; return o; }
// a box with round corners of radius r
void round(float x, float y, float w, float h, float r, uint32_t c, uint32_t d) {
    constexpr float R = ROUND / 2; const uint32_t m = mix(c, d, r / h), n = mix(c, d, 1 - r / h);
    put(0, x, y, r, r, ROUND_X, ROUND_Y, R, R, c, m); put(0, x + w - r, y, r, r, ROUND_X + R, ROUND_Y, R, R, c, m);
    put(0, x, y + h - r, r, r, ROUND_X, ROUND_Y + R, R, R, n, d); put(0, x + w - r, y + h - r, r, r, ROUND_X + R, ROUND_Y + R, R, R, n, d);
    box(x + r, y, w - 2 * r, r, c, m); box(x + r, y + h - r, w - 2 * r, r, n, d); if (h > 2 * r) box(x, y + r, w, h - 2 * r, m, n);
}
void outline(float x, float y, float w, float h, float r, uint32_t c) {
    constexpr float R = ROUND / 2; const float t = r * 5 / R;
    put(0, x, y, r, r, RING_X, ROUND_Y, R, R, c, c); put(0, x + w - r, y, r, r, RING_X + R, ROUND_Y, R, R, c, c);
    put(0, x, y + h - r, r, r, RING_X, ROUND_Y + R, R, R, c, c); put(0, x + w - r, y + h - r, r, r, RING_X + R, ROUND_Y + R, R, R, c, c);
    box(x + r, y, w - 2 * r, t, c); box(x + r, y + h - t, w - 2 * r, t, c); box(x, y + r, t, h - 2 * r, c); box(x + w - t, y + r, t, h - 2 * r, c);
}

// ---- letters
struct Letter { float u, v, w, h, left, top, step; };  // in ems
Letter s_letters[95]; uint32_t s_font;
void ourLetters() { for (int i = 0; i < 95; i++) { const short* a = font_at[i]; constexpr float k = 1.0f / FONT_SIZE; s_letters[i] = {float(a[0]), float(a[1]), float(a[2]), FONT_HIGH, a[4] * k, 0, a[3] * k / 16}; } s_font = 0; }
uint32_t be(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint32_t half(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }
std::vector<uint8_t> unpacked(const char* path) {  // a file as Nintendo packs them
    std::vector<uint8_t> in, out; FILE* f = fopen(path, "rb"); if (!f) return out;
    fseek(f, 0, SEEK_END); const long size = ftell(f); fseek(f, 0, SEEK_SET);
    if (size > 16 && size < 4 << 20) { in.resize(size_t(size)); if (fread(in.data(), 1, in.size(), f) != in.size()) in.clear(); }
    fclose(f); if (in.size() < 16 || memcmp(in.data(), "Yaz0", 4)) return in;
    const size_t n = be(&in[4]); if (n > 4 << 20) return out;
    out.reserve(n); size_t i = 16;
    while (out.size() < n) {
        if (i >= in.size()) return {};
        const uint8_t bits = in[i++];
        for (int b = 128; b && out.size() < n; b >>= 1) {
            if (bits & b) { if (i >= in.size()) return {}; out.push_back(in[i++]); continue; }
            if (i + 2 >= in.size() + (in[i] >> 4 ? 1 : 0)) return {};
            const uint32_t w = half(&in[i]), back = (w & 0xFFF) + 1; i += 2; uint32_t k = w >> 12; if (k) k += 2; else k = in[i++] + 18u;
            if (back > out.size()) return {};
            while (k-- && out.size() < n) out.push_back(out[out.size() - back]);
        }
    }
    return out;
}
bool gameLetters() {
    const std::vector<uint8_t> a = unpacked(PS3_USRDIR "/disc/files/LocalizeData/UsEnglish/LayoutData/Font.arc"); static const char name[] = "MessageFont26.brfnt";
    const auto has = [&](size_t o, size_t n) { return o <= a.size() && n <= a.size() - o; };
    if (!has(0, 64) || memcmp(a.data(), "RARC", 4)) return false;
    const size_t data = be(&a[12]) + 32, count = be(&a[40]), files = 32 + be(&a[44]), names = 32 + be(&a[52]); size_t f = 0;
    for (size_t i = 0; i < count && has(files + 20 * i, 20); i++) { const uint8_t* e = &a[files + 20 * i]; const size_t s = names + half(e + 6); if (has(s, sizeof name) && !memcmp(&a[s], name, sizeof name)) f = data + be(e + 8); }
    if (!f || !has(f, 16) || memcmp(&a[f], "RFNT", 4)) return false;
    size_t sheet = 0, widths = 0; uint32_t cw = 0, ch = 0, across = 0, down = 0, first = 0;  // FINF names its parts by where they are in the file, past their heads
    for (size_t o = f + half(&a[f + 12]), k = half(&a[f + 14]); k-- && has(o, 48);) {
        const uint8_t* p = &a[o];
        if (!memcmp(p, "TGLP", 4)) { cw = p[8]; ch = p[9]; across = half(p + 20); down = half(p + 22); if (half(p + 18) != 0 || half(p + 24) != 256 || half(p + 26) != 512) return false; sheet = f + be(p + 28); }
        else if (!memcmp(p, "CWDH", 4)) { if (half(p + 8)) return false; widths = o + 16; }
        else if (!memcmp(p, "CMAP", 4) && half(p + 8) == 32 && half(p + 12) == 0) first = half(p + 20);
        o += be(p + 4); if (!be(p + 4)) break;
    }
    if (!sheet || !widths || !has(sheet, 65536) || !has(widths, 3 * (first + 95)) || across * down < first + 95) return false;
    std::memcpy(ram(GAMES), &a[sheet], 65536); const float k = 1.0f / 27;
    for (uint32_t i = 0; i < 95; i++) {
        const uint32_t g = first + i; const uint8_t* w = &a[widths + 3 * g];
        s_letters[i] = {float(g % across * (cw + 1) + 1), float(g / across * (ch + 1) + 1), float(w[1]), float(ch), int8_t(w[0]) * k, 0, int8_t(w[2]) * k};
    }
    s_font = 1; return true;
}
const Letter* letter(char c) { return c >= 32 && c < 127 ? &s_letters[c - 32] : nullptr; }
float scale() { return s_font ? 1.0f / 27 : 1.0f / FONT_SIZE; }
float wide(const char* s, float size) { float w = 0; for (; *s; s++) if (const Letter* l = letter(*s)) w += l->step; return w * size; }
void text(float x, float y, float size, const char* s, uint32_t c, uint32_t d) {  // y: the top of the line
    const float k = scale() * size;
    for (; *s; s++) if (const Letter* l = letter(*s)) { if (*s != ' ') put(s_font, x + l->left * size, y, l->w * k, l->h * k, l->u, l->v, l->w, l->h, c, d); x += l->step * size; }
}
void text(float x, float y, float size, const char* s, uint32_t c) { text(x, y, size, s, c, c); }
void edged(float x, float y, float size, const char* s, uint32_t c, uint32_t d, uint32_t edge, float e) {  // with an edge all around
    static const float to[8][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-.7f, -.7f}, {.7f, -.7f}, {-.7f, .7f}, {.7f, .7f}};
    for (auto& t : to) text(x + t[0] * e, y + t[1] * e, size, s, edge);
    text(x, y, size, s, c, d);
}
void pictures() {  // ours: four bits a dot, in tiles of 8 x 8
    uint8_t* const to = ram(OURS); std::memset(to, 0, SIDE * SIDE / 2);
    const auto dot = [&](uint32_t x, uint32_t y, uint32_t v) { to[(y / 8 * (SIDE / 8) + x / 8) * 32 + y % 8 * 4 + x % 8 / 2] |= uint8_t(v << (x & 1 ? 0 : 4)); };
    uint32_t n = 0; for (uint32_t i = 0; i < sizeof font_runs; i++) for (int k = font_runs[i] >> 4; k >= 0 && n < SIDE * SIDE; k--, n++) if (n / SIDE < FONT_ROWS) dot(n % SIDE, n / SIDE, font_runs[i] & 15);
    for (int y = 0; y < ROUND; y++) for (int x = 0; x < ROUND; x++) {
        const float a = float(x) + .5f - ROUND / 2, b = float(y) + .5f - ROUND / 2, in = ROUND / 2 - sqrtf(a * a + b * b), edge = 5.5f - in;
        const auto part = [](float v) { return uint32_t((v < 0 ? 0 : v > 1 ? 1 : v) * 15 + .5f); };
        dot(uint32_t(ROUND_X + x), uint32_t(ROUND_Y + y), part(in + .5f)); dot(uint32_t(RING_X + x), uint32_t(ROUND_Y + y), part((in + .5f < edge ? in + .5f : edge)));
    }
    if (!gameLetters()) { ourLetters(); ps3_log("[menu] the disc's letters could not be read\n"); }
}

enum { DO_BACK = 100, DO_STANDARD };
struct Tab { const char* name; short rows[12]; const char* note; };
Tab TABS[] = {
    {"Game", {S_LANGUAGE, S_VOLUME, S_RUMBLE, S_RUMBLE_SIZE, S_HD, DO_STANDARD, DO_BACK, -1}, "A new language starts the next time you open the game."},
    {"Buttons", {S_CROSS, S_CIRCLE, S_SQUARE, S_TRIANGLE, S_L1, S_R1, S_L2, S_R2, DO_STANDARD, DO_BACK, -1}, "Jump, Star Bits, crouch and spin always stay on a button."},
    {"Sticks", {S_MOVE, S_POINTER, S_POINTER_TURNED, S_DEAD, DO_STANDARD, DO_BACK, -1}, "The right stick moves the pointer. Pressing it in puts the pointer back in the middle."}};
constexpr int TAB_COUNT = sizeof TABS / sizeof *TABS;
int s_tab, s_row;
void withoutPack() { short* r = TABS[0].rows; while (*r != S_HD) r++; do *r = r[1]; while (*r++ >= 0); }  // no texture pack: nothing to turn on
int rows() { int n = 0; while (TABS[s_tab].rows[n] >= 0) n++; return n; }
void close() { menu_open = false; save(); }

void paint() {
    int k = 0; while (k == s_newest.load() || k == s_playing.load() || k == s_before.load()) k++;  // three can be taken, there are four
    s_to = reinterpret_cast<Corner*>(ram(CORNERS + uint32_t(k) * LIST_BYTES)); s_n = 0; s_now = &s_list[k]; s_now->batches = 0;
    // the colors of the game's own pause menu
    constexpr uint32_t WHITE = 0xFFFFFFFFu, TEAL = 0x3FA9ABEEu, DARK = 0x505058FFu, BLUE = 0x2E6FF0FFu, SKY = 0x4FA8F0FFu, YELLOW = 0xFFE24AFFu, SHADE = 0x00000050u;
    box(0, 0, 1280, 720, 0x00000048u);
    round(146, 92, 996, 576, 36, SHADE, SHADE); round(142, 84, 996, 576, 36, TEAL, TEAL); outline(148, 90, 984, 564, 31, WHITE);
    edged(176, 34, 66, "Settings", SKY, BLUE, 0x00000030u, 9); edged(176, 32, 66, "Settings", SKY, BLUE, WHITE, 6);
    float x = 560; for (int i = 0; i < TAB_COUNT; i++) {
        const float w = wide(TABS[i].name, 27) + 44; if (i == s_tab) round(x, 108, w, 42, 21, WHITE, 0xBFE4FFFFu);
        text(x + 22, 111, 27, TABS[i].name, i == s_tab ? DARK : WHITE); x += w + 12;
    }
    text(516, 111, 27, "L1", YELLOW); text(x + 6, 111, 27, "R1", YELLOW);
    const float h = 41, size = 26; float y = 164; const int n = rows();
    for (int i = 0; i < n; i++, y += h) {
        const int id = TABS[s_tab].rows[i]; const bool on = i == s_row;
        if (on) { round(168, y + 2, 944, h, 20, SHADE, SHADE); round(166, y - 1, 948, h, 20, 0x6FE6FFFFu, 0x3C78E0FFu); round(170, y + 3, 940, h - 8, 16, WHITE, 0xA9C4F2FFu); }
        const uint32_t c = on ? DARK : WHITE; const float ty = y + (h - 2 - size * 32 / 27) / 2;
        text(196, ty, size, id == DO_BACK ? "Back" : id == DO_STANDARD ? "Reset this page" : SETTINGS[id].name, c);
        if (id >= S_COUNT) continue;
        const Setting& q = SETTINGS[id]; char v[48]; if (q.names) snprintf(v, sizeof v, "%s", q.names[set[id] - q.low]); else snprintf(v, sizeof v, "%d%%", set[id]);
        const float w = wide(v, size);
        if (q.names) { text(1070 - w, ty, size, v, c); if (on) { text(1070 - w - 26, ty, size, "<", BLUE); text(1078, ty, size, ">", BLUE); } }
        else {
            const float part = float(set[id] - q.low) / float(q.high - q.low), my = y + h / 2 - 2; text(1084 - w, ty, size, v, c);
            round(740, my - 5, 240, 10, 5, on ? 0x8FA6C8FFu : 0x1F6F78FFu, on ? 0x8FA6C8FFu : 0x1F6F78FFu); if (part > .05f) round(740, my - 5, 240 * part, 10, 5, YELLOW, 0xFFB52AFFu);
            round(740 + 240 * part - 11, my - 11, 22, 22, 11, BLUE, BLUE); round(740 + 240 * part - 8, my - 8, 16, 16, 8, WHITE, 0xD8E8FFFFu);
        }
    }
    if (TABS[s_tab].note) text(196, y + 6, 23, TABS[s_tab].note, 0xE8FFFFFFu);
    const char* const keys = "Cross: choose    Circle: back    Left / Right: change"; text(640 - wide(keys, 22) / 2, 618, 22, keys, WHITE);
    s_newest.store(k, std::memory_order_release);
}
}
bool menu_open;
void menu_input(unsigned held) {
    static unsigned was; static int again; unsigned hit = held & ~was; was = held;
    if (hit & M_OPEN) { if (menu_open) close(); else { static bool made; if (!made) { made = true; pictures(); if (!hd_have()) withoutPack(); } menu_open = true; s_row = 0; } hit = 0; }
    if (!menu_open) { if (s_newest.load(std::memory_order_relaxed) >= 0) s_newest.store(-1, std::memory_order_release); return; }
    if (held & 15) { if (hit & 15) again = 24; else if (--again <= 0) { hit |= held & 15; again = 5; } }
    if (hit & (M_PREV | M_NEXT)) { s_tab = (s_tab + (hit & M_NEXT ? 1 : TAB_COUNT - 1)) % TAB_COUNT; s_row = 0; hit = 0; }
    const int n = rows(); if (hit & M_UP) s_row = (s_row + n - 1) % n; if (hit & M_DOWN) s_row = (s_row + 1) % n;
    const int id = TABS[s_tab].rows[s_row];
    if (id < S_COUNT) {
        const Setting& q = SETTINGS[id]; int v = set[id];
        if (hit & M_RIGHT || (hit & M_OK && q.names)) v += q.step; else if (hit & M_LEFT) v -= q.step;
        const int before = set[id]; set[id] = v < q.low ? q.names ? q.high : q.low : v > q.high ? q.names ? q.low : q.high : v;
        if (id >= S_CROSS && id <= S_R2 && set[id] != before) giveOn(id, before);
    } else if (hit & M_OK) { if (id == DO_BACK) close(); else for (int i = 0; TABS[s_tab].rows[i] >= 0; i++) if (TABS[s_tab].rows[i] < S_COUNT) standard(TABS[s_tab].rows[i]); }
    if (hit & M_BACK) close();
    if (hit) apply();
    if (menu_open) paint();
}

void menu_play() {
    if (s_newest.load(std::memory_order_relaxed) < 0 && s_playing.load(std::memory_order_relaxed) < 0) return;
    s_before.store(s_playing.load()); int k;
    do s_playing.store(k = s_newest.load()); while (s_newest.load() != k);  // once it says so, nobody writes to that list
    if (k < 0) return;
    const GxSink& s = *mkw_renderer_sink();
    const auto bp = [&](uint32_t r, uint32_t v) { s.load_bp(s.ctx, r << 24 | (v & 0xFFFFFFu)); };
    const auto xf = [&](uint16_t a, uint32_t v) { s.load_xf(s.ctx, a, &v, 1); };
    const auto xff = [&](uint16_t a, std::initializer_list<float> v) { uint32_t w[16]; unsigned n = 0; for (float f : v) std::memcpy(&w[n++], &f, 4); s.load_xf(s.ctx, a, w, n); };
    uint32_t from, size; gx_overlay_begin(&from, &size);
    const uint32_t x = from & 1023, y = from >> 10 & 1023, w = (size & 1023) + 1, h = (size >> 10 & 1023) + 1;
    bp(0x20, (x + 342) << 12 | (y + 342)); bp(0x21, (x + w + 341) << 12 | (y + h + 341)); bp(0x59, 171 << 10 | 171);
    bp(0x00, 1 | 1 << 4 | 1 << 10);                                  // one texture coordinate, one color, two steps, both sides
    bp(0x10, 0); bp(0x11, 0);
    bp(0x40, 0); bp(0x41, 1 | 1 << 3 | 5 << 5 | 4 << 8); bp(0x42, 0);  // no depth; drawn over what is there by its alpha
    bp(0xF1, 0); bp(0xF3, 7 << 16 | 7 << 19); bp(0xF5, 0); bp(0xF6, 1 << 2); bp(0xF7, 2 | 3 << 2);
    bp(0x28, 1 << 6);
    bp(0xC0, 2 << 12 | 4 << 8 | 8 << 4 | 15 | 1 << 19);              // the texture chooses between two colors
    bp(0xC1, 1 << 13 | 2 << 10 | 4 << 7 | 7 << 4 | 1 << 19);
    bp(0xC2, 15 << 12 | 0 << 8 | 10 << 4 | 15 | 1 << 19);            // times the corners' color
    bp(0xC3, 7 << 13 | 0 << 10 | 5 << 7 | 7 << 4 | 1 << 19);
    s.load_cp(s.ctx, 0x50, 1 << 9 | 1 << 13); s.load_cp(s.ctx, 0x60, 1);
    s.load_cp(s.ctx, 0x77, 3 << 1 | 3 << 4 | 1 << 13 | 5 << 14 | 1 << 21 | 2 << 22 | 15u << 25 | 1 << 30);  // 16-bit places in eighths, 16-bit texture coordinates
    s.load_cp(s.ctx, 0x87, 0x80000000u); s.load_cp(s.ctx, 0x97, 0);
    const uint32_t index = 0x3C << 6;
    s.load_cp(s.ctx, 0x30, index); s.load_cp(s.ctx, 0x40, 0); xf(0x1018, index); xf(0x1019, 0);
    xff(0x0000, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}); xff(0x00F0, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0});
    xf(0x1008, 0x11); xf(0x1009, 1); xf(0x100E, 1); xf(0x1010, 1); xf(0x1012, 0); xf(0x103F, 1); xf(0x1040, 5 << 7);
    xff(0x101A, {w / 2.0f, h / -2.0f, 16777215.0f, x + w / 2.0f + 342, y + h / 2.0f + 342, 16777215.0f});
    xff(0x1020, {2 / 1280.0f, -1, -2 / 720.0f, 1, -1, -0.5f}); xf(0x1026, 1);
    const auto color = [&](uint32_t r, uint32_t c) { bp(r, (c >> 24) | (c & 255) << 12); for (int n = 0; n < 3; n++) bp(r + 1, (c >> 8 & 255) | (c >> 16 & 255) << 12); };
    color(0xE2, 0xFFFFFF00u); color(0xE4, 0xFFFFFFFFu);
    const List& l = s_list[k];
    for (uint32_t i = 0; i < l.batches; i++) {
        const Batch& b = l.batch[i]; const Picture& t = s_picture[b.picture];
        bp(0x80, 1 << 4 | 4 << 5); bp(0x84, 0); bp(0x88, uint32_t(t.w - 1) | uint32_t(t.h - 1) << 10); bp(0x94, (t.at & 0x1FFFFFFFu) >> 5);
        bp(0x30, t.w - 1u); bp(0x31, t.h - 1u);
        for (uint32_t done = 0; done < b.count;) {
            const uint32_t n = b.count - done < 2048 ? b.count - done : 2048;
            s.draw(s.ctx, 0x80, 7, uint16_t(n), ram(CORNERS + uint32_t(k) * LIST_BYTES + (b.first + done) * uint32_t(sizeof(Corner))), sizeof(Corner)); done += n;
        }
    }
    gx_overlay_end();
}
