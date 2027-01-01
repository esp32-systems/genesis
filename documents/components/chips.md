# The processors, picture and sound

## The 68000 : `cpu68k`

From `atariste`. `CPUSetIRQLate(level)` is new : the interrupt is taken after one more instruction, at the level that was wanted then. The picture chip needs it, as a game that turns its interrupt on with a write gets to do the next instruction first. Its tests are in `source/shared/parts/68000/test`.

## The Z80 : `z80`

From the other emulators, with its map of memory in 8K pieces, `z80map`. Its debugger's files have `z80_` in front of their names, as the 68000's has files of the same names.

## The picture : `segavdp`

| | |
| --- | --- |
| `vdp_ports.c` | What the processors see : registers, memory, DMA, status, counters, interrupts |
| `vdp_draw.c` | Drawing the Genesis's lines, from the ring of commands |
| `vdp_draw4.c` | The Master System's, in its mode 4 |
| `vdp_sms.c` | What the Master System's Z80 sees |

Four pixels are done at once, as the bytes of a word. A word of 0 is all transparent, and most tiles are found to be that or to have the plane below hidden with one test. How it works is at the top of `vdp_draw.c`.

## Sound

| | |
| --- | --- |
| `ym2612` | The Genesis's FM. `ym2612_timers.c` is the half that the processors read, on core 0 |
| `sn76489` | The tone and noise chip that both have |
| `ym2413` | The Master System's FM. From `msx-turbor` |

A channel that is silent isn't worked out, and everything for a note is worked out when it is written.

## Things that need care

- **When the frame's interrupt comes.** The status shows it 200 clocks before the 68000 gets it. Ex-Mutants, Tyrants and Pac-Man 2 look for that. On the Master System a game that waits for the status with interrupts on (Zool, Sega Chess) has to be able to see it first.
- **Acknowledging an interrupt** clears the highest one that is wanted and on, not the one that the 68000 took. Fatal Rewind needs it.
- **What isn't there reads as the word that the 68000 has fetched already**, not as FF or 0. Double Dragon, Super Offroad, Shadow of the Beast and Time Killers look at bits that nothing drives.
- **The line counter** is counted down on line 0 too : Lemmings 2.
- **The table for scrolling lines** can be at any 1K. Only the sprites' has to be at every other one, 40 tiles across. Hard Drivin' has it there.
- **Sprites' heights and places are kept** in the chip as they are written, so moving the table doesn't change them : Castlevania Bloodlines.
- **The height can change in the middle of a frame** : 777 Casino.
