// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_memory.c
//      Purpose :   What the Genesis's 68000 sees, and running it.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//          $000000-$3FFFFF     The cartridge : ROM, and what it keeps. More than 4MB is seen 512K at a time
//          $A00000-$A0FFFF     The Z80's memory, when it has been stopped
//          $A10000-$A1001F     The pads, and which console it is
//          $A11100, $A11200    Stopping the Z80, and resetting it
//          $A13000-$A130FF     The cartridge's own : $A130F1 its RAM, $A130F3 on which 512K is where
//          $C00000-$DFFFFF     The video chip, and in it the PSG
//          $E00000-$FFFFFF     RAM, 64K, again and again
//
//      Memory is found by a pointer for each 64K. Where that is NULL a device is there, or the cartridge's RAM, and
//      the address is looked at closely. Words are kept as this processor has them.
//

#include <string.h>
#include "genesis_module.h"
#include "cpu_module.h"
#include "segavdp_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif

#define PAGES           (256)
#define CART_PAGES      (64)                                                        // Of those, the cartridge's
#define BANKS           (8)                                                         // Of 512K
#define BANK_PAGES      (8)
#define RAM_SIZE        (0x10000)
#define NOTHING         (0xFFFF)                                                    // What isn't there reads as

static uint8_t *readPage[PAGES],*writePage[PAGES];                                  // Where address 0 would be, so the whole address is added
static uint8_t *ram;
static uint8_t banks[BANKS];
static bool savedIsIn;                                                              // The cartridge's RAM is where some of its ROM is
static uint8_t extraPadsHigh;                                                       // Codemasters' cartridges with sockets : the TH line
static bool hasSockets;

static uint32_t _SlowRead(uint32_t a,bool isWord);
static void _SlowWrite(uint32_t a,uint32_t d,bool isWord);

static inline __attribute__((always_inline)) uint32_t _Read8(uint32_t a) {
    const uint8_t *p = readPage[a >> 16];
    return __builtin_expect(p != NULL,1) ? MEM_BYTE(p,a) : _SlowRead(a,false);
}
static inline __attribute__((always_inline)) uint32_t _Read16(uint32_t a) {
    const uint8_t *p = readPage[a >> 16];
    return __builtin_expect(p != NULL,1) ? MEM_WORD(p,a) : _SlowRead(a,true);
}
static inline __attribute__((always_inline)) void _Write8(uint32_t a,uint32_t d) {
    uint8_t *p = writePage[a >> 16];
    if (__builtin_expect(p != NULL,1)) MEM_BYTE(p,a) = d; else _SlowWrite(a,d,false);
}
static inline __attribute__((always_inline)) void _Write16(uint32_t a,uint32_t d) {
    uint8_t *p = writePage[a >> 16];
    if (__builtin_expect(p != NULL,1)) MEM_WORD(p,a) = d; else _SlowWrite(a,d,true);
}
//
//      A long is in one page, but for one at its very end : so it is looked up once.
//
static uint32_t __attribute__((noinline)) KEEPINRAM(_SlowRead32)(uint32_t a) {
    const uint32_t high = _Read16(a);
    return (high << 16) | _Read16((a + 2) & 0xFFFFFF);
}
static void __attribute__((noinline)) KEEPINRAM(_SlowWrite32)(uint32_t a,uint32_t d) { _Write16(a,d >> 16);_Write16((a + 2) & 0xFFFFFF,d & 0xFFFF); }
static inline __attribute__((always_inline)) uint32_t _Read32(uint32_t a) {
    const uint8_t *p = readPage[a >> 16];
    if (__builtin_expect(p == NULL || (a & 0xFFFF) == 0xFFFE,0)) return _SlowRead32(a);
    return ((uint32_t)MEM_WORD(p,a) << 16) | MEM_WORD(p,a + 2);
}
static inline __attribute__((always_inline)) void _Write32(uint32_t a,uint32_t d) {
    uint8_t *p = writePage[a >> 16];
    if (__builtin_expect(p == NULL || (a & 0xFFFF) == 0xFFFE,0)) { _SlowWrite32(a,d);return; }
    MEM_WORD(p,a) = d >> 16;MEM_WORD(p,a + 2) = d;
}

static int _Acknowledge(int level) { VDPAcknowledge();return 24 + level; }

#define CPU_READ8(a)            _Read8(a)
#define CPU_READ16(a)           _Read16(a)
#define CPU_READ32(a)           _Read32(a)
#define CPU_WRITE8(a,d)         _Write8(a,d)
#define CPU_WRITE16(a,d)        _Write16(a,d)
#define CPU_WRITE32(a,d)        _Write32(a,d)
#define CPU_PEEK8(a)            MEMPeek(a)
#define CPU_ACKNOWLEDGE(l)      _Acknowledge(l)
#define CPU_TAS_LOSES_WRITE     (1)                                                 // (Gargoyles needs it lost.)
#include "cpu_execute.h"

