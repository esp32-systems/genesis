// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      ym2612.c
//      Purpose :   The YM2612 (OPN2) FM sound chip.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Written from Yamaha's YM2608 application manual, whose FM part is the same, Sega's own manual, and what Nemesis and
//      others have measured of the chip.
//
//      There are 6 channels of 4 operators. An operator is a sine wave, whose level follows an envelope, and whose phase can be
//      moved by another's output : which one is the channel's algorithm. The first also moves its own.
//
//      Levels are attenuations, so that adding multiplies : the envelope's are 1/64ths of a halving, from 0 to 1023, and the
//      sine's 1/256ths. A table turns the sum into a sample, of 14 bits with its sign.
//
//      The chip does the operators in the order 1, 3, 2, 4, one after another. So where 2 moves 3, it is by what
//      2 was a sample ago.
//
//      The sound is made a channel at a time, for as many samples as there are until something is written. A channel that is silent
//      is missed out. Everything for a note is worked out when it is written, so there is little in the loop.
//

#include <math.h>
#include <string.h>
#include "ym2612_module.h"
#include "common_module.h"

#define CHANNELS            (6)
#define OPERATORS           (4)
#define QUIET               (0x3FF)                                                 // The envelope's lowest
#define PHASE_BITS          (20)                                                    // The top 10 choose where in the wave
#define SPECIAL             (2)                                                     // The channel whose operators can have their own pitch

typedef enum { ATTACK,DECAY,SUSTAIN,RELEASE } STAGE;

typedef struct {
    uint32_t phase,step;                                                            // Where in the wave, and how much more each sample
    int envelope;                                                                   // 0 to QUIET
    int level;                                                                      // The one it is set to (TL), as the envelope's
    int out;                                                                        // Its last sample
    uint8_t stage;
    bool isOn;                                                                      // Its key
    bool isInverted;                                                                // SSG-EG's
    bool trembles;                                                                  // The LFO changes its level
    uint8_t shape;                                                                  // SSG-EG's 4 bits
    uint8_t shift,row;                                                              // How fast this stage is
    uint8_t rates[4];                                                               // For each stage, as written, 0-31
    uint8_t keyScale;                                                               // 0-3
    uint8_t detune,multiple;
    int sustain;                                                                    // The envelope where decay ends
} OPERATOR;

typedef struct {
    OPERATOR op[OPERATORS];                                                         // 1, 2, 3, 4
    int before;                                                                     // Operator 1's sample before last
    uint16_t pitch;                                                                 // 11 bits
    uint8_t octave;
    uint8_t algorithm,feedback;
    uint8_t tremolo,vibrato;                                                        // How much the LFO does, 0-3 and 0-7
    int left,right;                                                                 // -1 or 0
} CHANNEL;

static CHANNEL channels[CHANNELS];
static uint8_t pitchHigh[2],specialHigh;                                            // Kept until the low half is written
static struct { uint16_t pitch;uint8_t octave; } special[3];                        // For operators 1 to 3
static uint8_t mode;                                                                // $27 : the top two bits
static bool dacOn;
static uint8_t dacLevel;
static int lfoRate = -1;                                                            // -1 off
static int lfoCount,lfoWait;                                                        // Its place, 0-127, and samples until the next
static int envelopeCount,envelopeWait;

static uint16_t sine[1024];                                                         // As an attenuation, * 2, and 1 if it is negative
static uint16_t power[256];                                                         // 2 ^ -(n/256), * 8188
static uint8_t steps[20][8];                                                        // What the envelope moves by, for each row

static const uint8_t lfoPeriods[8] = { 108,77,71,67,62,44,8,5 };                    // Samples for each of its 128 steps

// *******************************************************************************************
//
//                                          Tables
//
// *******************************************************************************************

