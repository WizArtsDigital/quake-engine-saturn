#!/usr/bin/env python3
"""
Quake Engine - Sega Saturn port
make_models.py: prepare monsters, weapons, items and sprites for the VDP1.

  python3 make_models.py PAK0.PAK cd/MODELS.DAT

Quake's models are triangles with one big skin. The VDP1 draws four sided
shapes, each with its own small image. This tool joins triangles in pairs,
cuts the bit of skin each pair shows, and makes two simpler versions of every
big model for when it is far away (using a subset of the same corners, so the
animation data is shared).

Needs numpy. New file, written for this port. GPL v2 or later.
"""
import sys, struct, heapq, numpy as np
from bsp import pak, Bsp
from cut import quads as cut_quads
from make_satmap import reduce16
LEVELS = 16

def read_mdl(d):
    ver, sx, sy, sz, ox, oy, oz, rad, ex, ey, ez, ns, w, h, nv, nt, nf, sync, flags, size = struct.unpack('<i3f3ff3f8if', d[4:84])
    p = 84; skins = []
    for _ in range(ns):
        g, = struct.unpack('<i', d[p:p+4]); p += 4
        if g:
            n, = struct.unpack('<i', d[p:p+4]); p += 4 + 4 * n
        else: n = 1
        skins.append(np.frombuffer(d[p:p+w*h], 'u1').reshape(h, w)); p += w * h * n
    st = np.frombuffer(d[p:p+12*nv], '<i4').reshape(-1, 3); p += 12 * nv
    tri = np.frombuffer(d[p:p+16*nt], '<i4').reshape(-1, 4); p += 16 * nt
    frames = []; entries = []
    for _ in range(nf):
        g, = struct.unpack('<i', d[p:p+4]); p += 4; first = len(frames); n = 1
        if g:
            n, = struct.unpack('<i', d[p:p+4]); p += 12 + 4 * n
        for _ in range(n):
            p += 24; frames.append(np.frombuffer(d[p:p+4*nv], 'u1').reshape(-1, 4)[:, :3]); p += 4 * nv
        entries.append((first, n))
    return dict(scale=(sx, sy, sz), org=(ox, oy, oz), skins=skins, w=w, h=h, st=st, tri=tri, frames=np.array(frames), entries=entries, flags=flags)

def simplify(tris, pts, seam, target):
    """Collapse edges until about target triangles are left. pts: a few poses of every corner."""
    tris = [tuple(t) for t in tris]; nv = pts.shape[1]; F = pts.shape[0]
    Q = np.zeros((F, nv, 4, 4))
    def plane(t):
        a, b, c = (pts[:, t[k]] for k in range(3)); n = np.cross(b - a, c - a); l = np.linalg.norm(n, axis=1, keepdims=True) + 1e-9
        n = n / l; return np.concatenate([n, -(n * a).sum(1, keepdims=True)], 1), l[:, 0]
    use = {}
    for i, t in enumerate(tris):
        p, l = plane(t); K = p[:, :, None] * p[:, None, :] * l[:, None, None]
        for v in t[:3]: Q[:, v] += K; use.setdefault(v, set()).add(i)
    # open edges must keep their place
    edges = {}
    for i, t in enumerate(tris):
        for k in range(3): edges.setdefault(frozenset((t[k], t[(k+1) % 3])), []).append(i)
    border = {v for e, l in edges.items() if len(l) == 1 for v in e}
    alive = set(range(len(tris)))
    def cost(u, v):
        if u in border and v not in border: return None
        if seam[u] and not seam[v]: return None
        q = Q[:, u] + Q[:, v]; h = np.concatenate([pts[:, v], np.ones((F, 1))], 1)
        e = np.einsum('fi,fij,fj->f', h, q, h).mean() + 1e-3 * ((pts[:, u] - pts[:, v]) ** 2).sum(1).mean()
        for i in use[u]:
            t = tris[i]
            if v in t[:3]: continue
            n = tuple(v if x == u else x for x in t[:3])
            p0, _ = plane(t); p1, l1 = plane(n)
            if ((p0[:, :3] * p1[:, :3]).sum(1) < .1).mean() > .2: return None
        return e
    ver = [0] * nv; hp = []
    def push(v):
        nb = {x for i in use[v] for x in tris[i][:3]} - {v}
        for w in nb:
            for a, b in ((v, w), (w, v)):
                c = cost(a, b)
                if c is not None: heapq.heappush(hp, (c, a, b, ver[a], ver[b]))
    for v in list(use): push(v)
    while len(alive) > target and hp:
        c, u, v, a, b = heapq.heappop(hp)
        if ver[u] != a or ver[v] != b or not use[u] or not use[v]: continue
        for i in list(use[u]):
            t = tris[i]
            if v in t[:3]:
                alive.discard(i)
                for x in t[:3]: use[x].discard(i)
            else:
                tris[i] = tuple(v if x == u else x for x in t[:3]) + t[3:]; use[v].add(i)
        use[u] = set(); Q[:, v] += Q[:, u]; ver[u] += 1; ver[v] += 1
        for w in {x for i in use[v] for x in tris[i][:3]}: ver[w] += w != v
        for w in {x for i in use[v] for x in tris[i][:3]}: push(w)
    return [tris[i] for i in sorted(alive)]

