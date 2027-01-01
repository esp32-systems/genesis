# Using it

It is two machines. The Genesis has a 68000 at 7.67MHz, a Z80 for its sound, and an FM sound chip. The Master System has a Z80 at 3.58MHz. **The cartridge says which one it is for, and it changes over by itself.** It also runs the Game Gear's cartridges, and those of the SG-1000, which came before the Master System.

## On a PC

```
make -C source/genesis emulator
build/genesis -load game.md
```

It needs a C compiler, CMake and SDL3. `build/genesis --help` lists the options.

| | |
| --- | --- |
| `<file>` | Start this file, from anywhere on the PC. It can be before or after the options |
| `-start <file>` | A cartridge on the storage |
| `-load <file>` | One from anywhere on the PC |
| `-region <r>` | `auto`, `usa`, `europe` or `japan` |
| `-shape <n>` | Pixels : 0 square, 1 as wide as a television's, 2 all the width |
| `-port1 <d>` `-port2 <d>` | What is in the Genesis's sockets : `pad6`, `pad3`, `mouse`, `tap`, `gun` or `none` |
| `-nofm` | The Master System hasn't its FM sound |
| `-turbo` | The Genesis's 68000 up to 4 times faster |
| `-speed <n>` | Times real speed, 1 to 16. 0 is flat out |
| `-press <text>` | Hold pads' buttons, for tests. `--help` has an example |
| `-frames <n>` `-screenshot <file>` `-shots <n>` `-dump <file>` `-samples <file>` | Run for so long, then save the picture (or one every so often), the RAM, or the sound |
| `-storage <dir>` `-headless` `-control [port]` `-debug` | Where the "SD card" is, no window, `control.py`, and start in the debugger |

## Starting a game

A game is a `.md`, `.gen`, `.smd`, `.bin`, `.sms`, `.sg` or `.gg` file, or a `.zip` with one in it : [roms.md](roms.md). On the board's SD card, put them in `/software/genesis`. On a PC, they can be anywhere below the directory that it is started from, which is its "SD card".

If there isn't one in, it shows a list to choose from. After that Ctrl-F11 opens the menu, and "Cartridge" has the same list. A letter goes to the next name that starts with it. The game that was in is there again the next time.

If a game can't be played here, such as one for the 32X or the Sega CD, it says why. The last game stays in.

## The pads

| | Player 1 | Player 2 | A USB gamepad |
| --- | --- | --- | --- |
| Direction | Arrows | I J K L | Its pad, or left stick |
| A, B, C | Z, X, C | F, G, H | The left, bottom and right buttons |
| X, Y, Z | A, S, D | R, T, Y | The left shoulder, the top button, the right shoulder |
| Start | Return | 2 | Menu, or Start |
| Mode | Tab | 3 | View, or Back |

The space bar is B too. "Keys" in the menu changes the two players over, or turns the keys off. The first USB gamepad is player 1, and works as well as the keys.

**On a Master System, button 1 is A, and button 2 is B or C.** Its Pause button was on the console, not the pad : here it is **P**, or Start.

A few old Genesis games don't work with a pad of six buttons. Those that are known are given one of three. For any other, choose "Pad, 3 buttons" for its socket in the menu.

### Other things to plug in

On the Genesis, "Socket 1" and "Socket 2" in the menu have what is in each :

| | |
| --- | --- |
| Pad, 6 buttons | For nearly everything |
| Pad, 3 buttons | The first kind |
| Mouse | Sega's. It is the mouse |
| Adapter for four | Sega's Team Player : with it in socket 1, four gamepads are players 1 to 4 |
| Light gun | The mouse, in socket 2. It is a Justifier for the two Lethal Enforcers games : choose "Gun adjust" in the game first. For others it is a Menacer. If a game doesn't aim properly with it, use a pad |

**The Master System's light gun is always there.** Move the mouse and a cross appears, where it points. Any button is the trigger.

