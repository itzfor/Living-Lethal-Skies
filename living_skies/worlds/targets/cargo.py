# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The big cargo ship (mission 3's six targets): containers on the hatches, lashing bridges, lifeboats, winches, rails. It breaks in two: piece 2 stern, 3 bow."""
MARK = '8f49eaa4e0'
BOXES = [(.30, .085, .055), (.10, .16, .25), (.33, .30, .26), (.12, .20, .15), (.36, .20, .07), (.20, .205, .21), (.24, .11, .09), (.13, .21, .27)]
PAINT = (.46, .46, .44)
def build(t):
    deck = lambda x, a, p: t.top(x, a, (p,))
    hatches = {2: [], 3: []}
    # a hatch is a flat step some 3 m over the deck: found along the middle lines, clear of the house and the small huts
    for p, lo, hi in ((2, -132., 2.), (3, -8., 112.)):
        run = None
        for a in np.arange(lo, hi, .5):
            ys = [deck(x, a, p) for x in (-13, -7, 7.5, 13)]; ok = all(y is not None for y in ys) and max(ys) - min(ys) < .3 and 20. < ys[0] < 23.
            if ok and run is None: run = [a, a, ys[0]]
            elif ok: run[1] = a
            if run and (not ok or a + .5 >= hi):
                if run[1] - run[0] > 13.: hatches[p].append(tuple(run))
                run = None
    print('hatches', hatches)
    def boxes(p):
        def shape(l):
            k = Kit(l); rng = np.random.default_rng(31 + p)
            for a0, a1, y in hatches[p]:
                bays = int((a1 - a0) // 13.2); start = (a0 + a1) / 2 - (bays - 1) * 6.6
                for b in range(bays):
                    a = start + b * 13.2; high = rng.integers(0, 3, 11)
                    for r in range(11):
                        x = (r - 5) * 2.52; h = int(min(max(high[r], high[max(r - 1, 0)]) , 2)) + (1 if rng.random() < .75 else 0)
                        cols = [np.array(BOXES[rng.integers(len(BOXES))]) * rng.uniform(.75, 1.15) for _ in range(3)]
                        if abs(x) > 14.: continue
                        if l == 2:
                            if h: k.block(x, y, -a, 2.44, 2.62 * h, 12.1, cols[0], cell=40.)
                            continue
                        for i in range(h):
                            k.block(x, y + .06 + i * 2.62, -a, 2.44, 2.56, 12.1, cols[i], cell=40.)
                            if l == 0:
                                for e in (-1, 1):
                                    for u in (-.55, .55): k.block(x + u, y + .25 + i * 2.62, -a + e * 6.08, .09, 2.2, .07, cols[i] * .55, made=THIN, cell=40.)
                    if l < 2:  # lashing bridge between the bays
                        for x in np.arange(-13.8, 14., 5.52): k.block(x, y, -(a + 6.6), .28, 4.4, .28, PAINT, made=THIN, cell=40.)
                        for h in (1.9, 4.2): k.block(0, y + h, -(a + 6.6), 28., .16, .8, PAINT, made=THIN, cell=40.)
            return k
        return shape
    def rails(p, lo, hi):
        def shape(l):
            k = Kit(l)
            if l == 2: return k
            for s in (-1, 1):
                pts = [t.edge(a, (p,), s, 24., .45, 14.) for a in np.arange(lo, hi, 4.)]; pts = [f(e[0], e[1], a) for e, a in zip(pts, np.arange(lo, hi, 4.)) if e and e[1] < 21.]
                for a, b in zip(pts, pts[1:]):
                    if np.linalg.norm(b - a) > 6.: continue
                    for h in ((1.15, .75, .38) if l == 0 else (1.1,)): k.pipe(a + (0, h, 0), b + (0, h, 0), .045 if l == 0 else .10, WHITE, 4)
                    for u in ((0, .5) if l == 0 else ()): q = a + (b - a) * u; k.pipe(q, q + (0, 1.15, 0), .05, WHITE, 4)
            return k
        return shape
    def stern(l):
        k = boxes(2)(l)
        # house: from the side view -76..-44, 34 m wide; lifeboats at its sides, lookout wings, aerials
        roof = max(y for y in (t.top(x, a, (2,)) for x in (-6, 0, 6) for a in np.arange(-52., -44., 1.)) if y is not None); front = -44.
        while t.top(0, front, (2,)) is None or t.top(0, front, (2,)) < 30.: front -= .25
        for s in (-1, 1):
            side = next(x for x in np.arange(21., 4., -.1) if (t.top(s * x, -58., (2,)) or 0) > 26.); y = 24.4
            for a in (-54., -64.):
                k.turned(f(s * (side + 1.5), y, a - 4.2), (0, 0, -1), [(0, .1), (.7, 1.05), (2., 1.45), (6.4, 1.45), (7.7, 1.05), (8.4, .1)], (.62, .20, .035), SOLID, 0, (12, 8, 5)[l]); k.block(s * (side + 1.5), y + 1.2, -a, 1.3, .75, 2., (.60, .19, .035), cell=40.)
                if l < 2:
                    for u in (-3., 3.): k.pipe(f(s * side, y - 2.2, a + u), f(s * (side + 1.6), y + 2.6, a + u), .16, WHITE, 6); k.pipe(f(s * (side + 1.6), y + 2.6, a + u), f(s * (side + 1.6), y + 1.2, a + u), .05, DARK, 4)
        for h in (25.5, 28.8, 32.1, 35.4):  # rows of windows on the front
            for x in np.arange(-13.5, 13.6, 2.25 if l < 2 else 27.):
                y = t.top(x, front - .4, (2,))
                if y is None or y < h + 1.6: continue
                if l < 2: k.block(x, h, -(front + .05), 1.05, 1.0, .1, (.03, .045, .055), made=GLASS, cell=40.)
        k.pipe(f(0, roof - .3, -48.), f(0, roof + 7.5, -48.), .28, WHITE, 8)
        if l < 2:
            for h, w_ in ((3., 5.4), (5.4, 3.8)): k.block(0, roof + h, 48., w_, .28, .5, WHITE, made=THIN, cell=40.)
            k.block(0, roof + 7.4, 48., 3.6, .3, .35, (.55, .55, .53), made=THIN, cell=40.)
            for x in (-4.4, 4.4): k.drum(x, roof - .2, 47., [(0, .25), (.9, .25), (.9, .9), (1.7, 1.1), (2.5, .85), (2.9, .1)], WHITE, 12)
            for x in (-7.5, -6., 6., 7.5): k.pipe(f(x, roof - 2., -50.), f(x * 1.04, roof + 5.5, -50.6), .045, WHITE, 4)
        winches(k, l, 2, (-141., -137.)); return join(k, rails(2, -146., 1.)(l))
    def winches(k, l, p, at):
        if l == 2: return
        for a in at:
            for s in (-1, 1):
                y = t.top(s * 7., a, (p,))
                if y is None: continue
                k.turned(f(s * 7. - 1.4, y + .95, a), (1, 0, 0), [(0, .9), (.2, .9), (.2, .5), (2.6, .5), (2.6, .9), (2.8, .9)], (.16, .25, .19), METAL, 0, (12, 7)[l]); k.block(s * 7. + 2., y, -a, 1.1, 1.5, 1.3, (.16, .25, .19), cell=40.)
                e = t.edge(a, (p,), s, 24., 1.4, 12.)
                if e:
                    for u in (-.5, .5): k.drum(e[0], e[1], -a + u, [(0, .26), (.75, .24), (.75, .36), (.9, .3), (.9, 0)], DARK, 8)
    def join(a, b):
        a.p += b.p; a.n += b.n; a.c += b.c; a.m += b.m; a.piece += b.piece; return a
    def bow(l): k = boxes(3)(l); winches(k, l, 3, (118., 124.)); return join(k, rails(3, 2., 114.)(l))
    t.part(2, stern); t.part(3, bow)
