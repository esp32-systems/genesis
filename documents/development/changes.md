# Changes

## 1st January 2027 : version 1.4

- **Ctrl-F11 opens the menu**, and closes it. It was Print Screen, which Windows and Linux use for a picture of the screen. Print Screen is now an ordinary key.
- **The Windows and Linux downloads have `control.py`**, which works the emulator from a script or the command line. It needs Python 3. `control.md` has its commands.
- `install.md` explains the launcher, which keeps several emulators on the board.

## 1st January 2027 : version 1.3

- **On the SD card, everything but the ROMs is in `/software/genesis`**, which was `/genesis`. Move yours, or it won't find them. That is the games, the disks, and the settings. The ROMs stay in `/systems/roms/genesis`.
- **On the PC, a file is started by its name by itself**, as the last thing on the line. `-start` is for one on the storage. `usage.md` has them.
- The parts that the emulators have in common are in one place, https://github.com/esp32-systems/components, as `source/shared`. Nothing is different to use. A `git clone` needs `--recurse-submodules`, or the first `make` fetches it.

## 29th December 2026 : version 1.2

- **A quick tap of Scroll Lock always stops it for the debugger**, and quick taps of the debugger's own keys work too. One that was let go before the debugger looked was missed.
- **Games on the SD card are looked for in `/genesis`**, not `/roms/genesis`. Move yours, or it won't find them.
- **The Menacer light gun is seen as late as its games expect** : Terminator 2, Body Count, the six games that came with it, and others. It is set by what another emulator does, and hasn't been tried in a game.
- **Fewer pictures are missed on the board in busy parts.** One that took a little too long to draw lost the whole of the next. Its last 96 lines can now be late. It hasn't been measured on the board.
- **The network code follows a page that has moved on the PC too**, as it does on the board. Nothing here opens pages yet.
- **The lists of files show everything.** What can't be used here is grey, after the rest.

## 28th December 2026 : version 1.1

- **Shift-Pause goes to the launcher's menu**, and so does Ctrl-Alt-AltGr with Shift, on a board that has the launcher.
- **The debugger shows memory as separate bytes**, not run together.

## 27th December 2026 : version 1.0

- **The first version** : the Genesis, Master System, Game Gear and SG-1000, with pads, the mouse, the light gun, what cartridges save, a menu, and a debugger for each processor.
- It has been on the board. Put right after that : changing the cartridge, the road in OutRun and Super Hang-On, Sonic 2 for two, and the sound of Thunder Force IV.
