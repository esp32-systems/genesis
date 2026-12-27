// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      gen_cart.c
//      Purpose :   Reading a cartridge's file, and finding out what it is
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A Genesis cartridge has a header at $100 : "SEGA", its name at $150, its number at $180, its RAM at $1B0, and
//      where it is for at $1F0. A Master System's has "TMR SEGA" at $7FF0 (or $3FF0, or $1FF0), and then what it is for. An SG-1000's has none.
//
//      The file is just what is in the ROM, but for .smd : that has 512 bytes in front, and then in each 16K the odd bytes are first. There may
//      be 512 bytes in front of any.
//
//      Those for the 32X, the CD and the Pico need more than a Genesis, and Virtua Racing has a chip that this doesn't, so it says so.
//

#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "genesis_module.h"
#include "archive_module.h"

#define FRONT           (512)                                                       // What copiers put before it
#define READ_SIZE       (65536)
#define PAGE            (0x10000)
#define SMALLEST        (512)

CART cart;
static char where[FS_MAXFILENAMESIZE+1] = "";
static char problem[96] = "";

const char *CARWhere(void) { return where; }
const char *CARProblem(void) { return problem; }
bool CARInitialise(void) { cart = (CART){ .machine = MACHINE_GENESIS };return true; }

static bool _Fails(const char *why) { snprintf(problem,sizeof(problem),"%s",why);LOG("%s",problem);return false; }

static uint32_t _Check(const uint8_t *data,uint32_t size) {
    uint32_t crc = 0xFFFFFFFF,table[16];
    for (uint32_t i = 0;i < 16;i++) { table[i] = i;for (int b = 0;b < 4;b++) table[i] = (table[i] >> 1) ^ ((table[i] & 1) ? 0xEDB88320 : 0); }
    for (uint32_t i = 0;i < size;i++) { crc ^= data[i];crc = (crc >> 4) ^ table[crc & 15];crc = (crc >> 4) ^ table[crc & 15]; }
    return ~crc;
}

// *******************************************************************************************
//
//                                        Which machine
//
// *******************************************************************************************

static const struct { const char *type;int machine; } types[] = {                   // -1 : it has to be looked at
    { ".md",MACHINE_GENESIS },{ ".gen",MACHINE_GENESIS },{ ".smd",MACHINE_GENESIS },{ ".68k",MACHINE_GENESIS },
    { ".bin",-1 },{ ".sms",MACHINE_SMS },{ ".sg",MACHINE_SMS },{ ".sc",MACHINE_SMS },{ ".gg",MACHINE_GAMEGEAR },
    { ".32x",-2 },{ ".iso",-3 },{ ".cue",-3 },{ ".chd",-3 },{ NULL,0 }              // -2, -3 : those that it can't play
};

static int _TypeOf(const char *name) {                                              // -9 : none of them
    const char *dot = strrchr(name,'.');
    for (int i = 0;dot != NULL && types[i].type != NULL;i++) if (strcasecmp(dot,types[i].type) == 0) return types[i].machine;
    return -9;
}

bool CARIsCartridge(const char *name) {
    const char *dot = strrchr(name,'.');
    return _TypeOf(name) != -9 || (dot != NULL && strcasecmp(dot,".zip") == 0);
}

static bool _IsWanted(const char *name,uint32_t size) { return size <= CART_MOST + FRONT && _TypeOf(name) != -9; }

static int _FindTMR(const uint8_t *d,uint32_t size) {                               // Where the Master System's header is, or -1
    static const uint16_t places[] = { 0x7FF0,0x3FF0,0x1FF0 };
    for (int i = 0;i < 3;i++) if (size >= places[i] + 16u && memcmp(d + places[i],"TMR SEGA",8) == 0) return places[i];
    return -1;
}

// *******************************************************************************************
//
//                                        Where it is for
//
// *******************************************************************************************

#define IN_JAPAN        (1)
#define IN_USA          (2)
#define IN_EUROPE       (4)

/**
 * @brief      What a file's name says in brackets : (UE), (Europe), (Japan, USA).
 */
