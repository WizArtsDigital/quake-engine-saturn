Test data for the headless engine build

Everything here is original to this project. None of id Software's game
data is used.

Layout
  game/                what the engine loads
    progs.dat          compiled test script
    maps/testroom.bsp  compiled test room
    gfx.wad            empty graphics file (the engine insists one exists)
    quake.rc           startup commands: turn on messages, load the room
  src/qc/              test script source (QuakeC)
    defs.qc            the engine's script interface. Order is fixed.
    test.qc            the test itself
    progs.src          file list for the script compiler
  src/maps/
    testroom.map       the test room: box, ramp, crate, balls, sliders
    textures.wad       three plain test textures
  src/make_assets.py   builds textures.wad and gfx.wad

What is in the room
  A sealed box 512 x 512 x 192 units, with a ramp. The ramp's slope is the
  one surface that is not axis-aligned.
  A crate dropped from mid-air.
  Two balls thrown across the room: one a single point, one a small box.
  Three sliders, which move the way airborne monsters do: one flies into a
  wall, one into a corner, one drops onto the slope.

What the test proves
  The script interpreter runs, entities spawn from the map, and physics
  collides with the level geometry at every angle: falling, bouncing,
  sliding along one surface and sliding along the crease between two.

Expected output (run with -frames 120)
  crate spawned at ' 64.0  64.0  96.0'
  slider 4 contact 1 at '232.0 221.3 103.7'
  slider 4 contact 2 at '232.0 232.0 101.6'
  slider 3 contact 1 at '232.0  16.4 115.6'
  crate landed at ' 64.0  64.0  16.0', game time   1.4
  slider 5 contact 1 at '120.0 -20.0  32.1'
  slider 3 contact 2 at '232.0  39.2  72.0'
  slider 4 contact 3 at '232.0 232.0   8.0'
  ball 2 bounce 1 at '-95.4 -32.7   4.0'
  ball 1 bounce 1 at ' 58.1 -18.0   0.0'
  heartbeat: frame 24, game time   2.1
  ball 2 bounce 2 at '-171.6  68.8   4.0'
  ball 1 bounce 2 at '141.5  31.2  22.8'
  ball 2 bounce 3 at '-205.1 113.5   4.0'
  ball 1 bounce 3 at '161.9  60.5  33.0'
  ball 1 bounce 4 at '174.4 106.2   0.0'
  heartbeat: frame 48, game time   3.1
  ball 1 bounce 5 at '183.4 139.1   0.0'
  heartbeat: frame 72, game time   4.1
  heartbeat: frame 96, game time   5.1
  heartbeat: frame 120, game time   6.1
  final 10 test_crate 64.000 64.000 16.031 vel 0.000 0.000 0.000 flags 512
  final 11 test_ball 183.409 139.087 0.031 vel 0.000 0.000 0.000 flags 512
  final 12 test_ball -205.098 113.464 4.031 vel 0.000 0.000 0.000 flags 512
  final 13 test_slider 231.969 40.667 72.031 vel 0.000 80.000 0.000 flags 512
  final 14 test_slider 231.969 231.969 8.031 vel 0.000 0.000 0.000 flags 512
  final 15 test_slider 119.653 -20.000 31.861 vel -16.000 0.000 -8.000 flags 512
  Ran 120 frames, exiting cleanly

  These lines are the reference. They came from the float build. Every
  fixed-point step has to reproduce them, to within 0.05 units.
  Add -dump to also print where every object ended up, to three decimals.

Rebuilding the data
  Script: id's qcc compiler, run inside src/qc.
  Room:   id's qbsp, then light. Both are in id's GPL tools release:
          https://github.com/id-Software/Quake-Tools
  The 1996 qbsp only runs when the map sits in a path shaped like
  <something>quake<something>/<game folder>/maps/. TrenchBroom with a
  current compiler will replace this step.
