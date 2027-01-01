// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      control.c
//      Purpose :   Control of the Genesis from the PC, over the serial link.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A program on the PC (source/scripts/control.py) sends commands over the serial
//      link : on the board the USB-C port the log uses, in the runtime a TCP port (-control).
//      They are done by CTLUpdate(), between its frames.
//
//      A command is a line of text : a word, then its arguments, separated by spaces. Every
//      number, and every name or data, is in hex (names and data as two digits a byte), so
//      nothing needs quoting. The reply is a line : "OK", perhaps followed by a space and
//      the answer, or "ERR" and a message.
//
//      HELLO                       Start : the log is turned off. OK GENESISCONTROL <version>
//      BYE                         End : the log is turned on again (also after 10s silence).
//      STATUS                      OK <paused> <frames left to run> <frame count>
//      DIR <dir>                   OK <entries> : each <D or F>:<size>:<name>, comma separated
//      READ <file> <offset> <n>    OK <data> : up to n bytes (n up to 4096) from offset
//      WRITE <file> <offset> <data>   Write into an existing file (extending it at its end)
//      ZERO <file> <offset> <n>    Write zeros, as WRITE
//      CREATE <file>               A new empty file (replacing any)
//      DELETE <file>               Delete a file, or an empty directory
//      RENAME <old> <new>
//      MKDIR <dir>
//      REGS                        OK then the 68000's D0-D7 A0-A7 PC SR, or the Z80's AF BC DE HL IX IY SP PC AF' BC' DE' HL' I R IM
//      SETREG <reg> <value>        By those names
//      REGSZ80                     The Z80's, in either machine
//      PEEK <address> <n>          OK <data> : up to 4096 bytes, as the processor sees them now
//      POKE <address> <data>
//      PEEKZ80, POKEZ80            The same, as the Z80 sees them
//      PEEKVRAM, PEEKCRAM          The video chip's memory, and its colours (words, but for the Master System's)
//      RESET                       Turn it off and on
//      JOYSTICK <n> <bits>         Hold a pad's buttons, 0 to 4 : the PAD_ values
//      GUN <x> <y> <pulled>        Point the light gun at a pixel, and pull the trigger or not
//      MOUSE <x> <y> <buttons>     Move the mouse by this (16 bits, signed) : 1 left, 2 right, 4 middle
//      PAUSEBUTTON                 The Master System's
//      PORT <n> [<device>]         OK <device> <name> : what is in socket 0 or 1
//      REGION [<n>]                OK <n> <what it is> : 0 as the cartridge says, 1 USA, 2 Europe, 3 Japan
//      CART [<name>]               OK <machine> <name> : what cartridge is in, or put one in, or - for none, and restart
//      PAUSE, RESUME               Stop and start it
//      RUN <frames>                Run that many frames, then pause
//      TURBO [<n>]                 OK <n> : 0 or 1
//      SPEED [n]                   OK <n> : times real speed, 0 flat out
//      KEYS <modifiers> [codes]    Hold these USB keys (hex pairs, 6 at most), until the next KEYS
//      NETWORK [<in>]              OK <state> <address> : 0 off, 1 broken, 2 no cable, 3 no address,
//                                  4 ready. <in> 0 pretends that the cable is out, 1 in
//      REPORT <type> <id> <data>   Pretend that a USB device sent this : D (its descriptor), G
//                                  (a pad), U (unplugged) or M (mouse). id is its VID and PID
//      STATS                       OK <us> <cycles> <us busy> <frames> <drawn> <free memory> <us in a frame>
//      SOUND                       OK <data> : the last 10ms played, 16 bit samples, left, right
//      TASKS                       OK <name>:<core>:<us>, ... since the last TASKS (the board)
//      LINE <y>                    OK <count><colour>... : a line of the display (720), count 3
//                                  digits, colour 6 (red, green, blue) ; or = as the one above
//

#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "control_module.h"
#include "hid_module.h"
#include "hid_module_local.h"
#include "genesis_module.h"
#include "segavdp_module.h"
#include "cpu_module.h"
#include "z80_module.h"
#include "network_module.h"
#include "keyboard_module.h"
#include "sound_module.h"
#include "storage_module.h"
#include "display_module.h"

