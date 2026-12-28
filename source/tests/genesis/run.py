#!/usr/bin/env python3
# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      run.py
#       Purpose :   Check both machines' processors, pictures, sound, pads, cartridges, and what is saved
#       Date :      27th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
#       python3 run.py              It needs nothing else : its cartridges are made here.
#       python3 run.py <directory>  Then run every cartridge there too, and see that each draws something.
#
#       The programs are simple enough to be made by small functions, one for each instruction or two : those in capitals are the
#       68000's, and those of the class Z are the Z80's. What a program finds goes in RAM, which -dump saves.
#
# *******************************************************************************************
# *******************************************************************************************

import glob,os,socket,struct,subprocess,sys,tempfile,time,zipfile,zlib

HERE = os.path.dirname(os.path.abspath(__file__))
PROGRAM = os.path.join(HERE,"../../../build/genesis")
sys.path.insert(0,os.path.join(HERE,"../../scripts"))
wrong = 0

def Check(name,ok,why = ""):
    global wrong
    wrong += not ok
    print("{0:<56} {1} {2}".format(name,"ok" if ok else "WRONG","" if ok else why))

def Same(name,seen,want): Check(name,seen == want,"{0}, not {1}".format(seen.hex() if isinstance(seen,bytes) else seen,want.hex() if isinstance(want,bytes) else want))

# *******************************************************************************************
#
#                                     The 68000's programs
#
# *******************************************************************************************

DATA,PORT,RAM = 0xC00000,0xC00004,0xFF0000

def W(*words): return struct.pack(">{0}H".format(len(words)),*[ w & 0xFFFF for w in words ])
def Long(n): return struct.pack(">I",n & 0xFFFFFFFF)
def SETB(a,d): return W(0x13FC,d & 255) + Long(a)
def SETW(a,d): return W(0x33FC,d) + Long(a)
def SETL(a,d): return W(0x23FC) + Long(d) + Long(a)
def COPYB(a,b): return W(0x13F9) + Long(a) + Long(b)
def COPYW(a,b): return W(0x33F9) + Long(a) + Long(b)
def STORED0(a): return W(0x33C0) + Long(a)
def WAIT(n): return W(0x303C,n,0x51C8,0xFFFE)                                              # move.w #n,d0 : dbra d0,itself
def FOREVER(): return W(0x60FE)
def REG(n,d): return SETW(PORT,0x8000 | n << 8 | d)
def AT(where,kind = 1):                                                                     # kind : 1 VRAM, 3 colours, 5 scrolling, and with $20 a DMA
    return SETL(PORT,(kind & 3) << 30 | (where & 0x3FFF) << 16 | (kind >> 2) << 4 | where >> 14)
def PUT(where,words,kind = 1): return AT(where,kind) + b"".join(SETW(DATA,w) for w in words)
def UNTIL(a,mask,isSet): return W(0x3039) + Long(a) + W(0x0240,mask,0x67F4 if isSet else 0x66F4)    # move.w a,d0 : and #mask,d0 : and back if it is or isn't 0
def COUNT(a): return W(0x5279) + Long(a)                                                    # addq.w #1,a

VIDEO = [ 0x04,0x44,0x30,0x2C,0x07,0x5E,0,0,0,0,0,0,0x81,0x2F,0,2,1,0,0 ]                   # Planes C000, E000, window B000, sprites BC00, scrolling BC00
def SCREEN(**changes):                                                                      # Registers : r12 = 0
    r = list(VIDEO)
    for n,d in changes.items(): r[int(n[1:])] = d
    return b"".join(REG(n,d) for n,d in enumerate(r))

TILES = [ 0 ] * 16 + [ 0x1111 ] * 16 + [ 0x2222 ] * 16 + [ 0x3333 ] * 16                    # Four, each all one colour
COLOURS = [ 0,0x00E,0x0E0,0xE00 ]                                                           # Black, red, green and blue

