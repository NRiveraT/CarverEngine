#!/bin/bash
# pic.sh out level camera size [args] : clean picture in Play view with the current engine, a few quick tries if the memory guard stops it
P=C:/carver-scratch; o=$P/side/pics/$1; l=$2; c=$3; z=$4; shift 4; rm -f $o.png
sed -i "s/\"fovDeg\": *[0-9.]*/\"fovDeg\": ${FOV:-75}.0/" $P/cover/root/assets/player.actor.json
for k in 1 2 3 4 5; do rm -f $o.bmp; LOCALAPPDATA="$(cygpath -w $P/pUser)" timeout 40 $P/cover/root/bin_${BIN:-j}/CarverEngine.exe $P/cover/root/levels/$l.scene.json --renderer vulkan --play --offscreen --offscreen-size $z --hide-ui --no-vsync --frames ${N:-25} --camera $c "$@" --screenshot $o.bmp >$o.log 2>&1 </dev/null; e=$?; [ -f $o.bmp ] && break; case $e in 1|3|21|23|24) sleep 1.5;; *) break;; esac; done
echo "$1 exit $e try $k"; [ -f $o.bmp ] && python $P/topng.py $o.bmp $o.png
