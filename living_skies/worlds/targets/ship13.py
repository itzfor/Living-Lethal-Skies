# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Missions 13 and 17: the great enemy warship: rails along the decks, hatches, dishes and aerials where there is room."""
MARK = 'b9c68c2ebb'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.face:
        if p != 2: print('PIECE', p, dress(t, p, 'army', tone=((.44, .46, .47), (.34, .36, .37)), gap=13., low=-1e3))
