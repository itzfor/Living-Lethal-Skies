# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""runway_lights.py [picture.png]: lights of the air base of missions 5 and 19 as on a real airfield -> textures/remaster/models/lights5.bin, lights19.bin.
Drawn by gs_hw_runway.inl in place of the game's 530 lamps. Each lamp has one look for who sees it from the south (larger map z) and one for the north:
white edges (yellow over the last 600 m), white centre line and touchdown rows, a green bar at the near end and a red one at the far end, a line of white
approach lights with a crossbar, four PAPI lamps left of the runway (white: above their angle, red: below), blue edges of the taxiways.
File: 'LSL1', count, then for each: x, y, z on the map, angle of a PAPI lamp or 0 (radians), size (metres, half), colour for the south, for the north
(rgb, a: how much of it is seen from the side and from above)."""
import sys, os, json, struct
import numpy as np
from PIL import Image, ImageDraw
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, '..', '..')
WHITE, YELLOW, GREEN, RED, BLUE = (255, 232, 196), (255, 176, 62), (40, 235, 120), (255, 38, 22), (48, 92, 255)
NORTH, SOUTH, GROUND = 7800.4, 10800.4, 19.0  # thresholds, height: from the game's own lamps (tests/runs/o5/ram.bin)
RUNWAYS = ((9830.56, 40.), (10033.46, 25.))   # middle, half width
OFF = (0, 0, 0, 0); lamps = []


def lamp(x, z, south, north, size=.55, angle=0., up=.5): lamps.append((x, GROUND + up, z, angle, size, south, north))
def of(c, k, side): return tuple(int(v * k) for v in c) + (int(255 * side),)


for number, (mid, half) in enumerate(RUNWAYS):
    main = number == 0
    n = int(round((SOUTH - NORTH) / 60))
    for i in range(1, n):  # edges
        z = NORTH + 60 * i
        s, o = (YELLOW if z - NORTH <= 600 else WHITE), (YELLOW if SOUTH - z <= 600 else WHITE)  # the south looks towards the north end
        for side in (-1, 1): lamp(mid + side * (half + 1), z, of(s, .85, .6), of(o, .85, .6))
    for i in range(1, n * 2): lamp(mid, NORTH + 30 * i, of(WHITE, .42, .12), of(WHITE, .42, .12), .35, up=.1)  # centre line
    for end, sign in ((SOUTH, 1), (NORTH, -1)):  # sign: which way the approach lies
        see = lambda c: (c, OFF) if sign > 0 else (OFF, c)         # seen on the approach only
        back = lambda c: (OFF, c) if sign > 0 else (c, OFF)        # seen from the runway only
        k = int(half * 2 / 4)
        for i in range(k + 1): lamp(mid - half + i * half * 2 / k, end + sign * 1.5, *see(of(GREEN, .9, 0)), .5)
        for side in (-1, 1):
            for i in range(1, 5): lamp(mid + side * (half + 3 * i), end + sign * 1.5, *see(of(GREEN, .9, 0)), .5)
        for i in range(9 if main else 7): lamp(mid - half + (i + .5) * half * 2 / (9 if main else 7), end + sign * 3, *back(of(RED, .8, 0)), .5)
        if main:
            for i in range(1, 11):  # touchdown rows
                for side in (-1, 1):
                    for j in range(3): lamp(mid + side * (11 + 1.8 * j), end - sign * 60 * i, *see(of(WHITE, .5, .03)), .35, up=.1)
        far, step, bar = (900, 30, 2) if main else (420, 60, 0)    # approach lights
        for d in range(step, far + 1, step):
            for j in range(-bar, bar + 1): lamp(mid + 1.6 * j, end + sign * d, *see(of(WHITE, .8, .06)), .45, up=1.)
        for i in range(-7, 8):
            if abs(i) > 1: lamp(mid + 2.2 * i, end + sign * 300, *see(of(WHITE, .8, .06)), .45, up=1.)
        for i, deg in enumerate((3.5, 3.17, 2.83, 2.5)):           # PAPI, left as one comes in, the steepest nearest to the runway
            lamp(mid - sign * (half + 15 + 9 * i), end - sign * 300, *see(of(WHITE, 1., 0)), .6, np.radians(deg), up=.8)

# Taxiways: the outline of all paved ground of the game's model, whose pieces lie a fixed way off their place.
d = np.load(os.path.join(here, '../tests/runs/world5/houses.npz')); bodies = [b for b in json.loads(str(d['bodies'])) if b['model'] == 307]
tris = [d['b307_%d' % b['body']].astype(float) for b in bodies if b['flat'] and .15 < b['top'] < .7 and max(b['box'][2:4]) > 20]
big = d['b307_155'].astype(float).reshape(-1, 3)
OX, OZ = 9830.56 - 196.9, (NORTH + SOUTH) / 2
from collections import Counter
X0, Z0, W = 8400, 7400, 3400
mask = Image.new('L', (W, W + 400)); g = ImageDraw.Draw(mask)
for t in tris:
    for a in t: g.polygon([(OX + p[0] - X0, OZ + p[2] - Z0) for p in a], fill=255)
from scipy import ndimage
m = ndimage.binary_closing(np.asarray(mask) > 0, iterations=5); label, k = ndimage.label(~m)
for i, n in enumerate(np.bincount(label.ravel())):
    if i and n < 1500: m |= label == i
smooth = ndimage.gaussian_filter(m.astype(float), 2.5)
import matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
lines = plt.contour(smooth, levels=[.18]).allsegs[0]; blue = []
for l in lines:
    s = np.r_[0, np.cumsum(np.hypot(*np.diff(l, axis=0).T))]
    if s[-1] < 120: continue
    k = max(int(round(s[-1] / 45)), 4)
    for w in np.arange(k) * s[-1] / k:
        x, z = X0 + np.interp(w, s, l[:, 0]), Z0 + np.interp(w, s, l[:, 1])
        if any(abs(x - mid) < half + 14 for mid, half in RUNWAYS) or any(abs(x - a) + abs(z - b) < 14 for a, b in blue): continue
        blue.append((x, z)); lamp(x, z, of(BLUE, 1., .9), of(BLUE, 1., .9), .5, up=.4)
print(len(lamps), 'lamps,', len(blue), 'blue; ends of the model', OX + big[:, 0].min(), OZ + big[:, 2].min(), OZ + big[:, 2].max())
data = b'LSL1' + struct.pack('<I', len(lamps)) + b''.join(struct.pack('<5f8B', *l[:5], *l[5], *l[6]) for l in lamps)
for mission in (5, 19): open(os.path.join(root, 'textures/remaster/models/lights%d.bin' % mission), 'wb').write(data)
if len(sys.argv) > 1:
    im = Image.fromarray(np.uint8(m) * 60 + 20).convert('RGB'); g = ImageDraw.Draw(im)
    for l in lamps:
        c = l[5] if sum(l[5][:3]) else l[6]; x, z = l[0] - X0, l[2] - Z0; g.ellipse([x - 4, z - 4, x + 4, z + 4], fill=tuple(min(255, int(v * 1.2)) for v in c[:3]))
    im.resize((W // 2, (W + 400) // 2), 1).save(sys.argv[1])
