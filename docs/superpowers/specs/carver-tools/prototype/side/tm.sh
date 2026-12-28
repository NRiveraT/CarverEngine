#!/bin/bash
# tm.sh rounds level... : GPU time at 2560x1440 and 1920x1080, levels take turns
P=C:/carver-scratch; cd $P/side; n=$1; shift
get(){ sed -n "s/^Mean $2 \([0-9.]*\) ms.*/\1/p" $1 | head -1; }
for r in $(seq 1 $n); do for l in "$@"; do o=$P/side/tm/$l-$r; for k in 1 2 3 4; do rm -f $o.bmp $o.bmp.render.txt
 LOCALAPPDATA="$(cygpath -w $P/pUser)" timeout 25 $P/cover/root/bin_j/CarverEngine.exe $P/cover/root/levels/$l.scene.json --renderer vulkan --offscreen --offscreen-size ${SZ:-2560x1440} --hide-ui --no-vsync --bench --frames ${N:-200} --play --camera ${C:-2,8.5,23,0,-3} --screenshot $o.bmp >$o.log 2>&1 </dev/null; e=$?; [ $e = 0 ] && break; sleep 1; done; R=$o.bmp.render.txt; rm -f $o.bmp
 printf "%-14s exit %-2s total %-6s depth %-6s opaque %-6s sun maps %-6s sun %-6s ao %-6s | %s\n" $l $e "$(sed -n 's/^GPU samp.*median \([0-9.]*\).*/\1/p' $R | head -1)" "$(get $R 'Depth prepass')" "$(get $R Opaque)" "$(get $R 'Sun shadows')" "$(get $R 'Sun filter')" "$(get $R 'Ambient occlusion')" "$(grep -h 'Culling:' $R | cut -c1-110)"; done; done
