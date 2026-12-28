// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_video.c
//      Purpose :   From the video chip's commands to the display
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      The video chip's half with the processor makes commands (segavdp_module.h). On the board they go in a ring, and a task on core 1 does
//      them : it draws the lines, and makes the display's from them. The PC does them at once. A line that is the same as it was in
//      the last frame isn't put on the display.
//
//      A line of the machine's is 3 of the display's, so 240 of them are all of its height. Across, a television shows
//      256 pixels and 320 in the same width, which is about 880 of the display's. The Game Gear's 160 x 144 is 5 lines
//      for each of its, and its pixels are 6 to 5.
//

#include <string.h>
#include <stdlib.h>
#include "display_module.h"
#include "genesis_module.h"
#include "segavdp_module.h"
#ifndef RUNTIME
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#define MOST_LINES      (240)
#define GEAR_LEFT       (48)                                                        // The part of the picture that a Game Gear shows
#define GEAR_TOP        (24)
#define GEAR_WIDTH      (160)
#define GEAR_LINES      (144)
#define CROSS_COLOUR    (0xFF4040)
#define CROSS_SIZE      (5)
#define NO_CROSS        (-1000)

static const char *const names[VID_SHAPES] = { "Square pixels","Television's","All the width" };

typedef struct {
    uint32_t key;                                                                   // What the colours are, and how wide it is
    int16_t crossX,crossY;                                                          // The gun's cross. crossY is from this line
    uint8_t pixels[VDP_LINE_BYTES];
} SEEN;

static SEEN *seen;                                                                  // What is on the display
static volatile bool redraw = true;                                                 // The next frame, all of it
static volatile int wanted = 1;
static int shape = 1,shownLines = 0,shownWidth = 0;                                 // Now
static bool all = true,isGear = false;

/**
 * @brief      4 of the display's pixels, in 3 words
 */
#define PACK(to,a,b,c,d)    { (to)[0] = (a) | ((b) << 24);(to)[1] = ((b) >> 8) | ((c) << 16);(to)[2] = ((c) >> 16) | ((d) << 8);(to) += 3; }
#define BETWEEN(a,b)        ((((a) & 0xFEFEFE) >> 1) + (((b) & 0xFEFEFE) >> 1))
#define EVERY4(count,what)  for (int x = 0;x < (count);x += 4,p += 4) { const uint32_t a = table[p[0]],b = table[p[1]],c = table[p[2]],d = table[p[3]];what }

static int KEEPINRAM(_Width)(int width) {                                           // How many of the display's
    static const uint16_t widths[3][VID_SHAPES] = { { 960,880,1280 },{ 768,896,1280 },{ 800,960,1280 } }; // 320, 256, and 160
    return widths[(width == 320) ? 0 : (width == 256) ? 1 : 2][shape];
}

/**
 * @brief      Make a line of the display's.
 */
static void KEEPINRAM(_Stretch)(uint32_t *to,const uint8_t *p,int width,const uint32_t *table) {
    if (width == GEAR_WIDTH) {
        const int n = _Width(width) / GEAR_WIDTH;                                   // 5, 6 or 8
        uint8_t *q = (uint8_t *)to;
        for (int x = 0;x < width;x++) { const uint32_t c = table[p[x]];for (int i = 0;i < n;i++) { *q++ = c;*q++ = c >> 8;*q++ = c >> 16; } }
    } else if (shape == 0) EVERY4(width,PACK(to,a,a,a,b);PACK(to,b,b,c,c);PACK(to,c,d,d,d);)
    else if (width == 320 && shape == 1) {                                          // 11 for every 4
        for (int x = 0;x < width;x += 16) {
            uint32_t v[44],*o = v;
            for (int i = 0;i < 4;i++,p += 4,o += 11) {
                const uint32_t a = table[p[0]],b = table[p[1]],c = table[p[2]],d = table[p[3]];
                o[0] = o[1] = a;o[2] = BETWEEN(a,b);o[3] = o[4] = b;o[5] = BETWEEN(b,c);o[6] = o[7] = c;o[8] = BETWEEN(c,d);o[9] = o[10] = d;
            }
            for (int i = 0;i < 44;i += 4) PACK(to,v[i],v[i+1],v[i+2],v[i+3]);
        }
    } else if (width == 320) EVERY4(width,PACK(to,a,a,a,a);PACK(to,b,b,b,b);PACK(to,c,c,c,c);PACK(to,d,d,d,d);)
    else if (shape == 1) for (int x = 0;x < width;x += 8,p += 8) {                  // 7 for every 2
        const uint32_t a = table[p[0]],b = table[p[1]],c = table[p[2]],d = table[p[3]];
        const uint32_t e = table[p[4]],f = table[p[5]],g = table[p[6]],h = table[p[7]];
        PACK(to,a,a,a,BETWEEN(a,b));PACK(to,b,b,b,c);PACK(to,c,c,BETWEEN(c,d),d);PACK(to,d,d,e,e);
        PACK(to,e,BETWEEN(e,f),f,f);PACK(to,f,g,g,g);PACK(to,BETWEEN(g,h),h,h,h);
    } else EVERY4(width,PACK(to,a,a,a,a);PACK(to,a,b,b,b);PACK(to,b,b,c,c);PACK(to,c,c,c,d);PACK(to,d,d,d,d);)
}

