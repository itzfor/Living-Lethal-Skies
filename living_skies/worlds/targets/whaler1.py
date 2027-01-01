# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""Mission 1: the three factory ships in the harbour (two hulls, bow and stern): rails, hatches, tanks and pipes on the work deck aft, rafts and aerials on the forecastle and bridge."""
MARK = '63197bbbd8'
exec(open(os.path.join(os.path.dirname(PLAN), 'auto.py')).read())
def build(t):
    print('PIECE 2', dress(t, 2, 'plant', tone=((.36, .37, .37), (.33, .20, .14)), gap=17., low=-1e3))
    print('PIECE 3', dress(t, 3, 'army', tone=((.50, .51, .50), (.36, .37, .37)), gap=13., low=-1e3))
