# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges the pictures of the world 4 times: buildings, ships, tanks, huge enemies, cockpit, weapons, clouds, smoke, fire,
mini maps. Result: textures/remaster/objects/*.png, listed in textures/remaster/pictures.txt (columns as in menu.txt).

Usage: python textures/make_objects.py [names]   (without names: all)

The colours are read from the game's own files (game_pictures.py) and rounded as the game does, so no texture dump is needed.
Afterwards python -I textures/plane_set.py yours, or the user's own pictures (_yours) are out of the list.
Not enlarged: MAPNOISE, the grain the game lays over the ground (random dots, that would become big dots).
Writing the enlarger cannot read is drawn again: plane_marks.py, with the list object_marks.json.
"""
import json, os, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter
import game_pictures, make_walls, make_world, plane_marks
from make_menu import spread
from plane_skins import hsv_round

OUT = os.path.join(make_world.OUT, 'objects')
MARKS = os.path.join(make_world.HERE, 'object_marks.json')
FRAMES = ('sw21exp', 'sw21fire')  # films of 60 pictures of 64 x 64


# Writing to measure (python textures/make_objects.py --marks), as in plane_marks.TEXTS
I, B = ['impact.ttf', 'framd.ttf', 'tahomabd.ttf', 'ariblk.ttf'], ['ariblk.ttf', 'arialbd.ttf', 'framd.ttf', 'impact.ttf', 'verdanab.ttf']
TEXTS = [
    *[(p, *t) for p in ('hugehel1', 'hugehel2') for t in (
        ('WORF', 560.5, 308, 19, 7, 0, 0, I, (550, 303, 572, 313)), ('CAUTION', 57, 270.8, 22, 3, 180, 1, B, (44, 268, 70, 274)),
        ('CAUTION', 57, 282.5, 22, 3, 0, 0, B, (44, 279, 70, 286)), ('CAUTION', 57, 4, 22, 3, 0, 0, B, (44, 1, 70, 7)))],
    ('hugehel1', 'WORF GULF REPUBLIC', 496, 311.8, 38, 3.5, 0, 0, B, (475, 309, 517, 315)),
    ('aircv', 'DMG-002', 97.5, 22, 29, 5, 90, 0, B, (93, 5, 102, 40)), ('aircv', 'DMG-002', 159, 214, 29, 5, 90, 0, B, (154, 197, 164, 232)),
]
# Too small to read (runway numbers of 5 texels, signs): these stay as soft as the game has them
SOFT = {'stage11': [(570, 268, 583, 282), (629, 268, 641, 282), (668, 268, 690, 282), (832, 268, 848, 282), (884, 268, 900, 282), (910, 268, 925, 282), (940, 268, 952, 282)],
        'stage08': [(494, 52, 540, 62)], 'stage21': [(354, 429, 375, 438)], 'hugehel2': [(475, 309, 517, 314)]}


def measure(all_):
    from multiprocessing import Pool
    out = {}
    with Pool(6, use, (all_,)) as pool:
        for n, m in pool.imap(plane_marks.fit, TEXTS, chunksize=1):
            print(n, *m.values(), flush=True)
            out.setdefault(n, []).append(m)
    for n, l in SOFT.items():
        out[n] = out.get(n, []) + [dict(soft=b) for b in l]
    with open(MARKS, 'w', newline='\n') as f:
        f.write('{\n' + ',\n'.join(f' "{s}": [\n  ' + ',\n  '.join(json.dumps(m) for m in l) + ']' for s, l in out.items()) + '\n}\n')


def use(all_):
    import plane_skins
    plane_skins.skin = lambda n: all_[n[:-4]]


def rounded(a):
    c, i = np.unique(a.reshape(-1, 4), axis=0, return_inverse=True)
    c = c.copy()
    for v in c:
        v[:3] = hsv_round(*map(int, v[:3]))
    return c[i.reshape(-1)].reshape(a.shape)


def pictures():
    out = {}
    for f in game_pictures.world_files():
        for n, a in game_pictures.world(f).items():
            if n == 'mapnoise':
                continue
            out[n] = a if n == 'aurora' else rounded(a)
    return out


def soft(a, wrap):
    """Clouds and smoke: sharper, but without outlines around their few steps of density."""
    pad = 8
    big = np.pad(spread(a), ((pad, pad), (pad, pad), (0, 0)), 'wrap' if wrap else 'edge').astype(np.float32)
    big = np.stack([gaussian_filter(big[..., c], 0.7) for c in range(4)], 2)
    sharp = np.asarray(make_world.enlarge((big + 0.5).astype(np.uint8))).astype(np.float32)
    size = big.shape[1] * 4, big.shape[0] * 4
    smooth = np.stack([np.asarray(Image.fromarray(big[..., c]).resize(size, Image.BICUBIC)) for c in range(4)], 2)
    cut = pad * 4
    return np.clip((sharp + smooth) / 2 + 0.5, 0, 255).astype(np.uint8)[cut:-cut, cut:-cut]


def film(a):
    """60 pictures below one another, each on its own so that they do not run into each other: laid out 10 x 6 with space between."""
    gap = 8
    sheet = np.vstack([np.hstack([np.pad(spread(a[i * 64:i * 64 + 64]), ((gap, gap), (gap, gap), (0, 0)), 'edge') for i in range(r, r + 10)])
                       for r in range(0, 60, 10)])
    return np.asarray(make_world.enlarge(sheet)), [(k % 10 * 80 + gap, k // 10 * 80 + gap) for k in range(60)]


def make(names, all_):
    index = os.path.join(make_world.OUT, 'pictures.txt')
    lines = [l for l in open(index).read().split('\n') if l and l[0] != '#'] if os.path.exists(index) else []
    marks = json.load(open(MARKS)) if os.path.exists(MARKS) else {}
    os.makedirs(OUT, exist_ok=True)

    def line(n, a, x=0, y=0):
        h, w = a.shape[:2]
        return f'objects/{n}.png 4 {x} {y} {w} {h} {make_world.fingerprint(a):016x} {make_world.fingerprint(a[h // 2]):016x}'

    def one(n):
        a = all_[n]
        if n in FRAMES:
            big, places = film(a)
            new = [line(n, a[i * 64:i * 64 + 64], x, y) for i, (x, y) in enumerate(places)]
        else:
            if n.startswith(('cloud', 'aurora', 'others_1')):
                big = soft(a, not n.startswith('others'))
            else:
                b = spread(a)
                if marks.get(n):
                    b = plane_marks.clean(b, marks[n])
                big = np.array(make_world.enlarge(b, clean=3))
                if marks.get(n):
                    big = plane_marks.draw(big, marks[n], a)
                if n == 'stage01':
                    big = make_walls.draw(big)  # the houses of mission 1: sharp windows
            new = [line(n, a)]
            if a.shape[:2] == (512, 1024):  # the game loads these in quarters or halves, and puts other things over one of them later
                new += [line(n, a[y:y + 256, x:x + w], x, y) for w in (512, 1024) for y in (0, 256) for x in range(0, 1024, w)]
        Image.fromarray(big).save(os.path.join(OUT, n + '.png'))
        print(n, flush=True)
        return n, new

    if '--lines' in sys.argv:  # only the list anew, for the pictures that come in halves
        for n in [n for n, a in all_.items() if a.shape[:2] == (512, 1024) and os.path.exists(os.path.join(OUT, n + '.png'))]:
            a = all_[n]
            lines = [l for l in lines if not l.startswith((f'objects/{n}.png ', f'objects/{n}_yours.png '))] + [line(n, a)] + [line(n, a[y:y + 256, x:x + w], x, y) for w in (512, 1024) for y in (0, 256) for x in range(0, 1024, w)]
        names = []
    with ThreadPoolExecutor(3) as pool:
        for n, new in pool.map(one, names):
            lines = [l for l in lines if not l.startswith((f'objects/{n}.png ', f'objects/{n}_yours.png '))] + new
    with open(index, 'w', newline='\n') as f:
        f.write('# Made by textures/make_objects.py\n' + '\n'.join(sorted(lines)) + '\n')


if __name__ == '__main__':
    everything = pictures()
    if '--marks' in sys.argv:
        sys.exit(measure(everything))
    make([a for a in sys.argv[1:] if a[0] != '-'] or list(everything), everything)
