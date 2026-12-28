// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      vdp_draw.c
//      Purpose :   Drawing the Genesis's picture, a line at a time, from the list of commands.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      This has its own copy of the chip's memory, and is told what is written to it (segavdp_module.h).
//
//      Four pixels are done at once, as the bytes of a word. A pixel is its colour's number, 0-63, and $40 for
//      one with priority. One that is transparent is 0, which is no other pixel, as a palette's colour 0 is never drawn : so
//      colour 0 of the table stands for the background.
//
//      Each plane is drawn on its own, from the edge of a tile, and the sprites in screen order, front first. Then
//      they are put together : a pixel goes over what is below it if it isn't transparent, and either has priority or the
//      one below hasn't.
//
//      With shadow and highlight on, a transparent pixel's priority counts, so it is kept, and they are put together a
//      pixel at a time. The colours have 64 more in shadow, and 64 highlighted.
//
//      Which sprites are on each line is worked out for the whole picture when the table of sprites has changed. The chip
//      keeps its own copy of their heights and places, made as they are written, so moving the table doesn't
//      change those. (Castlevania Bloodlines.)
//

#include <string.h>
#include "segavdp_module_local.h"

VDPDRAWING vdpd;

#define REG(n)              (vdpd.reg[n])
#define ONES                (0x01010101)
#define TOPS                (0x80808080)
#define PRIORITY            (0x40)
#define MARGIN              (16)                                                    // Pixels to the left of the picture, in a plane
#define SPRITES             (80)
#define MOST_LINES          (240)
#define MOST_ON_LINE        (20)
#define ODD_FIELD           ((vdpd.flags >> 16) & 1)

static uint32_t planeWords[2][(320 + 32) / 4 + 1];                                  // A, B
static uint32_t windowWords[320 / 4 + 1];
static uint32_t spriteWords[(320 + 2 * 32) / 4 + 2];                                // Also with a margin, of 32
static uint32_t outWords[320 / 4 + 1];

static uint16_t spriteCache[SPRITES][2];                                            // Each one's line, and its size and link
static uint32_t spriteBase;                                                         // Where the table is, / 2
static bool spritesChanged;
static uint8_t onLine[MOST_LINES * 2][MOST_ON_LINE];                                // Those on each line, in order
static uint8_t onLineCount[MOST_LINES * 2];
static bool tooMany[MOST_LINES * 2];
static bool wasFull;                                                                // The line above used all its pixels

// *******************************************************************************************
//
//                                      Four pixels at a time
//
// *******************************************************************************************

#define INLINE static inline __attribute__((always_inline))

/**
 * @brief      $80 in each byte that isn't 0. (None can be more than $80.)
 */
INLINE uint32_t _NotZero(uint32_t v) { return (v + 0x7F7F7F7F) & TOPS; }
INLINE uint32_t _Whole(uint32_t tops) { return (tops << 1) - (tops >> 7); }         // $80 to $FF

/**
 * @brief      A row of a tile, as two words. Its first four pixels are the low half of what is in memory, with the first at the top of that.
 */
INLINE void _Spread(uint32_t row,bool flip,uint32_t *left,uint32_t *right) {
    const uint32_t a = row & 0xFFFF,b = row >> 16;
    if (flip) {
        *left = (b & 0xF) | ((b & 0xF0) << 4) | ((b & 0xF00) << 8) | ((b & 0xF000) << 12);
        *right = (a & 0xF) | ((a & 0xF0) << 4) | ((a & 0xF00) << 8) | ((a & 0xF000) << 12);
    } else {
        *left = (a >> 12) | (a & 0xF00) | ((a & 0xF0) << 12) | ((a & 0xF) << 24);
        *right = (b >> 12) | (b & 0xF00) | ((b & 0xF0) << 12) | ((b & 0xF) << 24);
    }
}

/**
 * @brief      Give the pixels that aren't transparent their palette and priority.
 */
INLINE uint32_t _Attribute(uint32_t pixels,uint32_t attribute) {
    return pixels | (_Whole(_NotZero(pixels)) & attribute);
}

/**
 * @brief      Put some pixels over others.
 */
