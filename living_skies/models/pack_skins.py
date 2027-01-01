# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_skins.py: the paint of the game's own planes that stand parked (planes.py), from the sharp pictures of textures/make_planes.py
-> textures/remaster/models/skins.bin (loadSkins, gs_hw_rocks.inl): BC7 (mode 6), one layer a plane, all sizes. Not in git: made from the game's art."""
import os, sys, struct
from concurrent.futures import ProcessPoolExecutor
import numpy as np
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, '..', '..', 'textures', 'remaster')
SKINS = ['f16c_h', 'f15e_h', 'f14d_h', 'fa18e_h', 'low_c130_l']; W, H = 4096, 2048
WEIGHTS = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], 'f4') / 64


def bc7(a):  # (h, w, 3) uint8, whole blocks -> (blocks, 2) uint64
    h, w = a.shape[:2]; b = a.reshape(h // 4, 4, w // 4, 4, 3).swapaxes(1, 2).reshape(-1, 16, 3).astype('f4'); mid = b.mean(1, keepdims=True); d = b - mid
    c = np.einsum('nki,nkj->nij', d, d); v = np.ones((len(b), 3), 'f4') + np.array([.01, .02, 0], 'f4')
    for _ in range(6): v = np.einsum('nij,nj->ni', c, v); v /= np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-6)
    t = np.einsum('nki,ni->nk', d, v); e = [np.clip(mid[:, 0] + v * t.min(1)[:, None], 0, 255), np.clip(mid[:, 0] + v * t.max(1)[:, None], 0, 255)]
    e = [np.clip(np.round((x - 1) / 2), 0, 127).astype('i4') for x in e]  # 7 bits and a last one, here always 1 (so that alpha is 255)
    x0, x1 = e[0] * 2 + 1., e[1] * 2 + 1.; way = x1 - x0; n = np.maximum((way ** 2).sum(1), 1e-6); s = np.clip(np.einsum('nki,ni->nk', b - x0[:, None], way) / n[:, None], 0, 1)
    k = np.abs(s[..., None] - WEIGHTS).argmin(-1); turn = k[:, 0] > 7; k[turn] = 15 - k[turn]; e0 = np.where(turn[:, None], e[1], e[0]).astype('u8'); e1 = np.where(turn[:, None], e[0], e[1]).astype('u8')
    U = np.uint64; lo = np.full(len(b), 64, 'u8'); at = 7
    for q in range(3): lo |= e0[:, q] << U(at) | e1[:, q] << U(at + 7); at += 14
    lo |= U(127) << U(49) | U(127) << U(56) | U(1) << U(63); hi = np.ones(len(b), 'u8'); at = 1; k = k.astype('u8')
    for q in range(16): hi |= k[:, q] << U(at); at += 3 if q == 0 else 4
    return np.stack([lo, hi], 1).astype('<u8')


def layer(name):
    im = Image.open(os.path.join(root, 'world', f'plane_{name}.png')).convert('RGB'); im = im.resize((W, H), Image.LANCZOS) if im.size != (W, H) else im; a = np.asarray(im); out = []
    if 'c130' in name:  # its pale blue grey turned lilac in the pink light of mission 5; the badges and the orange band keep their colour
        f = a.astype('f4'); g = f.mean(2, keepdims=True); strong = np.clip((np.ptp(f, axis=2, keepdims=True) - 45) / 40, 0, 1); a = (g * np.array([1.01, 1., .97], 'f4') * (1 - strong) * .75 + f * (1 - (1 - strong) * .75)).clip(0, 255).round().astype('u1')
    while a.shape[0] >= 4: out.append(bc7(a).tobytes()); a = a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2, 3).astype('f4').mean((1, 3)).round().astype('u1')
    return b''.join(out), len(out)


if __name__ == '__main__':
    with ProcessPoolExecutor(5) as p: made = list(p.map(layer, SKINS))
    with open(os.path.join(root, 'models', 'skins.bin'), 'wb') as f:
        f.write(b'LSK1' + struct.pack('<4I', W, H, len(SKINS), made[0][1]))
        for m, _ in made: f.write(m)
        print('skins.bin %.1f MB, %d planes, %d sizes' % (f.tell() / 1e6, len(SKINS), made[0][1]))
