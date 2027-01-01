# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""World 04 (mission 4): the canyon at sunset; see wild.py (climate 'canyon'): firs in groves and fallen rock on the high land along the rim. The whole bottom is
a river whose surface lies at 50 m (the land under it is 0 to 49): nothing of ours in it, nor on the walls."""
exec(open(os.path.join(here, '..', 'worlds', 'wild.py')).read())
def build(w): wild(w, 4, 'canyon', river=50., trees=14000, crags=700, stones=1600, scrub=1200)
