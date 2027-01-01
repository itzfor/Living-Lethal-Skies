#!/bin/bash
# make_yards.sh [out.bin]: all seven radar bases of mission 2, side by side, then the file for the game. Needs dish_new.npz (make_dish.py) big.npz (make_big.py) and tank.npz (make_tank.py).
M=$(cd "$(dirname "$0")" && pwd -W); R="$M/../tests/runs"; cd "$M"
for o in ${ONLY:-64 65 66 67 68 69 70}; do s=dishB; [ $o -lt 67 ] && s=big
"/c/Program Files/Blender Foundation/Blender 5.3/blender.exe" -b --factory-startup -P make_yard.py -- "$R/$s.npz" "$R/land2.bin" "$R/yard$o.npz" $o 2>&1 | grep "YARD\|Error" | sed "s/^/$o: /" & done; wait
python pack_model.py "$R/dish_new.npz" "$R/big.npz" "${1:-$M/../../textures/remaster/models/dish_b.bin}" "$R"/yard{64,65,66,67,68,69,70}.npz "$R/tank.npz"
