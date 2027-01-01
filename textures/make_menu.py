# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges all pictures of the menus (DATA/DUAL/DAT/*.GRP): textures/remaster/menu/*.png, listed in textures/remaster/menu.txt.

Usage: python textures/make_menu.py [names of big pictures to make again]
The letters are not replaced by a font: their own shapes are enlarged apart from their colour, so every word stays where it is and
looks the same, only sharp. Writing, signs and small pictures lie together on sheets; each big picture has its own file. The
pictures behind the menus are only 320 x 224 texels for the whole screen: they become 8 times as large, the others 4 times.
Columns of menu.txt: file, scale, x and y in the file and size in the game's texels, fingerprints (whole, middle row).
"""
import os, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image
import game_pictures, make_world

OUT = os.path.join(make_world.OUT, 'menu')
FILES = ['LICENSE', 'TITLE', 'LANGUAGE', 'AUTOLOAD', 'DUMMY', 'MAINMENU', 'INFOMAP']
SHEET, GAP = 1024, 10
SPECKS = {'mainmenu_2500202'}


USED = {}  # {name: width and height in use}


def pictures():
    """{name: RGBA array}, each different picture once."""
    out, seen = {}, set()
    for f in FILES:
        for at, a, used in game_pictures.grp(f + '.GRP'):
            key = a.shape, a.tobytes()
            if key not in seen:
                seen.add(key)
                out[f'{f.lower()}_{at}'] = a
                USED[f'{f.lower()}_{at}'] = used
    return out


def spread(a):
    """Gives texels that are not visible the colour of the nearest visible one, so no dark edge appears around signs."""
    hidden = a[..., 3] == 0
    if not hidden.any() or hidden.all():
        return a
    from scipy.ndimage import distance_transform_edt
    y, x = distance_transform_edt(hidden, return_distances=False, return_indices=True)
    a = a.copy()
    a[..., :3] = a[y, x, :3]
    return a


def smooth(a):
    """Colours that only change slowly (bars, shades): the enlarger would keep their steps."""
    c = a.astype(np.int32)
    across, down = np.abs(np.diff(c, axis=1)), np.abs(np.diff(c, axis=0))
    return a.shape[0] * a.shape[1] > 3000 and max(across.max(initial=0), down.max(initial=0)) <= 10


def body(name, a):
    """The used part of a picture; its edges go on over the unused rest. Frames are put together from such pieces: the rest must
    not shine through at the seams."""
    w, h = USED[name]
    full = a.shape
    a = calm(name, a)[:h, :w]
    return np.pad(spread(a), ((0, full[0] - h), (0, full[1] - w), (0, 0)), 'edge')


def calm(name, a):
    """Repairs what the PS2's 256 colours did to a picture, where enlarging would make it stand out."""
    seen = a[..., 3] > 0
    if not seen.any():
        return a
    c = a[seen]
    a = a.copy()
    if a.shape[0] <= 32 and c[:, :3].max() < 70 and len(np.unique(c[:, :3], axis=0)) > 1:  # dark writing, dotted with a second black
        a[..., :3] = (c[:, :3].astype(float) * c[:, 3:]).sum(0) / c[:, 3].sum() + 0.5
    if name in SPECKS:  # red and blue dots in a grey badge
        from scipy.ndimage import gaussian_filter
        full = spread(a)[..., :3].astype(float)
        grey = full @ [0.299, 0.587, 0.114]
        hue = gaussian_filter(full - grey[..., None], (2, 2, 0))
        a[..., :3] = np.clip(gaussian_filter(grey, 0.6)[..., None] + hue + 0.5, 0, 255)
    return a


