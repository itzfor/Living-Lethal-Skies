# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges the ground of every mission 4 times: textures/remaster/ground/<map>.bin (not in git: made from the game's own art).

Usage: python textures/make_ground.py [map numbers]   (without numbers: the maps that have no file yet)

A map file (MAPxx.RSX) holds the ground as 40 x 40 tiles of 64 x 64 texels. Together they are one picture of 2560 x 2560, so the
whole map is enlarged at once and the new tiles fit together without seams. The ground photographs are soft; a fine grain with
the same fineness as the map's own (but without its shapes) is added, in balance, so colours and the far view stay the same.

File: 'GRD1', number of tiles, number of colour sets; for each set and tile the fingerprints of the original (whole, middle row),
place of its data and its alpha (or 0xFFFFFFFF: with an alpha plane); then the tiles: 256 colours RGBX, 256 x 256 bytes
[, 256 x 256 bytes alpha].
"""
import glob, os, re, struct, sys
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image
from game_pictures import DATA, ORDER
from plane_skins import hsv_round
import make_world

OUT = os.path.join(make_world.OUT, 'ground')
Image.MAX_IMAGE_PIXELS = None


def _texel_places():
    """For each texel of a 64 x 64 picture with 8 bits a texel: its byte in the 32 x 32 upload with 32 bits a texel."""
    block = np.array([[0, 1, 4, 5, 16, 17, 20, 21], [2, 3, 6, 7, 18, 19, 22, 23], [8, 9, 12, 13, 24, 25, 28, 29], [10, 11, 14, 15, 26, 27, 30, 31]])
    even = [0, 4, 16, 20, 32, 36, 48, 52, 2, 6, 18, 22, 34, 38, 50, 54]
    odd = [33, 37, 49, 53, 1, 5, 17, 21, 35, 39, 51, 55, 3, 7, 19, 23]
    rows = [even, [v + 8 for v in even], odd, [v + 8 for v in odd]]
    col8 = np.array([[(v ^ 32 if c & 1 else v) + 64 * c for v in r] for c in range(4) for r in rows])
    col32 = np.array([[0, 1, 4, 5, 8, 9, 12, 13], [2, 3, 6, 7, 10, 11, 14, 15]])
    where = {}
    for y in range(32):
        for x in range(32):
            for b in range(4):
                where[block[y // 8, x // 8] * 256 + (y % 8 // 2 * 16 + col32[y % 2, x % 8]) * 4 + b] = (y * 32 + x) * 4 + b
    out = np.array([[where[block[y // 16, x // 16] * 256 + col8[y % 16, x % 16]] for x in range(64)] for y in range(64)])
    return out + 4 * (out >= 2048)  # a VIF code of 4 bytes stands in the middle of the data


PLACES = _texel_places()


def read_map(m):
    """The map's picture as colour numbers (2560 x 2560) and its own 256 colours; None for the two maps made of models (4, 12)."""
    path = os.path.join(DATA, f'BIT/MAPDATA/M{m:02}/MAP{m:02}.RSX')
    if not os.path.exists(path):
        return None
    d = open(path, 'rb').read()
    at = struct.unpack('<1604I', d[:6416])
    if at[2] - at[1] < 5000:
        return None
    tiles = np.stack([np.frombuffer(d, np.uint8, 4100, at[i + 1] + 112)[PLACES] for i in range(1600)])
    return tiles.reshape(40, 40, 64, 64).swapaxes(1, 2).reshape(2560, 2560), colours(d[at[1601] - 1024:at[1601]])


def colours(b):
    p = np.frombuffer(b, np.uint8).reshape(256, 4)[ORDER].copy()
    for c in p:
        c[:3] = hsv_round(*map(int, c[:3]))
    return p


