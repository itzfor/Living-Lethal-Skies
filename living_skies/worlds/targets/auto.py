# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Dresses any building: finds its level roofs, the edges where they drop, and free room on them. exec'd by plans (make_targets.py's Target, Kit)."""
def roofs(t, piece, least=40.):
    """level patches of a piece: dict(h, tris (n,3,3), edges [(a, b, outward)])"""
    T = t.face[piece]; n = np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0]); L = np.linalg.norm(n, axis=1) + 1e-9; T = T[(np.abs(n[:, 1]) / L > .985) & (L > .05)]; out = []
    key = lambda p: tuple(np.round(p, 1) + 0.); root = {}
    def find(a):
        while root.setdefault(a, a) != a: a = root[a]
        return a
    ks = [[key(p) for p in q] for q in T]
    for q in ks: root[find(q[0])] = find(q[1]); root[find(q[1])] = find(q[2])
    groups = {}
    for i, q in enumerate(ks): groups.setdefault(find(q[0]), []).append(i)
    for idx in groups.values():
        tri = T[idx]; area = np.linalg.norm(np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]), axis=1) / 2
        if area.sum() < least: continue
        count = {}
        for q in tri:
            c = q.mean(0)
            for a, b in ((0, 1), (1, 2), (2, 0)): count.setdefault(tuple(sorted((key(q[a]), key(q[b])))), []).append((q[a], q[b], c))
        edges = []
        for e in count.values():
            if len(e) == 1:
                a, b, c = e[0]; d = b - a; o = np.array([d[2], 0, -d[0]]); o /= np.linalg.norm(o) + 1e-9; o = -o if o @ (c - a) > 0 else o; edges.append((a, b, o))
        out.append(dict(h=float(np.median(tri[:, :, 1])), tris=tri, area=area, edges=edges))
    return out


