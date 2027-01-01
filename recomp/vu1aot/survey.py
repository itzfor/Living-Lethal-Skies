# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
import sys, os, collections
sys.path.insert(0, os.path.dirname(__file__))
from vudecode import *
d = sys.argv[1]
entries = collections.defaultdict(set)
for line in open(os.path.join(d, 'entries.txt')):
    h, pc = line.split(); entries[h].add(int(pc, 16))
ops = collections.Counter()
for h, ents in sorted(entries.items()):
    img = open(os.path.join(d, f'vu1img_{h}.bin'), 'rb').read()
    pcs, rets, probs = reachable(img, ents)
    print(h, 'entries', len(ents), 'pairs', len(pcs), 'rets', len(rets), 'problems', probs[:5])
    for pc in pcs:
        p = Pair(img, pc); ops[p.up] += 1; ops[p.low] += 1
        if p.dbit or p.tbit: ops['D/T-bit'] += 1
print(sorted(ops.items(), key=lambda x: -x[1]))
