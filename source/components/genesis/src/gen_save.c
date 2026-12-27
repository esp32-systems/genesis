// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_save.c
//      Purpose :   What cartridges keep : RAM with a battery, and EEPROMs
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A Genesis cartridge's header says where its RAM is : "RA" at $1B0, what sort it is in the next byte, and its first and
//      last addresses at $1B4. Some don't say, so one that has room for it has RAM at $200000 in any case.
//
//      An EEPROM is on two wires, a clock and data, which are bits of some address. Which ones isn't in the header (at least not
//      so that it can be used), so they are in a table, by the cartridge's number.
//
//      It is kept in a file beside the cartridge's, .sav, which is written when it hasn't changed for half a second.
//

#include <string.h>
#include "genesis_module.h"

#define MOST            (0x10000)
#define LOOK_FRAMES     (30)

SAVED saved;
static uint8_t *kept;                                                               // As it was when last looked at
static uint32_t size;                                                               // How much of it is written
static bool isToSave;
static int frames;

// *******************************************************************************************
//
//                                           EEPROMs
//
// *******************************************************************************************

typedef enum { WIRES_SEGA,WIRES_EA,WIRES_OLD_ACCLAIM,WIRES_ACCLAIM,WIRES_CODEMASTERS } WIRES;

static const struct { uint32_t in,out,clock;uint8_t inBit,outBit,clockBit; } wires[] = {
    { 0x200001,0x200001,0x200001,0,0,1 },
    { 0x200001,0x200001,0x200001,7,7,6 },
    { 0x200001,0x200001,0x200001,0,1,1 },
    { 0x200001,0x200001,0x200000,0,0,0 },
    { 0x300001,0x380001,0x300001,0,7,1 }
};

static const struct { const char *serial;uint16_t bytes;uint8_t wires; } eeproms[] = {
    { "T-12046",128,WIRES_SEGA },{ "T-12053",128,WIRES_SEGA },{ "MK-1215",128,WIRES_SEGA },{ "MK-1228",128,WIRES_SEGA },
    { "G-5538",128,WIRES_SEGA },{ "PR-1993",128,WIRES_SEGA },{ "G-4060",128,WIRES_SEGA },{ "00001211",128,WIRES_SEGA },
    { "00004076",128,WIRES_SEGA },{ "G-4524",128,WIRES_SEGA },{ "00054503",128,WIRES_SEGA },
    { "T-50176",128,WIRES_EA },{ "T-50396",128,WIRES_EA },{ "T-50446",128,WIRES_EA },{ "T-50516",128,WIRES_EA },{ "T-50606",128,WIRES_EA },
    { "T-081326",256,WIRES_OLD_ACCLAIM },{ "T-81033",256,WIRES_OLD_ACCLAIM },
    { "T-081276",256,WIRES_ACCLAIM },{ "T-81406",512,WIRES_ACCLAIM },{ "T-081586",2048,WIRES_ACCLAIM },
    { "T-81476",8192,WIRES_ACCLAIM },{ "T-81576",8192,WIRES_ACCLAIM },
    { "T-120106",1024,WIRES_CODEMASTERS },{ "T-120096",1024,WIRES_CODEMASTERS },{ "T-120146",8192,WIRES_CODEMASTERS },{ NULL,0,0 }
};

typedef enum { STATE_IDLE,STATE_DEVICE,STATE_HIGH,STATE_ADDRESS,STATE_WRITE,STATE_READ } STATE;

static struct {
    STATE state;
    int count;                                                                      // Bits of this byte so far, and 8 its answer
    uint8_t byte;
    uint32_t address,bytes;
    bool data,clock,out;                                                            // The wires
    bool isReading;
} e;

/**
 * @brief      All 8 bits of a byte have come.
 */
