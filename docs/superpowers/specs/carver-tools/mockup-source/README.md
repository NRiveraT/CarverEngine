# Source of the Carver tools pictures

The pictures lie in the folder above. `proposed.png`, `today.png` and `room_in_6.png` show the editor design approved on 2026-12-24. `wall_faces.png`, `clean_edges.png`, `top_cover.png` and `top_cover_styles.png` belong to the design document of the same date.

- `main.html` draws `proposed.png` and `steps.html` draws `room_in_6.png`. Both are web pages over real engine pictures (`main.png`, `s0.png` to `s3.png`). Open them in a browser to change them. The icons come from the font in `build/Release/bin/fonts`, so a Release build must exist.
- `draw.py`, `geo.py`, `make.py`, `play.sh` and `snap.sh` made those pages and the engine pictures below them.
- `cover_ui.py`, `faces.py` and `thumbs.py` made the four newer pictures, over renders of the prototype in `../prototype`.

The scripts expect a working folder `C:/carver-scratch`. Change `S` at the top of each script to use another one.
