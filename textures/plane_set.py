# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""python -I textures/plane_set.py yours|before [name ...]: puts your upscaled plane pictures (PLANE_textures/upscaled/<folder>/<name>.png) into the game, or takes them out.
  No names: all that lie there. Names as in PLANE_textures/original, for example f16c_h f16c_l. The F-14 near is left to f14_skin.py. Restart the game afterwards.
Nothing is overwritten: yours becomes remaster/world/plane_..._yours.png beside make_planes.py's, only the name in world.txt changes. The see-through marks (alpha) are the game's.
With <name>_normal, _roughness, _metallic all three: one picture of them in remaster/surface (R, G normal x, y, OpenGL; B roughness; A metallic), used by planeLight; "before" removes it.
Weapons, cockpit and giant enemies go the same way to remaster/objects and pictures.txt. The giants keep the game's own light, their maps only shape it (gs_hw_renderer.inl, giantLight).
check_upscaled.py first: is the layout the same?"""
import glob, os, re, site, sys
from concurrent.futures import ThreadPoolExecutor
sys.path.append(site.getusersitepackages())
import numpy as np
from PIL import Image
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'); rem = os.path.join(root, 'textures', 'remaster'); ups = os.path.join(root, 'PLANE_textures', 'upscaled'); index = os.path.join(rem, 'world.txt')
KIND = {'1_player_near': 'plane_', '2_far': 'plane_low_', '3_enemy': 'plane_enemy_', '4_weapons': '', '6_cockpit_inside': '', '7_giant_enemies_air': '', '7_giant_enemies_ground': ''}
list2 = os.path.join(rem, 'pictures.txt')
def put(n, f, old, skin, to):
    was = Image.open(old).convert('RGBA'); new = Image.open(f).convert('RGB'); assert new.size == was.size, (n, new.size, 'must be', was.size)
    Image.fromarray(np.dstack([np.asarray(new), np.asarray(was)[..., 3]])).save(to)
    maps = [f[:-4] + k + '.png' for k in ('_normal', '_roughness', '_metallic')]
    if all(map(os.path.exists, maps)):
        normal, rough, metal = (Image.open(m).convert(k) for m, k in zip(maps, ('RGB', 'L', 'L'))); assert normal.size == rough.size == metal.size, n
        Image.fromarray(np.dstack([np.asarray(normal)[..., :2], np.asarray(rough), np.asarray(metal)])).save(skin)
which, names = sys.argv[1], sys.argv[2:]; assert which in ('yours', 'before')
text = open(index, newline='').read(); more = open(list2, newline='').read(); done = []; jobs = []
for folder, start in KIND.items():
    for f in sorted(glob.glob(os.path.join(ups, folder, '*.png'))):
        n = os.path.basename(f)[:-4]
        if n.endswith(('_normal', '_roughness', '_metallic')) or n == 'f14d_h' or names and n not in names: continue
        name = start + n if start else dict(missiles_and_bombs='weapon').get(n, n); where = 'world' if start else 'objects'; old = os.path.join(rem, where, name + '.png'); skin = os.path.join(rem, 'surface', name + '.png'); tag = '_yours' if which == 'yours' else ''
        if not os.path.exists(old): print(n, 'left out: the game has the same picture for another plane'); continue
        if tag: jobs.append((n, f, old, skin, os.path.join(rem, where, name + '_yours.png')))
        elif os.path.exists(skin): os.remove(skin)
        if not start:
            more, k = re.subn(r'(?m)^objects/%s(_yours)?\.png ' % name, 'objects/%s%s.png ' % (name, tag), more); assert k >= 1, name
            done.append(n); continue
        text, k = re.subn(r'(?m)^world/%s(_yours)?\.png ' % name, 'world/%s%s.png ' % (name, tag), text); assert k == 1, name
        done.append(n)
with ThreadPoolExecutor(4) as pool: list(pool.map(lambda j: put(*j), jobs))
open(index, 'w', newline='').write(text); open(list2, 'w', newline='').write(more); print(which + ':', *done)
