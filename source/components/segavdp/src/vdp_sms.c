// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      vdp_sms.c
//      Purpose :   The Master System's video chip, as the processor sees it.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Written from Charles MacDonald's description of the chip. As with the Genesis's, the picture is drawn elsewhere,
//      from a list of what is written (segavdp_module.h). But programs look at the flags for sprites that touch, and
//      too many on a line, so those are worked out here, as each line is asked for.
//

#include <string.h>
#include "segavdp_module.h"
#include "common_module.h"

SMSVDPSTATE smsvdp;

#define REG(n)          (smsvdp.reg[n])
#define VRAM_SIZE       (0x4000)
#define MEMORY(a)       (((uint8_t *)vdp.vram)[((a) & (VRAM_SIZE - 1)) ^ 1])

static inline void _Send(uint32_t command) { *VDPReserve(1) = command;VDPCommit(1); }

static void KEEPINRAM(_Store)(uint16_t a,uint8_t d) {
    a &= VRAM_SIZE - 1;
    MEMORY(a) = d;
    _Send(((uint32_t)(a >> 1) << 16) | vdp.vram[a >> 1]);
}

/**
 * @brief      How many lines the picture has. Only the second sort of chip can do more than 192.
 */
int KEEPINRAM(SVDActiveLines)(void) {
    if (!smsvdp.canBeTall || (REG(0) & 6) != 6) return 192;
    return ((REG(1) & 0x18) == 0x10) ? 224 : ((REG(1) & 0x18) == 0x08) ? 240 : 192;
}
int SVDTotalLines(void) { return smsvdp.isPAL ? 313 : 262; }

// *******************************************************************************************
//
//                                          The ports
//
// *******************************************************************************************

void KEEPINRAM(SVDWriteData)(uint8_t d) {
    smsvdp.half = false;smsvdp.buffer = d;
    if (smsvdp.code != 3) _Store(smsvdp.address,d);
    else if (smsvdp.isGameGear) {                                                   // 12 bits : both bytes go in with the second
        const int n = (smsvdp.address >> 1) & 31;
        if (smsvdp.address & 1) _Send(VDC_CRAM | (n << 16) | smsvdp.cramLow | ((d & 15) << 8)); else smsvdp.cramLow = d;
        smsvdp.cram[smsvdp.address & 63] = d;
    } else {
        const int n = smsvdp.address & 31;
        smsvdp.cram[n] = d & 0x3F;
        _Send(VDC_CRAM | (n << 16) | (d & 0x3F));
    }
    smsvdp.address = (smsvdp.address + 1) & (VRAM_SIZE - 1);
}

void KEEPINRAM(SVDWriteControl)(uint8_t d) {
    if (!smsvdp.half) {
        smsvdp.half = true;smsvdp.first = d;
        smsvdp.address = (smsvdp.address & 0x3F00) | d;
        return;
    }
    smsvdp.half = false;
    smsvdp.code = d >> 6;
    smsvdp.address = ((d & 0x3F) << 8) | smsvdp.first;
    if (smsvdp.code == 0) { smsvdp.buffer = MEMORY(smsvdp.address);smsvdp.address = (smsvdp.address + 1) & (VRAM_SIZE - 1); }
    if (smsvdp.code == 2 && (d & 15) <= 10) {
        REG(d & 15) = smsvdp.first;
        _Send(VDC_REGISTER | ((d & 15) << 8) | smsvdp.first);
        SVDInterruptChanged();
    }
}

uint8_t KEEPINRAM(SVDReadData)(void) {
    const uint8_t d = smsvdp.buffer;
    smsvdp.half = false;
    smsvdp.buffer = MEMORY(smsvdp.address);
    smsvdp.address = (smsvdp.address + 1) & (VRAM_SIZE - 1);
    return d;
}

/**
 * @brief      The status. An instruction may have begun before the picture ended, and read this after : it sees that before there
 *             can be an interrupt. Some programs wait for it with interrupts on, so only go on because of that. (Zool, Sega Chess.)
 */
uint8_t KEEPINRAM(SVDReadStatus)(uint32_t now) {
    if (smsvdp.line == SVDActiveLines() && (int32_t)(now - smsvdp.lineTime) >= VDP_LINE_CLOCKS && !smsvdp.hasEnded) {
        smsvdp.status |= 0x80;smsvdp.hasEnded = true;
    }
    const uint8_t d = smsvdp.status | ((REG(0) & 4) ? 0x1F : 0);
    smsvdp.half = false;
    smsvdp.status &= 0x1F;smsvdp.linePending = false;
    SVDInterruptChanged();
    return d;
}

/**
 * @brief      The line counter. It misses some numbers out, to fit in 8 bits.
 */
uint8_t KEEPINRAM(SVDReadLine)(void) {
    const int line = smsvdp.line,lines = SVDActiveLines();
    if (smsvdp.isPAL) return (line > (lines == 192 ? 0xF2 : lines == 224 ? 0x102 : 0x10A)) ? line - 0x39 : line;
    return (lines == 240) ? line : (line > (lines == 192 ? 0xDA : 0xEA)) ? line - 6 : line;
}

bool KEEPINRAM(SVDInterrupt)(void) { return ((smsvdp.status & 0x80) && (REG(1) & 0x20)) || (smsvdp.linePending && (REG(0) & 0x10)); }

