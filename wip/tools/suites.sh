#!/bin/bash
# suites_all.sh <copy> : the four test programs of a working copy, long ones in parts; settings private to the copy
S=C:/carver-scratch; n=${1:?copy}; cd $S/wt/$n || exit 1; O=$S/suites_$n; mkdir -p $O; B=build/V/bin; t0=$(date +%s)
export LOCALAPPDATA="$(cygpath -w $S/wt/$n.user)" USERPROFILE="$(cygpath -w $S/wt/$n.user)"; mkdir -p $S/wt/$n.user
one(){ m=$1; shift; f=$O/$m$(echo "$*" | tr -d ' =-').log; $B/$m.exe "$@" > $f 2>&1 </dev/null; echo "$m $* exit $? after $(( $(date +%s)-t0 )) s: $(grep -E 'test cases|assertions' $f | sed 's/\[doctest\]//' | tr -s ' ' | tr '\n' ' ')"; }
part(){ m=$1; k=$2; total=$($B/$m.exe -c 2>/dev/null </dev/null | grep -oE '[0-9]+' | tail -1); step=$(( (total+k-1)/k )); for ((i=0;i<k;i++)); do one $m --first=$((i*step+1)) --last=$(((i+1)*step)) & done; }
one GameplayTests & one TerrainTests &
part WorldLightingTests ${WL:-2}; part CarverEngineTests ${CE:-4}; wait; echo "all in $(( $(date +%s)-t0 )) s"