INLINE uint32_t _Over(uint32_t below,uint32_t above) {
    const uint32_t shows = _NotZero(above) & ((above << 1) | ~(below << 1));
    return below ^ ((below ^ above) & _Whole(shows));
}

// *******************************************************************************************
//
//                                          The planes
//
// *******************************************************************************************

/**
 * @brief      A tile's row. The name is as it is in the table.
 */
INLINE void _Tile(uint32_t *to,uint32_t name,int row,bool isTall,bool keep) {
    if (name & 0x1000) row ^= isTall ? 15 : 7;
    const uint32_t at = isTall ? ((name & 0x3FF) << 5) | (row << 1) : ((name & 0x7FF) << 4) | (row << 1); // In words
    const uint32_t pixels = *(const uint32_t *)(vdpd.vram + at);
    if (pixels == 0 && !keep) { to[0] = to[1] = 0;return; }
    uint32_t left,right;
    _Spread(pixels,name & 0x800,&left,&right);
    const uint32_t attribute = ((name >> 9) & 0x70) * ONES;
    if (keep) {                                                                     // (A transparent one has its priority, but no palette.)
        const uint32_t p = attribute & (PRIORITY * ONES),c = attribute & (0x30 * ONES);
        to[0] = _Attribute(left,c) | p;to[1] = _Attribute(right,c) | p;
    } else {
        to[0] = _Attribute(left,attribute);to[1] = _Attribute(right,attribute);
    }
}

/**
 * @brief      A line of plane A (0) or B (1).
 *
 * @return     Where its first pixel is, in the words it was drawn in
 */
static int KEEPINRAM(_Plane)(int plane,int line,bool keep) {
    static const uint8_t sizes[4] = { 32,64,32,128 };
    static const uint8_t masks[4] = { 31,63,31,127 };
    static const uint8_t scrollRows[4] = { 0,7,0xF8,0xFF };                         // Which bits of the line choose the scroll
    const bool isWide = REG(12) & 1,isTall = (REG(12) & 6) == 6;
    const int across = sizes[REG(16) & 3];
    const uint32_t acrossMask = across - 1;
    uint32_t downMask = masks[(REG(16) >> 4) & 3];
    if (across == 128) downMask = 31; else if (across == 64 && downMask == 127) downMask = 63;
    const uint32_t base = (plane == 0) ? (REG(2) & 0x38) << 9 : (REG(4) & 7) << 12; // In words
    const uint32_t scrolls = (REG(13) & 0x3F) << 9;
    const uint32_t scroll = vdpd.vram[scrolls + (line & scrollRows[REG(11) & 3]) * 2 + plane] & 0x3FF;
    const int fine = scroll & 15;
    uint32_t column = ((0 - (scroll >> 4)) - 1) * 2;                                // The tile that the margin has
    const int pairs = (isWide ? 20 : 16) + 1;
    uint32_t *to = planeWords[plane];
    const int shift = isTall ? 4 : 3;
    const int y = isTall ? line * 2 + ODD_FIELD : line;
    if (!(REG(11) & 4)) {                                                           // All of it is scrolled alike
        const uint32_t down = y + vdpd.vsram[plane];
        const uint16_t *names = vdpd.vram + base + ((down >> shift) & downMask) * across;
        const int row = down & ((1 << shift) - 1);
        if (!isTall && !keep) {                                                     // As it usually is
            for (int i = 0;i < pairs * 2;i++,to += 2) _Tile(to,names[(column + i) & acrossMask],row,false,false);
        } else {
            for (int i = 0;i < pairs * 2;i++,to += 2) _Tile(to,names[(column + i) & acrossMask],row,isTall,keep);
        }
    } else {                                                                        // Each two tiles have their own
        for (int i = 0;i < pairs;i++,to += 4,column += 2) {
            const uint32_t v = (i > 0) ? vdpd.vsram[(i - 1) * 2 + plane] : isWide ? (vdpd.vsram[38] & vdpd.vsram[39]) : 0;
            const uint32_t down = y + v;
            const uint16_t *names = vdpd.vram + base + ((down >> shift) & downMask) * across;
            const int row = down & ((1 << shift) - 1);
            _Tile(to,names[column & acrossMask],row,isTall,keep);
            _Tile(to + 2,names[(column + 1) & acrossMask],row,isTall,keep);
        }
    }
    return MARGIN - fine;
}

