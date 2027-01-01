# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 9: the four radar dishes on the hill tops: rails round the platform, equipment on it."""
MARK = 'fa837cc1f2'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.face: print('PIECE', p, dress(t, p, 'army', tone=((.60, .605, .61), (.42, .43, .44)), gap=13., low=-1e3))
