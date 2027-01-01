# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 13: the long boats at the quays."""
MARK = 'e01f54802a'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'army', tone=((.34, .36, .38), (.27, .29, .31)), gap=13., low=-1e3))
