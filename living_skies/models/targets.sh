#!/bin/bash
# targets.sh [plan ...]: makes the parts of these targets (worlds/targets/<plan>.py; none given: only packs) and packs all of them into targets.bin.
cd "$(dirname "$0")"; R=../tests/runs/targets; mkdir -p $R; B="/c/Program Files/Blender Foundation/Blender 5.3/blender.exe"; [ -f $R/targets.json ] || python same_targets.py $R/targets.json > $R/targets.txt
for p in "$@"; do ( mark=$(sed -n "s/^MARK = '\(.*\)'/\1/p" ../worlds/targets/$p.py); read m o < <(python -c "import json;e=[e for e in json.load(open('$R/targets.json')) if e['mark']=='$mark'][0];print(e['mission'],e['objects'][0])")
  python read_model.py ../tests/runs/o$m/ram.bin ${o%$'\r'} $R/$p.obj.npz > /dev/null; "$B" -b --factory-startup -P make_targets.py -- ../worlds/targets/$p.py $R/$p.obj.npz $R/$p.npz 2>&1 | grep "DONE\|Error\|line " ) & done; wait
python pack_targets.py $R/targets.json ../../textures/remaster/models/targets.bin $(ls $R/*.npz | grep -v obj.npz)