static void _MakeTables(void) {
    for (int i = 0;i < 1024;i++) {
        const double s = sin((2 * (i & 255) + 1) * M_PI / 1024 + ((i & 256) ? M_PI / 2 : 0));
        sine[i] = ((int)(-log2(s) * 256 + 0.5) << 1) | (i >> 9);
    }
    for (int i = 0;i < 256;i++) power[i] = (int)(pow(2,-(i + 1) / 256.0) * 2048 + 0.5) << 2;
    //
    //      In 8 steps, a rate moves the envelope by 4 for its lowest two bits as 0, then 5, 6 and 7. The faster
    //      ones do more each time.
    //
    static const uint8_t slow[4] = { 0xAA,0xBA,0xEE,0xFE };                         // Bit n : move at step n
    static const uint8_t more[4] = { 0,0x88,0xAA,0xEE };
    memset(steps,0,sizeof(steps));
    for (int row = 0;row < 4;row++) for (int i = 0;i < 8;i++) {
        steps[row][i] = (slow[row] >> i) & 1;
        for (int fast = 0;fast < 3;fast++) steps[4 + fast * 4 + row][i] = (1 << fast) << ((more[row] >> i) & 1);
    }
    for (int i = 0;i < 8;i++) steps[16][i] = 8;                                     // The fastest. 17 is never.
}
#define ROW_NEVER           (17)
#define ROW_FASTEST         (16)

// *******************************************************************************************
//
//                                      Working out a note
//
// *******************************************************************************************

static int _KeyCode(int pitch,int octave) {                                         // 0-31
    const int f11 = (pitch >> 10) & 1,f10 = (pitch >> 9) & 1,f9 = (pitch >> 8) & 1,f8 = (pitch >> 7) & 1;
    return (octave << 2) | (f11 << 1) | (f11 ? (f10 | f9 | f8) : (f10 & f9 & f8));
}

static void _GetPitch(int c,int o,int *pitch,int *octave) {
    if (c == SPECIAL && (mode & 0xC0) && o < 3) { *pitch = special[o].pitch;*octave = special[o].octave; }
    else { *pitch = channels[c].pitch;*octave = channels[c].octave; }
}

static uint32_t _Step(const OPERATOR *p,int pitch2,int octave,int code) {           // (The pitch has another bit, for the vibrato.)
    static const uint8_t detunes[4][32] = {                                         // From Yamaha's manual
        { 0 },
        { 0,0,0,0,1,1,1,1,1,1,1,1,2,2,2,2,2,3,3,3,4,4,4,5,5,6,6,7,8,8,8,8 },
        { 1,1,1,1,2,2,2,2,2,3,3,3,4,4,4,5,5,6,6,7,8,8,9,10,11,12,13,14,16,16,16,16 },
        { 2,2,2,2,2,3,3,3,4,4,4,5,5,6,6,7,8,8,9,10,11,12,13,14,16,17,19,20,22,22,22,22 }
    };
    int step = ((uint32_t)pitch2 << octave) >> 2;
    const int d = detunes[p->detune & 3][code];
    step = (step + ((p->detune & 4) ? -d : d)) & 0x1FFFF;
    return p->multiple ? (step * p->multiple) & 0xFFFFF : step >> 1;
}

static void _SetSpeed(OPERATOR *p,int code) {                                       // Of the stage it is in
    const int r = p->rates[p->stage];
    int rate = r * 2 + (code >> (3 - p->keyScale));
    if (rate > 63) rate = 63;
    if (r == 0 || rate < 2) { p->shift = 0;p->row = ROW_NEVER; }
    else if (rate < 48) { p->shift = 11 - (rate >> 2);p->row = rate & 3; }
    else if (rate < 60) { p->shift = 0;p->row = 4 + (rate - 48); }
    else { p->shift = 0;p->row = ROW_FASTEST; }
}
static bool _IsInstant(const OPERATOR *p,int code) { return p->rates[ATTACK] * 2 + (code >> (3 - p->keyScale)) >= 62; }

/**
 * @brief      Something has changed for a channel's notes.
 */
