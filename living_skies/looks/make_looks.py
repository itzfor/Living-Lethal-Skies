# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""make_looks.py [mission ...]: first look files for missions 5..20 from a few colours each (portraits in LIVING_SKIES.md); then tuned by hand in the
game ("look k=v"), so it does not overwrite a file that is there unless the mission is named and FORCE=1."""
import sys, os
import numpy as np
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'textures/remaster/looks')
c = lambda *v: np.array(v, float)
# note; sky overhead, sky low; haze; sun's light and strength; shade; clouds "kind amount wind devils"; ground; more lines
M = {
 5: ('an air base between snowy rock, 06:00: pale pink dawn, dark clouds', c(.40,.36,.44), c(.84,.66,.64), c(.72,.58,.58), c(1.,.76,.64)*.50, c(.42,.40,.46), '2 0.8 14 0', 3, ['sun = 0.62 -0.34 -0.71', 'waves = 0.5 0.3 0.5 1.0']),
 6: ('green-grey mountains with a river, 10:00, cloudy', c(.36,.46,.60), c(.58,.66,.75), c(.53,.60,.68), c(1.,.98,.94)*.46, c(.58,.62,.67), '0 1.25 22 8', '2 0 0 0.7', ['waves = 0.3 0.05 0.3 1.0']),
 7: ('a ruined city on dry ground, 11:00, violet-grey thunderstorm with rain', c(.23,.22,.27), c(.42,.38,.42), c(.36,.33,.355), c(.96,.94,1.)*.24, c(.36,.35,.39), '1 1.0 34 14', '4 0 0 0.5', ['night = 0 0 1.5 1.0', 'gone = 0', 'gradeShade = 1.04 1.04 1.06', 'gradeSun = 0.94 0.95 0.90']),
 8: ('tundra with lakes, 20:00: a clear night', c(.030,.045,.085), c(.075,.10,.16), c(.065,.085,.13), c(.70,.82,1.)*.15, c(.25,.30,.39), '0 0.7 12 4', '2 0 0 0.7', ['night = 1 0 0 0', 'waves = 0.6 0.2 0.3 1.0']),
 9: ('snowy mountains, 10:00, grey-white, snow in the air', c(.52,.545,.57), c(.70,.72,.74), c(.68,.70,.725), c(1.,1.,1.)*.36, c(.50,.52,.55), '2 1.0 26 10', 3, []),
 10: ('brown craters, 17:00: a burning orange evening', c(.70,.36,.12), c(.96,.58,.22), c(.80,.46,.19), c(1.,.66,.34)*.58, c(.42,.31,.24), '0 0.6 14 6', '4 0 0 0.35', ['sun = 0.70 -0.36 -0.62']),
 11: ('sea with a floating base, 11:00, teal under a closed sky', c(.34,.50,.54), c(.56,.72,.75), c(.47,.61,.64), c(.96,1.,.99)*.36, c(.42,.48,.50), '2 0.9 26 10', 2, ['sea = 0.012 0.062 0.070 1.0', 'seaShallow = 0.08 0.26 0.27 0.5']),
 12: ('a canyon in the storm, 18:00, dark grey, wind and rain', c(.24,.235,.23), c(.40,.385,.37), c(.33,.315,.30), c(1.,.93,.85)*.24, c(.35,.34,.335), '1 1.35 38 16', 2, ['night = 0 0 0.7 0.4']),
 13: ('arctic floes at midnight: stars and green northern lights', c(.018,.030,.070), c(.045,.085,.13), c(.040,.070,.105), c(.66,.84,1.)*.16, c(.18,.225,.29), '0 0.35 12 2', 3, ['night = 1 1 0 0', 'waves = 0.6 0.6 1.5 1.0', 'objShade = 0.30 0.35 0.43', 'objSun = 0.30 0.36 0.44']),
 14: ('the tundra at 06:00: pink-white dawn under grey clouds', c(.42,.38,.40), c(.88,.75,.73), c(.68,.575,.555), c(1.,.80,.68)*.46, c(.42,.39,.41), '2 0.9 16 6', 2, ['sun = 0.62 -0.34 -0.71', 'waves = 0.6 0.3 0.5 1.0']),
 15: ('burnt craters at midnight: dark red sky, embers', c(.13,.022,.018), c(.34,.055,.035), c(.24,.045,.035), c(1.,.56,.42)*.30, c(.36,.24,.22), '2 0.9 18 8', '4 0 0 0.7', ['cloudBelow = 0.42 0.10 0.03']),
 16: ('the city of mission 7 at 17:00: brown, dusty air', c(.44,.34,.28), c(.68,.51,.41), c(.60,.45,.36), c(1.,.78,.56)*.42, c(.42,.36,.32), '0 0.8 24 8', 4, ['sun = 0.70 -0.36 -0.62', 'things = 7']),
 17: ('the islands of mission 3, 11:00, blue under broken grey clouds', c(.26,.38,.58), c(.55,.65,.78), c(.49,.585,.70), c(1.,.98,.94)*.48, c(.43,.47,.53), '0 1.3 24 8', 2, ['water = 3', 'things = 3', 'sea = 0.016 0.052 0.085 1.0', 'seaShallow = 0.10 0.24 0.26 0.60', 'waves = 1.05 1.0 0.7 1.0']),
 18: ('the mountains of mission 6, 10:00, browner, pale yellowish fog', c(.50,.505,.47), c(.68,.68,.62), c(.63,.63,.575), c(1.,.98,.88)*.34, c(.60,.60,.55), '3 1.0 16 5', '2 0 0 0.6', ['waves = 0.3 0.05 0.3 1.0']),
 19: ('the air base of mission 5, 06:00, grey-violet, snow in the air', c(.34,.32,.36), c(.52,.49,.53), c(.47,.445,.485), c(1.,.93,.94)*.28, c(.41,.40,.44), '2 1.0 26 10', 3, ['things = 5', 'sun = 0.62 -0.34 -0.71']),
 20: ('the drowned city at 04:00: a dark blue night with stars', c(.020,.030,.080), c(.050,.075,.17), c(.045,.065,.135), c(.68,.80,1.)*.16, c(.17,.205,.285), '0 0.6 16 6', 2, ['night = 1 0 0 0', 'things = 1', 'water = -1', 'sea = 0.004 0.012 0.026 1.0', 'waves = 1.0 0.5 0.35 1.0']),
}
KNEE = {11: .50, 19: .52, 5: .60}  # from which brightness on whites are bent
S = lambda *v: ' '.join(f'{x:.3g}' for x in np.concatenate([np.atleast_1d(np.asarray(a, float)) for a in v]))
def make(m):
    note, top, low, haze, sun, shade, clouds, ground, more = M[m]; dark = low.mean() < .2; closed = clouds[0] != '0'; warm = sun / sun.max()
    far = {7: 24000, 9: 24000, 12: 24000, 16: 26000, 18: 20000, 19: 26000}.get(m, 40000 if closed else 58000); dense = {7: 1.25, 9: 1.3, 12: 1.25, 16: 1.35, 18: 1.6, 19: 1.2}.get(m, .85)
    L = [f'# Mission {m}: {note}. (Values: gs_hw_look.inl.)', f'ground = {ground}', f'clouds = {clouds}', 'devils = 0', 'wind = 0.919 0.394 0 0',
      'skyTop = ' + S(top, 1300), 'skyTopHigh = ' + S(top * (.62 if not closed else .78), 1.8), 'skyLow = ' + S(low, far), 'skyLowHigh = ' + S(low * .94, .8), 'haze = ' + S(haze, .9),
      'hazeSun = ' + S(haze * .55 + warm * haze.max() * .62, dense), 'glow = ' + S(warm, .02 if closed or dark else .06), 'sunLight = ' + S(sun, KNEE.get(m, .72)), 'shade = ' + S(shade, .3 if closed else .55),
      'objSun = ' + S(sun * 1.12), 'objShade = ' + S(shade * c(.93, .97, 1.02)), 'objBelow = ' + S(haze * shade.mean() * .32),
      'gradeShade = ' + S(shade / shade.mean() * (1. if not dark else .92)), 'gradeSun = ' + S(warm / warm.mean() * (1.04 if not dark else .95)),
      'cloudSun = ' + S(warm * (1.02 if closed else 1.3) * (1 if not dark else .20), .9 if not dark else .35), 'cloudHigh = ' + S(top * .5 + shade * .75), 'cloudLow = ' + S(low * .45 + shade * .5), 'cloudBelow = ' + S(haze * .22),
      'ice = ' + S(low * .6 + warm * low.max() * .5, .8), 'beam = ' + S(haze * .75, .28), 'beamSun = ' + S(haze * .6 + warm * haze.max() * .4, .16), 'shaft = ' + S(warm * (1 if not dark else .25)),
      'wispLow = ' + S(haze * 1.15, .14), 'wispCloud = ' + S(np.minimum(low * 1.1, 1), .45)]
    if m in (9, 13, 19): L.append('stone = 0.72 0.75 0.79 1.0')  # snow lies on things
    elif m in (5, 14): L.append('stone = 0.50 0.45 0.42 0.7')
    elif m not in (10, 16): L.append('stone = ' + S(shade * c(.62, .6, .52), .6))
    L += [x for x in more if not x.startswith('gone')]
    if os.path.exists(os.path.join(root, f'water{m:02}.bin')): L.append(f'water = {m}')
    if m == 11: L.append('water = -1')
    if (m in (5, 6, 8, 13, 14, 18)) : L.append('sea = ' + S(top * c(.05, .10, .14), 1.0)); L.append('seaShallow = ' + S(haze * c(.22, .42, .42), .5))
    if m in (8, 13, 20): L += [{8: 'sea = 0.09 0.20 0.30 1.0', 13: 'sea = 0.12 0.28 0.40 1.0', 20: 'sea = 0.07 0.16 0.27 1.0'}[m], 'waves = 0.8 0.6 1.6 1.0']  # nights: water that can be told from nothing
    open(os.path.join(root, f'mission{m:02}.txt'), 'w', newline='\n').write('\n'.join(L) + '\n')
if __name__ == '__main__':
    for m in [int(a) for a in sys.argv[1:]] or M:
        if not os.path.exists(os.path.join(root, f'mission{m:02}.txt')) or os.environ.get('FORCE') == '1': make(m); print('mission', m)
