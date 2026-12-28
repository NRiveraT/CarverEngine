#!/bin/bash
# chk.sh <out> <bin> <level> <vulkan|sdl> [engine arguments] : picture of a packed test program, waiting for its turn
S=C:/carver-scratch; L=$S/wt/engine.lock; T=C:/Dev/CarverEngine/build/Preview; o=$1; b=$2; lv=$3; r=$4; shift 4
for i in $(seq 900); do mkdir "$L" 2>/dev/null && break; w=$(cat "$L/owner" 2>/dev/null); if [ -n "$w" ] && ! kill -0 "$w" 2>/dev/null; then sleep 1; [ "$w" = "$(cat "$L/owner" 2>/dev/null)" ] && { rm -f "$L/owner"; rmdir "$L" 2>/dev/null; }; fi; sleep 1; done
echo $$ > "$L/owner"; trap 'rm -f "$L/owner"; rmdir "$L" 2>/dev/null' EXIT
U=$S/cover/chkuser; mkdir -p $U/CarverEngine; [ -f $U/CarverEngine/render-settings.json ] || cp $T/user/CarverEngine/render-settings.json $U/CarverEngine/
cd $T; for n in 1 2 3 4 5; do LOCALAPPDATA="$(cygpath -w $U)" USERPROFILE="$(cygpath -w $U)" timeout 60 $T/$b/CarverEngine.exe levels/$lv.scene.json --renderer $r --offscreen --offscreen-size ${SIZE:-1600x900} --no-vsync --frames ${N:-30} --screenshot $S/cover/$o.bmp "$@" > $S/cover/$o.log 2>&1 </dev/null; e=$?; [ $e = 0 ] && break; tail -2 $S/cover/$o.log; sleep 1; done; echo "$o exit $e after $n tries $(date +%H:%M:%S)"
python $S/topng.py $S/cover/$o.bmp $S/cover/$o.png
