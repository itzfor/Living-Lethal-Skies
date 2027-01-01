#!/bin/bash
# wild.sh <mission to read> <missions to write, 5,19> [minus the look's own "sun =", if it has one]: a world of worlds/wild.py: photo, ground plans of ALL the game's objects, Blender, mission<N>.bin
cd "$(dirname "$0")"; W=../tests/runs/world$1; mkdir -p $W; B="/c/Program Files/Blender Foundation/Blender 5.3/blender.exe"
python photo.py $1 $W/photo.npz 2>&1 | tail -1; HOUSES_MOST=255 python -W ignore houses.py $1 $W/houses.npz 2>&1 | tail -1 | cut -c1-120
"$B" -b --factory-startup -P make_world.py -- $(printf ../worlds/world%02d.py $1) $W/houses.npz ../tests/runs/o$1/land.bin $W/world.npz 2>&1 | grep -v "^$\|Info\|Baking\|Fra:\|Blender \|Read \|Saved\|KIND" | tail -14
python -W ignore pack_world.py $W/world.npz ../tests/runs/o$1/land.bin $2 ${3:-.4866,.6444,.59} 0 2>&1 | tail -2
