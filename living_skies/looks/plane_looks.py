# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""First values of the plane light for every mission, out of the mission's own colours (looks/mission<NN>.txt): prints the [mission N] parts for looks/plane.txt.
What the sun, the rim, the horizon and the mirrors are worth depends on the weather (KIND). Exposures: tests/tone_all.py measures them against the picture before."""
import os, numpy as np
HERE = os.path.dirname(os.path.abspath(__file__)); LOOKS = os.path.join(HERE, '..', '..', 'textures', 'remaster', 'looks')
D = dict(skyTop=(.27, .44, .67), skyLow=(.62, .715, .80), haze=(.735, .695, .635), hazeSun=(.86, .79, .69), glow=(1, .88, .68), shade=(.435, .455, .49), objSun=(.62, .59, .54), objBelow=(.16, .11, .075))  # mission 2
#            sky  ground sun  rim  horizon
KIND = dict(clear=(.34, .20, 1.30, .22, .40), hazy=(.34, .24, 1.10, .28, .45), low=(.32, .22, 1.35, .45, .60), cloud=(.42, .20, .45, .12, .25), storm=(.40, .16, .12, .10, .16), night=(.22, .08, .16, .14, .05), ember=(.24, .16, .30, .35, .25))
OF = {1: ('clear', 'clear midday over the open sea'), 2: ('hazy', 'dusty desert morning'), 3: ('cloud', 'islands under grey cloud'), 4: ('low', 'canyon at sunset'), 6: ('clear', 'mountains, sun between clouds'), 7: ('storm', 'violet thunderstorm'),
      8: ('night', 'clear night'), 9: ('cloud', 'snow, grey-white'), 10: ('low', 'burning orange evening'), 11: ('cloud', 'teal, closed sky'), 12: ('storm', 'dark storm in the canyon'), 13: ('night', 'midnight with northern lights'),
      14: ('cloud', 'pink-white dawn under cloud'), 15: ('ember', 'midnight, dark red sky'), 16: ('low', 'brown dusty evening'), 17: ('clear', 'blue, broken cloud'), 18: ('cloud', 'pale yellowish fog'), 20: ('night', 'dark blue night')}


def look(m):
    out = {k: np.array(v, float) for k, v in D.items()}; f = os.path.join(LOOKS, 'mission%02d.txt' % m)
    for l in open(f, encoding='utf-8') if os.path.exists(f) else ():
        k, _, v = l.partition('#')[0].partition('=')
        if k.strip() in out: out[k.strip()] = np.array([float(x) for x in v.split()[:3]])
    return out


def tint(c, top, power=2.0):  # the looks' colours are screen brightness, the plane's light is real light: squared
    return (c / c.max()) ** power * top


# What lies below: land or sea as planes mirror it (screen brightness before the light); the others: the colour of their stone.
BELOW = {1: (.16, .27, .36), 3: (.20, .28, .33), 4: (.27, .28, .18), 11: (.14, .30, .32), 13: (.30, .42, .52), 16: (.40, .32, .25), 17: (.18, .28, .36), 20: (.16, .24, .36)}


if __name__ == '__main__':
    for m, (kind, what) in OF.items():
        l = look(m); a = KIND[kind]
        rows = dict(planeSky=(tint(l['skyTop'] * .5 / l['skyTop'].max() + l['shade'] * .5 / l['shade'].max(), .66, 1.2), a[0]), planeGround=(tint(l['objBelow'], .56, 1.5), a[1]), planeSun=(tint(l['objSun'], 1), a[2]), planeRim=(tint(l['glow'], 1), a[3]), planeHorizon=(tint(l['skyLow'], 1), a[4]))
        print(f'\n# --- Mission {m}: {what} ---\n[mission {m}]\nplaneFinish  = 1    1.0')
        if m in BELOW: print('mirrorLand   = %.2f %.2f %.2f 1' % BELOW[m])
        for k, (c, s) in rows.items(): print(f'{k:12} = {c[0]:.2f} {c[1]:.2f} {c[2]:.2f} {s:.2f}')
