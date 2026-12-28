#!/bin/bash
# engine.sh <copy> <engine arguments> : runs the engine of a working copy. Only one engine runs at a time on this computer, so
# this waits for its turn (at most 15 minutes). Settings, recovery files and compiled shaders are private to the copy. BIN picks another build folder below the copy.
W=C:/carver-scratch/wt; n=${1:?name of the copy}; shift; L=$W/engine.lock
for i in $(seq 900); do mkdir "$L" 2>/dev/null && break; o=$(cat "$L/owner" 2>/dev/null); if [ -n "$o" ] && ! kill -0 "$o" 2>/dev/null; then sleep 1; [ "$o" = "$(cat "$L/owner" 2>/dev/null)" ] && { rm -f "$L/owner"; rmdir "$L" 2>/dev/null; }; fi; sleep 1; [ $i = 900 ] && { echo "the engine is still busy"; exit 90; }; done
echo $$ > "$L/owner"; trap 'rm -f "$L/owner"; rmdir "$L" 2>/dev/null' EXIT
R="$W/$n.user/AppData/Roaming/CarverEngine/CarverEngine"; mkdir -p "$R"; [ -f "$R/vulkan_pipelines.bin" ] && [ "$(stat -c %s "$R/vulkan_pipelines.bin")" -lt 30000000 ] || cp "$W/clean_pipelines.bin" "$R/vulkan_pipelines.bin"; cd "$W/$n" || exit 1
for k in 1 2 3 4; do LOCALAPPDATA="$(cygpath -w $W/$n.user)" USERPROFILE="$(cygpath -w $W/$n.user)" timeout 60 "$W/$n/${BIN:-build/V/bin}/CarverEngine.exe" "$@" </dev/null; e=$?; case $e in 3|24) sleep 2;; *) break;; esac; done; exit $e