static void _Byte(uint8_t d) {
    switch (e.state) {
        case STATE_DEVICE:
            if (e.bytes == 128) {                                                   // The smallest has the address here.
                e.address = d >> 1;
                e.isReading = d & 1;e.state = e.isReading ? STATE_READ : STATE_WRITE;
                return;
            }
            if ((d & 0xF0) != 0xA0) { e.state = STATE_IDLE;return; }
            e.isReading = d & 1;
            if (e.bytes <= 2048) e.address = (e.address & 0xFF) | (((uint32_t)(d >> 1) & 7) << 8);
            e.address &= e.bytes - 1;
            e.state = e.isReading ? STATE_READ : (e.bytes > 2048) ? STATE_HIGH : STATE_ADDRESS;
            return;
        case STATE_HIGH:
            e.address = ((uint32_t)d << 8) & (e.bytes - 1);e.state = STATE_ADDRESS;return;
        case STATE_ADDRESS:
            e.address = ((e.address & 0xFF00) | d) & (e.bytes - 1);e.state = STATE_WRITE;return;
        case STATE_WRITE: {
            const uint32_t page = (e.bytes <= 256) ? ((e.bytes == 128) ? 4 : 8) : (e.bytes > 2048) ? 64 : 16;
            saved.data[e.address] = d;saved.hasChanged = true;
            e.address = (e.address & ~(page - 1)) | ((e.address + 1) & (page - 1));
            return;
        }
        default: return;
    }
}

static void _Wires(bool data,bool clock) {
    if (e.clock && clock && data != e.data) {                                       // Data changing while the clock is high : a start, or a stop
        e.state = data ? STATE_IDLE : STATE_DEVICE;e.count = -1;e.out = true;
    } else if (!e.clock && clock) {                                                 // The clock goes up : a bit is taken
        if (e.state != STATE_IDLE && e.state != STATE_READ && e.count >= 0 && e.count < 8) e.byte = (e.byte << 1) | data;
        if (e.state == STATE_READ && e.count == 8 && data) e.state = STATE_IDLE;    // (It wants no more.)
    } else if (e.clock && !clock && e.state != STATE_IDLE) {                        // and down : the next
        const bool wasReading = e.state == STATE_READ;
        e.count++;
        if (e.count == 8) {
            if (!wasReading) { e.out = false;_Byte(e.byte); }                       // Its answer is 0
            else { e.out = true;e.address = (e.address + 1) & (e.bytes - 1); }
        } else {
            if (e.count == 9) e.count = 0;
            e.out = true;
            if (e.state == STATE_READ) e.out = (saved.data[e.address] >> (7 - e.count)) & 1;
        }
    }
    e.data = data;e.clock = clock;
}

void SAVWriteEEPROM(uint32_t a,uint8_t d) {
    bool data = e.data,clock = e.clock;
    if (a == saved.inAt) data = (d >> saved.inBit) & 1;
    if (a == saved.clockAt) clock = (d >> saved.clockBit) & 1;
    if (a == saved.inAt || a == saved.clockAt) _Wires(data,clock);
}

bool SAVReadEEPROM(uint32_t a,uint8_t *d) {
    if (a != saved.outAt) return false;
    *d = (e.out && e.data ? 1 : e.out && e.state == STATE_READ ? 1 : 0) << saved.outBit;
    return true;
}

// *******************************************************************************************
//
//                                          Its file
//
// *******************************************************************************************

/**
 * @brief      As the cartridge's, with another ending.
 */
static bool _Name(char *name) {
    strcpy(name,CARWhere());
    char *dot = strrchr(name,'.'),*slash = strrchr(name,'/');
    if (dot != NULL && (slash == NULL || dot > slash)) *dot = '\0';
    if (name[0] == '\0' || strlen(name) + 4 > FS_MAXFILENAMESIZE) return false;
    strcat(name,".sav");
    return STGIsAvailable();
}

static void _Read(void) {
    char name[FS_MAXFILENAMESIZE+1];
    const int32_t h = _Name(name) ? FSOpenMode(name,FSMODE_READ) : -1;
    if (h >= 0) { FSRead(h,saved.data,size);FSClose(h); }                           // (It may be shorter.)
    memcpy(kept,saved.data,MOST);
}

