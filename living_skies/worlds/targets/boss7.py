# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 7: the great walking and flying machine (654 pieces, 73 shapes; each shape is dressed once)."""
MARK = '894ab5c4ce'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'army', tone=((.36, .36, .37), (.28, .28, .29)), gap=26., low=-1e3, rail=.45, host=[p]))
