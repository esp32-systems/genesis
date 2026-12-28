// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_pads.c
//      Purpose :   The pads, the mouse, the adapter for four and the light guns
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A socket has 7 wires, each of which is 0 when its button is pressed :
//
//                      6 (TH)      5 (TR)  4 (TL)  3       2       1       0
//          TH is 1     1           C       B       Right   Left    Down    Up
//          TH is 0     0           Start   A       0       0       Down    Up
//
//      The console sets TH. A pad of 6 buttons counts the times that it goes up : after the third time it has
//      Mode X Y Z where the directions are, and between those 0000 and then 1111, by which it is known. It forgets after 1.5ms.
//
//      The mouse, and the adapter for four, send four bits at a time, and TR and TL are how the two sides say that they are ready.
//
//      The Master System's has buttons 1 and 2 at TL and TR. Its gun (the Light Phaser) sets TH to 0 when it sees the television's
//      beam, and the video chip then keeps how far across that was. The Genesis's do so too, and interrupt.
//

#include <string.h>
#include "genesis_module.h"
#include "segavdp_module.h"
#include "keyboard_module.h"
#include "usb_keycodes.h"

#define TH              (0x40)
#define TR              (0x20)
#define TL              (0x10)
#define FORGET          (1500 * 54)                                                 // 1.5ms, in clocks
//
//      The Menacer says that it has seen the beam long after it went past, and its games take that off again. How long it is hasn't been
//      found, and games don't agree, as some have the player set the sights. These are what Genesis Plus GX has them see : pairs of
//      pixels, and lines. Each game also makes what it sees a little wider, so it is given less.
//
static const struct { const char *title;int late,down; } menacers[] = {
    { "MENACER",82,0 },                                                             // The six games that came with it
    { "T2 ; THE ARCADE GAME",133,-8 },
    { "BODY COUNT",68,-24 },
    { NULL,64,0 }                                                                   // Any other
};
#define MENACER_WIDTH(x) ((x) * 289 / 320)

#define GUN_LINES       (5)                                                         // The gun sees the beam in this many lines on either side
#define GUN_LATE        (38)                                                        // and this many pixels after it has gone past

typedef struct { uint8_t code;uint16_t button; } KEYBUTTON;

static const KEYBUTTON arrows[] = {
    { KEY_LEFT,PAD_LEFT },{ KEY_RIGHT,PAD_RIGHT },{ KEY_UP,PAD_UP },{ KEY_DOWN,PAD_DOWN },
    { KEY_Z,PAD_A },{ KEY_X,PAD_B },{ KEY_C,PAD_C },{ KEY_A,PAD_X },{ KEY_S,PAD_Y },{ KEY_D,PAD_Z },
    { KEY_SPACE,PAD_B },{ KEY_ENTER,PAD_START },{ KEY_TAB,PAD_MODE },{ 0,0 }
};
static const KEYBUTTON letters[] = {
    { KEY_J,PAD_LEFT },{ KEY_L,PAD_RIGHT },{ KEY_I,PAD_UP },{ KEY_K,PAD_DOWN },
    { KEY_F,PAD_A },{ KEY_G,PAD_B },{ KEY_H,PAD_C },{ KEY_R,PAD_X },{ KEY_T,PAD_Y },{ KEY_Y,PAD_Z },
    { KEY_2,PAD_START },{ KEY_3,PAD_MODE },{ 0,0 }
};
static const struct { const char *name;const KEYBUTTON *keys[2]; } layouts[PAD_LAYOUTS] = {
    { "Arrows 1, IJKL 2",{ arrows,letters } },
    { "IJKL 1, arrows 2",{ letters,arrows } },
    { "Arrows 1",{ arrows,NULL } },
    { "Not used",{ NULL,NULL } }
};
static const char *const deviceNames[DEVICES] = { "Pad, 6 buttons","Pad, 3 buttons","Mouse","Adapter for four","Light gun","Nothing" };

static int layout = 0,devices[2] = { DEVICE_PAD6,DEVICE_PAD6 };
static uint16_t gamepads[PADS],held[PADS],buttons[PADS];

static struct {
    uint8_t data,control;                                                           // What the console has set, and which wires it sets
    uint8_t level;                                                                  // All of them
    int count;                                                                      // Times that TH has gone up
    uint32_t at;                                                                    // when it last did
    int step;                                                                       // The mouse's or the adapter's four bits
} ports[3];

static bool isLittle;                                                               // The cartridge can't use 6 buttons
static uint8_t portSMS;                                                             // $3F
static int mouseX,mouseY,mouseButtons;
static int aimX = -1,aimY = -1;
static bool gunIsUsed,isPulled,isSeen;
static uint32_t seenAt;                                                             // When the gun next sees the beam, or last did
static uint8_t across;
static int menacer;                                                                 // Which of menacers[] is in

