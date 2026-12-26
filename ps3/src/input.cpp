// A PS3 controller as a Wii Remote with a Nunchuk. The game reads its controllers through one function of the remote's
// library, KPADReadEx, and hears of new ones through callbacks. That function is ours, and so is every function of the
// driver underneath that the game or the library calls: the driver itself is never started.
// What a record holds follows Faceship (crates/input/src/kpad.rs and game/app/src/remote.rs, GPL-3.0).
#include "menu.h"
#include "ps3_runtime.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <io/pad.h>

namespace {
enum : uint32_t { LEFT = 1, RIGHT = 2, DOWN = 4, UP = 8, PLUS = 0x10, TWO = 0x100, ONE = 0x200, B = 0x400, A = 0x800, MINUS = 0x1000, Z = 0x2000, C = 0x4000, REPEATS = 0x80000000u };
constexpr uint32_t NUNCHUK = 1, NOTHING = 253, NO_REMOTE = uint32_t(-2);
constexpr uint32_t KPAD = 0x80750A00u, CONNECT = KPAD + 0x63C, REPEAT = KPAD + 0x5EC;  // the library's block of the first remote
constexpr uint32_t GAME = 0x807D0DA4u, REMOTE_IDLE = 0x807D6824u;
bool s_here, s_taken, s_motor; padData s_pad; uint32_t s_extension; int s_told;  // 0: the game knows of no remote, 1: of the remote, 2: of the Nunchuk too
bool good(uint32_t channel) { return channel == 0 && s_told; }
void answer(uint32_t function, uint32_t channel, int32_t result) { if (function) kernel_call(function, channel, uint32_t(result)); }

// Is one of the buttons held that do this?
bool does(int act) {
    const padData& p = s_pad; const auto is = [&](unsigned on, int button) { return on && set[button] == act; };
    return is(p.BTN_CROSS, S_CROSS) || is(p.BTN_CIRCLE, S_CIRCLE) || is(p.BTN_SQUARE, S_SQUARE) || is(p.BTN_TRIANGLE, S_TRIANGLE) || is(p.BTN_L1, S_L1) || is(p.BTN_R1, S_R1) || is(p.BTN_L2, S_L2) || is(p.BTN_R2, S_R2);
}
uint32_t buttons() {
    const padData& p = s_pad; uint32_t b = 0; if (p.len <= 0) return 0;
    if (does(ACT_A)) b |= A; if (does(ACT_B)) b |= B; if (does(ACT_Z)) b |= Z; if (does(ACT_C)) b |= C;
    if (p.BTN_START) b |= PLUS; if (p.BTN_SELECT) b |= MINUS;
    if (p.BTN_UP) b |= UP; if (p.BTN_DOWN) b |= DOWN; if (p.BTN_LEFT) b |= LEFT; if (p.BTN_RIGHT) b |= RIGHT;
    return b;
}
// A round stick with a dead middle, -1 to 1
void stick(unsigned x, unsigned y, float* out) {
    const float a = (int(x & 255) - 128) / 127.0f, b = (127 - int(y & 255)) / 127.0f, l = sqrtf(a * a + b * b); out[0] = out[1] = 0;
    const float dead = set[S_DEAD] / 100.0f; if (s_pad.len <= 0 || l < dead) return;
    const float k = std::min((l - dead) / (0.92f - dead), 1.0f) / l; out[0] = a * k; out[1] = b * k;
}

// ---- the library's records, 240 bytes each: 200 of them a second
constexpr float SAMPLES = 200.0f; constexpr int SHAKE = 20, SHAKE_AGAIN = 70;
struct { uint32_t held; float owed, x, y, acc[3], nunchuk[3]; int left, since; uint64_t time; bool shook; } s = {0, 0, 0, 0, {0, -1, 0}, {0, -1, 0}, 0, SHAKE_AGAIN, 0, false};
bool repeats(uint32_t held, uint32_t pressed, uint32_t released, int n) {  // as the library counts them, in its own block
    uint16_t* const r = &at<uint16_t>(REPEAT); uint16_t &count = r[0], &next = r[1]; const uint16_t delay = r[2], pulse = r[3];
    if (pressed | released) { count = 0; next = delay; return pressed && pulse; }
    if (!held) return false;
    count = uint16_t(count + n); if (count >= 40000) count = uint16_t(count - 40000);
    if (count < next) return false;
    next = uint16_t(next + pulse); if (count >= 20000) { count = uint16_t(count - 20000); next = uint16_t(next - 20000); }
    return true;
}
float apart(const float* a, const float* b) { const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }
float size(const float* a) { return sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
int records(uint32_t to, int most) {  // the newest first
    const uint64_t now = ticks(); const float dt = s.time ? std::min(float(now - s.time) / float(TICKS), 0.1f) : 0.0f; s.time = now;
    s.owed += dt * SAMPLES; const int n = std::min({std::max(int(s.owed), 1), most, 16}); s.owed = std::clamp(s.owed - n, -1.0f, 1.0f);
    uint32_t held = buttons(); const uint32_t pressed = held & ~s.held, released = s.held & ~held; s.held = held;
    if (repeats(held, pressed, released, n)) held |= REPEATS;
    float move[2], point[2]; stick(s_pad.ANA_L_H, s_pad.ANA_L_V, move); stick(s_pad.ANA_R_H, s_pad.ANA_R_V, point);
    // the right stick moves the pointer, slowly near its middle; pressing it puts the pointer back there
    if (set[S_POINTER_TURNED]) point[1] = -point[1];
    const float speed = (0.5f + 1.7f * sqrtf(point[0] * point[0] + point[1] * point[1])) * float(set[S_POINTER]) / 100.0f, x0 = s.x, y0 = s.y;
    s.x = std::clamp(s.x + point[0] * speed * dt, -1.0f, 1.0f); s.y = std::clamp(s.y - point[1] * speed * dt, -1.0f, 1.0f);
    const bool centre = s_pad.len > 0 && s_pad.BTN_R3; if (centre) s.x = s.y = 0;
    const bool shake = s_pad.len > 0 && does(ACT_SHAKE); if (shake && !s.shook) s.since = std::max(s.since, SHAKE_AGAIN - n);
    s.shook = shake; float px = x0, py = y0;
    for (int i = 0; i < n; i++) {
        const uint32_t r = to + 240 * (n - 1 - i); std::memset(ram(r), 0, 240); float* const f = &at<float>(r);
        if (s.since < 1000) s.since++;
        if (shake && !s.left && s.since >= SHAKE_AGAIN) { s.left = SHAKE; s.since = 0; }
        const bool on = s.left > 0; if (on) s.left--;
        const float acc[3] = {on ? 1.5f : 0.0f, -1.0f, 0.0f}, nun[3] = {on ? 2.1f : 0.0f, on ? 0.0f : -1.0f, 0.0f}, t = float(i + 1) / n, x = x0 + (s.x - x0) * t, y = y0 + (s.y - y0) * t;
        at(r) = held; at(r + 4) = pressed; at(r + 8) = released;
        for (int k = 0; k < 3; k++) { f[3 + k] = acc[k]; f[26 + k] = nun[k]; }
        f[6] = size(acc); f[7] = apart(acc, s.acc); f[8] = x; f[9] = y; f[10] = x - px; f[11] = y - py; f[12] = sqrtf((x - px) * (x - px) + (y - py) * (y - py));
        f[13] = 1.0f; f[18] = 1.5f; f[21] = 1.0f;  // held level, this far from the screen
        at<uint8_t>(r + 0x5C) = NUNCHUK; at<uint8_t>(r + 0x5E) = 2; at<uint8_t>(r + 0x5F) = 5;
        f[24] = move[0]; f[25] = move[1]; f[29] = size(nun); f[30] = apart(nun, s.nunchuk);
        std::memcpy(s.acc, acc, 12); std::memcpy(s.nunchuk, nun, 12); px = x; py = y;
    }
    return n;
}
// The game's objects for controllers have to exist before it hears of one
void introduce() {
    const auto follow = [](uint32_t p, uint32_t o) { return inRam(p, o + 4) ? at(p + o) : 0; };
    if (s_told == 0 && s_here && at(CONNECT) && follow(follow(at(GAME), 0x20), 0x24)) { s_told = 1; answer(at(CONNECT), 0, 0); ps3_log("[pad] the game hears of a remote\n"); }
    else if (s_told == 1 && s_extension) { s_told = 2; answer(s_extension, 0, NUNCHUK); }
}
// debug/pad.txt: what is pressed, for tests nobody plays: lines of "refreshes buttons leftX leftY pointerX pointerY", the
// buttons letters (X O S T cross, circle, square, triangle, L R 1, + - start and select, u d l r, or . for none), the stick
// -100 to 100 with up positive, the pointer -100 to 100 with down positive or 999 to leave it. It is removed when read.
struct Step { int fields; char buttons[12]; int lx, ly, px, py; } s_steps[256]; int s_stepCount, s_step, s_stepDone;
bool played() {
    static const char file[] = "/dev_hdd0/game/" PS3_ID "/USRDIR/debug/pad.txt"; static int asks = -1, wait; struct stat st;
    if (asks < 0) asks = !stat("/dev_hdd0/game/" PS3_ID "/USRDIR/debug", &st);
    if (!asks) return false;
    if (s_step >= s_stepCount) {
        if (++wait < 15) return false;
        wait = 0; FILE* f = std::fopen(file, "r"); if (!f) return false;
        s_stepCount = s_step = s_stepDone = 0; Step p;
        while (s_stepCount < 256 && std::fscanf(f, "%d %11s %d %d %d %d", &p.fields, p.buttons, &p.lx, &p.ly, &p.px, &p.py) == 6) s_steps[s_stepCount++] = p;
        std::fclose(f); std::remove(file); ps3_log("[pad] %d steps to play\n", s_stepCount); if (!s_stepCount) return false;
    }
    const Step& p = s_steps[s_step]; std::memset(&s_pad, 0, sizeof s_pad); s_pad.len = 24; const auto has = [&](char c) { return std::strchr(p.buttons, c) != nullptr; };
    s_pad.BTN_CROSS = has('X'); s_pad.BTN_CIRCLE = has('O'); s_pad.BTN_SQUARE = has('S'); s_pad.BTN_TRIANGLE = has('T'); s_pad.BTN_L1 = has('L'); s_pad.BTN_R1 = has('R');
    s_pad.BTN_START = has('+'); s_pad.BTN_SELECT = has('-'); s_pad.BTN_UP = has('u'); s_pad.BTN_DOWN = has('d'); s_pad.BTN_LEFT = has('l'); s_pad.BTN_RIGHT = has('r');
    s_pad.ANA_L_H = unsigned(128 + p.lx * 127 / 100); s_pad.ANA_L_V = unsigned(127 - p.ly * 127 / 100); s_pad.ANA_R_H = s_pad.ANA_R_V = 128;
    if (p.px != 999) { s.x = p.px / 100.0f; s.y = p.py / 100.0f; }
    if (++s_stepDone >= p.fields) { s_step++; s_stepDone = 0; if (s_step == s_stepCount) ps3_log("[pad] played\n"); }
    return true;
}
}
// Select and Start together open the settings. The game is told of Start alone, if it is not paused already, and of nothing else
// while they are open.
namespace {
bool paused() {  // is the game's scene in the state of its pause menu, or about to be?
    const auto follow = [](uint32_t p, uint32_t o) { return inRam(p, o + 4) ? at(p + o) : 0; };
    const uint32_t state = follow(follow(follow(at(GAME), 0x24), 300), 4), next = follow(state, 8);
    return (next ? next : follow(state, 4)) == 0x807D5314u;
}
constexpr int PAUSES = 24;  // the game pauses once + was held for 12 of its pictures
void settingsMenu() {
    static int since; static bool swallow, pause; const padData p = s_pad; const bool both = p.len > 0 && p.BTN_SELECT && p.BTN_START;
    unsigned m = both ? M_OPEN : 0;
    if (p.len > 0) {
        const int x = int(p.ANA_L_H & 255) - 128, y = int(p.ANA_L_V & 255) - 128;
        if (p.BTN_UP || y < -70) m |= M_UP; if (p.BTN_DOWN || y > 70) m |= M_DOWN; if (p.BTN_LEFT || x < -70) m |= M_LEFT; if (p.BTN_RIGHT || x > 70) m |= M_RIGHT;
        if (p.BTN_CROSS) m |= M_OK; if (p.BTN_CIRCLE) m |= M_BACK; if (p.BTN_L1) m |= M_PREV; if (p.BTN_R1) m |= M_NEXT;
    }
    const bool was = menu_open; menu_input(m); if (menu_open && !was) since = 0;
    if (menu_open || was) swallow = true; else if (!m && !p.BTN_START && !p.BTN_SELECT) swallow = false;  // what closed it is not the game's
    if (!swallow) return;
    std::memset(&s_pad, 0, sizeof s_pad); s_pad.len = p.len; s_pad.ANA_L_H = s_pad.ANA_L_V = s_pad.ANA_R_H = s_pad.ANA_R_V = 128;
    if (!menu_open) return;
    if (since == 6) pause = !paused();
    if (pause && since >= 6 && since < 6 + PAUSES) s_pad.BTN_START = 1;
    if (since < 6 + PAUSES) since++;
}
}
// Once for every refresh
void input_field() {
    static bool begun; if (!begun) { begun = true; ps3_log("[pad] controllers: %x\n", unsigned(ioPadInit(7))); }
    static padInfo info; static padData now, real; if (ioPadGetInfo(&info)) return;
    s_taken = info.info & 1; int n = -1; for (int i = 0; i < 7; i++) if (info.status[i] & 1) { n = i; break; }
    if ((n >= 0) != s_here) { s_here = n >= 0; std::memset(&s_pad, 0, sizeof s_pad); real = s_pad; ps3_log("[pad] controller %s\n", s_here ? "here" : "gone"); }
    if (played()) { s_taken = false; settingsMenu(); return; }
    if (n < 0) return;
    if (ioPadGetData(n, &now) == 0 && now.len > 0) real = now;
    s_pad = real;
    static int owed; static bool was; const bool start = real.len > 0 && real.BTN_START;  // pressing Start is enough, it need not be held
    if (start && !was && !paused()) owed = PAUSES; was = start; if (owed > 0) { owed--; if (!real.BTN_SELECT && !menu_open) s_pad.BTN_START = 1; }
    if (s_taken) std::memset(&s_pad, 0, sizeof s_pad);
    settingsMenu();
    static bool motor; if (motor != (s_motor && !s_taken && !menu_open && set[S_RUMBLE])) { motor = !motor; padActParam a; std::memset(&a, 0, sizeof a); a.small_motor = motor; a.large_motor = motor ? 160 * set[S_RUMBLE_SIZE] / 100 : 0; ioPadSetActDirect(n, &a); }
}
#define GIVE(v) { c.gpr[3] = uint32_t(v); return false; }
// (channel, records, how many there is room for, where the result goes)
GAME_FUNCTION(0x8054B440, KPADReadEx) {
    const uint32_t channel = c.gpr[3], to = c.gpr[4], room = c.gpr[5], result = c.gpr[6];
    if (channel == 0) introduce();
    at(REMOTE_IDLE) = 0;  // or the console would dim the picture and turn the sound down after five minutes
    if (!good(channel)) { if (room) { at<uint8_t>(to + 0x5C) = NOTHING; at<uint8_t>(to + 0x5D) = 0xFF; at<uint8_t>(to + 0x5F) = 0; } if (result) at(result) = NO_REMOTE; GIVE(0) }
    if (result) at(result) = 0;
    GIVE(room ? records(to, int(room)) : 0)
}
// The ball is rolled by tilting a remote held upright, the bird flown by tilting one that points at the screen. Here the left
// stick says how far: these three functions are all through which the game reads the tilt. Only they hear of it, so that no
// push of the stick is taken for a shake. The angles are the game's, found by Faceship (crates/input/src/tilt.rs).
namespace {
void tilted(uint32_t to, bool ball) {
    static float lean[2]; static uint64_t before; const uint64_t now = ticks();
    float push[2]; stick(s_pad.ANA_L_H, s_pad.ANA_L_V, push);
    const float step = 6.0f * std::min(float(now - before) / float(TICKS), 0.25f); before = now;  // a hand takes a moment to turn a remote
    for (int i = 0; i < 2; i++) lean[i] += std::clamp(push[i] - lean[i], -step, step);
    float x, y, z;
    if (ball) {  // nothing under 5 degrees, all of it at 25, and at rest it leans 10 towards the screen
        const auto angle = [](float v) { return v == 0.0f ? 0.0f : (v < 0.0f ? -5.0f : 5.0f) + v * 20.0f; };
        const float ahead = (10.0f + angle(lean[1])) * 0.017453293f, aside = angle(lean[0]) * 0.017453293f;
        y = -cosf(ahead); z = sinf(ahead); x = tanf(aside) * -y;
        const float l = 1.0f / sqrtf(x * x + y * y + z * z); x *= l; y *= l; z *= l;
    } else {     // the nose from 49 degrees up to 37 down, 25 up is level flight
        y = -0.42f + lean[1] * (lean[1] < 0.0f ? 0.33f : 1.02f);
        const float room = sqrtf(std::max(1.0f - y * y, 0.0f)); x = std::clamp(lean[0] * 0.9f, -room, room); z = sqrtf(std::max(1.0f - x * x - y * y, 0.0f));
    }
    float* const f = &at<float>(to); f[0] = x; f[1] = y; f[2] = z;
}
}
GAME_FUNCTION(0x804407C0, SphereAccelSensor_getPadAcceleration) { tilted(c.gpr[4], true); return false; }
GAME_FUNCTION(0x804480B0, TamakoroTutorial_control) { tilted(c.gpr[3] + 156, true); return false; }  // the hand in the ball's lesson
GAME_FUNCTION(0x80029F20, getCorePadAcceleration) { tilted(c.gpr[3], false); GIVE(1) }  // the bird's flight and its lesson

GAME_FUNCTION(0x805EA0C0, WPADInit) { (void)c; return false; }
GAME_FUNCTION(0x805EA180, WPADGetStatus) GIVE(3)
GAME_FUNCTION(0x805EA190, WPADGetSensorBarPosition) GIVE(1)
GAME_FUNCTION(0x805EB240, WPADGetAccGravityUnit) { if (c.gpr[5]) for (int i = 0; i < 3; i++) at<int16_t>(c.gpr[5] + 2 * i) = 100; return false; }
GAME_FUNCTION(0x805EB350, WPADDisconnect) { (void)c; return false; }
GAME_FUNCTION(0x805EB410, WPADProbe) { const bool g = good(c.gpr[3]); if (c.gpr[4]) at(c.gpr[4]) = g ? NUNCHUK : NOTHING; GIVE(g ? 0 : -1) }
GAME_FUNCTION(0x805EB4A0, WPADSetSamplingCallback) GIVE(0)
GAME_FUNCTION(0x805EB530, WPADSetConnectCallback) GIVE(0)
GAME_FUNCTION(0x805EB5C0, WPADSetExtensionCallback) { if (c.gpr[3]) GIVE(0) const uint32_t was = s_extension; s_extension = c.gpr[4]; GIVE(was) }
GAME_FUNCTION(0x805EB620, WPADiGetStatus) GIVE(good(c.gpr[3]) ? 0 : -1)
GAME_FUNCTION(0x805EB670, WPADSetDataFormat) GIVE(good(c.gpr[3]) ? 0 : -1)
GAME_FUNCTION(0x805EB790, WPADGetInfoAsync) {
    const uint32_t channel = c.gpr[3], i = c.gpr[4], then = c.gpr[5]; const bool g = good(channel);
    if (g && i) { at(i) = 1; at(i + 4) = 0; at(i + 8) = 1; at(i + 12) = 0; at(i + 16) = 0; at(i + 20) = 0x04010000u; }  // a full battery
    answer(then, channel, g ? 0 : -1); GIVE(g ? 0 : -1)
}
GAME_FUNCTION(0x805EB9B0, WPADControlMotor) { if (c.gpr[3] == 0) s_motor = c.gpr[4] == 1; return false; }
GAME_FUNCTION(0x805EBDA0, WPADRead) { (void)c; return false; }
// The remote's own speaker: not there yet
GAME_FUNCTION(0x805EC1C0, WPADIsSpeakerEnabled) GIVE(0)
GAME_FUNCTION(0x805EC210, WPADControlSpeaker) { const bool g = good(c.gpr[3]); answer(c.gpr[5], c.gpr[3], g ? 0 : -1); GIVE(g ? 0 : -1) }
GAME_FUNCTION(0x805ED810, WPADGetSpeakerVolume) GIVE(0x59)
GAME_FUNCTION(0x805ED9E0, WPADCanSendStreamData) GIVE(0)
GAME_FUNCTION(0x805EDA70, WPADSendStreamData) GIVE(NO_REMOTE)
GAME_FUNCTION(0x805EDC80, WPADGetDpdSensitivity) GIVE(3)
GAME_FUNCTION(0x805EDCC0, WPADIsDpdEnabled) GIVE(good(c.gpr[3]))
GAME_FUNCTION(0x805EDD50, WPADControlDpd) { answer(c.gpr[5], c.gpr[3], good(c.gpr[3]) ? 0 : -1); GIVE(good(c.gpr[3]) ? 0 : -1) }
GAME_FUNCTION(0x805EF000, WPADiGetMplsStatus) GIVE(0)
GAME_FUNCTION(0x805F01E0, WPADiControlMpls) GIVE(-1)
GAME_FUNCTION(0x805F0550, WPADiGetMplsCalibration) { (void)c; return false; }
