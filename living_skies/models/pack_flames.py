# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_flames.py <flame.npz from make_films.py> <folder for the sheet>: sw21fire.png, the fire that goes on after an explosion (bases, tanks, ships; chimneys): 60 pictures without
a seam between the last and the first. The game lays three of them, 20 pictures apart, over each other. Sheet: 10 x 6 pictures of 256, 32 free on every side."""
import sys, numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter as blur
S, G, P, N = 256, 32, 320, 60
def step(a, b, x): x = np.clip((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x)
L = np.load(sys.argv[1])['light'].astype(np.float32); more = len(L) - N
F = L[:N].copy()
for k in range(more): w = step(-1, more, k); F[k] = L[k] * w + L[N + k] * (1 - w)  # the first ones come out of what follows the last
y, x = np.mgrid[0:S, 0:S] / (S - 1)
from scipy.ndimage import map_coordinates
F = np.stack([np.stack([map_coordinates(f[..., i], (y * (S - 1), (.515 + (x - .5) * (.60 + .16 * y)) * (S - 1)), order=1) for i in range(4)], -1) for f in F])  # wider, more so above: as wide as a chimney's mouth
c, light, a = F[..., :3], F[..., :3].max(-1), np.clip(F[..., 3], 0, 1)
top = np.percentile(light[light > .02], 97); print('light', top, 'cover', a.mean())
p = [0, .15, .38, .60, .82, 1]; col = np.array([(.30, .05, .01), (.62, .13, .02), (.95, .34, .05), (1, .57, .14), (1, .80, .38), (1, .94, .72)])
sheet = np.zeros((6 * P, 10 * P, 4), np.uint8)
for k in range(N):
    l = np.clip(light[k] / top, 0, 1.5); h = np.log1p(l * 7) / np.log1p(10.5)  # the hot foot must not burn out to one white patch
    h = np.clip(h * .96 + 1.5 * (h - blur(h, 5.0)) * step(.05, .4, h), 0, 1); h = h * (.80 + .20 * step(.95, .55, 1 - y))  # its folds; hottest low down
    rgb = np.stack([np.interp(h, p, col[:, i]) for i in range(3)], -1)
    cover = step(.04, .62, h) ** 1.1 * .90; soot = np.clip(a[k] * .30, 0, .30) * (1 - cover) * step(.10, .5, 1 - y)  # thin at the edges: no cut-out paper; soot only above
    glow = np.exp(-(((x - .5) / .27) ** 2 + ((y - .68) / .27) ** 2)) * .20 * (1 - cover)  # the light round it, in the air
    alpha = cover + soot + glow; rgb = (rgb * cover[..., None] + np.array([.10, .07, .055]) * soot[..., None] + np.array([1, .36, .07]) * glow[..., None]) / np.maximum(alpha, 1e-3)[..., None]
    alpha = alpha * step(0, .10, x) * step(0, .10, 1 - x) * step(0, .14, y)
    foot = .06 + .55 * (x - .5) ** 2  # the foot is round, as the mouth it stands in
    low = step(foot, .17 + foot, 1 - y); alpha = alpha * low
    rgb = rgb * (1 - .6 * (1 - low)[..., None] * np.array([.10, .62, .88]))  # and where it gets thin it is orange, not grey
    cell = np.zeros((P, P, 4)); cell[G:-G, G:-G] = np.dstack([rgb, alpha]); cell[..., :3][cell[..., 3] < .004] = (.45, .12, .03)
    sheet[k // 10 * P:(k // 10 + 1) * P, k % 10 * P:(k % 10 + 1) * P] = np.clip(cell * 255 + .5, 0, 255).astype(np.uint8)
Image.fromarray(sheet).save(sys.argv[2] + '/sw21fire.png')
