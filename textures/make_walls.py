# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Draws the walls of mission 1's houses again (objects/stage01.png, made by make_objects.py, which calls this).

The game has about one dot for each 0.6 m of wall: a window is one or two dots, and enlarged it stays a smear. Here every wall gets sharp windows, frames, sills,
floor slabs and streaks of dirt, on the game's own number of floors and windows. Colour, stains and brightness are the game's: from far away nothing changes.

Usage: python textures/make_walls.py <enlarged picture> <result>   (or draw(array) from make_objects.py)
"""
import sys
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter, median_filter, zoom

K, S = 4, 2  # the pack's enlargement; drawn at S times that and averaged
# Place in the game's picture (x0, x1, y0, y1), floor height and window width in its dots (measured), kind, share of the glass in height and width
WALLS = [
    ((0, 66, 0, 142), 4.7, 5.4, 'ribbon', .58, .90), ((66, 152, 0, 173), 5.9, 4.3, 'ribbon', .50, .88), ((152, 208, 0, 236), 7.85, 4.0, 'holes', .56, .62),
    ((208, 274, 0, 220), 7.85, 6.35, 'holes', .56, .62), ((274, 304, 0, 188), 6.0, 4.2, 'holes', .55, .62), ((396, 478, 0, 228), 7.9, 4.1, 'ribbon', .56, .86),
    ((478, 566, 0, 315), 7.9, 5.5, 'piers', .70, .66), ((566, 625, 0, 308), 7.2, 4.2, 'ribbon', .48, .84), ((0, 40, 222, 406), 7.3, 5.0, 'ribbon', .55, .88),
    ((98, 170, 240, 446), 5.4, 4.0, 'holes', .56, .58), ((248, 296, 237, 422), 4.4, 4.0, 'ribbon', .55, .86), ((296, 356, 208, 423), 5.0, 4.0, 'holes', .58, .56),
    ((356, 396, 188, 411), 5.7, 5.0, 'ribbon', .50, .90), ((626, 674, 48, 234), 4.4, 4.0, 'ribbon', .55, .86), ((674, 734, 19, 234), 5.0, 4.0, 'holes', .58, .56),
    ((734, 774, 0, 223), 5.7, 5.0, 'ribbon', .50, .90), ((806, 890, 0, 256), 7.9, 5.25, 'piers', .70, .66),
]


def edge(d, w):
    """0..1 over w dots round d = 0."""
    return np.clip(d / w + .5, 0, 1)


def wall(size, floor, bay, kind, high, wide, rng):
    """Brightness (1 = plain wall) and how much glass, for a wall of size (w, h) dots; whole numbers of windows and floors."""
    w, h = size
    n, m = max(int(round((w - 3) / bay)), 1), max(int(round(h / floor)), 1)
    x = ((np.arange(w * K * S) + .5) / (K * S))[None]; y = ((np.arange(h * K * S) + .5) / (K * S))[:, None]
    bx, by = (w - 3) / n, h / m
    u, v = (x - 1.5) / bx, y / by
    i, j = np.floor(u).astype(int), np.floor(v).astype(int)
    inside = (i >= 0) & (i < n)
    i, j = np.clip(i, 0, n - 1), np.clip(j, 0, m - 1)
    dx, dy = (u - np.floor(u) - .5) * bx, (v - np.floor(v) - .5) * by  # dots from the window's middle
    a, b, soft = bx * wide / 2, by * high / 2, .12
    glass = edge(a - np.abs(dx), soft) * edge(b - np.abs(dy), soft) * inside
    pane = edge(a - .28 - np.abs(dx), soft) * edge(b - .28 - np.abs(dy), soft) * inside
    if bx > 4.6 or kind == 'ribbon':
        pane = pane * edge(np.abs(dx) - .11, soft)  # the bar in the middle
    each = lambda lo, hi: rng.uniform(lo, hi, (m, n))[j, i]
    luck = each(0, 1)
    inner = each(.26, .50) + .10 * edge(-dy, b)  # brighter above: the sky in it
    inner = np.where(luck > .80, np.where(dy < b * each(-1.1, 1.1), .86, inner), inner)  # a blind, partly down
    inner = np.where(luck < .13, .15, inner)  # broken: the dark room
    inner = np.where((luck < .05) & (np.abs(dx + dy * each(-.8, .8) - each(-.5, .5)) > a * .62), .52, inner)  # what is left of the pane
    inner = np.where((luck > .13) & (luck < .16), .74 + .07 * np.sin(dy * 14), inner)  # boarded up
    body = np.ones((h * K * S, w * K * S)) * (1 + rng.normal(0, .030, (m, n))[j, i] * inside)
    slab = np.abs(dy) > by / 2 - .30
    body = body * np.where(slab, 1.10, 1) * np.where(np.abs(dy + by / 2 - .42) < .12, .80, 1)  # the floor's edge and the shadow under it
    if kind == 'piers':
        pier = np.abs(dx) > bx / 2 - bx * (1 - wide) / 2 * .8
        body = np.where(pier, 1.16, body * .86)
        body = np.where(np.abs(np.abs(dx) - (bx / 2 - bx * (1 - wide) / 2 * .8)) < .10, .70, body)
    else:
        body = body * np.where((np.abs(np.abs(dx) - bx / 2) < .07) & (kind == 'ribbon' or by > 6), .88, 1)  # joints
    sill = (np.abs(dy - b - .22) < .16) & (np.abs(dx) < a + .25) & inside
    body = np.where(sill, 1.22, body)
    body = np.where((np.abs(dy - b - .52) < .14) & (np.abs(dx) < a + .25) & inside, .74, body)
    drip = np.clip((dy - b - .4) / max(by / 2 - b, .5), 0, 1)
    body = body * (1 - .16 * each(0, 1) * (dy > b + .4) * (1 - drip * .5) * (np.abs(dx - each(-.6, .6) * a) < a * .35) * inside)
    out = body * (1 - glass) + glass * (.98 * (1 - pane) + inner * pane)
    out = out * (1 - .45 * glass * edge(.45 - (dy + b), .5) * (pane > 0))  # the shadow of the lintel
    shape = lambda p: np.broadcast_to(p, (h * K * S, w * K * S)).reshape(h * K, S, w * K, S).mean((1, 3))
    return shape(out), shape(glass * pane)


def draw(big):
    """big: the enlarged picture (2048, 4096, 4); returns it with the walls drawn again."""
    out = big.copy()
    for k, ((x0, x1, y0, y1), floor, bay, kind, high, wide) in enumerate(WALLS):
        rng = np.random.default_rng(1000 + k)
        cut = (slice(y0 * K, y1 * K), slice(x0 * K, x1 * K))
        old = big[cut][..., :3].astype(np.float32)
        small = old.reshape(y1 - y0, K, x1 - x0, K, 3).mean((1, 3))
        calm = np.stack([median_filter(small[..., c], (13, 5), mode='nearest') for c in range(3)], -1)  # without windows and the white line at the water
        calm = np.stack([gaussian_filter(calm[..., c], (floor * .6, bay * .6), mode='nearest') for c in range(3)], -1)
        mean = np.stack([gaussian_filter(small[..., c], (9, 9), mode='nearest') for c in range(3)], -1).mean(-1, keepdims=True)
        calm *= np.clip(mean / calm.mean(-1, keepdims=True), .85, 1.15)
        base = np.stack([zoom(calm[..., c], K, order=1, mode='nearest', grid_mode=True) for c in range(3)], -1)
        light, glass = wall((x1 - x0, y1 - y0), floor, bay, kind, high, wide, rng)
        light = light / gaussian_filter(light, (floor * K, bay * K), mode='nearest')
        h, w = light.shape
        dirt = gaussian_filter(rng.normal(0, 1, (h, w)), (26, 1.6), mode='nearest'); dirt /= dirt.std()
        spots = gaussian_filter(rng.normal(0, 1, (h, w)), 9, mode='nearest'); spots /= spots.std()
        grain = rng.normal(0, 1, (h, w))
        rough = 1 + (.035 * dirt + .04 * spots + .022 * grain) * (1 - glass)
        grey = base.mean(-1, keepdims=True)
        tint = base * (1 - .7 * glass[..., None]) + grey * np.array([.90, 1.0, 1.08]) * .7 * glass[..., None]  # glass: the sky's colour, not the wall's
        out[cut][..., :3] = np.clip(tint * (light * rough)[..., None], 0, 255).round().astype(np.uint8)
    return out


if __name__ == '__main__':
    Image.fromarray(draw(np.asarray(Image.open(sys.argv[1]).convert('RGBA')))).save(sys.argv[2])
