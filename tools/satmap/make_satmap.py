#!/usr/bin/env python3
"""
Quake Engine - Sega Saturn port
make_satmap.py: prepare a map's textures for the Saturn's VDP1.

  python3 make_satmap.py PAK0.PAK maps/e1m1.bsp cd/E1M1.SAT
  python3 make_satmap.py PAK0.PAK maps/start.bsp cd/START.SAT

The VDP1 can only stretch a whole rectangular image over a four sided shape.
Quake's textures repeat and are cut off anywhere. This tool cuts every face
into four sided pieces, works out which bit of which texture each piece shows,
and shares identical bits. The Saturn cuts the images themselves out while the
game runs (sat_render.c). Textures are reduced to 16 colors, with one table of
colors per light level taken from id's own light table.

Needs numpy. New file, written for this port. GPL v2 or later.
"""
import sys, struct, numpy as np
from bsp import pak, Bsp
from cut import clean, quads

LEVELS = 16

def reduce16(px, pal):
    """palette indices -> 16 palette indices and the pixels as 0-15"""
    out = np.zeros(px.shape, 'u1'); table = []
    full = np.unique(px[px >= 224]); nf = min(4, len(full))
    if len(full) == len(np.unique(px)): nf = min(16, len(full))
    for mask, k, cand in ((px >= 224, nf, np.arange(224, 256)), (px < 224, 16 - nf, np.arange(1, 224))):
        if k == 0 or not mask.any(): continue
        u, c = np.unique(px[mask], return_counts=True); rgb = pal[u].astype(float)
        if len(u) <= k: ent = u
        else:
            cen = [rgb[c.argmax()]]                      # spread the first guesses out
            for _ in range(k - 1):
                d = np.min([((rgb - q) ** 2).sum(1) for q in cen], 0); cen.append(rgb[(d * np.sqrt(c)).argmax()])
            cen = np.array(cen)
            for _ in range(25):
                a = ((rgb[:, None] - cen[None]) ** 2).sum(2).argmin(1)
                for j in range(k):
                    if (a == j).any(): cen[j] = np.average(rgb[a == j], 0, c[a == j])
            ent = np.unique([cand[((pal[cand] - q) ** 2).sum(1).argmin()] for q in cen])
        near = ((pal[px[mask]].astype(float)[:, None] - pal[ent].astype(float)[None]) ** 2).sum(2).argmin(1)
        out[mask] = near + len(table); table += list(ent)
    return out, (table + [table[0]] * 16)[:16]

def pow2(n):
    p = 1
    while p < n: p *= 2
    return p

