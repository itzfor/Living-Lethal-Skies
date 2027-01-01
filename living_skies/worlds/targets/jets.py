# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Things for decks and aprons: a parked jet with folded wings, tow tractor. exec'd by plans after make_targets.py's Kit."""
JET, JETDARK, JETGLASS = (.40, .415, .425), (.30, .31, .32), (.035, .045, .05)
def jet(k, l, x, y, ahead, turn, fold=True):
    """17 m long, nose toward 'turn' (0 = ahead)"""
    c, s = math.cos(turn), math.sin(turn); P = lambda u, h, v: np.array([x + u * c + v * s, y + h, -(ahead + v * c - u * s)])
    rows = [(8.6, .08, 1.75, .08), (6.6, .42, 1.72, .42), (4.2, .62, 1.85, .62), (1.2, 1.25, 1.75, .66), (-3.5, 1.35, 1.70, .62), (-7.2, 1.15, 1.72, .50)]
    for (v0, w0, h0, d0), (v1, w1, h1, d1) in zip(rows, rows[1:]):
        k.hexa([P(-w0, h0 - d0, v0), P(w0, h0 - d0, v0), P(w1, h1 - d1, v1), P(-w1, h1 - d1, v1)], [P(-w0 * .55, h0 + d0, v0), P(w0 * .55, h0 + d0, v0), P(w1 * .55, h1 + d1, v1), P(-w1 * .55, h1 + d1, v1)], JET, SOLID, 0, 20., bottom=True)
    if l < 2: k.hexa([P(-.42, 2.3, 5.6), P(.42, 2.3, 5.6), P(.5, 2.35, 2.2), P(-.5, 2.35, 2.2)], [P(-.2, 2.55, 5.1), P(.2, 2.55, 5.1), P(.28, 3.0, 3.2), P(-.28, 3.0, 3.2)], JETGLASS, GLASS, 0, 20.)
    for e in (-1, 1):
        k.sheet([P(e * 1.1, 1.9, 1.8), P(e * 4.1, 1.95, -1.2), P(e * 4.1, 1.95, -3.1), P(e * 1.1, 1.9, -3.4)], JET, SOLID)
        k.sheet([P(e * 4.1, 1.95, -1.2), P(e * (3.7 if fold else 6.6), 4.1 if fold else 1.95, -1.9), P(e * (3.7 if fold else 6.6), 4.1 if fold else 1.95, -3.0), P(e * 4.1, 1.95, -3.1)], JET, SOLID)
        k.sheet([P(e * 1.0, 2.1, -3.6), P(e * 1.9, 4.75, -5.9), P(e * 1.9, 4.75, -7.0), P(e * 1.0, 2.1, -6.6)], JETDARK, SOLID)
        k.sheet([P(e * 1.1, 1.7, -5.8), P(e * 3.3, 1.7, -7.6), P(e * 3.3, 1.7, -8.6), P(e * 1.1, 1.7, -7.6)], JET, SOLID)
        if l < 2:
            k.turned(P(e * .52, 1.7, -7.1), -(P(0, 0, 1) - P(0, 0, 0)), [(0, .5), (1.3, .42), (1.3, .3), (.7, .25), (.7, 0)], DARK, METAL, 0, 9); k.pipe(P(e * 1.3, 1.2, -1.6), P(e * 1.5, .4, -1.6), .09, WHITE, 5); k.turned(P(e * 1.4, .38, -1.6), P(1, 0, 0) - P(0, 0, 0), [(0, 0), (0, .38), (.25, .38), (.25, 0)], DARK, METAL, 0, 9)
    if l < 2: k.pipe(P(0, 1.2, 5.6), P(0, .3, 5.8), .08, WHITE, 5); k.turned(P(-.12, .3, 5.8), P(1, 0, 0) - P(0, 0, 0), [(0, 0), (0, .3), (.24, .3), (.24, 0)], DARK, METAL, 0, 8)


def tractor(k, l, x, y, ahead, turn=0., colour=(.55, .38, .06)):
    k.block(x, y + .35, -ahead, 1.8, .75, 3.4, colour, turn=turn, cell=20.)
    if l < 2: k.block(x, y + 1.1, -ahead, 1.4, .3, 1.0, DARK, turn=turn, cell=20.); k.block(x, y, -ahead, 2.0, .6, .8, DARK, turn=turn, made=THIN, cell=20.)
