// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      sms_memory.c
//      Purpose :   What the Master System's Z80 sees, and running it. The Game Gear's, and the SG-1000's.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//          $0000-$BFFF     The cartridge, three pieces of 16K. Sega's always has its first 1K at $0000
//          $C000-$FFFF     RAM : 8K, twice
//          $FFFC-$FFFF     In Sega's cartridges : its RAM, and which 16K each piece is. (They are written to RAM too.)
//
//      Others choose their pieces in other ways, which are in _WriteMapper().
//
//      Ports, by the top two bits and the lowest :
//
//          $00-$3F         $3E what is switched on ; $3F the pads' TH and TR lines
//          $40-$7F         Read : the line, and how far across it was. Write : the PSG
//          $80-$BF         The video chip : data, control
//          $C0-$FF         The pads. $F0-$F2 : the FM sound
//          $00-$06         On the Game Gear : its Start button, and the sides that the PSG is heard on
//
//      The Z80 is in gen_z80.c, with the Genesis's.
//

#include <string.h>
#include "genesis_module.h"
#include "segavdp_module.h"
#include "z80_module.h"
#ifdef CPU_DEBUGGER
#include "z80_debugger.h"
#endif

#define RAM_SIZE        (0x2000)
#define PIECE           (0x2000)                                                    // All are kept as 8Ks
#define STATUS_LATE     (10)                                                        // Cycles into in a,(n) that the port is read
#define FIXED           (0x400)                                                     // What is always at $0000, with Sega's

static uint8_t *ram;
static uint32_t reached;                                                            // How far it has got
static uint8_t pieces[6];                                                           // Which 8K is in each, of the cartridge
static uint8_t control;                                                             // $FFFC, or for others whether there is RAM
static bool hasFM;                                                                  // There is FM sound (since it was reset)
static bool fmIsOn;                                                                 // What $F2 was given
static uint8_t gearPorts[8];

uint32_t KEEPINRAM(SMSNow)(void) { return z80map.began + z80.elapsed * MCH_CLOCKS_Z80; }

// *******************************************************************************************
//
//                                          The cartridge
//
// *******************************************************************************************

static void _SetPage(int n,uint8_t *read,uint8_t *write) {
    z80map.page[n] = read;
    z80map.base[n] = (read == NULL) ? NULL : read - n * PIECE;
    z80map.writeBase[n] = (write == NULL) ? NULL : write - n * PIECE;
}

static void KEEPINRAM(_Map)(void) {
    const int count = cart.size / PIECE;
    for (int i = 0;i < 6;i++) {
        const uint8_t *p = (count == 0) ? NULL : cart.rom + (pieces[i] % count) * PIECE;
        _SetPage(i,(uint8_t *)p,NULL);
    }
    switch (cart.mapper) {
        case MAPPER_SEGA:
            if (pieces[0] != 0) _SetPage(0,NULL,NULL);                              // (So the first 1K can be looked for)
            if (control & 0x08) for (int i = 4;i < 6;i++) {
                uint8_t *p = saved.data + ((control & 0x04) ? 0x4000 : 0) + (i - 4) * PIECE;
                _SetPage(i,p,p);
            }
            break;
        case MAPPER_CODEMASTERS:
            if (control & 0x80) _SetPage(5,saved.data,saved.data);
            break;
        case MAPPER_JANGGUN:
            for (int i = 2;i < 6;i++) if (pieces[i] & 0x40) _SetPage(i,NULL,NULL);  // (Its bytes are reversed.)
            break;
        case MAPPER_NONE:                                                           // Some have RAM where there is no ROM.
            for (int i = 0;i < 6;i++) if (i >= count) _SetPage(i,saved.data + i * PIECE,saved.data + i * PIECE);
            break;
        default: break;
    }
    z80.attention = true;
}

static void _Choose16K(int n,uint8_t bank) { pieces[n * 2] = bank * 2;pieces[n * 2 + 1] = bank * 2 + 1; }

static uint8_t _Reversed(uint8_t d) {
    d = (d >> 4) | (d << 4);d = ((d >> 2) & 0x33) | ((d << 2) & 0xCC);
    return ((d >> 1) & 0x55) | ((d << 1) & 0xAA);
}

