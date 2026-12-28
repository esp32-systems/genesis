// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      genesis_module.h
//      Purpose :   The Genesis and the Master System : everything but the chips.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Time is in cycles of the console's crystal, "clocks" : 53.69MHz. The 68000 has one in 7, the Z80 one in 15,
//      and a line is 3420. It is a 32 bit count, which goes round every 80 seconds, so times are compared by subtracting.
//

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "common_module.h"
#include "storage_module.h"

#define MCH_CLOCK_NTSC      (53693175)
#define MCH_CLOCK_PAL       (53203424)
#define MCH_CLOCKS_68000    (7)
#define MCH_CLOCKS_Z80      (15)
#define MCH_MAX_SPEED       (16)

#define MCH_ALLOCATE_FAST   (true)                                                  // MCHAllocate() : in internal RAM, if there is room
void *MCHAllocate(uint32_t size,bool isFast);                                       // Cleared. NULL if it can't be

// *******************************************************************************************
//
//                              The machine (gen_machine.c, gen_run.c)
//
// *******************************************************************************************

typedef enum { MACHINE_GENESIS,MACHINE_SMS,MACHINE_GAMEGEAR } MACHINE;
typedef enum { REGION_AUTO,REGION_USA,REGION_EUROPE,REGION_JAPAN,REGIONS } REGION;

typedef struct {
    MACHINE machine;                                                                // What it is now
    bool isPAL,isForeign;                                                           // Its region : foreign is not Japanese
    volatile uint32_t time;                                                         // Where the processor being run began
    int each;                                                                       // The clocks in a 68000 cycle, * 16
    bool isStarted;
} MCHSTATE;
extern MCHSTATE mch;

bool MCHInitialise(void);
bool MCHHasCartridge(void);
bool MCHDebuggerIsShowing(void);
void MCHDebuggerIdle(void (*function)(void));                                       // Called while it is stopped
void MCHDebuggerStart(void);                                                        // Start stopped, in it
void MCHReset(void);                                                                // Off and on, with the cartridge that is in
void MCHRunFrame(bool draw);
uint8_t MCHPeek(uint32_t a);                                                        // The main processor's memory, with nothing changed by it
void MCHPoke(uint32_t a,uint8_t d);
uint8_t MCHPeekZ80(uint32_t a);
void MCHPokeZ80(uint32_t a,uint8_t d);
int MCHGetRegion(void);
void MCHSetRegion(int region);                                                      // What is wanted. When it is next restarted
int MCHGetFM(void);
void MCHSetFM(int on);                                                              // The Master System's FM sound
const char *MCHName(void);
int MCHFrameTime(void);                                                             // Microseconds
int64_t MCHClock(void);                                                             // Since the start
int MCHClockRate(void);
void MCHPauseButton(void);                                                          // The Master System's

typedef struct {
    uint64_t cycles;                                                                // The main processor's
    uint64_t busy;                                                                  // Microseconds
    uint32_t frames,drawn;
    int outOfStep;                                                                  // With the display, in microseconds ; -1 it isn't tried
} MCHSTATISTICS;
MCHSTATISTICS *MCHGetStatistics(void);
bool MCHUpdate(void);                                                               // Run a frame, if it is time. All the time
void MCHSetSpeed(int times);                                                        // 0 is flat out
int MCHGetSpeed(void);
void MCHPause(bool on);
bool MCHIsPaused(void);
void MCHRunFrames(uint32_t frames);
uint32_t MCHFramesLeft(void);
void MCHDrawNextFrame(void);
void MCHSetTurbo(int on);                                                           // The 68000 as fast as there is time for
int MCHGetTurbo(void);
void MCHAdjustTurbo(int taken,int most);

// *******************************************************************************************
//
//                                  Cartridges (gen_cart.c)
//
// *******************************************************************************************

#define CART_MOST           (8 * 1024 * 1024)

typedef enum { MAPPER_SEGA,MAPPER_CODEMASTERS,MAPPER_KOREAN,MAPPER_KOREAN_8K,MAPPER_JANGGUN,MAPPER_4PAK,MAPPER_NONE } MAPPER;

