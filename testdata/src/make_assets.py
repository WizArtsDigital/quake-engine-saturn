"""Builds the small original asset files the test needs.

  textures.wad   three plain 64x64 test textures, used by the map compiler
  gfx.wad        an empty graphics file (the engine insists one exists)

Run:  python make_assets.py <output folder for textures.wad> <game folder>
"""
import struct
import sys


def miptex(name, size, pixel):
    """One texture in the engine's format: 4 sizes, each half the last."""
    levels = []
    for level in range(4):
        s = size >> level
        levels.append(bytes(pixel(x << level, y << level) for y in range(s) for x in range(s)))
    header_size = 16 + 4 + 4 + 16
    offsets = []
    pos = header_size
    for data in levels:
        offsets.append(pos)
        pos += len(data)
    out = struct.pack("<16sII4I", name.encode(), size, size, *offsets)
    return out + b"".join(levels)


def wad2(lumps):
    """lumps: list of (name, type byte, data)."""
    body = b""
    table = b""
    pos = 12
    for name, kind, data in lumps:
        pad = (-len(data)) % 4
        table += struct.pack("<iiibbbb16s", pos, len(data), len(data), kind, 0, 0, 0, name.encode())
        body += data + b"\0" * pad
        pos += len(data) + pad
    return struct.pack("<4sii", b"WAD2", len(lumps), pos) + body + table


def checker(light, dark, cell):
    return lambda x, y: light if ((x // cell) + (y // cell)) % 2 == 0 else dark


def grid(fill, line, cell):
    return lambda x, y: line if (x % cell == 0 or y % cell == 0) else fill


def main():
    tex_dir, game_dir = sys.argv[1], sys.argv[2]
    textures = [
        ("floor1", checker(6, 3, 16)),
        ("wall1", grid(8, 2, 32)),
        ("ceil1", grid(4, 1, 16)),
    ]
    lumps = [(name, 0x44, miptex(name, 64, fn)) for name, fn in textures]
    with open(tex_dir + "/textures.wad", "wb") as f:
        f.write(wad2(lumps))
    with open(game_dir + "/gfx.wad", "wb") as f:
        f.write(wad2([]))


if __name__ == "__main__":
    main()
