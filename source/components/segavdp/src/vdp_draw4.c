// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      vdp_draw4.c
//      Purpose :   Drawing the Master System's picture, and the older modes it has from the TMS9918.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Mode 4 is its own. A tile's row is 4 bytes, one for each bit of its 8 pixels. A pixel here is its colour's number, 0-31, and
//      $40 when it is in front of the sprites. Sprites have the second 16 colours.
//
//      The older modes have 16 fixed colours, which are 32-47 here.
//

#include <string.h>
#include "segavdp_module_local.h"

#define REG(n)          (vdpd.reg[n])
#define MEMORY(a)       VDPBYTE((a) & 0x3FFF)
#define IN_FRONT        (0x40)
#define OLD             (32)                                                        // The older modes' colours
#define ONES            (0x01010101u)

static uint32_t spread[256][2];                                                     // Bits as bytes, the top one first
static uint8_t mirrored[256];

void VDDInitialise4(void) {
    for (int i = 0;i < 256;i++) {
        spread[i][0] = spread[i][1] = 0;mirrored[i] = 0;
        for (int b = 0;b < 8;b++) if (i & (0x80 >> b)) { spread[i][b >> 2] |= 1u << ((b & 3) * 8);mirrored[i] |= 1 << b; }
    }
}

void VDDColours4(void) {
    static const uint8_t old[16] = { 0x00,0x00,0x08,0x0C,0x10,0x30,0x01,0x3C,0x02,0x03,0x05,0x0F,0x04,0x33,0x15,0x3F };
    for (int i = 0;i < 48;i++) {
        const uint16_t c = (i < 32) ? vdpd.cram[i] : old[i - 32];
        if (i < 32 && (vdpd.flags & VDF_GAMEGEAR)) vdpd.colours[i] = ((c & 15) * 17 << 16) | (((c >> 4) & 15) * 17 << 8) | ((c >> 8) & 15) * 17;
        else vdpd.colours[i] = ((c & 3) * 85 << 16) | (((c >> 2) & 3) * 85 << 8) | ((c >> 4) & 3) * 85;
    }
    vdpd.colours[OLD] = vdpd.colours[OLD + (REG(7) & 15)];                          // (Transparent)
}

// *******************************************************************************************
//
//                                              Mode 4
//
// *******************************************************************************************

static void KEEPINRAM(_Tiles)(int line,bool isTall,uint32_t *out) {
    static uint32_t made[(256 + 16) / 4];                                           // From 8 pixels to the left
    const uint32_t base = isTall ? ((REG(2) & 0x0C) << 10) | 0x700 : (REG(2) & 0x0E) << 10;
    const int across = ((REG(0) & 0x40) && line < 16) ? 0 : REG(8),fine = across & 7;
    const int rows = isTall ? 256 : 224;
    uint32_t *to = made;
    int down = line + vdpd.vScroll;
    while (down >= rows) down -= rows;
    for (int i = -1;i < 32;i++,to += 2) {                                           // (The first is what shows of one more, at the left)
        if (i >= 24 && (REG(0) & 0x80)) down = line;
        const uint16_t w = vdpd.vram[((base + (down >> 3) * 64 + (((i - (across >> 3)) & 31) * 2)) & 0x3FFF) >> 1];
        const uint32_t name = (uint16_t)((w >> 8) | (w << 8));
        const int row = (name & 0x400) ? 7 - (down & 7) : down & 7;
        const uint16_t *p = vdpd.vram + (name & 0x1FF) * 16 + row * 2;
        const uint32_t palette = (name & 0x800) ? 0x10 * ONES : 0;
        if (*(const uint32_t *)p == 0) { to[0] = to[1] = palette;continue; }
        uint8_t a = p[0] >> 8,b = p[0],c = p[1] >> 8,d = p[1];
        if (name & 0x200) { a = mirrored[a];b = mirrored[b];c = mirrored[c];d = mirrored[d]; }
        uint32_t left = spread[a][0] | (spread[b][0] << 1) | (spread[c][0] << 2) | (spread[d][0] << 3);
        uint32_t right = spread[a][1] | (spread[b][1] << 1) | (spread[c][1] << 2) | (spread[d][1] << 3);
        if (name & 0x1000) {                                                        // In front, but for its colour 0
            left |= ((left + 0x7F * ONES) & (0x80 * ONES)) >> 1;
            right |= ((right + 0x7F * ONES) & (0x80 * ONES)) >> 1;
        }
        to[0] = left | palette;to[1] = right | palette;
    }
    memcpy(out,(const uint8_t *)made + 8 - fine,256);
}