int PADGetKeys(void) { return layout; }
void PADSetKeys(int n) { layout = n; }
const char *PADKeysName(int n) { return layouts[n].name; }
int PADGetDevice(int port) { return devices[port & 1]; }
const char *PADDeviceName(int n) { return deviceNames[n]; }
void PADSetGamepad(int n,uint16_t bits) { if (n >= 0 && n < PADS) gamepads[n] = bits; }
void PADHold(int n,uint16_t bits) { if (n >= 0 && n < PADS) held[n] = bits; }
uint16_t KEEPINRAM(PADGet)(int n) { return buttons[n]; }
bool PADInitialise(void) { return true; }
uint8_t KEEPINRAM(PADGetAcross)(void) { return across; }

void PADSetDevice(int port,int device) {
    devices[port & 1] = device;
    memset(&ports[port & 1],0,sizeof(ports[0]));ports[port & 1].level = 0x7F;
}

void PADReset(void) {
    static const char *const little[] = { "MK-1125","T-12036","T-125016","T-35036",NULL }; // Golden Axe 2, Forgotten Worlds, Ms Pac-Man and its like
    memset(ports,0,sizeof(ports));
    for (int i = 0;i < 3;i++) ports[i].level = 0x7F;
    portSMS = 0xFF;across = 0;isSeen = false;gunIsUsed = false;aimX = aimY = -1;isPulled = false;
    for (menacer = 0;menacers[menacer].title != NULL && strstr(cart.title,menacers[menacer].title) == NULL;) menacer++;
    isLittle = false;
    for (int i = 0;little[i] != NULL;i++) if (strncmp(cart.serial,little[i],strlen(little[i])) == 0) isLittle = true;
}

/**
 * @brief      A pad can't be pushed left and right, or up and down. A keyboard can.
 */
static uint16_t _Possible(uint16_t b) {
    if ((b & (PAD_LEFT | PAD_RIGHT)) == (PAD_LEFT | PAD_RIGHT)) b &= ~(PAD_LEFT | PAD_RIGHT);
    if ((b & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN)) b &= ~(PAD_UP | PAD_DOWN);
    return b;
}

/**
 * @brief      The Master System has two buttons : A and B are its 1 and 2, which is also what C is.
 */
static uint16_t _Fewer(uint16_t b) {
    if (mch.machine == MACHINE_GENESIS) return b;
    return (b & ~(PAD_A | PAD_B | PAD_C)) | ((b & PAD_A) ? PAD_B : 0) | ((b & (PAD_B | PAD_C)) ? PAD_C : 0);
}

void PADUpdate(void) {
    for (int n = 0;n < PADS;n++) {
        uint16_t keys = 0;
        if (n < 2) for (const KEYBUTTON *k = layouts[layout].keys[n];k != NULL && k->code != 0;k++) if (KBDIsUSBKeyDown(k->code)) keys |= k->button;
        buttons[n] = _Possible(_Fewer(gamepads[n] | keys) | held[n]);
    }
    if (gunIsUsed && isPulled && mch.machine != MACHINE_GENESIS) buttons[0] |= PAD_B;
}

// *******************************************************************************************
//
//                                    What is in a socket
//
// *******************************************************************************************

static uint8_t KEEPINRAM(_Pad)(int port,uint16_t b,bool isSix,uint32_t now) {
    const bool th = ports[port].level & TH;
    if (isSix && ports[port].count > 0 && now - ports[port].at > FORGET) ports[port].count = 0;
    const int n = isSix ? ports[port].count : 0;
    const uint8_t start = ((b & PAD_START) ? 0 : TR) | ((b & PAD_A) ? 0 : TL),others = (~b & 0x30);
    if (th) return TH | others | ((n == 3) ? ((b & PAD_Z) ? 0 : 1) | ((b & PAD_Y) ? 0 : 2) | ((b & PAD_X) ? 0 : 4) | ((b & PAD_MODE) ? 0 : 8) : (~b & 15));
    return start | ((n == 2) ? 0 : (n == 3) ? 15 : (~b & 3));
}

/**
 * @brief      The adapter for four (Team Player). TH at 0 begins ; after two fours of 0 come what sort each pad is, and then
 *             each one's buttons.
 */
