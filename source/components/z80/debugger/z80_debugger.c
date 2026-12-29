// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      z80_debugger.c
//      Purpose :   Z80 debugger : keys, running, stopping, stepping and breakpoints.
//      Date :      12th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Running, the Z80 runs at full speed, with the breakpoint and the step over address
//      in z80.breakAddress[] : it stops before running either. Scroll Lock is checked between
//      calls of Z80Execute() (a scanline's worth). Stopped, Z80Execute() waits here
//      (keeping the display, USB and keys going) until it is told to step or run.
//
//          Scroll Lock Stop (running), and show the debugger ; stopped, run
//          F5, ESC     Run
//          F7          Step one instruction
//          F8          Step over a CALL, RST, DJNZ or repeating block instruction
//          F9          Breakpoint at the top of the disassembly (again : none)
//          F2          The disassembly back to the PC
//          F1          Reset the machine
//          0-9 A-F     The disassembly's address ; with SHIFT or CTRL, the memory's
//          UP, DOWN    The memory's address, a screenful back or on
//          F3          The memory is one of the machine's others (again : what the Z80 sees)
//          F4, F6      The one before, and after
//          F10         The other processor, if there is one
//          TAB         Held, shows the machine's display
//
//      There may be another processor, with a debugger like this one. The one that is stopped is waiting here, and F10 has it show the
//      other's screen and take its keys (ZDBVisit()), until F10 again. Running and resetting are then still done here. To step the
//      other, this one runs, and the other stops when it has done its instruction.
//

#include "common_module.h"
#include "keyboard_module.h"
#include "sound_module.h"
#include "usb_keycodes.h"
#include "z80_module.h"
#include "z80_debugger.h"
#include "debugger_local.h"

#define REDRAW          (100)                                                       // Milliseconds, while stopped
#define KEY_CALLS   (64)                                                            // Running, the keys are checked every so many
                                                                                    // calls : a few times a frame.

static int callsLeft = 0;

DEBUGGERSTATE zdb = {
    .running = true,
    .page = -1,
    .breakpoint = -1,
    .stepBreakpoint = -1
};

uint8_t (*zdbPeek)(uint16_t address) = NULL;
ZDBINFOFUNCTION zdbInfo = NULL;
void (*zdbPageName)(int page,char *buffer) = NULL;
static void (*machineReset)(void) = NULL;
static uint8_t (*pageRead)(int page,uint32_t offset) = NULL;                        // The machine's other memory (ZDBSetPages())
static int (*pageCount)(void) = NULL;
static int pageShown = 0;
static int (*otherVisit)(void) = NULL;                                              // The other processor's debugger (ZDBSetOther())
static void (*otherLeave)(void) = NULL;
static bool atOther = false;                                                        // Its screen is shown, not this one
static bool visiting = false;                                                       // This one is shown, but the other is waiting
static bool changeRequest = false;                                                  // F10
static void (*idle)(void) = NULL;

static bool startStopped = false,started = false;
static bool stepRequest = false,resetRequest = false,runRequest = false;
static bool runOnRelease = false;                                                   // Run when the key that asked is up.
static uint32_t lastKeyCheck,lastDraw;
static volatile bool pressed[256];                                                  // Since they were last looked at : ZDBKeyPressed()
static bool hit[256];                                                               // Those that were, at this look

/**
 * @brief      The machine's part : reading memory, its own lines, and resetting it.
 */
void ZDBSetMachine(uint8_t (*peek)(uint16_t address),ZDBINFOFUNCTION info,void (*reset)(void)) {
    zdbPeek = peek;zdbInfo = info;machineReset = reset;
}

/**
 * @brief      Memory that the processor can't see, for the dump to show.
 *
 * @param[in]  read   Reads a byte
 * @param[in]  count  How many there are
 * @param[in]  name   What one is called
 */
void ZDBSetPages(uint8_t (*read)(int page,uint32_t offset),int (*count)(void),void (*name)(int page,char *buffer)) {
    pageRead = read;pageCount = count;zdbPageName = name;
}

/**
 * @return     A byte for the memory dump.
 */
uint8_t ZDBReadData(uint32_t address) {
    return (zdb.page >= 0) ? pageRead(zdb.page,address) : zdbPeek(address);
}

