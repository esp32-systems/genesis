#!/usr/bin/env python3
# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      machine.py
#       Purpose :   What belongs to the Genesis and the Master System in control.py.
#       Date :      27th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
#       control.py is the same in every emulator. The settings, and what they do, are at its start.
#
# *******************************************************************************************
# *******************************************************************************************

from control import *

NAME = "the Genesis"
GREETING = "GENESISCONTROL"
ROMS = "genesis"
ROM_DIRECTORY = "/software/genesis"
HAS = "try turbo sound network profile load joy"
REGISTERS = [ "D"+str(n) for n in range(8) ] + [ "A"+str(n) for n in range(8) ] + [ "PC","SR" ]
FLAGS = ("SR","T-S--210---XNZVC")
JOYSTICK = { "up":1,"down":2,"left":4,"right":8,"b":16,"c":32,"a":64,"start":128,"z":256,"y":512,"x":1024,"mode":2048 }
PLAYERS = { "1":"0","2":"1","3":"2","4":"3","5":"4" }
MEMORIES = { "z80":("PEEKZ80","POKEZ80","as the Z80 sees it"),"vram":("PEEKVRAM",None,"the video chip's memory"),
             "cram":("PEEKCRAM",None,"its colours") }
START_DIRECTORY = "/software/genesis"
REGIONS = [ "auto","usa","europe","japan" ]
DEVICES = [ "pad6","pad3","mouse","tap","gun","none" ]
MACHINES = [ "Genesis","Master System","Game Gear" ]
Z80 = [ "AF","BC","DE","HL","IX","IY","SP","PC","AF'","BC'","DE'","HL'","I","R","IM" ]

@Command("cart [name | -]","what cartridge is in, and what it is for, or change it","media",(0,1))
def Cart(link,storage,words,args):
    machine,name = (link.Command("CART",*[ Given(w) for w in words ],timeout = 60) + " ").split(" ")[:2]
    ShowIn("cartridge",Text(name) + ", " + MACHINES[int(machine,16)] if name else "")

@Command("start <file>","put in a cartridge that is on the storage, and start it","media",(1,1))
def Start(link,storage,words,args):
    link.Command("CART",Name(words[0]),timeout = 60)

@Command("reset","turn it off and on",words = (0,0))
def Reset(link,storage,words,args):
    link.Command("RESET")

@Command("region [auto | usa | europe | japan]","show or set where it is from (auto : as the cartridge says), and restart",words = (0,1))
def Region(link,storage,words,args):
    if words and words[0].lower() not in REGIONS: raise ControlError("usage : region [auto | usa | europe | japan]")
    wanted,name = link.Command("REGION",*[ str(REGIONS.index(w.lower())) for w in words ]).split(" ",1)
    print(name + (", as the cartridge says" if REGIONS[int(wanted,16)] == "auto" else ""))

@Command("socket <1 | 2> [pad6 | pad3 | mouse | tap | gun | none]","what is in the Genesis's socket, or change it","input",(1,2))
def Socket(link,storage,words,args):
    if words[0] not in ("1","2") or (len(words) > 1 and words[1] not in DEVICES): raise ControlError("usage : socket <1 | 2> [" + " | ".join(DEVICES) + "]")
    print(link.Command("PORT",str(int(words[0]) - 1),*[ str(DEVICES.index(w)) for w in words[1:] ]).split(" ",1)[1])

@Command("pausebutton","press the Master System's Pause button","input",(0,0))
def PauseButton(link,storage,words,args):
    link.Command("PAUSEBUTTON")

@Command("gun <across> <down> [pull]","point the light gun at a pixel, and pull its trigger","input",(2,3))
def Gun(link,storage,words,args):
    at = [ "{0:X}".format(int(w)) for w in words[:2] ]
    link.Command("GUN",*at,"1" if len(words) > 2 else "0")
    if len(words) > 2:
        time.sleep(0.15)
        link.Command("GUN",*at,"0")

@Command("regs [reg=value ...]","show the registers, or change them (the 68000's, or the Master System's Z80)","memory",(0,MANY))
def Registers(link,storage,words,args):
    SetRegisters(link,words)
    values = link.Command("REGS").split()
    if len(values) == len(REGISTERS): ShowRegisters(link,values)
    else: print(" ".join(n + "=" + v for n,v in zip(Z80,values)))

@Command("regsz80","show the Z80's registers","memory",(0,0))
def RegistersZ80(link,storage,words,args):
    print(" ".join(n + "=" + v for n,v in zip(Z80,link.Command("REGSZ80").split())))
