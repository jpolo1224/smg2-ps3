// A PS3 controller as a Wii Remote with a Nunchuk. The game reads its controllers through one function of the remote's
// library, KPADReadEx, and hears of new ones through callbacks. That function is ours, and so is every function of the
// driver underneath that the game or the library calls: the driver itself is never started.
// A second controller is a remote without a Nunchuk: the Luma that helps. It joins with its first button.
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
constexpr uint32_t KPAD = 0x80750A00u, CONNECT = KPAD + 0x63C, REPEAT = KPAD + 0x5EC, NEXT = 0x688;  // the library's block of the first remote, and how far on the next one's is
constexpr uint32_t GAME = 0x807D0DA4u, REMOTE_IDLE = 0x807D6824u;
struct Step { int fields = 0; char buttons[12] = {}; int lx = 0, ly = 0, px = 0, py = 0; };
struct Player {
    uint32_t channel; int port = -1; bool here = false, joined = false, motor = false, shaking = false; padData pad = {}, real = {}; uint32_t extension = 0; int told = 0;  // 0: the game knows of no remote, 1: of the remote, 2: of what is plugged into it too
    uint32_t held = 0; float owed = 0, x = 0, y = 0, acc[3] = {0, -1, 0}, nunchuk[3] = {0, -1, 0}; int left = 0, since = 70; uint64_t time = 0; bool shook = false;
    Step steps[256] = {}; int stepCount = 0, step = 0, stepDone = 0, wait = 0;
    constexpr explicit Player(uint32_t c) : channel(c) {}
};
constinit Player s_players[2] = {Player(0), Player(1)};
Player &one = s_players[0], &two = s_players[1];
padData& s_pad = one.pad; bool s_taken;
bool good(uint32_t channel) { return channel < 2 && s_players[channel].told; }
void answer(uint32_t function, uint32_t channel, int32_t result) { if (function) kernel_call(function, channel, uint32_t(result)); }

// Is one of the buttons held that do this?
bool does(const padData& p, int act) {
    const auto is = [&](unsigned on, int button) { return on && set[button] == act; };
    return is(p.BTN_CROSS, S_CROSS) || is(p.BTN_CIRCLE, S_CIRCLE) || is(p.BTN_SQUARE, S_SQUARE) || is(p.BTN_TRIANGLE, S_TRIANGLE) || is(p.BTN_L1, S_L1) || is(p.BTN_R1, S_R1) || is(p.BTN_L2, S_L2) || is(p.BTN_R2, S_R2);
}
// Walking with the D-pad: it pushes the left stick all the way, and the stick is nothing (it may be broken) or the D-pad
void directions(padData& p) {
    if (!set[S_MOVE] || p.len <= 0) return;
    const int x = int(p.ANA_L_H & 255) - 128, y = int(p.ANA_L_V & 255) - 128, right = !!p.BTN_RIGHT - !!p.BTN_LEFT, down = !!p.BTN_DOWN - !!p.BTN_UP, far = right && down ? 90 : 127;
    p.ANA_L_H = unsigned(128 + right * far); p.ANA_L_V = unsigned(128 + down * far); const bool swapped = set[S_MOVE] == 2;
    p.BTN_LEFT = swapped && x < -70; p.BTN_RIGHT = swapped && x > 70; p.BTN_UP = swapped && y < -70; p.BTN_DOWN = swapped && y > 70;
}
uint32_t buttons(const Player& s) {
    const padData& p = s.pad; uint32_t b = 0; if (p.len <= 0) return 0;
    if (does(p, ACT_A)) b |= A; if (does(p, ACT_B)) b |= B;
    if (!s.channel) { if (does(p, ACT_Z)) b |= Z; if (does(p, ACT_C)) b |= C; }
    if (p.BTN_START) b |= PLUS; if (p.BTN_SELECT) b |= MINUS;
    if (p.BTN_UP) b |= UP; if (p.BTN_DOWN) b |= DOWN; if (p.BTN_LEFT) b |= LEFT; if (p.BTN_RIGHT) b |= RIGHT;
    return b;
}
// A round stick with a dead middle, -1 to 1
void stick(const padData& pad, unsigned x, unsigned y, float* out) {
    const float a = (int(x & 255) - 128) / 127.0f, b = (127 - int(y & 255)) / 127.0f, l = sqrtf(a * a + b * b); out[0] = out[1] = 0;
    const float dead = set[S_DEAD] / 100.0f; if (pad.len <= 0 || l < dead) return;
    const float k = std::min((l - dead) / (0.92f - dead), 1.0f) / l; out[0] = a * k; out[1] = b * k;
}

