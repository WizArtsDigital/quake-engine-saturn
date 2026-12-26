#!/usr/bin/env python3
"""
Quake Engine - Sega Saturn port
make_sounds.py: prepare the sound effects for the Saturn's sound chip.

  python3 make_sounds.py PAK0.PAK cd/SOUNDS.DAT

Every sound is stored as 8 bit samples at 11 kHz, and again at 5.5 kHz: when a
map's sounds do not all fit in the 512 KB of sound memory, the longest ones
use the smaller version.

Needs numpy. New file, written for this port. GPL v2 or later.
"""
import sys, struct, numpy as np
from bsp import pak

def chunks(d):
    p = 12; r = {}
    while p + 8 <= len(d):
        k = d[p:p+4]; n, = struct.unpack('<I', d[p+4:p+8]); r.setdefault(k, d[p+8:p+8+n]); p += 8 + n + (n & 1)
    return r

def half(x):
    k = np.array([-1, 0, 9, 16, 9, 0, -1]) / 32.; x = np.pad(x, 3, 'edge'); return np.convolve(x, k, 'valid')[::2]

def main(pakfile, outfile):
    files = pak(pakfile); out = []
    for name, d in sorted(files.items()):
        if not name.startswith('sound/'): continue
        c = chunks(d); fmt, ch, rate, _, _, bits = struct.unpack('<HHIIHH', c[b'fmt '][:16]); a = c[b'data']
        x = np.frombuffer(a, 'u1').astype(float) - 128 if bits == 8 else np.frombuffer(a[:len(a) & ~1], '<i2').astype(float) / 256
        if ch == 2: x = x[:len(x) & ~1].reshape(-1, 2).mean(1)
        loop = -1
        if b'cue ' in c and len(c[b'cue ']) >= 28: loop, = struct.unpack('<i', c[b'cue '][24:28]); loop = int(loop * 11025 / rate)
        while rate > 11025: x = half(x); rate //= 2
        lo = half(x); v = []
        for s in (x, lo): s = np.clip(np.round(s), -127, 127).astype('i1').tobytes(); v.append(s + b'\0' * (4 - len(s) % 4))
        out.append((name[6:], v, loop, len(x)))
    off = 16 + 64 * len(out); dirb = b''; body = b''
    for name, v, loop, n in out:
        dirb += struct.pack('>40s6i', name.encode(), off + len(body), len(v[0]), len(v[1]), loop, n, 0); body += v[0] + v[1]
    open(outfile, 'wb').write(struct.pack('>4sI', b'QSN1', len(out)).ljust(16, b'\0') + dirb + body); print(outfile, len(out), 'sounds', off + len(body), 'bytes', sum(l >= 0 for _, _, l, _ in out), 'loops')

if __name__ == '__main__': main(*sys.argv[1:3])
