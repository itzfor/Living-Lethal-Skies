# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""pack_targets.py <targets.json from same_targets.py> <out.bin> <npz from make_targets.py> ...: textures/remaster/models/targets.bin (loadFittings, gs_hw_models.inl)."""
import sys, json, struct
import numpy as np
every = json.load(open(sys.argv[1])); parts, rounds, to, vs, ix = [], [], [], [], []; nv = ni = 0
for name in sys.argv[3:]:
    d = np.load(name); who = [e for e in every if e['mark'] == str(d['mark']) or 'also' in d and e['mark'] in d['also']]; assert who, name
    for k, piece in enumerate(d['pieces']):
        gone = (int(d['after'][k]) + 1) << 16 if 'after' in d else 0  # seen only once that piece is shot off
        every_ = [d[f'{k}_{l}_p'].reshape(-1, 3) for l in range(3) if f'{k}_{l}_p' in d]; w = np.concatenate(every_); mid = (w.min(0) + w.max(0)) / 2
        for e in who: to += [(e['mission'], e['first'], e['pieces'], p | gone, len(rounds)) for p in [int(piece)] + [c[0] for c in e.get('copies', []) if 'copies' in d and d['copies'] and c[1] == piece]]
        rounds.append((*mid, float(np.linalg.norm(w - mid, axis=1).max())))
        for l in range(3):
            if f'{k}_{l}_p' not in d: parts.append((ni, 0, nv, 0)); continue
            p, n, c, m, a = (d[f'{k}_{l}_{q}'] for q in 'pncma'); o = np.zeros(len(p) * 3, [('p', '<f4', 3), ('n', 'i1', 4), ('c', 'u1', 4)]); n = n.reshape(-1, 3); n = n / np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-6)
            o['p'] = p.reshape(-1, 3); o['n'][:, :3] = np.round(n * 127); o['n'][:, 3] = np.round(a.reshape(-1) * 127); o['c'][:, :3] = np.round(np.clip(c.reshape(-1, 3) if c.ndim == 3 else np.repeat(c, 3, 0), 0, 1) * 255); o['c'][:, 3] = np.round(np.repeat(m, 3) * 85)
            u, back = np.unique(o, return_inverse=True); parts.append((ni, len(back), nv, 0)); vs.append(u); ix.append(back.reshape(-1).astype('<u4')); nv += len(u); ni += len(back)
    print(str(d['mark']), len(d['pieces']), 'parts on', '; '.join('mission %d %s' % (e['mission'], e['objects']) for e in who))
for e in every + [dict(mission=2, first=345, pieces=9, objects=list(range(100, 120)))]: to += [(e['mission'], e['first'], e['pieces'], i, 0xFFFFFFFF) for i in e['objects']]  # noteModelShift
with open(sys.argv[2], 'wb') as f:
    f.write(b'LSF1' + struct.pack('<5I', 1, len(rounds), nv, ni, len(to)) + np.array(rounds, '<f4').tobytes() + np.array(to, '<u4').tobytes() + np.array(parts, '<u4').tobytes())
    for o in vs: f.write(o.tobytes())
    for i in ix: f.write(i.tobytes())
print(len(rounds), 'parts', nv, 'corners', ni // 3, 'triangles', len(to), 'entries')
