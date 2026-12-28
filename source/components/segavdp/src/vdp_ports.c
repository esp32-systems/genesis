// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      vdp_ports.c
//      Purpose :   The Genesis's video chip, as the processor sees it : ports, memory, DMA, interrupts and counters.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Written from Sega's Genesis Software Manual, and from what Charles MacDonald, Nemesis and others have measured.
//
//      A line begins here where the line counter changes, which is near the end of the picture : the H interrupt is
//      then, and 741 clocks later is the picture's left edge. What the processor writes in between is in time for this line, so the
//      machine asks for the line to be drawn then.
//
//      Everything written is kept here, and sent to the drawing (see segavdp_module.h).
//
//      The chip's memory is only free to the processor at some times : 18 in a line while there is a picture
//      (16 when it is 256 across), and about 200 when there isn't. Up to four words wait for them (the FIFO), and a fifth makes the
//      processor wait. The slots are taken to be evenly spaced. DMA is done at once, and then takes as long as it should.
//

#include <string.h>
#include "segavdp_module.h"
#include "common_module.h"

VDPSTATE vdp;

#define INCREMENT           (vdp.reg[15])
#define IS_WIDE             (vdp.reg[12] & 1)                                       // 320 across
#define IS_ON               (vdp.reg[1] & 0x40)
#define FIFO_WORDS          (4)
#define SLOTS_WIDE          (18)                                                    // In a line of the picture
#define SLOTS_NARROW        (16)
#define SLOTS_BLANK_WIDE    (205)                                                   // and with none
#define SLOTS_BLANK_NARROW  (167)

static inline void _Send(uint32_t command) { *VDPReserve(1) = command;VDPCommit(1); }

int KEEPINRAM(VDPActiveLines)(void) { return (vdp.reg[1] & 8) ? 240 : 224; }
int VDPTotalLines(void) { return vdp.isPAL ? 313 : 262; }

// *******************************************************************************************
//
//                                          Its memory
//
// *******************************************************************************************

static void KEEPINRAM(_StoreVRAM)(uint32_t a,uint16_t d) {
    const uint32_t w = (a & 0xFFFF) >> 1;
    if (a & 1) d = (d << 8) | (d >> 8);                                             // (An odd address : the bytes change places.)
    vdp.vram[w] = d;
    _Send((w << 16) | d);
}

static void KEEPINRAM(_StoreByte)(uint32_t a,uint8_t d) {                           // What a fill or copy writes
    const uint32_t w = (a & 0xFFFF) >> 1;
    const uint16_t was = vdp.vram[w];
    vdp.vram[w] = (a & 1) ? (was & 0xFF00) | d : (was & 0xFF) | (d << 8);
    _Send((w << 16) | vdp.vram[w]);
}

static void KEEPINRAM(_StoreCRAM)(uint32_t a,uint16_t d) {
    const int n = (a >> 1) & 63;
    vdp.cram[n] = d & 0x0EEE;
    _Send(VDC_CRAM | (n << 16) | vdp.cram[n]);
}

/**
 * @brief      The vertical scrolling. If it is one for all the line, that was fixed as the line began, so what is written before the line is
 *             drawn is for the next : OutRun does that for each line. If each two columns have their own, it can still be changed.
 */
static void KEEPINRAM(_StoreVSRAM)(uint32_t a,uint16_t d) {
    const int n = (a >> 1) & 63;
    if (n >= 40) return;
    vdp.vsram[n] = d & 0x07FF;
    if (vdp.lineWaits && !(vdp.reg[11] & 4)) { vdp.lateScrolls |= 1ULL << n;return; }
    _Send(VDC_VSRAM | (n << 16) | vdp.vsram[n]);
}

/**
 * @brief      A word, to where the command said.
 */
static void KEEPINRAM(_Store)(uint16_t d) {
    switch (vdp.code & 15) {
        case 1: _StoreVRAM(vdp.address,d);break;
        case 3: _StoreCRAM(vdp.address,d);break;
        case 5: _StoreVSRAM(vdp.address,d);break;
    }
    vdp.address += INCREMENT;
}

