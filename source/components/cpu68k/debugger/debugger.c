// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      debugger.c
//      Purpose :   68000 debugger : keys, running, stopping, stepping and breakpoints.
//      Date :      25th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Running, the CPU runs at full speed. The breakpoint and the step over address are in
//      the CPU's breakAddress[] : it stops before running either. Scroll Lock is checked between
//      calls of DBGExecute() (a line's worth, at most). Stopped, it waits here
//      (keeping the display, USB and keys going) until it is told to step or run.
//
//          Scroll Lock Stop (running), and show the debugger ; stopped, run
//          F5, ESC     Run
//          F7          Step one instruction
//          F8          Step over a BSR, JSR or TRAP
//          F9          Breakpoint at the top of the disassembly (again : none)
//          F2          The disassembly back to the PC
//          F1          Reset the machine
//          0-9 A-F     The disassembly's address ; with SHIFT or CTRL, the memory's
//          UP, DOWN    The memory's address, a screenful back or on
//          F3          The memory is one of the machine's others (again : what the 68000 sees)
//          F4, F6      The one before, and after
//          F10         The other processor, if there is one
//          TAB         Held, shows the machine's display
//
//      There may be another processor, with a debugger like this one. The one that is stopped is waiting here, and F10 has it show the
//      other's screen and take its keys (DBGVisit()), until F10 again. Running and resetting are then still done here. To step the
//      other, this one runs, and the other stops when it has done its instruction.
//

#include "common_module.h"
#include "keyboard_module.h"
#include "sound_module.h"
#include "usb_keycodes.h"
#include "cpu_module.h"
#include "cpu_debugger.h"
#include "debugger_local.h"

#define REDRAW          (100)                                                       // Milliseconds, while stopped
#define KEY_CALLS   (64)                                                            // Running, the keys are checked every so many
                                                                                    // calls : a few times a frame.

static int callsLeft = 0;

DEBUGGERSTATE dbg = {
    .running = true,
    .page = -1,
    .breakpoint = -1,
    .stepBreakpoint = -1
};

uint8_t (*dbgPeek)(uint32_t address) = NULL;
DBGINFOFUNCTION dbgInfo = NULL;
void (*dbgPageName)(int page,char *buffer) = NULL;
static void (*machineReset)(void) = NULL;
static uint8_t (*pageRead)(int page,uint32_t offset) = NULL;                        // The machine's other memory (DBGSetPages())
static int (*pageCount)(void) = NULL;
static int pageShown = 0;
static int (*otherVisit)(void) = NULL;                                              // The other processor's debugger (DBGSetOther())
static void (*otherLeave)(void) = NULL;
static bool atOther = false;                                                        // Its screen is shown, not this one
static bool visiting = false;                                                       // This one is shown, but the other is waiting
static bool changeRequest = false;                                                  // F10
static void (*idle)(void) = NULL;

static bool startStopped = false,started = false;
static bool stepRequest = false,resetRequest = false,runRequest = false;
static bool runOnRelease = false;                                                   // Run when the key that asked is up.
static uint32_t lastKeyCheck,lastDraw;
static volatile bool pressed[256];                                                  // Since they were last looked at : DBGKeyPressed()
static bool hit[256];                                                               // Those that were, at this look

/**
 * @brief      The machine's part : reading memory, its own lines, and resetting it.
 */
void DBGSetMachine(uint8_t (*peek)(uint32_t address),DBGINFOFUNCTION info,void (*reset)(void)) {
    dbgPeek = peek;dbgInfo = info;machineReset = reset;
}

/**
 * @brief      Memory that the processor can't see, for the dump to show.
 *
 * @param[in]  read   Reads a byte
 * @param[in]  count  How many there are
 * @param[in]  name   What one is called
 */
void DBGSetPages(uint8_t (*read)(int page,uint32_t offset),int (*count)(void),void (*name)(int page,char *buffer)) {
    pageRead = read;pageCount = count;dbgPageName = name;
}

/**
 * @return     A byte for the memory dump.
 */
uint8_t DBGReadData(uint32_t address) {
    return (dbg.page >= 0) ? pageRead(dbg.page,address) : dbgPeek(address);
}

/**
 * @brief      The other processor's debugger.
 *
 * @param[in]  visit  Its visit function, NULL if there isn't one
 * @param[in]  leave  Its leave function
 */
void DBGSetOther(int (*visit)(void),void (*leave)(void)) { otherVisit = visit;otherLeave = leave; }

void DBGSetIdle(void (*function)(void)) { idle = function; }

void DBGStartStopped(void) {
    startStopped = true;
}

bool DBGIsShowing(void) {
    return dbg.showing;
}

bool DBGIsStopped(void) {
    return !dbg.running;
}

// *******************************************************************************************
//
//                                  Running and stopping
//
// *******************************************************************************************