/**
 * @brief      Some of the window : tiles from and to.
 */
static void KEEPINRAM(_Window)(int line,int from,int to,bool keep) {
    const bool isWide = REG(12) & 1,isTall = (REG(12) & 6) == 6;
    const int y = isTall ? line * 2 + ODD_FIELD : line,shift = isTall ? 4 : 3;
    const uint32_t base = (REG(3) & (isWide ? 0x3C : 0x3E)) << 9;
    const uint16_t *names = vdpd.vram + base + (y >> shift) * (isWide ? 64 : 32);
    for (int i = from;i < to;i++) _Tile(windowWords + i * 2,names[i],y & ((1 << shift) - 1),isTall,keep);
}

// *******************************************************************************************
//
//                                          The sprites
//
// *******************************************************************************************

/**
 * @brief      Find which are on each line.
 */
static void _FindSprites(void) {
    const bool isWide = REG(12) & 1,isTall = (REG(12) & 6) == 6;
    const int most = isWide ? 80 : 64,mostOnLine = isWide ? 20 : 16;
    const int lines = MOST_LINES * (isTall ? 2 : 1),top = isTall ? 256 : 128,shift = isTall ? 4 : 3;
    spritesChanged = false;
    memset(onLineCount,0,sizeof(onLineCount));memset(tooMany,0,sizeof(tooMany));
    int n = 0;
    for (int i = 0;i < most;i++) {
        const int height = (((spriteCache[n][1] >> 8) & 3) + 1) << shift;
        const int from = (spriteCache[n][0] & (isTall ? 0x3FF : 0x1FF)) - top;
        for (int y = (from < 0) ? 0 : from;y < from + height && y < lines;y++) {
            if (onLineCount[y] == mostOnLine) tooMany[y] = true; else onLine[y][onLineCount[y]++] = n;
        }
        n = spriteCache[n][1] & 0x7F;
        if (n == 0 || n >= most) break;
    }
}

/**
 * @brief      Put four pixels among the sprites. Those there already are in front.
 *
 * @return     true if any were there already
 */
INLINE bool _Behind(uint32_t *to,uint32_t is) {
    const uint32_t was = *to,mask = _Whole(_NotZero(was));
    *to = was | (is & ~mask);
    return (is & mask) != 0;
}

/**
 * @brief      A line of them.
 *
 * @return     true if there are any
 */
static bool KEEPINRAM(_Sprites)(int line,int width) {
    const bool isTall = (REG(12) & 6) == 6;
    const int y = isTall ? line * 2 + ODD_FIELD : line,top = isTall ? 256 : 128;
    const int count = onLineCount[y];
    if (tooMany[y]) VDPSpriteFlags(0x40);
    if (count == 0) { wasFull = false;return false; }
    memset(spriteWords,0,sizeof(spriteWords));
    int left = width;                                                               // Pixels it can still do on this line
    bool seen = wasFull,touched = false,full = false;
    for (int i = 0;i < count && !full;i++) {
        const int n = onLine[y][i];
        const uint16_t *sprite = vdpd.vram + ((spriteBase + n * 4) & (VDP_VRAM_WORDS - 1));
        const int size = spriteCache[n][1] >> 8,x = sprite[3] & 0x1FF;
        const int whole = ((size >> 2) & 3) + 1,down = (size & 3) + 1;
        int across = whole;
        if (x != 0) seen = true; else if (seen) break;                              // One at the far left hides those behind it.
        const uint32_t name = sprite[2];
        int row = y - ((spriteCache[n][0] & (isTall ? 0x3FF : 0x1FF)) - top);
        if (name & 0x1000) row = (down << (isTall ? 4 : 3)) - 1 - row;
        const bool flip = name & 0x800;
        if (across * 8 >= left) { across = left / 8;full = true; }
        left -= across * 8;
        const uint32_t attribute = ((name >> 9) & 0x70) * ONES;
        for (int c = 0;c < across;c++) {
            const int at = x - 128 + c * 8;
            if (at <= -8 || at >= width) continue;
            const uint32_t tile = name + (flip ? whole - 1 - c : c) * down;
            const uint32_t word = isTall ? ((tile + (row >> 4)) & 0x3FF) * 32 + (row & 15) * 2 : ((tile + (row >> 3)) & 0x7FF) * 16 + (row & 7) * 2;
            const uint32_t pixels = *(const uint32_t *)(vdpd.vram + word);
            if (pixels == 0) continue;
            uint32_t a,b;
            _Spread(pixels,flip,&a,&b);
            a = _Attribute(a,attribute);b = _Attribute(b,attribute);
            uint32_t *to = spriteWords + ((at + 32) >> 2);
            const int s = (at & 3) * 8;
            if (s == 0) { touched |= _Behind(to,a);touched |= _Behind(to + 1,b);continue; }
            touched |= _Behind(to,a << s);
            touched |= _Behind(to + 1,(a >> (32 - s)) | (b << s));
            touched |= _Behind(to + 2,b >> (32 - s));
        }
    }
    if (touched) VDPSpriteFlags(0x20);
    if (full) VDPSpriteFlags(0x40);
    wasFull = full;
    return true;
}