typedef struct {
    MACHINE machine;                                                                // What it is for
    uint8_t *rom;                                                                   // A Genesis's are words, as this processor has them : byte a is at
    uint32_t size;                                                                  // a ^ 1. The rest isn't changed.
    char title[52];                                                                 // A Genesis's header has one
    char serial[15];
    int region;                                                                     // REGION_, what it says it is for
    MAPPER mapper;                                                                  // A Master System's
    uint32_t crc;
    bool noFM;                                                                      // It goes wrong if there is FM sound
} CART;
extern CART cart;

bool CARInsert(const char *name);                                                   // On the storage. "" takes it out
const char *CARProblem(void);                                                        // Why it can't be used
bool CARInitialise(void);
bool CARInsertData(const char *name,const uint8_t *data,uint32_t size);
const char *CARWhere(void);                                                         // The file, or ""
bool CARIsCartridge(const char *name);                                              // By its name

// *******************************************************************************************
//
//                              What a cartridge keeps (gen_save.c)
//
// *******************************************************************************************

typedef struct {
    bool isThere;                                                                   // It has RAM
    uint32_t start,end;                                                             // Where. (The Genesis's)
    int bytes;                                                                      // 0 both of each word, 1 only the odd, 2 only the even
    uint8_t *data;                                                                  // 64K : byte a is at a & $FFFF
    bool isEEPROM;
    uint32_t inAt,outAt,clockAt;                                                    // The EEPROM's wires : where, and which bit
    uint8_t inBit,outBit,clockBit;
    bool hasChanged;
} SAVED;
extern SAVED saved;

bool SAVInitialise(void);
void SAVSetRAM(uint32_t size);                                                      // A Master System's cartridge has switched it on
void SAVFind(void);                                                                 // Look at the cartridge, and read what was kept
void SAVUpdate(void);                                                               // Each frame : it is written when it has stopped changing
void SAVNow(void);                                                                  // Write it, if it has changed
void SAVWriteEEPROM(uint32_t a,uint8_t d);
bool SAVReadEEPROM(uint32_t a,uint8_t *d);                                          // false : it isn't at this address

// *******************************************************************************************
//
//                          The Genesis's memory (gen_memory.c, gen_z80.c)
//
// *******************************************************************************************

#define MEM_BYTE(p,a)       (((uint8_t *)(p))[(a) ^ 1])
#define MEM_WORD(p,a)       (*(uint16_t *)((uint8_t *)(p) + (a)))

bool MEMInitialise(void);
void MEMReset(void);
uint32_t MEMNow(void);                                                              // While the 68000 runs : the time
uint8_t MEMPeek(uint32_t a);
void MEMPoke(uint32_t a,uint8_t d);
uint8_t MEMReadByte(uint32_t a);                                                    // As the Z80 sees them, through its window
void MEMWriteByte(uint32_t a,uint8_t d);
uint64_t MEMRun(uint32_t until);                                                    // Run the 68000. The cycles that it ran

typedef struct {
    uint8_t *ram;                                                                   // 8K
    uint32_t window;                                                                // The 68000's address that $8000 is
    uint32_t time;                                                                  // How far it has got
    bool isStopped,isReset;                                                         // The 68000 has the bus ; it is held in reset
} SOUNDZ80;
extern SOUNDZ80 sz80;

bool SZ80Initialise(void);
void SZ80Reset(void);
void SZ80Run(uint32_t until);                                                       // Bring it up to then
void SZ80Interrupt(bool on,uint32_t now);
uint8_t SZ80Read(uint32_t a,uint32_t now);                                          // Its memory, for the 68000
void SZ80Write(uint32_t a,uint8_t d,uint32_t now);
void SZ80SetStopped(bool on,uint32_t now);
void SZ80SetReset(bool on,uint32_t now);
uint8_t SZ80Peek(uint16_t a);

typedef struct {
    const uint8_t *page[8],*base[8];                                                // Each 8K, and where address 0 would be. NULL : a device
    uint8_t *writeBase[8];
    uint32_t began;                                                                 // When this run of it did
} Z80MAP;
extern Z80MAP z80map;                                                               // What the Z80 sees, in either machine

// *******************************************************************************************
//
//                              The Master System (sms_memory.c)
//
// *******************************************************************************************

