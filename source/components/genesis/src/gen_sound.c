// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_sound.c
//      Purpose :   From what is written to the sound chips to samples, beside the processors
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      On the board the sound has its own task, on core 1. What the processors write goes in a queue, with the time, and
//      AUDAdvance() says how far it can go. The PC does the same without a task or a queue, at once.
//
//      The chips make samples at the FM chip's own rate : 53267 a second (the YM2612's), or 49716 (the YM2413's). They are
//      made in blocks, as far as the next write. The levels of the Genesis's DAC are written 8000 to 26000 times a second, so
//      those don't end a block : they are put in a table, for each sample.
//
//      Each sample for the output is made from the four around it, and waits in a ring for AUDFill(). That is called by
//      the sound's output, and changes how many are made very slightly, to keep the ring about as full as it should be.
//

#include <stdlib.h>
#include <string.h>
#include "genesis_module.h"
#include "sn76489_module.h"
#include "ym2612_module.h"
#include "ym2413_module.h"
#ifndef RUNTIME
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#define RING            (16384)                                                     // Pairs of samples, a power of 2
#define BEHIND_MS       (45)                                                        // More than a frame and a block
#define MOST_MS         (130)                                                       // Any more, and miss some out
#define MOST_CHANGE     (0.015f)
#define BLOCK           (64)                                                        // The chips' samples made at once, at most
#define PLACE_BITS      (16)                                                        // Of a sample
#define SPLITS          (64)                                                        // Places between two samples that the table has
#define OPLL_CLOCKS     (1080)                                                      // In a sample of the YM2413's : 72 of the Z80's clock
#define PSG_WITH_FM     (42)                                                        // The PSG's steps in 10 samples of the YM2612's
#define PSG_WITH_OPLL   (45)                                                        // and of the YM2413's
#define REG_DAC         (0x2A)
#define REG_DAC_ON      (0x2B)

#define GET(v)          __atomic_load_n(&(v),__ATOMIC_ACQUIRE)
#define SET(v,n)        __atomic_store_n(&(v),n,__ATOMIC_RELEASE)

static int16_t *ring = NULL;
static uint32_t in = 0,out = 0;                                                     // Pairs, ever
static int rate = 48000;
static uint32_t step = 1 << PLACE_BITS;                                             // The chips' samples in one of the output's
static float usualStep = 65536.0f;

// *******************************************************************************************
//
//                                     Making the samples
//
// *******************************************************************************************

static uint32_t soundAt = 0;                                                        // It is made as far as this
static MACHINE machine = MACHINE_GENESIS;
static uint32_t period = YM2612_DIVIDE;                                             // Clocks in a sample
static int32_t mix[BLOCK * 2];
static int16_t dac[BLOCK];
static int waiting = 0;                                                             // Samples that are to be made, but haven't been
static int dacAt = 0,dacLevel = 128;                                                // How far the table is filled, and with what
static bool dacIsOn = false;
static uint8_t opllAddress;
static bool opllIsUsed;
static int32_t last[2][4];                                                          // The last four samples, left and right
static uint32_t place = 0;                                                          // Where the next is, after the second of those
static int16_t between[SPLITS][4];                                                  // How much of each of the four
static float steady[2];

static void _MakeTable(void) {
    for (int i = 0;i < SPLITS;i++) {                                                // A curve through the middle two (Catmull and Rom's)
        const float x = (float)i / SPLITS,x2 = x * x,x3 = x2 * x;
        between[i][0] = (-0.5f * x3 + x2 - 0.5f * x) * 16384;
        between[i][1] = (1.5f * x3 - 2.5f * x2 + 1.0f) * 16384;
        between[i][2] = (-1.5f * x3 + 2.0f * x2 + 0.5f * x) * 16384;
        between[i][3] = (0.5f * x3 - 0.5f * x2) * 16384;
    }
}

static inline __attribute__((always_inline)) int16_t _Finish(int side,const int16_t *k) {
    const int32_t *l = last[side];
    const float s = (float)((l[0] * k[0] + l[1] * k[1] + l[2] * k[2] + l[3] * k[3]) >> 14);
    steady[side] += (s - steady[side]) * 0.0015f;                                   // Nothing below about 12Hz
    const float v = s - steady[side];
    return (v > 32000.0f) ? 32000 : (v < -32000.0f) ? -32000 : v;
}