/**
 * @brief      A write to the cartridge, or to the last four bytes.
 */
static void KEEPINRAM(_WriteMapper)(uint16_t a,uint8_t d) {
    switch (cart.mapper) {
        case MAPPER_SEGA:
            if (a < 0xFFFC) return;
            if (a == 0xFFFC) { control = d;if (d & 0x08) SAVSetRAM(0x8000); } else _Choose16K(a - 0xFFFD,d);
            break;
        case MAPPER_CODEMASTERS:
            if (a >= 0xC000 || (a & 0x3FFF) != 0) return;
            if (a == 0x4000) { control = d;if (d & 0x80) SAVSetRAM(PIECE); }
            _Choose16K(a >> 14,(a == 0x4000) ? d & 0x7F : d);
            break;
        case MAPPER_KOREAN:
            if (a != 0xA000) return;
            _Choose16K(2,d);
            break;
        case MAPPER_KOREAN_8K: {
            static const uint8_t where[4] = { 4,5,2,3 };
            if (a > 3) return;
            pieces[where[a]] = d;
            break;
        }
        case MAPPER_JANGGUN:
            if (a >= 0xFFFE) { pieces[(a & 1) ? 4 : 2] = d * 2;pieces[(a & 1) ? 5 : 3] = d * 2 + 1; }
            else if (a >= 0x4000 && a < 0xC000 && (a & 0x1FFF) == 0) pieces[a >> 13] = d;
            else return;
            break;
        case MAPPER_4PAK:
            if (a == 0x3FFE) _Choose16K(0,d);
            else if (a == 0x7FFF) _Choose16K(1,d);
            else if (a == 0xBFFF) _Choose16K(2,(pieces[0] / 2 & 0x30) + d);
            else return;
            break;
        default: return;
    }
    _Map();
}

/**
 * @brief      What isn't a page of memory : the first 1K with the rest of its piece, and the second half of Janggun's, whose bytes are reversed.
 */
uint8_t KEEPINRAM(SMSReadSlow)(uint16_t a) {
    if (a >= 0xC000) return ram[a & (RAM_SIZE - 1)];
    if (cart.rom == NULL) return 0xFF;
    if (cart.mapper == MAPPER_SEGA && a < FIXED) return cart.rom[a];
    const uint8_t d = cart.rom[(uint32_t)(pieces[a >> 13] % (cart.size / PIECE)) * PIECE + (a & (PIECE - 1))];
    return (cart.mapper == MAPPER_JANGGUN && (pieces[a >> 13] & 0x40)) ? _Reversed(d) : d;
}

void KEEPINRAM(SMSWriteSlow)(uint16_t a,uint8_t d) {
    if (a >= 0xC000) ram[a & (RAM_SIZE - 1)] = d;
    if (a < 0xC000 || a >= 0xFFFC) _WriteMapper(a,d);
}

// *******************************************************************************************
//
//                                            Ports
//
// *******************************************************************************************

void KEEPINRAM(SVDInterruptChanged)(void) { Z80SetIRQ(SVDInterrupt()); }

static uint8_t _ReadGear(int n) {
    if (n == 0) return ((PADGet(0) & PAD_START) ? 0 : 0x80) | (mch.isForeign ? 0x40 : 0) | (mch.isPAL ? 0x20 : 0) | 0x1F;
    static const uint8_t others[8] = { 0,0x7F,0xFF,0,0xFF,0,0xFF,0xFF };
    return (n == 1 || n == 2) ? gearPorts[n] : others[n];
}

uint8_t KEEPINRAM(SMSIn)(uint16_t port) {
    const uint32_t now = SMSNow();
    port &= 0xFF;
    if (mch.machine == MACHINE_GAMEGEAR && port < 7) return _ReadGear(port);
    switch (port >> 6) {
        case 0:     return 0xFF;
        case 1:     return (port & 1) ? PADGetAcross() : SVDReadLine();
        case 2:     return (port & 1) ? SVDReadStatus(now + STATUS_LATE * MCH_CLOCKS_Z80) : SVDReadData();
        default:
            if (port == 0xF2 && hasFM) return fmIsOn; // (The first console's has only bit 0.)
            if (mch.machine == MACHINE_GAMEGEAR && port != 0xC0 && port != 0xC1 && port != 0xDC && port != 0xDD) return 0xFF;
            return PADReadSMS(port & 1,now);
    }
}

