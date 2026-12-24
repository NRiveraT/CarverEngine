#!/bin/bash
# shot.sh out level camera size : clean full-frame picture from a scratch level (Play view, no guides)
S=C:/carver-scratch; cd $S/cover
rm -f $S/cover/$1.bmp
for k in 1 2 3; do LOCALAPPDATA="$(cygpath -w $S/pUser)" timeout 60 $S/cover/root/bin_s/CarverEngine.exe $S/cover/root/levels/$2.scene.json --renderer vulkan --play --offscreen --offscreen-size $4 --hide-ui --no-vsync --frames ${N:-30} --camera $3 --screenshot $S/cover/$1.bmp >$S/cover/$1.log 2>&1 </dev/null; e=$?; [ $e = 24 ] || [ $e = 1 ] || break; done
echo "$1 exit $e"; python $S/topng.py $S/cover/$1.bmp $S/cover/$1.png
