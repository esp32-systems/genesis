// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      ym2612_timers.c
//      Purpose :   The YM2612, as the processor sees it : its timers, and whether it is busy.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#include <string.h>
#include "ym2612_module.h"
#include "common_module.h"

#define BUSY_CLOCKS         (32 * 6 * 7)                                            // After each write : 32 of its own cycles

static uint32_t _LengthA(const YM2612TIMERS *t) { return (1024 - t->a) * YM2612_DIVIDE; }
static uint32_t _LengthB(const YM2612TIMERS *t) { return (256 - t->b) * 16 * YM2612_DIVIDE; }

void YM2612TimersReset(YM2612TIMERS *t) { memset(t,0,sizeof(*t)); }

/**
 * @brief      Bring the timers up to date. The mode's bits 0 and 1 run them, and 2 and 3 let them set their flags.
 */
bool KEEPINRAM(YM2612TimersRun)(YM2612TIMERS *t,uint32_t now) {
    bool csm = false;
    if (t->isBusy && (int32_t)(now - t->busyUntil) >= 0) t->isBusy = false;         // (Not left, as the time goes round)
    if ((t->mode & 1) && (int32_t)(now - t->aEnds) >= 0) {
        const uint32_t length = _LengthA(t);
        t->aEnds += ((now - t->aEnds) / length + 1) * length;
        if (t->mode & 4) t->flags |= 1;
        csm = (t->mode & 0xC0) == 0x80;
    }
    if ((t->mode & 2) && (int32_t)(now - t->bEnds) >= 0) {
        const uint32_t length = _LengthB(t);
        t->bEnds += ((now - t->bEnds) / length + 1) * length;
        if (t->mode & 8) t->flags |= 2;
    }
    return csm;
}

void KEEPINRAM(YM2612TimersWrite)(YM2612TIMERS *t,int reg,uint8_t d,uint32_t now) {
    t->busyUntil = now + BUSY_CLOCKS;t->isBusy = true;
    if (reg < 0x24 || reg > 0x27) return;
    YM2612TimersRun(t,now);
    switch (reg) {
        case 0x24:  t->a = (t->a & 3) | (d << 2);break;
        case 0x25:  t->a = (t->a & 0x3FC) | (d & 3);break;
        case 0x26:  t->b = d;break;
        case 0x27:
            if ((d & 1) && !(t->mode & 1)) t->aEnds = now + _LengthA(t);
            if ((d & 2) && !(t->mode & 2)) t->bEnds = now + _LengthB(t);
            if (d & 0x10) t->flags &= ~1;
            if (d & 0x20) t->flags &= ~2;
            t->mode = d;
            break;
    }
}

uint8_t KEEPINRAM(YM2612Status)(YM2612TIMERS *t,uint32_t now) {
    if (t->isBusy && (int32_t)(now - t->busyUntil) >= 0) t->isBusy = false;
    YM2612TimersRun(t,now);
    return t->flags | (t->isBusy ? 0x80 : 0);
}
