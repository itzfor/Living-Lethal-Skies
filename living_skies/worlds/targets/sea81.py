# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 11: bridges and piers of the floating base (81)."""
MARK = 'fc2bdf0a9f'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'plant', tone=((.50, .52, .52), (.52, .44, .16)), gap=80., cell=320., rail=.5))
