# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 7: the low blocks of the ruined city, one object of 229 blocks in 73 shapes. Each shape is dressed once."""
MARK = '894ab5c4ce'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'worn', gap=15., low=-1e3, host=[p]))
