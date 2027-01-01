# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 14: the great fortress with its runway. The player lands there after taking it: the whole upper deck (height 15) stays empty, no rail across its two ends."""
MARK = '783a5c7e38'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def deck(p, rail): return p[1] < 17. and (abs(p[2]) > 585. if rail else True)
def build(t):
    for p in t.face: print('PIECE', p, dress(t, p, 'army', clear=deck, tone=((.52, .52, .52), (.40, .41, .42))))
