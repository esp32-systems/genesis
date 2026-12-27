// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      main.c
//      Purpose :   Genesis and Master System emulator
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Options, on the PC :
//
//          -start <file>       A cartridge on the storage
//          -load <file>        One from the PC
//          -region <r>         auto (as the cartridge says), usa, europe or japan
//          -shape <n>          0 square pixels, 1 a television's, 2 all the width
//          -port1, -port2 <d>  pad6, pad3, mouse, tap, gun or none
//          -nofm               The Master System hasn't its FM sound
//          -turbo              The 68000 faster, up to 4 times
//          -speed <n>          Run at n times the speed, 1-16 ; 0 is flat out
//          -frames <n>         Run for n frames, then close
//          -press <buttons>    Hold pads' buttons from given frames : see input.c
//          -screenshot <file>  Save the display (a PPM file on the PC) when it closes
//          -shots <n>          and as <file>.<frame> every n frames
//          -dump <file>        Save the RAM, 64K or 8K, when it closes
//          -samples <file>     Save the sound : 16 bits, two channels, 48000Hz
//          -debug              Start stopped, in the debugger (Scroll Lock)
//

#include "genesis.h"
#include "genesis_module.h"
#include "control_module.h"
#include "network_module.h"
#include "input.h"
#include "menu.h"
#include <string.h>
#include <strings.h>
#include <stdlib.h>

#define FLAT_OUT_US     (14000)
#define REPORT_FRAMES   (500)
#define MOST_LOADED     (CART_MOST + 1024)

static int speed = -1;
static FILE *samples = NULL;                                                        // -samples
static uint32_t framesWanted = 0,shotsEach = 0;
static const char *pictureFile = NULL,*dumpFile = NULL;
static const char *loadFile = NULL,*startFile = NULL;

static int _OneOf(const char *value,const char *const *names) {                      // Which it is, or -1
    for (int i = 0;names[i] != NULL;i++) if (strcasecmp(value,names[i]) == 0) return i;
    LOG("%s isn't one of those that there are",value);
    return -1;
}

static void _Options(void) {
    static const char *const regions[] = { "auto","usa","europe","japan",NULL };
    static const char *const devices[] = { "pad6","pad3","mouse","tap","gun","none",NULL };
    for (int i = 0;i < COMArgumentCount();i++) {
        const char *option = COMArgument(i),*value = COMArgument(i + 1);
        if (strcmp(option,"-debug") == 0) MCHDebuggerStart();
        if (strcmp(option,"-turbo") == 0) MCHSetTurbo(true);
        if (strcmp(option,"-nofm") == 0) MCHSetFM(false);
        if (value == NULL) continue;
        if (strcmp(option,"-shape") == 0 && atoi(value) >= 0 && atoi(value) < VID_SHAPES) VIDSetShape(atoi(value));
        if (strcmp(option,"-region") == 0 && _OneOf(value,regions) >= 0) MCHSetRegion(_OneOf(value,regions));
        if (strcmp(option,"-port1") == 0 && _OneOf(value,devices) >= 0) PADSetDevice(0,_OneOf(value,devices));
        if (strcmp(option,"-port2") == 0 && _OneOf(value,devices) >= 0) PADSetDevice(1,_OneOf(value,devices));
        if (strcmp(option,"-speed") == 0) speed = atoi(value);
        if (strcmp(option,"-frames") == 0) framesWanted = atoi(value);
        if (strcmp(option,"-screenshot") == 0) pictureFile = value;
        if (strcmp(option,"-shots") == 0) shotsEach = atoi(value);
        if (strcmp(option,"-dump") == 0) dumpFile = value;
        if (strcmp(option,"-press") == 0 && !INPSetPresses(value)) LOG("-press %s makes no sense",value);
        if (strcmp(option,"-load") == 0) loadFile = value;
        if (strcmp(option,"-start") == 0) startFile = value;
        if (strcmp(option,"-samples") == 0) samples = fopen(value,"wb");
    }
}

/**
 * @brief      -load : a cartridge from the PC. What it saves is on the storage.
 */
static bool _Load(void) {
    FILE *f = fopen(loadFile,"rb");
    uint8_t *data = (f == NULL) ? NULL : malloc(MOST_LOADED);
    const int size = (data == NULL) ? 0 : (int)fread(data,1,MOST_LOADED,f);
    if (f != NULL) fclose(f);
    if (size == 0) { free(data);LOG("%s can't be loaded",loadFile);return false; }
    const char *name = strrchr(loadFile,'/');
    char where[FS_MAXFILENAMESIZE+1];
    snprintf(where,sizeof(where),"/%s",(name == NULL) ? loadFile : name + 1);
    const bool ok = CARInsertData(where,data,size);
    free(data);
    return ok;
}

