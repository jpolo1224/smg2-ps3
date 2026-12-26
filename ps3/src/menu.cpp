// The port's own settings and their menu, after the one of the author's 3D Land port. It lies over the finished picture and is
// drawn with the commands the game itself uses (as in nsmbw-ps3's overlay.cpp): the game's state is put back afterwards.
#include "menu.h"
#include "ps3_runtime.h"
#include "font.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <initializer_list>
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
const char *const OFF_ON[] = {"Off", "On"}, *const LANGUAGES[] = {"The console's", "English", "French", "Spanish"},
    *const ACTS[] = {"Nothing", "A (jump, OK)", "B (Star Bits, back)", "Z (crouch)", "C (camera)", "Shake (spin)"};
struct Setting { const char *key, *name; int low, high, step, standard; const char* const* names; };
const Setting SETTINGS[S_COUNT] = {
    {"language", "Language", 0, 3, 1, 0, LANGUAGES}, {"volume", "Volume", 0, 100, 5, 100, nullptr},
    {"cross", "Cross", 0, 5, 1, ACT_A, ACTS}, {"circle", "Circle", 0, 5, 1, ACT_B, ACTS}, {"square", "Square", 0, 5, 1, ACT_SHAKE, ACTS}, {"triangle", "Triangle", 0, 5, 1, ACT_C, ACTS},
    {"l1", "L1", 0, 5, 1, ACT_Z, ACTS}, {"r1", "R1", 0, 5, 1, ACT_B, ACTS}, {"l2", "L2", 0, 5, 1, ACT_Z, ACTS}, {"r2", "R2", 0, 5, 1, ACT_B, ACTS},
    {"pointer_speed", "Pointer speed", 40, 200, 10, 100, nullptr}, {"pointer_turned", "Pointer up and down swapped", 0, 1, 1, 0, OFF_ON}, {"dead_zone", "Stick dead zone", 5, 50, 1, 18, nullptr},
    {"vibration", "Vibration", 0, 1, 1, 1, OFF_ON}, {"vibration_strength", "Vibration strength", 10, 100, 10, 100, nullptr}};
void standard(int i) { set[i] = SETTINGS[i].standard; }
void apply() { const float v = set[S_VOLUME] / 100.0f; ps3_sound_volume(v * v); }
void save() {
    FILE* f = fopen(FILE_AT ".part", "wb"); if (!f) return;
    for (int i = 0; i < S_COUNT; i++) fprintf(f, "%s %d\n", SETTINGS[i].key, set[i]);
    if (!fclose(f)) { remove(FILE_AT); rename(FILE_AT ".part", FILE_AT); }
}
}
int set[S_COUNT];
void settings_load() {
    for (int i = 0; i < S_COUNT; i++) standard(i);
    if (FILE* f = fopen(FILE_AT, "rb")) {
        char line[128], key[64]; int v;
        while (fgets(line, sizeof line, f)) if (sscanf(line, "%63s %d", key, &v) == 2) for (int i = 0; i < S_COUNT; i++) if (!strcmp(key, SETTINGS[i].key) && v >= SETTINGS[i].low && v <= SETTINGS[i].high) set[i] = v;
        fclose(f);
    }
    apply();
}
int settings_language() {
    int l = set[S_LANGUAGE];
    if (!l) { s32 v = 1; sysUtilGetSystemParamInt(0x0111, &v); l = v == 2 ? 2 : v == 3 ? 3 : 1; ps3_log("[menu] the console's language is %d\n", int(v)); }
    return l == 2 ? 3 : l == 3 ? 4 : 1;
}