static int _FromName(const char *name) {
    static const struct { const char *text;int places; } words[] = {
        { "Japan",IN_JAPAN },{ "USA",IN_USA },{ "Europe",IN_EUROPE },{ "World",7 },{ "Brazil",IN_USA },{ "Germany",IN_EUROPE },{ "France",IN_EUROPE },
        { "Spain",IN_EUROPE },{ "Italy",IN_EUROPE },{ "Australia",IN_EUROPE },{ "Korea",IN_JAPAN },{ NULL,0 }
    };
    int places = 0;
    for (const char *p = strchr(name,'(');p != NULL;p = strchr(p + 1,'(')) {
        const char *end = strchr(p,')');
        if (end == NULL) break;
        int letters = 0;
        const char *q = p + 1;
        for (;q < end;q++) {
            if (*q == 'J') letters |= IN_JAPAN; else if (*q == 'U') letters |= IN_USA;
            else if (*q == 'E') letters |= IN_EUROPE; else if (*q == 'W') letters |= 7;
            else break;
        }
        if (q == end) places |= letters;
        for (int i = 0;words[i].text != NULL;i++) {
            const char *found = strstr(p,words[i].text);
            if (found != NULL && found < end) places |= words[i].places;
        }
    }
    return places;
}

static int _FromHeader(const uint8_t *d) {                                          // Letters, or one number with a bit for each
    int places = 0;
    for (int i = 0;i < 3;i++) places |= (d[i] == 'J') ? IN_JAPAN : (d[i] == 'U') ? IN_USA : (d[i] == 'E') ? IN_EUROPE : 0;
    if (places != 0 || !isxdigit(d[0])) return places;
    const int n = isdigit(d[0]) ? d[0] - '0' : (d[0] & 0xDF) - 'A' + 10;
    return ((n & 1) ? IN_JAPAN : 0) | ((n & 4) ? IN_USA : 0) | ((n & 8) ? IN_EUROPE : 0);
}

static int _Region(int places) { return (places & IN_USA) ? REGION_USA : (places & IN_JAPAN) ? REGION_JAPAN : (places & IN_EUROPE) ? REGION_EUROPE : REGION_USA; }

// *******************************************************************************************
//
//                                     How it is put together
//
// *******************************************************************************************

/**
 * @brief      How a Master System's chooses its banks. Codemasters' have a sum, and what makes that 0. The others are found
 *             by which addresses they write : ld (nn),a.
 */
static MAPPER _FindMapper(const uint8_t *d,uint32_t size,bool hasHeader,uint32_t crc) {
    if (crc == 0x97D03541 || crc == 0x18FB98A3) return MAPPER_KOREAN;               // Sangokushi 3 and Jang Pung 3 : they have a header too
    if (size >= 0x8000) {
        const int sum = d[0x7FE6] | (d[0x7FE7] << 8),other = d[0x7FE8] | (d[0x7FE9] << 8);
        if (sum != 0 && sum + other == 0x10000) return MAPPER_CODEMASTERS;
    }
    if (size <= 0xC000 && !hasHeader) return MAPPER_NONE;
    if (hasHeader) return MAPPER_SEGA;
    int sega = 0,korean = 0,eights = 0,janggun = 0,pak = 0;
    for (uint32_t i = 0;i + 2 < size;i++) {
        if (d[i] != 0x32) continue;
        const uint16_t a = d[i+1] | (d[i+2] << 8);
        sega += a >= 0xFFFD;korean += a == 0xA000;eights += a < 4;
        janggun += a == 0x4000 || a == 0x6000 || a == 0x8000;pak += a == 0x3FFE || a == 0x7FFF || a == 0xBFFF;
    }
    if (pak > 2 && pak > sega) return MAPPER_4PAK;
    if (janggun > 2 && janggun + korean > sega && korean > 0) return MAPPER_JANGGUN;
    if (eights > 3 && eights > sega) return MAPPER_KOREAN_8K;
    return (korean > sega) ? MAPPER_KOREAN : MAPPER_SEGA;
}

#define BLOCK           (0x4000)

