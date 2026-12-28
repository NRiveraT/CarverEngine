#!/bin/bash
cd C:/carver-scratch/cl/shard
cmd //c "$(cygpath -w $PWD/build_levels.bat)" > bl.txt 2>&1
L=""; for n in AlpineStudy BobOmbBattlefield EdgesTest MiningPlazaV3 Roost ThreeKnolls Sculpter Test Torvus main portal shell-trail; do f=C:/Dev/CarverEngine/levels/$n.carver.json; [ -f $f ] || f=C:/Dev/CarverEngine/build/Preview/levels/$n.carver.json; [ -f $f ] && L="$L $f"; done
export CL_LONG=2
for s in 0 3 4 5 6 8; do CL_SMALL=$s ./view.exe size$s $L; CL_SMALL=$s ./levels.exe $L | sed "s/^/size$s /"; done
CL_SMALL=8 CL_ROOMS=1 ./view.exe rooms8 $L; CL_SMALL=8 CL_ROOMS=1 ./levels.exe $L | sed "s/^/rooms8 /"
for s in 3 4 6 8; do CL_THIN=1 CL_SMALL=$s ./view.exe thin$s $L; CL_THIN=1 CL_SMALL=$s ./levels.exe $L | sed "s/^/thin$s /"; done
echo done