static uint8_t _Tap(int port) {
    const uint8_t level = ports[port].level;
    const int n = ports[port].step;
    if (level & TH) return TH | 0x03 | ((level & TR) ? TR : 0) | TL;
    uint8_t d = 0;
    if (n == 0 || n == 1) d = (n == 0) ? 0x0F : 0;
    if (n >= 3 && n <= 6) d = 1;                                                    // Each a pad with 6 buttons
    if (n >= 7) {
        const int pad = (n - 7) / 3,part = (n - 7) % 3;
        const uint16_t b = (pad < 4) ? buttons[pad + port] : 0;
        d = (part == 0) ? ~b & 15 : (part == 1) ? ((b & PAD_B) ? 0 : 1) | ((b & PAD_C) ? 0 : 2) | ((b & PAD_A) ? 0 : 4) | ((b & PAD_START) ? 0 : 8)
                                                : ((b & PAD_Z) ? 0 : 1) | ((b & PAD_Y) ? 0 : 2) | ((b & PAD_X) ? 0 : 4) | ((b & PAD_MODE) ? 0 : 8);
    }
    return d | ((level & TR) ? TR | TL : 0);                                        // (TL follows TR : it is always ready.)
}

/**
 * @brief      The mouse : $0, $B, $F, $F, then its signs, its buttons, and how far it has moved, in fours.
 */
static uint8_t _Mouse(int port) {
    const uint8_t level = ports[port].level;
    if (level & TH) return TH | TR | TL;
    static int x,y;
    const int n = ports[port].step;
    if (n == 3) { x = mouseX;y = -mouseY;mouseX = mouseY = 0;x = (x > 255) ? 255 : (x < -255) ? -255 : x;y = (y > 255) ? 255 : (y < -255) ? -255 : y; }
    uint8_t d = 0;
    switch (n) {
        case 0: d = 0x0B;break;
        case 1: case 2: d = 0x0F;break;
        case 3: d = ((x < 0) ? 1 : 0) | ((y < 0) ? 2 : 0);break;
        case 4: d = (mouseButtons & 7) | ((buttons[port] & PAD_START) ? 8 : 0);break;
        case 5: d = (x >> 4) & 15;break;
        case 6: d = x & 15;break;
        case 7: d = (y >> 4) & 15;break;
        case 8: d = y & 15;break;
    }
    return d | ((level & TR) ? TR | TL : 0);
}

/**
 * @brief      Sega's gun (the Menacer), or Konami's (the Justifier), which is blue, and has a socket for another.
 */
static bool _IsJustifier(void) { return strstr(cart.title,"LETHAL ENFORCERS") != NULL || strstr(cart.title,"Lethal Enforcers") != NULL; }

static uint8_t _Gun(int port) {
    const uint16_t b = buttons[port];
    if (!_IsJustifier()) {
        return TH | ((isPulled || (b & PAD_B)) ? 2 : 0) | (((b & PAD_A) || (mouseButtons & 2)) ? 1 : 0) | ((b & PAD_C) ? 4 : 0) | ((b & PAD_START) ? 8 : 0);
    }
    const uint8_t level = ports[port].level;
    if (ports[port].control & level & TH) return 0x30;                              // What it is. (When it can shoot, TH is the gun's to set.)
    if (level & (TR | TL)) return 0x73;                                             // The other one, or neither
    return 0x70 | ((isPulled || (b & PAD_A)) ? 0 : 1) | ((b & PAD_START) || (mouseButtons & 2) ? 0 : 2);
}

uint8_t KEEPINRAM(PADRead)(int port,uint32_t now) {
    uint8_t d = 0x7F;
    const int player = (port == 1 && devices[0] == DEVICE_TAP) ? PADS - 1 : port;   // (The adapter has the first four.)
    if (port < 2) switch (devices[port]) {
        case DEVICE_PAD6:   d = _Pad(port,buttons[player],!isLittle,now);break;
        case DEVICE_PAD3:   d = _Pad(port,buttons[player],false,now);break;
        case DEVICE_TAP:    d = _Tap(port);break;
        case DEVICE_MOUSE:  d = _Mouse(port);break;
        case DEVICE_GUN:    d = _Gun(port);break;
    }
    const uint8_t ours = ports[port].control & 0x7F;                                // The wires that the console sets it reads back.
    return (ports[port].data & (ours | 0x80)) | (d & ~ours & 0x7F);
}

void KEEPINRAM(PADWrite)(int port,uint8_t data,uint8_t control,uint32_t now) {
    ports[port].data = data;ports[port].control = control;
    const uint8_t was = ports[port].level,level = (data & control) | (~control & 0x7F); // (What nothing sets is high.)
    ports[port].level = level;
    if (port > 1) return;
    if ((level & ~was) & TH) {
        if (now - ports[port].at > FORGET) ports[port].count = 0;
        ports[port].count = (ports[port].count + 1) % 5;ports[port].at = now;
    }
    if (devices[port] < DEVICE_MOUSE) return;
    if (level & TH) ports[port].step = 0;
    else if ((level ^ was) & TR) ports[port].step++;
}

