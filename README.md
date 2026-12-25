# Quake Engine for Sega Saturn

A port of id Software's Quake engine to the Sega Saturn. The engine core is id's own code. The software renderer is replaced by a new one that draws with the Saturn's VDP1.

The goal is the engine, not the game: it is the base for an original first person survival horror game.

This repo has no Quake game data in it. You need your own copy.

## Where it stands (December 24, 2026)

- Playable in the Kronos emulator: Quake's Start map, skill select, and through the slipgate into E1M1. **Not tested on a real Saturn yet.**
- 704x480 screen with a letterboxed 704x360 picture
- Textured walls with 16 levels of light, moving doors and lifts
- Player movement, collision, triggers, teleporters and level changes, all from id's own code
- About 30 pictures per second; game logic runs 15 times per second
- Needs the 4 MB RAM cartridge

Not done yet: monsters, items, weapons and torches are not drawn (monsters are left out for now), colored light, transparency, sound.

## Build

You need [Jo Engine](https://www.jo-engine.org/) 2026.13 and a `pak0.pak` from Quake (the shareware one works).

1. Copy the `saturn` folder into Jo Engine's `Projects` folder.
2. Copy your `pak0.pak` into `saturn/cd` and name it `PAK0.PAK`.
3. Prepare the maps' textures (needs Python 3 and numpy):

   ```
   python tools/satmap/make_satmap.py PAK0.PAK maps/start.bsp START.SAT
   python tools/satmap/make_satmap.py PAK0.PAK maps/e1m1.bsp E1M1.SAT
   python tools/satmap/make_satmap.py PAK0.PAK maps/e1m2.bsp E1M2.SAT
   ```

   Put the `.SAT` files in `saturn/cd` too. A map without one is drawn in flat colors.
4. Run `compile.bat`. `compile_log.bat` does the same and saves the messages in `build_log.txt`.
5. Run `run_with_kronos.bat` and press F1. In Kronos, set the cartridge to 32 Mbit DRAM.

## Controls

| Pad | |
|---|---|
| D-pad | Turn and walk |
| L / R | Sidestep |
| B / C | Jump |
| A | Fire (the weapon is not drawn yet) |
| X / Z | Look up / down |
| Start | Textures on / off |

Hold L and R together for 2 seconds, then let go: the speed test runs.

## Folders

| Folder | What is in it |
|---|---|
| `saturn` | The Saturn project. `main.c` is the hardware side, `q` is id's engine core plus the new `sat_*` files. |
| `engine` | The same core as a PC program with no picture, for testing |
| `testdata` | An original test room and script for the PC build |
| `tools` | `satmap` prepares textures; `compare_runs.py` compares two test runs |
| `docs` | Older notes |

`CHANGES.txt` lists every change made to id's files.

## License

GNU General Public License, version 2 or later. See `LICENSE`.

The Quake engine source is copyright id Software, released under the GPL. Jo Engine is by Johannes Fetz, under a BSD license; it is not included, apart from the small project template files in `saturn` (`.bat` files and `cd/*.TXT`). Quake is a trademark of its owner. This project is not affiliated with or endorsed by id Software or Sega.