// *******************************************************************************************
//
//                                      Lines and frames
//
// *******************************************************************************************

void KEEPINRAM(SVDStartLine)(int line) {
    const int lines = SVDActiveLines();
    smsvdp.line = line;
    if (line <= lines) {
        if (smsvdp.lineCount-- == 0) { smsvdp.lineCount = REG(10);smsvdp.linePending = true; }
    } else smsvdp.lineCount = REG(10);
    if (line == lines + 1 && !smsvdp.hasEnded) smsvdp.status |= 0x80;
    if (line == lines + 1) smsvdp.hasEnded = false;
    SVDInterruptChanged();
}

void SVDStartFrame(bool draw) {
    smsvdp.vScroll = REG(9);
    _Send(VDC_FRAME | VDF_SMS | (smsvdp.isGameGear ? VDF_GAMEGEAR : 0) | (draw ? VDF_DRAW : 0) | (SVDActiveLines() << 8));
}

/**
 * @brief      Mark a sprite's pixels on the line.
 *
 * @return     true if any were marked already
 */
static bool _Mark(uint32_t *taken,int x,uint32_t bits,int width) {                  // The first is the top one of 32 bits
    bool touched = false;
    if (x < 0) { bits <<= -x;x = 0; }
    if (x > 255) return false;
    const int n = x >> 5,s = x & 31;
    const uint32_t a = bits >> s,b = s ? bits << (32 - s) : 0;
    touched = (taken[n] & a) != 0;
    taken[n] |= a;
    if (n < 7) { touched |= (taken[n+1] & b) != 0;taken[n+1] |= b; }
    return touched;
}
static uint32_t _Double(uint32_t b) {                                               // Each of the top 16 bits twice
    uint32_t v = 0;
    for (int i = 0;i < 16;i++) if (b & (0x80000000u >> i)) v |= 0xC0000000u >> (i * 2);
    return v;
}

static void KEEPINRAM(_CheckSprites)(int line) {
    const bool isNew = REG(0) & 4,isBig = REG(1) & 2,isDouble = REG(1) & 1;
    const int most = isNew ? 8 : 4,sprites = isNew ? 64 : 32;
    const int height = isNew ? (isBig ? 16 : 8) : (isBig ? 16 : 8);
    const bool canEnd = SVDActiveLines() == 192;
    const uint32_t table = isNew ? (REG(5) & 0x7E) << 7 : (REG(5) & 0x7F) << 7;
    uint32_t taken[8] = { 0 };
    int found = 0;
    for (int i = 0;i < sprites;i++) {
        const uint32_t at = isNew ? table + i : table + i * 4;
        const uint8_t y = MEMORY(at);
        if (y == 0xD0 && canEnd) break;
        int row = line - (y + 1);
        if (y >= 0xF0 || (!isNew && y > 0xD0)) row += 256;
        if (row < 0 || row >= (height << isDouble)) continue;
        row >>= isDouble;
        if (found++ == most) {
            if (isNew || !(smsvdp.status & 0x40)) smsvdp.status = (smsvdp.status & 0xE0) | 0x40 | (isNew ? 0 : i);
            break;
        }
        if (smsvdp.status & 0x20) continue;                                         // (Nothing more to find)
        uint32_t bits;
        int x;
        if (isNew) {
            const uint32_t a = table + 0x80 + i * 2;
            x = MEMORY(a) - ((REG(0) & 8) ? 8 : 0);
            uint32_t tile = MEMORY(a + 1) | ((REG(6) & 4) << 6);
            if (isBig) tile &= ~1;
            const uint32_t p = tile * 32 + row * 4;
            bits = (uint32_t)(MEMORY(p) | MEMORY(p + 1) | MEMORY(p + 2) | MEMORY(p + 3)) << 24;
        } else {
            x = MEMORY(at + 1) - ((MEMORY(at + 3) & 0x80) ? 32 : 0);
            uint32_t tile = MEMORY(at + 2);
            if (isBig) tile &= ~3;
            const uint32_t p = ((REG(6) & 7) << 11) + tile * 8 + row;
            bits = ((uint32_t)MEMORY(p) << 24) | (isBig ? (uint32_t)MEMORY(p + 16) << 16 : 0);
        }
        if (isDouble) bits = _Double(bits);
        if (bits != 0 && _Mark(taken,x,bits,0)) smsvdp.status |= 0x20;
    }
}

void KEEPINRAM(SVDDrawLine)(int line) {
    if ((REG(1) & 0x40) && ((REG(0) & 4) || !(REG(1) & 0x10))) _CheckSprites(line);
    _Send(VDC_LINE | line);
}

void SVDReset(bool isPAL,bool isGameGear,bool canBeTall) {
    memset(&smsvdp,0,sizeof(smsvdp));
    smsvdp.isPAL = isPAL;smsvdp.isGameGear = isGameGear;smsvdp.canBeTall = canBeTall;
    memset(vdp.vram,0,VRAM_SIZE);
    _Send(VDC_FRAME | VDF_RESET);
    //
    //      As the console's own program leaves it. (There is none here.)
    //
    static const uint8_t usual[11] = { 0x36,0x80,0xFF,0xFF,0xFF,0xFF,0xFB,0,0,0,0xFF };
    for (int i = 0;i < 11;i++) { REG(i) = usual[i];_Send(VDC_REGISTER | (i << 8) | usual[i]); }
}
