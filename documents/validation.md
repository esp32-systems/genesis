# What it was checked with

Most of it on the **PC**, on 27th December 2026. Its owner has also played games on the **board**, and was satisfied : what was measured there is under "Speed".

## Its own tests

`source/tests/genesis/run.py` : all pass. The 68000 passes the SingleStepTests' 821967 (three of which are known to be wrong, and are missed out), and 50000 random programs against Musashi without a difference that matters.

## Games

Each was run for 2700 frames, 45 seconds, with buttons pressed, and three pictures of each were looked at.

| | Genesis | Master System and SG-1000 |
| --- | --- | --- |
| Files | 947 | 370 |
| Refused, with a reason : 32X games, Virtua Racing, and a `.zip` with nothing in it | 20 | |
| Not games : consoles' own programs, copiers, a cheat cartridge | 2 | 5 |
| Damaged, or changed by somebody so that they don't run | 30 | |
| Pirates that look for a chip that isn't here | 3 | |
| **Run, and look right** | **892** | **365** |
| Crashes | none | none |

"Damaged" is 20 whose names say so (`[b1]`), 3 that were changed, 6 whose own checksum is wrong, and Hybrid Front, much of which is blank.

Forty five seconds isn't a whole game. A fault later on wouldn't have been seen.

## Sound

The loudness of all of them was measured. Every one that runs makes sound, but for a few unfinished ones and those that were waiting for something, and none goes over the top. The pitch of each chip is checked by the tests. 55 Master System games sound different with the FM chip.

## Pads and guns

| | |
| --- | --- |
| Three and six buttons | By the tests |
| The Master System's light gun | Gangster Town's name typed by shooting letters, and the marks in Shooting Gallery. Wanted, Rescue Mission, Operation Wolf and Spacegun take it |
| The Justifier | Lethal Enforcers' own aiming test : it marks where it is pointed |
| The Menacer | In version 1.0 Terminator 2 saw it, but was wrong across. Since it was changed, only by the tests |
| The mouse, and the adapter for four | Not tried in a game |

## The Game Gear

Only a program of ours, as there were no games.

## Speed

On the board, 27th December 2026 :

| | Speed | Pictures drawn a second | Core 0 | Core 1, drawing |
| --- | --- | --- | --- | --- |
| Sonic 2 | Full | 60, and 42 to 56 in busy parts | 23 to 35% | 22 to 51% |
| Thunder Force IV | Full | 60 | 29% | 75% |
| OutRun, Sonic, Streets of Rage 2 | Full | 60 | | |

The other games weren't timed there.
