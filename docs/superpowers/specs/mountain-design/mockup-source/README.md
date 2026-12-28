# Source of the pictures in "Mountains and erosion"

- `pages.py <solved .land file>` writes `crest.html` and `erode.html`, the two editor mockups, over the engine renders `crest_view.png` and `erode_view.png`. `snap.sh <page> <new picture.png>` takes their picture with headless Edge.
- `land.py` reads the solved land and puts lines on it. `ui.py`, `cam.py`, `icons.json` and `lucide.ttf` come from the mockups of the character design.
- `reach.py` draws what one dragged crest point changes. `sheets.py` puts engine renders side by side.
- `alpine_layers.txt` is the complete file behind the alpine land.
- `small.txt` is the complete file behind the small mountain.
