# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Saves the pictures of the main menu and the title screen, straight from the game's files, as PNG in MENU_textures/original, with overview pages.
The number in a name is the picture's place in MAINMENU.GRP or TITLE.GRP (as in textures/remaster/menu.txt): it must stay.
Usage: python textures/dump_menu.py"""
import os
import numpy as np
from PIL import Image, ImageDraw
import make_menu

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'MENU_textures')


def kind(name, a):
    h, w = a.shape[:2]
    if name.startswith('title'):
        return '5_title_screen'
    if a[..., 3].min() == 128 and w >= 320:
        return '1_backgrounds'
    if (w, h) == (224, 173):
        return '2_mission_pictures'
    return '3_big_pictures' if w * h > 10000 else '4_buttons_and_text'


groups = {}
for name, a in make_menu.pictures().items():
    if name.startswith(('mainmenu', 'title')):
        a = a.copy()
        a[..., 3] = np.minimum(a[..., 3].astype(int) * 2, 255)  # the PS2's 128 = solid
        groups.setdefault(kind(name, a if False else np.dstack([a[..., :3], (a[..., 3].astype(int) + 1) // 2])), []).append((name, Image.fromarray(a, 'RGBA')))
for g, items in sorted(groups.items()):
    d = os.path.join(ROOT, 'original', g)
    os.makedirs(d, exist_ok=True)
    for n, im in items:
        im.save(os.path.join(d, n + '.png'))
    cw, ch = (200, 62) if g.startswith('4') else (330, 260)
    cols = 1980 // cw
    s = Image.new('RGB', (cols * cw, -(-len(items) // cols) * ch), (70, 90, 110))
    t = ImageDraw.Draw(s)
    for i, (n, im) in enumerate(items):
        x, y = i % cols * cw, i // cols * ch
        p = im.copy()
        p.thumbnail((cw - 10, ch - 18))
        s.paste(p, (x + 5, y + 2), p)
        t.text((x + 5, y + ch - 14), n, fill='white')
    s.save(os.path.join(ROOT, f'overview_{g}.png'))
    print(g, len(items), s.size)
