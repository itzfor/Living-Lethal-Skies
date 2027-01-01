# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges the briefing films 3 times: textures/remaster/films/<file>_<film>_<picture>.png, listed in textures/remaster/films.txt.

Usage: python textures/make_films.py [names of files, for example BRIEF01]
The window of the film is about 720 lines high on a 1440p screen, so 3 times is all that can be seen. Films that exist are kept.
Columns of films.txt: as menu.txt. The names are in the order the pictures are shown: the game reads the next ones ahead.
"""
import os, subprocess, sys, tempfile
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from PIL import Image
import film, make_world

OUT = os.path.join(make_world.OUT, 'films')
TIMES, PAD = 3, 12


def padded(packed):
    a, (w, h) = film.picture(packed)
    b = np.pad(a[:h, :w, :3], ((0, a.shape[0] - h), (0, a.shape[1] - w), (0, 0)), 'edge')
    return a, np.pad(b, ((PAD, PAD), (PAD, PAD), (0, 0)), 'edge')


def before(job):
    packed, path = job
    Image.fromarray(padded(packed)[1]).save(path, compress_level=1)


def after(job):
    packed, path, name = job
    a, b = padded(packed)
    big = make_world.true_colours(b, np.asarray(Image.open(path).convert('RGB')).astype(np.float32), 5)
    big = Image.fromarray((big[PAD * 4:-PAD * 4, PAD * 4:-PAD * 4] + 0.5).astype(np.uint8))
    h, w = a.shape[:2]
    alpha = int(a[0, 0, 3])
    assert (a[..., 3] == alpha).all() and alpha == 128, name
    small = big.resize((w * TIMES, h * TIMES), Image.LANCZOS).quantize(256, Image.Quantize.MEDIANCUT, 1, dither=Image.Dither.FLOYDSTEINBERG)
    small.save(os.path.join(OUT, name + '.png'), transparency=bytes([128] * 256), compress_level=7)
    return f'films/{name}.png {TIMES} 0 0 {w} {h} {make_world.fingerprint(a):016x} {make_world.fingerprint(a[h // 2]):016x}'


def make(path, pool):
    """One file: all its pictures. The enlarger loads its model once for a whole folder."""
    name = os.path.basename(path)[:-4].lower()
    listing = os.path.join(OUT, name + '.txt')
    if os.path.exists(listing):
        return
    with tempfile.TemporaryDirectory() as t:
        i, o = os.path.join(t, 'in'), os.path.join(t, 'out')
        os.mkdir(i), os.mkdir(o)
        todo = [(packed, f'{name}_{f}_{k:03d}') for f, one in enumerate(film.films(path)) for k, packed in enumerate(one)]
        list(pool.map(before, [(p, os.path.join(i, n + '.png')) for p, n in todo], chunksize=8))
        subprocess.run([os.path.join(make_world.TOOL, 'realesrgan-ncnn-vulkan.exe'), '-i', i, '-o', o, '-n', 'realesrgan-x4plus', '-s', '4',
                        '-m', os.path.join(make_world.TOOL, 'models'), '-j', '2:2:4'], check=True, capture_output=True)
        lines = list(pool.map(after, [(p, os.path.join(o, n + '.png'), n) for p, n in todo], chunksize=4))
    open(listing, 'w', newline='\n').write('\n'.join(lines) + '\n')
    print(name, len(lines), flush=True)


if __name__ == '__main__':
    os.makedirs(OUT, exist_ok=True)
    with ProcessPoolExecutor(8) as pool:
        for path in film.files():
            if not sys.argv[1:] or os.path.basename(path)[:-4] in sys.argv[1:]:
                make(path, pool)
    done = sorted(os.path.join(OUT, f) for f in os.listdir(OUT) if f.endswith('.txt'))
    with open(os.path.join(make_world.OUT, 'films.txt'), 'w', newline='\n') as f:
        f.write('# Made by textures/make_films.py\n' + ''.join(open(p).read() for p in done))