static void _Update(int c) {
    for (int o = 0;o < OPERATORS;o++) {
        int pitch,octave;
        _GetPitch(c,o,&pitch,&octave);
        const int code = _KeyCode(pitch,octave);
        channels[c].op[o].step = _Step(&channels[c].op[o],pitch * 2,octave,code);
        _SetSpeed(&channels[c].op[o],code);
    }
}

static int _Code(int c,int o) { int pitch,octave;_GetPitch(c,o,&pitch,&octave);return _KeyCode(pitch,octave); }

static void _Stage(OPERATOR *p,int stage,int code) { p->stage = stage;_SetSpeed(p,code); }

static void _Attack(OPERATOR *p,int code) {
    if (!_IsInstant(p,code)) { _Stage(p,ATTACK,code);return; }
    p->envelope = 0;
    _Stage(p,(p->sustain == 0) ? SUSTAIN : DECAY,code);
}

static void _Key(int c,int o,bool on) {
    OPERATOR *p = &channels[c].op[o];
    if (p->isOn == on) return;
    const int code = _Code(c,o);
    p->isOn = on;
    if (on) {
        p->phase = 0;
        p->isInverted = (p->shape & 12) == 12;
        _Attack(p,code);
    } else {
        if (p->isInverted) p->envelope = (0x200 - p->envelope) & QUIET;             // It goes on from what was heard.
        p->isInverted = false;
        _Stage(p,RELEASE,code);
    }
}

// *******************************************************************************************
//
//                                      What is written
//
// *******************************************************************************************

static void _WriteOperator(int c,int o,int reg,uint8_t d) {
    OPERATOR *p = &channels[c].op[o];
    switch (reg >> 4) {
        case 3:     p->multiple = d & 15;p->detune = (d >> 4) & 7;break;
        case 4:     p->level = (d & 0x7F) << 3;return;
        case 5:     p->rates[ATTACK] = d & 31;p->keyScale = d >> 6;break;
        case 6:     p->rates[DECAY] = d & 31;p->trembles = d & 0x80;break;
        case 7:     p->rates[SUSTAIN] = d & 31;break;
        case 8:     p->rates[RELEASE] = ((d & 15) << 1) | 1;p->sustain = ((d >> 4) == 15) ? 0x3E0 : (d >> 4) << 5;break;
        case 9:     p->shape = d & 15;if (p->isOn) p->isInverted = (d & 12) == 12;return;
    }
    _Update(c);
}

static void _WriteChannel(int c,int half,int reg,uint8_t d) {
    CHANNEL *h = &channels[c];
    const int n = reg & 3;
    switch (reg & 0xFC) {
        case 0xA0:  h->pitch = ((pitchHigh[half] & 7) << 8) | d;h->octave = (pitchHigh[half] >> 3) & 7;_Update(c);break;
        case 0xA4:  pitchHigh[half] = d;break;
        case 0xA8:                                                                  // 1, 2, 3 : $A9, $AA, $A8
            if (half == 0) {
                const int o = (n == 0) ? 2 : n - 1;
                special[o].pitch = ((specialHigh & 7) << 8) | d;special[o].octave = (specialHigh >> 3) & 7;
                _Update(SPECIAL);
            }
            break;
        case 0xAC:  if (half == 0) specialHigh = d;break;
        case 0xB0:  h->algorithm = d & 7;h->feedback = (d >> 3) & 7;break;
        case 0xB4:  h->left = (d & 0x80) ? -1 : 0;h->right = (d & 0x40) ? -1 : 0;h->tremolo = (d >> 4) & 3;h->vibrato = d & 7;break;
    }
}

