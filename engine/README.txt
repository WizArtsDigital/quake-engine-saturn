Quake Engine - Sega Saturn port
PC test build

What this is
  The Quake engine core, taken from id Software's GPL source release
  (WinQuake), set up to build as a headless PC program: no video, no
  sound, no input. It runs inside the memory budget the Saturn will have.

Layout
  src/    id's engine files that only this PC build uses. The core files are
          shared with the Saturn build: ../saturn/q. Edited files are
          listed in ../CHANGES.txt.
  tests/  our own test programs.
  host/   our PC system layer (sys_host.c). The Saturn build has
          its own, ../saturn/q/sat_sys.c.
  build/  compiler output. Safe to delete.

Build
  make                 builds build/quake_host
  make clean           removes build output
  make HEAP=4718592    sets the engine heap in bytes (default is 4.5 MB)

  Needs gcc and make.
  Windows: MSYS2 or WSL.  Mac: Xcode command line tools.

Run
  Run it from the testdata folder, so it finds testdata/game:
    cd ../testdata
    ../engine/build/quake_host -frames 120
  Runs 120 game steps (five seconds at 24 fps) and exits.

Checking fixed point against float
  Float reference build:
    make clean
    make CC="gcc -DSATURN_FLOAT_COLLISION -DSATURN_FLOAT_PHYSICS"
  Compare build, runs both collision versions on every trace and reports
  the gap:
    make clean
    make CC="gcc -DSATURN_TRACE_COMPARE"
  Whole-run comparison, number by number:
    run each build with -frames 120 -dump, save the output to a file,
    then  python ../tools/compare_runs.py float.txt fixed.txt
  Conversion test, 100 million values:
    gcc -O2 -I../saturn/q tests/test_fixed.c -o build/test_fixed -lm
    build/test_fixed

Status, 2026-12-24
  Compiles clean with gcc 13 on PC and with sh-elf-gcc 16.2 for the SH-2.
  Starts up inside a 4.5 MB heap. Also passes with 3 MB and 2.1 MB.
  Loads an original test room, runs an original test script, and runs
  physics for 120 frames.

  Fixed-point conversion, step 1: collision against the level.
    SV_RecursiveHullCheck and SV_HullPointContents run in fixed point.
    20,116 traces compared against the float version: no trace gave a
    different answer about what was hit. Largest gap in where a trace
    stopped: 0.0025 units. Zero floating-point calls on the SH-2.

  Fixed-point conversion, step 2: physics.
    Gravity, falling, bouncing and sliding now calculate in fixed point:
    SV_CheckVelocity, ClipVelocity, SV_FlyMove, SV_AddGravity,
    SV_Physics_Toss, SV_Physics_Step.
    Checked against the float build over 120 frames with a crate, two
    bouncing balls and three sliders: 28 of 29 output lines identical,
    the other differs by 0.001 units.

    Not converted yet: moving level parts (doors, lifts), player walking,
    water. The test has no player or door to check them against.

  Fixed-point conversion, step 3: the border between float and fixed.
    Entity fields are still stored as floats, because the script
    interpreter works in floats. The converted routines used to cross
    that border with float math. They now read and write the bits of the
    float directly (../saturn/q/fixed.h), which is integer work on the SH-2.
    Checked against ordinary float math on 100 million values with no
    differences (tests/test_fixed.c).

    Float calls on the SH-2 in the converted routines:
      physics    51 originally, 42 after step 2, 1 now
      collision  0
    The 1 is a fallback for a spinning object whose angle has passed
    16,384 degrees, which takes close to a minute of continuous spinning.
    Across the whole game-side core: 673 at the first Saturn compile,
    600 now.

Known limits of this build
  It is a 64-bit PC build. Pointers are 8 bytes here and 4 bytes on the
  Saturn, so memory use measured here reads higher than the real thing.
  Collision and the core physics calculate in fixed point. Entity fields,
  the script interpreter and the rest of the math are still floating point.
  The software renderer is still compiled in, unused. The
  Saturn build uses the VDP1 renderer instead.

License
  GNU General Public License. See ../LICENSE.
  Code adapted from the SlaveDriver engine, if any is added later, moves
  the combined engine to GPL version 3.
