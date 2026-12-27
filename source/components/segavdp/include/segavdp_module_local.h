// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      segavdp_module_local.h
//      Purpose :   Sega's video chips : what the files of the drawing share.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#pragma once

#include "segavdp_module.h"
#include "common_module.h"

typedef struct {
    uint16_t *vram;                                                                 // 64K, words as the processor has them. Byte a is a ^ 1
    uint8_t reg[32];
    uint16_t cram[64],vsram[64];
    uint32_t colours[VDP_COLOURS];                                                  // $RRGGBB
    uint32_t version;                                                               // of those
    bool coloursChanged;
    int flags;                                                                      // VDF_
    uint8_t vScroll;                                                                // The Master System's, at the frame's start
} VDPDRAWING;

extern VDPDRAWING vdpd;

void VDDColours(void);                                                              // Work them out again
void VDDLine4(int line,uint8_t *pixels);                                            // The Master System's
void VDDColours4(void);
void VDDInitialise4(void);

#define VDPBYTE(a)      (((const uint8_t *)vdpd.vram)[(a) ^ 1])
