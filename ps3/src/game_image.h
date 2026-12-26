// The game's code files as the Wii has them in memory: main.dol from the player's disc.
// The same code runs on the PS3 and in the tools on a computer.
#pragma once
#include <cstdint>
#include <cstddef>

namespace game {
constexpr uint32_t MEM1 = 0x80000000u, IMAGE_END = 0x80800000u;  // everything the files fill lies in this range

struct Range { uint32_t from, to; };
// USA, revision 0
constexpr uint32_t ENTRY = 0x80004050u, SDA = 0x807D7320u, SDA2 = 0x807DECA0u;
// What r13 holds on the PS3. The game's own value leaves no free place in its reach for what our code and the game's share
// (tools/lift/lift.h), so ours is this much further on, and every use of r13 is moved back by as much.
constexpr uint32_t R13 = 0x807DBF00u;
// what the start code copies and clears: a table that lies among the code, and has to stay as it is
constexpr Range START_TABLE = {0x80006678u, 0x80006720u};
// The Wii's processor can turn part of its cache into 16 KB of memory at 0xE0000000. This game only turns it off.
constexpr uint32_t LOCKED_CACHE = 0x93FF0000u, WII_LOCKED_CACHE = 0xE0000000u;
constexpr Range LOCKED_CACHE_USERS[] = {{0, 0}};
// The game wipes the unused part of its main stack when it sets up threads. The shared block lies at the bottom of that
// stack, so the stack ends above it: the place that makes the address, and the new end.
constexpr uint32_t STACK_END_AT = 0x805BC5BCu, STACK_END = 0x807E3F00u, WII_STACK_END = 0x807E3188u;
// Runs a function with the processor's address translation off, only to set that translation up: it returns at once.
constexpr uint32_t REAL_MODE = 0x805BAAB0u;

// Functions of the game's that run as they are unless something waits for the game (the shared block's PEND): then ours is
// called instead (kernel.cpp).
constexpr uint32_t SOFT[] = {0x805B99F0u, 0x805B9A10u};
// Small functions that ours in fast.cpp stand in for, in their order: a copy, a fill, lines of zeros, and the four that write
// lines of the cache back; the product of two matrices, the matrix that turns back, a turn as a matrix, a product with four
// rows, one matrix times many, the matrix for directions
constexpr uint32_t FAST[] = {0x800043C4u, 0x80004660u, 0x805B5500u, 0x805B5440u, 0x805B5470u, 0x805B54A0u, 0x805B54D0u,
    0x805C7D70u, 0x805C7E40u, 0x805C8310u, 0x8051B150u, 0x8051B280u, 0x8051AB30u};
// What throws lines of the cache away: the PS3's caches agree with memory by themselves
constexpr uint32_t CACHE[] = {0x805B5410u};
constexpr uint32_t ROOT = 0x8063DDF4u;  // a square root bit by bit, rounded as the PS3's own instruction does it
// Places that our code enters: the idle loop, and the handlers for interrupts and the clock
constexpr uint32_t INSIDE[] = {0x805BCCB0u, 0x805BCCBCu, 0x805B9EA0u, 0x805B4670u, 0x805BCD90u};

// Loops that wait for an interrupt to change something, without a call to the system: each turn passes through our code
// first (kernel.cpp: Waiting), where interrupts are taken.
constexpr uint32_t WAITS[] = {0x804BE06Cu, 0x8006026Cu, 0x8045160Cu, 0x804517B4u, 0x805B3A78u, 0x805BB3A4u, 0x80510714u, 0x80510944u, 0x80512D9Cu, 0x805929D8u, 0x80592B78u, 0x80592D30u, 0x805B7000u, 0x805B7090u, 0x805B7120u, 0x805B7290u, 0x805B7310u, 0x805B7548u, 0x805B7618u, 0x805B7888u, 0x805B8574u, 0x805B8A88u, 0x805B8C90u, 0x805BB2B8u, 0x805D65C8u, 0x805D6AF0u, 0x805D7B00u, 0x805D7B40u, 0x805D7BB0u, 0x805D7BF0u, 0x80603674u};
constexpr uint32_t PICTURE_BEGINS = 0x804BE088u;  // behind the wait for the refresh (tools/lift: LIFT_TRACE)
constexpr uint32_t WAIT_SKIP = 16;  // bytes of ours in front of the loop's own first instruction

// Where the game walks along a list, the next things in it are asked for ahead of time: a PS3 waits some 450 steps for a line
// of 128 bytes that is in none of its caches, and a Wii's lists of objects are ten times as large as those caches
// (tools/cache.cpp says where it waits). Before the instruction at `at`: the word at reg + index + offset is an address (when
// `follow`), and the lines at that + near and that + far are asked for (far 0: only the one). It may be any number: asking
// for a line that does not exist does nothing. The word itself has to lie in memory.
struct Ahead { uint32_t at; uint8_t reg, index; int16_t offset; bool follow; int16_t near, far; };
constexpr Ahead AHEAD[] = {
    {0x80339D94u, 30, 0, 16, true, 0, 128},   // every object's step: the fourth one from here
    {0x8033AB08u, 3, 0, 256, false, 0, 0},    // the scenes' requests, 12 bytes each
    {0x8053CBACu, 28, 0, 0, true, 0, 128},    // a model's shapes, one way round
    {0x8053CC10u, 27, 0, 4, true, 0, 128},    // and the other
    {0x8053C6E4u, 26, 0, 4, true, 0, 128},    // a material's shapes when a model is put on the list to draw
    {0x80542528u, 30, 0, 12, true, 0, 0}, {0x8054271Cu, 31, 0, 12, true, 0, 0},   // models of a kind
    {0x80233CA4u, 31, 0, 12, true, 36, 0},    // who may be hidden behind what
    {0x802345F0u, 31, 0, 20, true, 40, 0},    // looking for somebody by name
    {0x8022FAF0u, 3, 31, 12, true, 0, 0},     // near or far from the camera
    {0x804AF0F4u, 3, 31, 8, true, 0, 0},      // models drawn many at a time
    {0x804CB3CCu, 5, 0, 384, false, 0, 0},    // a table's rows, 24 bytes each
    {0x8023053Cu, 6, 5, -16, true, 0, 0},
    {0x8014E128u, 31, 0, 16, true, 274, 0},   // a kind of model with all those that share it
    {0x8053C728u, 26, 0, 4, true, 0, 128}, {0x8053CE9Cu, 28, 0, 0, true, 0, 128}, {0x8053CF00u, 27, 0, 4, true, 0, 128},   // shapes one can see through
    {0x804AF6A8u, 3, 31, 8, true, 0, 0},
    {0x805A76D4u, 31, 0, 0, true, 0, 183},    // what is written and drawn on the screen
};

struct Image {
    uint8_t* mem;          // stands for MEM1
    Range code[8]; int codes = 0;
    Range bss[8]; int bsses = 0;
    // called for every word a module's relocations fill with an address
    void (*pointer)(void* user, uint32_t at, uint32_t value) = nullptr; void* user = nullptr;
    const char* error = nullptr;
};
inline uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
inline uint32_t be16(const uint8_t* p) { return uint32_t(p[0]) << 8 | p[1]; }
inline void put32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
inline void put16(uint8_t* p, uint32_t v) { p[0] = v >> 8; p[1] = v; }

bool load_dol(Image& im, const uint8_t* dol, size_t n);
}