def pair(tris, uv, pts):
    """Join triangles that share an edge into four sided pieces. uv(t, k): skin position of a corner."""
    edges = {}
    for i, t in enumerate(tris):
        for k in range(3): edges.setdefault((t[k], t[(k+1) % 3]), []).append((i, k))
    cand = []
    for (a, b), l in edges.items():
        for i, k in l:
            for j, m in edges.get((b, a), []):
                if j <= i: continue
                t, s = tris[i], tris[j]
                if t[3] != s[3] and (np.abs(uv(t, k) - uv(s, (m+1) % 3)).max() > .1 or np.abs(uv(t, (k+1) % 3) - uv(s, m)).max() > .1): continue
                # corners: b, c(i), a, d(j)
                q = [t[(k+1) % 3], t[(k+2) % 3], t[k], s[(m+2) % 3]]
                if len(set(q)) < 4: continue
                U = np.array([uv(t, (k+1) % 3), uv(t, (k+2) % 3), uv(t, k), uv(s, (m+2) % 3)], float)
                cr = lambda p, r: p[0] * r[1] - p[1] * r[0]
                z = [cr(U[(n+1) % 4] - U[n], U[(n+2) % 4] - U[(n+1) % 4]) for n in range(4)]
                if min(z) * max(z) <= 0: continue
                P = pts[:, q]; n1 = np.cross(P[:, 1] - P[:, 0], P[:, 2] - P[:, 0]); n2 = np.cross(P[:, 2] - P[:, 0], P[:, 3] - P[:, 0])
                l1 = np.linalg.norm(n1, axis=1) + 1e-6; l2 = np.linalg.norm(n2, axis=1) + 1e-6
                flat = ((n1 * n2).sum(1) / l1 / l2).mean()
                if flat < .3: continue
                z = np.abs(z); cand.append((flat + .3 * min(z) / max(z), i, j, q, U))
    cand.sort(key=lambda c: -c[0]); deg = {}
    for c in cand:
        for x in c[1:3]: deg[x] = deg.get(x, 0) + 1
    # triangles with few partners choose first
    done = set(); out = []; cand.sort(key=lambda c: (min(deg[c[1]], deg[c[2]]), -c[0]))
    for c in cand:
        if c[1] in done or c[2] in done: continue
        done |= {c[1], c[2]}; out.append((c[3], c[4]))
    for i, t in enumerate(tris):
        if i not in done: out.append(([t[0], t[1], t[2], t[2]], np.array([uv(t, 0), uv(t, 1), uv(t, 2), uv(t, 2)], float)))
    return out