static void _Write(void) {
    char name[FS_MAXFILENAMESIZE+1];
    isToSave = false;
    const int32_t h = _Name(name) ? FSOpenMode(name,FSMODE_WRITE | FSMODE_CREATE) : -1;
    if (h < 0) { LOG("What it saved can't be kept");return; }
    STGLoading();                                                                   // Flash the LED
    const bool ok = FSWrite(h,kept,size) == (int32_t)size;
    if (FSClose(h) < 0 || !ok) LOG("%s can't be written",name); else LOG("%s is saved",name);
}

static bool _HasChanged(void) {
    if (!saved.isThere || !saved.hasChanged) return false;
    if (cart.machine == MACHINE_GENESIS) saved.hasChanged = false;                  // (The Z80 writes to it without saying so.)
    if (memcmp(kept,saved.data,size) == 0) return false;
    memcpy(kept,saved.data,size);
    return true;
}

void SAVUpdate(void) {
    if (!saved.isThere || ++frames < LOOK_FRAMES) return;
    frames = 0;
    if (_HasChanged()) isToSave = true; else if (isToSave) _Write();
}

void SAVNow(void) {
    if (_HasChanged()) isToSave = true;
    if (isToSave && saved.isThere) _Write();
}

// *******************************************************************************************
//
//                                      What the cartridge has
//
// *******************************************************************************************

bool SAVInitialise(void) {
    saved.data = MCHAllocate(MOST,false);kept = MCHAllocate(MOST,false);
    return saved.data != NULL && kept != NULL;
}

void SAVSetRAM(uint32_t bytes) {
    if (saved.isThere) return;
    saved.isThere = saved.hasChanged = true;size = bytes;
    _Read();
}

static uint32_t _Long(uint32_t a) { return ((uint32_t)MEM_WORD(cart.rom,a) << 16) | MEM_WORD(cart.rom,a + 2); }

void SAVFind(void) {
    uint8_t *data = saved.data;
    memset(data,0,MOST);memset(kept,0,MOST);
    saved = (SAVED){ .data = data };
    isToSave = false;
    memset(&e,0,sizeof(e));e.out = e.data = true;
    if (cart.rom == NULL || cart.machine != MACHINE_GENESIS || cart.size < 0x200) return;
    for (int i = 0;eeproms[i].serial != NULL;i++) {
        if (strstr(cart.serial,eeproms[i].serial) == NULL) continue;
        const int w = eeproms[i].wires;
        saved.isThere = saved.isEEPROM = true;
        saved.inAt = wires[w].in;saved.outAt = wires[w].out;saved.clockAt = wires[w].clock;
        saved.inBit = wires[w].inBit;saved.outBit = wires[w].outBit;saved.clockBit = wires[w].clockBit;
        e.bytes = size = eeproms[i].bytes;
        memset(data,0xFF,size);
        _Read();
        return;
    }
    if (MEM_WORD(cart.rom,0x1B0) == 0x5241) {                                       // "RA"
        const uint8_t type = MEM_WORD(cart.rom,0x1B2) >> 8;
        const uint32_t start = _Long(0x1B4),end = _Long(0x1B8);
        if (start >= 0x200000 && start < 0x400000 && end > start && end - start < MOST) {
            saved.start = start & ~1;saved.end = end | 1;
            saved.bytes = ((type >> 3) & 3) == 3 ? 1 : ((type >> 3) & 3) == 2 ? 2 : 0;
            saved.isThere = true;
        }
    }
    if (!saved.isThere && cart.size <= 0x200000) { saved.start = 0x200000;saved.end = 0x20FFFF;saved.isThere = true; }
    if (!saved.isThere) return;
    size = (saved.start & 0xFFFF) + (saved.end - saved.start) + 1;                  // (From the start of its 64K)
    if (size > MOST) size = MOST;
    memset(data,0xFF,MOST);
    _Read();
}