static void _Unmix(uint8_t *d,uint32_t size) {                                      // .smd : each 16K has its odd bytes first
    uint8_t *block = MCHAllocate(BLOCK,false);
    if (block == NULL) return;
    for (uint32_t at = 0;at + BLOCK <= size;at += BLOCK) {
        memcpy(block,d + at,BLOCK);
        for (int i = 0;i < 0x2000;i++) { d[at + i * 2 + 1] = block[i];d[at + i * 2] = block[0x2000 + i]; }
    }
    free(block);
}

static void _Text(char *to,const uint8_t *from,int length) {                        // With one space where there are many
    int n = 0;
    for (int i = 0;i < length;i++) {
        const char c = (from[i] >= 0x20 && from[i] < 0x7F) ? from[i] : ' ';
        if (c != ' ' || (n > 0 && to[n-1] != ' ')) to[n++] = c;
    }
    while (n > 0 && to[n-1] == ' ') n--;
    to[n] = '\0';
}

static bool _Has(const uint8_t *d,uint32_t size,uint32_t at,const char *text) { return size >= at + strlen(text) && memcmp(d + at,text,strlen(text)) == 0; }

/**
 * @brief      Put it in. data is changed.
 */
static bool _Accept(const char *name,uint8_t *d,uint32_t size,int type) {
    if (_Has(d,size,0,"SEGADISCSYSTEM") || _Has(d,size,16,"SEGADISCSYSTEM") || type == -3)
        return _Fails("It is a Sega CD game, which this can't play : it has no CD");
    if ((size & 0x3FFF) == FRONT || (size & 0xFFF) == FRONT) {                      // Something is in front of it
        const bool isMixed = !_Has(d,size,FRONT + 0x100,"SEGA") && !_Has(d,size,FRONT + 0x100," SEGA") && _FindTMR(d + FRONT,size - FRONT) < 0;
        d += FRONT;size -= FRONT;
        if (isMixed && (type == MACHINE_GENESIS || type < 0)) _Unmix(d,size);
    }
    if (_Has(d,size,0x100,"ESAG")) for (uint32_t i = 0;i + 1 < size;i += 2) { const uint8_t t = d[i];d[i] = d[i+1];d[i+1] = t; }
    if (size < SMALLEST) return _Fails("There is nothing in it");
    if (size > CART_MOST) return _Fails("It is too big");
    const bool isSega = _Has(d,size,0x100,"SEGA") || _Has(d,size,0x100," SEGA");
    if (type == -2 || _Has(d,size,0x100,"SEGA 32X") || _Has(d,size,0x3C0,"MARS"))
        return _Fails("It is a 32X game, which this can't play : it is only a Genesis");
    if (_Has(d,size,0x183,"MK-1229") || _Has(d,size,0x183,"G-7001") || _Has(d,size,0x1C8,"SV"))
        return _Fails("It has a processor of its own (Sega's SVP), which this doesn't");
    if (_Has(d,size,0x100,"SEGA PICO") || _Has(d,size,0x100,"SEGATOYS PICO")) return _Fails("It is for the Pico, which this isn't");
    const int header = _FindTMR(d,size);
    if (type < 0) type = isSega ? MACHINE_GENESIS : (header >= 0) ? ((d[header + 15] >> 4) >= 5 ? MACHINE_GAMEGEAR : MACHINE_SMS) :
                         (size <= 0xC000) ? MACHINE_SMS : MACHINE_GENESIS;
    const uint32_t room = (size + PAGE - 1) & ~(PAGE - 1);
    uint8_t *rom = MCHAllocate(room,false);
    if (rom == NULL) return _Fails("There isn't enough memory for it");
    SAVNow();                                                                       // The last one's
    CART c = { .machine = type,.rom = rom,.size = size };
    c.crc = _Check(d,size);
    int places = _FromName(name);
    memset(rom,0xFF,room);
    if (type == MACHINE_GENESIS) {
        const int said = _FromHeader(d + 0x1F0);
        c.region = _Region((said & places) ? said & places : (places != 0 && !isSega) ? places : said ? said : places);
        if (isSega) { _Text(c.title,d + ((d[0x150] > ' ') ? 0x150 : 0x120),48);_Text(c.serial,d + 0x182,12); }
        for (uint32_t i = 0;i < size;i++) rom[i ^ 1] = d[i];
        c.size = (size + 1) & ~1;
    } else {
        memcpy(rom,d,size);
        c.size = (size + 0x3FFF) & ~0x3FFF;
        if (size <= 0x2000) memcpy(rom + 0x2000,rom,0x2000);
        c.mapper = _FindMapper(rom,c.size,header >= 0,c.crc);
        if (c.mapper == MAPPER_NONE) c.size = (size + 0x1FFF) & ~0x1FFF;
        const int made = (header >= 0) ? d[header + 15] >> 4 : 0;                   // 3, 5 are Japan's
        static const uint32_t needsPAL[] = { 0x2D48C1D3,0 };                        // Its name doesn't say so : Back to the Future 3
        for (int i = 0;needsPAL[i] != 0;i++) if (needsPAL[i] == c.crc) places = IN_EUROPE;
        c.noFM = c.crc == 0x3727D8B2 || c.crc == 0x5359762D;                        // American Pro Football, Wanted : what they play with it isn't there
        c.region = _Region(places ? places : (made == 3 || made == 5) ? IN_JAPAN : IN_USA);
    }
    free(cart.rom);
    cart = c;
    snprintf(where,sizeof(where),"%s",name);
    problem[0] = '\0';
    SAVFind();
    LOG("%s, %uK, %08X %s",name,(unsigned)(cart.size / 1024),(unsigned)cart.crc,cart.title);
    return true;
}