// ---- what is drawn: rectangles of one picture, which has the letters and a white spot. Places are of a screen of 1280 x 720
namespace {
constexpr uint32_t CORNERS = 0x9C280000u, LIST_BYTES = 128u << 10, LETTERS = 0x9C400000u;  // behind the ring of gx_front.cpp
enum { LISTS = 4, MOST = 2000, SIDE = 512 };
struct Corner { int16_t x, y; uint32_t color; uint16_t u, v; };
static_assert(sizeof(Corner) == 12 && MOST * 4 * sizeof(Corner) <= LIST_BYTES);
Corner* s_to; uint32_t s_n, s_count[LISTS];
std::atomic<int> s_newest{-1}, s_playing{-1}, s_before{-1};

void put(float x, float y, float w, float h, float u, float v, float uw, float vh, uint32_t c) {
    if (s_n + 4 > MOST * 4) return;
    const auto at = [](float a) { return int16_t(a * 8); }; const auto uv = [](float a) { return uint16_t(a * (32768.0f / SIDE)); };
    const int16_t l = at(x), r = at(x + w), t = at(y), b = at(y + h); const uint16_t ul = uv(u), ur = uv(u + uw), vt = uv(v), vb = uv(v + vh);
    Corner* const p = s_to + s_n; p[0] = {l, t, c, ul, vt}; p[1] = {r, t, c, ur, vt}; p[2] = {r, b, c, ur, vb}; p[3] = {l, b, c, ul, vb}; s_n += 4;
}
void box(float x, float y, float w, float h, uint32_t c) { put(x, y, w, h, 84, FONT_RING + 4, 6, 6, c); }
float wide(const char* s, float size) { float w = 0; for (; *s; s++) if (*s >= 32 && *s < 127) w += font_at[*s - 32][3]; return w * size / (16.0f * FONT_SIZE); }
void text(float x, float y, float size, const char* s, uint32_t c) {  // y: the top of the line
    const float k = size / FONT_SIZE;
    for (; *s; s++) { if (*s < 32 || *s > 126) continue; const short* a = font_at[*s - 32]; if (*s != ' ') put(x + a[4] * k, y, a[2] * k, FONT_HIGH * k, a[0], a[1], a[2], FONT_HIGH, c); x += a[3] * k / 16; }
}
void letters() {  // four bits a dot, in tiles of 8 x 8
    uint8_t* const to = ram(LETTERS); std::memset(to, 0, SIDE * SIDE / 2); uint32_t n = 0;
    for (uint32_t i = 0; i < sizeof font_runs; i++) for (int k = font_runs[i] >> 4; k >= 0 && n < SIDE * SIDE; k--, n++) {
        const uint32_t x = n % SIDE, y = n / SIDE; to[(y / 8 * (SIDE / 8) + x / 8) * 32 + y % 8 * 4 + x % 8 / 2] |= uint8_t((font_runs[i] & 15) << (x & 1 ? 0 : 4));
    }
}

enum { DO_BACK = 100, DO_STANDARD };
struct Tab { const char* name; short rows[12]; const char* note; };
const Tab TABS[] = {
    {"Game", {S_LANGUAGE, S_VOLUME, S_RUMBLE, S_RUMBLE_SIZE, DO_STANDARD, DO_BACK, -1}, "A new language is there the next time the game starts."},
    {"Buttons", {S_CROSS, S_CIRCLE, S_SQUARE, S_TRIANGLE, S_L1, S_R1, S_L2, S_R2, DO_STANDARD, DO_BACK, -1}, nullptr},
    {"Sticks", {S_POINTER, S_POINTER_TURNED, S_DEAD, DO_STANDARD, DO_BACK, -1}, "The right stick moves the pointer. Pressing it in puts the pointer back in the middle."}};
constexpr int TAB_COUNT = sizeof TABS / sizeof *TABS;
int s_tab, s_row;
int rows() { int n = 0; while (TABS[s_tab].rows[n] >= 0) n++; return n; }
void close() { menu_open = false; save(); }

void paint() {
    int k = 0; while (k == s_newest.load() || k == s_playing.load() || k == s_before.load()) k++;  // three can be taken, there are four
    s_to = reinterpret_cast<Corner*>(ram(CORNERS + uint32_t(k) * LIST_BYTES)); s_n = 0;
    constexpr uint32_t WHITE = 0xFFFFFFFFu, SOFT = 0xB9C4D6FFu, RED = 0xE5232BFFu, GOLD = 0xFFD23FFFu;
    box(0, 0, 1280, 720, 0x000000A0u); box(150, 50, 980, 620, 0x182238F0u); box(150, 50, 980, 64, RED); text(176, 62, 30, "Settings", WHITE);
    const char* const pages = "L1 / R1: page"; text(1104 - wide(pages, 20), 70, 20, pages, WHITE);
    float x = 176; for (int i = 0; i < TAB_COUNT; i++) { const float w = wide(TABS[i].name, 23); if (i == s_tab) box(x - 10, 158, w + 20, 4, GOLD); text(x, 124, 23, TABS[i].name, i == s_tab ? WHITE : SOFT); x += w + 44; }
    const float h = 38, size = 23; float y = 178; const int n = rows();
    for (int i = 0; i < n; i++, y += h) {
        const int id = TABS[s_tab].rows[i]; const bool on = i == s_row; if (on) box(166, y, 948, h - 3, 0x2B4A86FFu);
        const uint32_t c = on ? WHITE : SOFT; const float ty = y + (h - 3 - size * FONT_HIGH / FONT_SIZE) / 2;
        text(184, ty, size, id == DO_BACK ? "Back to the game" : id == DO_STANDARD ? "Standard settings for this page" : SETTINGS[id].name, c);
        if (id >= S_COUNT) continue;
        const Setting& q = SETTINGS[id]; char v[48]; if (q.names) snprintf(v, sizeof v, "%s", q.names[set[id] - q.low]); else snprintf(v, sizeof v, "%d%%", set[id]);
        const float w = wide(v, size);
        if (q.names) { text(1084 - w, ty, size, v, c); if (on) { text(1084 - w - 24, ty, size, "<", GOLD); text(1092, ty, size, ">", GOLD); } }
        else { const float part = float(set[id] - q.low) / float(q.high - q.low); text(1096 - w, ty, size, v, c); box(780, y + h / 2 - 4, 220, 5, 0x44536FFFu); box(780, y + h / 2 - 4, 220 * part, 5, GOLD); box(776 + 220 * part, y + h / 2 - 9, 8, 15, WHITE); }
    }
    if (TABS[s_tab].note) text(184, y + 12, 20, TABS[s_tab].note, SOFT);
    const char* const keys = "Cross: choose     Circle: back     Left / Right: change"; text(640 - wide(keys, 20) / 2, 636, 20, keys, SOFT);
    s_count[k] = s_n; s_newest.store(k, std::memory_order_release);
}
}
bool menu_open;
void menu_input(unsigned held) {
    static unsigned was; static int again; unsigned hit = held & ~was; was = held;
    if (hit & M_OPEN) { if (menu_open) close(); else { static bool made; if (!made) { made = true; letters(); } menu_open = true; s_row = 0; } hit = 0; }
    if (!menu_open) { if (s_newest.load(std::memory_order_relaxed) >= 0) s_newest.store(-1, std::memory_order_release); return; }
    if (held & 15) { if (hit & 15) again = 24; else if (--again <= 0) { hit |= held & 15; again = 5; } }
    if (hit & (M_PREV | M_NEXT)) { s_tab = (s_tab + (hit & M_NEXT ? 1 : TAB_COUNT - 1)) % TAB_COUNT; s_row = 0; hit = 0; }
    const int n = rows(); if (hit & M_UP) s_row = (s_row + n - 1) % n; if (hit & M_DOWN) s_row = (s_row + 1) % n;
    const int id = TABS[s_tab].rows[s_row];
    if (id < S_COUNT) {
        const Setting& q = SETTINGS[id]; int v = set[id];
        if (hit & M_RIGHT || (hit & M_OK && q.names)) v += q.step; else if (hit & M_LEFT) v -= q.step;
        set[id] = v < q.low ? q.names ? q.high : q.low : v > q.high ? q.names ? q.low : q.high : v;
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
    bp(0x80, 1 << 4 | 4 << 5); bp(0x84, 0); bp(0x88, (SIDE - 1) | (SIDE - 1) << 10 | 0 << 20); bp(0x94, (LETTERS & 0x1FFFFFFFu) >> 5);
    bp(0x30, SIDE - 1); bp(0x31, SIDE - 1);
    const auto color = [&](uint32_t r, uint32_t c) { bp(r, (c >> 24) | (c & 255) << 12); for (int n = 0; n < 3; n++) bp(r + 1, (c >> 8 & 255) | (c >> 16 & 255) << 12); };
    color(0xE2, 0xFFFFFF00u); color(0xE4, 0xFFFFFFFFu);
    for (uint32_t done = 0; done < s_count[k];) {
        const uint32_t n = s_count[k] - done < 2048 ? s_count[k] - done : 2048;
        s.draw(s.ctx, 0x80, 7, uint16_t(n), ram(CORNERS + uint32_t(k) * LIST_BYTES + done * uint32_t(sizeof(Corner))), sizeof(Corner)); done += n;
    }
    gx_overlay_end();
}