// *******************************************************************************************
//
//                                    The Master System's
//
// *******************************************************************************************

uint8_t KEEPINRAM(PADReadSMS)(int n,uint32_t now) {
    const uint16_t a = ~buttons[0],b = ~buttons[1];
    if (n == 0) {
        uint8_t d = (a & 0x3F) | ((b & 3) << 6);
        if (!(portSMS & 1) && mch.isForeign) d = (d & ~0x20) | ((portSMS & 0x10) ? 0x20 : 0); // Its TR, when the console sets it
        return d;
    }
    uint8_t d = ((b >> 2) & 15) | 0x10 | 0x20 | 0xC0;
    if (isSeen && now - seenAt < VDP_LINE_CLOCKS / 4) d &= ~0x40;                   // The gun : TH is 0 as the beam goes past.
    if (!mch.isForeign) return d;                                                   // (A Japanese one reads them as they were set, turned over.)
    if (!(portSMS & 2)) d = (d & ~0x40) | ((portSMS & 0x20) ? 0x40 : 0);
    if (!(portSMS & 8)) d = (d & ~0x80) | ((portSMS & 0x80) ? 0x80 : 0);
    if (!(portSMS & 4)) d = (d & ~0x08) | ((portSMS & 0x40) ? 0x08 : 0);
    return d;
}

/**
 * @brief      How far across the beam is, as the H counter has it. It goes from $00 at the picture's first pixel to $93, then $E9.
 */
static uint8_t _Counter(int x) {
    const int h = ((x + 342) % 342) >> 1;
    return (h > 0x93) ? h + 0x55 : h;
}

void PADWriteSMS(uint8_t d,uint32_t now) {
    const uint8_t was = portSMS;
    portSMS = d;
    if (((d & ~was) & 0xA0) == 0) return;                                           // TH going up keeps the counter.
    const int x = (int)((now - smsvdp.lineTime) % VDP_LINE_CLOCKS) / 10 - VDP_DRAW_AT / 10;
    across = _Counter(x);
}

// *******************************************************************************************
//
//                                     The mouse, and the guns
//
// *******************************************************************************************

void PADMoveMouse(int dx,int dy,int b) { mouseX += dx;mouseY += dy;mouseButtons = b; }
bool PADIsGunUsed(void) { return gunIsUsed; }

void PADPointAt(int x,int y,bool pulled) {
    if (mch.machine == MACHINE_GENESIS && devices[0] != DEVICE_GUN && devices[1] != DEVICE_GUN) return;
    gunIsUsed = true;aimX = x;aimY = y;isPulled = pulled;
}

void KEEPINRAM(PADGunPlace)(int *x,int *y) { *x = gunIsUsed ? aimX : -1;*y = aimY; }

/**
 * @brief      The beam is at the start of this line of the picture. at is when.
 * @return     The Genesis is to be told that its gun has seen it, and when is set. counters is what the Menacer has them say, or -1.
 */
bool KEEPINRAM(PADSeeLine)(int line,uint32_t at,uint32_t *when,int *counters) {
    *counters = -1;
    if (!gunIsUsed || aimX < 0) return false;
    const int port = (devices[1] == DEVICE_GUN) ? 1 : 0;
    if (mch.machine == MACHINE_GENESIS && !_IsJustifier()) {
        if (line != aimY + menacers[menacer].down) return false;
        const bool isWide = (vdp.reg[12] & 1) != 0;
        const int pairs = isWide ? 210 : 171,last = isWide ? 0xB6 : 0x93;           // In a line, and the last number before some are missed out
        const int x = (MENACER_WIDTH(aimX) / 2 + menacers[menacer].late) % pairs;
        *counters = (line << 8) | ((x > last) ? x + 256 - pairs : x);
        *when = at;
        return ports[port].control & 0x80;
    }
    const int away = line - aimY;
    if (away < -GUN_LINES || away > GUN_LINES) { if (away == GUN_LINES + 1) isSeen = false;return false; }
    isSeen = true;
    if (mch.machine != MACHINE_GENESIS) {
        seenAt = at + (aimX + GUN_LATE) * 10;
        across = _Counter(aimX + GUN_LATE);
        return false;
    }
    if (away != 0) return false;
    if (ports[port].level & (TR | TL)) return false;                                // (It isn't this one that is being asked for.)
    *when = at + aimX * VDP_LINE_CLOCKS / ((vdp.reg[12] & 1) ? 420 : 342);
    return ports[port].control & 0x80;
}