def main(pakfile, mapname, outfile):
    files = pak(pakfile); b = Bsp(files[mapname])
    pal = np.frombuffer(files['gfx/palette.lmp'], 'u1').reshape(256, 3).astype(int)
    cmap = np.frombuffer(files['gfx/colormap.lmp'], 'u1')[:16384].reshape(64, 256).copy()
    # the Saturn shows color 254 as a shadow: white moves to 255, and 255 becomes its nearest neighbor
    cmap[cmap == 255] = 122; cmap[cmap == 254] = 255
    black = 1 + int(pal[1:224].sum(1).argmin())
    nw = len(b.faces)                                    # the world, then doors, lifts and other moving parts
    # triggers are invisible: their faces get no pieces
    hidden = {k for k, t in enumerate(b.tex) if t and t[0].lower() in ('trigger', 'clip')}
    mip = lambda i: int(b.texinfo[b.faces[i]['ti']]['mip'])
    used = sorted({mip(i) for i in range(nw)} - hidden); tid = {m: k for k, m in enumerate(used)}
    assert len(used) <= 128, 'too many textures'
    texrec = b''; pix = b''; luts = b''; scale = {}
    for m in used:
        name, w, h, mips = b.tex[m]; W, H = pow2(w), pow2(h); scale[m] = (W / w, H / h, W, H)
        base = mips[0][(np.arange(H) * h // H)][:, (np.arange(W) * w // W)]
        ids, ent = reduce16(base, pal); entrgb = pal[ent].astype(float)
        off = len(pix)
        for lv in range(4):
            if lv == 0: q = ids
            else:                                        # shrink in real colors, then back to the 16
                f = 1 << lv; a = pal[base].astype(float).reshape(H // f, f, W // f, f, 3).mean((1, 3))
                q = ((a[:, :, None] - entrgb[None, None]) ** 2).sum(3).argmin(2).astype('u1')
            pix += q.tobytes()
        while len(pix) & 3: pix += b'\0'
        avg = pal[base].reshape(-1, 3).mean(0); avg = 1 + int(((pal[1:224] - avg) ** 2).sum(1).argmin())
        texrec += struct.pack('>IBBH', off, int(np.log2(W)), int(np.log2(H)), avg)
        for L in range(LEVELS):
            c = [int(cmap[L * 4][e]) or black for e in ent]; luts += struct.pack('>16H', *c)
    facerec = b''; quadrec = b''; images = {}; imrec = []; nq = 0
    for i in range(nw):
        if mip(i) in hidden: facerec += struct.pack('>I', nq << 8); continue
        f = b.faces[i]; ti = b.texinfo[f['ti']]; v = ti['v'].astype(float); m = int(ti['mip']); sx, sy, W, H = scale[m]
        poly = b.poly(i); org = [int(b.edges[abs(e)][0 if e >= 0 else 1]) for e in b.se[f['fe']:f['fe'] + f['ne']]]
        S = lambda p: np.stack([p @ v[0][:3] + v[0][3], p @ v[1][:3] + v[1][3]], 1)
        pst = S(poly); lo = np.floor(pst.min(0) / 16); hi = np.ceil(pst.max(0) / 16); lw, lh = (hi - lo).astype(int) + 1
        lm = None
        if f['lo'] >= 0 and not ti['fl'] & 1 and f['styles'][0] != 255:
            lm = np.frombuffer(b.light[f['lo']:f['lo'] + lw * lh], 'u1').reshape(lh, lw).astype(float)
        first = nq
        for q in quads(poly.astype(float)):
            if len(q) < 3: continue
            idx = [org[int(((poly - c) ** 2).sum(1).argmin())] for c in q]
            if len(q) == 3: q = np.vstack([q, q[2]]); idx.append(idx[2])
            st = S(q)
            if ti['fl'] & 1: light = 0
            elif lm is None: light = 60
            else:
                a = (np.arange(6) + .5) / 6; U, V = np.meshgrid(a, a); U = U[..., None]; V = V[..., None]
                g = (st[0] * (1 - U) + st[1] * U) * (1 - V) + (st[3] * (1 - U) + st[2] * U) * V
                g = np.clip(g / 16 - lo, 0, [lw - 1, lh - 1]); g0 = np.minimum(g.astype(int), [max(lw - 2, 0), max(lh - 2, 0)]); fr = g - g0
                x, y = g0[..., 0], g0[..., 1]; x1 = np.minimum(x + 1, lw - 1); y1 = np.minimum(y + 1, lh - 1)
                val = (lm[y, x] * (1 - fr[..., 0]) + lm[y, x1] * fr[..., 0]) * (1 - fr[..., 1]) + (lm[y1, x] * (1 - fr[..., 0]) + lm[y1, x1] * fr[..., 0]) * fr[..., 1]
                light = min(63, max(0, int(255 - min(255, val.mean())) >> 2))
            L = min(LEVELS - 1, int(round(light / 4)))
            # corner order: long side first, starting top left, so most images come out upright
            tri = idx[2] == idx[3]
            best = None
            for flip in (0, 1):
                for r in range(4):
                    o = np.roll(np.arange(4)[::-1] if flip else np.arange(4), r); t = st[o]
                    w = np.linalg.norm(t[1] - t[0]) + np.linalg.norm(t[2] - t[3]); h = np.linalg.norm(t[3] - t[0]) + np.linalg.norm(t[2] - t[1])
                    key = (round(max(h - w, 0)), round(abs(t[1] - t[0])[1] + abs(t[2] - t[3])[1]), round(t[0].sum()), round(t[0][1]))
                    if best is None or key < best[0]: best = (key, o)
            o = best[1]; idx = [idx[k] for k in o]; st = st[o] * [sx, sy]
            st = np.round(st); st -= np.floor(st.min(0) / [W, H]) * [W, H]
            D = lambda a, c: float(np.linalg.norm(st[a] - st[c]))
            eu = int(min(1023, max(1, round(max(D(0, 1), D(3, 2)))))); ev = int(min(1023, max(1, round(max(D(0, 3), D(1, 2))))))
            k = (m,) + tuple(int(x) for x in st.flatten())
            if k not in images:
                images[k] = len(imrec); imrec.append(struct.pack('>HHH8hH', tid[m], eu, ev, *[max(-32000, min(32000, x * 16)) for x in k[1:]], 0))
            quadrec += struct.pack('>4HHBB', *idx, images[k], L, 0); nq += 1
        facerec += struct.pack('>I', first << 8 | (nq - first))
    parts = [facerec, quadrec, b''.join(imrec), texrec, luts, pix]; off = 64; offs = []
    for p in parts: offs.append(off); off += (len(p) + 3) & ~3
    head = struct.pack('>4s5I6I', b'QST1', nw, nq, len(imrec), len(used), len(pix), *offs).ljust(64, b'\0')
    with open(outfile, 'wb') as o:
        o.write(head)
        for p in parts: o.write(p.ljust((len(p) + 3) & ~3, b'\0'))
    print(f'{outfile}: {nw} faces, {nq} pieces, {len(imrec)} different images, {len(used)} textures, {off} bytes')

if __name__ == '__main__': main(*sys.argv[1:4])
