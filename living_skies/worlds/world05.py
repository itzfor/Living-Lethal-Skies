# Living Lethal Skies, Copyright (C) 2026 itzfor
# SPDX-License-Identifier: GPL-3.0-only (with additional terms: NOTICE.txt)
"""World 05 (missions 5 and 19): see wild.py (climate 'snow'); on the apron of the air base the things of airfield.py."""
exec(open(os.path.join(here, '..', 'worlds', 'wild.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'airfield.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'buildings.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'airbase.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'airbase2.py')).read()); exec(open(os.path.join(here, '..', 'worlds', 'airbase3.py')).read())
def build(w):
    wild(w, 5, 'snow'); airfield(w, (9055, 9191, 9327, 9463, 9599), 10625, 10752, (10800, (9150, 9235, 9545)), ground); airbase(w); airbase2(w); airbase3(w)
