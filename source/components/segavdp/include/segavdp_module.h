// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      segavdp_module.h
//      Purpose :   Sega's video chips : the Genesis's (315-5313), and the Master System's (315-5124 and 315-5246).
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Each is in two halves. The ports (vdp_ports.c, vdp_sms.c) are with the processor : registers, memory, DMA,
//      interrupts, the counters. The drawing (vdp_draw.c, vdp_draw4.c) has a copy of the chip's memory and registers,
//      and is told all that is written to them by a list of commands, in order, with "draw line 5" among them. So it
//      can be on the other core, and be behind, and nothing need be locked.
//
//      Time is in cycles of the console's crystal (53.69MHz), as a 32 bit count that goes round.
//

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define VDP_LINE_CLOCKS     (3420)                                                  // The crystal's, in a line
#define VDP_DRAW_AT         (741)                                                   // From where the line counter changes to the start of the picture
#define VDP_LINE_BYTES      (320)                                                   // The most in a line
#define VDP_COLOURS         (192)                                                   // 64, then in shadow, then highlighted
#define VDP_VRAM_WORDS      (32768)

// *******************************************************************************************
//
//                                      The Genesis's ports
//
// *******************************************************************************************

typedef struct {
    uint16_t *vram;                                                                 // Words, as the processor has them
    uint16_t cram[64],vsram[64];                                                    // (40 of the last are there)
    uint8_t reg[32];
    uint32_t address;
    uint8_t code;
    bool half;                                                                      // The first half of a command has come
    bool fillWaits;                                                                 // A fill is waiting for what to fill with
    bool isPAL,isOdd;                                                               // Odd : the second field, when interlaced
    bool vPending,hPending,xPending;                                                // Interrupts : the last is the light gun's
    bool vFlag;                                                                     // The status's
    volatile uint8_t spriteFlags;                                                   // $40 too many, $20 two touched : from the drawing
    bool lineWaits;                                                                 // The line has begun, and not been drawn
    uint64_t lateScrolls;                                                           // Which vertical scrolls are for the next
    int hCount;                                                                     // Lines to the next H interrupt
    int line;                                                                       // The line now
    uint32_t lineTime;                                                              // and when it began
    uint32_t fifoDone;                                                              // When what is waiting will all have been written
    uint32_t busyUntil;                                                             // A fill or copy
    bool isBusy;
    uint16_t latched;                                                               // The counters, when latched
    bool isHeld;                                                                    // They are, until this line ends
    uint16_t buffer;                                                                // The last word written
} VDPSTATE;

extern VDPSTATE vdp;

bool VDPInitialise(uint16_t *vram);                                                 // Its memory, VDP_VRAM_WORDS
void VDPReset(bool isPAL,uint32_t now);
void VDPWriteData(uint16_t d,uint32_t now);
void VDPWriteControl(uint16_t d,uint32_t now);
uint16_t VDPReadData(uint32_t now);
uint16_t VDPReadStatus(uint32_t now);
uint16_t VDPReadCounters(uint32_t now);
void VDPStartLine(int line,uint32_t now);                                           // The line counter changes
void VDPVerticalFlag(void);                                                         // The picture has ended,
void VDPVerticalInterrupt(void);                                                    // A little into the first line after the picture
void VDPStartFrame(bool draw);                                                      // Before line 0
void VDPDrawLine(int line);                                                         // Ask for a line
void VDPLatchCounters(uint32_t now);                                                // The light gun's input
void VDPSeeLight(uint32_t now,int counters);                                        // It is : that keeps them, and may interrupt. -1, or what they say for the rest of this line
int VDPInterruptLevel(void);                                                        // 0, 2, 4 or 6
void VDPAcknowledge(void);
int VDPActiveLines(void);                                                           // 224 or 240
int VDPTotalLines(void);                                                            // 262 or 313
void VDPPokeVRAM(uint32_t a,uint8_t d);                                             // For the debugger and tests
static inline uint8_t VDPPeekVRAM(uint32_t a) { return ((const uint8_t *)vdp.vram)[(a & 0xFFFF) ^ 1]; }

