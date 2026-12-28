#!/bin/bash
# go.sh scene out [points]: build when needed, run, turn the shaded pictures into png
cd C:/carver-scratch/wt/work/mountain/land
[ land.exe -nt land.cpp ] || cmd //c "$(cygpath -w $PWD/build.bat)" | grep -E "error|warning C4[0-9]*: .*uninit"
./land.exe "$@" && for k in shade maps; do bash ../../../topng.sh $2_$k.bmp; done