def image(px, U, scale, wrap):
    """The piece of skin between four corners, as the VDP1 will stretch it."""
    L = lambda a, b: np.linalg.norm(U[a] - U[b])
    w = max(L(0, 1), L(3, 2)) * scale; h = max(L(0, 3), L(1, 2)) * scale
    w = int(min(128, max(8, (round(w) + 4) // 8 * 8))); h = int(min(128, max(1, round(h))))
    a, b = np.meshgrid((np.arange(w) + .5) / w, (np.arange(h) + .5) / h); a = a[..., None]; b = b[..., None]
    p = (U[0] * (1-a) + U[1] * a) * (1-b) + (U[3] * (1-a) + U[2] * a) * b; p = np.floor(p).astype(int); H, W = px.shape
    if wrap: p %= [W, H]
    else: p = np.clip(p, 0, [W-1, H-1])
    return px[p[..., 1], p[..., 0]]

def turn(q, U):
    """Start at the corner that makes the image wide rather than high (rows are what the VDP1 reads fastest)."""
    if q[2] == q[3]:
        L = [np.linalg.norm(U[(k+1) % 3] - U[k]) for k in range(3)]; k = int(np.argmax(L)); o = [k, (k+1) % 3, (k+2) % 3]
        return [q[x] for x in o] + [q[o[2]]], np.array([U[x] for x in o] + [U[o[2]]])
    if np.linalg.norm(U[1] - U[0]) + np.linalg.norm(U[2] - U[3]) < np.linalg.norm(U[3] - U[0]) + np.linalg.norm(U[2] - U[1]):
        return q[1:] + q[:1], np.roll(U, -1, 0)
    return q, U

def pack4(im): return ((im[:, ::2] << 4) | im[:, 1::2]).tobytes()

class Vram:
    def __init__(s): s.d = b''; s.seen = {}
    def add(s, b):
        if b not in s.seen: s.seen[b] = len(s.d); s.d += b; s.d += b'\0' * (-len(s.d) % 8)
        return s.seen[b] >> 3

def build(name, lods, skins, frames, entries, scale, org, flags, texscale, wrap, cap):
    """Shrink the images until the model fits its share of the VDP1's memory."""
    if cap:
        for _ in range(6):
            r = build1(name, lods, skins, frames, entries, scale, org, flags, texscale, wrap, None)
            if len(r[1]) - 512 * len(skins) <= cap * len(skins): break
            f = (cap * len(skins) / (len(r[1]) - 512 * len(skins))) ** .5; texscale = [t * min(.97, f) for t in texscale]
    else: r = build1(name, lods, skins, frames, entries, scale, org, flags, texscale, wrap, None)
    print(f'{name:22s} pieces {[len(l) for l in lods]} frames {len(frames)} main {len(r[0])} vram {len(r[1])}')
    return r

def build1(name, lods, skins, frames, entries, scale, org, flags, texscale, wrap, light):
    """lods: per level, a list of (corners, skin positions). skins: list of (16 color image or list of images, luts)"""
    order = []; seen = set(); nvl = []
    for l in reversed(lods):
        for q, U, *t in l:
            for v in q:
                if v not in seen: seen.add(v); order.append(v)
        nvl.append(len(order))
    nvl.reverse(); new = {v: i for i, v in enumerate(order)}
    frames = frames[:, order]
    luts = b''.join(s[1] for s in skins); per = []
    vr = [Vram() for _ in skins]; recs = [b''] * len(lods); skinimg = []
    for k, (px, _) in enumerate(skins):
        for n, l in enumerate(lods):
            for q, U, *t in l:
                p = px[t[0]] if t else px
                q, U = turn(q, U); im = image(p, U, texscale[n], wrap); a = vr[k].add(pack4(im) if k == 0 else pack4(im) + bytes([k]) * 0)
                if k == 0: recs[n] += struct.pack('>4HHBB', *[new[v] for v in q], a, im.shape[1] >> 3, im.shape[0])
                skinimg.append(a)
    if len(skins) > 1:                       # every skin must have the same layout: no sharing of equal images
        class Plain(Vram):
            def add(s, b): a = len(s.d); s.d += b + b'\0' * (-len(b) % 8); return a >> 3
        vr = [Plain() for _ in skins]; recs = [b''] * len(lods)
        for k, (px, _) in enumerate(skins):
            for n, l in enumerate(lods):
                for q, U, *t in l:
                    q, U = turn(q, U); im = image(px, U, texscale[n], wrap); a = vr[k].add(pack4(im))
                    if k == 0: recs[n] += struct.pack('>4HHBB', *[new[v] for v in q], a, im.shape[1] >> 3, im.shape[0])
    vram = luts
    for v in vr: vram += v.d
    vram += b'\0' * (-len(vram) % 32)
    head = 96; off = head; ent = b''.join(struct.pack('>HH', *e) for e in entries); eo = off; off += len(ent); lo = []
    for r in recs: lo.append(off); off += len(r)
    vo = off; vb = frames.astype('u1').tobytes(); fx = lambda x: int(round(x * 16 * 4096))
    h = struct.pack('>4H', len(order), len(entries), len(skins), flags) + struct.pack('>6i', *map(fx, scale), *map(fx, org))
    h += struct.pack('>4I', eo, vo, len(luts), len(vr[0].d))
    for n in range(3):
        m = min(n, len(lods) - 1); h += struct.pack('>HHI', nvl[m], len(recs[m]) // 12, lo[m])
    main = h.ljust(head, b'\0') + ent + b''.join(recs) + vb; main += b'\0' * (-len(main) % 4)
    return main, vram

def main(pakfile, outfile):
    files = pak(pakfile); pal = np.frombuffer(files['gfx/palette.lmp'], 'u1').reshape(256, 3).astype(int)
    cmap = np.frombuffer(files['gfx/colormap.lmp'], 'u1')[:16384].reshape(64, 256).copy()
    # the Saturn shows color 254 as a shadow: white moves to 255, and 255 becomes its nearest neighbor
    cmap[cmap == 255] = 122; cmap[cmap == 254] = 255; black = 1 + int(pal[1:224].sum(1).argmin())
    lut = lambda ent: b''.join(struct.pack('>16H', *[int(cmap[L * 4][e]) or black for e in ent]) for L in range(LEVELS))
    out = []
    for name, d in sorted(files.items()):
        if name.endswith('.mdl') and name.startswith('progs/'):
            if name in ('progs/player.mdl', 'progs/eyes.mdl'): continue            # the player does not see himself
            m = read_mdl(d); fr = m['frames']; pick = np.unique(np.linspace(0, len(fr) - 1, 8).astype(int))
            pts = fr[pick].astype(float) * m['scale']
            st = m['st']; w = m['w']
            def uv(t, k):
                on, s, y = st[t[k]]; return np.array([s + (w // 2 if on and not t[3] else 0) + .5, y + .5])
            tris = [(int(t[1]), int(t[2]), int(t[3]), int(t[0])) for t in m['tri']]
            tris = [t for t in tris if len(set(t[:3])) == 3]
            view = name.startswith('progs/v_'); big = len(fr) > 20
            wanted = [len(tris)] if view else [len(tris), 130, 52] if big else [min(len(tris), 90), 40] if len(tris) > 90 else [len(tris)]
            scales = [.75, .5] if view else [.5, .4, .3] if big else [.6, .4]
            if view: scales = [.75]
            if name == 'progs/boss.mdl': wanted = [360, 200, 80]
            lods = []
            for n in wanted: lods.append(pair(simplify(tris, pts, st[:, 0] != 0, n) if n < len(tris) else tris, uv, pts))
            sk = []
            for s in m['skins']:
                ids, ent = reduce16(s, pal); sk.append((ids, lut(ent)))
            out.append((name, build(name, lods, sk, fr, m['entries'], m['scale'], m['org'], m['flags'], scales, False, 24000 if 'boss' in name else 10000 if view else 13000 if big else 2200 if '/h_' in name or 'gib' in name or 'bolt' in name or 'missile' in name else 4200)))
        elif name.startswith('maps/b_'):
            b = Bsp(d); lod = []; vs = []; ids = {}
            n0 = int(b.models[0]['nf']); pixels = [t for t in b.tex if t]
            allpx = np.concatenate([t[3][0].ravel() for t in pixels]); red, ent = reduce16(allpx, pal); px = []; o = 0; tid = {}
            for k, t in enumerate(b.tex):
                if t: tid[k] = len(px); px.append(red[o:o+t[1]*t[2]].reshape(t[2], t[1])); o += t[1] * t[2]
            for i in range(n0):
                f = b.faces[i]; ti = b.texinfo[f['ti']]; v = ti['v'].astype(float)
                for q in cut_quads(b.poly(i).astype(float)):
                    if len(q) < 3: continue
                    if len(q) == 3: q = np.vstack([q, q[2]])
                    U = np.stack([q @ v[0][:3] + v[0][3], q @ v[1][:3] + v[1][3]], 1); c = []
                    for p in q:
                        key = tuple(np.round(p, 2))
                        if key not in ids: ids[key] = len(vs); vs.append(p)
                        c.append(ids[key])
                    lod.append((c, U, tid[int(ti['mip'])]))
            vs = np.array(vs); lo = vs.min(0); sc = (vs.max(0) - lo) / 255 + 1e-6; fr = np.round((vs - lo) / sc).astype('u1')[None]
            out.append((name, build(name, [lod], [(px, lut(ent))], fr, [(0, 1)], sc, lo, 0, [.5], True, None)))
        elif name.endswith('.spr'):
            typ, rad, W, H, nf, beam, sync = struct.unpack('<ifiiifi', d[8:36]); p = 36; fr = []
            for _ in range(nf):
                g, = struct.unpack('<i', d[p:p+4]); p += 4; n = 1
                if g: n, = struct.unpack('<i', d[p:p+4]); p += 4 + 4 * n
                for _ in range(n):
                    ox, oy, w, h = struct.unpack('<4i', d[p:p+16]); p += 16; fr.append((ox, oy, np.frombuffer(d[p:p+w*h], 'u1').reshape(h, w))); p += w * h
            allpx = np.concatenate([f[2].ravel() for f in fr]); solid = allpx[allpx != 255]
            red, ent = reduce16(solid, pal)
            if len(set(ent)) == 16: near = ((pal[ent].astype(float) - pal[ent[15]]) ** 2).sum(1); near[15] = 1e9; red[red == 15] = near.argmin()
            red = red + 1; idx = np.zeros(len(allpx), 'u1'); idx[allpx != 255] = np.minimum(red, 15); ent = [ent[0]] + ent[:15]     # 0 is see-through
            vram = lut(ent); recs = b''; o = 0
            for ox, oy, im in fr:
                h, w = im.shape; a = idx[o:o+w*h].reshape(h, w); o += w * h
                nw = max(8, min(64, (w + 4) // 8 * 8)); nh = min(64, h); a = a[(np.arange(nh) * h // nh)][:, (np.arange(nw) * w // nw)]
                recs += struct.pack('>4hHBB', ox, oy, w, h, len(vram) - 512 >> 3, nw >> 3, nh); vram += pack4(a); vram += b'\0' * (-len(vram) % 8)
            vram += b'\0' * (-len(vram) % 32); mainb = struct.pack('>4H', 0, len(fr), 1, 0x8000).ljust(96, b'\0') + recs; mainb += b'\0' * (-len(mainb) % 4)
            print(name, len(fr), 'frames', W, H, 'vram', len(vram)); out.append((name, (mainb, vram)))
    # the status bar: numbers, faces and icons, every one with its own 16 colors
    wad = files['gfx.wad']; n, o = struct.unpack('<ii', wad[4:12]); lump = {}
    for i in range(n):
        e = wad[o+i*32:o+i*32+32]; p, l = struct.unpack('<2i', e[:8]); lump[e[16:].split(b'\0')[0].decode()] = wad[p:p+l]
    names = [f'NUM_{i}' for i in range(10)] + [f'ANUM_{i}' for i in range(10)] + ['SB_ARMOR1', 'SB_ARMOR2', 'SB_ARMOR3', 'SB_SHELLS', 'SB_NAILS', 'SB_ROCKET', 'SB_CELLS',
        'FACE5', 'FACE4', 'FACE3', 'FACE2', 'FACE1', 'FACE_P5', 'FACE_P4', 'FACE_P3', 'FACE_P2', 'FACE_P1', 'FACE_QUAD', 'FACE_INVUL2', 'FACE_INVIS', 'SB_KEY1', 'SB_KEY2']
    recs = b''; vram = b''; at = 32 * len(names); tabs = b''
    for m in names:
        w, h = struct.unpack('<2i', lump[m][:8]); a = np.frombuffer(lump[m][8:8+w*h], 'u1').reshape(h, w); solid = a[a != 255]
        red, ent = reduce16(solid, pal); red = red.copy(); ent = list(ent)
        if (red == 15).any(): near = ((pal[ent].astype(float) - pal[ent[15]]) ** 2).sum(1); near[15] = 1e9; red[red == 15] = near.argmin()
        idx = np.zeros(a.shape, 'u1'); idx[a != 255] = red + 1; ent = [ent[0]] + ent[:15]
        tabs += struct.pack('>16H', *[{0: black, 254: 255, 255: 122}.get(int(e), int(e)) for e in ent]); recs += struct.pack('>4hHBB', 0, 0, w, h, (at + len(vram)) >> 3, w >> 3, h)
        vram += pack4(idx); vram += b'\0' * (-len(vram) % 8)
    vram = tabs + vram; vram += b'\0' * (-len(vram) % 32)
    out.append(('hud', (struct.pack('>4H', 0, len(names), 1, 0x8000).ljust(96, b'\0') + recs, vram))); print('hud', len(vram))
    off = 16 + 48 * len(out); dirb = b''; body = b''
    for name, (a, v) in out:
        dirb += struct.pack('>32s4I', name.encode(), off + len(body), len(a), len(v), 0); body += a + v
    open(outfile, 'wb').write(struct.pack('>4sI', b'QMD1', len(out)).ljust(16, b'\0') + dirb + body)
    print(outfile, len(out), 'models', off + len(body), 'bytes')

if __name__ == '__main__': main(*sys.argv[1:])
