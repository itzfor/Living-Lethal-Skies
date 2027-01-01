# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 15: the fortress in the crater."""
MARK = '3e2b0fa846'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.face: print('PIECE', p, dress(t, p, 'army', tone=((.34, .30, .28), (.27, .24, .23))))
