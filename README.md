# Quake Engine for Sega Saturn

A port of id Software's [Quake engine](https://github.com/id-Software/Quake) to the Sega Saturn. The engine core is id's own code. The software renderer is replaced by a new one that draws with the Saturn's VDP1.

It runs on top of [Jo Engine](https://www.jo-engine.org/), which starts the Saturn, sets the screen mode, passes the drawing list to the VDP1, reads the controller and the CD, and prints text. Jo Engine's own 3D and audio parts are not used: the renderer and the sound driver were written for this port.

This is version 1.0, a playable proof of concept. It is kept as it is, for others to study and build on; only fixes are added here.

This repo has no Quake game data in it. You need your own copy.

## Where it stands (January 2, 2027)

- **Runs on a real Saturn** from a burned CD-R, with an Action Replay 4M Plus (Pseudo Saturn Kai). The first build that did ran at about 10 pictures per second there. The version here is much faster in tests, but has not been measured on the console yet.
- All nine maps of the Quake shareware episode load and run, with monsters, weapons, items, status bar and sound effects.
- Textured walls with 16 levels of light, moving doors and lifts
- Monster behavior, combat, triggers and level changes all come from id's own code
- Three picture modes: 704x240 (the default), 352x240 and 704x480. In 704x480 busy rooms still lose pieces.
- Both SH-2s share the work: one does the geometry while the other runs the game, and then they finish the picture together.
- The game runs by the clock, so it does not slow down when pictures are late.
- Needs the 4 MB RAM cartridge

Speed in Mednafen at 704x240, in pictures per second. The goal is a steady 30.

| Place | |
|---|---|
| Start, first room | 27 |
| E1M1, at the start | 30 |
| E1M1, walking | 29 |
| E1M1, in a fight | 12 to 14 |
| E1M2, monsters awake | 12 |

Not done yet: full speed in fights, music, Quake's menus and saving, moving sky and liquids, colored light, and transparency. The boss fight has not been played through.

## Build

You need [Jo Engine](https://www.jo-engine.org/) 2026.13 and a `pak0.pak` from Quake (the shareware one works).

1. Copy the `saturn` folder into Jo Engine's `Projects` folder.
2. From Jo Engine's main folder (the one with `jo_engine` in it), apply our two small changes to it:

   ```
   git apply Projects/saturn/jo_engine.patch
   ```

   One makes loading safe on a real disc drive, the other saves drawing time. The game does not build without them.
3. Copy your `pak0.pak` into `saturn/cd` and name it `PAK0.PAK`.
4. Prepare the game data (needs Python 3 and numpy). From the main folder of this repo:

   ```
   python tools/satmap/make_satmap.py PAK0.PAK maps/start.bsp START.SAT
   python tools/satmap/make_satmap.py PAK0.PAK maps/e1m1.bsp E1M1.SAT
   python tools/satmap/make_models.py PAK0.PAK MODELS.DAT
   python tools/satmap/make_sounds.py PAK0.PAK SOUNDS.DAT
   ```

   Do the same for `e1m2` to `e1m8`. Put all the `.SAT` and `.DAT` files in `saturn/cd` too. A map without a `.SAT` file is drawn in flat colors.
5. For a real disc, put everything a map loads in one file. The game works without this, but loads slowly:

   ```
   python tools/satmap/make_loads.py saturn/cd
   ```

   This needs the `pak0.pak` of shareware version 1.01 and all nine maps prepared. Use the `saturn/cd` folder you build from.
6. Run `compile.bat`. `compile_log.bat` does the same and saves the messages in `build_log.txt`.
7. Run `run_with_kronos.bat` and press F1. In Kronos, set the cartridge to 32 Mbit DRAM. For a real Saturn, burn `game.cue` to a CD-R.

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

In the pause: L and R change the picture mode, Up and Down the brightness, X shows or hides the speed numbers, Y goes to the next level, A runs the speed test.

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
| `tools` | `satmap` prepares textures, models, sounds and the files for a real disc; `compare_runs.py` compares two test runs |
| `docs` | Older notes |

`CHANGES.txt` lists every change made to id's files.

## License

GNU General Public License, version 2 or later. See `LICENSE`.

The Quake engine source is copyright id Software, released under the GPL. Jo Engine is by Johannes Fetz, under a BSD license; it is not included, apart from the small project template files in `saturn` (`.bat` files and `cd/*.TXT`) and the lines around our changes in `jo_engine.patch`. Quake is a trademark of its owner. This project is not affiliated with or endorsed by id Software or Sega.
