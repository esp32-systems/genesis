// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      input.c
//      Purpose :   Keys for the emulator itself, gamepads, and starting cartridges
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Ctrl-Escape     Turn it off and on
//      Ctrl-F12        Turbo
//      P               The Master System's Pause button. So is Start on a pad, as its own pads haven't one
//
//      A Genesis pad's A B C are a gamepad's left, bottom and right buttons, and X Y Z its left shoulder, top button and
//      right shoulder. The Master System's 1 is the left or the bottom, and its 2 the right or the top. The mouse is the mouse, or
//      the light gun.
//
//      -press is for tests : "60:s 70:- 100:ra/l" holds player 1's start from frame 60 to 70, then right and A from frame 100,
//      when player 2 has left. The letters are u d l r a b c s x y z m (mode). b and c are the Master System's 1 and 2.
//

#include <stdlib.h>
#include <string.h>
#include "genesis.h"
#include "genesis_module.h"
#include "usb_keycodes.h"
#include "input.h"
#include "menu.h"
#ifdef CPU_DEBUGGER
#include "cpu_debugger.h"
#include "z80_debugger.h"
#endif

#define CTRL            (0x11)                                                      // Either
#define DEAD            (64)                                                        // A stick this near its middle is there

static volatile bool powerWanted = false,pauseWanted = false,turboWanted = false;
static const char *presses = NULL;                                                  // What is left of -press

static void _KeyChanged(uint8_t code,uint8_t modifiers,bool isDown) {               // (This is in the keyboard's task.)
    if (!isDown || MENKey(code)) return;
    #ifdef CPU_DEBUGGER
    DBGKeyPressed(code);ZDBKeyPressed(code);
    #endif
    if (code == KEY_ESC && (modifiers & CTRL)) powerWanted = true;
    if (code == KEY_P || code == KEY_ENTER) pauseWanted = true;
    if (code == KEY_F12 && (modifiers & CTRL)) turboWanted = true;
}

void INPInitialise(void) { KBDSetKeyHandler(_KeyChanged); }

bool INPStartFile(const char *name) {
    if (!CARInsert(name)) return false;
    MCHReset();
    return true;
}

static const char letters[] = "udlrbcaszyxm";                                          // PAD_xxx, from bit 0

bool INPSetPresses(const char *text) {
    for (const char *p = text;*p != '\0';) {
        if (strtol(p,(char **)&p,10) < 0 || *p++ != ':') return false;
        p += strspn(p,"udlrbcaszyxm/-");
        if (*p != '\0' && *p++ != ' ') return false;
    }
    presses = text;
    return true;
}

void INPFrame(uint32_t frame) {
    while (presses != NULL && *presses != '\0') {
        char *p;
        if (frame < strtoul(presses,&p,10)) return;
        uint16_t held[PADS] = { 0 };
        int n = 0;
        for (p++;*p != '\0' && *p != ' ';p++) {
            if (*p == '/' && n < PADS - 1) n++;
            const char *letter = strchr(letters,*p);
            if (letter != NULL) held[n] |= 1 << (letter - letters);
        }
        for (int i = 0;i < PADS;i++) PADHold(i,held[i]);
        presses = (*p == ' ') ? p + 1 : p;
    }
}

/**
 * @brief      The mouse : it moves the mouse, or points the gun, and its buttons are theirs.
 */
static void _Mouse(void) {
    static int lastX = 0,lastY = 0,lastButtons = 0,pointX = DSP_WIDTH / 2,pointY = DSP_HEIGHT / 2;
    static bool isKnown = false;
    int32_t px,py,buttons;
    int x,y,across,down;
    HIDGetMouseStatus(&px,&py,&buttons);
    const bool isPC = HIDGetPointer(&x,&y);
    if (!isPC) { if (!HIDGetMouseMovement(&px,&py)) return;x = px;y = py; }
    const int dx = isKnown ? x - lastX : 0,dy = isKnown ? y - lastY : 0;
    const bool isMoved = isKnown && (dx != 0 || dy != 0 || buttons != lastButtons);
    isKnown = true;lastX = x;lastY = y;lastButtons = buttons;
    if (!isMoved) return;
    if (isPC) { pointX = x;pointY = y; } else { pointX += dx;pointY += dy; }
    pointX = (pointX < 0) ? 0 : (pointX >= DSP_WIDTH) ? DSP_WIDTH - 1 : pointX;
    pointY = (pointY < 0) ? 0 : (pointY >= DSP_HEIGHT) ? DSP_HEIGHT - 1 : pointY;
    if (!VIDWhere(pointX,pointY,&across,&down)) across = down = -1;                 // (Off it : games that want that see no light.)
    PADPointAt(across,down,(buttons & 1) != 0);
    PADMoveMouse(dx,dy,buttons);
}

static uint16_t _Gamepad(const HIDGAMEPAD *p) {
    static const struct { uint16_t theirs,ours; } buttons[] = {
        { HIDPAD_X,PAD_A },{ HIDPAD_A,PAD_B },{ HIDPAD_B,PAD_C },{ HIDPAD_LB,PAD_X },{ HIDPAD_Y,PAD_Y },{ HIDPAD_RB,PAD_Z },
        { HIDPAD_MENU,PAD_START },{ HIDPAD_VIEW,PAD_MODE },{ 0,0 }
    };
    static const struct { uint16_t theirs,ours; } fewer[] = {                       // The Master System's (A is its 1, and C its 2)
        { HIDPAD_X,PAD_A },{ HIDPAD_A,PAD_A },{ HIDPAD_B,PAD_C },{ HIDPAD_Y,PAD_C },{ HIDPAD_MENU,PAD_START },{ 0,0 }
    };
    const int x = (p->dx != 0) ? p->dx * 128 : p->lx,y = (p->dy != 0) ? p->dy * 128 : p->ly;
    uint16_t bits = ((x < -DEAD) ? PAD_LEFT : 0) | ((x > DEAD) ? PAD_RIGHT : 0) | ((y < -DEAD) ? PAD_UP : 0) | ((y > DEAD) ? PAD_DOWN : 0);
    if (mch.machine == MACHINE_GENESIS) { for (int i = 0;buttons[i].theirs != 0;i++) if (p->buttons & buttons[i].theirs) bits |= buttons[i].ours; }
    else for (int i = 0;fewer[i].theirs != 0;i++) if (p->buttons & fewer[i].theirs) bits |= fewer[i].ours;
    return bits;
}

void INPUpdate(void) {
    static bool wasStart = false;
    for (int i = 0;i < HID_MAX_GAMEPADS;i++) {
        const HIDGAMEPAD *p = HIDReadGamepad(i);
        const uint16_t bits = (p != NULL && p->connected) ? _Gamepad(p) : 0;
        PADSetGamepad(i,bits);
        if (i == 0) { if ((bits & PAD_START) && !wasStart) pauseWanted = true;wasStart = bits & PAD_START; }
    }
    if (turboWanted) { turboWanted = false;MCHSetTurbo(!MCHGetTurbo()); }
    if (pauseWanted) { pauseWanted = false;if (mch.machine == MACHINE_SMS) MCHPauseButton(); }
    _Mouse();
    if (powerWanted) { powerWanted = false;MCHReset(); }
}
