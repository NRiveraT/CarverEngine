#!/bin/bash
# build.sh <copy> [target ...] : builds one of the working copies (tex, water, foliage) at a little lower priority than normal programs. Full log: wt/<copy>.log
W=C:/carver-scratch/wt; n=${1:?name of the copy}; shift; [ -d "$W/$n" ] || { echo "no copy $n"; exit 1; }
t=""; for x in "$@"; do t="$t --target $x"; done
printf '@echo off\r\ncall "C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul\r\nif not exist "%s\\build\\V\\build.ninja" call "%s\\configure.bat" %s || exit /b 1\r\nstart /belownormal /b /wait cmake --build "%s\\build\\V" --parallel %s%s\r\nexit /b %%errorlevel%%\r\n' "$(cygpath -w $W/$n)" "$(cygpath -w $W)" "$n" "$(cygpath -w $W/$n)" "${JOBS:-8}" "$t" > "$W/$n.bat"
s=$(date +%s); cmd //c "$(cygpath -w $W/$n.bat)" > "$W/$n.log" 2>&1; r=$?; echo "build of $n: exit $r after $(( $(date +%s)-s )) s"; [ $r = 0 ] || { grep -nE "error|FAILED|fatal" "$W/$n.log" | head -30; }; exit $r