## The emulator's own keys

| | |
| --- | --- |
| Ctrl-F11 | The menu |
| Scroll Lock | The debugger |
| P | The Master System's Pause button |
| Ctrl-Escape | Turn it off and on |
| Ctrl-F12 | Turbo |

## The menu

Arrow keys move and change, and Return chooses. What you choose is kept in `genesis.cfg`, which is in `/software/genesis` on the board.

- **Where it is from** : America's and Japan's show 60 pictures a second, and Europe's 50. "Automatic" is as the cartridge or its name says. Some games refuse to run on the wrong one. It changes when it is next restarted.
- **Pixels** : square, as wide as a television's, or all the display.
- **Keys**, **Volume**, and **Speed**.
- **Genesis : 68000** : "Faster" lets it do up to 4 times as much in each frame, if there is time. Games that slow down with much on the screen then don't. A few go wrong.
- **Master System : FM** : the chip that Japan's had, and others could add. Games that know about it sound very different. It changes when it is next restarted.

## Saving

A cartridge with a battery, or a memory chip, saves in a file beside it, `game.sav` for `game.md`, about a second after the game has saved. Delete it to forget what is in it. With `-load`, it is on the storage.

A game that uses passwords doesn't save.

## The debugger

Scroll Lock stops it, and shows the instructions, registers and memory. Its keys are the same in all of these emulators.

| | |
| --- | --- |
| Scroll Lock | Stop, and run |
| F5 or Escape | Run |
| F7, F8 | One instruction, or over a call |
| F9 | A breakpoint at the address at the top, or none |
| F1 | Turn it off and on |
| F2 | Back to the PC |
| 0 to 9, A to F | Type the address of the instructions. With Shift, of the memory |
| Up, Down | The memory shown, a screenful back or on |
| F3 | Memory that the processor can't see. Again : as it sees it |
| F4, F6 | With F3, the page before, and after |
| F10 | The other processor, on the Genesis : its 68000, or its Z80 |
| Tab | Hold it to see the game |

The Genesis starts at its 68000, and the Master System has only its Z80. Each processor has its own breakpoint, and it stops when either gets to one.

**F3's pages** on the Genesis are the video memory, the colours, how far each column is scrolled, the 68000's RAM and the Z80's. On the Master System they are the video memory, the colours, and then the cartridge, 16K at a time.

Names and addresses are green, and values cyan. Beside the registers are :

| 68000 | |
| --- | --- |
| `F` | The flags : trace, supervisor, the interrupt level, then X N Z V C |
| `CY` | Its cycles since this frame began |
| `LN` | The line that the picture has got to |
| `IRQ` | The interrupt that is wanted |
| `VA` | The video chip's address |
| `ZPC` `ZST` `ZWN` | The Z80's PC, whether it is running, stopped or held at reset, and where its window on the 68000's memory is |

| Z80 | |
| --- | --- |
| `CY` `LN` | As above |
| `WIN` `BUS` | On the Genesis : its window (the first three digits), and whether it is running, stopped or held at reset |
| `BK` `B2` | On the Master System : which 16K of the cartridge is at `0000`, `4000` and `8000` |
| `VDP` `VA` `ST` | Its video chip's first two registers, its address and its status |

## Controlling it from the PC

`source/scripts/control.py` controls the emulator from a PC while it runs : the board, over its USB-C cable, or with `-r` the PC version, if that was started with `-control`. In the Windows and Linux downloads it is beside the emulator, as `control.py`, and needs Python 3. It copies files, starts games, presses buttons, points the gun, takes pictures, reads and changes memory, and measures the speed. [control.md](control.md) has all its commands, as `-h` does.

## The launcher

On a board with the launcher, which keeps several systems in its flash, **Shift-Pause goes to the launcher's menu**, and so does Ctrl-Alt-AltGr with Shift. The machine is stopped at once, as when the board is reset. Without the launcher it does nothing.
