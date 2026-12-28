#!/bin/bash
# play.sh out level camera size : clean full-frame picture from a scratch level (Play view, no guides)
S=C:/carver-scratch; cd /c/Dev/CarverEngine
rm -f $S/mock/$1.bmp
for k in 1 2 3; do LOCALAPPDATA="$(cygpath -w $S/pUser)" $S/mock/root/bin/CarverEngine.exe $S/mock/lv/$2.scene.json --renderer vulkan --play --offscreen --offscreen-size $4 --hide-ui --no-vsync --frames ${N:-30} --camera $3 --screenshot $S/mock/$1.bmp >$S/mock/$1.log 2>&1; e=$?; [ $e = 24 ] || [ $e = 1 ] || break; done
echo "$1 exit $e"; python $S/topng.py $S/mock/$1.bmp $S/mock/$1.png