/**
 * @brief      Add one of the chips' samples, and make any of the output's that are before it.
 */
static inline __attribute__((always_inline)) void _Add(int32_t left,int32_t right) {
    memmove(&last[0][0],&last[0][1],sizeof(int32_t) * 3);memmove(&last[1][0],&last[1][1],sizeof(int32_t) * 3);
    last[0][3] = left;last[1][3] = right;
    for (;place < (1 << PLACE_BITS);place += GET(step)) {
        if (in - GET(out) >= RING) continue;                                        // (Full : it is running flat out.)
        const int16_t *k = between[place >> (PLACE_BITS - 6)];
        int16_t *to = &ring[(in % RING) * 2];
        to[0] = _Finish(0,k);to[1] = _Finish(1,k);
        SET(in,in + 1);
    }
    place -= 1 << PLACE_BITS;
}

/**
 * @brief      Make what is waiting.
 */
static void KEEPINRAM(_Make)(void) {
    if (waiting == 0) return;
    const int n = waiting;
    memset(mix,0,n * 2 * sizeof(int32_t));
    if (machine == MACHINE_GENESIS) {
        for (;dacAt < n;dacAt++) dac[dacAt] = dacLevel;
        YM2612Render(mix,n,dacIsOn ? dac : NULL);
        PSGRender(mix,n);
        for (int i = 0;i < n * 2;i++) mix[i] = (mix[i] * 11) >> 4;                  // (6 channels of +-8191, and 4 of 4095)
    } else {
        PSGRender(mix,n);
        if (opllIsUsed) {
            static int32_t fm[BLOCK];
            memset(fm,0,n * sizeof(int32_t));
            FMCRender(fm,n);
            for (int i = 0;i < n;i++) { mix[i*2] += fm[i] * 2;mix[i*2+1] += fm[i] * 2; }
        }
        for (int i = 0;i < n * 2;i++) mix[i] = (mix[i] * 20) >> 4;
    }
    for (int i = 0;i < n;i++) _Add(mix[i*2],mix[i*2+1]);
    waiting = dacAt = 0;
}

/**
 * @brief      There are samples to be made as far as a time.
 */
static void KEEPINRAM(_Run)(uint32_t until) {
    int32_t left = (int32_t)(until - soundAt);
    while (left >= (int32_t)period) {
        int n = left / period;
        if (n > BLOCK - waiting) n = BLOCK - waiting;
        waiting += n;soundAt += n * period;left -= n * period;
        if (waiting == BLOCK) _Make();
    }
}

static void _Start(int which,bool isPAL,uint32_t now) {
    _Make();
    machine = which;
    const bool isGenesis = machine == MACHINE_GENESIS;
    period = isGenesis ? YM2612_DIVIDE : OPLL_CLOCKS;
    usualStep = (float)(isPAL ? MCH_CLOCK_PAL : MCH_CLOCK_NTSC) / period / rate * (1 << PLACE_BITS);
    SET(step,(uint32_t)usualStep);
    PSGReset(isGenesis ? PSG_WITH_FM : PSG_WITH_OPLL);
    YM2612Reset();FMCReset();
    dacIsOn = opllIsUsed = false;dacLevel = 128;opllAddress = 0;
    soundAt = now;
}

static void KEEPINRAM(_Write)(int what,uint8_t reg,uint8_t d,uint32_t now) {
    if (what == SOUND_FM && reg == REG_DAC) {
        if (dacIsOn) for (;dacAt < waiting;dacAt++) dac[dacAt] = dacLevel;
        dacLevel = d;
        return;
    }
    if (what == SOUND_OPLL_ADDRESS) { opllAddress = d;return; }
    _Make();
    switch (what) {
        case SOUND_FM:
            if (reg == 0xFF) { YM2612Reset();dacIsOn = false;break; }
            if (reg == REG_DAC_ON) dacIsOn = d >> 7;
            YM2612Write(reg,d);break;
        case SOUND_FM2:     YM2612Write((reg == 0xFF) ? YM2612_CSM : 0x100 | reg,d);break;
        case SOUND_PSG:     PSGWrite(d);break;
        case SOUND_STEREO:  PSGStereo(d);break;
        case SOUND_OPLL:    opllIsUsed = true;if (opllAddress <= 0x38) FMCWrite(opllAddress,d);break;
        case SOUND_START:   _Start(reg,d,now);break;
    }
}