static bool _SavePicture(const char *name) {
    FILE *f = fopen(name,"wb");
    if (f == NULL) { LOG("Can't write %s",name);return false; }
    VIDRedraw();MCHRunFrame(true);VIDFlush();
    fprintf(f,"P6\n%d %d\n255\n",DSP_WIDTH,DSP_HEIGHT);
    const uint8_t *p = DSPGetFrameBuffer();
    for (int i = 0;i < DSP_WIDTH * DSP_HEIGHT;i++,p += 3) { fputc(p[2],f);fputc(p[1],f);fputc(p[0],f); }
    return fclose(f) == 0;
}

static void _SaveShot(uint32_t frame) {                                             // -shots
    char name[512];
    snprintf(name,sizeof(name),"%s.%u",pictureFile,(unsigned)frame);
    _SavePicture(name);
}

static bool _SaveMemory(void) {
    FILE *f = fopen(dumpFile,"wb");
    if (f == NULL) { LOG("Can't write %s",dumpFile);return false; }
    const bool isGenesis = mch.machine == MACHINE_GENESIS;
    for (int a = 0;a < (isGenesis ? 0x10000 : 0x2000);a++) fputc(MCHPeek(isGenesis ? 0xFF0000 + a : 0xC000 + a),f);
    return fclose(f) == 0;
}

static void _SaveSamples(void) {                                                    // -samples : a frame's
    static int16_t buffer[2 * 2048];
    for (int count = 1;count > 0;) { count = AUDTake(buffer,2048);fwrite(buffer,4,count,samples); }
}

int MAINPROGRAM(void) {
    STGInitialise();
    DSPInitialise();
    HIDInitialise();
    SNDInitialise();
    NETInitialise();
    if (!MCHInitialise()) { LOG("Not enough memory");return 1; }
    const bool hasSound = AUDInitialise(SNDGetSampleFrequency());
    INPInitialise();
    MCHDebuggerIdle(CTLUpdate);
    SETSetVolume(SETGetVolume());
    SETLoad();
    _Options();
    if (hasSound && samples == NULL) SNDSetSource(AUDFill);
    if (loadFile != NULL && !_Load()) { LOG("%s can't be used : %s",loadFile,CARProblem());return 1; }
    if (startFile != NULL && !CARInsert(startFile)) { LOG("%s can't be started : %s",startFile,CARProblem());if (framesWanted != 0) return 1; }
    MCHReset();
    if (!MCHHasCartridge() && framesWanted == 0) MENChooseCartridge();
    if (speed >= 0) MCHSetSpeed(speed);
    LOG("%s started",MCHName());
    MCHSTATISTICS *s = MCHGetStatistics(),last = *s;
    while (COMAppRunning()) {
        const uint64_t from = COMClockMicroseconds();
        bool enough = false;
        CTLUpdate();
        if (CTLHasNewCartridge()) MENClose();
        if (MENUpdate()) { COMUpdate();continue; }
        INPUpdate();
        while (MCHUpdate()) {
            INPFrame(s->frames);
            if (samples != NULL) _SaveSamples();
            if (shotsEach != 0 && pictureFile != NULL && s->frames % shotsEach == 0) _SaveShot(s->frames);
            enough = framesWanted != 0 && s->frames >= framesWanted;
            if (s->frames % REPORT_FRAMES == 0 && framesWanted == 0) {
                LOG("%d%% busy, %d of %d drawn, %dus out of step",
                    (int)((s->busy - last.busy) * 100 / ((uint64_t)REPORT_FRAMES * MCHFrameTime())),
                    (int)(s->drawn - last.drawn),REPORT_FRAMES,s->outOfStep);
                last = *s;
            }
            if (enough || (MCHGetSpeed() != 0) || COMClockMicroseconds() - from >= FLAT_OUT_US) break;
        }
        if (enough) break;
        COMUpdate();
    }
    SAVNow();
    if (samples != NULL) fclose(samples);
    if (pictureFile != NULL && !_SavePicture(pictureFile)) return 1;
    if (dumpFile != NULL && !_SaveMemory()) return 1;
    return 0;
}