// *******************************************************************************************
//
//                                          Putting it in
//
// *******************************************************************************************

/**
 * @brief      The name's type says what it is, or the one of what is in the ZIP.
 */
static bool _Insert(const char *name,uint8_t *data,uint32_t size) {
    if (size > 4 && memcmp(data,"PK\x03\x04",4) == 0) {
        ARCENTRY entry;
        if (!ARCFind(data,size,0,_IsWanted,&entry)) return _Fails("There is no cartridge in the ZIP");
        uint8_t *file = ARCExtract(data,size,&entry);
        if (file == NULL) return _Fails("The ZIP is damaged");
        const bool ok = _Accept(name,file,entry.size,_TypeOf(entry.name));
        free(file);
        return ok;
    }
    const int type = _TypeOf(name);
    return (type == -9) ? _Fails("It isn't a cartridge") : _Accept(name,data,size,type);
}

bool CARInsertData(const char *name,const uint8_t *data,uint32_t size) {
    uint8_t *copy = MCHAllocate(size + 1,false);                                    // (It may be changed.)
    if (copy == NULL) return _Fails("There isn't enough memory for it");
    memcpy(copy,data,size);
    const bool ok = _Insert(name,copy,size);
    free(copy);
    return ok;
}

static void _Remove(void) {
    SAVNow();
    free(cart.rom);
    cart = (CART){ .machine = cart.machine };where[0] = '\0';
    SAVFind();
}

bool CARInsert(const char *name) {
    if (name[0] == '\0') { _Remove();return true; }
    if (_TypeOf(name) == -3) return _Fails("It is a Sega CD game, which this can't play : it has no CD");
    const int32_t h = FSOpenMode((char *)name,FSMODE_READ);
    if (h < 0) return _Fails("It can't be read");
    const int32_t size = FSSize(h);
    uint8_t *data = (size > 0 && size <= CART_MOST + FRONT) ? MCHAllocate(size,false) : NULL;
    bool ok = data != NULL;
    for (int32_t at = 0;at < size && ok;at += READ_SIZE) {
        const int32_t count = (size - at < READ_SIZE) ? size - at : READ_SIZE;
        STGLoading();                                                               // Flash the LED
        ok = FSRead(h,data + at,count) == count;
    }
    FSClose(h);
    ok = ok ? _Insert(name,data,size) : _Fails((size > CART_MOST + FRONT) ? "It is too big" : "It can't be read");
    free(data);
    return ok;
}
