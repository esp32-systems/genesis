# Where it has got to

For whoever picks this up. Read it first, then `plans.md`.

**It works on the PC and the board**, at full speed in the games that were timed. `../validation.md` has what became of 1317 files of games.

## The rules

- `/aux/systems/common/reference.md` is how everything is done here.
- **It is always called the Genesis**, not the Mega Drive (the owner).
- **The board isn't yours.** The owner has to say, each time.
- **No games are in the repository, nor pictures of them.** The owner's are for testing only.
- Other emulators may be run to compare with. Their source isn't copied.

## Things that would catch you out

- Times are 32 bits, and wrap every 80 seconds. What keeps one has to be set again when the cartridge is changed (`VDPReset()`), or the next may wait for a long time.
- The sound's task goes before the picture's on core 1, or it breaks up in Thunder Force IV.
- The picture and the sound have tasks of their own on the board, and none on the PC. A fault in the queues between them only shows on the board.
- Many of the owner's files are damaged. Before looking for a fault, see if the cartridge's own checksum (`18E` in it) is right, and if there is another copy.
- The Z80 debugger's files are `z80_debugger.c` and so on here, and `debugger.c` in the other emulators : the board's build can't have two files of the same name, and the 68000's are here too.
- The board's fast RAM is nearly full of code (`KEEPINRAM`). If linking says "discards section", take something out of it.
- `-press` : `b` and `c` are the Master System's 1 and 2, and `s` its Pause.
- The Master System's RAM isn't empty when it is turned on : its first byte is `AB`, as the console leaves it, and a game or two looks.
