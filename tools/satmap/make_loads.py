#!/usr/bin/env python3
# Quake Engine - Sega Saturn port
# make_loads.py: one file per map with everything it loads. Written for this port. GPL v2 or later.
"""make_loads.py <folder with the disc's files>

Makes START.LOD, E1M1.LOD ... Each holds what its map reads, in the order it reads it, so that a
real disc drive does not have to jump around. Without them the game works too, but loads slowly.

The order comes from reads.txt next to this program: a line "MAP name", then "FILE offset count"
for every read. It was recorded with the shareware 1.01 pak0.pak. The places are only right for
that file, so the sizes are checked first.
"""
import os, struct, sys

def main(folder):
    sizes = {}; maps = {}; seq = None
    for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'reads.txt')):
        p = l.split()
        if not p or p[0] == '#': continue
        if p[0] == 'SIZE': sizes[p[1]] = int(p[2])
        elif p[0] == 'MAP': seq = maps.setdefault(p[1], [])
        else: seq.append((p[0], int(p[1]), int(p[2])))
    data = {}
    for f, size in sizes.items():
        path = os.path.join(folder, f)
        if not os.path.exists(path): sys.exit(f + ' is missing in ' + folder)
        data[f] = open(path, 'rb').read()
        if len(data[f]) != size:
            sys.exit('%s has %d bytes, not %d: it is not from the shareware 1.01 pak0.pak.\n'
                     'The game runs without the .LOD files, only its loading is slower.' % (f, len(data[f]), size))
    for m, seq in maps.items():
        files = []
        for f, _, _ in seq:
            if f not in files: files.append(f)
        assert len(files) <= 8 and len(seq) <= 512, m
        pos = (16 + 8 * 16 + 12 * len(seq) + 2047) // 2048 * 2048
        recs = b''; body = b''
        for f, o, c in seq:
            recs += struct.pack('>3I', files.index(f) << 28 | o, c, pos + len(body))
            d = data[f][o:o + c]; assert len(d) == c, (f, o, c)
            body += d; body += b'\0' * (-len(body) % 4)
        head = struct.pack('>4s3I', b'SLOD', len(files), len(seq), 0)
        for i in range(8):
            f = files[i] if i < len(files) else ''
            head += struct.pack('>12si', f.encode(), len(data[f]) if f else 0)
        out = (head + recs).ljust(pos, b'\0') + body
        open(os.path.join(folder, m.upper() + '.LOD'), 'wb').write(out)
        print(m, len(seq), 'pieces', len(out), 'bytes')

if __name__ == '__main__':
    if len(sys.argv) != 2: sys.exit(__doc__)
    main(sys.argv[1])
