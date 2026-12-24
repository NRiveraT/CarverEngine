#!/bin/bash
# snap.sh : draw both mockup pages to PNG
S=C:/carver-scratch; CH="/c/Program Files/Google/Chrome/Application/chrome.exe"
python $S/mock/draw.py || exit 1
one() { "$CH" --headless=new --disable-gpu --hide-scrollbars --allow-file-access-from-files --user-data-dir="$(cygpath -w $S/mock/chrome_$1)" --force-device-scale-factor=1 --window-size=$2 --screenshot="$(cygpath -w $S/mock/$3)" "file:///$S/mock/$1.html" >/dev/null 2>&1; }
one main 2560,1440 proposed.png & one steps 2460,1790 room_in_6.png & wait
ls -la $S/mock/proposed.png $S/mock/room_in_6.png | awk '{print $5,$9}'