// *******************************************************************************************
//
//                                      Putting them together
//
// *******************************************************************************************

/**
 * @brief      Put a plane over what is there.
 *
 * @param[in]  from   Its words
 * @param[in]  first  Which of its pixels goes at the left
 * @param[in]  x,end  The words of the picture, 4 pixels each
 */
INLINE void _Merge(uint32_t *out,const uint32_t *from,int first,int x,int end) {
    const uint32_t *p = from + (first >> 2) + x;
    const int s = (first & 3) * 8;
    if (s == 0) { for (;x < end;x++,p++) { const uint32_t v = *p;if (v != 0) out[x] = _Over(out[x],v); }return; }
    uint32_t next = *p++;
    for (;x < end;x++) {
        const uint32_t now = next >> s;
        next = *p++;
        const uint32_t v = now | (next << (32 - s));
        if (v != 0) out[x] = _Over(out[x],v);
    }
}

INLINE void _First(uint32_t *out,const uint32_t *from,int first,int end) {
    const uint32_t *p = from + (first >> 2);
    const int s = (first & 3) * 8;
    if (s == 0) { memcpy(out,p,end * 4);return; }
    uint32_t next = *p++;
    for (int x = 0;x < end;x++) { const uint32_t now = next >> s;next = *p++;out[x] = now | (next << (32 - s)); }
}

/**
 * @brief      With shadow and highlight. It is a pixel at a time.
 *
 *             Where neither plane has priority it is in shadow. A sprite with priority isn't, nor the last colour but one of palettes
 *             0 to 2. The last two colours of palette 3 aren't drawn in a sprite : they highlight or shade what is behind them.
 */
static void KEEPINRAM(_Shaded)(uint8_t *out,const uint8_t *a,const uint8_t *b,const uint8_t *s,int width) {
    for (int x = 0;x < width;x++) {
        const int pa = a[x],pb = b[x],ps = (s != NULL) ? s[x] : 0;
        int shade = ((pa | pb) & PRIORITY) ? 1 : 0;                                 // 0 shadow, 1 normal, 2 highlighted
        int colour = (pb & 15) ? pb & 0x3F : 0;
        bool isHigh = (pb & 15) && (pb & PRIORITY);
        if ((pa & 15) && ((pa & PRIORITY) || !isHigh)) { colour = pa & 0x3F;isHigh = pa & PRIORITY; }
        if ((ps & 15) && ((ps & PRIORITY) || !isHigh)) {
            const int c = ps & 0x3F;
            if (c == 0x3E) shade++;                                                 // Highlight
            else if (c == 0x3F) shade = 0;                                          // Shadow
            else {
                colour = c;
                if ((ps & PRIORITY) || (c & 15) == 14) shade = 1;
            }
        }
        out[x] = colour + (shade == 1 ? 0 : shade == 0 ? 64 : 128);
    }
}