// *******************************************************************************************
//
//                                  What the video chip's drawing gives
//
// *******************************************************************************************

void VDPSpriteFlags(uint8_t flags) { vdp.spriteFlags |= flags; }

static int KEEPINRAM(_Scale)(void) { return isGear ? 5 : 3; }
static int _Top(void) { return isGear ? 0 : (DSP_HEIGHT - shownLines * 3) / 2; }

void KEEPINRAM(VDPShowFrame)(int flags,int lines) {
    const bool gear = (flags & VDF_GAMEGEAR) != 0;
    if (!(flags & VDF_DRAW)) return;
    all = redraw;redraw = false;
    if (lines == shownLines && gear == isGear && shape == wanted) return;
    shownLines = lines;isGear = gear;shape = wanted;all = true;
    uint8_t *fb = DSPGetFrameBuffer();                                              // What the last shape had isn't all covered.
    if (fb != NULL) { DSPFillRect(0,0,DSP_WIDTH,DSP_HEIGHT,0);DSPFlush(0,DSP_HEIGHT); }
}

/**
 * @brief      The gun's cross : what is between its arms is seen.
 */
static void _Cross(uint8_t *buffer,int left,int width,int pixels,int cx,int cy) {
    for (int x = cx - CROSS_SIZE;x <= cx + CROSS_SIZE;x++) {
        const int acrossBy = abs(x - cx),away = abs(cy);
        if (x < 0 || x >= pixels || !((away == 0 && acrossBy >= 2) || (acrossBy == 0 && away >= 2))) continue;
        for (int i = x * width / pixels;i < (x + 1) * width / pixels;i++) {
            uint8_t *p = buffer + (left + i) * DSP_BYTES_PER_PIXEL;
            p[0] = CROSS_COLOUR & 0xFF;p[1] = (CROSS_COLOUR >> 8) & 0xFF;p[2] = CROSS_COLOUR >> 16;
        }
    }
}

/**
 * @brief      A number for some colours, so that those of a line can be known to be the same as they were. The version goes up when they are
 *             changed, but many games change them, and change them back, in every frame.
 */
static uint32_t KEEPINRAM(_ColoursKey)(const uint32_t *colours,uint32_t version) {
    static uint32_t last = 0,key = 0;
    if (version == last) return key;
    last = version;key = 0;
    for (int i = 0;i < VDP_COLOURS;i += 4) key = (key ^ colours[i] ^ (colours[i+1] << 3) ^ (colours[i+2] << 5) ^ (colours[i+3] << 7)) * 0x9E3779B1 + (key >> 15);
    return key;
}

void KEEPINRAM(VDPShowLine)(int line,uint8_t *pixels,int width,const uint32_t *colours,uint32_t version) {
    int row = line,cx,cy;
    if (isGear) {
        row -= GEAR_TOP;pixels += GEAR_LEFT;width = GEAR_WIDTH;
        if (row < 0 || row >= GEAR_LINES) return;
    }
    if (row >= (isGear ? GEAR_LINES : shownLines)) return;                          // (It may be made taller part of the way down.)
    PADGunPlace(&cx,&cy);
    cy -= line;
    if (cx < 0 || abs(cy) > CROSS_SIZE) cx = cy = NO_CROSS;
    SEEN *s = &seen[row];
    const uint32_t key = (_ColoursKey(colours,version) & ~3) | ((width == 320) ? 1 : (width == 256) ? 2 : 3);
    const bool isSameWidth = (s->key & 3) == (key & 3);
    if (!all && s->key == key && s->crossX == cx && s->crossY == cy && memcmp(s->pixels,pixels,width) == 0) return;
    s->key = key;s->crossX = cx;s->crossY = cy;memcpy(s->pixels,pixels,width);
    uint8_t *buffer = DSPRowBuffer();
    const int across = _Width(width),left = (DSP_WIDTH - across) / 2;
    if (!isSameWidth) { memset(buffer,0,left * DSP_BYTES_PER_PIXEL);memset(buffer + (left + across) * DSP_BYTES_PER_PIXEL,0,left * DSP_BYTES_PER_PIXEL); }
    _Stretch((uint32_t *)(buffer + left * DSP_BYTES_PER_PIXEL),pixels,width,colours); // (They all start on a word.)
    if (cx != NO_CROSS) _Cross(buffer,left,across,width,cx,cy);
    const int scale = _Scale(),y = _Top() + row * scale;
    if (isSameWidth) DSPRowOutput(buffer,left * DSP_BYTES_PER_PIXEL,across * DSP_BYTES_PER_PIXEL,y,scale);
    else DSPRowOutput(buffer,0,DSP_STRIDE,y,scale);
    shownWidth = width;
}