void YM2612Write(int reg,uint8_t d) {
    if (reg == YM2612_CSM) {                                                        // On, and off again
        for (int o = 0;o < OPERATORS;o++) if (!channels[SPECIAL].op[o].isOn) { _Key(SPECIAL,o,true);_Key(SPECIAL,o,false); }
        return;
    }
    const int half = reg >> 8;
    reg &= 0xFF;
    if (reg >= 0x30) {
        if ((reg & 3) == 3 || reg > 0xB6) return;
        const int c = half * 3 + (reg & 3);
        static const uint8_t order[4] = { 0,2,1,3 };                                // 1, 3, 2, 4 as they are written
        if (reg < 0xA0) _WriteOperator(c,order[(reg >> 2) & 3],reg,d); else _WriteChannel(c,half,reg,d);
        return;
    }
    if (half) return;
    switch (reg) {
        case 0x22:  lfoRate = (d & 8) ? d & 7 : -1;if (lfoRate < 0) lfoCount = lfoWait = 0;break;
        case 0x27:  if ((mode ^ d) & 0xC0) { mode = d;_Update(SPECIAL); }break;
        case 0x28:
            if ((d & 3) != 3) for (int o = 0;o < OPERATORS;o++) _Key((d & 3) + ((d & 4) ? 3 : 0),o,d & (0x10 << o));
            break;
        case 0x2A:  dacLevel = d;break;
        case 0x2B:  dacOn = d & 0x80;break;
    }
}

bool YM2612DACIsOn(void) { return dacOn; }

// *******************************************************************************************
//
//                                          The envelope
//
// *******************************************************************************************

/**
 * @brief      SSG-EG, once the envelope is halfway : it starts again, or holds.
 *
 *             The shape's bits are 4 inverted, 2 alternate, 1 hold.
 */
static void _Shape(OPERATOR *p,int code) {
    if (p->shape & 2) { if (!(p->shape & 1)) p->isInverted = !p->isInverted; else p->isInverted = !(p->shape & 4); }
    else if (!(p->shape & 1)) p->phase = 0;
    if (!(p->shape & 1)) _Attack(p,code);
    else if (p->stage != ATTACK && !p->isInverted) p->envelope = QUIET;
}

static inline __attribute__((always_inline)) void _Envelope(OPERATOR *p,int c,int o,int count) {
    if (count & ((1 << p->shift) - 1)) return;
    const int by = steps[p->row][(count >> p->shift) & 7];
    if (by == 0) return;
    if (p->stage == ATTACK) {
        p->envelope += (~p->envelope * by) >> 4;
        if (p->envelope <= 0) { p->envelope = 0;_Stage(p,(p->sustain == 0) ? SUSTAIN : DECAY,_Code(c,o)); }
        return;
    }
    if (p->shape & 8) { if (p->envelope < 0x200) p->envelope += by * 4; }           // (Four times as fast)
    else p->envelope += by;
    if (p->envelope > QUIET) p->envelope = QUIET;
    if (p->stage == DECAY && p->envelope >= p->sustain) _Stage(p,SUSTAIN,_Code(c,o));
}

// *******************************************************************************************
//
//                                          The sound
//
// *******************************************************************************************

/**
 * @brief      An operator's sample.
 *
 * @param[in]  move  What its phase is moved by
 */
static inline __attribute__((always_inline)) int _Operator(OPERATOR *p,int move,int more) {
    const uint32_t s = sine[((p->phase >> 10) + move) & 1023];
    const int e = ((p->isInverted ? (0x200 - p->envelope) & QUIET : p->envelope) + p->level + more) << 2;
    const uint32_t a = (s >> 1) + e;
    p->phase += p->step;
    if (a >= 0xD00) return 0;
    const int v = power[a & 255] >> (a >> 8);
    return (s & 1) ? -v : v;
}

/**
 * @brief      A channel, with a certain algorithm. The compiler makes one of these for each.
 */
