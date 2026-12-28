// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_machine.c
//      Purpose :   Putting the machine together : starting it, and running a frame
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A frame is run a line at a time. A line's picture is asked for a little after the line begins, as an interrupt at its
//      start has had time to change something by then, and games count on that.
//
//      The Genesis's Z80 is brought up to date at the end of each line, and before then if the 68000 wants to know about it.
//

#include <string.h>
#include <stdlib.h>
#include "genesis_module.h"
#include "segavdp_module.h"
#include "cpu_module.h"
#include "z80_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif
#ifdef CPU_DEBUGGER
#include "cpu_debugger.h"
#include "z80_debugger.h"
#endif

#define V_FLAG_AT       (588)                                                       // The status says that the picture has ended a little before
#define V_INTERRUPT_AT  (788)                                                       // Clocks into the first line after the picture
#define SEND_LINES      (8)                                                         // Lines are sent to be drawn this many at a time,
#define LINES_LATE      (96)                                                        // This many may still be to draw when the next picture begins,
#define SOUND_LINES     (32)                                                        // and the sound told how far it can go
#define NORMAL_68000    (MCH_CLOCKS_68000 * 16)
#define FASTEST_68000   (NORMAL_68000 / 4)

MCHSTATE mch = { .machine = MACHINE_GENESIS,.each = NORMAL_68000 };

static int region = REGION_AUTO;                                                    // What is wanted
static int hasFM = 1,isTurbo = 0;
static bool pauseWanted = false;
static uint32_t frameTime;                                                          // When this frame began
static int64_t clocks = 0;                                                          // Ever

