# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges world textures 4 times with Real-ESRGAN (tools/realesrgan) and lists them in textures/remaster/world.txt.

Usage: python textures/make_world.py <name>=<dumped .tga> ...
The TGA files come from PS2X_TEX_DUMP=<folder>. The pictures go to textures/remaster/world/<name>.png (not in git: made from
the game's own art). A name that is already listed is replaced. Needs: pip pillow, numpy.
"""
import os, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter
import plane_marks

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'tools', 'realesrgan')
OUT = os.path.join(HERE, 'remaster')


def fingerprint(a):  # the same sum as gs_texture_pack.cpp
    h = 0xCBF29CE484222325
    for v in a.reshape(-1).tolist():
        h = ((h ^ v) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def enlarge_rgb(a, wrap=False, clean=0):
    """An RGB array 4 times as large. Real-ESRGAN makes pictures darker and greyer: each block of 4 x 4 new texels is put back
    to the colour of its original texel, the sharp shapes stay. wrap: the picture repeats, so its opposite edges must fit.
    clean: single texels may be this far off, so that the grain of the PS2's 256 colours does not come back."""
    h, w = a.shape[:2]
    pad = 16
    a = np.pad(a, ((pad, pad), (pad, pad), (0, 0)), 'wrap' if wrap else 'edge')
    with tempfile.TemporaryDirectory() as t:
        i, o = os.path.join(t, 'in.png'), os.path.join(t, 'out.png')
        Image.fromarray(a).save(i, compress_level=1)
        subprocess.run([os.path.join(TOOL, 'realesrgan-ncnn-vulkan.exe'), '-i', i, '-o', o, '-n', 'realesrgan-x4plus', '-s', '4',
                        '-m', os.path.join(TOOL, 'models')], check=True, capture_output=True)
        big = np.asarray(Image.open(o).convert('RGB')).astype(np.float32)
    H, W = a.shape[:2]
    assert big.shape[:2] == (H * 4, W * 4)
    return (true_colours(a, big, clean)[pad * 4:-pad * 4, pad * 4:-pad * 4] + 0.5).astype(np.uint8)


def true_colours(a, big, clean=0):
    """Puts the colours of a back into the enlarged picture big (floats, 4 times as large; changed)."""
    H, W = a.shape[:2]
    for _ in range(3):
        off = a - big.reshape(H, 4, W, 4, 3).mean((1, 3))
        if clean:
            even = gaussian_filter(off, (2, 2, 0), mode='nearest')
            rest = off - even
            off = even + np.sign(rest) * np.maximum(np.abs(rest) - clean, 0)
        for c in range(3):
            big[..., c] += np.asarray(Image.fromarray(off[..., c].astype(np.float32)).resize((W * 4, H * 4), Image.BICUBIC))
        np.clip(big, 0, 255, big)
    return big


def enlarge_alpha(a, wrap=False):
    """The alpha channel 4 times as large, with sharp shapes like the colours."""
    low, high = int(a.min()), int(a.max())
    if low == high:
        return np.full((a.shape[0] * 4, a.shape[1] * 4), low, np.uint8)
    grey = ((a.astype(np.float32) - low) * 255 / (high - low) + 0.5).astype(np.uint8)
    big = enlarge_rgb(np.dstack([grey] * 3), wrap).astype(np.float32).mean(2)
    return (big * (high - low) / 255 + low + 0.5).astype(np.uint8)


def enlarge(a, wrap=False, clean=0):
    """An RGBA array 4 times as large; alpha stays as the game has it (128 = opaque)."""
    return Image.fromarray(np.dstack([enlarge_rgb(a[..., :3], wrap, clean), enlarge_alpha(a[..., 3], wrap)]))


def make(pictures, marks={}, clean=0):
    """pictures: {name: RGBA array as the game has it}. A name that is already listed is replaced. marks: {name: writing to draw again}."""
    index = os.path.join(OUT, 'world.txt')
    lines = [l for l in open(index).read().split('\n') if l and l[0] != '#'] if os.path.exists(index) else []
    os.makedirs(os.path.join(OUT, 'world'), exist_ok=True)

    def one(name):
        a = pictures[name]
        big = enlarge(plane_marks.clean(a, marks[name]) if marks.get(name) else a, clean=clean)
        if marks.get(name):
            big = Image.fromarray(plane_marks.draw(np.array(big), marks[name], a))
        big.save(os.path.join(OUT, 'world', name + '.png'))
        h, w = a.shape[:2]
        print(name, w, h, flush=True)
        return f'world/{name}.png 4 4 0 0 0 0 {w} {h} {fingerprint(a):016x} {fingerprint(a[h // 2]):016x}'

    with ThreadPoolExecutor(3) as pool:
        for name, line in zip(pictures, pool.map(one, pictures)):
            lines = [l for l in lines if not l.startswith(f'world/{name}.png ')] + [line]
    with open(index, 'w', newline='\n') as f:
        f.write('# Made by textures/make_world.py. Same columns as hud.txt\n' + '\n'.join(sorted(lines)) + '\n')


if __name__ == '__main__':
    make({name: np.array(Image.open(src).convert('RGBA')) for name, src in (arg.split('=', 1) for arg in sys.argv[1:])})
