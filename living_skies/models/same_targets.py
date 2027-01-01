# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""same_targets.py [out.json]: every kind of ground object of every mission (memory copies tests/runs/o<m>/ram.bin), and which are one and
the same shape in several missions: then its new parts are built once. The game's model numbers count per mission, so the corners are compared."""
import sys, os, json, hashlib, collections, multiprocessing
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); RUNS = os.path.join(here, '..', 'tests', 'runs')
def mission(m):
    f = os.path.join(RUNS, f'o{m}', 'ram.bin')
    if not os.path.exists(f): return []
    sys.argv = ['x', f, '0']; sys.path.insert(0, here); import read_model as r
    out = {}
    for i in range(48, 256):
        a = r.ob.objs + i * 0x130
        if r.u(a) & 0x80000000: continue
        c = r.u(a + 0xCC); k = (c & 0xFFFF, c >> 16)
        if not 0 < k[1] < 1024: continue
        if k in out: out[k]['objects'].append(i); continue
        try: ps, _ = r.pieces(i); shape = [(n, r.model(q)[0][:, :, :3]) if q else (n, np.zeros((0, 3, 3), 'f4')) for n, _, _, q in ps]
        except Exception as e: print('mission', m, 'object', i, e); continue
        w = np.concatenate([s.reshape(-1, 3) for _, s in shape if len(s) > 2] or [np.zeros((1, 3))])
        at = {}; copies = [[n, at.setdefault(q, n)] for n, _, _, q in ps if q]  # a whole town: 654 pieces of 73 shapes
        out[k] = dict(mission=m, first=k[0], pieces=k[1], objects=[i], triangles=sum(len(s) for _, s in shape), copies=[c for c in copies if c[0] != c[1]], size=(w.max(0) - w.min(0)).round(1).tolist(),
                      mark=hashlib.md5(b''.join(np.round(s, 2).tobytes() + bytes([n & 255]) for n, s in shape)).hexdigest()[:10])
    return list(out.values())
if __name__ == '__main__':
    with multiprocessing.Pool(6, maxtasksperchild=1) as p: every = sum(p.map(mission, range(1, 21), 1), [])  # a fresh process each: objects.py keeps the first memory it reads
    kinds = collections.defaultdict(list)
    for e in every: kinds[e['mark']].append(e)
    for mark, es in sorted(kinds.items(), key=lambda t: (t[1][0]['mission'], t[1][0]['first'])):
        print(mark, es[0]['pieces'], 'pieces', es[0]['triangles'], 'triangles', es[0]['size'], '; '.join('mission %d: %s' % (e['mission'], str(e['objects']) if len(e['objects']) < 7 else '%d..%d (%d)' % (e['objects'][0], e['objects'][-1], len(e['objects']))) for e in es))
    print(len(kinds), 'kinds')
    if len(sys.argv) > 1: json.dump(every, open(sys.argv[1], 'w'))
