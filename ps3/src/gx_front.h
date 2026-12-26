#pragma once
#include <cstdint>
void ps3_drain_fifo();
namespace gx {
void start();                                 // after the game's memory is there
void feed(const uint8_t* bytes, uint32_t n);  // graphics commands from the game
void flush();
bool owns(uint32_t address);                  // registers of the graphics hardware
uint32_t read(uint32_t address, uint32_t size);
void write(uint32_t address, uint32_t value, uint32_t size);
uint32_t causes();                            // what the chip asks attention for, as in the Wii's PI_INTSR
}
