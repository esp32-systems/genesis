// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      ym2612_module.h
//      Purpose :   The YM2612 (OPN2) FM sound chip.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It is in two parts, which can be on different cores : what the processor reads (the timers, and whether it is
//      busy), and the sound, which is given what was written.
//

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define YM2612_DIVIDE       (1008)                                                  // The crystal's cycles in a sample, so 53267Hz
#define YM2612_CSM          (0x200)                                                 // Not a register : timer A starts channel 3's notes

//
//      What the processor sees. now is in the crystal's cycles, and goes round.
//
typedef struct {
    uint8_t mode;                                                                   // Register $27
    uint8_t address[2];                                                             // The register chosen, in each half
    uint16_t a;                                                                     // Timer A's 10 bits
    uint8_t b,flags;                                                                // Timer B's 8 ; $01 A has ended, $02 B has
    uint32_t aEnds,bEnds;
    uint32_t busyUntil;
    bool isBusy;
} YM2612TIMERS;

void YM2612TimersReset(YM2612TIMERS *t);
void YM2612TimersWrite(YM2612TIMERS *t,int reg,uint8_t d,uint32_t now);             // Any register : it says it is busy for a while
uint8_t YM2612Status(YM2612TIMERS *t,uint32_t now);
bool YM2612TimersRun(YM2612TIMERS *t,uint32_t now);                                 // Now and then. true : send YM2612_CSM to the sound

//
//      The sound
//
void YM2612Reset(void);
void YM2612Write(int reg,uint8_t d);                                                // $100 more for the second half's
void YM2612Render(int32_t *stereo,int samples,const int16_t *dac);                  // Adds to left and right. A channel is up to +-8191. dac, if not
                                                                                    // NULL, has the DAC's level (0-255) for each sample, or -1 for off
bool YM2612DACIsOn(void);