#define VERSION         (1)
#define MAX_REPORT      (512)                                                       // and a USB report
#define MAX_DATA        (4096)                                                      // Bytes a command or reply carries
#define LINE_SIZE       (DSP_WIDTH * 9 + 64)                                        // (A LINE, with every pixel different)
#define TIMEOUT_MS      (10000)                                                     // Silence : the log comes back.
#define TIME_SLICE_MS   (20)                                                        // Longest CTLUpdate() runs for

static char *command = NULL;                                                        // The line coming in
static int commandLength = 0;
static char *reply;                                                                 // The line going out
static uint8_t *data;                                                               // (These are malloced : in PSRAM on the board.)
static bool connected = false;
static uint32_t lastCommand;

// *******************************************************************************************
//
//                                      Arguments
//
// *******************************************************************************************

static char *arguments[4];
static int argumentCount;

#define CTL_OWN_CTLSetWaiting
#define CTL_OWN_IsForFiles
#define CTL_NO_IsForFiles
static bool isNew = false;
#include "control_shared.h"

// *******************************************************************************************
//
//                                      The machine's commands
//
// *******************************************************************************************

static void _RegistersZ80(void) {
    _Reply("OK");
    const uint16_t words[] = { z80.af.w,z80.bc.w,z80.de.w,z80.hl.w,z80.ix.w,z80.iy.w,z80.sp.w,z80.pc,z80.af_.w,z80.bc_.w,z80.de_.w,z80.hl_.w };
    for (int i = 0;i < 12;i++) _AddText(" %04X",words[i]);
    _AddText(" %02X",z80.i);_AddText(" %02X",(z80.r & 0x7F) | z80.r7);_AddText(" %X",z80.im);
}

static void _Registers(void) {
    if (mch.machine != MACHINE_GENESIS) { _RegistersZ80();return; }
    _Reply("OK");
    for (int i = 0;i < 16;i++) _AddText(" %08X",cpu68k.r[i]);
    _AddText(" %06X",cpu68k.pc);_AddText(" %04X",CPUGetSR());
}

static void _SetRegister(void) {
    uint32_t value;
    if (argumentCount < 3 || !_Number(2,&value)) { _Error("arguments",0);return; }
    char *r = arguments[1];
    for (char *p = r;*p != '\0';p++) *p = toupper(*p);
    _Reply("OK");
    if (mch.machine == MACHINE_GENESIS) {
        if ((r[0] == 'D' || r[0] == 'A') && r[1] >= '0' && r[1] <= '7' && r[2] == '\0') { cpu68k.r[(r[0] == 'A' ? 8 : 0) + r[1] - '0'] = value;return; }
        if (strcmp(r,"PC") == 0) { cpu68k.pc = value & 0xFFFFFE;return; }
        if (strcmp(r,"SR") == 0) { CPUSetSR(value & 0xFFFF);return; }
    } else {
        static const char *names[] = { "AF","BC","DE","HL","IX","IY","SP","AF'","BC'","DE'","HL'" };
        Z80PAIR *pairs[] = { &z80.af,&z80.bc,&z80.de,&z80.hl,&z80.ix,&z80.iy,&z80.sp,&z80.af_,&z80.bc_,&z80.de_,&z80.hl_ };
        for (int i = 0;i < 11;i++) if (strcmp(r,names[i]) == 0) { pairs[i]->w = value;return; }
        if (strcmp(r,"PC") == 0) { z80.pc = value;return; }
        if (strcmp(r,"I") == 0) { z80.i = value;return; }
        if (strcmp(r,"R") == 0) { z80.r = value;z80.r7 = value & 0x80;return; }
        if (strcmp(r,"IM") == 0 && value <= 2) { z80.im = value;return; }
    }
    _Error("register",0);
}

static uint8_t _PeekVideo(uint32_t a) { return VDPPeekVRAM(a); }
static uint8_t _PeekColours(uint32_t a) {
    if (mch.machine != MACHINE_GENESIS) return smsvdp.cram[a & 63];
    return (a & 1) ? vdp.cram[(a >> 1) & 63] : vdp.cram[(a >> 1) & 63] >> 8;
}