// *******************************************************************************************
//
//                                  Its time, and running it
//
// *******************************************************************************************

uint32_t KEEPINRAM(MEMNow)(void) { return mch.time + (((uint32_t)cpu68k.cycles * mch.each) >> 4); }

void KEEPINRAM(VDPBusWait)(uint32_t clocks) { cpu68k.cycles += (clocks * 16 + mch.each - 1) / mch.each; }
void KEEPINRAM(VDPInterruptEnabled)(void) { CPUSetIRQLate(VDPInterruptLevel()); }
void KEEPINRAM(VDPInterruptChanged)(void) { CPUSetIRQ(VDPInterruptLevel()); }

static uint32_t reached;                                                            // How far it has got

uint64_t KEEPINRAM(MEMRun)(uint32_t until) {
    uint64_t ran = 0;
    int32_t left;
    while ((left = (int32_t)(until - reached)) > 0) {
        mch.time = reached;
        const int cycles = CPUExecute((left * 16 + mch.each - 1) / mch.each);
        reached += ((uint32_t)cycles * mch.each) >> 4;
        ran += cycles;
        #ifdef CPU_DEBUGGER
        if (!COMAppRunning()) break;                                                // (The debugger has it stopped, and it is being closed.)
        #endif
    }
    cpu68k.cycles = 0;mch.time = reached;
    return ran;
}

// *******************************************************************************************
//
//                                          The cartridge
//
// *******************************************************************************************

/**
 * @brief      Where each 64K of it is. A smaller one is seen again after its end, as only some of the address reaches it.
 */
static void _MapCartridge(void) {
    uint32_t mirror = 0x20000;
    while (mirror < cart.size) mirror <<= 1;
    for (int i = 0;i < CART_PAGES;i++) {
        uint32_t at = ((uint32_t)banks[i / BANK_PAGES] * BANK_PAGES + i % BANK_PAGES) << 16;
        if (at >= cart.size) at &= mirror - 1;
        readPage[i] = (cart.rom != NULL && at < cart.size) ? cart.rom + at - (i << 16) : NULL;
        writePage[i] = NULL;
        if (saved.isThere && !saved.isEEPROM && savedIsIn && i >= (int)(saved.start >> 16) && i <= (int)(saved.end >> 16)) readPage[i] = NULL;
        if (saved.isThere && saved.isEEPROM && i == (int)(saved.outAt >> 16)) readPage[i] = NULL;
    }
    if (hasSockets) readPage[0x38] = NULL;
}

static uint32_t _FromROM(uint32_t a,bool isWord) {                                  // Where a page has something else in it
    const uint32_t at = ((uint32_t)banks[a >> 19] << 19) | (a & 0x7FFFF);
    if (at >= cart.size) return isWord ? NOTHING : NOTHING & 0xFF;
    return isWord ? MEM_WORD(cart.rom,at) : MEM_BYTE(cart.rom,at);
}

static uint32_t _ReadCartridge(uint32_t a,bool isWord) {
    if (saved.isThere && saved.isEEPROM) {
        uint8_t high,low;
        const bool isHigh = SAVReadEEPROM(a & ~1,&high),isLow = SAVReadEEPROM(a | 1,&low);
        if (isWord && (isHigh || isLow)) return ((isHigh ? high : 0) << 8) | (isLow ? low : 0);
        if (!isWord && ((a & 1) ? isLow : isHigh)) return (a & 1) ? low : high;
    } else if (saved.isThere && savedIsIn && a >= (saved.start & ~1) && a <= (saved.end | 1)) {
        if (isWord) return (saved.data[a & 0xFFFE] << 8) | saved.data[(a & 0xFFFE) | 1];
        return saved.data[a & 0xFFFF];
    }
    if (hasSockets && a >= 0x38FFFE && a <= 0x38FFFF) {
        uint16_t d = 0;
        for (int i = 0;i < 2;i++) {
            const uint16_t p = ~PADGet(2 + i);
            const uint8_t b = extraPadsHigh ? 0x40 | (p & 0x3F) : (p & 3) | ((p >> 2) & 0x30);
            d |= i ? b : b << 8;
        }
        return isWord ? d : (a & 1) ? d & 0xFF : d >> 8;
    }
    return _FromROM(a,isWord);
}