// ---- the library's records, 240 bytes each: 200 of them a second
constexpr float SAMPLES = 200.0f; constexpr int SHAKE = 20, SHAKE_AGAIN = 70;
bool repeats(uint32_t channel, uint32_t held, uint32_t pressed, uint32_t released, int n) {  // as the library counts them, in its own block
    uint16_t* const r = &at<uint16_t>(REPEAT + NEXT * channel); uint16_t &count = r[0], &next = r[1]; const uint16_t delay = r[2], pulse = r[3];
    if (pressed | released) { count = 0; next = delay; return pressed && pulse; }
    if (!held) return false;
    count = uint16_t(count + n); if (count >= 40000) count = uint16_t(count - 40000);
    if (count < next) return false;
    next = uint16_t(next + pulse); if (count >= 20000) { count = uint16_t(count - 20000); next = uint16_t(next - 20000); }
    return true;
}
float apart(const float* a, const float* b) { const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }
float size(const float* a) { return sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }
int records(Player& s, uint32_t to, int most) {  // the newest first
    const uint64_t now = ticks(); const float dt = s.time ? std::min(float(now - s.time) / float(TICKS), 0.1f) : 0.0f; s.time = now;
    s.owed += dt * SAMPLES; const int n = std::min({std::max(int(s.owed), 1), most, 16}); s.owed = std::clamp(s.owed - n, -1.0f, 1.0f);
    const padData& pad = s.pad; uint32_t held = buttons(s); const uint32_t pressed = held & ~s.held, released = s.held & ~held; s.held = held;
    if (repeats(s.channel, held, pressed, released, n)) held |= REPEATS;
    float move[2], point[2]; stick(pad, pad.ANA_L_H, pad.ANA_L_V, move); stick(pad, pad.ANA_R_H, pad.ANA_R_V, point);
    // the right stick moves the pointer, slowly near its middle; pressing it puts the pointer back there
    if (set[S_POINTER_TURNED]) point[1] = -point[1];
    const float speed = (0.5f + 1.7f * sqrtf(point[0] * point[0] + point[1] * point[1])) * float(set[S_POINTER]) / 100.0f, x0 = s.x, y0 = s.y;
    s.x = std::clamp(s.x + point[0] * speed * dt, -1.0f, 1.0f); s.y = std::clamp(s.y - point[1] * speed * dt, -1.0f, 1.0f);
    const bool centre = pad.len > 0 && pad.BTN_R3; if (centre) s.x = s.y = 0;
    const bool shake = pad.len > 0 && does(pad, ACT_SHAKE); if (shake && !s.shook) s.since = std::max(s.since, SHAKE_AGAIN - n);
    s.shook = shake; float px = x0, py = y0;
    for (int i = 0; i < n; i++) {
        const uint32_t r = to + 240 * (n - 1 - i); std::memset(ram(r), 0, 240); float* const f = &at<float>(r);
        if (s.since < 1000) s.since++;
        if (shake && !s.left && s.since >= SHAKE_AGAIN) { s.left = SHAKE; s.since = 0; }
        const bool on = s.left > 0; if (on) s.left--;
        const float acc[3] = {on ? 1.5f : 0.0f, -1.0f, 0.0f}, nun[3] = {on ? 2.1f : 0.0f, on ? 0.0f : -1.0f, 0.0f}, t = float(i + 1) / n, x = x0 + (s.x - x0) * t, y = y0 + (s.y - y0) * t;
        at(r) = held; at(r + 4) = pressed; at(r + 8) = released;
        for (int k = 0; k < 3; k++) f[3 + k] = acc[k];
        f[6] = size(acc); f[7] = apart(acc, s.acc); f[8] = x; f[9] = y; f[10] = x - px; f[11] = y - py; f[12] = sqrtf((x - px) * (x - px) + (y - py) * (y - py));
        f[13] = 1.0f; f[18] = 1.5f; f[21] = 1.0f;  // held level, this far from the screen
        at<uint8_t>(r + 0x5E) = 2; at<uint8_t>(r + 0x5F) = s.channel ? 2 : 5;
        if (!s.channel) { at<uint8_t>(r + 0x5C) = NUNCHUK; for (int k = 0; k < 3; k++) f[26 + k] = nun[k]; f[24] = move[0]; f[25] = move[1]; f[29] = size(nun); f[30] = apart(nun, s.nunchuk); }
        std::memcpy(s.acc, acc, 12); std::memcpy(s.nunchuk, nun, 12); px = x; py = y;
    }
    return n;
}
// The game's objects for controllers have to exist before it hears of one
void introduce() {
    const auto follow = [](uint32_t p, uint32_t o) { return inRam(p, o + 4) ? at(p + o) : 0; };
    if (one.told == 0 && one.here && at(CONNECT) && follow(follow(at(GAME), 0x20), 0x24)) { one.told = 1; answer(at(CONNECT), 0, 0); ps3_log("[pad] the game hears of a remote\n"); }
    else if (one.told == 1 && one.extension) { one.told = 2; answer(one.extension, 0, NUNCHUK); }
    if (one.told < 2 || !at(CONNECT + NEXT)) return;
    if (two.told == 0 && two.joined) { two.told = 1; two.x = two.y = 0; answer(at(CONNECT + NEXT), 1, 0); ps3_log("[pad] the game hears of a second remote\n"); }
    else if (two.told && !two.joined) { two.told = 0; two.motor = false; answer(at(CONNECT + NEXT), 1, -1); ps3_log("[pad] the second remote is gone\n"); }
}
// debug/pad.txt: what is pressed, for tests nobody plays: lines of "refreshes buttons leftX leftY pointerX pointerY", the
// buttons letters (X O S T cross, circle, square, triangle, L R 1, + - start and select, u d l r, or . for none), the stick
// -100 to 100 with up positive, the pointer -100 to 100 with down positive or 999 to leave it. It is removed when read.
// debug/pad2.txt is the same for the second player.
bool played(Player& s) {
    const char* const file = s.channel ? "/dev_hdd0/game/" PS3_ID "/USRDIR/debug/pad2.txt" : "/dev_hdd0/game/" PS3_ID "/USRDIR/debug/pad.txt"; static int asks = -1; struct stat st;
    if (asks < 0) asks = !stat("/dev_hdd0/game/" PS3_ID "/USRDIR/debug", &st);
    if (!asks) return false;
    if (s.step >= s.stepCount) {
        if (++s.wait < 15) return false;
        s.wait = 0; FILE* f = std::fopen(file, "r"); if (!f) return false;
        s.stepCount = s.step = s.stepDone = 0; Step p;
        while (s.stepCount < 256 && std::fscanf(f, "%d %11s %d %d %d %d", &p.fields, p.buttons, &p.lx, &p.ly, &p.px, &p.py) == 6) s.steps[s.stepCount++] = p;
        std::fclose(f); std::remove(file); ps3_log("[pad] %d steps to play\n", s.stepCount); if (!s.stepCount) return false;
    }
    const Step& p = s.steps[s.step]; std::memset(&s.pad, 0, sizeof s.pad); s.pad.len = 24; const auto has = [&](char c) { return std::strchr(p.buttons, c) != nullptr; };
    s.pad.BTN_CROSS = has('X'); s.pad.BTN_CIRCLE = has('O'); s.pad.BTN_SQUARE = has('S'); s.pad.BTN_TRIANGLE = has('T'); s.pad.BTN_L1 = has('L'); s.pad.BTN_R1 = has('R');
    s.pad.BTN_START = has('+'); s.pad.BTN_SELECT = has('-'); s.pad.BTN_UP = has('u'); s.pad.BTN_DOWN = has('d'); s.pad.BTN_LEFT = has('l'); s.pad.BTN_RIGHT = has('r');
    s.pad.ANA_L_H = unsigned(128 + p.lx * 127 / 100); s.pad.ANA_L_V = unsigned(127 - p.ly * 127 / 100); s.pad.ANA_R_H = s.pad.ANA_R_V = 128;
    if (p.px != 999) { s.x = p.px / 100.0f; s.y = p.py / 100.0f; }
    if (++s.stepDone >= p.fields) { s.step++; s.stepDone = 0; if (s.step == s.stepCount) ps3_log("[pad] played\n"); }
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
    static padInfo info; static padData now; if (ioPadGetInfo(&info)) return;
    s_taken = info.info & 1;
    for (Player& s : s_players) {  // each keeps the controller they have; the first one without gets the next that is free
        if (s.port >= 0 && !(info.status[s.port] & 1)) s.port = -1;
        for (int i = 0; i < 7 && s.port < 0; i++) if ((info.status[i] & 1) && i != one.port && i != two.port) s.port = i;
        if ((s.port >= 0) != s.here) {
            s.here = s.port >= 0; std::memset(&s.pad, 0, sizeof s.pad); s.real = s.pad; s.shaking = false; if (!s.here) s.joined = false;
            ps3_log("[pad] controller %u %s\n", unsigned(s.channel + 1), s.here ? "here" : "gone");
        }
        if (s.here && ioPadGetData(s.port, &now) == 0 && now.len > 0) s.real = now;
    }
    two.pad = two.real; if (played(two)) two.joined = true;
    if (two.pad.len > 0 && (buttons(two) || does(two.pad, ACT_SHAKE))) two.joined = true;
    if (played(one)) { s_taken = false; directions(one.pad); }
    else if (one.here) {
        one.pad = one.real; directions(one.pad); const padData& real = one.real;
        static int owed; static bool was; const bool start = real.len > 0 && real.BTN_START;  // pressing Start is enough, it need not be held
        if (start && !was && !paused()) owed = PAUSES; was = start; if (owed > 0) { owed--; if (!real.BTN_SELECT && !menu_open) s_pad.BTN_START = 1; }
        if (s_taken) std::memset(&s_pad, 0, sizeof s_pad);
    }
    settingsMenu();
    if (s_taken || menu_open) std::memset(&two.pad, 0, sizeof two.pad);
    for (Player& s : s_players) if (s.here && s.shaking != (s.motor && !s_taken && !menu_open && set[S_RUMBLE])) {
        s.shaking = !s.shaking; padActParam a; std::memset(&a, 0, sizeof a); a.small_motor = s.shaking; a.large_motor = s.shaking ? 160 * set[S_RUMBLE_SIZE] / 100 : 0; ioPadSetActDirect(s.port, &a);
    }
}
#define GIVE(v) { c.gpr[3] = uint32_t(v); return false; }
// (channel, records, how many there is room for, where the result goes)
GAME_FUNCTION(0x8054B440, KPADReadEx) {
    const uint32_t channel = c.gpr[3], to = c.gpr[4], room = c.gpr[5], result = c.gpr[6];
    if (channel == 0) introduce();
    at(REMOTE_IDLE) = 0;  // or the console would dim the picture and turn the sound down after five minutes
    if (!good(channel)) { if (room) { at<uint8_t>(to + 0x5C) = NOTHING; at<uint8_t>(to + 0x5D) = 0xFF; at<uint8_t>(to + 0x5F) = 0; } if (result) at(result) = NO_REMOTE; GIVE(0) }
    if (result) at(result) = 0;
    GIVE(room ? records(s_players[channel], to, int(room)) : 0)
}
// The ball is rolled by tilting a remote held upright, the bird flown by tilting one that points at the screen. Here the left
// stick says how far: these three functions are all through which the game reads the tilt. Only they hear of it, so that no
// push of the stick is taken for a shake. The angles are the game's, found by Faceship (crates/input/src/tilt.rs).
namespace {
void tilted(uint32_t to, bool ball) {
    static float lean[2]; static uint64_t before; const uint64_t now = ticks();
    float push[2]; stick(s_pad, s_pad.ANA_L_H, s_pad.ANA_L_V, push);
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
GAME_FUNCTION(0x80029F20, getCorePadAcceleration) { if (c.gpr[4]) { float* const f = &at<float>(c.gpr[3]); f[0] = f[2] = 0; f[1] = -1; GIVE(1) } tilted(c.gpr[3], false); GIVE(1) }  // the bird's flight and its lesson

GAME_FUNCTION(0x805EA0C0, WPADInit) { (void)c; return false; }
GAME_FUNCTION(0x805EA180, WPADGetStatus) GIVE(3)
GAME_FUNCTION(0x805EA190, WPADGetSensorBarPosition) GIVE(1)
GAME_FUNCTION(0x805EB240, WPADGetAccGravityUnit) { if (c.gpr[5]) for (int i = 0; i < 3; i++) at<int16_t>(c.gpr[5] + 2 * i) = 100; return false; }
GAME_FUNCTION(0x805EB350, WPADDisconnect) { (void)c; return false; }
GAME_FUNCTION(0x805EB410, WPADProbe) { const bool g = good(c.gpr[3]); if (c.gpr[4]) at(c.gpr[4]) = !g ? NOTHING : c.gpr[3] ? 0 : NUNCHUK; GIVE(g ? 0 : -1) }
GAME_FUNCTION(0x805EB4A0, WPADSetSamplingCallback) GIVE(0)
GAME_FUNCTION(0x805EB530, WPADSetConnectCallback) GIVE(0)
GAME_FUNCTION(0x805EB5C0, WPADSetExtensionCallback) { if (c.gpr[3] > 1) GIVE(0) uint32_t& now = s_players[c.gpr[3]].extension; const uint32_t was = now; now = c.gpr[4]; GIVE(was) }
GAME_FUNCTION(0x805EB620, WPADiGetStatus) GIVE(good(c.gpr[3]) ? 0 : -1)
GAME_FUNCTION(0x805EB670, WPADSetDataFormat) GIVE(good(c.gpr[3]) ? 0 : -1)
GAME_FUNCTION(0x805EB790, WPADGetInfoAsync) {
    const uint32_t channel = c.gpr[3], i = c.gpr[4], then = c.gpr[5]; const bool g = good(channel);
    if (g && i) { at(i) = 1; at(i + 4) = 0; at(i + 8) = !channel; at(i + 12) = 0; at(i + 16) = 0; at(i + 20) = channel ? 0x04020000u : 0x04010000u; }  // a full battery
    answer(then, channel, g ? 0 : -1); GIVE(g ? 0 : -1)
}
GAME_FUNCTION(0x805EB9B0, WPADControlMotor) { if (c.gpr[3] < 2) s_players[c.gpr[3]].motor = c.gpr[4] == 1; return false; }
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
