# Quake Engine for Sega Saturn

A port of id Software's [Quake engine](https://github.com/id-Software/Quake) to the Sega Saturn. The engine core is id's own code. The software renderer is replaced by a new one that draws with the Saturn's VDP1.

It runs on top of [Jo Engine](https://www.jo-engine.org/), which starts the Saturn, sets the screen mode, passes the drawing list to the VDP1 (using the second SH-2), reads the controller and the CD, and prints text. Jo Engine's own 3D and audio parts are not used: the renderer and the sound driver were written for this port.

This is version 1.0, a playable proof of concept. It is kept as it is, for others to study and build on; only fixes are added here.

This repo has no Quake game data in it. You need your own copy.

## Where it stands (December 26, 2026)

- All nine maps of the Quake shareware episode load and run in the Kronos emulator, with monsters, weapons, items, status bar and sound effects. **Not tested on a real Saturn yet.**
- Full 704x480 picture
- Textured walls with 16 levels of light, moving doors and lifts
- Monster behavior, combat, triggers and level changes all come from id's own code
- The goal is a steady 30 pictures per second. Now: 20 to 30 depending on the place, about 23 on average in a full run through E1M1. When pictures are late, the game slows down with them.
- Needs the 4 MB RAM cartridge

Not done yet: music, Quake's menus and saving, moving sky and liquids, colored light, transparency, and real use of the second SH-2. The boss fight has not been played through.

## Build

You need [Jo Engine](https://www.jo-engine.org/) 2026.13 and a `pak0.pak` from Quake (the shareware one works).

1. Copy the `saturn` folder into Jo Engine's `Projects` folder.
2. Copy your `pak0.pak` into `saturn/cd` and name it `PAK0.PAK`.
3. Prepare the game data (needs Python 3 and numpy). From the main folder of this repo:

   ```
   python tools/satmap/make_satmap.py PAK0.PAK maps/start.bsp START.SAT
   python tools/satmap/make_satmap.py PAK0.PAK maps/e1m1.bsp E1M1.SAT
   python tools/satmap/make_models.py PAK0.PAK MODELS.DAT
   python tools/satmap/make_sounds.py PAK0.PAK SOUNDS.DAT
   ```

   Do the same for `e1m2` to `e1m8`. Put all the `.SAT` and `.DAT` files in `saturn/cd` too. A map without a `.SAT` file is drawn in flat colors.
4. Run `compile.bat`. `compile_log.bat` does the same and saves the messages in `build_log.txt`.
5. Run `run_with_kronos.bat` and press F1. In Kronos, set the cartridge to 32 Mbit DRAM.

## Controls

| Pad | |
|---|---|
| D-pad | Turn and walk |
| L / R | Sidestep |
| B / C | Jump |
| A | Fire |
| Y | Next weapon |
| X / Z | Look up / down |
| Start | Pause |

In the pause: X shows or hides the speed numbers, Y goes to the next level, A runs the speed test.

## Switches

At the top of `saturn/main.c`, for making pictures and videos. All are 0 in the normal game.

| Switch | |
|---|---|
| `DEMO` | The game plays E1M1 by itself |
| `PHOTO` | The game poses for screenshots, 20 seconds each |
| `DIAG` | Shows whether the VDP1 finishes drawing in time |

## Folders

| Folder | What is in it |
|---|---|
| `saturn` | The Saturn project. `main.c` is the hardware side, `q` is id's engine core plus the new `sat_*` files. |
| `engine` | The same core as a PC program with no picture, for testing |
| `testdata` | An original test room and script for the PC build |
| `tools` | `satmap` prepares textures, models and sounds; `compare_runs.py` compares two test runs |
| `docs` | Older notes |

`CHANGES.txt` lists every change made to id's files.

## License

GNU General Public License, version 2 or later. See `LICENSE`.

The Quake engine source is copyright id Software, released under the GPL. Jo Engine is by Johannes Fetz, under a BSD license; it is not included, apart from the small project template files in `saturn` (`.bat` files and `cd/*.TXT`). Quake is a trademark of its owner. This project is not affiliated with or endorsed by id Software or Sega.
