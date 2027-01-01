#!/bin/bash
# world.sh <plan number> <mission to read> <missions to write> [sun x,y,z] [foam]   houses -> Blender -> mission<N>.bin
cd "$(dirname "$0")"; W=../tests/runs/world$1; mkdir -p $W; B="/c/Program Files/Blender Foundation/Blender 5.3/blender.exe"
python houses.py $2 $W/houses.npz $W/houses.png 2>/dev/null | tail -30 | cut -c1-160 | head -${SHOW:-2} || exit 1
"$B" -b --factory-startup -P make_world.py -- $(printf ../worlds/world%02d.py $1) $W/houses.npz ../tests/runs/o$2/land.bin $W/world.npz 2>&1 | grep -v "^$\|Info\|Baking\|Fra:\|Blender \|Read \|Saved" | tail -25
python pack_world.py $W/world.npz ../tests/runs/o$2/land.bin $3 $4 $5 2>&1 | grep -v Warn | tail -8
