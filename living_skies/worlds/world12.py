# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""World 12 (mission 12): the canyon of the launch towers in the storm; see wild.py (climate 'canyon'): dead trees, much fallen rock, and the enemy's red lamps on masts along the rim."""
exec(open(os.path.join(here, '..', 'worlds', 'wild.py')).read())
def build(w):
    wild(w, 12, 'canyon', tree='dead', trees=8000, scrub=900, stones=3200, shore=-1., rock=(.265, .158, .108), made=32 + 14, moss=0.)
    rng = np.random.default_rng(1212); w.kind('mast', lambda l: (k := Kit(l), k.block(0, -1.5, 0, 3., 2.2, 3., CONCRETE), mast(k, 0, .6, 0, 26., True, .3))[0]); low = w.land < 3; made = 0; put = []
    for j, i in rng.permutation(np.argwhere((w.land > 250))).tolist():  # on the rim, 60 to 200 m from the bottom's edge
        x, z = i * 64., j * 64.; near_low = low[max(j - 5, 0):j + 6, max(i - 5, 0):i + 6].any()
        if made < 90 and near_low and 500 < x < 20000 and 500 < z < 20000 and all(math.hypot(x - a, z - b) > 480 for a, b in put): w.place('mast', x, z, None, 0., ring=1.5); put.append((x, z)); made += 1
    print('masts', made)
