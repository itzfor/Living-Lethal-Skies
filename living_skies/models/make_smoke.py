# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""make_smoke.py: the three smoke puffs (light, grey, dark: trails of hit planes, chimneys, wheels) in textures/remaster/objects/others_2.png. The enlarged ones
had hard rims and a grain like stone: a trail of them looked like paper discs laid one over the other. Soft here: billows that thin out to nothing.
The old sheet, before the first time: tests/runs/films/old/others_2.png. Nothing else on the sheet is touched."""
import os, numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter as blur
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'); SHEET = os.path.join(ROOT, 'textures', 'remaster', 'objects', 'others_2.png'); OLD = os.path.join(ROOT, 'living_skies', 'tests', 'runs', 'films', 'old', 'others_2.png')
N = 128; CELLS = ((768, 0, 3), (768, 128, 4), (896, 0, 11))  # 32 x 32 in the game, four times as fine here; seed


def noise(rng, first):  # billows: big ones with smaller ones on them
    out = np.zeros((N, N))
    for k in range(4): size = first / 2 ** k; f = blur(rng.normal(size=(N, N)), size, mode='wrap'); out += f / f.std() * .55 ** k
    return out / out.std()


def puff(old, seed):
    rng = np.random.default_rng(seed); y, x = np.mgrid[0:N, 0:N] / (N - 1) * 2 - 1
    x2, y2 = x + .13 * noise(rng, 22), y + .13 * noise(rng, 22); r = np.hypot(x2, y2) / .98  # the outline wanders
    body = np.clip(1 - r * r, 0, 1) ** 2.0; a = 1 - np.exp(-1.7 * body * np.exp(.34 * noise(rng, 13))); a *= np.clip((1 - np.hypot(x, y)) / .22, 0, 1) ** 1.5  # nothing at the rim of the cell
    a = blur(a, 1.2); c, was = old[..., :3].astype(float), old[..., 3].astype(float) / 255
    a *= min(was.sum() / a.sum(), .97 / a.max())  # covers as much as before
    w = was + 1e-3; tone = np.stack([blur(c[..., k] * w, 16) / blur(w, 16) for k in range(3)], -1); grey = tone.mean(-1, keepdims=True); tone = grey + (tone - grey) * .3  # the enlarger's coloured fringes
    high = blur(a, 2.5); lit = np.gradient(high, axis=0) + .4 * np.gradient(high, axis=1); lit = np.clip(lit / (np.abs(lit).max() + 1e-9), -1, 1)
    return np.dstack([np.clip(tone * (1 + .22 * lit[..., None]), 0, 255), np.clip(a * 255, 0, 255)]).round().astype(np.uint8)


def draw(old, sheet):
    for x, y, seed in CELLS: sheet[y:y + N, x:x + N] = puff(old[y:y + N, x:x + N], seed)
    return sheet


if __name__ == '__main__':
  if not os.path.exists(OLD): os.makedirs(os.path.dirname(OLD), exist_ok=True); Image.open(SHEET).save(OLD)
  old, sheet = np.asarray(Image.open(OLD).convert('RGBA')), np.asarray(Image.open(SHEET).convert('RGBA')).copy()
  Image.fromarray(draw(old, sheet)).save(SHEET); print('three puffs of smoke in', os.path.relpath(SHEET, ROOT))
