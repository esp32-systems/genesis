// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_z80.c
//      Purpose :   The Genesis's second processor, a Z80, and the FM sound chip as both of them see it.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//          $0000-$3FFF     RAM : 8K, twice
//          $4000-$5FFF     The YM2612
//          $6000-$60FF     Which 32K of the 68000's memory the window has : 9 bits, written one at a time
//          $7F00-$7FFF     The video chip, and the PSG
//          $8000-$FFFF     The window
//
//      It runs behind the 68000, and is brought up to date at the end of each line, and before the 68000 does anything that it could
//      see : using its memory, or stopping it. Its own time is kept, so what it writes to the sound chips has the right one.
//
//      The Master System's Z80 is this one too, as its instructions take a lot of the fast memory : z80map has where its memory is, and
//      sms_memory.c what isn't memory.
//

#include <string.h>
#include "genesis_module.h"
#include "segavdp_module.h"
#include "ym2612_module.h"
#include "z80_module.h"
#ifdef CPU_DEBUGGER
#include "common_module.h"
#include "z80_debugger.h"
#endif

#define RAM_SIZE        (0x2000)
#define WINDOW_WAIT     (3)                                                         // Cycles that it waits for the 68000's bus

SOUNDZ80 sz80;
Z80MAP z80map;
static YM2612TIMERS fm;

static inline uint32_t _Now(void) { return z80map.began + z80.elapsed * MCH_CLOCKS_Z80; }

static uint8_t _ReadSlow(uint16_t a);
static void _WriteSlow(uint16_t a,uint8_t d);

#define IS_GENESIS              (__builtin_expect(mch.machine == MACHINE_GENESIS,1))

#define Z80_NO_M1_WAIT
#define Z80_NAME                Z80ExecuteInstructions
#define Z80_CODE(a)             (z80map.page[(a) >> 13])
#define Z80_READ_BASE(a)        (z80map.base[(a) >> 13])
#define Z80_WRITE_BASE(a)       (z80map.writeBase[(a) >> 13])
#define Z80_READ_SLOW(a)        _ReadSlow(a)
#define Z80_WRITE_SLOW(a,d)     _WriteSlow(a,d)
#define Z80_WRITE_IS_SLOW(a)    (false)
#define Z80_IN(p)               (IS_GENESIS ? 0xFF : SMSIn(p))                      // (Nothing is there on the Genesis.)
#define Z80_OUT(p,d)            { if (!IS_GENESIS) SMSOut(p,d); }
#define Z80_TRAP()              { }
#include "z80_execute.h"

// *******************************************************************************************
//
//                                      The FM sound chip
//
// *******************************************************************************************

static void KEEPINRAM(_WriteFM)(int port,uint8_t d,uint32_t now) {
    static bool isSecond = false;                                                   // Which half the last address was for
    if (!(port & 1)) { fm.address[port >> 1] = d;isSecond = port >> 1;return; }
    const int half = (port >> 1) & isSecond,reg = fm.address[isSecond];
    if ((port >> 1) != (int)isSecond) return;
    YM2612TimersWrite(&fm,reg | (half << 8),d,now);
    AUDWrite(half ? SOUND_FM2 : SOUND_FM,reg,d,now);
}

// *******************************************************************************************
//
//                                          Its memory
//
// *******************************************************************************************

static uint8_t KEEPINRAM(_ReadDevice)(uint16_t a,uint32_t now) {
    if (a < 0x4000) return sz80.ram[a & (RAM_SIZE - 1)];
    if (a < 0x6000) return YM2612Status(&fm,now);
    if (a >= 0x7F00 && a < 0x7F20) {
        const uint16_t d = ((a & 0x1C) == 4) ? VDPReadStatus(now) : ((a & 0x1C) == 8) ? VDPReadCounters(now) : 0xFFFF;
        return (a & 1) ? d : d >> 8;
    }
    return 0xFF;
}

static void KEEPINRAM(_WriteDevice)(uint16_t a,uint8_t d,uint32_t now) {
    if (a < 0x4000) { sz80.ram[a & (RAM_SIZE - 1)] = d;return; }
    if (a < 0x6000) { _WriteFM(a & 3,d,now);return; }
    if (a < 0x6100) { sz80.window = ((sz80.window >> 1) | ((uint32_t)(d & 1) << 23)) & 0xFF8000;return; }
    if (a >= 0x7F00 && (a & 0x18) == 0x10) { AUDWrite(SOUND_PSG,0,d,now);return; }
    if (a >= 0x7F00 && (a & 0x1C) == 0) VDPWriteData((d << 8) | d,now);
    else if (a >= 0x7F00 && (a & 0x1C) == 4) VDPWriteControl((d << 8) | d,now);
}

