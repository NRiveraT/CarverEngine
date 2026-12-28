#!/bin/bash
# lib.sh [tools...] : builds only the rock library of the preview copy, then the named measuring tools against it, all at once
P=C:/carver-scratch; W=$P/wt; cd $W/preview
JOBS=${JOBS:-8} bash $W/build.sh preview carver || exit 1
cd $P/cl/audit; for t in "$@"; do ( cmd //c "$(cygpath -w "$P/cl/audit/build_$t.bat")" > build_$t.log 2>&1 || { echo "$t failed"; grep -m5 error build_$t.log; } ) & done; wait; echo "tools done"