void *MCHAllocate(uint32_t size,bool isFast) {
    #ifdef RUNTIME
    return calloc(1,size);
    #else
    void *p = isFast ? heap_caps_calloc(1,size,MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL) : NULL;
    return (p != NULL) ? p : heap_caps_calloc(1,size,MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    #endif
}

// *******************************************************************************************
//
//                                          Settings
//
// *******************************************************************************************

int MCHGetRegion(void) { return region; }
void MCHSetRegion(int r) { region = r; }
int MCHGetFM(void) { return hasFM; }
void MCHSetFM(int on) { hasFM = on != 0; }
int MCHGetTurbo(void) { return isTurbo; }
void MCHSetTurbo(int on) { isTurbo = on != 0;mch.each = NORMAL_68000; }
bool MCHHasCartridge(void) { return cart.rom != NULL; }
void MCHPauseButton(void) { pauseWanted = true; }

/**
 * @brief      Turbo : a frame has taken this long, and could take so long. The 68000 is made up to 4 times as fast, as there is time.
 */
void MCHAdjustTurbo(int taken,int most) {
    if (!isTurbo || mch.machine != MACHINE_GENESIS) return;
    if (taken > most * 9 / 10) mch.each += 4; else if (taken < most * 3 / 4) mch.each -= 1;
    if (mch.each < FASTEST_68000) mch.each = FASTEST_68000;
    if (mch.each > NORMAL_68000) mch.each = NORMAL_68000;
}

const char *MCHName(void) {
    if (mch.machine == MACHINE_GAMEGEAR) return "Game Gear";
    if (mch.machine == MACHINE_SMS) return mch.isPAL ? "Master System, Europe" : mch.isForeign ? "Master System, USA" : "Master System, Japan";
    return mch.isPAL ? "Genesis, Europe" : mch.isForeign ? "Genesis, USA" : "Genesis, Japan";
}

// *******************************************************************************************
//
//                                            Time
//
// *******************************************************************************************

int MCHClockRate(void) { return mch.isPAL ? MCH_CLOCK_PAL : MCH_CLOCK_NTSC; }
int MCHFrameTime(void) { return (int)((int64_t)(mch.isPAL ? 313 : 262) * VDP_LINE_CLOCKS * 1000000 / MCHClockRate()); }
int64_t MCHClock(void) { return clocks; }

static void _FrameDone(int lines) {
    frameTime += lines * VDP_LINE_CLOCKS;clocks += lines * VDP_LINE_CLOCKS;
    AUDAdvance(frameTime);
    VIDSend();
    SAVUpdate();
}

// *******************************************************************************************
//
//                                          A frame
//
// *******************************************************************************************

static void KEEPINRAM(_RunGenesis)(bool draw) {
    const int lines = VDPTotalLines();
    uint64_t ran = 0;
    VDPStartFrame(draw);
    for (int line = 0;line < lines;line++) {
        const uint32_t start = frameTime + line * VDP_LINE_CLOCKS;
        VDPStartLine(line,start);
        const int active = VDPActiveLines();
        if (line < active) {
            uint32_t when;
            int counters;
            const bool isSeen = PADSeeLine(line,start + VDP_DRAW_AT,&when,&counters);
            ran += MEMRun(start + VDP_DRAW_AT);
            VDPDrawLine(line);
            if (isSeen) { ran += MEMRun(when);VDPSeeLight(when,counters); }         // The light gun
            if (line % SEND_LINES == SEND_LINES - 1) VIDSend();
            if (line == active - LINES_LATE) VIDMark();
        } else if (line == active) {
            ran += MEMRun(start + V_FLAG_AT);
            VDPVerticalFlag();                                                      // (Ex-Mutants and Tyrants wait for it with interrupts on.)
            ran += MEMRun(start + V_INTERRUPT_AT);
            VDPVerticalInterrupt();
            SZ80Interrupt(true,start + V_INTERRUPT_AT);
        } else if (line == active + 1) {                                            // (It lasts for a line.)
            ran += MEMRun(start + V_INTERRUPT_AT);
            SZ80Interrupt(false,start + V_INTERRUPT_AT);
        }
        ran += MEMRun(start + VDP_LINE_CLOCKS);
        SZ80Run(start + VDP_LINE_CLOCKS);
        if (line % SOUND_LINES == SOUND_LINES - 1) AUDAdvance(start + VDP_LINE_CLOCKS);
    }
    MCHGetStatistics()->cycles += ran;
    _FrameDone(lines);
}

static void KEEPINRAM(_RunSMS)(bool draw) {
    const int lines = SVDTotalLines();
    if (pauseWanted) { pauseWanted = false;Z80NMI(); }
    SVDStartFrame(draw);
    for (int line = 0;line < lines;line++) {
        const uint32_t start = frameTime + line * VDP_LINE_CLOCKS;
        smsvdp.lineTime = start;
        SVDStartLine(line);
        if (line < SVDActiveLines()) {
            uint32_t when;
            int counters;
            PADSeeLine(line,start + VDP_DRAW_AT,&when,&counters);
            SMSRun(start + VDP_DRAW_AT);
            SVDDrawLine(line);
            if (line % SEND_LINES == SEND_LINES - 1) VIDSend();
            if (line == SVDActiveLines() - LINES_LATE) VIDMark();
        }
        SMSRun(start + VDP_LINE_CLOCKS);
        if (line % SOUND_LINES == SOUND_LINES - 1) AUDAdvance(start + VDP_LINE_CLOCKS);
    }
    MCHGetStatistics()->cycles += lines * VDP_LINE_CLOCKS / MCH_CLOCKS_Z80;
    _FrameDone(lines);
}

void MCHRunFrame(bool draw) {
    PADUpdate();
    #ifdef CPU_DEBUGGER
    DBGNewFrame();ZDBNewFrame();
    #endif
    if (mch.machine == MACHINE_GENESIS) _RunGenesis(draw); else _RunSMS(draw);
}

// *******************************************************************************************
//
//                                      Looking at its memory
//
// *******************************************************************************************

uint8_t MCHPeek(uint32_t a) { return (mch.machine == MACHINE_GENESIS) ? MEMPeek(a) : SMSPeek(a); }
void MCHPoke(uint32_t a,uint8_t d) { if (mch.machine == MACHINE_GENESIS) MEMPoke(a,d); else SMSPoke(a,d); }
uint8_t MCHPeekZ80(uint32_t a) { return (mch.machine == MACHINE_GENESIS) ? SZ80Peek(a) : SMSPeek(a); }
void MCHPokeZ80(uint32_t a,uint8_t d) {
    if (mch.machine != MACHINE_GENESIS) SMSPoke(a,d); else if ((a & 0xFFFF) < 0x4000) sz80.ram[a & 0x1FFF] = d;
}

// *******************************************************************************************
//
//                                          The debuggers
//
// *******************************************************************************************

#ifdef CPU_DEBUGGER

static uint8_t _Peek68(uint32_t a) { return MEMPeek(a); }
static uint8_t _PeekZ80(uint16_t a) { return MCHPeekZ80(a); }

static void _Info68(int item,const char **name,char *value) {                       // Two columns of three
    static const char *const names[6] = { "LN","IRQ","VA","ZPC","ZST","ZWN" };
    *name = names[item];
    switch (item) {
        case 0: sprintf(value,"%d",vdp.line);break;
        case 1: sprintf(value,"%d",VDPInterruptLevel());break;
        case 2: sprintf(value,"%04X",(unsigned)(vdp.address & 0xFFFF));break;       // The video chip's address
        case 3: sprintf(value,"%04X",z80.pc);break;                                 // The Z80, what it is doing, and its window
        case 4: strcpy(value,sz80.isReset ? "RESET" : sz80.isStopped ? "STOP" : "RUN");break;
        case 5: sprintf(value,"%06X",(unsigned)sz80.window);break;
    }
}

static void _InfoZ80(int line,char *buffer) {
    if (mch.machine == MACHINE_GENESIS) {
        switch (line) {
            case 0: sprintf(buffer,"WIN\t%03X",(unsigned)(sz80.window >> 12));break; // Where its window is, less three digits
            case 1: sprintf(buffer,"BUS\t%s",sz80.isReset ? "RESET" : sz80.isStopped ? "STOP" : "RUN");break;
            case 2: sprintf(buffer,"LN\t%d",vdp.line);break;
        }
        return;
    }
    switch (line) {
        case 0: sprintf(buffer,"BK\t%02X %02X\tB2\t%02X",SMSGetBank(0),SMSGetBank(1),SMSGetBank(2));break; // What 16K each piece is
        case 1: sprintf(buffer,"VDP\t%02X %02X\tVA\t%04X",smsvdp.reg[0],smsvdp.reg[1],smsvdp.address);break;
        case 2: sprintf(buffer,"LN\t%d",smsvdp.line);break;
        case 3: sprintf(buffer,"ST\t%02X",smsvdp.status);break;
    }
}

bool MCHDebuggerIsShowing(void) { return DBGIsShowing() || ZDBIsShowing(); }
void MCHDebuggerIdle(void (*function)(void)) { DBGSetIdle(function);ZDBSetIdle(function); }
void MCHDebuggerStart(void) { DBGStartStopped();ZDBStartStopped(); }

//
//      F3 : the memory that they can't see.
//
enum { PAGE_VRAM,PAGE_CRAM,PAGE_VSRAM,PAGE_RAM,PAGE_Z80,GENESIS_PAGES };
#define SMS_PAGES       (2)                                                         // Before the cartridge's, of 16K

static uint8_t _Word(const uint16_t *p,uint32_t a) { return (a & 1) ? p[a >> 1] : p[a >> 1] >> 8; }

static uint8_t _ReadPage(int page,uint32_t a) {
    if (mch.machine != MACHINE_GENESIS) {
        if (page == PAGE_VRAM) return ((const uint8_t *)vdp.vram)[a & 0x3FFF];
        if (page == PAGE_CRAM) return smsvdp.cram[a & 63];
        return cart.rom[((uint32_t)(page - SMS_PAGES) * 0x4000 + (a & 0x3FFF)) % cart.size];
    }
    switch (page) {
        case PAGE_VRAM: return VDPPeekVRAM(a);
        case PAGE_CRAM: return _Word(vdp.cram,a & 127);
        case PAGE_VSRAM: return _Word(vdp.vsram,a & 127);
        case PAGE_RAM: return MEMPeek(0xFF0000 | (a & 0xFFFF));
        default: return sz80.ram[a & 0x1FFF];
    }
}

static int _CountPages(void) { return (mch.machine == MACHINE_GENESIS) ? GENESIS_PAGES : SMS_PAGES + (int)((cart.size + 0x3FFF) / 0x4000); }

static void _NamePage(int page,char *buffer) {
    static const char *const names[GENESIS_PAGES] = { "Video memory","Colours","Vertical scrolling","68000's RAM","Z80's RAM" };
    if (mch.machine == MACHINE_GENESIS || page < SMS_PAGES) strcpy(buffer,names[page]); else sprintf(buffer,"Cartridge, 16K number $%02X",page - SMS_PAGES);
}

//
//      F10 : on the Genesis, each has the other.
//
static int _VisitZ80(void) { return ZDBVisit(!sz80.isReset && !sz80.isStopped); }
static int _Visit68(void) { return DBGVisit(true); }

static void _ResetFromZ80(void) {
    if (mch.machine != MACHINE_GENESIS) { MCHReset();return; }
    ZDBLeave();DBGStopAndReset();                                                   // The 68000 is in an instruction.
}

static void _ResetDebuggers(void) {
    static int was = -1;
    const bool hasBoth = mch.machine == MACHINE_GENESIS;
    if (was != hasBoth) { was = hasBoth;DBGLeave();ZDBLeave(); }
    ZDBSetOther(hasBoth ? _Visit68 : NULL,hasBoth ? DBGLeave : NULL);
    DBGAfterReset();ZDBAfterReset();
}

static void _StartDebuggers(void) {
    DBGSetMachine(_Peek68,_Info68,MCHReset);
    ZDBSetMachine(_PeekZ80,_InfoZ80,_ResetFromZ80);
    DBGSetPages(_ReadPage,_CountPages,_NamePage);ZDBSetPages(_ReadPage,_CountPages,_NamePage);
    DBGSetOther(_VisitZ80,ZDBLeave);
}

#else

bool MCHDebuggerIsShowing(void) { return false; }
void MCHDebuggerIdle(void (*function)(void)) { }
void MCHDebuggerStart(void) { }
static void _StartDebuggers(void) { }

#endif

// *******************************************************************************************
//
//                                      Starting, and restarting
//
// *******************************************************************************************

bool MCHInitialise(void) {
    uint16_t *vram = MCHAllocate(VDP_VRAM_WORDS * 2,MCH_ALLOCATE_FAST);
    uint16_t *drawn = MCHAllocate(VDP_VRAM_WORDS * 2,MCH_ALLOCATE_FAST);
    if (!MEMInitialise() || !SZ80Initialise() || !SMSInitialise() || !CARInitialise() || !SAVInitialise() || !PADInitialise()) return false;
    if (!VDPInitialise(vram) || !VDPDrawInitialise(drawn) || !VIDInitialise()) return false;
    _StartDebuggers();
    mch.isStarted = true;
    return true;
}

/**
 * @brief      Off and on. It is whichever machine the cartridge is for, and where that is for, unless it has been told otherwise.
 */
void MCHReset(void) {
    const int where = (region == REGION_AUTO) ? cart.region : region;
    mch.machine = cart.machine;
    mch.isPAL = where == REGION_EUROPE && mch.machine != MACHINE_GAMEGEAR;
    mch.isForeign = where != REGION_JAPAN;
    mch.each = NORMAL_68000;
    mch.time = frameTime;
    pauseWanted = false;
    AUDWrite(SOUND_START,mch.machine,mch.isPAL,frameTime);
    PADReset();
    if (mch.machine == MACHINE_GENESIS) {
        VDPReset(mch.isPAL,mch.time);
        SZ80Reset();
        MEMReset();
    } else {
        SVDReset(mch.isPAL,mch.machine == MACHINE_GAMEGEAR,true);
        SMSReset();
    }
    #ifdef CPU_DEBUGGER
    _ResetDebuggers();
    #endif
    VIDRedraw();
}
