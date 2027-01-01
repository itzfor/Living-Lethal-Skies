# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 11: the floating base, part 66."""
MARK = '18a70dd20c'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'town', tone=((.44, .455, .46), (.33, .35, .36)), gap=24., cell=260., low=30.))