// *******************************************************************************************
//
//                                      The commands' ring
//
// *******************************************************************************************

#ifdef RUNTIME

#define MOST_TOGETHER   (4096)

static uint32_t commands[MOST_TOGETHER];
static bool _QueueInitialise(void) { return true; }
uint32_t *VDPReserve(int words) { return commands; }
void VDPCommit(int words) { for (int at = 0;at < words;) at += VDPDrawCommands(commands + at,words - at); }
void VIDSend(void) { }
void VIDMark(void) { }
bool VIDReady(void) { return true; }
void VIDFlush(void) { }

#else

#define RING            (32768)                                                     // Words. A frame can have 7K of DMA, and more changes
#define VIDEO_CORE      (1)
#define VIDEO_PRIORITY  (3)                                                         // Below the sound's, USB's and the sound chips'

static uint32_t *ring;
static uint32_t in = 0,out = 0,sent = 0;                                            // Words, ever
static uint32_t mark = 0;                                                           // Where in is when a picture is nearly all asked for
static bool sleeping = false;
static TaskHandle_t task = NULL;

#define GET(v)      __atomic_load_n(&(v),__ATOMIC_SEQ_CST)
#define SET(v,n)    __atomic_store_n(&(v),n,__ATOMIC_SEQ_CST)

static void KEEPINRAM(_Wake)(void) { if (GET(sleeping)) xTaskNotifyGive(task); }
void KEEPINRAM(VIDSend)(void) { SET(sent,in);_Wake(); }

/**
 * @brief      Do what there is. Commands are never split by the ring's end, but the words between out and sent may be : a VDC_SKIP is there.
 */
static void KEEPINRAM(_Task)(void *arg) {
    while (true) {
        uint32_t ready;
        while ((ready = GET(sent) - out) > 0) {
            const uint32_t at = out % RING;
            if (ready > RING - at) ready = RING - at;
            SET(out,out + VDPDrawCommands(ring + at,ready));                        // (Which does some, and says how many.)
        }
        SET(sleeping,true);                                                         // None : sleep, unless some came just now
        if (out == GET(sent)) ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        SET(sleeping,false);
    }
}

static void __attribute__((noinline)) KEEPINRAM(_WaitForRoom)(uint32_t words) { VIDSend();while (RING - (in - GET(out)) < words) { } }

uint32_t *KEEPINRAM(VDPReserve)(int words) {
    static uint32_t seenOut = 0;                                                    // (So the other core's isn't looked at each time)
    const uint32_t left = RING - in % RING;
    uint32_t needs = words;
    if ((uint32_t)words > left) needs += left;                                      // They must be together : go past the end
    if (RING - (in - seenOut) < needs) {
        seenOut = GET(out);
        if (RING - (in - seenOut) < needs) { _WaitForRoom(needs);seenOut = GET(out); }
    }
    if ((uint32_t)words > left) { ring[in % RING] = VDC_SKIP | (left - 1);in += left; }
    return &ring[in % RING];
}
void KEEPINRAM(VDPCommit)(int words) { in += words; }

/**
 * @brief      Can there be another picture ? The last lines of the one before may still be to do, as they will be before they are wanted. If they
 *             couldn't, one that took a little too long would lose the whole of the next. VIDMark() is called where they begin.
 */
void KEEPINRAM(VIDMark)(void) { mark = in; }
bool KEEPINRAM(VIDReady)(void) { return (int32_t)(GET(out) - mark) >= 0; }

/**
 * @brief      Wait until all that has been asked for is drawn, as the frame buffer is wanted.
 */
void VIDFlush(void) {
    if (xTaskGetCurrentTaskHandle() == task) return;                                // (It is the drawing that wants it.)
    VIDSend();
    while (GET(out) != in) vTaskDelay(1);
}

static bool _QueueInitialise(void) {
    ring = MCHAllocate(RING * sizeof(uint32_t),false);
    if (ring == NULL) return false;
    xTaskCreatePinnedToCore(_Task,"video",4096,NULL,VIDEO_PRIORITY,&task,VIDEO_CORE);
    DSPSetWait(VIDFlush);
    return true;
}

#endif

// *******************************************************************************************
//
//                                          Setting it up
//
// *******************************************************************************************

bool VIDInitialise(void) {
    seen = MCHAllocate(MOST_LINES * sizeof(SEEN),false);
    return seen != NULL && _QueueInitialise();
}

void VIDRedraw(void) { redraw = true; }
int VIDGetShape(void) { return wanted; }
void VIDSetShape(int n) { wanted = n;redraw = true; }
const char *VIDShapeName(int n) { return names[n]; }

bool VIDWhere(int x,int y,int *across,int *down) {
    const int pixels = shownWidth ? shownWidth : 256,width = _Width(pixels);
    x -= (DSP_WIDTH - width) / 2;y -= _Top();
    if (x < 0 || x >= width || y < 0 || y >= (isGear ? GEAR_LINES : shownLines) * _Scale()) return false;
    *across = x * pixels / width;*down = y / _Scale();
    return true;
}