static void KEEPINRAM(_Sprites)(int line,bool isTall,uint8_t *out) {
    const bool isBig = REG(1) & 2,isDouble = REG(1) & 1;
    const int height = (isBig ? 16 : 8) << isDouble,width = 8 << isDouble;
    const uint32_t table = (REG(5) & 0x7E) << 7;
    uint8_t taken[256 + 16];
    int found = 0;
    for (int i = 0;i < 64;i++) {
        const uint8_t y = MEMORY(table + i);
        if (y == 0xD0 && !isTall) break;
        int row = line - (y + 1);
        if (y >= 0xF0) row += 256;
        if (row < 0 || row >= height) continue;
        if (found == 8) break;
        if (found++ == 0) memset(taken,0,sizeof(taken));
        const uint32_t a = table + 0x80 + i * 2;
        const int x = MEMORY(a) - ((REG(0) & 8) ? 8 : 0);
        uint32_t tile = MEMORY(a + 1) | ((REG(6) & 4) << 6);
        if (isBig) tile &= ~1;
        const uint32_t p = tile * 32 + (row >> isDouble) * 4;
        const uint8_t b0 = MEMORY(p),b1 = MEMORY(p + 1),b2 = MEMORY(p + 2),b3 = MEMORY(p + 3);
        if ((b0 | b1 | b2 | b3) == 0) continue;
        for (int n = 0;n < width;n++) {
            const int at = x + n,s = 7 - (n >> isDouble);
            const int c = ((b0 >> s) & 1) | (((b1 >> s) & 1) << 1) | (((b2 >> s) & 1) << 2) | (((b3 >> s) & 1) << 3);
            if (c == 0 || at < 0 || at > 255 || taken[at]) continue;
            taken[at] = 1;
            if (!(out[at] & IN_FRONT)) out[at] = 16 + c;
        }
    }
}

// *******************************************************************************************
//
//                                          The older modes
//
// *******************************************************************************************

static void _OldRow(uint8_t *to,uint8_t pattern,uint8_t colours,int width) {
    for (int i = 0;i < width;i++) to[i] = OLD + ((pattern & (0x80 >> i)) ? colours >> 4 : colours & 15);
}

static void _OldTiles(int line,uint8_t *out) {
    const uint32_t names = (REG(2) & 15) << 10,patterns = (REG(4) & 7) << 11,colours = REG(3) << 6;
    const int row = line >> 3;
    if (REG(1) & 0x10) {                                                            // Text : 40 of 6 pixels
        memset(out,OLD,256);
        for (int i = 0;i < 40;i++) _OldRow(out + 8 + i * 6,MEMORY(patterns + MEMORY(names + row * 40 + i) * 8 + (line & 7)),REG(7),6);
        return;
    }
    for (int i = 0;i < 32;i++) {
        const uint8_t name = MEMORY(names + row * 32 + i);
        if (REG(1) & 8) {                                                           // Blocks of 4 x 4
            const uint8_t c = MEMORY(patterns + name * 8 + ((line >> 2) & 7));
            _OldRow(out + i * 8,0xF0,c,8);
        } else if (REG(0) & 2) {                                                    // A colour for each row of 8, and 3 sets of tiles
            const uint32_t at = (name | ((row >> 3) << 8)) * 8 + (line & 7);
            _OldRow(out + i * 8,MEMORY(((REG(4) & 4) << 11) + (at & (((REG(4) & 3) << 11) | 0x7FF))),
                    MEMORY(((REG(3) & 0x80) << 6) + (at & (((REG(3) & 0x7F) << 6) | 0x3F))),8);
        } else _OldRow(out + i * 8,MEMORY(patterns + name * 8 + (line & 7)),MEMORY(colours + (name >> 3)),8);
    }
}

static void _OldSprites(int line,uint8_t *out) {
    const bool isBig = REG(1) & 2,isDouble = REG(1) & 1;
    const int size = isBig ? 16 : 8;
    const uint32_t table = (REG(5) & 0x7F) << 7;
    uint8_t taken[256] = { 0 };
    int found = 0;
    for (int i = 0;i < 32;i++) {
        const uint32_t at = table + i * 4;
        const uint8_t y = MEMORY(at);
        if (y == 0xD0) break;
        int row = line - (y + 1);
        if (y > 0xD0) row += 256;
        if (row < 0 || row >= (size << isDouble)) continue;
        if (found++ == 4) break;
        const uint8_t colour = MEMORY(at + 3);
        const int x = MEMORY(at + 1) - ((colour & 0x80) ? 32 : 0);
        const uint32_t p = ((REG(6) & 7) << 11) + (MEMORY(at + 2) & (isBig ? 0xFC : 0xFF)) * 8 + (row >> isDouble);
        const uint16_t bits = (MEMORY(p) << 8) | (isBig ? MEMORY(p + 16) : 0);
        for (int n = 0;n < (size << isDouble);n++) {
            const int to = x + n;
            if (!(bits & (0x8000 >> (n >> isDouble))) || to < 0 || to > 255 || taken[to]) continue;
            if ((colour & 15) == 0) continue;                                       // (Transparent, and the one behind it shows)
            taken[to] = 1;
            out[to] = OLD + (colour & 15);
        }
    }
}

// *******************************************************************************************
//
//                                              A line
//
// *******************************************************************************************

/**
 * @brief      Draw a line, 256 pixels.
 */
void KEEPINRAM(VDDLine4)(int line,uint8_t *out) {
    const bool isNew = REG(0) & 4;
    const uint8_t border = isNew ? 16 + (REG(7) & 15) : OLD;
    if (!(REG(1) & 0x40)) { memset(out,border,256);return; }
    if (!isNew) {
        _OldTiles(line,out);
        if (!(REG(1) & 0x10)) _OldSprites(line,out);
        return;
    }
    const bool isTall = (REG(0) & 2) && ((REG(1) & 0x18) == 0x10 || (REG(1) & 0x18) == 8);
    _Tiles(line,isTall,(uint32_t *)out);
    _Sprites(line,isTall,out);
    for (uint32_t *p = (uint32_t *)out;p < (uint32_t *)(out + 256);p++) *p &= 0x3F * ONES;
    if (REG(0) & 0x20) memset(out,border,8);
}