/**
 * @brief      The other processor's debugger.
 *
 * @param[in]  visit  Its visit function, NULL if there isn't one
 * @param[in]  leave  Its leave function
 */
void ZDBSetOther(int (*visit)(void),void (*leave)(void)) { otherVisit = visit;otherLeave = leave; }

void ZDBSetIdle(void (*function)(void)) { idle = function; }

void ZDBStartStopped(void) {
    startStopped = true;
}

bool ZDBIsShowing(void) {
    return zdb.showing;
}

bool ZDBIsStopped(void) {
    return !zdb.running;
}

// *******************************************************************************************
//
//                                  Running and stopping
//
// *******************************************************************************************

static void _SetBreaks(bool on) {
    z80.breakAddress[0] = on ? zdb.breakpoint : -1;
    z80.breakAddress[1] = on ? zdb.stepBreakpoint : -1;
    z80.breakEnabled = on && (zdb.breakpoint >= 0 || zdb.stepBreakpoint >= 0);
}

static void _Redraw(void) {
    ZDBDrawScreen();
    ZDBPlatformShow();
    lastDraw = COMClock();
}

static void _KeysNow(void) { for (int i = 0;i < 256;i++) pressed[i] = false; }     // (Those already pressed were for the machine.)

/**
 * @brief      Stop : sound off, the screen showing the PC.
 */
static void _Stop(void) {
    if (otherLeave != NULL) otherLeave();                                           // (It may be part of the way through a step.)
    _SetBreaks(false);
    zdb.running = false;
    zdb.stepBreakpoint = -1;
    zdb.codeAddress = z80.pc;
    ZDBPlatformSound(false);
    zdb.showing = true;
    _KeysNow();
    _Redraw();
}

/**
 * @brief      One instruction (and an interrupt before it, if there is one).
 *
 * @return     T-states
 */
static int _StepOne(void) {
    _SetBreaks(false);
    return Z80ExecuteInstructions(1);
}

/**
 * @brief      Run (F5, or stepping over). If the PC is on a breakpoint, that instruction is
 *             run first.
 *
 * @return     T-states run getting off it.
 */
static int _Run(void) {
    int cycles = 0;
    if (z80.pc == zdb.breakpoint || z80.pc == zdb.stepBreakpoint) cycles = _StepOne();
    _SetBreaks(true);
    zdb.running = true;
    zdb.showing = false;
    ZDBPlatformShow();
    ZDBPlatformSound(true);
    return cycles;
}

/**
 * @brief      Where step over stops : after a CALL, RST, DJNZ or a repeating block
 *             instruction at the address, else -1 (it is just a step).
 */
int ZDBStepOverAddress(uint16_t address) {
    uint8_t op = zdbPeek(address);
    char buffer[32];
    int length = Z80Disassemble(address,buffer,zdbPeek);
    bool over = (op == 0xCD) || ((op & 0xC7) == 0xC4) || ((op & 0xC7) == 0xC7) || op == 0x10;
    if (op == 0xED) {
        uint8_t op2 = zdbPeek(address + 1);
        over = (op2 & 0xF4) == 0xB0;                                                // LDIR, CPIR, INIR, OTIR and the D ones
    }
    return over ? (uint16_t)(address + length) : -1;
}

// *******************************************************************************************
//
//                                          Keys
//
// *******************************************************************************************

static const uint8_t hexKeys[16] = {
    KEY_0,KEY_1,KEY_2,KEY_3,KEY_4,KEY_5,KEY_6,KEY_7,KEY_8,KEY_9,KEY_A,KEY_B,KEY_C,KEY_D,KEY_E,KEY_F
};

/**
 * @brief      A key has been pressed. (This is in the keyboard's task.) It is kept until the debugger looks, so one that is
 *             let go again before that isn't missed.
 *
 * @param[in]  code  Its USB code
 */
void ZDBKeyPressed(uint8_t code) { pressed[code] = true; }

/**
 * @brief      Take the keys pressed since last time, into hit[].
 */
static void _TakeKeys(void) {
    for (int i = 0;i < 256;i++) {
        hit[i] = pressed[i];
        if (hit[i]) pressed[i] = false;
    }
}

