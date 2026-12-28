#!/bin/bash
# full.sh tag preset : pieces, then grass over rock and pieces, then the level
P=C:/carver-scratch; L=$P/cover/root/levels; cd $P/side
./side.exe $L/${LV:-cl}_drawn.carver.json $L/${LV:-cl}_${BK:-base}.carver.json 18 $2 out ${SEED:-7} && if [ "$TOP" = none ]; then python level.py add cl_$1 ${LV:-cl}_${BK:-base} out/side_$2.json ${SIDEMAT:-test-cliff}; exit; fi && ./top.exe $L/${LV:-cl}_${BK:-base}.carver.json 18 ${TOP:-grass} out .09 .004 out/pieces_$2.bin | sed 's/^/  top: /' && mv out/cover_18_${TOP:-grass}.json out/top_$2.json && python level.py add cl_$1 ${LV:-cl}_${BK:-base} out/side_$2.json ${SIDEMAT:-test-cliff} out/top_$2.json ${TOPMAT:-test-grass}