//
//      The machine has these :
//
uint16_t VDPBusRead(uint32_t address);                                              // For DMA
void VDPBusWait(uint32_t clocks);                                                   // The processor waits
void VDPInterruptEnabled(void);                                                     // The same, because of what the 68000 has just written
void VDPInterruptChanged(void);                                                     // VDPInterruptLevel() may have

// *******************************************************************************************
//
//                                  The Master System's ports
//
// *******************************************************************************************

typedef struct {
    uint8_t cram[64];                                                               // 32, or on a Game Gear 32 of 12 bits
    uint8_t reg[16];
    uint16_t address;
    uint8_t code,first,buffer,cramLow;
    bool half;
    bool isPAL,isGameGear;
    bool canBeTall;                                                                 // The second sort of chip : 224 and 240 lines
    uint8_t status;                                                                 // $80 the picture has ended, $40 too many sprites, $20 two touched
    bool linePending;
    int lineCount;
    int line;
    uint8_t vScroll;                                                                // As it was at the frame's start
    uint32_t lineTime;                                                              // When it began (the machine sets it)
    bool hasEnded;                                                                  // The status has said already that the picture has
} SMSVDPSTATE;

extern SMSVDPSTATE smsvdp;                                                          // Its memory is the start of vdp.vram

void SVDReset(bool isPAL,bool isGameGear,bool canBeTall);
void SVDWriteData(uint8_t d);
void SVDWriteControl(uint8_t d);
uint8_t SVDReadData(void);
uint8_t SVDReadStatus(uint32_t now);                                                // now is when the chip is read
uint8_t SVDReadLine(void);                                                          // The V counter
void SVDStartLine(int line);
void SVDStartFrame(bool draw);
void SVDDrawLine(int line);
bool SVDInterrupt(void);
int SVDActiveLines(void);
int SVDTotalLines(void);
void SVDInterruptChanged(void);                                                     // The machine has this.

// *******************************************************************************************
//
//                                          The drawing
//
// *******************************************************************************************

//
//      A command is a word, some with more after it. With the top bit off it is a word for the chip's memory :
//      its address / 2 in bits 16-30, and what to write.
//
#define VDC_SKIP        (0x80000000)                                                // Miss out this many words
#define VDC_REGISTER    (0x90000000)                                                // Number << 8, value
#define VDC_CRAM        (0xA0000000)                                                // Number << 16, value
#define VDC_VSRAM       (0xB0000000)
#define VDC_BLOCK       (0xC0000000)                                                // Address / 2, and count << 16 (even, up to 4094) : that many words
#define VDC_LINE        (0xD0000000)                                                // Draw this line. Bit 9 : the odd field
#define VDC_FILL        (0xE0000000)                                                // Address, then count | step << 16 | byte << 24 (0 is 65536)
#define VDC_FRAME       (0xF0000000)                                                // A frame begins : VDF_ bits, and lines << 8
#define VDC_TYPE        (0xF0000000)

#define VDF_DRAW        (1)                                                         // It is to be drawn
#define VDF_SMS         (2)                                                         // As the Master System's
#define VDF_GAMEGEAR    (4)
#define VDF_RESET       (8)                                                         // Forget everything
#define VDF_INTERLACED  (16)                                                        // Twice the lines

bool VDPDrawInitialise(uint16_t *vram);                                             // Its own copy
int VDPDrawCommands(const uint32_t *command,int count);                             // Do some of them : how many words
//
//      The machine has these :
//
uint32_t *VDPReserve(int words);                                                    // Room for commands, all together
void VDPCommit(int words);                                                          // They are there
void VDPShowFrame(int flags,int lines);                                             // One begins
void VDPShowLine(int line,uint8_t *pixels,int width,const uint32_t *colours,uint32_t version); // A line : colour numbers, $RRGGBB for each, and
                                                                                    // a number that changes when they do. 4 bytes more may be used.
void VDPSpriteFlags(uint8_t flags);                                                 // $40, $20 : now, or some lines late