static void _WriteCartridge(uint32_t a,uint32_t d,bool isWord) {
    if (saved.isThere && saved.isEEPROM) {
        if (isWord) { SAVWriteEEPROM(a,d >> 8);SAVWriteEEPROM(a + 1,d); } else SAVWriteEEPROM(a,d);
        return;
    }
    if (saved.isThere && savedIsIn && a >= (saved.start & ~1) && a <= (saved.end | 1)) {
        if (!isWord) d |= d << 8;
        if ((isWord || !(a & 1)) && saved.bytes != 1) saved.data[a & 0xFFFE] = d >> 8;
        if ((isWord || (a & 1)) && saved.bytes != 2) saved.data[(a & 0xFFFE) | 1] = d;
        saved.hasChanged = true;
        return;
    }
    if (hasSockets && a >= 0x38FFFE) extraPadsHigh = d & 1;
}

/**
 * @brief      $A130F1 to $A130FF.
 */
static void _WriteMapper(uint32_t a,uint8_t d) {
    const int n = (a >> 1) & 7;
    if (n == 0) savedIsIn = d & 1; else banks[n] = d & 0x3F;
    _MapCartridge();
    CPULook();
}

// *******************************************************************************************
//
//                                          Devices
//
// *******************************************************************************************

static uint8_t portData[3],portControl[3];                                          // The pads' two sockets, and the one at the back
static uint8_t portOther[16];

static uint8_t _ReadIO(uint32_t a) {
    const int n = (a >> 1) & 15;
    switch (n) {
        case 0:             return (mch.isForeign ? 0x80 : 0) | (mch.isPAL ? 0x40 : 0) | 0x20;
        case 1: case 2: case 3: return PADRead(n - 1,MEMNow());
        case 4: case 5: case 6: return portControl[n - 4];
        case 7: case 10: case 13: return 0xFF;
        default:            return portOther[n];
    }
}

static void _WriteIO(uint32_t a,uint8_t d) {
    const int n = (a >> 1) & 15;
    portOther[n] = d;
    if (n >= 1 && n <= 3) portData[n - 1] = d;
    else if (n >= 4 && n <= 6) portControl[n - 4] = d;
    if (n >= 1 && n <= 6) PADWrite((n - 1) % 3,portData[(n - 1) % 3],portControl[(n - 1) % 3],MEMNow());
}

static uint32_t KEEPINRAM(_ReadVideo)(uint32_t a,bool isWord) {
    const uint32_t now = MEMNow();
    uint32_t d = NOTHING;
    switch ((a >> 2) & 7) {
        case 0:         d = VDPReadData(now);break;
        case 1:         d = VDPReadStatus(now);break;
        case 2: case 3: d = VDPReadCounters(now);break;
    }
    return isWord ? d : (a & 1) ? d & 0xFF : d >> 8;
}

static void KEEPINRAM(_WriteVideo)(uint32_t a,uint32_t d,bool isWord) {
    if (!isWord) d |= d << 8;                                                       // (A byte is on both halves of the bus.)
    switch ((a >> 2) & 7) {
        case 0:         VDPWriteData(d,MEMNow());break;
        case 1:         VDPWriteControl(d,MEMNow());break;
        case 4: case 5: if (isWord || (a & 1)) AUDWrite(SOUND_PSG,0,d,MEMNow());break;
    }
}

/**
 * @brief      What is left on the bus where nothing drives it : the word after this instruction, which the 68000 has already. Some games
 *             only get past waiting for the Z80 because of these bits. (Double Dragon, Shadow of the Beast, Time Killers.)
 */
static uint32_t KEEPINRAM(_NextWord)(void) {
    const uint32_t pc = cpu68k.pc & 0xFFFFFE;
    const uint8_t *p = readPage[pc >> 16];
    return (p != NULL) ? MEM_WORD(p,pc) : (pc < 0x400000) ? _FromROM(pc,true) : NOTHING;
}

static uint32_t KEEPINRAM(_SlowRead)(uint32_t a,bool isWord) {
    if (a >= 0xC00000) return _ReadVideo(a,isWord);
    if (a < 0x400000) return _ReadCartridge(a,isWord);
    if ((a >> 16) == 0xA0) {
        const uint8_t d = SZ80Read(a & 0x7FFF,MEMNow());
        return isWord ? (d << 8) | d : d;
    }
    if (a < 0xA10020 && a >= 0xA10000) { const uint8_t d = _ReadIO(a);return isWord ? (d << 8) | d : d; }
    if ((a & 0xFFFF00) == 0xA11100) {                                               // Bit 0 (or 8) is off when the Z80 has stopped
        SZ80Run(MEMNow());
        const uint32_t d = (_NextWord() & 0xFEFF) | ((sz80.isStopped && !sz80.isReset) ? 0 : 0x100);
        return isWord ? d : (a & 1) ? d & 0xFF : d >> 8;
    }
    const uint32_t d = _NextWord();
    return isWord ? d : (a & 1) ? d & 0xFF : d >> 8;
}