// *******************************************************************************************
//
//                                            Time
//
// *******************************************************************************************

static inline bool _IsBlank(int line) { return !IS_ON || line >= VDPActiveLines(); }
static inline int _Slots(bool blank) {
    return blank ? (IS_WIDE ? SLOTS_BLANK_WIDE : SLOTS_BLANK_NARROW) : (IS_WIDE ? SLOTS_WIDE : SLOTS_NARROW);
}

/**
 * @brief      When some slots will have gone by.
 */
static uint32_t _After(uint32_t now,uint32_t slots) {
    int line = vdp.line;
    uint32_t begins = vdp.lineTime;
    const int total = VDPTotalLines();
    while ((int32_t)(now - begins) >= VDP_LINE_CLOCKS) { begins += VDP_LINE_CLOCKS;line = (line + 1) % total; }
    while (slots > 0) {
        const uint32_t each = VDP_LINE_CLOCKS * 16 / _Slots(_IsBlank(line)),left = begins + VDP_LINE_CLOCKS - now; // (16ths)
        const uint32_t here = (left * 16 + each - 1) / each;
        if (slots <= here) return now + slots * each / 16;
        slots -= here;
        begins += VDP_LINE_CLOCKS;now = begins;line = (line + 1) % total;
    }
    return now;
}

/**
 * @brief      A word is written by the processor : it waits, if there are four waiting already.
 */
static void KEEPINRAM(_Fifo)(uint32_t now) {
    const int slots = ((vdp.code & 15) == 1) ? 2 : 1;                               // (Its memory takes a byte at a time.)
    const int32_t cost = VDP_LINE_CLOCKS / _Slots(_IsBlank(vdp.line)) * slots;
    int32_t waiting = (int32_t)(vdp.fifoDone - now);
    if (waiting < 0) { waiting = 0;vdp.fifoDone = now; }
    vdp.fifoDone += cost;
    if (waiting > cost * (FIFO_WORDS - 1)) VDPBusWait(waiting - cost * (FIFO_WORDS - 1));
}

// *******************************************************************************************
//
//                                             DMA
//
// *******************************************************************************************

static uint32_t _Length(void) {
    const uint32_t n = vdp.reg[19] | (vdp.reg[20] << 8);
    return (n == 0) ? 0x10000 : n;
}
static void _Finished(uint32_t source) {                                            // The registers are left as it leaves them.
    vdp.reg[19] = vdp.reg[20] = 0;
    vdp.reg[21] = source;vdp.reg[22] = source >> 8;
}

#define BLOCK_WORDS         (256)

/**
 * @brief      From the processor's memory. The processor is stopped.
 */
static void KEEPINRAM(_FromBus)(uint32_t now) {
    uint32_t count = _Length();
    const uint32_t bank = (vdp.reg[23] & 0x7F) << 17;
    uint32_t source = vdp.reg[21] | (vdp.reg[22] << 8);                             // Words : it goes round in 128K
    const int to = vdp.code & 15;
    const uint32_t slots = (to == 1 || _IsBlank(vdp.line)) ? count * 2 : count;
    if (to == 1 && INCREMENT == 2 && !(vdp.address & 1)) {                          // Nearly always : a block at a time
        while (count > 0) {
            const uint32_t at = (vdp.address & 0xFFFF) >> 1;
            uint32_t n = (count > BLOCK_WORDS) ? BLOCK_WORDS : count;
            if (at + n > VDP_VRAM_WORDS) n = VDP_VRAM_WORDS - at;
            uint32_t *command = VDPReserve(1 + (n + 1) / 2);
            uint16_t *words = (uint16_t *)(command + 1);
            command[0] = VDC_BLOCK | (n << 16) | at;
            for (uint32_t i = 0;i < n;i++) {
                const uint16_t d = VDPBusRead(bank | (source << 1));
                source = (source + 1) & 0xFFFF;
                words[i] = d;vdp.vram[at + i] = d;
            }
            VDPCommit(1 + (n + 1) / 2);
            vdp.address += n * 2;count -= n;
        }
    } else {
        for (;count > 0;count--) { _Store(VDPBusRead(bank | (source << 1)));source = (source + 1) & 0xFFFF; }
    }
    _Finished(source);
    if ((int32_t)(vdp.fifoDone - now) > 0) VDPBusWait(vdp.fifoDone - now); else vdp.fifoDone = now;
    const uint32_t end = _After(vdp.fifoDone,slots);
    VDPBusWait(end - vdp.fifoDone);
    vdp.fifoDone = end;
}

