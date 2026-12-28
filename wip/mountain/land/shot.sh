#!/bin/bash
# shot.sh level tag camera(x,y,z,yaw,pitch) [extra]: one picture out/<tag>.png
W=C:/carver-scratch/wt; O=$W/work/mountain/land/out; mkdir -p $O; l=$1; t=$2; c=$3; shift 3
bash $W/engine.sh mountain levels/$l.scene.json --renderer vulkan --offscreen --offscreen-size 1280x720 --play --hide-ui --no-vsync --frames 60 --camera $c --screenshot $O/$t.bmp "$@" > $O/$t.log 2>&1; echo "$t exit $?"; bash $W/topng.sh $O/$t.bmp; grep -iE "error|warn|triang|chunk|memory" $O/$t.bmp.render.txt | head -8