static void _SetBreaks(bool on) {
    cpu68k.breakAddress[0] = on ? dbg.breakpoint : -1;
    cpu68k.breakAddress[1] = on ? dbg.stepBreakpoint : -1;
}

static void _Redraw(void) {
    DBGDrawScreen();
    DBGPlatformShow();
    lastDraw = COMClock();
}

static void _KeysNow(void) { for (int i = 0;i < 256;i++) pressed[i] = false; }     // (Those already pressed were for the machine.)

/**
 * @brief      Stop : sound off, the screen showing the PC.
 */
static void _Stop(void) {
    if (otherLeave != NULL) otherLeave();                                           // (It may be part of the way through a step.)
    _SetBreaks(false);
    dbg.running = false;
    dbg.stepBreakpoint = -1;
    dbg.codeAddress = cpu68k.pc;
    DBGPlatformSound(false);
    dbg.showing = true;
    _KeysNow();
    _Redraw();
    lastDraw = COMClock() - REDRAW;                                                 // (The machine's time isn't known until
                                                                                    // this returns, so it is drawn again then.)
}

/**
 * @brief      One instruction (and an interrupt before it, if there is one).
 *
 * @return     Cycles
 */
static int _StepOne(void) {
    _SetBreaks(false);
    return CPUExecuteInstructions(1);
}

/**
 * @brief      Run (F5, or stepping over). If the PC is on a breakpoint, that instruction is
 *             run first.
 *
 * @return     Cycles run getting off it.
 */
