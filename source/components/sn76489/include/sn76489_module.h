// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      sn76489_module.h
//      Purpose :   The SN76489 sound generator, as Sega has it in the video chip.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define PSG_MOST            (4095)                                                  // A channel's loudest

void PSGReset(int stepsForEach10);                                                  // Its steps (of 16 cycles) in 10 samples of what it is to make
void PSGWrite(uint8_t d);
void PSGStereo(uint8_t d);                                                          // The Game Gear's : bits 4-7 left, 0-3 right
void PSGRender(int32_t *stereo,int samples);                                        // Adds to left and right
