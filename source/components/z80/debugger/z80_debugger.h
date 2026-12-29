// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      z80_debugger.h
//      Purpose :   Z80 debugger, on the board and in the runtime.
//      Date :      12th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Its names begin with ZDB, as the 68000's debugger is here too, and has DBG. (In the other emulators it has that.)
//
//      Compiled when CPU_DEBUGGER is defined. The machine calls ZDBExecute(), which runs Z80ExecuteInstructions() at full speed, with the
//      breakpoints in z80.breakAddress[] : the Z80 stops before running one. Scroll Lock
//      stops it and shows the debugger's screen ; the runtime's -debug option starts it stopped.
//      See documents/components/z80.md.
//
//      The screen is drawn in the middle of the display's frame buffer, over what is there,
//      which is put back when it goes. While it shows, the machine should not draw
//      (ZDBIsShowing()).
//

#pragma once

#include <stdint.h>
#include <stdbool.h>

enum { ZDB_VISIT_STAY,ZDB_VISIT_BACK,ZDB_VISIT_RUN,ZDB_VISIT_RESET };                 // The same in both debuggers

typedef void (*ZDBINFOFUNCTION)(int line,char *buffer);                             // "NAME\tVALUE\tNAME\tVALUE", 0-3

void ZDBSetMachine(uint8_t (*peek)(uint16_t address),ZDBINFOFUNCTION info,void (*reset)(void));
void ZDBSetPages(uint8_t (*read)(int page,uint32_t offset),int (*count)(void),void (*name)(int page,char *buffer)); // Other memory (F3)
void ZDBSetOther(int (*visit)(void),void (*leave)(void));                               // The other processor's debugger (F10)
int ZDBVisit(bool canStep);                                                             // What the other's is given for that : what to do,
void ZDBLeave(void);
void ZDBSetIdle(void (*function)(void));                                            // Called all the time while stopped
void ZDBStartStopped(void);                                                         // Start in the debugger (-debug)
int ZDBExecute(int cycles);                                                         // Z80Execute(), under the debugger
bool ZDBIsShowing(void);                                                            // The debugger's screen is on the display.
void ZDBKeyPressed(uint8_t code);                                                   // For every key, as it goes down, that isn't the menu's
bool ZDBIsStopped(void);
void ZDBNewFrame(void);                                                             // Call it as each frame begins : CY is the cycles since
void ZDBAfterReset(void);                                                           // Call it when the CPU has been reset.
int ZDBStepOverAddress(uint16_t address);                                           // After a CALL/RST/block there, else -1.