static void KEEPINRAM(_Line)(int line) {
    const bool isWide = REG(12) & 1;
    const int width = isWide ? 320 : 256,words = width / 4;
    uint32_t *out = outWords;
    if (vdpd.coloursChanged) VDDColours();
    if (!(REG(1) & 0x40)) {                                                         // It is off : the background
        memset(out,0,width);wasFull = false;
        VDPShowLine(line,(uint8_t *)out,width,vdpd.colours,vdpd.version);
        return;
    }
    if (spritesChanged) _FindSprites();
    const bool isShaded = REG(12) & 8;
    const int firstB = _Plane(1,line,isShaded);
    //
    //      The window takes the place of plane A, above or below a line, or to one side.
    //
    const int split = (REG(18) & 31) * 8,sideTile = (REG(17) & 31) * 2,across = width / 8;
    int from = 0,to = 0;                                                            // The tiles that it has
    if ((REG(18) & 0x80) ? line >= split : line < split) to = across;
    else if (REG(17) & 0x80) { from = (sideTile > across) ? across : sideTile;to = across; }
    else to = (sideTile > across) ? across : sideTile;
    const int firstA = (from == 0 && to == across) ? 0 : _Plane(0,line,isShaded);
    if (from < to) _Window(line,from,to,isShaded);
    const bool hasSprites = _Sprites(line,width);
    if (isShaded) {
        static uint32_t a[320 / 4 + 1];
        uint8_t *pixels = (uint8_t *)a;
        memcpy(pixels,(const uint8_t *)planeWords[0] + firstA,width);
        if (from < to) memcpy(pixels + from * 8,(const uint8_t *)windowWords + from * 8,(to - from) * 8);
        _Shaded((uint8_t *)out,pixels,(const uint8_t *)planeWords[1] + firstB,hasSprites ? (const uint8_t *)spriteWords + 32 : NULL,width);
    } else {
        _First(out,planeWords[1],firstB,words);
        if (from > 0) _Merge(out,planeWords[0],firstA,0,from * 2);
        if (from < to) _Merge(out,windowWords,0,from * 2,to * 2);
        if (to < across) _Merge(out,planeWords[0],firstA,to * 2,words);
        if (hasSprites) _Merge(out,spriteWords,32,0,words);
        for (int x = 0;x < words;x++) out[x] &= 0x3F3F3F3F;
    }
    if (REG(0) & 0x20) out[0] = out[1] = 0;
    VDPShowLine(line,(uint8_t *)out,width,vdpd.colours,vdpd.version);
}

// *******************************************************************************************
//
//                                          The colours
//
// *******************************************************************************************

/**
 * @brief      The chip's three bits of each make these levels. They aren't even. In shadow they are half, and highlighted half and half again.
 */
static uint32_t _Colour(uint16_t c,int shade) {
    static const uint8_t levels[3][8] = { { 0,52,87,116,144,172,206,255 },{ 0,29,52,70,87,101,116,130 },{ 130,144,158,172,187,206,228,255 } };
    const uint8_t *l = levels[shade];
    return (l[(c >> 1) & 7] << 16) | (l[(c >> 5) & 7] << 8) | l[(c >> 9) & 7];
}

void VDDColours(void) {
    vdpd.coloursChanged = false;vdpd.version++;
    if (vdpd.flags & VDF_SMS) { VDDColours4();return; }
    const int shades = (REG(12) & 8) ? 3 : 1;
    for (int s = 0;s < shades;s++) {                                                // Normal, shadow, highlighted
        for (int i = 0;i < 64;i++) vdpd.colours[s * 64 + i] = _Colour(vdpd.cram[i],s);
        vdpd.colours[s * 64] = _Colour(vdpd.cram[REG(7) & 63],s);
    }
}

// *******************************************************************************************
//
//                                          The commands
//
// *******************************************************************************************

static inline void _Word(uint32_t at,uint16_t d) {
    vdpd.vram[at] = d;
    const uint32_t n = at - spriteBase;
    if (n >= SPRITES * 4) return;
    spritesChanged = true;
    if (!(n & 2)) spriteCache[n >> 2][n & 1] = d;                                   // Its line, or its size and link
}