def Genesis(program,vertical = None,horizontal = None,z80 = b"",region = b"JUE",serial = b"GM 00000000-00",extra = b"",name = b"TEST",size = 0x20000,system = b"SEGA GENESIS    ",data = b""):
    """vertical and horizontal are what the interrupts do. data is at $10000."""
    start,vAt,hAt = 0x200,0x8000,0x9000
    vectors = [ 0xFFFE00,start ] + [ 0xA000 ] * 62
    vectors[28],vectors[30] = hAt,vAt
    rom = bytearray(size)
    rom[0:256] = b"".join(Long(v) for v in vectors)
    rom[0x100:0x200] = b" " * 0x100
    for a,d in ((0x100,system),(0x120,name),(0x150,name),(0x180,serial),(0x1A0,Long(0) + Long(size - 1) + Long(RAM) + Long(0xFFFFFF)),(0x1B0,extra),(0x1F0,region)): rom[a:a + len(d)] = d
    safe = COPYB(0xA10001,RAM + 0xFFF0) + SETL(0xA14000,0x53454741)                         # (Later ones want to see "SEGA".)
    for a,d in ((start,W(0x46FC,0x2700) + safe + program + FOREVER()),(vAt,(vertical or b"") + W(0x4E73)),(hAt,(horizontal or b"") + W(0x4E73)),
                (0xA000,COUNT(RAM + 0xFFE0) + W(0x4E73)),(0x10000,data)): rom[a:a + len(d)] = d
    return bytes(rom)

INTERRUPTS = W(0x46FC,0x2300)

# *******************************************************************************************
#
#                                          Running them
#
# *******************************************************************************************

class Result: pass

def Run(work,cartridge,frames,*options,name = "t.md",ok = True):
    paths = [ os.path.join(work,n) for n in ("dump","shot","sound") ]
    for p in paths:
        if os.path.exists(p): os.remove(p)
    if cartridge is not None:
        with open(os.path.join(work,name),"wb") as f: f.write(cartridge)
    done = subprocess.run([ PROGRAM,"-storage",work,"-headless","-speed","0","-shape","0","-frames",str(frames),"-start","/" + name,"-dump",paths[0],
                            "-screenshot",paths[1],"-samples",paths[2],*options ],stdout = subprocess.PIPE,stderr = subprocess.STDOUT)
    r = Result()
    r.code,r.said = done.returncode,done.stdout.decode(errors = "replace")
    if not ok: return r
    if r.code != 0: raise SystemExit("The emulator failed : " + r.said)
    r.memory,shot,r.sound = [ open(p,"rb").read() for p in paths ]
    r.shot = shot[shot.index(b"255\n") + 4:]
    return r

def Pixel(r,x,y,width = 320,height = 224):                                                  # With square pixels, three to one : in 8 colours
    across,down = (1280 - width * 3) // 2 + x * 3 + 1,(720 - height * 3) // 2 + y * 3 + 1
    return "".join(c if v > 128 else "" for c,v in zip("RGB",r.shot[(down * 1280 + across) * 3:][:3])) or "-"

