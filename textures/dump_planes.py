# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Writes the game's own pictures of all planes, weapons and the pilot, unchanged, to PLANE_textures/original (see README.txt there)."""
import os, re, sys
import numpy as np
from PIL import Image, ImageDraw
here = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, here)
import plane_skins, game_pictures, make_world
OUT = os.path.join(here, '..', 'PLANE_textures')
known = {l.split()[0].split('/')[-1][:-4].replace('_yours', '').replace('_gray', ''): l.split()[-2:] for f in ('world.txt',) for l in open(os.path.join(here, 'remaster', f)) if l.strip() and l[0] != '#'}
made = []


def put(folder, name, a, game):
    a = np.asarray(a); h = a.shape[0]
    prints = [f'{make_world.fingerprint(a):016x}', f'{make_world.fingerprint(a[h // 2]):016x}']
    p = os.path.join(OUT, 'original', folder); os.makedirs(p, exist_ok=True); f = os.path.join(p, name + '.png')
    Image.fromarray(a[..., :3].copy()).save(f)
    assert (np.asarray(Image.open(f)) == a[..., :3]).all()
    mask = len(np.unique(a[..., 3])) > 1
    if mask:
        m = os.path.join(OUT, 'see_through_mask', folder); os.makedirs(m, exist_ok=True); Image.fromarray(np.minimum(a[..., 3].astype(int) * 2, 255).astype(np.uint8)).save(os.path.join(m, name + '.png'))
    made.append((folder, name, a, 'same as in the game' if known.get(game) == prints else 'game changes it when loading' if game in known else 'not in list', mask))


for f in plane_skins.files():
    b = os.path.basename(f)[:-4].lower(); folder = '2_far' if f.startswith('LOW') else '3_enemy' if f.startswith('ENEMY') else '1_player_near'
    put(folder, b, plane_skins.skin(f), 'plane_' + f[:-4].replace('/', '_').lower())
GIANTS = {'MEGAFORT.DAT': 'air', 'HUGEHEL1.DAT': 'air', 'HUGEHEL2.DAT': 'air', 'AIRCV.DAT': 'air', 'AIRCV2.TIM': 'air', 'AIRCV3.TIM': 'air', 'GNDCV.DAT': 'ground', 'GNDCV2.TIM': 'ground', 'WALKTANK.DAT': 'ground'}
for folder, path in [('4_weapons', 'BIT/OTHERS/WEAPON.DAT'), ('5_pilot', 'BIT/AIRCRAFT/COMMON.TIM'), ('6_cockpit_inside', 'BIT/COCKPIT/COCKPIT.DAT')] + [('7_giant_enemies_' + v, 'BIT/HUGE/' + k) for k, v in GIANTS.items()]:
    for n, a in game_pictures.world(path).items():
        put(folder, 'pilot_and_shared' if folder[0] == '5' else 'missiles_and_bombs' if folder[0] == '4' else n, a, n)
for folder, n, a, how, mask in made: print(f'{folder:18} {n:20} {a.shape[1]:4} x {a.shape[0]:<4} {how}{", mask" if mask else ""}')
w, h = 320, 176; im = Image.new('RGB', (w * 6, h * -(-len(made) // 6)), (40, 40, 60)); d = ImageDraw.Draw(im)
for k, (folder, n, a, _, _) in enumerate(made):
    p = Image.fromarray(a[..., :3].copy()); p.thumbnail((w - 4, h - 16)); x, y = k % 6 * w, k // 6 * h; im.paste(p, (x, y + 14)); d.text((x + 2, y + 1), folder[2:] + ' / ' + n, fill='white')
im.save(os.path.join(OUT, 'overview.png'))
