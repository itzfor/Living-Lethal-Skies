# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""The radar vehicle (missions 9, 13, 14, 16): wheels behind the skirts, tracks' links, hatches, lamps, tools, a railing and aerials on the cabin. 1 hull, 2 skirts, 3 gear, 5 cabin."""
MARK = 'd09b399004'
OLIVE, PALE, IRON, RUBBER = (.205, .225, .145), (.25, .27, .18), (.17, .17, .165), (.085, .083, .08)
def build(t):
    def gear(l):
        k = Kit(l)
        for s in (-1, 1):
            for a in np.linspace(-5.2, 3.0, 7):
                k.turned(f(s * 2.9, .82, a), (s, 0, 0), [(0, .74), (.46, .74), (.46, .58), (.40, .52), (.40, .25), (.54, .22), (.54, 0)] if l < 2 else [(0, .74), (.46, .74), (.46, 0)], IRON if l else RUBBER, METAL, 0, (18, 10, 7)[l])
                if l == 0:
                    for j in range(6): u = j * 1.047; k.turned(f(s * 3.3, .82 + .38 * math.sin(u), a + .38 * math.cos(u)), (s, 0, 0), [(0, .06), (.07, .06), (.07, 0)], PALE, METAL, 0, 5)
            if l == 0:
                for a in np.arange(-7.4, 4.8, .34): k.block(s * 3.28, -.03, -a, .14, .09, .2, IRON, made=THIN, cell=20.)
        return k
    def hull(l):
        k = Kit(l); top = lambda x, a: t.top(x, a, (1,))
        if l == 2: return k
        for x, a in ((-1.5, 4.0), (1.5, 4.0), (0, -6.6)):  # hatches
            y = top(x, a)
            if y: k.drum(x, y - .03, -a, [(0, .46), (.13, .46), (.17, .40), (.17, 0)], OLIVE, 14); k.block(x, y + .16, -a, .08, .08, .5, IRON, made=THIN, cell=20.)
        for s in (-1, 1):
            y = top(s * 2.5, 5.1)
            if y: k.turned(f(s * 2.5, y + .24, 5.0), (0, 0, -1), [(-.1, .05), (-.1, .22), (.16, .24), (.16, .2), (.12, 0)], (.5, .5, .45), METAL, 0, 10); k.block(s * 2.5, y, -4.95, .1, .16, .1, IRON, made=THIN, cell=20.)
            y = top(s * 2.6, -5.)
            if y: k.block(s * 2.6, y, 5., .85, .55, 1.5, OLIVE, cell=20.); k.block(s * 2.6, y, 3.1, .5, .62, .75, PALE, cell=20.)
            y = top(s * 2.75, 1.)
            if y: k.pipe(f(s * 2.75, y + .1, -1.2), f(s * 2.75, y + .1, 2.6), .06, (.24, .19, .12), 5); k.block(s * 2.75, y + .04, -2.7, .4, .06, .5, IRON, made=THIN, cell=20.)
        y = top(0, -5.2)
        if y and l == 0:
            for a in np.arange(-5.9, -4.2, .24): k.block(0, y, -a, 2.7, .1, .09, DARK, made=THIN, cell=20.)
        return k
    def cabin(l):
        k = Kit(l); face = t.face[5]; roof = t.top(1.6, 0., (5,)); w = face.reshape(-1, 3)
        if l == 2 or not roof: return k
        lo, hi = -3.6, 2.4; X = 2.35
        c = [f(x, roof, a) for x, a in ((-X, lo), (X, lo), (X, hi), (-X, hi))]
        for a, b in zip(c, c[1:] + c[:1]):  # low railing
            if t.top(*(((a + b) / 2)[[0, 2]] * (1, -1)), (5,)) is None: continue
            k.pipe(a + (0, .55, 0), b + (0, .55, 0), .035, PALE, 4)
            for u in (0, .33, .67): k.pipe(a + (b - a) * u, a + (b - a) * u + (0, .55, 0), .035, PALE, 4)
        for s in (-1, 1):
            k.pipe(f(s * 2.1, roof, -3.3), f(s * 2.3, roof + 3.6, -3.9), .035, DARK, 4); k.block(s * 1.9, roof, -1.4, .7, .3, .9, OLIVE, cell=20.)
            x = next((x for x in np.arange(3.4, 1., -.03) if (t.top(s * x, -.5, (5,)) or 0) > roof - 1.3), None)
            if x:  # doors and air grilles on the sides
                k.block(s * (x - .02), roof - 1.95, 1.4, .1, 1.5, 1.0, PALE, made=THIN, cell=20.)
                if l == 0:
                    for h in np.arange(roof - 1.5, roof - .5, .17): k.block(s * (x + .0), h, -1.1, .1, .07, 1.3, DARK, made=THIN, cell=20.)
        return k
    t.part(1, hull); t.part(3, gear); t.part(5, cabin)