def Pitch(sound,skip = 24000):                                                              # The first channel's, from how often it goes up through its middle
    s = struct.unpack("<{0}h".format(len(sound) // 2),sound)[skip * 2::2]
    middle = (max(s) + min(s)) / 2
    return sum(1 for a,b in zip(s,s[1:]) if a < middle <= b) / (len(s) / 48000),max(s) - min(s)

def Word(r,a): return struct.unpack(">H",r.memory[a:a + 2])[0]

# *******************************************************************************************
#
#                                          The Genesis
#
# *******************************************************************************************

def Processor(work):
    r = Run(work,Genesis(W(0x303C,300,0xC0FC,700,0x23C0) + Long(RAM) + W(0x203C) + Long(100007) + W(0x80FC,1000,0x23C0) + Long(RAM + 4) +
        W(0x44FC,0,0x7019,0x7228,0xC101) + STORED0(RAM + 8) + W(0x7055,0x4840,0x48C0,0x323C,0x8000,0x48C1,0x23C1) + Long(RAM + 12) + W(0x4AFC)),10)
    Same("mulu",r.memory[0:4],Long(210000))
    Same("divu, what is left and the answer",r.memory[4:8],W(7,100))
    Same("abcd",r.memory[8:10],W(0x47))
    Same("ext.l",r.memory[12:16],Long(-32768))
    Check("An illegal instruction",Word(r,0xFFE0) > 0)
    vectors = Genesis(COPYW(0x100,RAM) + SETW(RAM + 2,0x1234) + COPYB(RAM + 2,RAM + 4) + COPYB(RAM + 3,RAM + 5) + COPYW(0xE00002,RAM + 6))
    r = Run(work,vectors,5)
    Same("Bytes and words in RAM, and that it is at E00000",r.memory[:8],b"SE\x12\x34\x12\x34\x12\x34")

def Interrupts(work):
    count = SCREEN(r1 = 0x64) + INTERRUPTS
    r = Run(work,Genesis(count,vertical = COUNT(RAM)),100)
    Check("An interrupt a frame",99 <= Word(r,0) <= 101,str(Word(r,0)))
    r = Run(work,Genesis(SCREEN(r0 = 0x14,r1 = 0x64,r10 = 7) + INTERRUPTS,vertical = COPYW(RAM + 2,RAM + 4) + SETW(RAM + 2,0),horizontal = COUNT(RAM + 2)),20)
    Same("Every eighth line",Word(r,4),28)
    line = UNTIL(PORT,8,False) + UNTIL(PORT,8,True) + COPYW(0xC00008,RAM + 8)
    r = Run(work,Genesis(SCREEN() + line),20)
    Same("The line after the picture",r.memory[8],0xE0)
    for region,frames,version in (("usa",60,0xA0),("europe",50,0xE0),("japan",60,0x20)):
        r = Run(work,Genesis(count,vertical = COUNT(RAM)),20,"-region",region)
        Same("What the console says it is : " + region,r.memory[0xFFF0] & 0xE0,version)
        Check("Its sound is {0} frames a second".format(frames),abs(len(r.sound) / 4 / 48000 * frames - 20) < 0.5,str(len(r.sound)))

def Tiles(): return PUT(0,COLOURS,3) + PUT(0,TILES) + PUT(0,[ 0,0 ],5)

def Picture(work):
    row = lambda y,words : PUT(0xC000 + y * 128,words)
    r = Run(work,Genesis(SCREEN() + Tiles() + row(0,[ 1,2,3 ]) + row(27,[ 0 ] * 39 + [ 1 ])),10)
    Same("Tiles, and their colours",[ Pixel(r,x,4) for x in (4,12,20,28) ],[ "R","G","B","-" ])
    Same("The last one",Pixel(r,316,220),"R")
    r = Run(work,Genesis(SCREEN(r12 = 0) + Tiles() + row(0,[ 1 ]) + row(27,[ 0 ] * 31 + [ 2 ])),10)
    Same("32 tiles across",[ Pixel(r,4,4,256),Pixel(r,252,220,256) ],[ "R","G" ])
    r = Run(work,Genesis(SCREEN(r1 = 0x4C) + Tiles() + row(29,[ 3 ])),10,"-region","europe")
    Same("30 tiles down, on PAL",Pixel(r,4,236,320,240),"B")
    scrolled = Tiles() + row(0,[ 1 ]) + PUT(0xBC00,[ 8,0,8 ])
    r = Run(work,Genesis(SCREEN() + scrolled),10)
    Same("Scrolled across",[ Pixel(r,x,0) for x in (4,12) ],[ "-","R" ])
    r = Run(work,Genesis(SCREEN(r11 = 3,r13 = 0x2F) + Tiles() + row(0,[ 1 ]) + PUT(0xBC00,[ 0 ] * 8 + [ 16,0 ])),10)
    Same("Each line, from a table at an odd KByte",[ Pixel(r,x,y) for x,y in ((4,3),(4,4),(20,4)) ],[ "R","-","R" ])
    r = Run(work,Genesis(SCREEN(r11 = 4) + Tiles() + row(1,[ 1 ] * 4) + PUT(0,[ 0,0,8,0 ],5)),10)
    Same("Down, by two tiles at a time",[ Pixel(r,x,y) for x,y in ((4,4),(4,12),(20,4),(20,12)) ],[ "-","R","R","-" ])
    r = Run(work,Genesis(SCREEN(r17 = 0x82) + Tiles() + row(0,[ 1 ] * 40) + PUT(0xB000,[ 2 ] * 40)),10)
    Same("The window, on the right",[ Pixel(r,x,4) for x in (4,28,36,316) ],[ "R","R","G","G" ])
    front = PUT(0xB800,[ 128,0x0001,2,128,128 + 32,2,2,128 + 8,128,0,0x8003,128 + 16 ])     # Green over a tile, over one with priority, and blue with priority
    r = Run(work,Genesis(SCREEN(r5 = 0x5C) + Tiles() + row(0,[ 1,0x8001,0x8001,1 ]) + front),10)
    Same("Sprites, and priority",[ Pixel(r,x,4) for x in (4,12,20,28) ],[ "G","R","B","R" ])
    Same("One further down",Pixel(r,12,36),"G")
    r = Run(work,Genesis(SCREEN(r7 = 3) + Tiles()),10)
    Same("The background colour",Pixel(r,30,30),"B")

def Moves(work):
    dma = lambda length,source : b"".join(REG(n,d) for n,d in ((19,length & 255),(20,length >> 8),(21,source & 255),(22,source >> 8 & 255),(23,source >> 16)))
    row = Tiles() + PUT(0xC000,[ 1,2 ])
    r = Run(work,Genesis(SCREEN(r1 = 0x54) + Tiles() + dma(3,0x10000 >> 1) + AT(0xC000,0x21),data = W(3,2,1)),10)
    Same("DMA from the cartridge",[ Pixel(r,x,4) for x in (4,12,20) ],[ "B","G","R" ])
    r = Run(work,Genesis(SCREEN(r1 = 0x54,r15 = 1) + REG(15,2) + row + REG(15,1) + dma(31,0x800000) + AT(0x20,0x21) + SETW(DATA,0x3300) + REG(15,2)),10)
    Same("A fill",[ Pixel(r,4,4),Pixel(r,12,4) ],[ "B","G" ])
    r = Run(work,Genesis(SCREEN(r1 = 0x54) + row + REG(15,1) + dma(32,0xC00040) + AT(0x20,0x31) + REG(15,2)),10)
    Same("A copy",[ Pixel(r,4,4),Pixel(r,12,4) ],[ "G","G" ])
    r = Run(work,Genesis(SCREEN(r1 = 0x54) + Tiles() + dma(4,0x10000 >> 1) + AT(0,0x23) + PUT(0xC000,[ 1 ]),data = W(0,0xE00,0,0)),10)
    Same("Colours by DMA",Pixel(r,4,4),"B")
    r = Run(work,Genesis(SCREEN() + PUT(0x100,[ 0x1234,0x5678 ]) + AT(0x100,0) + COPYW(DATA,RAM) + COPYW(DATA,RAM + 2)),10)
    Same("Its memory read back",r.memory[:4],W(0x1234,0x5678))

def Pads(work):
    pad = SETB(0xA10009,0x40) + SETB(0xA10003,0x40) + W(0x4E71) * 4 + COPYB(0xA10003,RAM) + SETB(0xA10003,0) + W(0x4E71) * 4 + COPYB(0xA10003,RAM + 1)
    more = b"".join(SETB(0xA10003,0x40 if n & 1 == 0 else 0) + W(0x4E71) * 4 + COPYB(0xA10003,RAM + 2 + n) for n in range(6))
    program = Genesis(SCREEN(r1 = 0x64) + INTERRUPTS,vertical = pad + more)
    for keys,want in (("u",(0x7E,0x32)),("d",(0x7D,0x31)),("l",(0x7B,0x33)),("r",(0x77,0x33)),("b",(0x6F,0x33)),("c",(0x5F,0x33)),("a",(0x7F,0x23)),("s",(0x7F,0x13))):
        r = Run(work,program,20,"-press","2:" + keys,"-port1","pad3")
        Same("The pad's " + keys,tuple(d & 0x7F for d in r.memory[:2]),want)
    r = Run(work,program,20,"-press","2:x")
    Check("The six button one's X",any(r.memory[n] & 15 == 11 for n in range(2,8)),r.memory[:8].hex())
    Check("and what it is",any(r.memory[n] & 15 == 0 for n in range(1,8)),r.memory[:8].hex())

def Guns(work):
    import control
    def Seen(title,at,latch = 0,**mode):                                                    # What the counters say in the gun's interrupt. (The Justifier wants two wires at 0.)
        rom = bytearray(Genesis(SCREEN(r0 = 4 | latch,r11 = 8,**mode) + SETB(0xA1000B,0xB0 if title[0] == 76 else 0x80) + W(0x46FC,0x2000),name = title))
        rom[26 * 4:26 * 4 + 4] = Long(0xB000);handler = COPYW(0xC00008,RAM) + COUNT(RAM + 2) + COPYB(0xA10005,RAM + 4) + W(0x4E73)
        rom[0xB000:0xB000 + len(handler)] = handler
        with open(os.path.join(work,"g.md"),"wb") as f: f.write(rom)
        with socket.socket() as s: s.bind(("127.0.0.1",0));port = str(s.getsockname()[1])
        p = subprocess.Popen([ PROGRAM,"-storage",work,"-headless","-port2","gun","-start","/g.md","-control",port ],stdout = subprocess.DEVNULL,stderr = subprocess.DEVNULL)
        try:
            time.sleep(0.8)
            link = control.Link("tcp:127.0.0.1:" + port)
            link.Command("GUN","{0:X}".format(at[0]),"{0:X}".format(at[1]),"1");time.sleep(0.2)
            return control.ReadMemory(link,RAM,5)
        finally: p.terminate();p.wait()
    for title,at,want in ((b"OTHER",(100,50),(50,45 + 64)),(b"MENACER 6-GAME CARTRIDGE",(100,50),(50,45 + 82)),(b"T2 ; THE ARCADE GAME",(20,50),(42,9 + 133)),
                          (b"T2 ;  THE ARCADE GAME",(200,50),(42,(90 + 133) - 210)),(b"BODY COUNT",(100,50),(26,45 + 68))):
        for latch in (0,2):
            r = Seen(title,at,latch)
            Same("The Menacer in {0}{1}".format(title.decode()," with them kept" if latch else ""),tuple(r[:2]),want)
    Check("Its trigger, and once a frame",r[4] & 2 != 0 and r[3] > 3,r.hex())
    r = Seen(b"LETHAL ENFORCERS",(100,50),2)
    Check("The Justifier",r[0] == 50 and abs(r[1] - 50) < 4,r.hex())

def SoundZ80(work):
    z = bytes([ 0xF3,0x31,0,0x20,0x3E,0x42,0x32,0,0x10,0x21,0,0x60,0x36,0,0x36,0,0x18,0xFE ])  # di : ld sp,2000 : ld a,42 : ld (1000),a : jr itself
    load = SETW(0xA11100,0x100) + SETW(0xA11200,0x100) + b"".join(SETB(0xA00000 + n,d) for n,d in enumerate(z)) + SETW(0xA11200,0) + WAIT(100) + \
           SETW(0xA11100,0) + SETW(0xA11200,0x100) + WAIT(2000) + SETW(0xA11100,0x100) + WAIT(10) + COPYB(0xA01000,RAM) + COPYW(0xA11100,RAM + 2)
    r = Run(work,Genesis(load),20)
    Same("The Z80 runs what it is given",r.memory[0],0x42)
    Check("and gives up its bus",r.memory[2] & 1 == 0,r.memory[2:4].hex())
    tone = lambda *d : b"".join(SETB(0xC00011,v) for v in d)
    r = Run(work,Genesis(tone(0x9F,0xBF,0xDF,0xFF,0x8E,0x0F,0x90)),120)
    hz,loud = Pitch(r.sound)
    Check("The PSG's 440Hz",abs(hz - 440) < 4 and loud > 500,"{0:.1f}Hz, {1}".format(hz,loud))
    fm = lambda a,d : SETB(0xA04000,a) + W(0x4E71) * 20 + SETB(0xA04001,d) + W(0x4E71) * 20
    voice = SETW(0xA11100,0x100) + SETW(0xA11200,0x100) + WAIT(10) + tone(0x9F,0xBF,0xDF,0xFF) + fm(0x28,0) + fm(0x2B,0) + fm(0x30,1) + fm(0x34,1) + fm(0x38,1) + fm(0x3C,1) + \
            b"".join(fm(a,0x7F) for a in (0x40,0x44,0x48)) + fm(0x4C,0) + b"".join(fm(a + n,d) for a,d in ((0x50,31),(0x60,0),(0x70,0),(0x80,0xF)) for n in (0,4,8,12)) + \
            fm(0xB0,7) + fm(0xB4,0xC0) + fm(0xA4,0x22) + fm(0xA0,0x69) + fm(0x28,0xF0)
    r = Run(work,Genesis(voice),120)
    hz,loud = Pitch(r.sound)
    Check("The YM2612's middle A flat or so",abs(hz - 0x269 * 53693175 / 7 / 144 / 2 ** 20 * 2 ** 3 / 1) < 4 and loud > 500,"{0:.1f}Hz, {1}".format(hz,loud))
    r = Run(work,Genesis(voice + fm(0x28,0) + WAIT(1000)),120)
    Check("and that it stops",Pitch(r.sound)[1] < 50,str(Pitch(r.sound)))

def Saves(work):
    header = b"RA\xF8\x20" + Long(0x200001) + Long(0x203FFF)
    again = COPYB(0x200001,RAM) + SETB(0x200001,0x5A) + SETB(0x200003,0xA5)
    r = Run(work,Genesis(again,extra = header),90,name = "s.md")
    path = os.path.join(work,"s.sav")
    Check("A cartridge's RAM is saved",os.path.exists(path) and b"\x5A" in open(path,"rb").read())
    r = Run(work,None,90,name = "s.md")
    Same("and there the next time",r.memory[0],0x5A)
    big = bytearray(Genesis(SETB(0xA130F9,8) + COPYW(0x200000,RAM) + SETB(0xA130F9,4) + COPYW(0x200000,RAM + 2),size = 0x500000,system = b"SEGA SSF        "))
    big[0x400000:0x400002] = b"\xAB\xCD";big[0x200000:0x200002] = b"\x12\x34"
    r = Run(work,bytes(big),10)
    Same("More than 4M, by its banks",r.memory[:4],W(0xABCD,0x1234))

def Files(work):
    game = Genesis(SETW(RAM,0x1234))
    mixed = b"".join(game[n + 1:n + 0x4000:2] + game[n:n + 0x4000:2] for n in range(0,len(game),0x4000))
    Same(".smd",Word(Run(work,bytes([ 8,3,0 ]) + bytes(5) + b"\xAA\xBB\x06" + bytes(501) + mixed,5,name = "m.smd"),0),0x1234)
    with zipfile.ZipFile(os.path.join(work,"z.zip"),"w",zipfile.ZIP_DEFLATED) as z: z.writestr("read.txt","no");z.writestr("a.bin",game)
    Same(".zip, with a .bin that has to be looked at",Word(Run(work,None,5,name = "z.zip"),0),0x1234)
    for name,cartridge,says in (("a.32x",game,"32X"),("b.md",Genesis(b"",system = b"SEGA 32X        "),"32X"),("c.iso",b"SEGADISCSYSTEM  " + bytes(4000),"CD"),
                                ("d.md",Genesis(b"",system = b"SEGA PICO       "),"Pico"),("e.zip",b"PK\x03\x04nothing","ZIP"),("f.md",b"tiny","nothing in it")):
        r = Run(work,cartridge,5,name = name,ok = False)
        Check("{0} is refused, and says why".format(name),r.code == 1 and says in r.said,"{0} {1}".format(r.code,r.said[-200:]))

# *******************************************************************************************
#
#                             The Master System, and the Game Gear
#
# *******************************************************************************************

class Z:
    @staticmethod
    def OUT(port,*values): return b"".join(bytes([ 0x3E,v,0xD3,port ]) for v in values)
    @staticmethod
    def IN(port,to): return bytes([ 0xDB,port,0x32,to & 255,to >> 8 ])
    @staticmethod
    def SET(a,d): return bytes([ 0x3E,d,0x32,a & 255,a >> 8 ])
    @staticmethod
    def COPY(a,b): return bytes([ 0x3A,a & 255,a >> 8,0x32,b & 255,b >> 8 ])
    @staticmethod
    def COUNT(a): return bytes([ 0x21,a & 255,a >> 8,0x34 ])
    @staticmethod
    def AT(where,kind = 1): return Z.OUT(0xBF,where & 255,where >> 8 | kind << 6)
    @staticmethod
    def REG(n,d): return Z.OUT(0xBF,d,0x80 | n)
    FOREVER = b"\x18\xFE"

def Eight(program,interrupt = b"",pause = b"",banks = 8,header = 0x4C,extra = {}):
    """Its RAM is at C000. Each bank's second half begins with its number."""
    rom = bytearray(banks * 0x4000)
    for n in range(1,banks): rom[n * 0x4000] = n
    for a,d in ((0,b"\xF3\xED\x56\x31\xF0\xDF\xC3\x00\x01"),(0x38,b"\xF5\xE5\xDB\xBF" + interrupt + b"\xE1\xF1\xFB\xED\x4D"),(0x66,b"\xF5\xE5" + pause + b"\xE1\xF1\xED\x45"),
                (0x100,program + Z.FOREVER),(0x7FF0,b"TMR SEGA" + bytes(7) + bytes([ header ])),*extra.items()): rom[a:a + len(d)] = d
    return bytes(rom)

def EightTiles():
    t = bytes(32) + bytes([ 255,0,0,0 ] * 8) + bytes([ 0,255,0,0 ] * 8)
    return Z.AT(0) + Z.OUT(0xBE,*t)
EIGHT = Z.REG(0,4) + Z.REG(1,0x80) + Z.REG(2,0xFF) + Z.REG(5,0xFF) + Z.REG(6,0xFB) + Z.REG(7,0) + Z.REG(8,0) + Z.REG(9,0) + Z.REG(10,255)

def MasterSystem(work):
    run = lambda *a,**k : Run(work,*a,**{ "name":"t.sms",**k })
    draw = EIGHT + EightTiles() + Z.AT(0,3) + Z.OUT(0xBE,0,3,12,48) + Z.AT(0x3800) + Z.OUT(0xBE,1,0,2,0) + Z.AT(0x3F00) + Z.OUT(0xBE,0xD0)
    r = run(Eight(draw + Z.REG(1,0xC0)),10)
    Same("Master System : tiles, and their colours",[ Pixel(r,x,4,256,192) for x in (4,12,20) ],[ "R","G","-" ])
    r = run(Eight(draw + Z.REG(8,8) + Z.REG(1,0xC0)),10)
    Same("Scrolled across",[ Pixel(r,x,4,256,192) for x in (12,20) ],[ "R","G" ])
    r = run(Eight(Z.SET(0xC000,0) + EIGHT + Z.REG(1,0xE0) + b"\xFB",interrupt = Z.COUNT(0xC000)),100)
    Check("An interrupt a frame",99 <= r.memory[0] <= 101,str(r.memory[0]))
    r = run(Eight(Z.SET(0xC000,0) + EIGHT + Z.REG(0,0x14) + Z.REG(10,15) + Z.REG(1,0xC0) + b"\xFB",interrupt = Z.COUNT(0xC000)),19)
    Check("Every sixteenth line",228 <= r.memory[0] <= 240,str(r.memory[0]))
    r = run(Eight(Z.SET(0xFFFF,5) + Z.COPY(0x8000,0xC000) + Z.SET(0xFFFE,3) + Z.COPY(0x4000,0xC001) + Z.COPY(0xE000,0xC002)),5)
    Same("Its banks, and its RAM twice",r.memory[:3],bytes([ 5,3,5 ]))
    r = run(Eight(Z.SET(0xFFFC,8) + Z.COPY(0x8000,0xC000) + Z.SET(0x8000,0x77)),90,name = "s.sms")
    r = run(None,90,name = "s.sms")
    Same("What it saves",r.memory[0],0x77)
    r = run(Eight(Z.SET(0x4000,6) + Z.COPY(0x4000,0xC000),header = 0,extra = { 0x7FE6:b"\x34\x12\xCC\xED",0x7FF0:bytes(16) }),5)
    Same("Codemasters' banks",r.memory[0],6)
    look = EIGHT + Z.REG(1,0xE0) + b"\xFB"
    for keys,want in (("u",0xFE),("d",0xFD),("l",0xFB),("r",0xF7),("b",0xEF),("c",0xDF)):
        r = run(Eight(look,interrupt = Z.IN(0xDC,0xC000)),20,"-press","2:" + keys)
        Same("Its pad's " + { "b":"1","c":"2" }.get(keys,keys),r.memory[0],want)
    hz,loud = Pitch(run(Eight(Z.OUT(0x7F,0x9F,0xBF,0xDF,0xFF,0x8E,0x0F,0x90)),120).sound)
    Check("Its PSG",abs(hz - 440) < 4 and loud > 500,"{0:.1f}Hz, {1}".format(hz,loud))
    fm = Eight(Z.OUT(0xF2,1) + Z.IN(0xF2,0xC000))
    Same("Its FM sound is there",run(fm,5).memory[0] & 7,1)
    Check("and isn't, with -nofm",run(fm,5,"-nofm").memory[0] & 7 != 1)
    gear = Eight(EIGHT + EightTiles() + Z.AT(0,3) + Z.OUT(0xBE,0,0,0xF0,0) + Z.AT(0x3800 + (3 * 32 + 6) * 2) + Z.OUT(0xBE,1,0) + Z.AT(0x3F00) + Z.OUT(0xBE,0xD0) + Z.REG(1,0xC0) + Z.IN(0,0xC000),header = 0x7C)
    r = run(gear,10,name = "t.gg")
    Check("Game Gear : its Start button isn't held",r.memory[0] & 0x80 != 0,hex(r.memory[0]))
    Check("and it draws",len({ r.shot[n:n + 3] for n in range(0,len(r.shot),9) }) > 1)

# *******************************************************************************************
#
#                                   control.py, and the debugger
#
# *******************************************************************************************

def Control(work):
    import control
    count = Genesis(SCREEN(r1 = 0x64) + INTERRUPTS + SETW(RAM + 8,0x4321),vertical = COUNT(RAM) + SETB(0xA10009,0x40) + SETB(0xA10003,0x40) + W(0x4E71) * 4 + COPYB(0xA10003,RAM + 2))
    with open(os.path.join(work,"c.md"),"wb") as f: f.write(count)
    with open(os.path.join(work,"c.sms"),"wb") as f: f.write(Eight(Z.SET(0xC000,0x5C)))
    with socket.socket() as s: s.bind(("127.0.0.1",0));port = str(s.getsockname()[1])
    p = subprocess.Popen([ PROGRAM,"-storage",work,"-headless","-control",port ],stdout = subprocess.DEVNULL,stderr = subprocess.DEVNULL)
    try:
        time.sleep(1.0)
        link = control.Link("tcp:127.0.0.1:" + port)
        key = lambda *codes : (link.Command("KEYS","0",*codes),time.sleep(0.2),link.Command("KEYS","0"),time.sleep(0.2))
        frames = lambda : struct.unpack(">H",control.ReadMemory(link,RAM,2))[0]
        link.Command("CART","/c.md".encode().hex());link.Command("RESUME");time.sleep(0.4)
        Same("Memory, through control.py",control.ReadMemory(link,RAM + 8,2),W(0x4321))
        link.Command("KEYS","0","52");time.sleep(0.2)
        Same("A key",control.ReadMemory(link,RAM + 2,1)[0] & 0x7F,0x7E)
        link.Command("KEYS","0")
        for name,stop,go in (("Scroll Lock","47","47"),("F5","47","3E"),("Escape","47","29")):
            key(stop);a = frames();time.sleep(0.2);b = frames()
            key(go);time.sleep(0.2)
            Check("Scroll Lock stops it, and {0} runs it".format(name),a == b and frames() != b,"{0} {1} {2}".format(a,b,frames()))
        link.Command("CART","/c.sms".encode().hex());time.sleep(0.5)
        Same("Then a Master System's cartridge",control.ReadMemory(link,0xC000,1)[0],0x5C)
        key("47");key("3E")
        link.Command("CART","/c.md".encode().hex());time.sleep(0.5)
        a = frames();time.sleep(0.2)
        Check("and back",frames() != a)
    finally: p.terminate();p.wait()

def Games(where):
    for name in sorted(n for n in glob.glob(os.path.join(glob.escape(where),"*")) if n.lower().endswith((".md",".gen",".smd",".bin",".sms",".sg",".gg",".zip"))):
        with tempfile.TemporaryDirectory() as work:
            shot = os.path.join(work,"shot")
            r = subprocess.run([ PROGRAM,"-storage",work,"-headless","-speed","0","-frames","900","-load",name,"-screenshot",shot ],stdout = subprocess.PIPE,stderr = subprocess.STDOUT)
            data = open(shot,"rb").read()[15:] if r.returncode == 0 and os.path.exists(shot) else b""
            colours = len({ data[i:i + 3] for i in range(0,len(data),9) })
            Check(os.path.basename(name),r.returncode == 0 and colours > 2,"{0} colours {1}".format(colours,r.stdout.decode(errors = "replace")[-100:].strip()))

if __name__ == "__main__":
    os.environ.update(SDL_VIDEODRIVER = "dummy",SDL_AUDIODRIVER = "dummy")
    for part in (Processor,Interrupts,Picture,Moves,Pads,Guns,SoundZ80,Saves,Files,MasterSystem,Control):
        with tempfile.TemporaryDirectory() as work: part(work)
    if len(sys.argv) > 1: Games(sys.argv[1])
    print("{0} wrong".format(wrong))
    sys.exit(wrong != 0)
