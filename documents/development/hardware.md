# The hardware

| | Genesis | Master System |
| --- | --- | --- |
| The crystal | 53.693175MHz, or 53.203424MHz on PAL | A fifth of it, 10.738635MHz |
| Processor | 68000, 7.67MHz. Z80, 3.58MHz | Z80, 3.58MHz |
| RAM | 64K, and the Z80's 8K | 8K |
| Video memory | 64K, 64 colours of 512 | 16K, 32 colours of 64 |
| Picture | 320 or 256 across, 224 down (240 on PAL) | 256 across, 192 down (224 and 240 on later ones) |
| Sound | YM2612, 6 channels of FM. SN76489 | SN76489. YM2413 in Japan |
| Lines | 262, or 313 on PAL | The same |

## What the 68000 sees

| | |
| --- | --- |
| `000000` | The cartridge, 4M. `A130F1` turns its RAM on, and `A130F3` to `A130FF` choose its 512Ks if it has more |
| `A00000` | The Z80's memory, if it has been stopped |
| `A10001` | Which console it is. `A10003` to `A1000D` are the pads |
| `A11100` `A11200` | Stop the Z80, and reset it |
| `C00000` | The picture chip : data, `C00004` control, `C00008` counters, and `C00011` the PSG |
| `FF0000` | RAM, and again from `E00000` |

## What the Z80 sees, on the Genesis

`0000` its RAM, `4000` the YM2612, `6000` its window's address (a bit at a time), `7F11` the PSG, and `8000` its window : 32K of what the 68000 sees.

The Master System's map is at the top of `sms_memory.c`.