/**
 * @brief      Check the keys (at most once a millisecond), acting on those that have gone
 *             down.
 */
static void _Keys(void) {
    uint32_t now = COMClock();
    if (now == lastKeyCheck) return;
    lastKeyCheck = now;
    bool keys[256];
    for (int i = 0;i < 256;i++) keys[i] = KBDIsUSBKeyDown(i);
    _TakeKeys();
    #define PRESSED(k)  (hit[k])
    bool changed = false;
    if (zdb.running && !visiting) {
        if (PRESSED(KEY_SCROLLLOCK) && otherVisit == NULL) _Stop();
    } else {
        if (PRESSED(KEY_F1)) resetRequest = true;
        for (int i = 0;i < 16;i++) {                                                // Hex digits into the code address,
            if (PRESSED(hexKeys[i])) {                                              // with SHIFT or CTRL the data address.
                bool data = KBDIsKeyDown(KBD_MODIFIER);
                uint16_t *a = data ? &zdb.dataAddress : &zdb.codeAddress;
                *a = (uint16_t)((*a << 4) | i);
                changed = true;
            }
        }
        if (PRESSED(KEY_UP)) { zdb.dataAddress = (zdb.dataAddress - DBG_SCREENFUL);changed = true; }
        if (PRESSED(KEY_DOWN)) { zdb.dataAddress = (zdb.dataAddress + DBG_SCREENFUL);changed = true; }
        if (pageRead != NULL) {
            const int count = pageCount();
            if (PRESSED(KEY_F3)) { zdb.page = (zdb.page < 0) ? pageShown % count : -1;changed = true; }
            if (zdb.page >= 0 && (PRESSED(KEY_F4) || PRESSED(KEY_F6))) {
                pageShown = zdb.page = (zdb.page + (PRESSED(KEY_F6) ? 1 : count - 1)) % count;changed = true;
            }
        }
        if (PRESSED(KEY_F10) && otherVisit != NULL) changeRequest = true;
        if (PRESSED(KEY_F2)) { zdb.codeAddress = z80.pc;changed = true; }
        if (PRESSED(KEY_F5) || PRESSED(KEY_ESC) || PRESSED(KEY_SCROLLLOCK)) runOnRelease = true;
        if (runOnRelease && !keys[KEY_F5] && !keys[KEY_ESC] && !keys[KEY_SCROLLLOCK]) {
            runOnRelease = false;runRequest = true;                                 // Run once the key is up, so the
        }                                                                           // program doesn't see it.
        if (PRESSED(KEY_F7)) stepRequest = true;
        if (PRESSED(KEY_F8)) {
            zdb.stepBreakpoint = ZDBStepOverAddress(z80.pc);
            if (zdb.stepBreakpoint < 0) stepRequest = true; else runRequest = true;
        }
        if (PRESSED(KEY_F9)) {
            zdb.breakpoint = (zdb.breakpoint == zdb.codeAddress) ? -1 : zdb.codeAddress;
            changed = true;
        }
        bool showing = !keys[KEY_TAB];                                              // TAB held : the display.
        if (showing != zdb.showing) { zdb.showing = showing;changed = true; }
    }
    if (changed) _Redraw();
}

// *******************************************************************************************
//
//                                  With another processor
//
// *******************************************************************************************

/**
 * @brief      Called all the time by the other's debugger, which is waiting, while this one is what is shown.
 *
 * @param[in]  canStep  It isn't being held by the machine : if it is, there is no instruction to step
 *
 * @return     What to do : ZDB_VISIT_...
 */
int ZDBVisit(bool canStep) {
    if (!visiting) {
        if (!started) { started = true;ZDBPlatformStart(); }
        visiting = zdb.showing = true;
        runOnRelease = false;
        zdb.codeAddress = z80.pc;
        _KeysNow();_Redraw();
        return ZDB_VISIT_STAY;
    }
    _Keys();
    if (resetRequest) { resetRequest = false;return ZDB_VISIT_RESET; }
    bool isStep = stepRequest || (runRequest && zdb.stepBreakpoint >= 0);
    if (isStep && !canStep) { isStep = stepRequest = runRequest = false;zdb.stepBreakpoint = -1; }
    if (!isStep && !runRequest && !changeRequest) {
        if (COMClock() - lastDraw >= REDRAW) _Redraw();
        return ZDB_VISIT_STAY;
    }
    const int result = isStep ? ZDB_VISIT_RUN : changeRequest ? ZDB_VISIT_BACK : ZDB_VISIT_RUN;
    if (isStep) {                                                                   // It does it when it is next run, and is stopped.
        visiting = changeRequest = false;
        zdb.running = false;
    } else ZDBLeave();
    return result;
}

