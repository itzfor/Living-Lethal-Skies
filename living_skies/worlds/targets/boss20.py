# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 20: the last enemy, the great fortress with its gun: rails, machines and aerials on its level tops."""
MARK = '9b20b62343'
COPIES = True
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.once(): print('PIECE', p, dress(t, p, 'army', tone=((.40, .405, .42), (.30, .305, .32)), gap=46., low=-1e3, rail=.5))