static int _Run(void) {
    int cycles = 0;
    if ((int32_t)cpu68k.pc == dbg.breakpoint || (int32_t)cpu68k.pc == dbg.stepBreakpoint) cycles = _StepOne();
    _SetBreaks(true);
    dbg.running = true;
    dbg.showing = false;
    DBGPlatformShow();
    DBGPlatformSound(true);
    return cycles;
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
void DBGKeyPressed(uint8_t code) { pressed[code] = true; }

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
    if (dbg.running && !visiting) {
        if (PRESSED(KEY_SCROLLLOCK)) _Stop();
    } else {
        if (PRESSED(KEY_F1)) resetRequest = true;
        for (int i = 0;i < 16;i++) {                                                // Hex digits into the code address,
            if (PRESSED(hexKeys[i])) {                                              // with SHIFT or CTRL the data address.
                bool data = KBDIsKeyDown(KBD_MODIFIER);
                uint32_t *a = data ? &dbg.dataAddress : &dbg.codeAddress;
                *a = ((*a << 4) | i) & 0xFFFFFF;
                changed = true;
            }
        }
        if (PRESSED(KEY_UP)) { dbg.dataAddress = (dbg.dataAddress - DBG_SCREENFUL) & 0xFFFFFF;changed = true; }
        if (PRESSED(KEY_DOWN)) { dbg.dataAddress = (dbg.dataAddress + DBG_SCREENFUL) & 0xFFFFFF;changed = true; }
        if (pageRead != NULL) {
            const int count = pageCount();
            if (PRESSED(KEY_F3)) { dbg.page = (dbg.page < 0) ? pageShown % count : -1;changed = true; }
            if (dbg.page >= 0 && (PRESSED(KEY_F4) || PRESSED(KEY_F6))) {
                pageShown = dbg.page = (dbg.page + (PRESSED(KEY_F6) ? 1 : count - 1)) % count;changed = true;
            }
        }
        if (PRESSED(KEY_F10) && otherVisit != NULL) changeRequest = true;
        if (PRESSED(KEY_F2)) { dbg.codeAddress = cpu68k.pc;changed = true; }
        if (PRESSED(KEY_F5) || PRESSED(KEY_ESC) || PRESSED(KEY_SCROLLLOCK)) runOnRelease = true;
        if (runOnRelease && !keys[KEY_F5] && !keys[KEY_ESC] && !keys[KEY_SCROLLLOCK]) {
            runOnRelease = false;runRequest = true;                                 // Run once the key is up, so the
        }                                                                           // program doesn't see it.
        if (PRESSED(KEY_F7)) stepRequest = true;
        if (PRESSED(KEY_F8)) {
            dbg.stepBreakpoint = DBGStepOverAddress(cpu68k.pc);
            if (dbg.stepBreakpoint < 0) stepRequest = true; else runRequest = true;
        }
        if (PRESSED(KEY_F9)) {
            dbg.breakpoint = (dbg.breakpoint == (int32_t)dbg.codeAddress) ? -1 : (int32_t)dbg.codeAddress;
            changed = true;
        }
        bool showing = !keys[KEY_TAB];                                              // TAB held : the display.
        if (showing != dbg.showing) { dbg.showing = showing;changed = true; }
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
 * @return     What to do : DBG_VISIT_...
 */
int DBGVisit(bool canStep) {
    if (!visiting) {
        if (!started) { started = true;DBGPlatformStart(); }
        visiting = dbg.showing = true;
        runOnRelease = false;
        dbg.codeAddress = cpu68k.pc;
        _KeysNow();_Redraw();
        return DBG_VISIT_STAY;
    }
    _Keys();
    if (resetRequest) { resetRequest = false;return DBG_VISIT_RESET; }
    bool isStep = stepRequest || (runRequest && dbg.stepBreakpoint >= 0);
    if (isStep && !canStep) { isStep = stepRequest = runRequest = false;dbg.stepBreakpoint = -1; }
    if (!isStep && !runRequest && !changeRequest) {
        if (COMClock() - lastDraw >= REDRAW) _Redraw();
        return DBG_VISIT_STAY;
    }
    const int result = isStep ? DBG_VISIT_RUN : changeRequest ? DBG_VISIT_BACK : DBG_VISIT_RUN;
    if (isStep) {                                                                   // It does it when it is next run, and is stopped.
        visiting = changeRequest = false;
        dbg.running = false;CPUStopExecution();
    } else DBGLeave();
    return result;
}

/**
 * @brief      Not stopped, or shown, or waiting to do anything.
 */
void DBGLeave(void) {
    visiting = atOther = changeRequest = stepRequest = runRequest = runOnRelease = false;
    dbg.running = true;dbg.showing = false;dbg.stepBreakpoint = -1;
    _SetBreaks(true);
    DBGPlatformShow();
}

/**
 * @brief      Stop, and reset the machine : for the other's debugger, which is in the middle of one of this one's instructions.
 */
void DBGStopAndReset(void) {
    DBGLeave();
    dbg.running = false;dbg.showing = resetRequest = true;
    CPUStopExecution();
}

// *******************************************************************************************
//
//                                      DBGExecute()
//
// *******************************************************************************************

/**
 * @brief      Run the CPU, under the debugger.
 *
 * @param[in]  cycles  Cycles to run
 *
 * @return     Cycles run : stopped, it waits here, returning 0 only if the application
 *             is being closed.
 */
static int __attribute__((noinline)) _Execute(int cycles) {
    if (!started) {
        started = true;
        DBGPlatformStart();
        _SetBreaks(true);
        if (startStopped) _Stop();
    }
    if (callsLeft < 0 || pressed[KEY_SCROLLLOCK] || !dbg.running) { callsLeft = KEY_CALLS;_Keys(); }
    int done = 0;
    while (true) {
        if (resetRequest) {                                                         // F1
            resetRequest = false;
            if (machineReset != NULL) machineReset();
            dbg.codeAddress = cpu68k.pc;
            if (!atOther) _Redraw();
        }
        if (dbg.running) break;
        if (runRequest) {
            runRequest = false;
            done += _Run();
            break;
        }
        if (stepRequest) {
            stepRequest = false;
            done += _StepOne();
            DBGPlatformSound(false);                                                 // (The other one may have been running.)
            dbg.codeAddress = cpu68k.pc;
            lastDraw = COMClock() - REDRAW;                                         // Drawn next time, as in _Stop().
            return done;
        }
        if (!COMAppRunning()) return done;                                          // Closed : let the application end.
        COMUpdate();
        if (idle != NULL) idle();
        if (atOther) {
            const int wanted = otherVisit();
            if (wanted == DBG_VISIT_RESET) resetRequest = true;
            if (wanted == DBG_VISIT_RUN) { atOther = false;runRequest = true; }
            if (wanted == DBG_VISIT_BACK) { atOther = false;dbg.showing = true;_KeysNow();_Redraw(); }
            continue;
        }
        _Keys();
        if (COMClock() - lastDraw >= REDRAW) _Redraw();
        if (changeRequest) {                                                        // F10
            changeRequest = runOnRelease = false;
            atOther = true;dbg.showing = false;
            DBGPlatformShow();
        }
    }
    done += CPUExecuteInstructions(cycles);
    if (cpu68k.breakHit) {
        cpu68k.breakHit = false;
        _Stop();
    }
    return done;
}

/**
 * @brief      Run the CPU, under the debugger. Nearly always there is nothing for it to do : it is
 *             running, and it isn't time to look at the keys (all of them, so not at each line).
 */
int DBGExecute(int cycles) {
    if (--callsLeft < 0 || pressed[KEY_SCROLLLOCK] || !dbg.running) return _Execute(cycles);
    return CPUExecuteInstructions(cycles);
}

/**
 * @brief      The CPU has been reset, which forgets the breakpoints.
 */
void DBGAfterReset(void) {
    _SetBreaks(dbg.running);
    if (visiting) dbg.codeAddress = cpu68k.pc;
    dbg.frameStart = cpu68k.totalCycles;
    _KeysNow();                                                                     // (This one may not have been running, so has old ones.)
}

/**
 * @brief      A frame begins : the cycles shown are counted from here.
 */
void DBGNewFrame(void) { dbg.frameStart = cpu68k.totalCycles; }
