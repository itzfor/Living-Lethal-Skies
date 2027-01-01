# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Enlarges the skins of all planes 4 times (see plane_skins.py, make_world.py). Names that exist are kept; --all makes them
again, --marks makes those again that have writing (see plane_marks.py)."""
import os, sys
import make_world, plane_marks, plane_skins

args = {}
marks = {}
writing = plane_marks.load()
seen = set()
for f in plane_skins.files():
    a = plane_skins.skin(f)
    if a.tobytes() in seen:  # two planes with one skin
        continue
    seen.add(a.tobytes())
    name = 'plane_' + f[:-4].replace('/', '_').lower()
    marks[name] = writing.get(f[:-4], [])
    if '--all' in sys.argv or '--marks' in sys.argv and marks[name] or not os.path.exists(os.path.join(make_world.OUT, 'world', name + '.png')):
        args[name] = a
only = [a for a in sys.argv[1:] if a[0] != '-']  # names to make, for example f16
make_world.make({n: a for n, a in args.items() if not only or any(o in n for o in only)}, marks, clean=5)