/**
 * @brief      The rest of a fill, once the data port has been written.
 */
static void _Fill(uint16_t d,uint32_t now) {
    uint32_t count = _Length();
    vdp.busyUntil = _After(now,count);vdp.isBusy = true;
    if ((vdp.code & 15) == 1) {
        uint32_t *command = VDPReserve(2);
        command[0] = VDC_FILL | (vdp.address & 0xFFFF);
        command[1] = (count & 0xFFFF) | (INCREMENT << 16) | ((uint32_t)(d >> 8) << 24);
        VDPCommit(2);
        uint8_t *memory = (uint8_t *)vdp.vram;
        const uint8_t b = d >> 8;
        uint32_t a = vdp.address;
        const uint32_t step = INCREMENT;
        for (;count > 0;count--,a += step) memory[a & 0xFFFF] = b;                  // (It is written to the other byte of the word, which
        vdp.address = a;                                                            // here is the one with this address.)
    } else {
        for (;count > 0;count--) _Store(d);
    }
    _Finished(vdp.reg[21] | (vdp.reg[22] << 8));
}

static void _Copy(uint32_t now) {
    uint32_t count = _Length(),source = vdp.reg[21] | (vdp.reg[22] << 8);
    vdp.busyUntil = _After(now,count * 2);vdp.isBusy = true;
    for (;count > 0;count--) {
        _StoreByte(vdp.address ^ 1,((const uint8_t *)vdp.vram)[source & 0xFFFF]);
        vdp.address += INCREMENT;source++;
    }
    _Finished(source);
}

// *******************************************************************************************
//
//                                           The ports
//
// *******************************************************************************************

void KEEPINRAM(VDPWriteData)(uint16_t d,uint32_t now) {
    vdp.half = false;vdp.buffer = d;
    _Fifo(now);
    _Store(d);
    if (vdp.fillWaits) { vdp.fillWaits = false;_Fill(d,now); }
}

static void KEEPINRAM(_SetRegister)(int n,uint8_t d) {
    if (n >= 24 || (!(vdp.reg[1] & 4) && n > 10)) return;                           // (In the Master System's mode it has only 11.)
    if (n == 0 && (vdp.reg[0] & 2) && !(d & 2)) vdp.latched = 0;
    vdp.reg[n] = d;
    _Send(VDC_REGISTER | (n << 8) | d);
    if (n < 2 || n == 11) VDPInterruptEnabled();
}

void KEEPINRAM(VDPWriteControl)(uint16_t d,uint32_t now) {
    if (!vdp.half) {
        vdp.code = (vdp.code & 0x3C) | (d >> 14);
        if ((d & 0xC000) == 0x8000) { _SetRegister((d >> 8) & 31,d);return; }
        vdp.address = (vdp.address & 0x1C000) | (d & 0x3FFF);
        vdp.half = true;
        return;
    }
    vdp.half = false;
    vdp.address = (vdp.address & 0x3FFF) | ((d & 7) << 14);
    vdp.code = (vdp.code & 3) | ((d >> 2) & 0x3C);
    if (!(vdp.code & 0x20) || !(vdp.reg[1] & 0x10)) return;
    switch (vdp.reg[23] >> 6) {
        case 2:     vdp.fillWaits = true;break;
        case 3:     _Copy(now);break;
        default:    _FromBus(now);break;
    }
    vdp.code &= 0x1F;
}