static void _Peek(uint8_t (*peek)(uint32_t a)) {
    uint32_t address,count;
    if (!_Number(1,&address) || !_Number(2,&count) || count > MAX_DATA) { _Error("arguments",0);return; }
    for (uint32_t i = 0;i < count;i++) data[i] = peek(address + i);
    _Reply("OK ");
    _AddHex(data,count);
}

static void _Poke(void (*poke)(uint32_t a,uint8_t d)) {
    uint32_t address;
    int count = _Bytes(2,data,MAX_DATA);
    if (!_Number(1,&address) || count < 0) { _Error("arguments",0);return; }
    for (int i = 0;i < count;i++) poke(address + i,data[i]);
    _Reply("OK");
}

static void _Joystick(void) {
    uint32_t n,bits;
    if (!_Number(1,&n) || !_Number(2,&bits) || n >= PADS || bits > 0xFFF) { _Error("arguments",0);return; }
    PADHold(n,bits);
    _Reply("OK");
}

bool CTLHasNewCartridge(void) { const bool was = isNew;isNew = false;return was; }

static void _Cartridge(void) {
    char name[FS_MAXFILENAMESIZE+1];
    if (argumentCount > 1) {
        if (!_Name(1,name) || !CARInsert((strcmp(name,"-") == 0) ? "" : name)) { _Error(CARProblem(),0);return; }
        MCHReset();isNew = true;
    }
    _Reply("OK");_AddText(" %X ",mch.machine);
    _AddHex((const uint8_t *)CARWhere(),strlen(CARWhere()));
}

static void _Turbo(void) {
    uint32_t n;
    if (_Number(1,&n)) MCHSetTurbo(n != 0);
    _Reply("OK");_AddText(" %X",MCHGetTurbo());
}

static void _Speed(void) {
    uint32_t n;
    if (argumentCount > 1) {
        if (!_Number(1,&n) || n > MCH_MAX_SPEED) { _Error("arguments",0);return; }
        MCHSetSpeed(n);
    }
    _Reply("OK");_AddText(" %X",MCHGetSpeed());
}

static void _Run(void) {
    uint32_t frames;
    if (!_Number(1,&frames)) { _Error("arguments",0);return; }
    MCHRunFrames(frames);
    MCHDrawNextFrame();                                                            // (So a picture is of now.)
    _Reply("OK");
}

static void _Gun(void) {
    uint32_t x,y,pulled;
    if (!_Number(1,&x) || !_Number(2,&y) || !_Number(3,&pulled) || x >= 320 || y >= 240) { _Error("arguments",0);return; }
    PADPointAt(x,y,pulled != 0);
    _Reply("OK");
}

static void _Mouse(void) {
    uint32_t x,y,buttons;
    if (!_Number(1,&x) || !_Number(2,&y) || !_Number(3,&buttons)) { _Error("arguments",0);return; }
    PADMoveMouse((int16_t)x,(int16_t)y,buttons & 7);
    _Reply("OK");
}

static void _Port(void) {
    uint32_t n,device;
    if (!_Number(1,&n) || n > 1) { _Error("arguments",0);return; }
    if (_Number(2,&device)) { if (device >= DEVICES) { _Error("arguments",0);return; } PADSetDevice(n,device); }
    _Reply("OK");_AddText(" %X ",PADGetDevice(n));strcat(reply,PADDeviceName(PADGetDevice(n)));
}

static void _Region(void) {
    uint32_t n;
    if (_Number(1,&n)) { if (n >= REGIONS) { _Error("arguments",0);return; } MCHSetRegion(n);MCHReset(); }
    _Reply("OK");_AddText(" %X ",MCHGetRegion());strcat(reply,MCHName());
}

static void _Statistics(void) {
    const MCHSTATISTICS *s = MCHGetStatistics();
    snprintf(reply,LINE_SIZE,"OK %llX %llX %llX %X %X %X %X",(unsigned long long)COMClockMicroseconds(),
             (unsigned long long)s->cycles,(unsigned long long)s->busy,(unsigned)s->frames,(unsigned)s->drawn,
             (unsigned)COMGetFreeSystemMemory(),MCHFrameTime());
}

// *******************************************************************************************
//
//                                      Commands
//
// *******************************************************************************************