static void KEEPINRAM(_SlowWrite)(uint32_t a,uint32_t d,bool isWord) {
    if (a >= 0xC00000) { _WriteVideo(a,d,isWord);return; }
    if (a < 0x400000) { _WriteCartridge(a,d,isWord);return; }
    if ((a >> 16) == 0xA0) { SZ80Write(a & 0x7FFF,isWord ? d >> 8 : d,MEMNow());return; } // (Only the top byte of a word gets there.)
    if (a < 0xA10020 && a >= 0xA10000) { _WriteIO(a,d);return; }
    const uint8_t top = isWord ? d >> 8 : d;
    switch (a & 0xFFFF00) {
        case 0xA11100:  if (isWord || !(a & 1)) SZ80SetStopped(top & 1,MEMNow());break;
        case 0xA11200:  if (isWord || !(a & 1)) SZ80SetReset(!(top & 1),MEMNow());break;
        case 0xA13000:  if ((a & 0xF0) == 0xF0) _WriteMapper(a,d);break;
    }
}

/**
 * @brief      A word for the video chip's DMA. It can only be from the cartridge, or RAM.
 */
uint16_t KEEPINRAM(VDPBusRead)(uint32_t a) {
    const uint8_t *p = readPage[(a >> 16) & 0xFF];
    if (p != NULL) return MEM_WORD(p,a & 0xFFFFFE);
    return (a < 0x400000) ? _ReadCartridge(a,true) : NOTHING;
}

// *******************************************************************************************
//
//                                  For the Z80, and for looking
//
// *******************************************************************************************

uint8_t KEEPINRAM(MEMReadByte)(uint32_t a) {
    const uint8_t *p = readPage[a >> 16];
    if (p != NULL) return (a >= 0xE00000) ? 0xFF : MEM_BYTE(p,a);                   // (It can't read the 68000's RAM.)
    return (a < 0x400000) ? _ReadCartridge(a,false) : 0xFF;
}

void MEMWriteByte(uint32_t a,uint8_t d) {
    uint8_t *p = writePage[a >> 16];
    if (p != NULL) MEM_BYTE(p,a) = d; else if (a < 0x400000) _WriteCartridge(a,d,false);
    else if ((a >> 8) == 0xA130 && (a & 0xF0) == 0xF0) _WriteMapper(a,d);
}

uint8_t MEMPeek(uint32_t a) {
    a &= 0xFFFFFF;
    const uint8_t *p = readPage[a >> 16];
    if (p != NULL) return MEM_BYTE(p,a);
    if (saved.isThere && !saved.isEEPROM && savedIsIn && a >= (saved.start & ~1) && a <= (saved.end | 1)) return saved.data[a & 0xFFFF];
    if (a < 0x400000 && cart.rom != NULL) return _FromROM(a,false);
    return ((a >> 16) == 0xA0) ? SZ80Peek(a & 0x7FFF) : 0xFF;
}

void MEMPoke(uint32_t a,uint8_t d) {
    a &= 0xFFFFFF;
    uint8_t *p = writePage[a >> 16];
    if (p == NULL && a < 0x400000) p = readPage[a >> 16];                           // (Even in ROM)
    if (p != NULL) MEM_BYTE(p,a) = d;
    else if ((a >> 16) == 0xA0 && (a & 0x7FFF) < 0x4000) sz80.ram[a & 0x1FFF] = d;
}

// *******************************************************************************************
//
//                                          Setting up
//
// *******************************************************************************************

bool MEMInitialise(void) {
    ram = MCHAllocate(RAM_SIZE,MCH_ALLOCATE_FAST);
    CPUInitialiseDecoder();
    return ram != NULL;
}

void MEMReset(void) {
    memset(ram,0,RAM_SIZE);
    memset(portData,0,sizeof(portData));memset(portControl,0,sizeof(portControl));memset(portOther,0,sizeof(portOther));
    for (int i = 0;i < BANKS;i++) banks[i] = i;
    for (int i = 0;i < PAGES;i++) readPage[i] = writePage[i] = (i >= 0xE0) ? ram - (i << 16) : NULL;
    savedIsIn = saved.isThere && cart.size <= saved.start;                          // Where there is ROM too, that is what is there at first
    hasSockets = strncmp(cart.serial,"T-120",5) == 0 && cart.size <= 0x200000 && PADGetDevice(1) <= DEVICE_PAD6;
    extraPadsHigh = 1;
    _MapCartridge();
    reached = mch.time;
    CPUReset();
}