static uint8_t KEEPINRAM(_ReadSlow)(uint16_t a) {
    if (!IS_GENESIS) return SMSReadSlow(a);
    if (a < 0x8000) return _ReadDevice(a,_Now());
    const uint32_t at = sz80.window | (a & 0x7FFF);
    if (at >= 0xC00000 && at < 0xE00000) return _ReadDevice(0x7F00 | (at & 0x1F),_Now());
    return MEMReadByte(at);
}

static void KEEPINRAM(_WriteSlow)(uint16_t a,uint8_t d) {
    if (!IS_GENESIS) { SMSWriteSlow(a,d);return; }
    if (a < 0x8000) { _WriteDevice(a,d,_Now());return; }
    const uint32_t at = sz80.window | (a & 0x7FFF);
    if (at >= 0xC00000 && at < 0xE00000) { _WriteDevice(0x7F00 | (at & 0x1F),d,_Now());return; }
    MEMWriteByte(at,d);
}

// *******************************************************************************************
//
//                                          Running it
//
// *******************************************************************************************

/**
 * @brief      Bring it up to a time.
 */
void KEEPINRAM(SZ80Run)(uint32_t until) {
    if (YM2612TimersRun(&fm,until)) AUDWrite(SOUND_FM2,0xFF,0,until);               // (Which stands for YM2612_CSM)
    const int32_t left = (int32_t)(until - sz80.time);
    if (left <= 0) return;
    if (sz80.isStopped || sz80.isReset) { sz80.time = until;return; }
    const int cycles = left / MCH_CLOCKS_Z80;
    if (cycles == 0) return;
    z80map.began = sz80.time;
    #ifdef CPU_DEBUGGER
    while ((int32_t)(until - sz80.time) >= MCH_CLOCKS_Z80 && COMAppRunning()) {     // (It does less if it is being stepped.)
        z80map.began = sz80.time;z80.elapsed = 0;
        sz80.time += ZDBExecute((int32_t)(until - sz80.time) / MCH_CLOCKS_Z80) * MCH_CLOCKS_Z80;
    }
    #else
    sz80.time += Z80ExecuteInstructions(cycles) * MCH_CLOCKS_Z80;
    #endif
    z80.elapsed = 0;
}

void SZ80Interrupt(bool on,uint32_t now) { SZ80Run(now);Z80SetIRQ(on); }

void KEEPINRAM(SZ80SetStopped)(bool on,uint32_t now) { SZ80Run(now);sz80.isStopped = on; }

void KEEPINRAM(SZ80SetReset)(bool on,uint32_t now) {
    SZ80Run(now);
    if (on && !sz80.isReset) {                                                      // It resets the FM sound too.
        const bool irq = z80.irq;
        Z80Reset();Z80SetIRQ(irq);
        YM2612TimersReset(&fm);AUDWrite(SOUND_FM,0xFF,0,now);
    }
    sz80.isReset = on;
}

/**
 * @brief      For the 68000. It gets nothing unless it has stopped it.
 */
uint8_t KEEPINRAM(SZ80Read)(uint32_t a,uint32_t now) {
    SZ80Run(now);
    if (!sz80.isStopped && a < 0x4000) return 0xFF;
    return _ReadDevice(a,now);
}

void KEEPINRAM(SZ80Write)(uint32_t a,uint8_t d,uint32_t now) {
    SZ80Run(now);
    if (!sz80.isStopped && a < 0x4000) return;
    _WriteDevice(a,d,now);
}

uint8_t SZ80Peek(uint16_t a) {
    if (a < 0x4000) return sz80.ram[a & (RAM_SIZE - 1)];
    return (a < 0x8000) ? 0xFF : MEMPeek(sz80.window | (a & 0x7FFF));
}

bool SZ80Initialise(void) {
    sz80.ram = MCHAllocate(RAM_SIZE,MCH_ALLOCATE_FAST);
    return sz80.ram != NULL;
}

void SZ80Reset(void) {
    memset(sz80.ram,0,RAM_SIZE);
    for (int i = 0;i < 8;i++) {
        z80map.page[i] = (i < 2) ? sz80.ram : NULL;
        z80map.base[i] = z80map.writeBase[i] = (i < 2) ? sz80.ram - i * RAM_SIZE : NULL;
    }
    sz80.window = 0;sz80.time = mch.time;
    sz80.isStopped = false;sz80.isReset = true;
    YM2612TimersReset(&fm);
    Z80Reset();
}