static void _Register(int n,uint8_t d) {
    const uint8_t was = vdpd.reg[n];
    vdpd.reg[n] = d;
    if (was == d) return;
    if (n == 5 || n == 12) {
        spriteBase = (vdpd.reg[5] & ((vdpd.reg[12] & 1) ? 0x7E : 0x7F)) << 8;
        spritesChanged = vdpd.coloursChanged = true;
    }
    if (n == 7 || n < 2) vdpd.coloursChanged = true;
}

static void _Fill(uint32_t at,uint32_t how) {
    uint32_t count = how & 0xFFFF;
    const uint32_t step = (how >> 16) & 0xFF;
    const uint8_t d = how >> 24;
    if (count == 0) count = 0x10000;
    for (;count > 0;count--,at += step) {
        const uint32_t w = (at & 0xFFFF) >> 1;
        const uint16_t was = vdpd.vram[w];
        _Word(w,(at & 1) ? (was & 0xFF) | (d << 8) : (was & 0xFF00) | d);
    }
}

static void _Frame(uint32_t command) {
    const int was = vdpd.flags;
    vdpd.flags = command & 0xFF;
    if (vdpd.flags & VDF_RESET) {
        memset(vdpd.vram,0,VDP_VRAM_WORDS * 2);memset(vdpd.reg,0,sizeof(vdpd.reg));
        memset(vdpd.cram,0,sizeof(vdpd.cram));memset(vdpd.vsram,0,sizeof(vdpd.vsram));memset(spriteCache,0,sizeof(spriteCache));
        spriteBase = 0;spritesChanged = vdpd.coloursChanged = true;
        return;
    }
    if ((was ^ vdpd.flags) & (VDF_SMS | VDF_GAMEGEAR)) vdpd.coloursChanged = true;
    vdpd.vScroll = vdpd.reg[9];
    wasFull = false;
    VDPShowFrame(vdpd.flags,(command >> 8) & 0x1FF);
}

/**
 * @brief      Do some commands : not all, if there are many, so that how far it has got is known.
 *
 * @return     How many words were done
 */
#define AT_ONCE         (1024)                                                      // Words. A line is as much work as many
#define LINE_WORTH      (64)

int KEEPINRAM(VDPDrawCommands)(const uint32_t *p,int count) {
    const uint32_t *start = p,*end = p + count;
    int lines = 0;
    while (p < end && (p - start) + lines * LINE_WORTH < AT_ONCE) {
        const uint32_t c = *p++;
        if (!(c & 0x80000000)) { _Word(c >> 16,c);continue; }
        switch (c & VDC_TYPE) {
            case VDC_SKIP:      p += c & 0xFFFF;break;
            case VDC_REGISTER:  _Register((c >> 8) & 31,c);break;
            case VDC_CRAM:      vdpd.cram[(c >> 16) & 63] = c;vdpd.coloursChanged = true;break;
            case VDC_VSRAM:     vdpd.vsram[(c >> 16) & 63] = c;break;
            case VDC_BLOCK: {
                const uint32_t at = c & 0x7FFF,n = (c >> 16) & 0xFFF;
                if (at + n <= spriteBase || at >= spriteBase + SPRITES * 4) memcpy(vdpd.vram + at,p,n * 2);
                else for (uint32_t i = 0;i < n;i++) _Word(at + i,((const uint16_t *)p)[i]);
                p += (n + 1) / 2;
                break;
            }
            case VDC_LINE:
                lines++;
                if (!(vdpd.flags & VDF_DRAW)) break;
                if (vdpd.flags & VDF_SMS) {
                    if (vdpd.coloursChanged) VDDColours();
                    VDDLine4(c & 0x1FF,(uint8_t *)outWords);
                    VDPShowLine(c & 0x1FF,(uint8_t *)outWords,256,vdpd.colours,vdpd.version);
                    break;
                }
                vdpd.flags = (vdpd.flags & 0xFFFF) | ((c & 0x200) ? 0x10000 : 0);
                _Line(c & 0x1FF);
                break;
            case VDC_FILL:      _Fill(c & 0xFFFF,*p++);break;
            case VDC_FRAME:     _Frame(c);break;
        }
    }
    return p - start;
}

bool VDPDrawInitialise(uint16_t *vram) { vdpd.vram = vram;VDDInitialise4();return vram != NULL; }