/**
 * @brief      Not stopped, or shown, or waiting to do anything.
 */
void ZDBLeave(void) {
    visiting = atOther = changeRequest = stepRequest = runRequest = runOnRelease = false;
    zdb.running = true;zdb.showing = false;zdb.stepBreakpoint = -1;
    _SetBreaks(true);
    ZDBPlatformShow();
}

// *******************************************************************************************
//
//                                      Z80Execute()
//
// *******************************************************************************************

/**
 * @brief      Z80Execute(), under the debugger.
 *
 * @param[in]  cycles  T-states to run
 *
 * @return     T-states run : stopped, it waits here, returning 0 only if the application
 *             is being closed.
 */
static int __attribute__((noinline)) _Execute(int cycles) {
    if (!started) {
        started = true;
        ZDBPlatformStart();
        _SetBreaks(true);
        if (startStopped && otherVisit == NULL) _Stop();
    }
    if (callsLeft < 0 || pressed[KEY_SCROLLLOCK] || !zdb.running) { callsLeft = KEY_CALLS;_Keys(); }
    int done = 0;
    while (true) {
        if (resetRequest) {                                                         // F1
            resetRequest = false;
            if (machineReset != NULL) machineReset(); else Z80Reset();
            zdb.codeAddress = z80.pc;
            if (!atOther) _Redraw();
        }
        if (zdb.running) break;
        if (runRequest) {
            runRequest = false;
            done += _Run();
            break;
        }
        if (stepRequest) {
            stepRequest = false;
            done += _StepOne();
            ZDBPlatformSound(false);                                                 // (The other one may have been running.)
            zdb.codeAddress = z80.pc;
            _Redraw();
            return done;
        }
        if (!COMAppRunning()) return done;                                          // Closed : let the application end.
        COMUpdate();
        if (idle != NULL) idle();
        if (atOther) {
            const int wanted = otherVisit();
            if (wanted == ZDB_VISIT_RESET) resetRequest = true;
            if (wanted == ZDB_VISIT_RUN) { atOther = false;runRequest = true; }
            if (wanted == ZDB_VISIT_BACK) { atOther = false;zdb.showing = true;_KeysNow();_Redraw(); }
            continue;
        }
        _Keys();
        if (COMClock() - lastDraw >= REDRAW) _Redraw();
        if (changeRequest) {                                                        // F10
            changeRequest = runOnRelease = false;
            atOther = true;zdb.showing = false;
            ZDBPlatformShow();
        }
    }
    done += Z80ExecuteInstructions(cycles);
    if (z80.breakHit) {
        z80.breakHit = false;
        _Stop();
    }
    return done;
}

/**
 * @brief      Z80Execute(), under the debugger. Nearly always there is nothing for it to do : it is
 *             running, and it isn't time to look at the keys (all of them, so not at each line).
 */
int ZDBExecute(int cycles) {
    if (--callsLeft < 0 || pressed[KEY_SCROLLLOCK] || !zdb.running || z80.breakEnabled) return _Execute(cycles);
    return Z80ExecuteInstructions(cycles);
}

/**
 * @brief      The CPU has been reset, which may have changed which processor it is : what is stopped at is this one's.
 */
void ZDBAfterReset(void) {
    _SetBreaks(zdb.running);
    if (visiting) zdb.codeAddress = z80.pc;
    zdb.frameStart = z80.totalCycles;
    _KeysNow();                                                                     // (This one may not have been running, so has old ones.)
}

/**
 * @brief      A frame begins : the cycles shown are counted from here.
 */
void ZDBNewFrame(void) { zdb.frameStart = z80.totalCycles; }