bool SMSInitialise(void);
void SMSReset(void);
void SMSRun(uint32_t until);
uint32_t SMSNow(void);
uint8_t SMSPeek(uint16_t a);
void SMSPoke(uint16_t a,uint8_t d);
uint8_t SMSReadSlow(uint16_t a);                                                    // For the Z80 : what isn't plain memory, and its ports
void SMSWriteSlow(uint16_t a,uint8_t d);
uint8_t SMSIn(uint16_t port);
void SMSOut(uint16_t port,uint8_t d);
int SMSGetBank(int n);                                                              // What is in each 16K, for the debugger

// *******************************************************************************************
//
//                                  Pads (gen_pads.c)
//
// *******************************************************************************************

#define PAD_UP              (0x001)
#define PAD_DOWN            (0x002)
#define PAD_LEFT            (0x004)
#define PAD_RIGHT           (0x008)
#define PAD_B               (0x010)                                                 // The Master System's 1
#define PAD_C               (0x020)                                                 // and 2
#define PAD_A               (0x040)
#define PAD_START           (0x080)
#define PAD_Z               (0x100)
#define PAD_Y               (0x200)
#define PAD_X               (0x400)
#define PAD_MODE            (0x800)
#define PADS                (5)                                                     // 4 on a multitap, and the other port's

typedef enum { DEVICE_PAD6,DEVICE_PAD3,DEVICE_MOUSE,DEVICE_TAP,DEVICE_GUN,DEVICE_NONE,DEVICES } DEVICE;
#define PAD_LAYOUTS         (4)

bool PADInitialise(void);
void PADReset(void);
void PADUpdate(void);                                                               // Before each frame : look at the keys
void PADSetGamepad(int n,uint16_t bits);                                            // What a USB gamepad has held
void PADHold(int n,uint16_t bits);                                                  // As well (control.py)
uint16_t PADGet(int n);                                                             // All of them
int PADGetKeys(void);                                                               // Which keys are the pads'
void PADSetKeys(int layout);
const char *PADKeysName(int layout);
void PADMoveMouse(int dx,int dy,int buttons);                                       // Since the last. 1 left, 2 right, 4 middle
void PADPointAt(int x,int y,bool isPressed);                                        // The light gun, on the picture : -1 is off it
bool PADIsGunUsed(void);
void PADGunPlace(int *x,int *y);                                                    // Where it points. -1 is nowhere
int PADGetDevice(int port);
void PADSetDevice(int port,int device);
const char *PADDeviceName(int device);
uint8_t PADRead(int port,uint32_t now);                                             // The Genesis's. port 2 is the one at the back
void PADWrite(int port,uint8_t data,uint8_t control,uint32_t now);
uint8_t PADReadSMS(int n,uint32_t now);                                             // $DC or $DD
void PADWriteSMS(uint8_t d,uint32_t now);                                           // $3F
uint8_t PADGetAcross(void);                                                         // The H counter, as it was latched
bool PADSeeLine(int line,uint32_t at,uint32_t *when,int *counters);                 // The picture has got to this line : does a Genesis's gun see it, and when

// *******************************************************************************************
//
//                                  The picture (gen_video.c)
//
// *******************************************************************************************

bool VIDInitialise(void);
void VIDFlush(void);                                                                // Wait until all that has been asked for is done
void VIDMark(void);                                                                 // What is left of the picture may be late
bool VIDReady(void);                                                                // All of the last one is drawn but for that
void VIDSend(void);                                                                 // Start on what there is
void VIDRedraw(void);                                                               // All of the next one
int VIDGetShape(void);
void VIDSetShape(int n);
const char *VIDShapeName(int n);
#define VID_SHAPES          (3)
bool VIDWhere(int x,int y,int *across,int *down);                                   // The picture's pixel at a place on the display. false : none is

// *******************************************************************************************
//
//                                  The sound (gen_sound.c)
//
// *******************************************************************************************

typedef enum { SOUND_FM,SOUND_FM2,SOUND_PSG,SOUND_STEREO,SOUND_OPLL_ADDRESS,SOUND_OPLL,SOUND_START } SOUND; // The last : it starts,
                                                                                    // reg is the MACHINE, and data 1 for PAL

bool AUDInitialise(int sampleRate);
void AUDWrite(SOUND what,uint8_t reg,uint8_t data,uint32_t now);                    // SOUND_FM2 is the second half's registers
void AUDAdvance(uint32_t now);                                                      // The machine has got to here
void AUDFill(int16_t *stereo,int frames);                                           // For the sound output
int AUDTake(int16_t *stereo,int most);                                              // What there is, for tests