static void _Execute(void) {
    argumentCount = 0;                                                              // Split into words.
    char *p = command;
    while (*p != '\0' && argumentCount < 4) {
        while (*p == ' ') p++;
        if (*p == '\0') break;
        arguments[argumentCount++] = p;
        while (*p != ' ' && *p != '\0') p++;
        if (*p == ' ') *p++ = '\0';
    }
    if (argumentCount == 0) return;                                                 // (Blank : no reply.)
    char *word = arguments[0];
    for (char *q = word;*q != '\0';q++) *q = toupper(*q);
    if (strcmp(word,"HELLO") == 0) {
        connected = true;COMSetLogging(false);
        snprintf(reply,LINE_SIZE,"OK GENESISCONTROL %d",VERSION);
    } else if (!connected) {                                                        // Anything else first : ignored.
        return;
    } else if (strcmp(word,"BYE") == 0) { _Reply("OK"); }
    else if (strcmp(word,"STATUS") == 0) { _Reply("OK");_AddText(" %d",MCHIsPaused());_AddText(" %X",MCHFramesLeft());_AddText(" %X",MCHGetStatistics()->frames); }
    else if (strcmp(word,"REGS") == 0) _Registers();
    else if (strcmp(word,"SETREG") == 0) _SetRegister();
    else if (strcmp(word,"REGSZ80") == 0) _RegistersZ80();
    else if (strcmp(word,"PEEK") == 0) _Peek(MCHPeek);
    else if (strcmp(word,"POKE") == 0) _Poke(MCHPoke);
    else if (strcmp(word,"PEEKZ80") == 0) _Peek(MCHPeekZ80);
    else if (strcmp(word,"POKEZ80") == 0) _Poke(MCHPokeZ80);
    else if (strcmp(word,"PEEKVRAM") == 0) _Peek(_PeekVideo);
    else if (strcmp(word,"PEEKCRAM") == 0) _Peek(_PeekColours);
    else if (strcmp(word,"JOYSTICK") == 0) _Joystick();
    else if (strcmp(word,"CART") == 0) _Cartridge();
    else if (strcmp(word,"RESET") == 0) { MCHReset();_Reply("OK"); }
    else if (strcmp(word,"PAUSEBUTTON") == 0) { MCHPauseButton();_Reply("OK"); }
    else if (strcmp(word,"MOUSE") == 0) _Mouse();
    else if (strcmp(word,"PORT") == 0) _Port();
    else if (strcmp(word,"GUN") == 0) _Gun();
    else if (strcmp(word,"REGION") == 0) _Region();
    else if (strcmp(word,"PAUSE") == 0) { MCHPause(true);MCHDrawNextFrame();_Reply("OK"); }
    else if (strcmp(word,"RESUME") == 0) { MCHPause(false);_Reply("OK"); }
    else if (strcmp(word,"RUN") == 0) _Run();
    else if (strcmp(word,"SPEED") == 0) _Speed();
    else if (strcmp(word,"TURBO") == 0) _Turbo();
    else if (strcmp(word,"STATS") == 0) _Statistics();
    else if (_SharedCommand(word)) { }
    else _Error("unknown command",0);
    strcat(reply,"\n");
    COMSerialWriteBlock((const uint8_t *)reply,strlen(reply));
    if (strcmp(word,"BYE") == 0) { connected = false;COMSetLogging(true); }
}

/**
 * @brief      Do any commands that have come in, for up to 20ms.
 */
void CTLUpdate(void) {
    uint32_t start = COMClock();
    int c;
    if (command == NULL) {
        char *lines = malloc(LINE_SIZE * 2 + MAX_DATA);
        if (lines == NULL) return;
        command = lines;reply = lines + LINE_SIZE;data = (uint8_t *)(lines + LINE_SIZE * 2);
    }
    while (COMClock() - start < TIME_SLICE_MS && (c = COMSerialRead()) >= 0) {
        if (c == '\n' || c == '\r') {
            command[commandLength] = '\0';
            if (commandLength > 0) {
                _Execute();
                lastCommand = COMClock();                                           // (Afterwards, as some take a while.)
            }
            commandLength = 0;
        } else if (commandLength < LINE_SIZE - 1) {
            command[commandLength++] = c;
        }
    }
    if (connected && COMClock() - lastCommand > TIMEOUT_MS) {                       // Gone quiet : the log back.
        connected = false;COMSetLogging(true);
    }
}
