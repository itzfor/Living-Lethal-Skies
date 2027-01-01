# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 8: refinery, pipelines, drilling platform."""
MARK = '76ec6c4e27'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    for p in t.face: print('PIECE', p, dress(t, p, 'plant'))
