# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_films.py <puffs.bin from pack_puffs.py> <folder with the sheets as make_objects.py makes them> <folder for the new sheets>
sw21exp.png: the big explosion (bases): one picture made of many of the simulated bursts, spreading and cooling into smoke, coloured as fireball() in
gs_hw_renderer.inl does it. The game turns it any way up: no light from above. sw21fire.png: the game's own flames, no longer cut off along the edge.
Sheet: 10 x 6 pictures of 256, 32 free on every side."""
import sys, numpy as np
from PIL import Image
from concurrent.futures import ThreadPoolExecutor
from scipy.ndimage import gaussian_filter, map_coordinates
S, G, P = 256, 32, 320
def step(a, b, x): x = np.clip((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x)
y, x = np.mgrid[0:S, 0:S] / (S - 1)
film = np.fromfile(sys.argv[1], np.uint8)[16:].reshape(48, 128, 128, 4).astype(np.float32) / 255; N = len(film)
def ramp(h):
    p = [0, .22, .45, .68, .86, 1]; c = np.array([(.05, .02, .01), (.42, .09, .02), (.92, .34, .07), (1, .60, .20), (1, .84, .50), (1, .96, .80)])
    return np.stack([np.interp(h, p, c[:, i]) for i in range(3)], -1)
rng = np.random.default_rng(11); M = 34
way = rng.normal(size=(M, 3)); way /= np.linalg.norm(way, axis=1)[:, None]; far = rng.uniform(.15, 1.0, M) ** .6; turn = rng.uniform(0, 6.283, M); roll = rng.uniform(-.012, .012, M)
big = rng.uniform(.75, 1.25, M); late = rng.uniform(-3, 9, M); order = np.argsort(way[:, 2] * far)  # the nearest last
def picture(k):
    rgb, cov = np.zeros((S, S, 3), np.float32), np.zeros((S, S, 1), np.float32); grow = 1 - np.exp(-(k + 1.2) / 9.0)
    for m in order:
        c = .5 + way[m, :2] * far[m] * .235 * grow; half = big[m] * (.045 + .125 * grow + .0007 * k); t = turn[m] + roll[m] * k
        u, v = (x - c[0]) / half, (y - c[1]) / half; u, v = u * np.cos(t) + v * np.sin(t), v * np.cos(t) - u * np.sin(t); ok = np.maximum(abs(u), abs(v)) < 1
        if not ok.any(): continue
        age = np.clip(k * .62 + late[m] * min(k / 8, 1) + (5 + 9 * grow) * (u * u + v * v), 0, N - 1.001)
        s = np.stack([map_coordinates(film[..., i], [age[ok], (v[ok] + 1) * 63.5, (u[ok] + 1) * 63.5], order=1, mode='nearest') for i in range(4)], -1)
        h = s[:, 1] * np.interp(k, [0, 5, 14, 40], [1.5, 1.25, 1.0, .62]); w = np.clip((h - .10) / .35, 0, 1)[:, None]
        smoke = np.array([.105, .088, .075]) + np.array([.30, .25, .205]) * (.25 + .75 * s[:, :1]) * (.35 + .65 * s[:, 2:3])
        a = s[:, 3:4] * .93 * (1 - step(26 + late[m], 57, k)); cover = a * (.72 + .28 * w)
        rgb[ok] = rgb[ok] * (1 - cover) + (smoke * (1 - w) + ramp(h) * w) * cover; cov[ok] = cov[ok] * (1 - cover) + cover
    a = cov[..., 0] * step(0, .06, x) * step(0, .06, 1 - x) * step(0, .06, y) * step(0, .06, 1 - y)
    col = rgb / np.maximum(cov, 1e-3); f = np.stack([gaussian_filter(rgb[..., i], 6) for i in range(3)], 2) / (gaussian_filter(cov[..., 0], 6)[..., None] + 1e-4)
    return np.clip(np.dstack([np.where(cov > .03, col, f), a]) * 255 + .5, 0, 255).astype(np.uint8)  # under see-through edges the colour goes on: no rim
sheet = np.zeros((6 * P, 10 * P, 4), np.uint8)
with ThreadPoolExecutor(6) as pool:
    for k, p in enumerate(pool.map(picture, range(60))): sheet[k // 10 * P + G:k // 10 * P + G + S, k % 10 * P + G:k % 10 * P + G + S] = p
Image.fromarray(sheet).save(sys.argv[3] + '/sw21exp.png')

s = np.asarray(Image.open(sys.argv[2] + '/sw21fire.png').convert('RGBA')).copy()
rng = np.random.default_rng(3)
for k in range(60):
    r, q = k // 10 * P, k % 10 * P
    f = s[r + G:r + G + S, q + G:q + G + S].astype(np.float32)
    wave = gaussian_filter(rng.random((S, S)), 9, mode='wrap'); wave = (wave - wave.mean()) / wave.std() * .03
    f[..., 3] *= step(0, .20, 1 - y + wave * (1 - step(0, .3, 1 - y))) * step(0, .05, x) * step(0, .05, 1 - x) * step(0, .05, y)
    f[-3:, :, 3] = 0
    cell = np.zeros((P, P, 4), np.uint8); cell[G:-G, G:-G] = np.clip(f + .5, 0, 255); cell[..., :3][cell[..., 3] == 0] = (150, 70, 20)
    s[r:r + P, q:q + P] = cell
Image.fromarray(s).save(sys.argv[3] + '/sw21fire.png')
