// The sound chip's program of Super Mario Galaxy 1 and 2 (dac.cpp)
#pragma once
#include <stdint.h>
void dac_start();                        // the program begins: its first mails
enum { DAC_STAYS, DAC_RESETS, DAC_OTHER };
int dac_mail(uint32_t mail);             // what the chip does next: runs on, starts again, or gets another program
void dac_say(uint32_t mail, bool raise); // dsp.cpp: a mail for the game, and whether it is told at once
