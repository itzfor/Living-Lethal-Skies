# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The carrier (missions 1, 11, 17, 20): parked planes, tractors, a crane, nets and rails along the edge, rafts. The catapults, the angled deck and the lifts stay free."""
MARK = 'd7987d7026'
# ALSO: mission 17's own enemy carrier; compared triangle by triangle: only the number painted on deck and tower differs
ALSO = ['9f3e88e06e']
exec(open(os.path.join(os.path.dirname(PLAN), 'jets.py')).read()); sys.path.insert(0, os.path.join(here, '..', 'models')); import planes  # the game's own F-14 and F/A-18, wings swept or folded
PALE = (.52, .53, .52)
def build(t):
    y = lambda x, a: t.top(x, a, (1,))
    def deck(l):
        k = Kit(l); spots = [(29.5, -135., -1.15, 'FA18E'), (30.5, -123., -1.15, 'FA18E'), (31., -1., -1.35, 'FA18E'), (31., 9.5, -1.35, 'FA18E'), (31., 41., -1.2, 'F14D'), (31., 55., -1.2, 'F14D'), (30., 67.5, -1.2, 'FA18E')]
        for x, a, turn, name in spots:
            h = [y(x + u, a + v) for u, v in ((0, 0), (-5, 3), (4, -2))]
            if None in h or max(h) - min(h) > .4: print('no room', x, a, h); continue
            planes.put(k, name, (x, h[0], -a), turn, True, True)
        for x, a, turn in ((22.5, -30., .3), (22.8, -24., .1), (21.5, -112., .5), (24., 30., 1.2)):
            h = y(x, a)
            if h: tractor(k, l, x, h, a, turn)
        h = y(34.5, -96.)  # the yellow crane behind the island
        h = y(24.5, -80.)
        if h:
            k.block(25.5, h + .5, 79., 2.6, 1.6, 6.5, (.55, .38, .06), cell=20.); k.block(25.5, h, 79., 2.8, .7, 5., DARK, made=THIN, cell=20.)
            if l < 2: k.pipe(f(25.5, h + 2., -76.5), f(25.5, h + 6.8, -84.5), .28, (.55, .38, .06), 6); k.pipe(f(25.5, h + 6.8, -84.5), f(25.5, h + 3.5, -84.5), .05, DARK, 4)
        if l == 2: return planes.corners(k)
        at = np.arange(-163., 160., 3.2)
        for s in (-1, 1):
            e = [t.edge(a, (1,), s, 41., .0, 17.) for a in at]; e = [None if q is None else f(q[0], q[1], a) for q, a in zip(e, at)]
            for i, (a, b) in enumerate(zip(e, e[1:])):
                if a is None or b is None or np.linalg.norm(b - a) > 4.6: continue
                out = np.array([s * 1.5, -.75, 0]); k.sheet([a + (0, -.35, 0), b + (0, -.35, 0), b + out, a + out], (.13, .135, .14), MESH)  # the net beside the deck
                k.pipe(a + out, b + out, .06, PALE, 4)
                if l == 0: k.pipe(a + (0, -.35, 0), a + out, .05, PALE, 4)
                if l == 0 and i % 7 in (2, 3): k.turned(a + out * .55 + np.array([0, -1.0, 0]), (0, 0, 1), [(0, .1), (.08, .36), (1.3, .36), (1.38, .1)], WHITE, SOLID, 0, 8)
        return planes.corners(k)
    def island(l):
        k = Kit(l); top = lambda x, a: t.top(x, a, (17,))
        if l == 2: return k
        for a in (-62., -57., -45., -41.):
            for x in (26.5, 35.):
                h = top(x, a)
                if h and h > 30.:
                    if a in (-57.,): k.drum(x, h, -a, [(0, .3), (.7, .3), (.7, .95), (1.5, 1.25), (2.3, .95), (2.8, .1)], WHITE, 12)
                    else: k.pipe(f(x, h, a), f(x * 1.02, h + 5., a - .5), .05, PALE, 4)
        for h in (26.5, 30.):  # doors' lamps and air grilles on the deck side
            for a in np.arange(-64., -42., 3.4):
                x = next((x for x in np.arange(22., 31., .1) if (top(x, a) or 0) > h + 1.5), None)
                if x: k.block(x - .03, h, -a, .12, .9, 1.4, DARK, made=THIN, cell=20.)
        return k
    t.part(1, deck); t.part(17, island)