static inline __attribute__((always_inline)) void _Render(int c,int32_t *stereo,int samples,const int algorithm,const bool isMoved) {
    CHANNEL *h = &channels[c];
    OPERATOR *p1 = &h->op[0],*p2 = &h->op[1],*p3 = &h->op[2],*p4 = &h->op[3];
    int count = envelopeCount,wait = envelopeWait,lfo = lfoCount,lfoLeft = lfoWait;
    static const uint8_t tremolos[4] = { 8,3,1,0 };
    static const uint16_t vibratos[8] = { 0,129,254,380,532,761,1532,3099 };        // 0, 3.4, 6.7, 10, 14, 20, 40 and 80 cents, / 65536
    int t1 = 0,t2 = 0,t3 = 0,t4 = 0;
    bool set = true;
    int was1 = p1->out,was2 = h->before,last2 = p2->out;
    const int shift = 10 - h->feedback;
    const int left = h->left,right = h->right;
    const bool isShaped = (p1->shape | p2->shape | p3->shape | p4->shape) & 8;
    for (int i = 0;i < samples;i++) {
        if (isMoved) {
            if (lfoRate >= 0 && lfoLeft-- <= 0) { lfoLeft = lfoPeriods[lfoRate] - 1;lfo = (lfo + 1) & 127;set = true; }
            if (set) {                                                              // Its shape is a triangle.
                set = false;
                const int a = (((lfo & 64) ? lfo & 63 : 63 - (lfo & 63)) << 1) >> tremolos[h->tremolo];
                t1 = p1->trembles ? a : 0;t2 = p2->trembles ? a : 0;t3 = p3->trembles ? a : 0;t4 = p4->trembles ? a : 0;
                if (h->vibrato) {
                    const int at = lfo >> 2;                                        // 32 steps : up, down, below, back
                    int by = (at & 8) ? 7 - (at & 7) : at & 7;
                    if (at & 16) by = -by;
                    for (int o = 0;o < OPERATORS;o++) {
                        int pitch,octave;
                        _GetPitch(c,o,&pitch,&octave);
                        const int moved = (pitch * 2 + ((pitch * by * vibratos[h->vibrato] / 7) >> 15)) & 0xFFF;
                        h->op[o].step = _Step(&h->op[o],moved,octave,_KeyCode(pitch,octave));
                    }
                }
            }
        }
        if (isShaped) for (int o = 0;o < OPERATORS;o++) {
            OPERATOR *p = &h->op[o];
            if ((p->shape & 8) && p->envelope >= 0x200 && p->isOn) _Shape(p,_Code(c,o));
        }
        const int o1 = _Operator(p1,h->feedback ? (was1 + was2) >> shift : 0,t1);
        was2 = was1;was1 = o1;
        int sum,o3,o2;
        switch (algorithm) {
            case 0:     o3 = _Operator(p3,last2 >> 1,t3);o2 = _Operator(p2,o1 >> 1,t2);sum = _Operator(p4,o3 >> 1,t4);break;
            case 1:     o3 = _Operator(p3,last2 >> 1,t3);o2 = _Operator(p2,0,t2) + o1;sum = _Operator(p4,o3 >> 1,t4);break;
            case 2:     o3 = _Operator(p3,last2 >> 1,t3);o2 = _Operator(p2,0,t2);sum = _Operator(p4,(o3 + o1) >> 1,t4);break;
            case 3:     o3 = _Operator(p3,0,t3);o2 = _Operator(p2,o1 >> 1,t2);sum = _Operator(p4,(o3 + last2) >> 1,t4);break;
            case 4:     o3 = _Operator(p3,0,t3);o2 = _Operator(p2,o1 >> 1,t2);sum = o2 + _Operator(p4,o3 >> 1,t4);break;
            case 5:     sum = _Operator(p3,o1 >> 1,t3);sum += o2 = _Operator(p2,o1 >> 1,t2);sum += _Operator(p4,o1 >> 1,t4);break;
            case 6:     sum = _Operator(p3,0,t3);sum += o2 = _Operator(p2,o1 >> 1,t2);sum += _Operator(p4,0,t4);break;
            default:    sum = _Operator(p3,0,t3);sum += o2 = _Operator(p2,0,t2);sum += _Operator(p4,0,t4) + o1;break;
        }
        last2 = o2;
        if (algorithm >= 4) sum = (sum > 8191) ? 8191 : (sum < -8192) ? -8192 : sum;
        stereo[i*2] += sum & left;stereo[i*2+1] += sum & right;
        if (--wait <= 0) {
            wait = 3;
            if (++count == 4096) count = 1;
            _Envelope(p1,c,0,count);_Envelope(p2,c,1,count);_Envelope(p3,c,2,count);_Envelope(p4,c,3,count);
        }
    }
    p1->out = was1;h->before = was2;p2->out = last2;
}