def grain(light):
    """A pattern of 1024 x 1024 as fine as the map's own, without shapes, and how strong it is at each place."""
    from scipy.ndimage import gaussian_filter as soft
    fine = light - soft(light, 2.0)
    strong = np.sqrt(soft(fine * fine, 6.0))
    even = np.clip(fine / (strong + 0.6), -2.5, 2.5)
    size = sum(np.abs(np.fft.rfft2(even[y:y + 1024, x:x + 1024])) ** 2 for y in (0, 768, 1536) for x in (0, 768, 1536)) ** 0.5
    turn = np.fft.rfft2(np.random.default_rng(1).standard_normal((1024, 1024)))
    g = np.fft.irfft2(size * turn / (np.abs(turn) + 1e-9), (1024, 1024))
    g = (g - g.mean()) / g.std()
    # How strong: looked at in small windows and taken from the quieter side, so that a lake stays smooth right up to its shore.
    from scipy.ndimage import minimum_filter
    near = soft(minimum_filter(np.sqrt(soft(fine * fine, 1.5)), 5), 1.5)
    return g.astype(np.float32), np.minimum(strong, near * 1.6).astype(np.float32)


def enlarge_map(rgb):
    big = make_world.enlarge_rgb(rgb).astype(np.float32)
    g, strong = grain(rgb.astype(np.float32) @ np.array([.3, .59, .11], np.float32))
    n = big.shape[0]
    strong = np.asarray(Image.fromarray(strong).resize((n, n), Image.BILINEAR))
    for y in range(0, n, 1024):
        big[y:y + 1024] += (np.tile(g, (1, n // 1024)) * strong[y:y + 1024] * 0.55)[..., None]
    return np.clip(big + 0.5, 0, 255).astype(np.uint8)


def write(name, index, sets):
    """index: the map as colour numbers; sets: the colours the game shows it in."""
    os.makedirs(OUT, exist_ok=True)
    head, body = [], []
    start = place = 12 + 1600 * len(sets) * 32
    for pal in sets:
        big = enlarge_map(pal[index][..., :3])
        original = pal[index]
        flat = len(np.unique(pal[np.unique(index), 3])) == 1
        alpha = None if flat else np.asarray(Image.fromarray(original[..., 3]).resize((10240, 10240), Image.BILINEAR))

        def tile(i):
            y, x = i // 40, i % 40
            t = original[y * 64:y * 64 + 64, x * 64:x * 64 + 64]
            b = big[y * 256:y * 256 + 256, x * 256:x * 256 + 256]
            q = Image.fromarray(b).quantize(256, Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
            p = np.zeros((256, 4), np.uint8)
            got = np.array(q.getpalette(), np.uint8).reshape(-1, 3)
            p[:len(got), :3] = got
            data = p.tobytes() + np.asarray(q).tobytes()
            one = int(t[0, 0, 3])
            if not flat:
                a = alpha[y * 256:y * 256 + 256, x * 256:x * 256 + 256]
                if (a == a[0, 0]).all():
                    one = int(a[0, 0])
                else:
                    one, data = 0xFFFFFFFF, data + a.tobytes()
            return make_world.fingerprint(t), make_world.fingerprint(t[32]), one, data
        with ThreadPoolExecutor(6) as pool:
            for whole, middle, one, data in pool.map(tile, range(1600)):
                head.append(struct.pack('<QQQII', whole, middle, place, one, 0))
                body.append(data)
                place += len(data)
    with open(os.path.join(OUT, name + '.bin'), 'wb') as f:
        f.write(b'GRD1' + struct.pack('<II', 1600, len(sets)) + b''.join(head) + b''.join(body))
    print(name, len(sets), 'colour set(s)', place >> 20, 'MB', flush=True)


if __name__ == '__main__':
    wanted = [int(a) for a in sys.argv[1:]] or [m for m in range(1, 22) if not os.path.exists(os.path.join(OUT, f'map{m:02}.bin'))]
    for m in wanted:
        r = read_map(m)
        if r:
            write(f'map{m:02}', r[0], [r[1]])
