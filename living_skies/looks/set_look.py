# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""set_look.py plane|picture <mission> name=numbers ...: changes or adds lines under [mission N] of looks/plane.txt or looks/picture.txt, notes stay."""
import os, re, sys
def put(which, m, **new):
    p = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'textures', 'remaster', 'looks', which + '.txt'); s = open(p, newline='', encoding='utf-8').read(); nl = '\r\n' if '\r\n' in s else '\n'; L = s.split(nl)
    a = L.index(f'[mission {m}]') + 1; b = next((k for k in range(a, len(L)) if L[k].startswith('[mission') or L[k].startswith('# ---')), len(L))
    for k, v in new.items():
        at = [i for i in range(a, b) if L[i].split('=')[0].strip() == k]; note = L[at[0]][L[at[0]].index('#'):] if at and '#' in L[at[0]] else ''; w = 12 if which == 'plane' else 16; line = f'{k:{w}} = {v}'; line = f'{line:37} {note}' if note else line
        if at: L[at[0]] = line
        else:
            while L[b - 1] == '': b -= 1
            L.insert(b, line); b += 1
    open(p, 'w', newline='', encoding='utf-8').write(nl.join(L))
if __name__ == '__main__': put(sys.argv[1], int(sys.argv[2]), **dict(x.split('=', 1) for x in sys.argv[3:]))