uint16_t KEEPINRAM(VDPReadData)(uint32_t now) {
    vdp.half = false;
    if ((int32_t)(vdp.fifoDone - now) > 0) VDPBusWait(vdp.fifoDone - now);          // What was written goes first.
    uint16_t d = vdp.buffer;
    const int n = (vdp.address >> 1) & 63;
    switch (vdp.code & 15) {
        case 0:     d = vdp.vram[(vdp.address & 0xFFFF) >> 1];break;
        case 4:     d = (d & 0xF800) | vdp.vsram[(n < 40) ? n : 0];break;
        case 8:     d = (d & 0xF111) | vdp.cram[n];break;
        case 12:    d = (d & 0xFF00) | ((const uint8_t *)vdp.vram)[vdp.address & 0xFFFF];break;
    }
    vdp.address += INCREMENT;
    return d;
}

/**
 * @brief      How far across, in pixels from the line's start : 420 or 342 in a line.
 */
static inline int _Across(uint32_t now) {
    uint32_t t = now - vdp.lineTime;
    while (t >= VDP_LINE_CLOCKS) t -= VDP_LINE_CLOCKS;
    return t * (IS_WIDE ? 420 : 342) / VDP_LINE_CLOCKS;
}

uint16_t KEEPINRAM(VDPReadStatus)(uint32_t now) {
    vdp.half = false;
    if (vdp.isBusy && (int32_t)(now - vdp.busyUntil) >= 0) vdp.isBusy = false;
    const int32_t waiting = (int32_t)(vdp.fifoDone - now);
    const int32_t cost = VDP_LINE_CLOCKS / _Slots(_IsBlank(vdp.line)) * (((vdp.code & 15) == 1) ? 2 : 1);
    const int x = _Across(now);
    const bool hBlank = x >= 28 && x < (IS_WIDE ? 101 : 86);
    const uint8_t sprites = vdp.spriteFlags;
    vdp.spriteFlags = 0;
    return 0x3400 | (waiting <= 0 ? 0x200 : 0) | (waiting > cost * (FIFO_WORDS - 1) ? 0x100 : 0) | (vdp.vFlag ? 0x80 : 0) | (sprites & 0x60) |
           (vdp.isOdd ? 0x10 : 0) | (_IsBlank(vdp.line) ? 8 : 0) | (hBlank ? 4 : 0) | (vdp.isBusy ? 2 : 0) | (vdp.isPAL ? 1 : 0);
}

/**
 * @brief      The counters. They miss some numbers out, to fit in 8 bits.
 */
static uint16_t _Counters(uint32_t now) {
    int line = vdp.line;
    if ((int32_t)(now - vdp.lineTime) >= VDP_LINE_CLOCKS) line = (line + 1) % VDPTotalLines();
    const bool tall = vdp.reg[1] & 8;
    if (vdp.isPAL) { if (line > (tall ? 0x10A : 0x102)) line -= 0x39; } else if (!tall && line > 0xEA) line -= 6;
    if ((vdp.reg[12] & 6) == 6) line = (line << 1) | ((line >> 7) & 1);
    int x = _Across(now);
    if (IS_WIDE) x = (x < 35) ? 0x14A + x : (x < 90) ? 0x1C9 + x - 35 : x - 90;
    else x = (x < 30) ? 0x10A + x : (x < 76) ? 0x1D2 + x - 30 : x - 76;
    return ((line & 0xFF) << 8) | ((x >> 1) & 0xFF);
}

uint16_t KEEPINRAM(VDPReadCounters)(uint32_t now) { return ((vdp.reg[0] & 2) || vdp.isHeld) ? vdp.latched : _Counters(now); }
void VDPLatchCounters(uint32_t now) { vdp.latched = _Counters(now); }

void VDPSeeLight(uint32_t now,int counters) {
    if (counters >= 0) { vdp.latched = counters;vdp.isHeld = true; } else if (vdp.reg[0] & 2) VDPLatchCounters(now);
    vdp.xPending = true;
    if (vdp.reg[11] & 0x08) VDPInterruptChanged();
}

// *******************************************************************************************
//
//                                  Interrupts, lines and frames
//
// *******************************************************************************************

