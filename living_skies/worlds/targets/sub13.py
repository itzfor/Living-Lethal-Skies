# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 13: the submarines. The hull is round, so all is put by hand: a dark walkway from sail to bow, missile hatches in two rows, round hatches, bollards, safety lines, and on the sail masts, a radar, a lamp.
In the plan's axes the bow is at z -88, the sail at 0 to 22, the fin astern at +75."""
MARK = 'e01f54802a'
COPIES = True
RIM, LID, WALK, PALE, DARK = (.17, .18, .19), (.24, .255, .265), (.115, .12, .125), (.52, .52, .49), (.12, .125, .13)
def build(t):
    main = max(t.face, key=lambda k: np.ptp(t.face[k].reshape(-1, 3)[:, 2])); top = lambda x, z: t.top(x, -z, (main,)); every = tuple(t.face); own = [k for k in t.face]
    print('hull', main, 'stern', top(0, -76.), 'middle', top(0, 40.), 'sail', t.top(0, 0., every), [(k, t.face[k].reshape(-1, 3).min(0).round(1).tolist(), t.face[k].reshape(-1, 3).max(0).round(1).tolist()) for k in own])
    def lie(k, x, z, rows, colour, seg=14):
        """a round thing flat on the bent hull: along the hull's own upward direction there"""
        e = .5; h = top(x, z); g = [top(x + e, z), top(x - e, z), top(x, z + e), top(x, z - e)]
        if h is None or None in g: return False
        n = np.array([-(g[0] - g[1]), 2 * e, -(g[2] - g[3])]); n /= np.linalg.norm(n)
        if n[1] < .75: return False
        k.turned((x, h, z), n, rows, colour, SOLID, 0, max(6, seg >> k.level)); return True
    def hull(l):
        k = Kit(l); made = 0; zs = np.arange(-82., -8., 1.5 if l == 0 else 4.5)
        for a, b in zip(zs, zs[1:]):  # the walkway follows the hull
            for x0, x1 in ((-1.1, 0.), (0., 1.1)):
                q = [(x, top(x, z), z) for x, z in ((x0, a), (x1, a), (x1, b), (x0, b))]
                if all(v[1] is not None for v in q): k.sheet([np.array((v[0], v[1] + .07, v[2])) for v in q], WALK, made=SOLID)
        for z in np.arange(-52., -17., 4.6):  # missile hatches
            for x in (-3.1, 3.1): made += lie(k, x, z, [(-.25, 1.62), (.16, 1.62), (.2, 1.5), (.2, 0.)], RIM, 18); lie(k, x, z, [(.15, 1.38), (.3, 1.3), (.34, 0.)], LID, 18)
        if l < 2:
            for z in (-60., -68., 34., 47.): lie(k, 0., z, [(-.2, .62), (.32, .62), (.36, .5), (.36, 0.)], RIM, 12)
            for z in (-74., -57., 30., 56.):
                for x in (-1.9, 1.9):
                    for u in (-.45, .45): lie(k, x, z + u, [(-.2, .17), (.5, .16), (.5, .24), (.6, .2), (.6, 0.)], DARK, 7)
            for s in (-1, 1):  # safety lines on thin posts beside the walkway
                pts = [np.array((s * 1.35, top(s * 1.35, z), z)) for z in np.arange(-80., -9., 3.) if top(s * 1.35, z) is not None]
                for a, b in zip(pts, pts[1:]): k.pipe(a + (0, 1., 0), b + (0, 1., 0), .03 if l == 0 else .06, PALE, 4)
                if l == 0:
                    for a in pts: k.pipe(a - (0, .1, 0), a + (0, 1., 0), .035, PALE, 4)
        print('hatches', made, 'level', l); return k
    t.part(main, hull)
    # On the sail: each mast stands on the piece under it (the game's own masts are thin and at x 0).
    for x, z, high, what in ((.0, 8., 5.5, 'radar'), (-.7, 17.5, 7.5, 'whip'), (.3, 4.5, 3.6, 'scope'), (.5, 19.5, 2.2, 'lamp')):
        best = max(((t.top(x, -z, (p,)), p) for p in own if p != main and np.ptp(t.face[p].reshape(-1, 3)[:, 0]) > 1.5 and t.top(x, -z, (p,)) is not None), default=None)
        if not best: print('no room', what); continue
        h, p = best; print(what, 'on', p, round(h, 1))
        def mast(l, x=x, z=z, h=h, high=high, what=what):
            k = Kit(l); g = np.array((x, h, z)); u = np.array((0, 1., 0)); k.pipe(g - u * .3, g + u * high, dict(radar=.2, whip=.05, scope=.16, lamp=.09)[what], RIM, 8)
            if what == 'radar': k.block(x, h + high, z, 2.6, .55, .35, LID, turn=.5, cell=20.)
            if what == 'scope': k.block(x, h + high, z, .42, .6, .42, DARK, cell=20.)
            if what == 'lamp': k.lamp(x, h + high + .15, z, .16, (1., .75, .4))
            return k
        t.part(p, mast)
