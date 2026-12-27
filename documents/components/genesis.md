# The machines, and their cartridges

| | |
| --- | --- |
| `gen_machine.c` | A frame of either machine, resets, and what the debuggers show |
| `gen_run.c` | Frames at the right speed, in step with the display if it can be |
| `gen_memory.c` | What the 68000 sees |
| `gen_z80.c` | The Z80, which is the Genesis's second processor and the Master System's only one |
| `sms_memory.c` | What the Master System's Z80 sees, its ports, and its cartridges' banks |
| `gen_cart.c` | Files : which machine, where it is from, its banks, and what can't be played |
| `gen_save.c` | RAM with a battery, and EEPROMs |
| `gen_pads.c` | Pads, the mouse, the adapter for four, and the light guns |
| `gen_video.c` | From the picture chip's commands to the display |
| `gen_sound.c` | From writes to the sound chips to samples |

## Time

It is counted in the crystal's clocks, 53.69MHz, in 32 bits that go round. The 68000's cycle is 7 of them, the Z80's 15, and a line 3420. `mch.time` is now.

The 68000 runs a line at a time, and the Z80 is brought up to it (`SZ80Run()`) when either touches something of the other's, or at the end of the line. So neither waits for the other in step, and most of the time there is one loop running.

## The two cores

Core 0 has the processors, and the half of the picture chip that they see. That half writes commands in a ring : words for the video memory, registers, and "draw line n". Core 1 has its own copy of the memory and draws from the ring (`segavdp`), and the sound is a task there too, with its own queue. Nothing that is drawn is waited for, except what the processors can read : the status, the counters, and whether sprites have met.

The PC does all of it at once, in the same order. **So a fault in the rings only shows on the board.**

## Cartridges that need something

These are found by their number (`cart.serial`) or by CRC-32, in tables in `gen_cart.c`, `gen_save.c` and `gen_pads.c` :

- Which EEPROM a cartridge has, and on which wires.
- Games that go wrong with a pad of six buttons.
- Two Korean games whose banks are at `A000`, though they have Sega's header.
- One game for PAL that doesn't say so, and two that ask for FM sound but have no music for it.
