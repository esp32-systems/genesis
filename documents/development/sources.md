# Sources

| Source | |
| --- | --- |
| Sega's Genesis software manual, and its technical bulletins | The machine, the picture chip, DMA, pads and the mouse |
| Yamaha's YM2608 and YM2413 application manuals | FM sound. The YM2612's is the same as the first |
| smspower.org | The Master System : its picture chip, banks, FM sound, pads and light gun |
| What Nemesis and others have measured | The FM chip's envelopes, and when things happen in the picture chip |
| Genesis Plus GX (github.com/ekeeke/Genesis-Plus-GX, `loadrom.c` and `lightgun.c`, 28th December 2026) | How late each game expects the Menacer to be. Only the numbers |
| The games themselves | Which few need something odd : `../components/chips.md` |

## Code from the owner's other projects

| | |
| --- | --- |
| The other emulators | Everything that isn't here |
| `atariste` | `cpu68k` |
| `msx-turbor` | `ym2413` |
| `neo6502` | The debugger's screen |

`segavdp`, `sn76489`, `ym2612` and `genesis` are new.

## Code by others

| | |
| --- | --- |
| `display/src/lt8912b.c`, `esp_lcd_lt8912b.h` | Espressif's HDMI bridge driver, Apache 2.0 |
| `common/src/font.c` | From the Neo6502 firmware, MIT |
| `storage/src/usbkey.c` | By Veselin Sladkov and the owner. It has no licence notice |
| TinyUSB, ESP-IDF, esp_codec_dev | Downloaded when building |

**The licence is MIT** (`LICENSE`), with the parts by others in `NOTICE`.
