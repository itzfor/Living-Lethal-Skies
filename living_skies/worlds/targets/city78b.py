# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Missions 7 and 16, the ruined city, block 78 as it stands in 16: broken roof edges, machines and stair houses that still stand."""
MARK = '46f4f7a74d'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'worn', gap=18., low=-1e3))
