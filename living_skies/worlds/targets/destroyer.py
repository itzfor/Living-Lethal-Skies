# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The Aegis destroyer (missions 1, 3, 4, 17): deck rails, launcher hatches, rafts, boats, search radar (the landing circle is in the game's own picture), aerials. Hull = piece 1."""
MARK = '339a2101f3'
HAZE, DECK, PALE = (.33, .35, .36), (.17, .18, .185), (.55, .55, .53)
def build(t):
    main = [k for k in (1, 2, 3, 4, 11, 34, 35, 142, 144, 145, 147, 148, 149, 150) if k in t.face]
    clear = lambda x, a: (t.top(x, a, main) or 0) - (t.top(x, a, (1,)) or 99) < .25   # nothing stands on the deck there
    def hull(l):
        k = Kit(l); at = np.arange(-75.4, 73., 2.4 if l == 0 else 4.8)
        if l < 2:
            for s in (-1, 1):
                pts = [t.edge(a, (1,), s, 13., .25, 5.) for a in at]; pts = [f(e[0], e[1], a) for e, a in zip(pts, at) if e]
                for a, b in zip(pts, pts[1:]):
                    if np.linalg.norm(b - a) > 6.5: continue
                    for h in ((1.1, .7, .35) if l == 0 else (1.05,)): k.pipe(a + (0, h, 0), b + (0, h, 0), .028 if l == 0 else .06, PALE, 4)
                    if l == 0: k.pipe(a, a + (0, 1.1, 0), .035, PALE, 4)
        if l == 2: return k
        rafts = 0
        for s in (-1, 1):
            for a in np.arange(-30., 34., 1.9):  # raft drums in their cradles along the side, where the deck is free
                e = t.edge(a, (1,), s, 13., 1.0, 5.)
                if not e or not clear(e[0], a) or int((a + 30) // 7.6) % 2: continue
                k.turned(f(e[0], e[1] + .95, a - .7), (0, 0, -1), [(0, .1), (.08, .36), (1.3, .36), (1.38, .1)], WHITE, SOLID, 0, (10, 6)[l]); k.block(e[0], e[1], -a, .5, .62, .9, HAZE, made=THIN, cell=20.); rafts += 1
            for a in (-44., 52., 66., -73.):  # bollards
                e = t.edge(a, (1,), s, 13., .8, 5.)
                if e:
                    for u in (-.4, .4): k.drum(e[0], e[1], -a + u, [(0, .17), (.55, .16), (.55, .24), (.65, .2), (.65, 0)], DARK, 7)
        for a, x in ((56., -1.1), (56., 1.1)):  # anchor winches and chains
            h = t.top(x, a, (1,))
            if h: k.drum(x, h, -a, [(0, .6), (.35, .6), (.35, .35), (.9, .35), (.9, .55), (1.05, .5), (1.05, 0)], STEEL, 10); k.pipe(f(x, h + .15, a), f(x * .8, (t.top(x * .8, a + 8, (1,)) or h) + .1, a + 8), .09, DARK, 4)
        # a rubber boat with its crane on the starboard side, torpedo tubes on both
        for s in (-1, 1):
            a = next((a for a in np.arange(-32., -12., 1.) if all(clear(s * x, a + u) for x in (7.2, 9.) for u in (-3, 0, 3))), None)
            if a is None: continue
            h = t.top(s * 8., a, (1,))
            if s > 0:
                for w_ in (-.75, .75): k.pipe(f(8. + w_, h + 1.1, a - 3.), f(8. + w_ * .95, h + 1.1, a + 2.), .3, (.10, .10, .11), 8); k.pipe(f(8. + w_ * .95, h + 1.1, a + 2.), f(8., h + 1.35, a + 3.4), .28, (.10, .10, .11), 8)
                k.block(8., h + .55, -(a - .3), 1.3, .4, 5., (.45, .16, .05), cell=20.); k.block(8., h, -(a - 1.5), 1., .6, .3, HAZE, cell=20.); k.block(8., h, -(a + 1.2), 1., .6, .3, HAZE, cell=20.)
                k.pipe(f(6.7, h, a), f(6.7, h + 3.6, a), .2, HAZE, 7); k.pipe(f(6.7, h + 3.6, a), f(9., h + 4.3, a), .15, HAZE, 6)
            else:
                k.block(-8., h, -a, 1., .7, 1.2, HAZE, cell=20.)
                for q in ((-.3, .95), (.3, .95), (0, 1.45)): k.turned(f(-8. + q[0], h + q[1], a - 1.7), (0, 0, -1), [(0, .1), (0, .26), (3.4, .26), (3.4, .1)], HAZE, SOLID, 0, 8)
        return k
    def cells(piece):
        def shape(l):  # lids of the upright launchers
            k = Kit(l); w = t.face[piece].reshape(-1, 3); lo, hi = w.min(0), w.max(0); nx, nz = 4, max(4, int((hi[2] - lo[2]) / 1.35)); sx, sz = (hi[0] - lo[0] - .6) / nx, (hi[2] - lo[2] - .6) / nz
            if l == 2: return k
            for i in range(nx):
                for j in range(nz):
                    if t.top(lo[0] + .3 + (i + .5) * sx, -(lo[2] + .3 + (j + .5) * sz), (piece,)) is None: continue
                    k.block(lo[0] + .3 + (i + .5) * sx, hi[1], lo[2] + .3 + (j + .5) * sz, sx * .86, .07, sz * .86, np.array(HAZE) * (.85 if (i + j) % 2 else 1.), cell=20.)
            return k
        return shape
    def bridge(l):  # on the roof of the wheelhouse (150: the director's platform)
        k = Kit(l); y = lambda x, a: t.top(x, a, (149, 150, 148))
        if l == 2: return k
        for s in (-1, 1):
            h = y(s * 4.2, 24.5)
            if h: k.drum(s * 4.2, h, -24.5, [(0, .35), (.5, .35), (.5, .75), (1.1, .9), (1.7, .7), (2., .1)], WHITE, 12)
            h = y(s * 4.3, 16.6)
            if h: k.pipe(f(s * 4.3, h, 16.6), f(s * 5.1, h + 8.5, 16.0), .05, PALE, 4)
        h = y(0, 25.)
        if h: k.pipe(f(0, h, 25.), f(0, h + 1.3, 25.), .12, HAZE, 6); k.block(0, h + 1.3, -25., 2.6, .28, .3, WHITE, made=THIN, cell=20.)
        w = t.face[149].reshape(-1, 3); lo, hi = w.min(0), w.max(0); c = [np.array(p) for p in ((lo[0] + .3, hi[1], lo[2] + .3), (hi[0] - .3, hi[1], lo[2] + .3), (hi[0] - .3, hi[1], hi[2] - .3), (lo[0] + .3, hi[1], hi[2] - .3))]
        for a, b in zip(c, c[1:] + c[:1]):
            for h in ((1., .5) if l == 0 else (1.,)): k.pipe(a + (0, h, 0), b + (0, h, 0), .028 if l == 0 else .05, PALE, 4)
            for u in (np.arange(0, 1, .2) if l == 0 else ()): k.pipe(a + (b - a) * u, a + (b - a) * u + (0, 1., 0), .035, PALE, 4)
        return k
    def mast(l):
        k = Kit(l); w = t.face[142].reshape(-1, 3); high = w[:, 1].max()
        if l == 2: return k
        for h, wide in ((25.4, 6.4), (31., 7.6)):  # aerials hanging from the yards, a lamp, signal lines
            near_ = w[np.abs(w[:, 1] - h) < 1.2]; z = near_[:, 2].mean() if len(near_) else -16.
            for x in np.arange(-wide, wide + .1, 1.6 if l == 0 else 3.2): k.pipe((x, h - .8, z), (x, h + 1.1, z), .06, WHITE, 4)
            if l == 0:
                for s in (-1, 1): k.pipe((s * wide * .8, h, z), (s * 5.5, 16.6, -14.2), .025, DARK, 3)
        k.block(0, high - 9., -17.8, 3.4, .5, .5, WHITE, made=THIN, cell=20.)
        return k
    def funnel(piece):
        def shape(l):
            k = Kit(l); w = t.face[piece].reshape(-1, 3); lo, hi = w.min(0), w.max(0)
            if l == 2: return k
            for s in (-1, 1):  # grilles and ladders on both sides, found by coming in from the side
                for z in np.linspace(lo[2] + 2.2, hi[2] - 2.2, 4):
                    x = next((x for x in np.arange(hi[0] + .2, 0, -.05) if (t.top(s * x, -z, (piece,)) or 0) > 12.6), None)
                    if x is None or x > 6.: continue
                    k.block(s * (x + .02), 11.2, z, .18, 1.2, 1.3, DARK, made=THIN, cell=20.)
                    if l == 0:
                        for h in np.arange(11.35, 12.4, .24): k.block(s * (x + .1), h, z, .12, .07, 1.3, HAZE, made=THIN, cell=20.)
            top = t.top(0, -(lo[2] + hi[2]) / 2, (piece,)) or hi[1]
            for s in (-1, 1): k.pipe((s * 1.5, top - .3, hi[2] - 1.5), (s * 1.9, top + 5.5, hi[2] - 1.2), .045, PALE, 4)
            return k
        return shape
    t.part(1, hull); t.part(34, cells(34)); t.part(35, cells(35)); t.part(149, bridge); t.part(142, mast); t.part(3, funnel(3)); t.part(4, funnel(4))
