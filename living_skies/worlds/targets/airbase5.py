# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Missions 5 and 19: hangars, tower and sheds of the air base."""
MARK = '562fa9acda'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'army', tone=((.45, .45, .46), (.34, .35, .36)), gap=18., host=[p]))
