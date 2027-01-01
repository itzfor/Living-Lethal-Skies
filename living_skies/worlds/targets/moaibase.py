# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 3: harbour base among the moai (the statues stay as they are)."""
MARK = '8dd8b566b7'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in [p for p in t.face if p > 43]: print('PIECE', p, dress(t, p, 'army', tone=((.50, .49, .46), (.38, .38, .36))))
