// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      sn76489.c
//      Purpose :   The SN76489 sound generator, as Sega has it in the video chip.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Three square waves, and noise. Sega's differs from Texas Instruments' : the noise comes from 16 bits, not 15, of which bits 0 and 3 are
//      used, and a tone of 0 is the same as 1.
//
//      It counts at a sixteenth of its clock, 223722 times a second, so there are 4 or 5 of its steps in a sample. What is heard is
//      the average over them. A tone of 1 is always high, as it is too high to hear : programs play speech with it, by changing its volume.
//

#include <string.h>
#include "sn76489_module.h"
#include "common_module.h"

#define NOISE           (3)
#define NOISE_START     (0x8000)

static uint16_t tones[4];                                                           // The noise's is its control
static uint8_t volumes[4];                                                          // 15 is off
static int counts[4];
static int high[4];                                                                 // 1 or 0
static bool noiseHalf;                                                              // The noise moves every other time
static uint16_t noise;
static int latched;                                                                 // Channel * 2, + 1 for its volume
static uint8_t sides = 0xFF;
static int stepsIn10 = 42,part;

static const uint16_t levels[16] = { 4095,3253,2584,2052,1630,1295,1029,817,649,516,410,325,258,205,163,0 }; // 2dB each

void PSGReset(int stepsForEach10) {
    memset(tones,0,sizeof(tones));memset(counts,0,sizeof(counts));memset(high,0,sizeof(high));
    memset(volumes,15,sizeof(volumes));
    noise = NOISE_START;latched = 0;sides = 0xFF;part = 0;stepsIn10 = stepsForEach10;noiseHalf = false;
}

void PSGStereo(uint8_t d) { sides = d; }

void PSGWrite(uint8_t d) {
    if (d & 0x80) latched = (d >> 4) & 7;
    const int c = latched >> 1;
    if (latched & 1) { volumes[c] = d & 15;return; }
    if (c == NOISE) { tones[NOISE] = d & 7;noise = NOISE_START;return; }
    if (d & 0x80) tones[c] = (tones[c] & 0x3F0) | (d & 15); else tones[c] = (tones[c] & 15) | ((d & 0x3F) << 4);
}

static inline int _NoisePeriod(void) {
    const int n = tones[NOISE] & 3;
    return (n < 3) ? 16 << n : tones[2];
}

void KEEPINRAM(PSGRender)(int32_t *stereo,int samples) {
    if ((volumes[0] & volumes[1] & volumes[2] & volumes[3]) == 15) {                // Nothing is heard, so nobody will know where it was.
        part = (part + samples * stepsIn10) % 10;
        return;
    }
    for (int i = 0;i < samples;i++) {
        part += stepsIn10;
        const int steps = part / 10;
        part -= steps * 10;
        int left = 0,right = 0;
        for (int c = 0;c < 4;c++) {
            const int period = (c == NOISE) ? _NoisePeriod() : tones[c];
            int sum = 0;
            if (c < NOISE && period <= 1) sum = steps;
            else {
                int n = steps;
                while (n > 0) {                                                     // From one change to the next
                    if (counts[c] <= 0) {
                        counts[c] = period ? period : 1;
                        if (c < NOISE) high[c] ^= 1;
                        else if ((noiseHalf = !noiseHalf)) {
                            high[c] = noise & 1;
                            const int in = (tones[NOISE] & 4) ? ((noise ^ (noise >> 3)) & 1) : (noise & 1);
                            noise = (noise >> 1) | (in << 15);
                        }
                    }
                    const int go = (counts[c] < n) ? counts[c] : n;
                    if (high[c]) sum += go;
                    counts[c] -= go;n -= go;
                }
            }
            const int v = levels[volumes[c]] * sum / steps;
            if (sides & (0x10 << c)) left += v;
            if (sides & (1 << c)) right += v;
        }
        stereo[i*2] += left;stereo[i*2+1] += right;
    }
}