int AUDTake(int16_t *stereo,int most) {
    int count = 0;
    for (;count < most && out != GET(in);count++) { memcpy(stereo,&ring[(out % RING) * 2],4);stereo += 2;SET(out,out + 1); }
    return count;
}

void AUDFill(int16_t *stereo,int frames) {
    static float average = 0.0f,left = 0.0f,right = 0.0f;
    static bool isWaiting = true;
    const int usual = rate * BEHIND_MS / 1000;
    const int ready = GET(in) - out;
    if (ready > rate * MOST_MS / 1000) { SET(out,out + ready - usual);average = usual; } // Faster than real
    if (isWaiting && ready >= usual) { isWaiting = false;average = usual; }
    average += ((float)ready - average) * 0.02f;
    float change = (average - usual) / usual * MOST_CHANGE * 2;
    change = (change > MOST_CHANGE) ? MOST_CHANGE : (change < -MOST_CHANGE) ? -MOST_CHANGE : change;
    SET(step,(uint32_t)(usualStep * (1.0f + change)));
    for (;frames > 0;frames--) {
        if (out == GET(in)) isWaiting = true;
        if (!isWaiting) { left = ring[(out % RING) * 2];right = ring[(out % RING) * 2 + 1];SET(out,out + 1); }
        else { left *= 0.995f;right *= 0.995f; }                                    // (Stopped : it goes quietly.)
        *stereo++ = left;*stereo++ = right;
    }
}

// *******************************************************************************************
//
//                                  Beside the processors
//
// *******************************************************************************************

#ifdef RUNTIME

static bool _QueueInitialise(void) { return true; }
void AUDAdvance(uint32_t now) { _Run(now);_Make(); }
void AUDWrite(SOUND what,uint8_t reg,uint8_t data,uint32_t now) { _Run(now);_Write(what,reg,data,now); }

#else

#define EVENTS          (8192)                                                      // A power of 2
#define SOUND_CORE      (1)
#define SOUND_PRIORITY  (4)                                                         // Above drawing : a picture can be missed out, but a gap in the sound is heard

typedef struct { uint32_t time;uint8_t what,reg,data; } EVENT;

static EVENT *events;
static uint32_t eventsIn = 0,eventsOut = 0;                                         // Ever
static uint32_t reached = 0,done = 0;                                               // How far the processors have got, and this
static bool sleeping = false;
static TaskHandle_t task = NULL;

static void KEEPINRAM(_Work)(void) {
    while (true) {
        const uint32_t to = GET(reached);
        if (eventsOut != GET(eventsIn)) {
            const EVENT *e = &events[eventsOut % EVENTS];
            _Run(e->time);_Write(e->what,e->reg,e->data,e->time);
            SET(eventsOut,eventsOut + 1);
            continue;
        }
        if (to == done) { _Make();return; }
        _Run(to);
        if (eventsOut == GET(eventsIn)) SET(done,to);                               // (Or something came for before then : again)
    }
}

static void KEEPINRAM(_Task)(void *arg) {
    while (true) {
        _Work();
        SET(sleeping,true);
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        if (GET(reached) == done && eventsOut == GET(eventsIn)) ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        SET(sleeping,false);
    }
}

static void KEEPINRAM(_Wake)(void) {
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (GET(sleeping)) xTaskNotifyGive(task);
}

void KEEPINRAM(AUDAdvance)(uint32_t now) { SET(reached,now);_Wake(); }

void KEEPINRAM(AUDWrite)(SOUND what,uint8_t reg,uint8_t data,uint32_t now) {
    if (eventsIn - GET(eventsOut) >= EVENTS) { _Wake();while (eventsIn - GET(eventsOut) >= EVENTS) { } }
    events[eventsIn % EVENTS] = (EVENT){ now,what,reg,data };
    SET(eventsIn,eventsIn + 1);
}

static bool _QueueInitialise(void) {
    events = MCHAllocate(EVENTS * sizeof(EVENT),false);
    if (events == NULL) return false;
    xTaskCreatePinnedToCore(_Task,"chips",4096,NULL,SOUND_PRIORITY,&task,SOUND_CORE);
    return true;
}

#endif

bool AUDInitialise(int sampleRate) {
    ring = MCHAllocate(RING * 2 * sizeof(int16_t),false);
    rate = sampleRate;
    _MakeTable();
    return ring != NULL && _QueueInitialise();
}
