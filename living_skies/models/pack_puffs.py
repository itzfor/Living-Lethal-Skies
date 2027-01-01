# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_puffs.py <blast.npz from make_films.py> <puffs.npz> <textures/remaster/models/puffs.bin>: the simulated blast as a film for ONE puff of the game's fireballs: 48 pictures of 128,
R light on the smoke, G heat (0 = none; folds and gaps kept apart, however bright), B height of the surface toward us, A cover. fireball() in gs_hw_renderer.inl colours it."""
import sys, numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter as blur
d = np.load(sys.argv[1]); L = d['light'].astype(np.float32); N, S = 48, 128
y, x = np.mgrid[0:256, 0:256] / 255 - .5; out = np.zeros((N, S, S, 4), np.uint8)
for n in range(N):
    k = 2 + n * 57 // 47 * 1; k = min(k, 57); l, a = np.maximum(L[k][..., :3], 0), np.clip(L[k][..., 3], 0, 1)
    # the blast's own middle and size: every picture fills the puff alike, the game makes it grow
    w = a / a.sum(); cx, cy = (w * x).sum(), (w * y).sum(); r = np.sqrt((w * ((x - cx) ** 2 + (y - cy) ** 2)).sum()) * 2.05 + .03
    box = [(cx - r + .5) * 255, (cy - r + .5) * 255, (cx + r + .5) * 255, (cy + r + .5) * 255]
    get = lambda f: np.asarray(Image.fromarray(f.astype(np.float32)).transform((S, S), Image.EXTENT, box, Image.BICUBIC))
    a = np.clip(get(a), 0, 1); red, blue = np.maximum(get(l[..., 0]), 0), np.maximum(get(l[..., 2]), 0)
    c = red / np.maximum(a, .05); heat = np.maximum(c - blue / np.maximum(a, .05), 0)
    lg = np.log1p(heat * 6); base = blur(lg * a, 9) / (blur(a, 9) + .02); fold = (lg - base) / (np.std((lg - base)[a > .5]) + .05)
    cool = np.exp(-n / 13.0)
    g = np.clip(lg / np.log1p(60) * 1.15, 0, 1) * np.clip(.62 + .26 * fold, 0, 1.25)
    v, u = np.mgrid[0:S, 0:S] / (S - 1) * 2 - 1; rim = np.clip(1.12 - np.hypot(u, v), 0, 1)
    a = a * np.clip(rim * 5, 0, 1); smoke = np.clip(blue / np.maximum(a, .05), 0, 1) ** .5
    high = blur(np.sqrt(np.clip(a, 0, 1)) * .5 + np.clip(blur(a, 7), 0, 1) * .5, 1.5)
    out[n] = np.clip(np.dstack([smoke, g, high, a]) * 255 + .5, 0, 255)
np.savez_compressed(sys.argv[2], film=out)
np.concatenate([np.array([0x46465550, 1, N, S], np.uint32).view(np.uint8), out.ravel()]).tofile(sys.argv[3])  # PUFF, version