def heights(t, pieces):
    """height of the highest face at (x, z): one table, sorted into squares of 20 m"""
    T = np.concatenate([t.face[k] for k in pieces]).astype(float); a, b, c = T[:, 0], T[:, 1], T[:, 2]; d = (b[:, 0] - a[:, 0]) * (c[:, 2] - a[:, 2]) - (b[:, 2] - a[:, 2]) * (c[:, 0] - a[:, 0]); T = T[np.abs(d) > 1e-6]
    lo, hi, S, made = T[:, :, [0, 2]].min(1), T[:, :, [0, 2]].max(1), 20., {}
    def top(x, z):
        q = (int(x // S), int(z // S))
        if q not in made: made[q] = T[(lo[:, 0] <= (q[0] + 1) * S) & (hi[:, 0] >= q[0] * S) & (lo[:, 1] <= (q[1] + 1) * S) & (hi[:, 1] >= q[1] * S)]
        t_ = made[q]
        if not len(t_): return None
        a, b, c = t_[:, 0], t_[:, 1], t_[:, 2]; d = (b[:, 0] - a[:, 0]) * (c[:, 2] - a[:, 2]) - (b[:, 2] - a[:, 2]) * (c[:, 0] - a[:, 0])
        u = ((x - a[:, 0]) * (c[:, 2] - a[:, 2]) - (z - a[:, 2]) * (c[:, 0] - a[:, 0])) / d; v = ((b[:, 0] - a[:, 0]) * (z - a[:, 2]) - (b[:, 2] - a[:, 2]) * (x - a[:, 0])) / d; on = (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6)
        return float((a[:, 1] + (b[:, 1] - a[:, 1]) * u + (c[:, 1] - a[:, 1]) * v)[on].max()) if on.any() else None
    return top


def near_ones(t, piece):
    """a small piece round the origin is kept in its own axes (the game puts it elsewhere): it is measured alone, and hides nothing of the others"""
    def own(k): w = t.face[k].reshape(-1, 3); lo, hi = w.min(0), w.max(0); return max(abs(lo + hi)[[0, 2]]) < 24. and max((hi - lo)[[0, 2]]) < 64.
    return [piece] if own(piece) and len(t.face) > 8 else [k for k in t.face if not own(k)] or [piece]


def dress(t, piece, style, seed=1, low=None, most=60000., cell=220., gap=34., tone=None, host=None, rail=1., clear=None):
    """style: 'army', 'plant', 'castle', 'ruin', 'town'. clear(p, rail): True where no object (rail: no rail) of ours may stand (runways: the game cuts long decks into pieces, `most` does not find them). Cuts big pieces in squares so that each part has its own distance."""
    rng = np.random.default_rng(seed + piece * 17); every_ = host or near_ones(t, piece); top = heights(t, every_); cells = {}; bottom = min(v[..., 1].min() for v in t.face.values()) if low is None else low
    put = lambda p, thing: cells.setdefault((int(p[0] // cell), int(p[2] // cell)), []).append(thing)
    for r in roofs(t, piece, 30.):
        if r['h'] < bottom + 2.5: continue
        for a, b, o in r['edges']:
            d = b - a; long = np.linalg.norm(d)
            if long < 2.: continue
            n = max(1, int(round(long / 9.)))
            for i in range(n):
                p, q = a + d * i / n, a + d * (i + 1) / n; m = (p + q) / 2; y = top(*(m + o * .7)[[0, 2]]); y_in = top(*(m - o * .6)[[0, 2]])
                if (clear and clear(m, True)) or (y is not None and y > r['h'] - 2.) or y_in is None or abs(y_in - r['h']) > .4: continue
                if rail >= 1. or math.sin(m[0] * .021 + 1.7) * math.sin(m[2] * .017 + .6) + .5 < rail: put(m, ('edge', p - o * .3, q - o * .3, int(rng.integers(1 << 30))))  # long decks: a rail here and there, in runs
        if r['area'].sum() > most: continue
        for _ in range(int(r['area'].sum() / gap ** 2 * 5.)):
            k = rng.choice(len(r['tris']), p=r['area'] / r['area'].sum()); u, v = rng.random(2); u, v = (1 - u, 1 - v) if u + v > 1 else (u, v); q = r['tris'][k]; p = q[0] + (q[1] - q[0]) * u + (q[2] - q[0]) * v
            if clear and clear(p, False): continue
            room = 7.5 if _ % 3 else 3.6; ring = [top(p[0] + q * math.cos(j * .785), p[2] + q * math.sin(j * .785)) for j in range(8) for q in (room, room * .5)]
            if any(y is None or abs(y - r['h']) > .3 for y in ring) or any(w[0] == 'item' and np.hypot(*(w[1] - p)[[0, 2]]) < gap * .62 for c in cells.values() for w in c): continue
            put(p, ('item', p, int(rng.integers(5)) if room > 5. else 5, int(rng.integers(1 << 30)), r['area'].sum()))
    for things in cells.values(): t.part(piece, lambda l, things=things: draw(things, style, l, tone))
    return sum(len(c) for c in cells.values())


TONE = dict(army=((.43, .44, .42), (.36, .37, .35)), plant=((.40, .41, .41), (.56, .45, .12)), castle=((.30, .285, .255), (.24, .23, .21)), ruin=((.40, .375, .33), (.33, .31, .28)), town=((.34, .33, .31), (.26, .26, .26)), worn=((.30, .285, .275), (.22, .215, .21)))
def draw(things, style, l, tone=None):
    k = Kit(l); wall, trim = tone or TONE[style]; wall, trim = np.array(wall), np.array(trim); shade = wall * .45
    def dish(x, y, z, r, a):  # on a turning foot, with a rib behind and a feed in front
        k.drum(x, y, z, [(0, r * .5), (.5, r * .42), (r * .75, r * .2), (r * .8, 0)], trim, 10); ax = np.array([math.cos(a) * .82, .57, math.sin(a) * .82]); c = np.array([x, y + r * 1.05, z]); n = (18, 12, 8)[l]
        k.turned(c, ax, [(-r * .16, r * .12), (-r * .12, r * .4), (r * .04, r * .8), (r * .24, r), (r * .27, r), (r * .1, r * .78), (-r * .02, r * .4), (-r * .06, 0)], WHITE, SOLID, 0, n)
        if l < 2: k.pipe(c, c + ax * r * .62, .07, shade, 4); k.drum(*(c + ax * r * .62 - np.array([0, .15, 0])), [(0, .16), (.3, .16), (.3, 0)], shade, 6)
    def fence(x, z, y, wx, wz, turn):
        c, s = math.cos(turn), math.sin(turn); P = [np.array([x + u * c - v * s, y, z + u * s + v * c]) for u, v in ((-wx, -wz), (wx, -wz), (wx, wz), (-wx, wz))]
        for a, b in zip(P, P[1:] + P[:1]):
            if l == 0: k.sheet([a, b, b + (0, 1.9, 0), a + (0, 1.9, 0)], (.34, .35, .35), MESH)
            k.pipe(a + (0, 1.9, 0), b + (0, 1.9, 0), .06, trim, 4); k.pipe(a, a + (0, 1.95, 0), .08, trim, 5)
    for th in things:
        if th[0] == 'edge':
            _, a, b, s = th; rng = np.random.default_rng(s); d = b - a; long = np.linalg.norm(d); turn = math.atan2(-d[2], d[0]); mid = (a + b) / 2
            if style == 'castle':
                n = max(1, int(long / 2.4))
                if l < 2:
                    for i in range(n): p = a + d * (i + .5) / n; k.block(p[0], p[1] - .1, p[2], 1.3, 1.7, .9, wall * rng.uniform(.9, 1.1), turn=-turn, cell=20.)
                k.block(mid[0], mid[1] - .1, mid[2], long, .75, .8, wall, turn=-turn, cell=40.)
            elif style == 'worn':  # what still stands of the top storey: ragged pieces of wall with window holes, bars sticking out
                at_ = 0.
                while at_ < long - .8:
                    w_ = min(rng.uniform(3.6, 8.), long - at_); h = rng.choice([0., .5, 1.1, 2.2, 3.4, 4.6], p=[.24, .2, .2, .16, .12, .08]) * rng.uniform(.85, 1.2); p = a + d * (at_ + w_ / 2) / long; at_ += w_
                    if h < .2 or (l == 1 and h < .9) or (l == 2 and h < 2.): continue
                    q = wall * rng.uniform(.8, 1.12)
                    if h > 2. and l == 0:  # posts and a lintel round the hole
                        u = d / long
                        for e in (-1, 1): g = p + u * e * (w_ / 2 - .35); k.block(g[0], g[1] - .1, g[2], .7, h * (1. if e < 0 else rng.uniform(.7, 1.)), .45, q, turn=-turn, cell=20.)
                        k.block(p[0], p[1] - .1, p[2], w_, 1.05, .42, q, turn=-turn, cell=20.); k.block(p[0], p[1] + h * .62, p[2], w_ * .96, .5, .4, q * .95, turn=-turn, cell=20.)
                    else: k.block(p[0], p[1] - .1, p[2], w_, h, .45, q, turn=-turn, cell=20.)
                    if l == 0 and rng.random() < .25:
                        for _ in range(3): g = p + d / long * rng.uniform(-w_ / 2, w_ / 2); k.pipe(g + (0, h * .6, 0), g + (rng.normal(0, .3), h + rng.uniform(.5, 1.4), rng.normal(0, .3)), .035, trim * .6, 3)
            elif style == 'ruin':
                for i in range(max(1, int(long / 4))):
                    if rng.random() < .35 or (l == 2 and i % 2): continue
                    p = a + d * rng.random(); k.block(p[0], p[1] - .2, p[2], rng.uniform(1.2, 2.6), rng.uniform(.6, 1.7), rng.uniform(.8, 1.3), wall * rng.uniform(.8, 1.15), turn=-turn + rng.uniform(-.3, .3), cell=20.)
            elif l < 2:  # smaller than a pixel from farther
                k.block(mid[0], mid[1] - .1, mid[2], long + .1, .55, .45, wall * .92, turn=-turn, made=PAVED if style != 'plant' else SOLID, cell=40.)  # kerb
                if style != 'town' and l < 2:
                    c = trim if style == 'plant' else wall * .8
                    for h in ((1.35, .95) if l == 0 else (1.35,)): k.pipe(a + (0, h, 0), b + (0, h, 0), .05 if l == 0 else .1, c, 4)
                    if l == 0:
                        for i in range(int(long / 2.6) + 1): p = a + d * i * 2.6 / long; k.pipe(p + (0, .4, 0), p + (0, 1.35, 0), .05, c, 4)
            continue
        _, p, what, s, area = th; rng = np.random.default_rng(s); x, y, z = p; w = wall * rng.uniform(.92, 1.06); turn = 0. if s % 2 else 1.5708; c, sn = math.cos(turn), math.sin(turn); at = lambda u, v: (x + u * c - v * sn, z + u * sn + v * c)
        if style in ('castle', 'ruin'):
            if style == 'castle' and what > 1: continue
            for _ in range(7 if l == 0 else 4 if l == 1 else 2): k.block(x + rng.normal(0, 1.8), y - .2, z + rng.normal(0, 1.8), rng.uniform(.7, 2.4), rng.uniform(.4, 1.3), rng.uniform(.7, 1.7), wall * rng.uniform(.75, 1.12), turn=rng.uniform(0, 3), cell=20.)
            continue
        if style == 'worn' and what in (1, 3):  # the bare steel frame of a storey that is gone
            nx, nz, h = int(rng.integers(2, 4)), 2, 3.6; steel = np.array((.20, .13, .10)) * rng.uniform(.8, 1.2)
            for i in range(nx + 1):
                for j in range(nz + 1):
                    u, v = at((i - nx / 2) * 4., (j - nz / 2) * 4.)
                    if rng.random() < .85: k.pipe((u, y, v), (u + rng.normal(0, .12), y + h * (1. if rng.random() < .7 else rng.uniform(.3, .8)), v + rng.normal(0, .12)), .16, steel, 4)
                    for g in (((i + 1, j) if i < nx else None), ((i, j + 1) if j < nz else None)):
                        if g and l < 2 and rng.random() < .75: e, o = at((g[0] - nx / 2) * 4., (g[1] - nz / 2) * 4.); k.pipe((u, y + h, v), (e, y + h * (1. if rng.random() < .8 else .2), o), .13, steel, 4)
            for _ in range(5 if l == 0 else 2): k.block(x + rng.normal(0, 3.), y - .15, z + rng.normal(0, 3.), rng.uniform(.8, 3.), rng.uniform(.3, .9), rng.uniform(.7, 2.), w * rng.uniform(.8, 1.1), turn=rng.uniform(0, 3), cell=20.)
        elif style == 'worn' and what == 2:  # rubble with a fallen slab
            for _ in range(9 if l == 0 else 5 if l == 1 else 2): k.block(x + rng.normal(0, 2.4), y - .2, z + rng.normal(0, 2.4), rng.uniform(.8, 3.2), rng.uniform(.5, 1.6), rng.uniform(.8, 2.4), w * rng.uniform(.75, 1.12), turn=rng.uniform(0, 3), cell=20.)
        elif what in (0, 3): # air plant: machines in a row on one plinth, a duct along them, fans on top
            k.block(x, y, z, 12.5, .3, 7., wall * .85, turn=turn, made=PAVED, cell=20.)
            for i in (-1, 0, 1):
                u, v = at(i * 4., -.9); k.block(u, y + .3, v, 3.3, 2.3, 3.2, w, turn=turn, cell=20.)
                if l < 2: k.drum(u, y + 2.6, v, [(0, 1.15), (.45, 1.15), (.45, .95), (.2, 0)], shade, 14); g, h = at(i * 4., .75); [k.block(g, y + .7 + j * .38, h, 2.6, .16, .12, shade, turn=turn, made=THIN, cell=20.) for j in range(4 if l == 0 else 0)]
            u, v = at(0, 2.); k.block(u, y + .5, v, 11.6, 1., 1.1, (.55, .56, .56), turn=turn, made=THIN, cell=20.)
            if style == 'plant':
                u, v = at(8.4, 0); k.drum(u, y, v, [(0, 1.7), (4.6, 1.7), (5.2, .9), (5.3, 0)], w * 1.05, 14)
        elif what == 1 and style not in ('town', 'worn'): # aerials in a fenced yard
            hs = [rng.uniform(9, 15) for _ in range(3)]; fence(x, z, y, 6., 4.5, turn)
            for i, h in enumerate(hs):
                u, v = at((i - 1) * 3.6, (i % 2 - .5) * 3); k.pipe((u, y, v), (u, y + h, v), .16, (.55, .55, .53), 6)
                if l < 2:
                    for j in range(3): k.pipe((u, y + h * .75, v), (u + 1.9 * math.cos(j * 2.094), y, v + 1.9 * math.sin(j * 2.094)), .035, shade, 3)
                    for j in range(4): k.block(u, y + h * (.5 + .13 * j), v, 2.2 - .4 * j, .09, .09, (.55, .55, .53), turn=turn, made=THIN, cell=20.)
            u, v = at(3.6, -2.4); k.block(u, y, v, 2.4, 2.2, 1.6, w, turn=turn, cell=20.)
        elif what == 2 and style not in ('town', 'worn'): # two dishes and their hut
            a = -.8; u, v = at(-3.4, 0); dish(u, y, v, 2.6, a); u, v = at(3.2, 1.5); dish(u, y, v, 1.7, a); u, v = at(2.6, -3.); k.block(u, y, v, 4., 2.5, 2.6, w, turn=turn, cell=20.); k.block(u, y + 2.5, v, 4.3, .2, 2.9, trim, turn=turn, cell=20.)
        elif what in (1, 2, 4): # stair house with door and lamp, water tank beside it
            k.block(x, y, z, 5.2, 3.2, 4., w, turn=turn, cell=20.); k.block(x, y + 3.2, z, 5.7, .25, 4.5, trim, turn=turn, cell=20.); u, v = at(0, 2.03); k.block(u, y, v, 1.2, 2.3, .12, shade, turn=turn, made=THIN, cell=20.)
            u, v = at(5., 0); k.drum(u, y, v, [(0, 1.5), (2.6, 1.5), (3.1, .8), (3.2, 0)], w * 1.05, 14)
        elif l < 2: # hatch with vents
            k.block(x, y, z, 2., .6, 2., trim, turn=turn, cell=20.); [k.drum(*np.insert(np.array(at(1.9, i * .9)), 1, y), [(0, .28), (.9, .28), (.9, .45), (1.2, .3), (1.25, 0)], w, 8) for i in (-1, 1)]
    if not k.p: k.block(things[0][1][0], things[0][1][1] - .6, things[0][1][2], .3, .3, .3, wall, cell=40.)
    return k
