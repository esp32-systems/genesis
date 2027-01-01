# The tests

`python3 source/tests/genesis/run.py` needs `build/genesis`, and nothing else. It takes 15 seconds, and GitHub runs it too. Its cartridges are made in it, by a small function for each instruction or two. It checks :

- The 68000 : a few instructions, and that its memory is where it should be.
- Interrupts, the length of a frame, the line counter, and where the console says that it is from.
- The Genesis's picture : both sizes, PAL's height, planes, scrolling by the line and by the column, the window, sprites and priority.
- DMA of each kind, and reading the video memory.
- Every button, on pads of three and six.
- The Z80 beside the 68000, and the pitch of the PSG and the YM2612.
- Saving, more than 4M, `.smd`, `.zip`, and that the 32X's, CD's and Pico's are refused with a reason.
- The Master System's picture, interrupts, banks, saving, pad, PSG and FM sound, and a Game Gear program.
- `control.py`, stopping and running with the debugger's keys, and going from one machine to the other.

With a directory, it then runs each cartridge there, and checks that it draws something.

## The 68000

`source/shared/parts/68000/test` has `make test` (each instruction, against the SingleStepTests, which it downloads) and `make random` (against Musashi). They are for changes to `cpu68k`.

## Games

Look at pictures. A shot every 900 frames, with buttons pressed in between, finds nearly everything :

```
build/genesis -headless -speed 0 -frames 2700 -shots 900 -load game.md -press "200:s 210:- 440:a 450:- 1550:rb" -screenshot 1.ppm
```