//
//      (These aren't kept in RAM : it is 17K, and each stays in the cache while it makes its samples.)
//
#define VERSION(n)          static void _Algorithm##n(int c,int32_t *stereo,int samples) { _Render(c,stereo,samples,n,false); }
VERSION(0) VERSION(1) VERSION(2) VERSION(3) VERSION(4) VERSION(5) VERSION(6) VERSION(7)

static void __attribute__((noinline)) _Moved(int c,int32_t *stereo,int samples) { _Render(c,stereo,samples,channels[c].algorithm,true); }

/**
 * @brief      It makes no sound, and won't until something is written.
 */
static bool _IsSilent(const CHANNEL *h) {
    for (int o = 0;o < OPERATORS;o++) if (h->op[o].envelope < QUIET || h->op[o].isOn) return false;
    return true;
}

void KEEPINRAM(YM2612Render)(int32_t *stereo,int samples,const int16_t *dac) {
    static void (*const algorithms[8])(int c,int32_t *stereo,int samples) =
        { _Algorithm0,_Algorithm1,_Algorithm2,_Algorithm3,_Algorithm4,_Algorithm5,_Algorithm6,_Algorithm7 };
    const bool usesDAC = dac != NULL || dacOn;
    for (int c = 0;c < CHANNELS;c++) {
        CHANNEL *h = &channels[c];
        if (c == CHANNELS - 1 && usesDAC) {
            for (int i = 0;i < samples;i++) {
                const int d = (dac != NULL) ? dac[i] : dacLevel;
                if (d < 0) continue;
                const int v = (d - 128) << 6;
                stereo[i*2] += v & h->left;stereo[i*2+1] += v & h->right;
            }
            continue;
        }
        if (_IsSilent(h)) { h->op[0].out = h->op[1].out = h->before = 0;continue; }
        const bool isTrembled = h->op[0].trembles || h->op[1].trembles || h->op[2].trembles || h->op[3].trembles;
        if (h->vibrato == 0 && !(h->tremolo && isTrembled)) algorithms[h->algorithm](c,stereo,samples); else _Moved(c,stereo,samples);
    }
    for (int left = samples;left > 0;) {                                            // What they all share goes on.
        if (envelopeWait > left) { envelopeWait -= left;break; }
        left -= envelopeWait;envelopeWait = 3;
        if (++envelopeCount == 4096) envelopeCount = 1;
    }
    if (lfoRate >= 0) for (int i = 0;i < samples;i++) if (lfoWait-- <= 0) { lfoWait = lfoPeriods[lfoRate] - 1;lfoCount = (lfoCount + 1) & 127; }
}

void YM2612Reset(void) {
    static bool made = false;
    if (!made) { _MakeTables();made = true; }
    memset(channels,0,sizeof(channels));memset(special,0,sizeof(special));
    for (int c = 0;c < CHANNELS;c++) {
        channels[c].left = channels[c].right = -1;
        for (int o = 0;o < OPERATORS;o++) {
            OPERATOR *p = &channels[c].op[o];
            p->envelope = QUIET;p->stage = RELEASE;p->rates[RELEASE] = 1;p->row = ROW_NEVER;
        }
    }
    mode = 0;dacOn = false;dacLevel = 128;lfoRate = -1;lfoCount = lfoWait = 0;envelopeCount = 1;envelopeWait = 3;
    pitchHigh[0] = pitchHigh[1] = specialHigh = 0;
}