int KEEPINRAM(VDPInterruptLevel)(void) {
    if (vdp.vPending && (vdp.reg[1] & 0x20)) return 6;
    if (vdp.hPending && (vdp.reg[0] & 0x10)) return 4;
    return (vdp.xPending && (vdp.reg[11] & 0x08)) ? 2 : 0;
}

/**
 * @brief      The 68000 is taking an interrupt. The chip isn't told which, so it is the highest that it is asking for now that has
 *             been. (Fatal Rewind turns on the horizontal one, then with the next instruction the vertical one.)
 */
void KEEPINRAM(VDPAcknowledge)(void) {
    const int level = VDPInterruptLevel();
    if (level == 6) vdp.vPending = vdp.vFlag = false; else if (level == 4) vdp.hPending = false; else vdp.xPending = false;
    VDPInterruptChanged();
}

void KEEPINRAM(VDPStartLine)(int line,uint32_t now) {
    vdp.isHeld = false;
    vdp.line = line;vdp.lineTime = now;vdp.lineWaits = line < VDPActiveLines();
    if (line == 0 && vdp.isBusy && (int32_t)(now - vdp.busyUntil) >= 0) vdp.isBusy = false;
    if (line == 0 && (int32_t)(vdp.fifoDone - now) < 0) vdp.fifoDone = now;         // (So it is never long ago, as the time goes round)
    if (line > VDPActiveLines()) { vdp.hCount = vdp.reg[10];return; }                // (Line 0 counts : Lemmings 2 needs an odd one, with 1 in it.)
    if (vdp.hCount-- > 0) return;
    vdp.hCount = vdp.reg[10];
    vdp.hPending = true;
    if (vdp.reg[0] & 0x10) VDPInterruptChanged();
}

void VDPVerticalFlag(void) { vdp.vFlag = true; }

void VDPVerticalInterrupt(void) {
    vdp.vPending = true;
    VDPInterruptChanged();
}

void VDPStartFrame(bool draw) {
    const bool interlaced = vdp.reg[12] & 2;
    vdp.isOdd = interlaced && !vdp.isOdd;
    _Send(VDC_FRAME | (draw ? VDF_DRAW : 0) | (interlaced ? VDF_INTERLACED : 0) | (VDPActiveLines() << 8));
}

/**
 * @brief      Draw a line. With twice the lines (Sonic 2 with two players), a frame should have the odd ones, and the next the even. Here it
 *             is always the even ones : both in the same place flicker, and in places of their own they come apart when anything moves.
 */
void KEEPINRAM(VDPDrawLine)(int line) {
    _Send(VDC_LINE | line);
    vdp.lineWaits = false;
    if (vdp.lateScrolls == 0) return;
    for (int n = 0;n < 40;n++) if ((vdp.lateScrolls >> n) & 1) _Send(VDC_VSRAM | (n << 16) | vdp.vsram[n]);
    vdp.lateScrolls = 0;
}

// *******************************************************************************************
//
//                                      Starting and resetting
//
// *******************************************************************************************

bool VDPInitialise(uint16_t *vram) { vdp.vram = vram;return vram != NULL; }

/**
 * @brief      Turned on. The time goes round every 80 seconds, so what it is waiting for must be from now : with 0, a cartridge put in
 *             later could wait 40 seconds for it.
 */
void VDPReset(bool isPAL,uint32_t now) {
    uint16_t *vram = vdp.vram;
    memset(&vdp,0,sizeof(vdp));
    vdp.vram = vram;vdp.isPAL = isPAL;
    vdp.fifoDone = vdp.busyUntil = vdp.lineTime = now;
    memset(vram,0,VDP_VRAM_WORDS * 2);
    _Send(VDC_FRAME | VDF_RESET);
    vdp.reg[1] = 4;                                                                 // (Mode 5, or it can't be given the rest)
    vdp.reg[12] = 0x81;vdp.reg[15] = 2;
    for (int i = 0;i < 24;i++) _Send(VDC_REGISTER | (i << 8) | vdp.reg[i]);
}

void VDPPokeVRAM(uint32_t a,uint8_t d) { _StoreByte(a,d); }
