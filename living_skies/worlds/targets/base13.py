# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 13: the arctic harbour: sheds, quays, cranes."""
MARK = '1e6be89961'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'army', tone=((.46, .48, .50), (.34, .36, .38)), gap=15., low=-1e3, host=[p]))