def slope(a, big):
    """Bars that fade in steps (few colours) fade evenly instead. a: original, big: the same enlarged."""
    if a.shape[1] < 24 or a.shape[0] < 6:
        return big
    k = big.shape[1] // a.shape[1]
    middle = a[a.shape[0] // 2].astype(int)
    same = np.abs(a.astype(int) - middle).max((1, 2)) <= 1
    edges = np.nonzero(np.abs(np.diff(middle, axis=0)).max(1))[0] + 1
    starts = np.concatenate([[0], edges, [len(middle)]])
    if same.mean() < 0.95 or len(edges) < 4 or np.diff(starts).max() < 5 or np.abs(np.diff(middle, axis=0)).max() > 24:
        return big
    centre = (starts[:-1] + starts[1:]) / 2
    x = (np.arange(len(middle) * k) + 0.5) / k
    even = np.stack([np.interp(x, centre, middle[starts[:-1], c]) for c in range(4)], 1)
    big = big.copy()
    for y in range(len(a)):  # all rows, or a piece that is repeated would show its edges
        big[y * k:(y + 1) * k] = even + 0.5
    return big


def lines(a):
    """The thin dark lines over the pictures that fill the screen: (picture without them, the lines), or None."""
    from scipy.ndimage import uniform_filter, uniform_filter1d
    c = a.astype(np.float32)
    up = c.mean((1, 2)) - uniform_filter1d(c.mean((1, 2)), 9)
    if a.shape[:2] != (448, 640):
        return None
    score = [np.mean(up[p:] * up[:-p]) / np.mean(up * up) for p in range(2, 9)]
    p = 2 + int(np.argmax(np.array(score) > 0.75 * max(score)))
    if max(score) < 0.4:
        return None
    high = c - uniform_filter1d(uniform_filter1d(c, p, axis=0), 1 + p % 2 + 1 if p % 2 == 0 else 1, axis=0)
    only = np.zeros_like(c)
    for i in range(p):
        only[i::p] = uniform_filter(high[i::p], (5, 41, 1))
    return c - only, only


def enlarge(a, times=4):
    a = spread(a)
    found = lines(a[..., :3])
    if found:
        plain, only = found
        big = make_world.enlarge_rgb(np.clip(plain + 0.5, 0, 255).astype(np.uint8), clean=5).astype(np.float32)
        size = big.shape[1], big.shape[0]
        for c in range(3):
            big[..., c] += np.asarray(Image.fromarray(only[..., c]).resize(size, Image.BICUBIC))
        return np.dstack([np.clip(big + 0.5, 0, 255).astype(np.uint8), make_world.enlarge_alpha(a[..., 3])])
    if smooth(a):
        big = np.asarray(Image.fromarray(a).resize((a.shape[1] * times, a.shape[0] * times), Image.BICUBIC))
        return np.clip(big, a.min((0, 1)), a.max((0, 1))).astype(np.uint8)
    colour = make_world.enlarge_rgb(a[..., :3], clean=5 if times == 8 else 0)  # photos; writing stays exact
    alpha = make_world.enlarge_alpha(a[..., 3])
    if times == 8:  # once more: from 4 to 16 times, then half of that
        colour = np.asarray(Image.fromarray(make_world.enlarge_rgb(colour)).resize((a.shape[1] * 8, a.shape[0] * 8), Image.LANCZOS))
        alpha = np.asarray(Image.fromarray(alpha).resize((a.shape[1] * 8, a.shape[0] * 8), Image.BICUBIC))
    return np.dstack([colour, alpha])


def main():
    only = set(sys.argv[1:])  # names of big pictures to make again; the sheets are always made
    os.makedirs(OUT, exist_ok=True)
    all_ = pictures()
    lines = {}

    def line(name, file, times, x, y):
        a = all_[name]
        h, w = a.shape[:2]
        lines[name] = f'menu/{file}.png {times} {x} {y} {w} {h} {make_world.fingerprint(a):016x} {make_world.fingerprint(a[h // 2]):016x}'

    big = [n for n, a in all_.items() if a.shape[0] * a.shape[1] > 16000]
    small = sorted((n for n in all_ if n not in set(big)), key=lambda n: -all_[n].shape[0])
    sheets, x, y, row = [], GAP, GAP, 0
    for n in small:
        h, w = all_[n].shape[:2]
        if not sheets or x + w + GAP > SHEET:
            x, y, row = GAP, y + row + 2 * GAP, 0
        if not sheets or y + h + GAP > SHEET:
            sheets.append([])
            x, y = GAP, GAP
        sheets[-1].append((n, x, y))
        x += w + 2 * GAP
        row = max(row, h)

    def sheet(k):
        s = np.zeros((SHEET, SHEET, 4), np.uint8)
        for n, x, y in sheets[k]:
            a = body(n, all_[n])
            h, w = a.shape[:2]
            s[y - GAP:y + h + GAP, x - GAP:x + w + GAP] = np.pad(a, ((GAP, GAP), (GAP, GAP), (0, 0)), 'edge')
        b = np.dstack([make_world.enlarge_rgb(s[..., :3]), make_world.enlarge_alpha(s[..., 3])])
        for n, x, y in sheets[k]:
            a = body(n, all_[n])
            h, w = a.shape[:2]
            part = b[y * 4:(y + h) * 4, x * 4:(x + w) * 4]
            one = np.unique(a.reshape(-1, 4)[:, :3], axis=0)
            if len(one) == 1:  # writing in one colour
                part[..., :3] = one[0]
            part[:] = slope(a, part)
            part[:] = slope(a.swapaxes(0, 1), part.swapaxes(0, 1)).swapaxes(0, 1)
            line(n, f'sheet{k}', 4, x, y)
        Image.fromarray(b).save(os.path.join(OUT, f'sheet{k}.png'))

    def single(n):
        h, w = all_[n].shape[:2]
        times = 8 if w == 320 and h in (224, 240) else 4
        if not only or n in only:
            Image.fromarray(enlarge(body(n, all_[n]), times)).save(os.path.join(OUT, n + '.png'))
        line(n, n, times, 0, 0)

    with ThreadPoolExecutor(3) as pool:
        for _ in list(pool.map(sheet, range(len(sheets)))) + list(pool.map(single, big)):
            pass
    with open(os.path.join(make_world.OUT, 'menu.txt'), 'w', newline='\n') as f:
        f.write('# Made by textures/make_menu.py\n' + '\n'.join(lines[n] for n in all_) + '\n')
    print(len(big), 'big pictures,', len(small), 'small ones on', len(sheets), 'sheets')


if __name__ == '__main__':
    main()
