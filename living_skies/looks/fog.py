# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""fog.py: the game's own fog on its land, from logs of games started with PS2X_FOG_LOG=1 (missions 4, 12: =2) -> the line "fog =" of each looks/mission<NN>.txt.
It depends only on how far ahead a place is (not on height or time): how much is still seen, 0..1, every 300 m. Usage: python fog.py [write] <log> ..."""
import sys, re, os, numpy as np
D = {}; args = sys.argv[1:]; write = args[0] == 'write'
for f in args[write:]:
    for l in open(f, errors='ignore'):
        p = l.split()
        if l.startswith('[fog] ') and len(p) == 7: D.setdefault(int(p[1]), []).append((float(p[2]), float(p[3])))
        elif l.startswith(('[fogged] 12 ', '[fogged] 4 ')) and ' texture 2240 blend 0 ' in l: D.setdefault(int(p[1]), []).append((float(p[2]), float(p[3])))
for m in sorted(D):
    z, f = np.array(D[m]).T; s = z < 9300; z, f = z[s], f[s]; k = np.arange(32) * 300.; X = np.maximum(0, 1 - abs(z[:, None] - k) / 300); w = np.ones(len(z))
    for _ in range(4):  # a few places are cut at the edge of the view and tell something else
        smooth = np.diff(np.eye(32), 2, axis=0) * .5; v = np.linalg.lstsq(np.vstack([X * w[:, None], smooth]), np.concatenate([f * w, np.zeros(30)]), rcond=None)[0]; w = 1. * (abs(X @ v - f) < 4)
    v[k > z.max() + 150] = 0; v = np.clip(v / 255, 0, 1); v = np.minimum.accumulate(np.where(v > .995, 1, np.where(v < .006, 0, v))); v[:2] = 1
    e = abs(X @ v * 255 - f); print(m, len(z), 'off by %.1f, 95%%: %.1f of 255; far %.0f' % (np.median(e), np.percentile(e, 95), z.max()), v[::3].round(2))
    if write:
        p = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'textures', 'remaster', 'looks', f'mission{m:02}.txt'); line = 'fog = ' + ' '.join('%.3g' % q for q in v)
        if m == 2: print('gs_hw_look.inl:', line)
        else:
            t = open(p, newline='').read(); nl = '\r\n' if '\r\n' in t else '\n'; t = re.sub(r'(?m)^fog = .*?\r?\n', '', t); open(p, 'w', newline='').write(t.rstrip('\r\n') + nl + line + nl)