void KEEPINRAM(SMSOut)(uint16_t port,uint8_t d) {
    const uint32_t now = SMSNow();
    port &= 0xFF;
    if (mch.machine == MACHINE_GAMEGEAR && port < 7) {
        gearPorts[port] = d;
        if (port == 6) AUDWrite(SOUND_STEREO,0,d,now);
        return;
    }
    switch (port >> 6) {
        case 0:     if (port & 1) PADWriteSMS(d,now);break;
        case 1:     AUDWrite(SOUND_PSG,0,d,now);break;
        case 2:     if (port & 1) SVDWriteControl(d); else SVDWriteData(d);break;
        default:
            if (!hasFM) return;
            if (port == 0xF0) AUDWrite(SOUND_OPLL_ADDRESS,0,d,now);
            else if (port == 0xF1) AUDWrite(SOUND_OPLL,0,d,now);
            else if (port == 0xF2) fmIsOn = d & 1;
    }
}

// *******************************************************************************************
//
//                                     Running it, and looking
//
// *******************************************************************************************

void KEEPINRAM(SMSRun)(uint32_t until) {
    int32_t left;
    while ((left = (int32_t)(until - reached)) > 0) {
        mch.time = z80map.began = reached;
        #ifdef CPU_DEBUGGER
        const int cycles = ZDBExecute((left + MCH_CLOCKS_Z80 - 1) / MCH_CLOCKS_Z80);
        if (cycles == 0 && !COMAppRunning()) break;                                 // (It is stopped, and being closed.)
        #else
        const int cycles = Z80ExecuteInstructions((left + MCH_CLOCKS_Z80 - 1) / MCH_CLOCKS_Z80);
        #endif
        reached += cycles * MCH_CLOCKS_Z80;
    }
    z80.elapsed = 0;mch.time = z80map.began = reached;
}

uint8_t SMSPeek(uint16_t a) {
    const uint8_t *p = z80map.base[a >> 13];
    return (p != NULL) ? p[a] : SMSReadSlow(a);
}

void SMSPoke(uint16_t a,uint8_t d) {
    if (a >= 0xC000) { ram[a & (RAM_SIZE - 1)] = d;return; }
    if (z80map.writeBase[a >> 13] != NULL) z80map.writeBase[a >> 13][a] = d;
    else if (cart.rom != NULL) cart.rom[(uint32_t)(pieces[a >> 13] % (cart.size / PIECE)) * PIECE + (a & (PIECE - 1))] = d; // (Even in ROM)
}

int SMSGetBank(int n) { return pieces[n * 2] / 2; }

bool SMSInitialise(void) {
    ram = MCHAllocate(RAM_SIZE,MCH_ALLOCATE_FAST);
    return ram != NULL;
}

void SMSReset(void) {
    memset(ram,0,RAM_SIZE);
    memset(gearPorts,0,sizeof(gearPorts));gearPorts[1] = 0x7F;gearPorts[2] = 0xFF;
    for (int i = 0;i < 6;i++) pieces[i] = i;
    if (cart.mapper == MAPPER_CODEMASTERS) _Choose16K(2,0);
    if (cart.mapper == MAPPER_KOREAN_8K) for (int i = 2;i < 6;i++) pieces[i] = 0;
    control = 0;fmIsOn = false;hasFM = MCHGetFM() && mch.machine == MACHINE_SMS && !cart.noFM;
    _SetPage(6,ram,ram);
    _SetPage(7,ram,NULL);                                                           // (Its last bytes are the mapper's.)
    _Map();
    reached = z80map.began = mch.time;z80.elapsed = 0;
    Z80Reset();
    ram[0] = 0xAB;                                                                  // As the console's program leaves it
    z80.sp.w = 0xDFF0;z80.im = 1;
}
