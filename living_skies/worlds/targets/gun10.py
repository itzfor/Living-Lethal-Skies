# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Missions 10 and 19: the walking gun. Rails, hatches and air plants on its level tops; every part turns and walks with the piece it stands on."""
MARK = '4be25a25b1'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.face: print('PIECE', p, dress(t, p, 'army', tone=((.40, .405, .40), (.30, .305, .31)), gap=15., low=-1e3))
