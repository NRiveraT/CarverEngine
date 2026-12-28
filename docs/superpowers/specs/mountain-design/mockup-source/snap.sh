#!/bin/bash
# snap.sh <page> <new picture.png> : one mockup page to PNG with headless Edge and a profile folder of its own beside the picture
S="$(cd "$(dirname "$0")" && pwd -W)"; E="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"
[ -e "$2" ] && { echo "$2 exists, give a new name"; exit 1; }
"$E" --headless=new --disable-gpu --hide-scrollbars --allow-file-access-from-files --no-first-run --user-data-dir="$(cygpath -w "$(dirname "$2")/edge_$1")" --force-device-scale-factor=1 --window-size=2560,1440 --screenshot="$(cygpath -w "$2")" "file:///$S/$1.html" >/dev/null 2>&1
for i in $(seq 60); do [ -s "$2" ] && break; sleep .5; done; sleep .5; ls -la "$2"
